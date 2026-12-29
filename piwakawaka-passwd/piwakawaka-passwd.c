/*
 * Copyright (c) 2026 Joe Abley
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 *
 * Where any part of this software is not protected by copyright, the
 * author claims no rights in it, and anyone may use, copy, modify and
 * distribute it for any purpose without restriction. The disclaimer
 * above applies to it too.
 */

/*
 * piwakawaka-passwd: makes the password changes that password.cgi(8)
 * has asked for. root's cron(8) runs it every minute.
 *
 * Each request in the spool is sealed to the key in /etc/piwakawaka,
 * which only root can read. It holds the address, the current password
 * and the new one. password.cgi has already had dovecot check the
 * current password, but this checks it again, against smtpd(8)'s
 * passwd table itself, so that whoever controlled the CGI could still
 * set no one's password without knowing it. It then writes the table
 * again, whole and under a lock, tells smtpd, ends the account's IMAP
 * sessions, and mails the account to say what happened.
 *
 * A request stays in the spool until it has been dealt with, so that
 * one this could not carry out, because the table could not be written,
 * is tried again by the next run, until it is too old. A lock on the
 * spool keeps two runs from taking the same one.
 */

#include <sys/types.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>

#include <ctype.h>
#include <dirent.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pwd.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#include "seal.h"

#ifndef __dead
#define __dead	__attribute__((__noreturn__))
#endif

/*
 * Off OpenBSD, for the tests: no pledge(2) or unveil(2), and bcrypt
 * from libxcrypt, as crypt_checkpass(3) and crypt_newhash(3) would do
 * it. The tests build with -DPIWAKAWAKA_TESTING, which adds options to
 * name every path and the time; release builds use only the paths
 * below, since this runs as root.
 */
#ifndef __OpenBSD__
#include <crypt.h>
#define pledge(promises, execpromises)	0
#define unveil(path, permissions)	0

static int
crypt_checkpass(const char *pass, const char *hash)
{
	const char	*h;

	if (hash != NULL && hash[0] == '\0' && pass[0] == '\0')
		return 0;	/* as OpenBSD's does */
	if (hash == NULL || strncmp(hash, "$2", 2) != 0)
		return -1;
	h = crypt(pass, hash);
	return h != NULL && strcmp(h, hash) == 0 ? 0 : -1;
}

static int
crypt_newhash(const char *pass, const char *pref, char *hash, size_t len)
{
	const char	*salt, *h;

	(void)pref;
	if ((salt = crypt_gensalt("$2b$", 10, NULL, 0)) == NULL ||
	    (h = crypt(pass, salt)) == NULL || h[0] != '$')
		return -1;
	return strlcpy(hash, h, len) < len ? 0 : -1;
}
#endif

#define MAXREQ		100	/* in one run; the rest wait a minute */
#define MAXFILE		(65536 + SEAL_OVERHEAD)
#define MAXAGE		600	/* seconds a request stays good */
#define MAXLINE		1024
#define MINCHARS	12
#define MAXBYTES	72
#define HASHLEN		128
#define STALE		".update-table"	/* smtpd not yet told */

struct request {
	char	 file[40];
	char	 addr[256];
	char	*cur;
	char	*new;
	int	 matched;
	int	 done;
	int	 retry;
};

static const char	*conf = "/etc/piwakawaka.conf";
static const char	*keydir = "/etc/piwakawaka";
static const char	*passwd = "/etc/mail/passwd";
static const char	*spooldir = "/var/piwakawaka/password/spool";
static const char	*smtpctl = "/usr/sbin/smtpctl";
static const char	*doveadm = "/usr/local/bin/doveadm";
static const char	*sendmail = "/usr/sbin/sendmail";
static time_t		 now;
static int		 lost;	/* requests dropped as too old */
static int		 failrename;	/* testing: the rename fails */

static char		 mailfrom[256], mailcc[256], help[256], name[256];

static char	*change_line(const char *, struct request *);
static void	 drop(struct request *);
static int	 keygen(void);
static void	 load_config(void);
static void	 notify(const struct request *, int);
static int	 new_ok(const char *, const char *, const char *);
static int	 read_request(int, const char *, const unsigned char *,
		    struct request *);
static int	 rewrite(struct request *, size_t);
static int	 run(const char *, char *const []);
static __dead void usage(void);
static int	 utf8_valid(const char *);

static __dead void
usage(void)
{
#ifdef PIWAKAWAKA_TESTING
	fprintf(stderr, "usage: piwakawaka-passwd [-g] [-C conf] [-K keydir] "
	    "[-P passwd] [-S spool]\n\t[-c smtpctl] [-d doveadm] "
	    "[-m sendmail] [-t time]\n");
#else
	fprintf(stderr, "usage: piwakawaka-passwd [-g]\n");
#endif
	exit(64);
}

static int
utf8_valid(const char *s)
{
	const unsigned char	*p = (const unsigned char *)s;
	int			 n, i;

	while (*p != '\0') {
		if (*p < 0x80)
			n = 0;
		else if (*p >= 0xc2 && *p <= 0xdf)
			n = 1;
		else if (*p >= 0xe0 && *p <= 0xef)
			n = 2;
		else if (*p >= 0xf0 && *p <= 0xf4)
			n = 3;
		else
			return 0;
		if ((*p == 0xe0 && p[1] < 0xa0) ||
		    (*p == 0xed && p[1] > 0x9f) ||
		    (*p == 0xf0 && p[1] < 0x90) ||
		    (*p == 0xf4 && p[1] > 0x8f))
			return 0;
		for (i = 1; i <= n; i++)
			if ((p[i] & 0xc0) != 0x80)
				return 0;
		p += n + 1;
	}
	return 1;
}

/* As password.cgi(8) has it: the CGI is not to be trusted on this. */
static int
new_ok(const char *pw, const char *cur, const char *addr)
{
	const unsigned char	*p;
	size_t			 chars = 0;

	if (strcmp(pw, cur) == 0 || strcasecmp(pw, addr) == 0 ||
	    !utf8_valid(pw) || strlen(pw) > MAXBYTES)
		return 0;
	for (p = (const unsigned char *)pw; *p != '\0'; p++) {
		if (*p < 0x20 || *p == 0x7f ||
		    (*p == 0xc2 && p[1] >= 0x80 && p[1] <= 0x9f))
			return 0;
		if ((*p & 0xc0) != 0x80)
			chars++;
	}
	return chars >= MINCHARS;
}

/*
 * The settings this needs from piwakawaka.conf(5): mail-from, which it
 * must have, mail-cc, which it may, and help and name, for the mail.
 * The CGIs check the rest.
 */
static void
load_config(void)
{
	FILE	*f;
	char	 line[MAXLINE], *k, *v, *e, *dst;

	if ((f = fopen(conf, "r")) == NULL)
		err(1, "%s", conf);
	while (fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\r\n")] = '\0';
		for (k = line; *k == ' ' || *k == '\t'; k++)
			continue;
		if (*k == '\0' || *k == '#')
			continue;
		for (v = k; *v != '\0' && *v != ' ' && *v != '\t'; v++)
			continue;
		if (*v != '\0')
			*v++ = '\0';
		while (*v == ' ' || *v == '\t')
			v++;
		for (e = v + strlen(v); e > v && (e[-1] == ' ' ||
		    e[-1] == '\t'); e--)
			e[-1] = '\0';
		if (strcmp(k, "mail-from") == 0)
			dst = mailfrom;
		else if (strcmp(k, "mail-cc") == 0)
			dst = mailcc;
		else if (strcmp(k, "help") == 0)
			dst = help;
		else if (strcmp(k, "name") == 0)
			dst = name;
		else
			continue;
		for (e = v; *e != '\0'; e++)
			if ((unsigned char)*e < 0x20 || *e == 0x7f)
				errx(1, "%s: %s: control characters", conf, k);
		if (strlcpy(dst, v, sizeof(mailfrom)) >= sizeof(mailfrom))
			errx(1, "%s: %s: too long", conf, k);
	}
	fclose(f);
	if (mailfrom[0] == '\0' || strchr(mailfrom, '@') == NULL ||
	    strpbrk(mailfrom, " <>\"") != NULL)
		errx(1, "%s: mail-from: expected an address", conf);
	if (mailcc[0] != '\0' && (strchr(mailcc, '@') == NULL ||
	    strpbrk(mailcc, " <>\",") != NULL || mailcc[0] == '-'))
		errx(1, "%s: mail-cc: expected an address", conf);
	if (name[0] == '\0')
		strlcpy(name, "the mail service", sizeof(name));
}

/* -g: the key pair, once. */
static int
keygen(void)
{
	unsigned char	 sk[SEAL_KEYLEN], pk[SEAL_KEYLEN];
	char		 hex[2 * SEAL_KEYLEN + 1], path[PATH_MAX];
	FILE		*f;
	int		 fd;

	umask(077);
	if (mkdir(keydir, 0700) == -1 && errno != EEXIST)
		err(1, "%s", keydir);
	if (!seal_keygen(sk, pk))
		errx(1, "cannot make a key");
	snprintf(path, sizeof(path), "%s/seal.key", keydir);
	if ((fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW,
	    0600)) == -1)
		err(1, "%s", path);
	seal_hex(sk, hex);
	if (dprintf(fd, "%s\n", hex) < 0 || fsync(fd) == -1 || close(fd) == -1)
		err(1, "%s", path);
	explicit_bzero(sk, sizeof(sk));
	explicit_bzero(hex, sizeof(hex));
	snprintf(path, sizeof(path), "%s/seal.pub", keydir);
	if ((f = fopen(path, "w")) == NULL)
		err(1, "%s", path);
	seal_hex(pk, hex);
	if (fprintf(f, "%s\n", hex) < 0 || fclose(f) == EOF)
		err(1, "%s", path);
	if (chmod(path, 0644) == -1)
		err(1, "%s", path);
	return 0;
}

static void
drop(struct request *r)
{
	if (r->cur != NULL)
		explicit_bzero(r->cur, strlen(r->cur));
	if (r->new != NULL)
		explicit_bzero(r->new, strlen(r->new));
	free(r->cur);
	free(r->new);
	r->cur = r->new = NULL;
}

/*
 * One spool file, opened and checked. Returns 1 with *r filled in, and
 * leaves the file for main() to remove once the request has been dealt
 * with; anything else is removed here.
 */
static int
read_request(int dfd, const char *file, const unsigned char *sk,
    struct request *r)
{
	struct stat	 st;
	unsigned char	*in = NULL, *pt = NULL;
	char		*f[5], *p, *end;
	size_t		 ptlen, i;
	ssize_t		 n;
	long long	 t;
	int		 fd, ok = 0;

	memset(r, 0, sizeof(*r));
	strlcpy(r->file, file, sizeof(r->file));
	if ((fd = openat(dfd, file, O_RDONLY | O_NOFOLLOW | O_NONBLOCK)) ==
	    -1) {
		unlinkat(dfd, file, 0);	/* a link, say */
		return 0;
	}
	if (fstat(fd, &st) == -1 || !S_ISREG(st.st_mode) ||
	    st.st_size > MAXFILE || (in = malloc(st.st_size + 1)) == NULL) {
		syslog(LOG_WARNING, "%s: not a request", file);
		goto done;
	}
	if ((n = read(fd, in, st.st_size)) != st.st_size) {
		syslog(LOG_WARNING, "%s: cannot read", file);
		goto done;
	}
	if (!unseal(sk, in, n, &pt, &ptlen)) {
		syslog(LOG_WARNING, "%s: not sealed to this key", file);
		goto done;
	}
	/* "piwakawaka 1", the time, the address, current, new. */
	end = (char *)pt + ptlen;
	for (i = 0, p = (char *)pt; i < 5; i++) {
		if (p >= end)
			break;
		f[i] = p;
		p += strlen(p) + 1;
	}
	if (i < 5 || p != end || strcmp(f[0], "piwakawaka 1") != 0) {
		syslog(LOG_WARNING, "%s: not a request", file);
		goto done;
	}
	if (strlcpy(r->addr, f[2], sizeof(r->addr)) >= sizeof(r->addr) ||
	    strchr(r->addr, '@') == NULL ||
	    strpbrk(r->addr, ": \t\r\n<>\"\\") != NULL) {
		syslog(LOG_WARNING, "%s: not an address", file);
		goto done;
	}
	t = strtoll(f[1], &p, 10);
	if (*f[1] == '\0' || *p != '\0' || t > now + 60) {
		syslog(LOG_WARNING, "%s: not a request", file);
		goto done;
	}
	/*
	 * The person was told it would work in a minute or two, so one
	 * that waited this long, run after run, is worth root's mail,
	 * and the account's: it was never carried out. The current
	 * password has not been checked, but the mail says only that
	 * nothing changed.
	 */
	if (t < now - MAXAGE) {
		syslog(LOG_ERR, "%s: too old, dropped; nothing changed",
		    r->addr);
		warnx("%s: a request too old to carry out was dropped, and "
		    "the account told", r->addr);
		notify(r, 0);
		lost = 1;
		goto done;
	}
	if (!new_ok(f[4], f[3], f[2])) {
		syslog(LOG_WARNING, "%s: %s: new password refused", file,
		    r->addr);
		goto done;
	}
	if ((r->cur = strdup(f[3])) == NULL || (r->new = strdup(f[4])) == NULL)
		err(1, NULL);
	ok = 1;
done:
	if (pt != NULL) {
		explicit_bzero(pt, ptlen);
		free(pt);
	}
	free(in);
	close(fd);
	if (!ok)
		unlinkat(dfd, file, 0);
	return ok;
}

/*
 * The new form of one passwd line, if it is rq's login and rq's current
 * password matches: login ":" new hash, then whatever followed the old
 * hash. Returns it, to be freed, or NULL to leave the line alone.
 */
static char *
change_line(const char *line, struct request *rq)
{
	const char	*colon, *rest;
	char		 old[HASHLEN], new[HASHLEN], *out;
	size_t		 hlen;

	if ((colon = strchr(line, ':')) == NULL ||
	    strlen(rq->addr) != (size_t)(colon - line) ||
	    strncasecmp(line, rq->addr, colon - line) != 0)
		return NULL;
	rest = colon + 1 + strcspn(colon + 1, ":\n");
	hlen = rest - (colon + 1);
	rq->matched = 1;
	if (hlen >= sizeof(old)) {
		syslog(LOG_WARNING, "%s: hash too long, nothing changed",
		    rq->addr);
		return NULL;
	}
	memcpy(old, colon + 1, hlen);
	old[hlen] = '\0';
	/* crypt_checkpass(3) takes an empty password for an empty hash. */
	if (old[0] == '\0' || rq->cur[0] == '\0' ||
	    crypt_checkpass(rq->cur, old) != 0) {
		syslog(LOG_NOTICE, "%s: current password wrong, nothing changed",
		    rq->addr);
		return NULL;
	}
	if (crypt_newhash(rq->new, "bcrypt,a", new, sizeof(new)) != 0) {
		warnx("%s: cannot make a hash; it will be tried again",
		    rq->addr);
		rq->retry = 1;
		return NULL;
	}
	if (asprintf(&out, "%.*s:%s%s", (int)(colon - line), line, new,
	    rest) == -1)
		err(1, NULL);
	rq->done = 1;
	return out;
}

/*
 * smtpd(8)'s passwd table, written again with the new hashes, under a
 * lock, by way of a new file renamed over the old, with its owner and
 * mode. Logins are compared without regard to case, as dovecot(1)
 * does, and lines are otherwise left as they were. Returns how many
 * changed, or -1.
 */
static int
rewrite(struct request *rq, size_t nrq)
{
	struct stat	 st;
	FILE		*in, *out;
	char		*line = NULL, *nl, tmp[PATH_MAX];
	size_t		 linesize = 0, i;
	int		 fd, ofd, changed = 0;

	if ((fd = open(passwd, O_RDONLY | O_NOFOLLOW)) == -1) {
		warn("%s", passwd);
		return -1;
	}
	if (flock(fd, LOCK_EX) == -1 || fstat(fd, &st) == -1 ||
	    (in = fdopen(fd, "r")) == NULL) {
		warn("%s", passwd);
		close(fd);
		return -1;
	}
	snprintf(tmp, sizeof(tmp), "%s.piwakawaka", passwd);
	unlink(tmp);	/* left by a run that died */
	if ((ofd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW,
	    0600)) == -1 || (out = fdopen(ofd, "w")) == NULL) {
		warn("%s", tmp);
		fclose(in);
		return -1;
	}
	while (getline(&line, &linesize, in) != -1) {
		for (i = 0; i < nrq; i++) {
			if (rq[i].cur == NULL || rq[i].done)
				continue;
			if ((nl = change_line(line, &rq[i])) != NULL) {
				free(line);
				line = nl;
				linesize = strlen(nl) + 1;
				changed++;
			}
		}
		if (fputs(line, out) == EOF)
			break;
	}
	free(line);
	if (ferror(in) || ferror(out) || fflush(out) == EOF ||
	    fchown(ofd, st.st_uid, st.st_gid) == -1 || fchmod(ofd,
	    st.st_mode & 07777) == -1 || fsync(ofd) == -1) {
		warn("%s", tmp);
		fclose(out);
		unlink(tmp);
		fclose(in);
		return -1;
	}
	fclose(out);
	if (changed > 0 && (failrename ? (errno = EIO, -1) :
	    rename(tmp, passwd)) == -1) {
		warn("%s", passwd);
		changed = -1;
	}
	if (changed <= 0)
		unlink(tmp);
	fclose(in);	/* and with it the lock */
	return changed;
}

/* Runs a program and waits for it. Returns its exit status, or -1. */
static int
run(const char *path, char *const argv[])
{
	pid_t	 pid;
	int	 status;

	switch (pid = fork()) {
	case -1:
		warn("fork");
		return -1;
	case 0:
		execv(path, argv);
		warn("%s", path);
		_exit(127);
	}
	if (waitpid(pid, &status, 0) == -1)
		return -1;
	return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/*
 * The mail to the account: that its password has changed, so that a
 * change no one asked for is seen, or, if done is 0, that a change
 * asked for could not be made, so that no one waits for it.
 */
static void
notify(const struct request *r, int done)
{
	struct tm	*tm;
	char		 date[64], day[32], month[64], when[128];
	const char	*h;
	FILE		*f;
	int		 fd[2], status, cc;
	pid_t		 pid;

	/* A copy for the operator, unless it is the operator's own. */
	cc = mailcc[0] != '\0' && strcasecmp(mailcc, r->addr) != 0;
	tm = localtime(&now);
	strftime(date, sizeof(date), "%a, %d %b %Y %H:%M:%S %z", tm);
	strftime(day, sizeof(day), "%A", tm);
	strftime(month, sizeof(month), "%B %Y at %H:%M (%Z)", tm);
	snprintf(when, sizeof(when), "%s %d %s", day, tm->tm_mday, month);
	h = strncmp(help, "mailto:", 7) == 0 ? help + 7 : help;
	if (pipe(fd) == -1) {
		warn("pipe");
		return;
	}
	switch (pid = fork()) {
	case -1:
		warn("fork");
		close(fd[0]);
		close(fd[1]);
		return;
	case 0:
		close(fd[1]);
		if (dup2(fd[0], STDIN_FILENO) == -1)
			_exit(127);
		if (cc)
			execl(sendmail, "sendmail", "-f", mailfrom, "--",
			    r->addr, mailcc, (char *)NULL);
		else
			execl(sendmail, "sendmail", "-f", mailfrom, "--",
			    r->addr, (char *)NULL);
		_exit(127);
	}
	close(fd[0]);
	if ((f = fdopen(fd[1], "w")) == NULL) {
		close(fd[1]);
		waitpid(pid, &status, 0);
		return;
	}
	fprintf(f, "From: %s <%s>\n"
	    "To: <%s>\n", name, mailfrom, r->addr);
	if (cc)
		fprintf(f, "Cc: <%s>\n", mailcc);
	fprintf(f, "Subject: Your e-mail password has %sbeen changed\n"
	    "Date: %s\n"
	    "MIME-Version: 1.0\n"
	    "Content-Type: text/plain; charset=utf-8\n"
	    "Content-Transfer-Encoding: 8bit\n"
	    "\n", done ? "" : "not ", date);
	if (!done) {
		fprintf(f,
		    "Someone asked to change the password for %s,\n"
		    "but the mail service could not do it. Nothing has changed:\n"
		    "the old password still works.\n"
		    "\n"
		    "If it was you, please try again later.\n", r->addr);
		if (h[0] != '\0')
			fprintf(f, "If it still does not work, write to %s.\n",
			    h);
		goto sent;
	}
	fprintf(f, "The password for %s was changed\n"
	    "on %s.\n"
	    "\n"
	    "If you changed it, there is nothing more to do. Your phones and\n"
	    "computers will ask for the new password: type it in when they\n"
	    "do.\n"
	    "\n"
	    "If you did not change it, someone else knows your password.\n",
	    r->addr, when);
	if (h[0] != '\0')
		fprintf(f, "Write to %s straight away, and say so.\n", h);
sent:
	fclose(f);
	if (waitpid(pid, &status, 0) == -1 || !WIFEXITED(status) ||
	    WEXITSTATUS(status) != 0)
		warnx("%s: could not send the mail", r->addr);
}

int
main(int argc, char *argv[])
{
	struct request	 rq[MAXREQ];
	struct dirent	*de;
	struct stat	 st;
	DIR		*d;
	unsigned char	 sk[SEAL_KEYLEN];
	char		 path[PATH_MAX];
	char		*table[] = { "smtpctl", "update", "table", "passwd",
			    NULL };
	char		*kick[] = { "doveadm", "kick", NULL, NULL };
	char		*flush[] = { "doveadm", "auth", "cache", "flush",
			    NULL, NULL };
	size_t		 n = 0, i;
	int		 ch, gflag = 0, changed, stale, lfd, fd, status = 0;

	now = time(NULL);
#ifdef PIWAKAWAKA_TESTING
	while ((ch = getopt(argc, argv, "C:K:P:RS:c:d:gm:t:")) != -1) {
#else
	while ((ch = getopt(argc, argv, "g")) != -1) {
#endif
		switch (ch) {
		case 'g':
			gflag = 1;
			break;
#ifdef PIWAKAWAKA_TESTING
		case 'C':
			conf = optarg;
			break;
		case 'K':
			keydir = optarg;
			break;
		case 'P':
			passwd = optarg;
			break;
		case 'S':
			spooldir = optarg;
			break;
		case 'c':
			smtpctl = optarg;
			break;
		case 'd':
			doveadm = optarg;
			break;
		case 'm':
			sendmail = optarg;
			break;
		case 'R':
			failrename = 1;
			break;
		case 't':
			now = strtoll(optarg, NULL, 10);
			break;
#endif
		default:
			usage();
		}
	}
	if (optind != argc)
		usage();
#ifndef PIWAKAWAKA_TESTING
	if (geteuid() != 0)
		errx(1, "must be run as root");
#endif
	if (gflag)
		return keygen();

	tzset();
#ifdef PIWAKAWAKA_TESTING
	openlog("piwakawaka-passwd", LOG_PID | LOG_PERROR, LOG_AUTH);
#else
	openlog("piwakawaka-passwd", LOG_PID, LOG_AUTH);
#endif
	snprintf(path, sizeof(path), "%s/seal.key", keydir);
	if (unveil(conf, "r") == -1 || unveil(path, "r") == -1 ||
	    unveil(spooldir, "rwc") == -1 || unveil(passwd, "rwc") == -1 ||
	    unveil(smtpctl, "x") == -1 || unveil(doveadm, "x") == -1 ||
	    unveil(sendmail, "x") == -1)
		err(1, "unveil");
#ifdef PIWAKAWAKA_TESTING
	/*
	 * The tests' stand-ins for smtpctl, doveadm and sendmail are shell
	 * scripts, and executing one needs its interpreter unveiled too.
	 */
	if (unveil("/bin/sh", "x") == -1)
		err(1, "unveil");
#endif
	{
		char	tmp[PATH_MAX];

		snprintf(tmp, sizeof(tmp), "%s.piwakawaka", passwd);
		if (unveil(tmp, "rwc") == -1 || unveil(NULL, NULL) == -1)
			err(1, "unveil");
	}
	if (pledge("stdio rpath wpath cpath fattr chown flock proc exec",
	    NULL) == -1)
		err(1, "pledge");

	load_config();
	if (!seal_readkey(path, sk))
		errx(1, "%s: cannot read the key (piwakawaka-passwd -g makes "
		    "one)", path);

	/*
	 * One run at a time, since requests stay in the spool until they
	 * have been dealt with. A run that finds another still going
	 * leaves the requests to it, or to the next minute's.
	 */
	if ((lfd = open(spooldir, O_RDONLY | O_DIRECTORY)) == -1)
		err(1, "%s", spooldir);
	if (flock(lfd, LOCK_EX | LOCK_NB) == -1) {
		if (errno == EWOULDBLOCK)
			return 0;
		err(1, "%s", spooldir);
	}
	stale = faccessat(lfd, STALE, F_OK, AT_EACCESS) == 0;

	/*
	 * Requests, oldest name first does not matter: each is for one
	 * account and checks its own current password. Half-written ones
	 * start with a dot; those the CGI left behind are removed after a
	 * while.
	 */
	if ((d = opendir(spooldir)) == NULL)
		err(1, "%s", spooldir);
	while (n < MAXREQ && (de = readdir(d)) != NULL) {
		if (de->d_name[0] == '.') {
			if (strcmp(de->d_name, ".") != 0 &&
			    strcmp(de->d_name, "..") != 0 &&
			    fstatat(dirfd(d), de->d_name, &st,
			    AT_SYMLINK_NOFOLLOW) == 0 &&
			    st.st_mtime < now - MAXAGE)
				unlinkat(dirfd(d), de->d_name, 0);
			continue;
		}
		if (read_request(dirfd(d), de->d_name, sk, &rq[n]))
			n++;
	}
	explicit_bzero(sk, sizeof(sk));

	changed = n > 0 ? rewrite(rq, n) : 0;
	for (i = 0; i < n; i++) {
		/*
		 * A request stays in the spool if the table could not be
		 * written; the next run tries it again. If this one did
		 * the change and dies before removing the file, the next
		 * finds the current password wrong, and does no harm.
		 */
		if (changed == -1)
			syslog(LOG_ERR, "%s: nothing changed yet, since %s "
			    "could not be rewritten; it will be tried again",
			    rq[i].addr, passwd);
		else if (rq[i].retry)
			syslog(LOG_ERR, "%s: nothing changed yet, since no "
			    "hash could be made; it will be tried again",
			    rq[i].addr);
		else {
			if (!rq[i].matched)
				syslog(LOG_NOTICE, "%s: no such login, "
				    "nothing changed", rq[i].addr);
			if (unlinkat(dirfd(d), rq[i].file, 0) == -1)
				warn("%s/%s", spooldir, rq[i].file);
		}
		drop(&rq[i]);
	}
	closedir(d);
	if (changed == -1 || lost)
		status = 1;

	/*
	 * A failure to tell smtpd is remembered in the spool, and the next
	 * runs try again until it works: the table already has the new
	 * hashes, and dovecot reads them from it straight away.
	 */
	if (changed > 0 || stale) {
		if (run(smtpctl, table) != 0) {
			warnx("smtpctl update table passwd failed: smtpd "
			    "still has the old passwords; it will be tried "
			    "again");
			if ((fd = openat(lfd, STALE, O_WRONLY | O_CREAT |
			    O_NOFOLLOW, 0600)) == -1)
				warn("%s/%s", spooldir, STALE);
			else
				close(fd);
			status = 1;
		} else if (stale && unlinkat(lfd, STALE, 0) == -1)
			warn("%s/%s", spooldir, STALE);
	}
	/*
	 * done says only that a line was changed in the new table: if the
	 * table could not then be put in place, nothing was.
	 */
	for (i = 0; i < n && changed > 0; i++) {
		if (!rq[i].done)
			continue;
		syslog(LOG_INFO, "%s: password changed", rq[i].addr);
		/*
		 * dovecot forgets the old password, if auth_cache_size has
		 * it keep them, before its sessions end, so that none comes
		 * back with it.
		 */
		flush[4] = kick[2] = rq[i].addr;
		run(doveadm, flush);
		run(doveadm, kick);	/* nobody logged in is not an error */
		notify(&rq[i], 1);
	}
	return status;
}
