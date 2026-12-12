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
 * pwtool: stand-ins and helpers for the password tests, never
 * installed. Linux or OpenBSD.
 *
 *   pwtool hash PASSWORD          a bcrypt hash, as smtpctl encrypt
 *   pwtool check PASSWORD HASH    exit 0 if they match
 *   pwtool unseal KEYFILE FILE    a sealed request, a field a line
 *   pwtool seal PUBFILE           seals standard input
 *   pwtool auth SOCKET USERS LOG  a stand-in for dovecot's auth-client
 *                                 socket; USERS is "address TAB
 *                                 password" lines, LOG gets each AUTH
 *                                 line without its resp=
 *   pwtool lock DIR CMD [ARG ...] runs CMD with DIR locked, as a
 *                                 run of piwakawaka-passwd locks it
 */

#include <sys/types.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <sys/un.h>

#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <openssl/evp.h>

#ifdef __OpenBSD__
#include <pwd.h>
#else
#include <crypt.h>
#endif

#include "seal.h"

static int
check(const char *pw, const char *hash)
{
#ifdef __OpenBSD__
	return crypt_checkpass(pw, hash) == 0;
#else
	const char	*h = crypt(pw, hash);

	return h != NULL && strcmp(h, hash) == 0;
#endif
}

static int
known(const char *users, const char *addr, const char *pw)
{
	FILE	*f;
	char	 line[1024], *tab;
	int	 ok = 0;

	if ((f = fopen(users, "r")) == NULL)
		return 0;
	while (fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\n")] = '\0';
		if ((tab = strchr(line, '\t')) == NULL)
			continue;
		*tab++ = '\0';
		if (strcmp(line, addr) == 0 && strcmp(tab, pw) == 0)
			ok = 1;
	}
	fclose(f);
	return ok;
}

static void
serve(int c, const char *users, const char *log)
{
	FILE		*in, *out, *lf;
	char		 line[8192], *resp, *e;
	unsigned char	 dec[8192];
	int		 n;

	in = fdopen(c, "r");
	out = fdopen(dup(c), "w");
	if (in == NULL || out == NULL)
		return;
	/* Dovecot 2.4 waits for the client's VERSION before its own. */
	if (fgets(line, sizeof(line), in) == NULL ||
	    strncmp(line, "VERSION\t1\t", 10) != 0)
		goto done;
	fprintf(out, "VERSION\t1\t2\nMECH\tPLAIN\tplaintext\nMECH\tLOGIN\t"
	    "plaintext\nSPID\t4242\nCUID\t1\nCOOKIE\t"
	    "0123456789abcdef0123456789abcdef\nDONE\n");
	fflush(out);
	while (fgets(line, sizeof(line), in) != NULL) {
		line[strcspn(line, "\n")] = '\0';
		if (strncmp(line, "AUTH\t", 5) != 0)
			continue;
		if ((resp = strstr(line, "\tresp=")) == NULL)
			break;
		*resp = '\0';
		resp += 6;
		if ((lf = fopen(log, "a")) != NULL) {
			fprintf(lf, "%s\n", line);
			fclose(lf);
		}
		n = EVP_DecodeBlock(dec, (unsigned char *)resp, strlen(resp));
		if (n < 3)
			break;
		/* EVP_DecodeBlock counts the padding as bytes. */
		for (e = resp + strlen(resp); e > resp && e[-1] == '='; e--)
			n--;
		dec[n] = '\0';
		/* authzid NUL authcid NUL password */
		e = (char *)dec + strlen((char *)dec) + 1;
		if (strcmp(e, "temp@example.org") == 0)
			fprintf(out, "FAIL\t1\tuser=%s\tcode=temp_fail\n", e);
		else if (known(users, e, e + strlen(e) + 1))
			fprintf(out, "OK\t1\tuser=%s\n", e);
		else
			fprintf(out, "FAIL\t1\tuser=%s\n", e);
		fflush(out);
		break;
	}
done:
	fclose(in);
	fclose(out);
}

int
main(int argc, char *argv[])
{
	struct sockaddr_un	 sun;
	unsigned char		 k[SEAL_KEYLEN], buf[70000], *out, *p;
	size_t			 n, outlen;
	int			 s, c;

	if (argc >= 4 && strcmp(argv[1], "lock") == 0) {
		pid_t	pid;
		int	fd, st;

		if ((fd = open(argv[2], O_RDONLY | O_DIRECTORY)) == -1 ||
		    flock(fd, LOCK_EX) == -1)
			return 1;
		switch (pid = fork()) {
		case -1:
			return 1;
		case 0:
			close(fd);	/* the lock stays, with this process */
			execv(argv[3], argv + 3);
			_exit(127);
		}
		if (waitpid(pid, &st, 0) == -1 || !WIFEXITED(st))
			return 1;
		return WEXITSTATUS(st);
	}
	if (argc == 3 && strcmp(argv[1], "hash") == 0) {
#ifdef __OpenBSD__
		char	h[128];

		if (crypt_newhash(argv[2], "bcrypt,4", h, sizeof(h)) != 0)
			return 1;
		puts(h);
#else
		puts(crypt(argv[2], crypt_gensalt("$2b$", 4, NULL, 0)));
#endif
		return 0;
	}
	if (argc == 4 && strcmp(argv[1], "check") == 0)
		return !check(argv[2], argv[3]);
	if (argc == 4 && strcmp(argv[1], "unseal") == 0) {
		FILE	*f;

		if (!seal_readkey(argv[2], k) || (f = fopen(argv[3], "r")) ==
		    NULL)
			return 1;
		n = fread(buf, 1, sizeof(buf), f);
		fclose(f);
		if (!unseal(k, buf, n, &out, &outlen))
			return 1;
		for (p = out; p < out + outlen; p += strlen((char *)p) + 1)
			puts((char *)p);
		free(out);
		return 0;
	}
	if (argc == 3 && strcmp(argv[1], "seal") == 0) {
		if (!seal_readkey(argv[2], k))
			return 1;
		n = fread(buf, 1, sizeof(buf), stdin);
		if (!seal(k, buf, n, &out, &outlen))
			return 1;
		fwrite(out, 1, outlen, stdout);
		free(out);
		return 0;
	}
	if (argc == 5 && strcmp(argv[1], "auth") == 0) {
		signal(SIGPIPE, SIG_IGN);
		memset(&sun, 0, sizeof(sun));
		sun.sun_family = AF_UNIX;
		strncpy(sun.sun_path, argv[2], sizeof(sun.sun_path) - 1);
		unlink(argv[2]);
		if ((s = socket(AF_UNIX, SOCK_STREAM, 0)) == -1 ||
		    bind(s, (struct sockaddr *)&sun, sizeof(sun)) == -1 ||
		    listen(s, 5) == -1)
			return 1;
		while ((c = accept(s, NULL, NULL)) != -1)
			serve(c, argv[3], argv[4]);
		return 1;
	}
	fprintf(stderr, "usage: see pwtool.c\n");
	return 64;
}
