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
 * password.cgi: changing a mail password, for people with no shell
 * account on the mail host (piwakawaka decision 0003).
 *
 * slowcgi(8) runs it as _piwakawaka_pw, chrooted to
 * /var/piwakawaka/password, where piwakawaka(8) has put its settings,
 * the list of mail domains and the public half of the key that seals
 * requests. It answers https://DOMAIN/password for each mail domain:
 * GET shows the form, POST changes the password.
 *
 * It never sees a password hash. It checks the current password by
 * asking dovecot(1), through an auth-client socket that dovecot puts in
 * the chroot, and passes the visitor's address, so that dovecot's
 * failure delay and penalties apply as they do to IMAP. If dovecot says
 * yes, it seals the request, current password included, to root's key
 * and leaves it in a spool that it can write to but not list.
 * piwakawaka-passwd(8), from root's cron, checks the current password
 * again itself and makes the change.
 *
 * A wrong address and a wrong password get the same answer, so the page
 * says nothing about which accounts exist. Nothing is logged or kept
 * here, and there are no cookies and no JavaScript.
 */

#include <sys/types.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <arpa/inet.h>
#include <netinet/in.h>

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <openssl/evp.h>
#include <openssl/rand.h>

#include "seal.h"

#ifndef __dead
#define __dead	__attribute__((__noreturn__))
#endif

/*
 * Off OpenBSD, for the tests, pledge(2) and unveil(2) do nothing. The
 * tests build with -DPIWAKAWAKA_TESTING, which lets the environment
 * name the settings directory, the socket and the spool; release builds
 * use only the paths below.
 */
#ifndef __OpenBSD__
#define pledge(promises, execpromises)	0
#define unveil(path, permissions)	0
#endif

/* As the program sees them, inside its chroot. */
#define ETCDIR		"/etc"
#define AUTHSOCK	"/run/auth"
#define SPOOLDIR	"/spool"

#define MAXDOMAINS	1000
#define MAXLINE		1024
#define MAXBODY		4096
#define MINCHARS	12
#define MAXBYTES	72	/* bcrypt reads no further */
#define AUTH_TIMEOUT	30000	/* ms: dovecot's delay and penalty */

struct buf {
	char	*p;
	size_t	 len, cap;
};

struct config {
	char	 name[256];
	char	 help[256];
	char	*domains[MAXDOMAINS];
	size_t	 ndomains;
};

static const char	*etcdir = ETCDIR;
static const char	*authsock = AUTHSOCK;
static const char	*spooldir = SPOOLDIR;
static int		 head;

static void	 badconf(const char *, ...)
		    __attribute__((__format__ (printf, 1, 2)));
static void	 buf_add(struct buf *, const char *, size_t);
static void	 buf_esc(struct buf *, const char *);
static void	 buf_printf(struct buf *, const char *, ...)
		    __attribute__((__format__ (printf, 2, 3)));
static void	 buf_puts(struct buf *, const char *);
static int	 check_auth(const char *, const char *, const char *);
static int	 domain_served(const struct config *, const char *);
static void	 form_get(const char *, const char *, char *, size_t);
static void	 form_page(struct buf *, const struct config *, const char *,
		    const char *, const char *);
static int	 is_domain(const char *);
static void	 load_config(struct config *);
static void	 load_domains(struct config *);
static void	 lower(char *);
static int	 new_ok(const char *, const char *, const char *,
		    const char **);
static void	 page(struct buf *, const struct config *, const char *,
		    const struct buf *);
static int	 parse_address(const struct config *, const char *, char *,
		    size_t);
static ssize_t	 readline(int, char *, size_t, char *, size_t *);
static __dead void respond(int, const char *, const struct buf *,
		    const char *);
static int	 spool(const unsigned char *, const char *, const char *,
		    const char *);
static void	 trouble(const struct config *);
static int	 utf8_valid(const char *);

static void
buf_add(struct buf *b, const char *s, size_t n)
{
	char	*p;
	size_t	 cap;

	if (b->len + n + 1 > b->cap) {
		cap = b->cap == 0 ? 4096 : b->cap;
		while (b->len + n + 1 > cap)
			cap *= 2;
		if ((p = realloc(b->p, cap)) == NULL)
			respond(500, "text/plain; charset=utf-8", NULL,
			    "Out of memory\n");
		b->p = p;
		b->cap = cap;
	}
	memcpy(b->p + b->len, s, n);
	b->len += n;
	b->p[b->len] = '\0';
}

static void
buf_puts(struct buf *b, const char *s)
{
	buf_add(b, s, strlen(s));
}

static void
buf_printf(struct buf *b, const char *fmt, ...)
{
	va_list	 ap;
	char	*s;
	int	 n;

	va_start(ap, fmt);
	n = vasprintf(&s, fmt, ap);
	va_end(ap);
	if (n == -1)
		respond(500, "text/plain; charset=utf-8", NULL,
		    "Out of memory\n");
	buf_add(b, s, n);
	free(s);
}

/* Escaped for HTML text and attribute values. */
static void
buf_esc(struct buf *b, const char *s)
{
	for (; *s != '\0'; s++) {
		switch (*s) {
		case '&':
			buf_puts(b, "&amp;");
			break;
		case '<':
			buf_puts(b, "&lt;");
			break;
		case '>':
			buf_puts(b, "&gt;");
			break;
		case '"':
			buf_puts(b, "&quot;");
			break;
		case '\'':
			buf_puts(b, "&#39;");
			break;
		default:
			buf_add(b, s, 1);
		}
	}
}

/*
 * The reply, as slowcgi(8) wants it. Nothing here is ever to be
 * cached: the pages carry addresses.
 */
static __dead void
respond(int status, const char *type, const struct buf *body,
    const char *text)
{
	const char	*reason;
	size_t		 len;

	switch (status) {
	case 200:
		reason = "OK";
		break;
	case 400:
		reason = "Bad Request";
		break;
	case 404:
		reason = "Not Found";
		break;
	case 405:
		reason = "Method Not Allowed";
		break;
	case 413:
		reason = "Payload Too Large";
		break;
	case 503:
		reason = "Service Unavailable";
		break;
	default:
		reason = "Internal Server Error";
		break;
	}
	len = body != NULL ? body->len : strlen(text);
	printf("Status: %d %s\r\n"
	    "Content-Type: %s\r\n"
	    "Content-Length: %zu\r\n"
	    "Cache-Control: no-store\r\n"
	    "Content-Security-Policy: default-src 'none'; style-src 'self'; "
	    "form-action 'self'; base-uri 'none'; frame-ancestors 'none'\r\n"
	    "X-Content-Type-Options: nosniff\r\n"
	    "Referrer-Policy: no-referrer\r\n"
	    "Strict-Transport-Security: max-age=31536000\r\n",
	    status, reason, type, len);
	if (status == 405)
		printf("Allow: GET, HEAD, POST\r\n");
	printf("\r\n");
	if (!head)
		fwrite(body != NULL ? body->p : text, 1, len, stdout);
	fflush(stdout);
	exit(0);
}

#define TEXT	"text/plain; charset=utf-8"
#define HTML	"text/html; charset=utf-8"

static void
badconf(const char *fmt, ...)
{
	struct buf	 b = { NULL, 0, 0 };
	va_list		 ap;
	char		*s;

	va_start(ap, fmt);
	if (vasprintf(&s, fmt, ap) == -1)
		s = NULL;
	va_end(ap);
	buf_printf(&b, "Misconfigured: %s\n", s != NULL ? s : "?");
	respond(500, TEXT, &b, NULL);
}

static void
lower(char *s)
{
	for (; *s != '\0'; s++)
		*s = tolower((unsigned char)*s);
}

/* LDH labels, at least two of them; no trailing dot. */
static int
is_domain(const char *s)
{
	size_t	 len = 0, labels = 1;
	char	 prev = '.';

	if (strlen(s) > 253)
		return 0;
	for (; *s != '\0'; s++) {
		if (*s == '.') {
			if (prev == '.' || prev == '-')
				return 0;
			labels++;
			len = 0;
		} else if ((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') ||
		    *s == '-') {
			if (*s == '-' && prev == '.')
				return 0;
			if (++len > 63)
				return 0;
		} else
			return 0;
		prev = *s;
	}
	return labels >= 2 && prev != '.' && prev != '-';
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

/*
 * The settings, piwakawaka.conf(5), as autoconfig.cgi(8) reads them;
 * only name and help matter here.
 */
static void
load_config(struct config *c)
{
	static const char	*others[] = { "short-name", "imap",
				    "submission", "profile-prefix",
				    "certificate", "key", "mail-from",
				    "mail-cc" };
	FILE			*f;
	char			 path[PATH_MAX], line[MAXLINE], *k, *v, *e;
	char			*dst;
	size_t			 n = 0, i;

	memset(c, 0, sizeof(*c));
	snprintf(path, sizeof(path), "%s/piwakawaka.conf", etcdir);
	if ((f = fopen(path, "r")) == NULL)
		badconf("cannot read piwakawaka.conf");
	while (fgets(line, sizeof(line), f) != NULL) {
		n++;
		if (strchr(line, '\n') == NULL && !feof(f))
			badconf("line %zu: too long", n);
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
		for (e = v; *e != '\0'; e++)
			if ((unsigned char)*e < 0x20 || *e == 0x7f)
				badconf("line %zu: control characters", n);
		if (*v == '\0' || !utf8_valid(v))
			badconf("line %zu: %s: no value", n, k);
		if (strcmp(k, "name") == 0)
			dst = c->name;
		else if (strcmp(k, "help") == 0)
			dst = c->help;
		else {
			for (i = 0; i < sizeof(others) / sizeof(others[0]); i++)
				if (strcmp(k, others[i]) == 0)
					break;
			if (i == sizeof(others) / sizeof(others[0]))
				badconf("line %zu: unknown setting: %s", n, k);
			continue;
		}
		if (*dst != '\0')
			badconf("line %zu: %s given twice", n, k);
		if (snprintf(dst, 256, "%s", v) >= 256)
			badconf("line %zu: %s: too long", n, k);
	}
	if (ferror(f))
		badconf("cannot read piwakawaka.conf");
	fclose(f);
	if (c->name[0] == '\0')
		badconf("no name");
}

static void
load_domains(struct config *c)
{
	FILE	*f;
	char	 path[PATH_MAX], line[MAXLINE];
	size_t	 i;

	snprintf(path, sizeof(path), "%s/domains", etcdir);
	if ((f = fopen(path, "r")) == NULL)
		badconf("cannot read domains");
	while (fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\r\n")] = '\0';
		if (line[0] == '\0')
			continue;
		lower(line);
		if (!is_domain(line))
			badconf("domains: not a domain name: %s", line);
		for (i = 0; i < c->ndomains; i++)
			if (strcmp(c->domains[i], line) == 0)
				badconf("domains: %s listed twice", line);
		if (c->ndomains == MAXDOMAINS)
			badconf("domains: too many");
		if ((c->domains[c->ndomains++] = strdup(line)) == NULL)
			badconf("out of memory");
	}
	fclose(f);
	if (c->ndomains == 0)
		badconf("domains: none listed");
}

static int
domain_served(const struct config *c, const char *d)
{
	size_t	 i;

	for (i = 0; i < c->ndomains; i++)
		if (strcmp(c->domains[i], d) == 0)
			return 1;
	return 0;
}

/*
 * One value from a form, application/x-www-form-urlencoded, decoded:
 * the first of that name, '+' as a space. Anything that does not fit,
 * or decodes to a NUL, is taken as empty.
 */
static void
form_get(const char *q, const char *name, char *out, size_t outlen)
{
	const char	*p, *end;
	size_t		 nlen = strlen(name), o;
	int		 hi, lo;

	out[0] = '\0';
	for (p = q; *p != '\0'; p = *end == '\0' ? end : end + 1) {
		end = p + strcspn(p, "&");
		if ((size_t)(end - p) <= nlen || strncmp(p, name, nlen) != 0 ||
		    p[nlen] != '=')
			continue;
		for (p += nlen + 1, o = 0; p < end; p++) {
			if (o + 1 >= outlen) {
				out[0] = '\0';
				return;
			}
			if (*p == '+')
				out[o++] = ' ';
			else if (*p == '%' && end - p >= 3 &&
			    isxdigit((unsigned char)p[1]) &&
			    isxdigit((unsigned char)p[2])) {
				hi = isdigit((unsigned char)p[1]) ? p[1] - '0' :
				    tolower((unsigned char)p[1]) - 'a' + 10;
				lo = isdigit((unsigned char)p[2]) ? p[2] - '0' :
				    tolower((unsigned char)p[2]) - 'a' + 10;
				if (hi == 0 && lo == 0) {
					out[0] = '\0';
					return;
				}
				out[o++] = hi * 16 + lo;
				p += 2;
			} else
				out[o++] = *p;
		}
		out[o] = '\0';
		return;
	}
}

/*
 * An e-mail address as a person would type it, checked as
 * autoconfig.cgi(8) checks it, and taken in lower case.
 */
static int
parse_address(const struct config *c, const char *typed, char *out,
    size_t outlen)
{
	char		 t[MAXLINE], *e, *at, *p;
	const char	*s, *atext = "!#$%&'*+/=?^_`{|}~-";

	for (s = typed; isspace((unsigned char)*s); s++)
		continue;
	if (snprintf(t, sizeof(t), "%s", s) >= (int)sizeof(t))
		return 0;
	for (e = t + strlen(t); e > t && isspace((unsigned char)e[-1]); e--)
		e[-1] = '\0';
	if ((at = strrchr(t, '@')) == NULL || at == t || strlen(t) > 254)
		return 0;
	*at++ = '\0';
	lower(t);
	lower(at);
	if (*at != '\0' && at[strlen(at) - 1] == '.')
		at[strlen(at) - 1] = '\0';
	if (strlen(t) > 64)
		return 0;
	for (p = t; *p != '\0'; p++) {
		if (*p == '.') {
			if (p == t || p[1] == '\0' || p[1] == '.')
				return 0;
		} else if (!isalnum((unsigned char)*p) &&
		    strchr(atext, *p) == NULL)
			return 0;
		if ((unsigned char)*p >= 0x80)
			return 0;
	}
	if (!domain_served(c, at))
		return 0;
	if (snprintf(out, outlen, "%s@%s", t, at) >= (int)outlen)
		return 0;
	return 1;
}

/*
 * Whether a new password will do: UTF-8, no control characters, at
 * least MINCHARS characters and at most MAXBYTES bytes, and neither the
 * current one nor the address. piwakawaka-passwd(8) checks the same.
 */
static int
new_ok(const char *pw, const char *cur, const char *addr, const char **why)
{
	const unsigned char	*p;
	size_t			 chars = 0;

	*why = "Please choose a new password that is not your address or "
	    "your password now.";
	if (strcmp(pw, cur) == 0 || strcasecmp(pw, addr) == 0)
		return 0;
	*why = "The new password can only have letters, numbers, spaces and "
	    "punctuation in it.";
	if (!utf8_valid(pw))
		return 0;
	for (p = (const unsigned char *)pw; *p != '\0'; p++) {
		if (*p < 0x20 || *p == 0x7f ||
		    (*p == 0xc2 && p[1] >= 0x80 && p[1] <= 0x9f))
			return 0;
		if ((*p & 0xc0) != 0x80)
			chars++;
	}
	*why = "The new password needs at least 12 letters, numbers or "
	    "other characters.";
	if (chars < MINCHARS)
		return 0;
	*why = "That new password is too long. Please choose a shorter one.";
	if (strlen(pw) > MAXBYTES)
		return 0;
	return 1;
}

/*
 * A line from dovecot, without its LF, from a buffer that holds what
 * has been read and not yet used. Returns its length, or -1 on error,
 * timeout or end of file.
 */
static ssize_t
readline(int fd, char *line, size_t linelen, char *buf, size_t *have)
{
	struct pollfd	 pfd;
	char		*nl;
	ssize_t		 n;
	size_t		 len;

	for (;;) {
		if ((nl = memchr(buf, '\n', *have)) != NULL) {
			len = nl - buf;
			if (len >= linelen)
				return -1;
			memcpy(line, buf, len);
			line[len] = '\0';
			*have -= len + 1;
			memmove(buf, nl + 1, *have);
			return len;
		}
		if (*have == MAXLINE * 4)
			return -1;
		pfd.fd = fd;
		pfd.events = POLLIN;
		if (poll(&pfd, 1, AUTH_TIMEOUT) != 1)
			return -1;
		if ((n = read(fd, buf + *have, MAXLINE * 4 - *have)) <= 0)
			return -1;
		*have += n;
	}
}

/*
 * Asks dovecot whether this is the address's password, by its
 * authentication protocol (version 1), with PLAIN. Returns 1 for yes,
 * 0 for no, -1 if dovecot could not be asked or could not say.
 */
static int
check_auth(const char *addr, const char *pw, const char *rip)
{
	struct sockaddr_un	 sun;
	unsigned char		 plain[1024];
	char			 resp[1400], line[MAXLINE * 4], buf[MAXLINE * 4];
	char			*cmd = NULL;
	size_t			 have = 0, alen, plen;
	int			 fd, n, ret = -1, done = 0;

	alen = strlen(addr);
	plen = strlen(pw);
	if (alen + plen + 2 > sizeof(plain))
		return 0;
	plain[0] = '\0';
	memcpy(plain + 1, addr, alen);
	plain[1 + alen] = '\0';
	memcpy(plain + 2 + alen, pw, plen);
	/*
	 * EVP_EncodeBlock ends the encoding with a NUL; this does not rely
	 * on it. 1024 bytes encode to 1368, so the buffer has room.
	 */
	n = EVP_EncodeBlock((unsigned char *)resp, plain,
	    (int)(alen + plen + 2));
	if (n < 0 || (size_t)n >= sizeof(resp)) {
		explicit_bzero(plain, sizeof(plain));
		return -1;
	}
	resp[n] = '\0';
	explicit_bzero(plain, sizeof(plain));

	memset(&sun, 0, sizeof(sun));
	sun.sun_family = AF_UNIX;
	if (strlcpy(sun.sun_path, authsock, sizeof(sun.sun_path)) >=
	    sizeof(sun.sun_path))
		goto done;
	if ((fd = socket(AF_UNIX, SOCK_STREAM, 0)) == -1)
		goto done;
	if (connect(fd, (struct sockaddr *)&sun, sizeof(sun)) == -1)
		goto close;
	if (dprintf(fd, "VERSION\t1\t2\nCPID\t%ld\n", (long)getpid()) < 0)
		goto close;
	/* The server's handshake: VERSION, MECH, SPID, CUID, COOKIE, DONE. */
	while (!done) {
		if (readline(fd, line, sizeof(line), buf, &have) == -1)
			goto close;
		if (strncmp(line, "VERSION\t", 8) == 0 &&
		    strncmp(line, "VERSION\t1\t", 10) != 0)
			goto close;
		done = strcmp(line, "DONE") == 0;
	}
	n = asprintf(&cmd, "AUTH\t1\tPLAIN\tservice=piwakawaka%s%s\tsecured"
	    "\tresp=%s\n", rip[0] != '\0' ? "\trip=" : "", rip, resp);
	explicit_bzero(resp, sizeof(resp));
	if (n == -1)
		goto close;
	if (write(fd, cmd, n) != n)
		goto close;
	if (readline(fd, line, sizeof(line), buf, &have) == -1)
		goto close;
	if (strcmp(line, "OK\t1") == 0 || strncmp(line, "OK\t1\t", 5) == 0)
		ret = 1;
	else if ((strcmp(line, "FAIL\t1") == 0 ||
	    strncmp(line, "FAIL\t1\t", 7) == 0) &&
	    strstr(line, "\tcode=temp_fail") == NULL)
		ret = 0;
close:
	if (cmd != NULL) {
		explicit_bzero(cmd, strlen(cmd));
		free(cmd);
	}
	close(fd);
done:
	explicit_bzero(resp, sizeof(resp));
	explicit_bzero(buf, sizeof(buf));
	return ret;
}

/*
 * Seals the request to root's key and leaves it in the spool, under a
 * name that starts with a dot until it is whole, since
 * piwakawaka-passwd(8) skips those. Returns 1 if it is there.
 */
static int
spool(const unsigned char *pk, const char *addr, const char *cur,
    const char *new)
{
	unsigned char	 name[16], *sealed = NULL;
	char		 hex[33], tmp[PATH_MAX], path[PATH_MAX];
	char		*req = NULL;
	size_t		 sealedlen, i;
	int		 fd, n, ok = 0;

	/* Five NUL-terminated fields; no field can hold a NUL. */
	n = asprintf(&req, "piwakawaka 1%c%lld%c%s%c%s%c%s", '\0',
	    (long long)time(NULL), '\0', addr, '\0', cur, '\0', new);
	if (n == -1)
		return 0;
	if (!seal(pk, (unsigned char *)req, (size_t)n + 1, &sealed,
	    &sealedlen))
		goto done;
	if (RAND_bytes(name, sizeof(name)) != 1)
		goto done;
	for (i = 0; i < sizeof(name); i++)
		snprintf(hex + 2 * i, 3, "%02x", name[i]);
	snprintf(tmp, sizeof(tmp), "%s/.%s", spooldir, hex);
	snprintf(path, sizeof(path), "%s/%s", spooldir, hex);
	if ((fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW,
	    0600)) == -1)
		goto done;
	if (write(fd, sealed, sealedlen) != (ssize_t)sealedlen ||
	    fsync(fd) == -1) {
		close(fd);
		unlink(tmp);
		goto done;
	}
	close(fd);
	if (rename(tmp, path) == -1) {
		unlink(tmp);
		goto done;
	}
	ok = 1;
done:
	explicit_bzero(req, (size_t)n + 1);
	free(req);
	free(sealed);
	return ok;
}

static void
page(struct buf *b, const struct config *c, const char *title,
    const struct buf *body)
{
	buf_puts(b, "<!doctype html>\n<html lang=\"en\">\n<head>\n"
	    "<meta charset=\"utf-8\">\n"
	    "<meta name=\"viewport\" content=\"width=device-width, "
	    "initial-scale=1\">\n"
	    "<meta name=\"robots\" content=\"noindex\">\n<title>");
	buf_esc(b, title);
	buf_puts(b, "</title>\n<link rel=\"stylesheet\" href=\"/style.css\">\n"
	    "</head>\n<body>\n<main>\n");
	buf_add(b, body->p, body->len);
	buf_puts(b, "\n");
	if (c->help[0] != '\0') {
		buf_puts(b, "<p class=\"muted\">Stuck? <a href=\"");
		buf_esc(b, c->help);
		buf_puts(b, "\">Ask for help</a>.</p>");
	}
	buf_puts(b, "\n</main>\n</body>\n</html>\n");
}

static void
form_page(struct buf *b, const struct config *c, const char *domain,
    const char *error, const char *typed)
{
	struct buf	 body = { NULL, 0, 0 };

	buf_puts(&body, "<h1>Change your password</h1>\n<p>For your ");
	buf_esc(&body, domain);
	buf_puts(&body, " e-mail. You will need the password you use now.</p>\n"
	    "<p>The new password starts to work a minute or two after you\n"
	    "change it. Until then, keep using the one you have now.</p>\n");
	if (error[0] != '\0') {
		buf_puts(&body, "<p><strong>");
		buf_esc(&body, error);
		buf_puts(&body, "</strong></p>\n");
	}
	buf_puts(&body, "<form method=\"post\" action=\"/password\">\n"
	    "<label for=\"address\">Your e-mail address</label>\n"
	    "<input type=\"email\" id=\"address\" name=\"address\" required\n"
	    " autocomplete=\"username\" autocapitalize=\"none\" "
	    "spellcheck=\"false\"\n placeholder=\"you@");
	buf_esc(&body, domain);
	buf_puts(&body, "\" value=\"");
	buf_esc(&body, typed);
	buf_puts(&body, "\">\n"
	    "<label for=\"current\">Your password now</label>\n"
	    "<input type=\"password\" id=\"current\" name=\"current\" required\n"
	    " autocomplete=\"current-password\">\n"
	    "<label for=\"new\">New password</label>\n"
	    "<input type=\"password\" id=\"new\" name=\"new\" required\n"
	    " autocomplete=\"new-password\" minlength=\"12\">\n"
	    "<label for=\"again\">New password again</label>\n"
	    "<input type=\"password\" id=\"again\" name=\"again\" required\n"
	    " autocomplete=\"new-password\" minlength=\"12\">\n"
	    "<p class=\"muted\">At least 12 characters. A few ordinary words "
	    "in a row,\nwith spaces between them, make a good one that is "
	    "easy to type.</p>\n"
	    "<button type=\"submit\">Change my password</button>\n</form>\n"
	    "<p class=\"muted\"><a href=\"/\">Back to the start</a></p>");
	page(b, c, "Change your password", &body);
	free(body.p);
}

/* When dovecot or the spool cannot be reached: nothing has changed. */
static void
trouble(const struct config *c)
{
	struct buf	 b = { NULL, 0, 0 }, body = { NULL, 0, 0 };

	buf_puts(&body, "<h1>Something went wrong</h1>\n"
	    "<p>Your password has not been changed. Please try again in a "
	    "while.</p>");
	page(&b, c, "Something went wrong", &body);
	respond(503, HTML, &b, NULL);
}

int
main(void)
{
	struct config	 c;
	struct buf	 b = { NULL, 0, 0 }, body = { NULL, 0, 0 };
	unsigned char	 pk[SEAL_KEYLEN], ip[16];
	const char	*method, *path, *why, *ra;
	char		 host[300], *p, *e, form[MAXBODY + 1], typed[MAXLINE];
	char		 addr[MAXLINE], cur[MAXLINE], new[MAXLINE];
	char		 again[MAXLINE], rip[INET6_ADDRSTRLEN], keypath[PATH_MAX];
	long long	 len;
	size_t		 got;
	ssize_t		 n;
	int		 r;

#ifdef PIWAKAWAKA_TESTING
	if (getenv("PIWAKAWAKA_ETC") != NULL)
		etcdir = getenv("PIWAKAWAKA_ETC");
	if (getenv("PIWAKAWAKA_AUTH") != NULL)
		authsock = getenv("PIWAKAWAKA_AUTH");
	if (getenv("PIWAKAWAKA_SPOOL") != NULL)
		spooldir = getenv("PIWAKAWAKA_SPOOL");
#endif
	method = getenv("REQUEST_METHOD");
	head = method != NULL && strcmp(method, "HEAD") == 0;
	/*
	 * rename(2) of the finished request in the spool counts as reading
	 * its old name, so it needs rpath, to the end, and "r" on the
	 * spool. The spool's own mode, 0730, still keeps the CGI from
	 * listing it.
	 */
	if (unveil(etcdir, "r") == -1 || unveil(authsock, "rw") == -1 ||
	    unveil(spooldir, "rwc") == -1 ||
	    pledge("stdio rpath wpath cpath unix", NULL) == -1)
		respond(500, TEXT, NULL, "Cannot pledge\n");

	load_config(&c);
	load_domains(&c);
	snprintf(keypath, sizeof(keypath), "%s/seal.pub", etcdir);
	if (!seal_readkey(keypath, pk))
		badconf("cannot read seal.pub");

	if (method == NULL || (!head && strcmp(method, "GET") != 0 &&
	    strcmp(method, "POST") != 0))
		respond(405, TEXT, NULL, "Method not allowed\n");

	/* The mail domain itself; httpd(8) sends only /password here. */
	if ((p = getenv("HTTP_HOST")) == NULL ||
	    snprintf(host, sizeof(host), "%s", p) >= (int)sizeof(host))
		respond(404, TEXT, NULL, "Not found\n");
	lower(host);
	if ((p = strrchr(host, ':')) != NULL && p[1] != '\0' &&
	    strspn(p + 1, "0123456789") == strlen(p + 1))
		*p = '\0';
	if (host[0] != '\0' && host[strlen(host) - 1] == '.')
		host[strlen(host) - 1] = '\0';
	if (!domain_served(&c, host))
		respond(404, TEXT, NULL, "Not found\n");
	if ((path = getenv("PATH_INFO")) == NULL ||
	    strcmp(path, "/password") != 0)
		respond(404, TEXT, NULL, "Not found\n");

	if (strcmp(method, "POST") != 0) {
		form_page(&b, &c, host, "", "");
		respond(200, HTML, &b, NULL);
	}

	/* The form, whole, and no bigger than it could honestly be. */
	if ((p = getenv("CONTENT_LENGTH")) == NULL || *p == '\0' ||
	    strspn(p, "0123456789") != strlen(p) || strlen(p) > 6)
		respond(400, TEXT, NULL, "Bad request\n");
	len = strtoll(p, &e, 10);
	if (len > MAXBODY)
		respond(413, TEXT, NULL, "Too large\n");
	for (got = 0; got < (size_t)len; got += n)
		if ((n = read(STDIN_FILENO, form + got, len - got)) <= 0)
			respond(400, TEXT, NULL, "Bad request\n");
	form[got] = '\0';

	form_get(form, "address", typed, sizeof(typed));
	form_get(form, "current", cur, sizeof(cur));
	form_get(form, "new", new, sizeof(new));
	form_get(form, "again", again, sizeof(again));
	explicit_bzero(form, sizeof(form));
	if (!utf8_valid(typed))
		typed[0] = '\0';
	for (p = typed; isspace((unsigned char)*p); p++)
		continue;

	why = NULL;
	if (*p == '\0' || cur[0] == '\0' || new[0] == '\0' ||
	    again[0] == '\0')
		why = "Please fill in all four boxes.";
	else if (!parse_address(&c, typed, addr, sizeof(addr))) {
		buf_printf(&body, "That doesn't look like an address that %s "
		    "looks after. Check it for typing mistakes.", c.name);
		why = body.p;
	} else if (strcmp(new, again) != 0)
		why = "The two new passwords are not the same. Please type "
		    "them again.";
	else if (new_ok(new, cur, addr, &why))
		why = NULL;
	if (why != NULL) {
		explicit_bzero(cur, sizeof(cur));
		explicit_bzero(new, sizeof(new));
		explicit_bzero(again, sizeof(again));
		if (strlen(typed) > 254)
			typed[0] = '\0';
		form_page(&b, &c, host, why, typed);
		respond(400, HTML, &b, NULL);
	}
	explicit_bzero(again, sizeof(again));

	/* Only an address, so that nothing odd goes to dovecot. */
	rip[0] = '\0';
	if ((ra = getenv("REMOTE_ADDR")) != NULL &&
	    (inet_pton(AF_INET, ra, ip) == 1 ||
	    inet_pton(AF_INET6, ra, ip) == 1) && strlen(ra) < sizeof(rip))
		strlcpy(rip, ra, sizeof(rip));

	r = check_auth(addr, cur, rip);
	if (r == -1) {
		explicit_bzero(cur, sizeof(cur));
		explicit_bzero(new, sizeof(new));
		trouble(&c);
	}
	if (r == 0) {
		explicit_bzero(cur, sizeof(cur));
		explicit_bzero(new, sizeof(new));
		form_page(&b, &c, host, "That address and password do not go "
		    "together. Check them for typing mistakes, and try again.",
		    typed);
		respond(400, HTML, &b, NULL);
	}
	r = spool(pk, addr, cur, new);
	explicit_bzero(cur, sizeof(cur));
	explicit_bzero(new, sizeof(new));
	if (!r)
		trouble(&c);

	buf_puts(&body, "<h1>Done</h1>\n<p>Your new password for <code>");
	buf_esc(&body, addr);
	buf_puts(&body, "</code> will work in a minute or two. Until then, the "
	    "one you\nused before still does.</p>\n"
	    "<p>After that, each of your phones and computers will say that "
	    "your\npassword is wrong, or ask for it. Type the new one in "
	    "there.</p>\n"
	    "<p>You will also get an e-mail to say that the password has "
	    "changed.</p>\n"
	    "<p class=\"muted\"><a href=\"/\">Back to the start</a></p>");
	page(&b, &c, "Password changed", &body);
	respond(200, HTML, &b, NULL);
}
