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
 * autoconfig.cgi: piwakawaka's front door, and mail account
 * autoconfiguration.
 *
 * slowcgi(8) runs it as _piwakawaka, chrooted to
 * /var/piwakawaka/autoconfig, where piwakawaka(8) has put its settings,
 * the list of mail domains and, if there is one, the certificate and
 * key that sign Apple profiles. For each mail domain D it answers on
 * three names (decision 0003):
 *
 *   D             /                        the front door
 *                 /setup                   the form
 *                 /setup?address=&name=    how to add that account
 *                 /profile?address=&name=  the Apple profile
 *                 /.well-known/autoconfig/mail/config-v1.1.xml
 *                 /style.css
 *   autoconfig.D  /mail/config-v1.1.xml    Thunderbird's file
 *                 /records                 the DNS records D needs
 *                 /, /setup, /profile      redirected to D
 *   ua-auto-config.D
 *                 /.well-known/user-agent-configuration.json
 *
 * Paths for people are on D itself; the other two names are for mail
 * programs, which look for them there. httpd(8) sends D's /password to
 * another program.
 *
 * Every address in a served domain gets the same answer, whether or not
 * it has an account: the pages must not tell anyone which accounts
 * exist. Nothing is logged or kept.
 *
 * Only TLS from the start is offered, IMAP on 993 and submission on
 * 465 (RFC 8314): it is the one arrangement every format here can
 * express, PACC included.
 */

#include <sys/types.h>
#include <sys/stat.h>

#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/pkcs7.h>
#include <openssl/x509.h>

#ifndef __dead
#define __dead	__attribute__((__noreturn__))
#endif

/*
 * Off OpenBSD, for the tests, pledge(2) and unveil(2) do nothing. The
 * tests build with -DPIWAKAWAKA_TESTING, which lets the environment
 * name the settings directory; release builds read only ETCDIR.
 */
#ifndef __OpenBSD__
#define pledge(promises, execpromises)	0
#define unveil(path, permissions)	0
#endif

/* As the program sees it, inside its chroot. */
#define ETCDIR		"/etc"

#define IMAP_PORT	993
#define SUBMIT_PORT	465
#define MAXDOMAINS	1000
#define MAXLINE		1024
#define MAXNAME		64

struct buf {
	char	*p;
	size_t	 len, cap;
};

struct config {
	char	 name[256];
	char	 shortname[256];
	char	 imap[256];
	char	 submit[256];
	char	 prefix[256];
	char	 help[256];
	char	*domains[MAXDOMAINS];
	size_t	 ndomains;
};

struct address {
	char	 full[256];
	char	*domain;	/* points into full */
};

enum device { APPLE, ANDROID, WINDOWS, OTHER };

/*
 * The front door's text, from door.html, which mkdoor.awk turns into
 * door.h at build time: runs of text and the places where a setting or
 * the domain goes.
 */
enum part_kind { P_END, P_TEXT, P_DOMAIN, P_NAME, P_HELP, P_IFHELP,
    P_ENDIF };

struct part {
	enum part_kind	 kind;
	const char	*text;
};

#include "door.h"

static const char	*etcdir = ETCDIR;
static int		 head;

static const char STYLE[] =
":root {\n"
"\tcolor-scheme: light dark;\n"
"\t--fg: #1d1d1f; --bg: #fafaf8; --muted: #5f5f66; --line: #d8d8d4;\n"
"\t--accent: #1f5f8b; --accent-fg: #ffffff; --box: #ffffff;\n"
"}\n"
"@media (prefers-color-scheme: dark) {\n"
"\t:root {\n"
"\t\t--fg: #ececec; --bg: #161618; --muted: #a0a0a8; --line: #3a3a3e;\n"
"\t\t--accent: #7cb8e4; --accent-fg: #0d1a24; --box: #202024;\n"
"\t}\n"
"}\n"
"* { box-sizing: border-box; }\n"
"body {\n"
"\tmargin: 0; padding: 0 16px; background: var(--bg); color: var(--fg);\n"
"\tfont: 17px/1.5 -apple-system, BlinkMacSystemFont, \"Segoe UI\",\n"
"\t    Roboto, sans-serif;\n"
"}\n"
"main { max-width: 34rem; margin: 2.5rem auto 4rem; }\n"
"h1 { font-size: 1.6rem; line-height: 1.25; margin: 0 0 1rem; }\n"
"h2 { font-size: 1.15rem; margin: 2rem 0 0.5rem; }\n"
"section h2 { margin-top: 1rem; }\n"
"h3 { font-size: 1rem; margin: 1.25rem 0 0.25rem; }\n"
"p, li { margin: 0.5rem 0; }\n"
".muted { color: var(--muted); font-size: 0.95rem; }\n"
"label { display: block; font-weight: 600; margin: 1.25rem 0 0.35rem; }\n"
"input[type=email], input[type=text], input[type=password] {\n"
"\twidth: 100%; padding: 0.7rem 0.8rem; font: inherit; color: inherit;\n"
"\tbackground: var(--box); border: 1px solid var(--line);\n"
"\tborder-radius: 10px;\n"
"}\n"
".button, button {\n"
"\tdisplay: inline-block; margin-top: 1.25rem; padding: 0.8rem 1.4rem;\n"
"\tfont: inherit; font-weight: 600; text-decoration: none;\n"
"\tcolor: var(--accent-fg); background: var(--accent); border: 0;\n"
"\tborder-radius: 999px; cursor: pointer;\n"
"}\n"
"section {\n"
"\tmargin: 1.5rem 0; padding: 0.25rem 1.25rem 1rem;\n"
"\tbackground: var(--box); border: 1px solid var(--line);\n"
"\tborder-radius: 14px;\n"
"}\n"
"details { margin-top: 2rem; }\n"
"summary { cursor: pointer; font-weight: 600; }\n"
"table { border-collapse: collapse; margin: 0.75rem 0; width: 100%; }\n"
"th, td {\n"
"\ttext-align: left; padding: 0.35rem 0.5rem 0.35rem 0;\n"
"\tborder-bottom: 1px solid var(--line); vertical-align: top;\n"
"}\n"
"code { font-size: 0.95em; overflow-wrap: anywhere; }\n"
"a { color: var(--accent); }\n";

static void	 badconf(const char *, ...)
		    __attribute__((__format__ (printf, 1, 2)));
static void	 buf_add(struct buf *, const char *, size_t);
static void	 buf_esc(struct buf *, const char *);
static void	 buf_formenc(struct buf *, const char *);
static void	 buf_printf(struct buf *, const char *, ...)
		    __attribute__((__format__ (printf, 2, 3)));
static void	 buf_puts(struct buf *, const char *);
static void	 clean_name(char *);
static enum device device_of(const char *);
static int	 domain_served(const struct config *, const char *);
static int	 is_domain(const char *);
static void	 load_config(struct config *);
static void	 load_domains(struct config *);
static void	 lower(char *);
static __dead void redirect(const char *, const char *, const char *);
static void	 page(struct buf *, const struct config *, const char *,
		    const struct buf *, int);
static int	 parse_address(const struct config *, const char *,
		    struct address *);
static void	 query_get(const char *, const char *, char *, size_t);
static __dead void respond(int, const char *, const struct buf *,
		    const char *);
static void	 sha256(const void *, size_t, unsigned char *);
static int	 sign_profile(struct buf *);
static int	 utf8_valid(const char *);
static size_t	 utf8_len(const char *);
static void	 utf8_cut(char *, size_t);
static void	 uuid_for(const char *, char *);

static void	 apple_section(struct buf *, const struct address *,
		    const char *, int);
static void	 autoconfig_xml(struct buf *, const struct config *,
		    const char *);
static void	 automatic_section(struct buf *, const struct address *,
		    enum device);
static void	 json_str(struct buf *, const char *);
static void	 manual(struct buf *, const struct config *,
		    const struct address *);
static void	 plist_int(struct buf *, const char *, int);
static void	 plist_key(struct buf *, const char *, const char *);
static void	 plist_true(struct buf *, const char *);
static void	 door_page(struct buf *, const struct config *, const char *);
static void	 render(struct buf *, const struct part *,
		    const struct config *, const char *, int);
static void	 form_page(struct buf *, const struct config *, const char *,
		    const char *, const char *);
static void	 mobileconfig(struct buf *, const struct config *,
		    const struct address *, const char *);
static void	 pacc_json(struct buf *, const struct config *);
static void	 pacc_record(const struct buf *, char *, size_t);
static void	 records(struct buf *, const struct config *, const char *);
static void	 setup_page(struct buf *, const struct config *,
		    const struct address *, const char *, enum device, int);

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

/* Escaped for XML and HTML text and attribute values. */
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
 * The reply, as slowcgi(8) wants it: a Status line, the headers, a
 * blank line and, unless this is a HEAD request, the body.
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
	case 301:
		reason = "Moved Permanently";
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
	default:
		reason = "Internal Server Error";
		break;
	}
	len = body != NULL ? body->len : strlen(text);
	printf("Status: %d %s\r\n"
	    "Content-Type: %s\r\n"
	    "Content-Length: %zu\r\n"
	    "Content-Security-Policy: default-src 'none'; style-src 'self'; "
	    "form-action 'self'; base-uri 'none'; frame-ancestors 'none'\r\n"
	    "X-Content-Type-Options: nosniff\r\n"
	    "Referrer-Policy: no-referrer\r\n"
	    "Strict-Transport-Security: max-age=31536000\r\n",
	    status, reason, type, len);
	if (status == 405)
		printf("Allow: GET, HEAD\r\n");
	printf("\r\n");
	if (!head)
		fwrite(body != NULL ? body->p : text, 1, len, stdout);
	fflush(stdout);
	exit(0);
}

/* Extra headers go into the reply's type line, after a CRLF. */
#define CACHE(t, age)	t "\r\nCache-Control: max-age=" #age
#define NOSTORE(t)	t "\r\nCache-Control: no-store"
#define TEXT		"text/plain; charset=utf-8"
#define HTML		"text/html; charset=utf-8"

/*
 * Sends the visitor to the same path and query on https://domain. The
 * domain is one of ours and the path one of a few fixed ones; a query
 * with anything in it but printable ASCII, which httpd(8) would not
 * pass anyway, is dropped rather than put into a header.
 */
static __dead void
redirect(const char *domain, const char *path, const char *q)
{
	char		 type[2048];
	const char	*p;

	for (p = q; *p != '\0'; p++)
		if ((unsigned char)*p <= 0x20 || (unsigned char)*p >= 0x7f)
			break;
	if (*p != '\0' || strlen(q) > 1024)
		q = "";
	snprintf(type, sizeof(type), NOSTORE(TEXT) "\r\n"
	    "Location: https://%s%s%s%s", domain, path, q[0] != '\0' ? "?" : "",
	    q);
	respond(301, type, NULL, "Moved\n");
}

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
	respond(500, NOSTORE(TEXT), &b, NULL);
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
		/* Overlong, surrogate and out-of-range forms. */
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

/* Characters, counted as JavaScript would: astral ones count twice. */
static size_t
utf8_len(const char *s)
{
	const unsigned char	*p = (const unsigned char *)s;
	size_t			 n = 0;

	for (; *p != '\0'; p++)
		if ((*p & 0xc0) != 0x80)
			n += *p >= 0xf0 ? 2 : 1;
	return n;
}

/* Cuts a valid UTF-8 string to at most max characters, as above. */
static void
utf8_cut(char *s, size_t max)
{
	unsigned char	*p = (unsigned char *)s;
	size_t		 n = 0, w;

	for (; *p != '\0'; p++) {
		if ((*p & 0xc0) == 0x80)
			continue;
		w = *p >= 0xf0 ? 2 : 1;
		if (n + w > max) {
			*p = '\0';
			return;
		}
		n += w;
	}
}

/*
 * The settings, piwakawaka.conf(5): one per line, a keyword and its
 * value. piwakawaka(8) has checked and copied them here; this checks
 * again, since a reply built from bad settings would be worse than
 * none.
 */
static void
load_config(struct config *c)
{
	FILE	*f;
	char	 path[PATH_MAX], line[MAXLINE], *k, *v, *e, *dst;
	size_t	 n = 0, max;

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
		max = 200;
		if (strcmp(k, "name") == 0) {
			dst = c->name;
			max = 60;
		} else if (strcmp(k, "short-name") == 0) {
			dst = c->shortname;
			max = 20;
		} else if (strcmp(k, "imap") == 0)
			dst = c->imap;
		else if (strcmp(k, "submission") == 0)
			dst = c->submit;
		else if (strcmp(k, "profile-prefix") == 0)
			dst = c->prefix;
		else if (strcmp(k, "help") == 0)
			dst = c->help;
		else if (strcmp(k, "certificate") == 0 ||
		    strcmp(k, "key") == 0)
			continue;	/* for piwakawaka(8) */
		else if (strcmp(k, "mail-from") == 0 ||
		    strcmp(k, "mail-cc") == 0)
			continue;	/* for piwakawaka-passwd(8) */
		else
			badconf("line %zu: unknown setting: %s", n, k);
		if (*dst != '\0')
			badconf("line %zu: %s given twice", n, k);
		/* PACC's limits (draft-ietf-mailmaint-pacc-05, 4.4.1). */
		if (utf8_len(v) > max)
			badconf("line %zu: %s: longer than %zu characters",
			    n, k, max);
		if (snprintf(dst, 256, "%s", v) >= 256)
			badconf("line %zu: %s: too long", n, k);
	}
	if (ferror(f))
		badconf("cannot read piwakawaka.conf");
	fclose(f);
	if (c->name[0] == '\0')
		badconf("no name");
	if (c->shortname[0] == '\0')
		snprintf(c->shortname, sizeof(c->shortname), "%s", c->name);
	if (utf8_len(c->shortname) > 20)
		badconf("short-name: longer than 20 characters");
	lower(c->imap);
	lower(c->submit);
	if (!is_domain(c->imap))
		badconf("imap: expected a host name");
	if (!is_domain(c->submit))
		badconf("submission: expected a host name");
	if (!is_domain(c->prefix))
		badconf("profile-prefix: expected reverse-DNS form");
}

/*
 * The mail domains, one per line, as piwakawaka(8) found them in the
 * logins in smtpd(8)'s passwd table.
 */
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
 * One value from the query string, decoded, as URLSearchParams would:
 * the first of that name, '+' as a space. Anything that does not fit,
 * or decodes to a NUL, is taken as empty.
 */
static void
query_get(const char *q, const char *name, char *out, size_t outlen)
{
	const char	*p, *end;
	size_t		 nlen = strlen(name), o;
	int		 hi, lo;

	out[0] = '\0';
	if (q == NULL)
		return;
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
 * An e-mail address as a person would type it, checked: the plain form
 * only, no quoted local parts or comments, in a served domain. Logins
 * are compared exactly, and people type capitals where the account has
 * none, so it is taken in lower case.
 */
static int
parse_address(const struct config *c, const char *typed, struct address *a)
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
	/* dot-atom: atext runs, separated by single dots. */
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
	if (snprintf(a->full, sizeof(a->full), "%s@%s", t, at) >=
	    (int)sizeof(a->full))
		return 0;
	a->domain = strchr(a->full, '@') + 1;
	return 1;
}

/* A display name: printable, trimmed, at most 64 characters. */
static void
clean_name(char *s)
{
	unsigned char	*r, *w;
	char		*e;

	if (!utf8_valid(s)) {
		s[0] = '\0';
		return;
	}
	for (r = w = (unsigned char *)s; *r != '\0'; r++) {
		if (*r < 0x20 || *r == 0x7f)
			continue;
		if (*r == 0xc2 && r[1] >= 0x80 && r[1] <= 0x9f) {
			r++;
			continue;
		}
		*w++ = *r;
	}
	*w = '\0';
	for (r = (unsigned char *)s; *r == ' '; r++)
		continue;
	memmove(s, r, strlen((char *)r) + 1);
	for (e = s + strlen(s); e > s && e[-1] == ' '; e--)
		e[-1] = '\0';
	utf8_cut(s, MAXNAME);
}

static enum device
device_of(const char *ua)
{
	if (ua == NULL)
		return OTHER;
	if (strstr(ua, "iPhone") != NULL || strstr(ua, "iPad") != NULL ||
	    strstr(ua, "iPod") != NULL || strstr(ua, "Macintosh") != NULL ||
	    strstr(ua, "Mac OS X") != NULL)
		return APPLE;
	if (strstr(ua, "Android") != NULL)
		return ANDROID;
	if (strstr(ua, "Windows") != NULL)
		return WINDOWS;
	return OTHER;
}

static void
sha256(const void *p, size_t n, unsigned char *md)
{
	if (!EVP_Digest(p, n, md, NULL, EVP_sha256(), NULL))
		respond(500, NOSTORE(TEXT), NULL, "Cannot hash\n");
}

/* A name-based UUID, version 8 (RFC 9562, section 5.8), from SHA-256. */
static void
uuid_for(const char *name, char *out)
{
	static const char	 hex[] = "0123456789ABCDEF";
	unsigned char		 md[EVP_MAX_MD_SIZE];
	char			*o = out;
	int			 i;

	sha256(name, strlen(name), md);
	md[6] = (md[6] & 0x0f) | 0x80;
	md[8] = (md[8] & 0x3f) | 0x80;
	for (i = 0; i < 16; i++) {
		if (i == 4 || i == 6 || i == 8 || i == 10)
			*o++ = '-';
		*o++ = hex[md[i] >> 4];
		*o++ = hex[md[i] & 0x0f];
	}
	*o = '\0';
}

/*
 * Thunderbird's autoconfig file, config-v1.1.xml, as described in
 * draft-ietf-mailmaint-autoconfig. %EMAILADDRESS% is filled in by the
 * client, so one file serves every account in the domain.
 */
static void
autoconfig_xml(struct buf *b, const struct config *c, const char *domain)
{
	int	 i;

	buf_puts(b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
	    "<clientConfig version=\"1.1\">\n  <emailProvider id=\"");
	buf_esc(b, domain);
	buf_puts(b, "\">\n    <domain>");
	buf_esc(b, domain);
	buf_puts(b, "</domain>\n    <displayName>");
	buf_esc(b, c->name);
	buf_puts(b, "</displayName>\n    <displayShortName>");
	buf_esc(b, c->shortname);
	buf_puts(b, "</displayShortName>\n");
	for (i = 0; i < 2; i++) {
		buf_puts(b, i == 0 ? "    <incomingServer type=\"imap\">\n" :
		    "    <outgoingServer type=\"smtp\">\n");
		buf_puts(b, "      <hostname>");
		buf_esc(b, i == 0 ? c->imap : c->submit);
		buf_printf(b, "</hostname>\n"
		    "      <port>%d</port>\n"
		    "      <socketType>SSL</socketType>\n"
		    "      <authentication>password-cleartext</authentication>\n"
		    "      <username>%%EMAILADDRESS%%</username>\n",
		    i == 0 ? IMAP_PORT : SUBMIT_PORT);
		buf_puts(b, i == 0 ? "    </incomingServer>\n" :
		    "    </outgoingServer>\n");
	}
	buf_puts(b, "  </emailProvider>\n</clientConfig>\n");
}

static void
json_str(struct buf *b, const char *s)
{
	buf_puts(b, "\"");
	for (; *s != '\0'; s++) {
		if (*s == '"' || *s == '\\')
			buf_puts(b, "\\");
		buf_add(b, s, 1);
	}
	buf_puts(b, "\"");
}

/*
 * PACC, draft-ietf-mailmaint-pacc-05: a JSON document vouched for by a
 * TXT record at _ua-auto-config.DOMAIN holding its SHA-256. Its bytes
 * must not change between the request and the digest in DNS, so it is
 * built from the settings alone, the same way every time. It leaves out
 * info/help: that contact is for client developers, not users.
 */
static void
pacc_json(struct buf *b, const struct config *c)
{
	buf_puts(b, "{\n  \"protocols\": {\n    \"imap\": {\n      \"host\": ");
	json_str(b, c->imap);
	buf_puts(b, "\n    },\n    \"submit\": {\n      \"host\": ");
	json_str(b, c->submit);
	buf_puts(b, "\n    }\n  },\n  \"authentication\": {\n"
	    "    \"password\": true\n  },\n  \"info\": {\n"
	    "    \"provider\": {\n      \"name\": ");
	json_str(b, c->name);
	if (strcmp(c->shortname, c->name) != 0) {
		buf_puts(b, ",\n      \"shortName\": ");
		json_str(b, c->shortname);
	}
	buf_puts(b, "\n    }\n  }\n}\n");
}

static void
pacc_record(const struct buf *json, char *out, size_t outlen)
{
	unsigned char	 md[EVP_MAX_MD_SIZE], b64[64];

	sha256(json->p, json->len, md);
	EVP_EncodeBlock(b64, md, 32);
	snprintf(out, outlen, "v=UAAC1; a=sha256; d=%s", b64);
}

/*
 * The DNS records a mail domain needs, in zone file form: the PACC
 * digest, and RFC 6186 SRV records, which some clients read instead of
 * fetching anything.
 */
static void
records(struct buf *b, const struct config *c, const char *domain)
{
	struct buf	 json = { NULL, 0, 0 };
	char		 txt[128];
	const char	*none[] = { "_imap", "_pop3", "_pop3s" };
	size_t		 i;

	pacc_json(&json, c);
	pacc_record(&json, txt, sizeof(txt));
	free(json.p);
	buf_printf(b, "; Mail client autoconfiguration for %s\n"
	    "; Both names must lead here: autoconfig.%s and "
	    "ua-auto-config.%s\n", domain, domain, domain);
	buf_printf(b, "_ua-auto-config.%s.\tTXT\t\"%s\"\n", domain, txt);
	buf_printf(b, "_imaps._tcp.%s.\tSRV\t0 1 %d %s.\n", domain,
	    IMAP_PORT, c->imap);
	buf_printf(b, "_submissions._tcp.%s.\tSRV\t0 1 %d %s.\n", domain,
	    SUBMIT_PORT, c->submit);
	/*
	 * RFC 6186, section 3.4: a target of "." means not offered.
	 * Submission with STARTTLS on 587 may well be offered too, but is
	 * left unmentioned, so that clients take TLS from the start.
	 */
	for (i = 0; i < sizeof(none) / sizeof(none[0]); i++)
		buf_printf(b, "%s._tcp.%s.\tSRV\t0 0 0 .\n", none[i], domain);
}

/*
 * An Apple configuration profile (.mobileconfig) that adds one mail
 * account. It holds no password: the device asks for it while
 * installing. The identifiers and UUIDs come from the address, so that
 * a profile installed again replaces the old account instead of adding
 * a second one.
 */
static void
plist_key(struct buf *b, const char *k, const char *s)
{
	buf_printf(b, "\t\t\t<key>%s</key>\n\t\t\t<string>", k);
	buf_esc(b, s);
	buf_puts(b, "</string>\n");
}

static void
plist_int(struct buf *b, const char *k, int v)
{
	buf_printf(b, "\t\t\t<key>%s</key>\n\t\t\t<integer>%d</integer>\n",
	    k, v);
}

static void
plist_true(struct buf *b, const char *k)
{
	buf_printf(b, "\t\t\t<key>%s</key>\n\t\t\t<true/>\n", k);
}

static void
mobileconfig(struct buf *b, const struct config *c, const struct address *a,
    const char *name)
{
	unsigned char	 md[EVP_MAX_MD_SIZE];
	char		 top[512], acct[600], uuid[40];

	sha256(a->full, strlen(a->full), md);
	snprintf(top, sizeof(top), "%s.mail.%02x%02x%02x%02x%02x%02x%02x%02x",
	    c->prefix, md[0], md[1], md[2], md[3], md[4], md[5], md[6], md[7]);
	snprintf(acct, sizeof(acct), "%s.account", top);

	buf_puts(b, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
	    "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
	    "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
	    "<plist version=\"1.0\">\n<dict>\n"
	    "\t<key>PayloadContent</key>\n\t<array>\n\t\t<dict>\n");
	plist_key(b, "PayloadType", "com.apple.mail.managed");
	plist_int(b, "PayloadVersion", 1);
	plist_key(b, "PayloadIdentifier", acct);
	uuid_for(acct, uuid);
	plist_key(b, "PayloadUUID", uuid);
	plist_key(b, "PayloadDisplayName", a->full);
	plist_key(b, "EmailAccountType", "EmailTypeIMAP");
	plist_key(b, "EmailAccountDescription", a->full);
	/* The sender's name on outgoing mail; without one, Mail asks. */
	if (name[0] != '\0')
		plist_key(b, "EmailAccountName", name);
	plist_key(b, "EmailAddress", a->full);
	plist_key(b, "IncomingMailServerHostName", c->imap);
	plist_int(b, "IncomingMailServerPortNumber", IMAP_PORT);
	plist_true(b, "IncomingMailServerUseSSL");
	plist_key(b, "IncomingMailServerAuthentication", "EmailAuthPassword");
	plist_key(b, "IncomingMailServerUsername", a->full);
	plist_key(b, "OutgoingMailServerHostName", c->submit);
	plist_int(b, "OutgoingMailServerPortNumber", SUBMIT_PORT);
	plist_true(b, "OutgoingMailServerUseSSL");
	plist_key(b, "OutgoingMailServerAuthentication", "EmailAuthPassword");
	plist_key(b, "OutgoingMailServerUsername", a->full);
	plist_true(b, "OutgoingPasswordSameAsIncomingPassword");
	buf_puts(b, "\t\t</dict>\n\t</array>\n"
	    "\t<key>PayloadDisplayName</key>\n\t<string>");
	buf_esc(b, c->shortname);
	buf_puts(b, " (");
	buf_esc(b, a->full);
	buf_puts(b, ")</string>\n\t<key>PayloadDescription</key>\n"
	    "\t<string>Adds the e-mail account ");
	buf_esc(b, a->full);
	buf_puts(b, " to Mail.</string>\n\t<key>PayloadOrganization</key>\n"
	    "\t<string>");
	buf_esc(b, c->name);
	buf_puts(b, "</string>\n\t<key>PayloadIdentifier</key>\n\t<string>");
	buf_esc(b, top);
	uuid_for(top, uuid);
	buf_printf(b, "</string>\n\t<key>PayloadType</key>\n"
	    "\t<string>Configuration</string>\n"
	    "\t<key>PayloadUUID</key>\n\t<string>%s</string>\n"
	    "\t<key>PayloadVersion</key>\n\t<integer>1</integer>\n"
	    "\t<key>PayloadRemovalDisallowed</key>\n\t<false/>\n"
	    "</dict>\n</plist>\n", uuid);
}

/*
 * Signs the profile, if piwakawaka(8) has put a certificate and key
 * here: CMS SignedData with the profile inside, in DER, as Apple's
 * devices take it, and as `openssl smime -sign -nodetach -outform der`
 * makes it. Without them the profile goes unsigned. Returns 1 if
 * signed, 0 if there is nothing to sign with; anything else that goes
 * wrong is a 500, since a profile that should have been signed and is
 * not would be quietly worse.
 */
static int
sign_profile(struct buf *b)
{
	char		 crt[PATH_MAX], key[PATH_MAX];
	BIO		*in = NULL, *out = NULL;
	FILE		*f;
	X509		*cert = NULL, *x;
	EVP_PKEY	*pkey = NULL;
	STACK_OF(X509)	*chain = NULL;
	PKCS7		*p7 = NULL;
	char		*der;
	long		 len;

	snprintf(crt, sizeof(crt), "%s/signing.crt", etcdir);
	snprintf(key, sizeof(key), "%s/signing.key", etcdir);
	if ((f = fopen(crt, "r")) == NULL) {
		if (errno == ENOENT && access(key, F_OK) == -1 &&
		    errno == ENOENT)
			return 0;
		badconf("cannot read signing.crt");
	}
	if ((cert = PEM_read_X509(f, NULL, NULL, NULL)) == NULL)
		badconf("signing.crt: no certificate");
	if ((chain = sk_X509_new_null()) == NULL)
		badconf("out of memory");
	while ((x = PEM_read_X509(f, NULL, NULL, NULL)) != NULL)
		if (!sk_X509_push(chain, x))
			badconf("out of memory");
	ERR_clear_error();
	fclose(f);
	if ((f = fopen(key, "r")) == NULL)
		badconf("cannot read signing.key");
	if ((pkey = PEM_read_PrivateKey(f, NULL, NULL, NULL)) == NULL)
		badconf("signing.key: no key");
	fclose(f);
	if (!X509_check_private_key(cert, pkey))
		badconf("signing.key does not match signing.crt");

	if ((in = BIO_new_mem_buf(b->p, (int)b->len)) == NULL ||
	    (out = BIO_new(BIO_s_mem())) == NULL)
		badconf("out of memory");
	if ((p7 = PKCS7_sign(cert, pkey, chain, in, PKCS7_BINARY)) == NULL ||
	    i2d_PKCS7_bio(out, p7) != 1)
		badconf("cannot sign the profile");
	len = BIO_get_mem_data(out, &der);
	b->len = 0;
	buf_add(b, der, len);

	PKCS7_free(p7);
	BIO_free(in);
	BIO_free(out);
	EVP_PKEY_free(pkey);
	X509_free(cert);
	sk_X509_pop_free(chain, X509_free);
	return 1;
}

/*
 * The pages people see: a form asking for their address, and a page
 * telling them, in words without IMAP or port numbers in them, how to
 * add the account to whatever they are using. No JavaScript, no
 * cookies, nothing fetched from anywhere else.
 */
static void
page(struct buf *b, const struct config *c, const char *title,
    const struct buf *body, int help)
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
	if (help && c->help[0] != '\0') {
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
	char		 title[512];

	buf_puts(&body, "<h1>Set up your ");
	buf_esc(&body, domain);
	buf_puts(&body, " e-mail</h1>\n"
	    "<p>Type your e-mail address, and this page will tell you how "
	    "to add it\nto your phone, tablet or computer.</p>\n");
	if (error[0] != '\0') {
		buf_puts(&body, "<p><strong>");
		buf_esc(&body, error);
		buf_puts(&body, "</strong></p>");
	}
	buf_puts(&body, "<form method=\"get\" action=\"/setup\">\n"
	    "<label for=\"address\">Your e-mail address</label>\n"
	    "<input type=\"email\" id=\"address\" name=\"address\" required\n"
	    " autocomplete=\"email\" autocapitalize=\"none\" "
	    "spellcheck=\"false\"\n placeholder=\"you@");
	buf_esc(&body, domain);
	buf_puts(&body, "\" value=\"");
	buf_esc(&body, typed);
	buf_puts(&body, "\">\n"
	    "<label for=\"name\">Your name <span class=\"muted\">(optional)"
	    "</span></label>\n"
	    "<input type=\"text\" id=\"name\" name=\"name\" "
	    "autocomplete=\"name\"\n maxlength=\"64\">\n"
	    "<p class=\"muted\">Your name is what people see when you send "
	    "them mail.</p>\n"
	    "<button type=\"submit\">Show me how</button>\n</form>");
	snprintf(title, sizeof(title), "Set up your e-mail: %s", c->name);
	page(b, c, title, &body, 1);
	free(body.p);
}

/*
 * Puts parts from door.h into b, with the domain and settings, escaped
 * for HTML if esc is set, and leaves out what needs help when there is
 * none.
 */
static void
render(struct buf *b, const struct part *p, const struct config *c,
    const char *domain, int esc)
{
	const char	*v;
	int		 skip = 0;

	for (; p->kind != P_END; p++) {
		v = NULL;
		switch (p->kind) {
		case P_IFHELP:
			skip = c->help[0] == '\0';
			continue;
		case P_ENDIF:
			skip = 0;
			continue;
		case P_TEXT:
			if (!skip)
				buf_puts(b, p->text);
			continue;
		case P_DOMAIN:
			v = domain;
			break;
		case P_NAME:
			v = c->name;
			break;
		case P_HELP:
			v = c->help;
			break;
		case P_END:
			break;
		}
		if (skip || v == NULL)
			continue;
		if (esc)
			buf_esc(b, v);
		else
			buf_puts(b, v);
	}
}

/*
 * The front door: what the service is, and the ways on from here, as
 * door.html has it. It names the domain asked about and nothing else,
 * so that it reads as that domain's own page.
 */
static void
door_page(struct buf *b, const struct config *c, const char *domain)
{
	struct buf	 body = { NULL, 0, 0 }, title = { NULL, 0, 0 };

	render(&body, door_body, c, domain, 1);
	/* page() escapes the title itself; buf_add keeps it terminated. */
	render(&title, door_title, c, domain, 0);
	page(b, c, title.p != NULL ? title.p : "", &body, 0);
	free(body.p);
	free(title.p);
}

/* As URLSearchParams.toString() would: application/x-www-form-urlencoded. */
static void
buf_formenc(struct buf *b, const char *s)
{
	for (; *s != '\0'; s++) {
		if (isalnum((unsigned char)*s) || strchr("*-._", *s) != NULL)
			buf_add(b, s, 1);
		else if (*s == ' ')
			buf_puts(b, "+");
		else
			buf_printf(b, "%%%02X", (unsigned char)*s);
	}
}

static void
apple_section(struct buf *b, const struct address *a, const char *name,
    int signedprofile)
{
	buf_puts(b, "<section>\n<h2>iPhone, iPad or Mac</h2>\n"
	    "<p>Open this page on the device itself, in Safari, then:</p>\n");
	/* It came with the link, which someone else may have written. */
	if (name[0] != '\0') {
		buf_puts(b, "<p>Your mail will say it is from <strong>");
		buf_esc(b, name);
		buf_puts(b, "</strong>.\nIf that is not your name, "
		    "<a href=\"/setup\">start again</a>.</p>\n");
	}
	buf_puts(b, "<ol>\n"
	    "<li>Tap or click the button below. If asked whether to allow "
	    "the\ndownload, say <strong>Allow</strong>.</li>\n"
	    "<li>On an iPhone or iPad, open <strong>Settings</strong>. Near "
	    "the top\nyou will see <strong>Profile Downloaded</strong>: tap "
	    "it. On a Mac, open\n<strong>System Settings</strong> and search "
	    "for\n<strong>Profiles</strong>.</li>\n"
	    "<li>Choose <strong>Install</strong>, and type your e-mail "
	    "password when\nit asks.</li>\n</ol>\n"
	    "<a class=\"button\" href=\"/profile?address=");
	buf_formenc(b, a->full);
	if (name[0] != '\0') {
		buf_puts(b, "&amp;name=");
		buf_formenc(b, name);
	}
	buf_puts(b, "\">Add to this device</a>\n");
	if (signedprofile)
		buf_puts(b, "<p class=\"muted\">The profile adds this one "
		    "e-mail account, and you can\nremove it again in the same "
		    "place.</p>\n</section>");
	else
		buf_puts(b, "<p class=\"muted\">Your device may call the "
		    "profile unverified or unsigned.\nThat only means it "
		    "carries no digital signature. It adds this one\ne-mail "
		    "account, and you can remove it again in the same "
		    "place.</p>\n</section>");
}

static void
automatic_section(struct buf *b, const struct address *a, enum device d)
{
	buf_printf(b, "<section>\n<h2>%s</h2>\n<p>In %s, choose to add an "
	    "account, and give it just two\nthings:</p>\n<ul>\n"
	    "<li>your e-mail address, <code>",
	    d == ANDROID ? "Android phone or tablet" :
	    "Thunderbird and most other mail programs",
	    d == ANDROID ? "Thunderbird, or the mail app you already use," :
	    "Thunderbird or another mail program");
	buf_esc(b, a->full);
	buf_puts(b, "</code></li>\n<li>your e-mail password</li>\n</ul>\n"
	    "<p>It should find everything else by itself. If it asks what "
	    "kind of\naccount it is, choose <strong>IMAP</strong>, or "
	    "<strong>Other</strong>\nand then IMAP.</p>\n</section>");
}

static void
manual(struct buf *b, const struct config *c, const struct address *a)
{
	buf_puts(b, "<details>\n<summary>If your mail program asks for "
	    "server settings</summary>\n<p>Copy these in exactly.</p>\n"
	    "<table>\n<tr><th scope=\"row\">User name</th><td><code>");
	buf_esc(b, a->full);
	buf_puts(b, "</code>, for both incoming and outgoing</td></tr>\n"
	    "<tr><th scope=\"row\">Password</th><td>your e-mail password, "
	    "the same for both</td></tr>\n"
	    "<tr><th scope=\"row\">Incoming server</th><td><code>");
	buf_esc(b, c->imap);
	buf_printf(b, "</code>, type IMAP</td></tr>\n"
	    "<tr><th scope=\"row\">Incoming port</th><td><code>%d</code>, "
	    "with SSL/TLS</td></tr>\n"
	    "<tr><th scope=\"row\">Outgoing server</th><td><code>",
	    IMAP_PORT);
	buf_esc(b, c->submit);
	buf_printf(b, "</code>, type SMTP</td></tr>\n"
	    "<tr><th scope=\"row\">Outgoing port</th><td><code>%d</code>, "
	    "with SSL/TLS</td></tr>\n"
	    "<tr><th scope=\"row\">Sign-in method</th><td>normal password"
	    "</td></tr>\n</table>\n</details>", SUBMIT_PORT);
}

static void
setup_page(struct buf *b, const struct config *c, const struct address *a,
    const char *name, enum device d, int signedprofile)
{
	struct buf	 body = { NULL, 0, 0 }, apple = { NULL, 0, 0 },
			 autom = { NULL, 0, 0 };
	char		 title[512];

	apple_section(&apple, a, name, signedprofile);
	automatic_section(&autom, a, d);
	buf_puts(&body, "<h1>Setting up ");
	buf_esc(&body, a->full);
	buf_puts(&body, "</h1>\n<p>Find the device you are using below. You "
	    "will need your e-mail\npassword.</p>\n");
	buf_add(&body, d == APPLE ? apple.p : autom.p,
	    d == APPLE ? apple.len : autom.len);
	buf_puts(&body, "\n");
	buf_add(&body, d == APPLE ? autom.p : apple.p,
	    d == APPLE ? autom.len : apple.len);
	buf_puts(&body, "\n");
	manual(&body, c, a);
	buf_puts(&body, "\n<p class=\"muted\"><a href=\"/setup\">Start again with "
	    "another address</a></p>");
	snprintf(title, sizeof(title), "Set up %s", a->full);
	page(b, c, title, &body, 1);
	free(body.p);
	free(apple.p);
	free(autom.p);
}

int
main(void)
{
	struct config	 c;
	struct address	 a;
	struct buf	 b = { NULL, 0, 0 };
	struct stat	 st;
	const char	*method, *path, *q;
	char		 host[300], *p, *domain, typed[MAXLINE], name[MAXLINE];
	char		 msg[512], type[256], crt[PATH_MAX];
	enum { DOOR, AUTOCONFIG, PACC } name_is;
	int		 signedprofile;

#ifdef PIWAKAWAKA_TESTING
	if (getenv("PIWAKAWAKA_ETC") != NULL)
		etcdir = getenv("PIWAKAWAKA_ETC");
#endif
	method = getenv("REQUEST_METHOD");
	head = method != NULL && strcmp(method, "HEAD") == 0;
	if (unveil(etcdir, "r") == -1 || pledge("stdio rpath", NULL) == -1)
		respond(500, NOSTORE(TEXT), NULL, "Cannot pledge\n");

	load_config(&c);
	load_domains(&c);
	snprintf(crt, sizeof(crt), "%s/signing.crt", etcdir);
	signedprofile = stat(crt, &st) == 0;

	if (method == NULL || (!head && strcmp(method, "GET") != 0))
		respond(405, TEXT, NULL, "Method not allowed\n");

	/* Which served domain the host name is for, and as what. */
	if ((p = getenv("HTTP_HOST")) == NULL ||
	    snprintf(host, sizeof(host), "%s", p) >= (int)sizeof(host))
		respond(404, NOSTORE(TEXT), NULL, "Not found\n");
	lower(host);
	if ((p = strrchr(host, ':')) != NULL && p[1] != '\0' &&
	    strspn(p + 1, "0123456789") == strlen(p + 1))
		*p = '\0';
	if (host[0] != '\0' && host[strlen(host) - 1] == '.')
		host[strlen(host) - 1] = '\0';
	if (strncmp(host, "autoconfig.", 11) == 0) {
		name_is = AUTOCONFIG;
		domain = host + 11;
	} else if (strncmp(host, "ua-auto-config.", 15) == 0) {
		name_is = PACC;
		domain = host + 15;
	} else {
		name_is = DOOR;
		domain = host;
	}
	if (!domain_served(&c, domain))
		respond(404, NOSTORE(TEXT), NULL, "Not found\n");

	if ((path = getenv("PATH_INFO")) == NULL || path[0] == '\0')
		path = "/";
	q = getenv("QUERY_STRING");
	if (q == NULL)
		q = "";

	if (name_is == PACC) {
		if (strcmp(path,
		    "/.well-known/user-agent-configuration.json") != 0)
			respond(404, NOSTORE(TEXT), NULL, "Not found\n");
		if (pledge("stdio", NULL) == -1)
			respond(500, NOSTORE(TEXT), NULL, "Cannot pledge\n");
		pacc_json(&b, &c);
		respond(200, CACHE("application/json", 3600), &b, NULL);
	}
	if (strcmp(path, "/mail/config-v1.1.xml") == 0 ||
	    strcmp(path, "/.well-known/autoconfig/mail/config-v1.1.xml") == 0) {
		autoconfig_xml(&b, &c, domain);
		respond(200, CACHE("text/xml; charset=utf-8", 3600), &b, NULL);
	}
	if (strcmp(path, "/style.css") == 0)
		respond(200, CACHE("text/css; charset=utf-8", 86400), NULL,
		    STYLE);
	if (name_is == AUTOCONFIG && strcmp(path, "/records") == 0) {
		records(&b, &c, domain);
		respond(200, NOSTORE(TEXT), &b, NULL);
	}

	/*
	 * The pages for people live on the domain itself. The form was on
	 * autoconfig.D until decision 0003, so links to it there, query and
	 * all, are sent on.
	 */
	if (name_is == AUTOCONFIG) {
		if (strcmp(path, "/") != 0 && strcmp(path, "/setup") != 0 &&
		    strcmp(path, "/profile") != 0)
			respond(404, NOSTORE(TEXT), NULL, "Not found\n");
		redirect(domain, strcmp(path, "/") == 0 ? "/setup" : path, q);
	}
	if (strcmp(path, "/") == 0) {
		if (pledge("stdio", NULL) == -1)
			respond(500, NOSTORE(TEXT), NULL, "Cannot pledge\n");
		door_page(&b, &c, domain);
		respond(200, HTML, &b, NULL);
	}
	if (strcmp(path, "/setup") == 0 && q[0] == '\0') {
		form_page(&b, &c, domain, "", "");
		respond(200, HTML, &b, NULL);
	}
	if (strcmp(path, "/setup") != 0 && strcmp(path, "/profile") != 0)
		respond(404, NOSTORE(TEXT), NULL, "Not found\n");

	query_get(q, "address", typed, sizeof(typed));
	if (!parse_address(&c, typed, &a)) {
		for (p = typed; isspace((unsigned char)*p); p++)
			continue;
		if (*p == '\0')
			snprintf(msg, sizeof(msg),
			    "Please type your e-mail address.");
		else
			snprintf(msg, sizeof(msg), "That doesn't look like an "
			    "address that %s looks after. Check it for typing "
			    "mistakes.", c.name);
		if (!utf8_valid(typed))
			typed[0] = '\0';
		utf8_cut(typed, 254);
		form_page(&b, &c, domain, msg, typed);
		respond(400, HTML, &b, NULL);
	}
	query_get(q, "name", name, sizeof(name));
	clean_name(name);
	if (strcmp(path, "/setup") == 0) {
		if (pledge("stdio", NULL) == -1)
			respond(500, NOSTORE(TEXT), NULL, "Cannot pledge\n");
		setup_page(&b, &c, &a, name,
		    device_of(getenv("HTTP_USER_AGENT")), signedprofile);
		respond(200, NOSTORE(HTML), &b, NULL);
	}
	mobileconfig(&b, &c, &a, name);
	sign_profile(&b);
	snprintf(type, sizeof(type), "application/x-apple-aspen-config\r\n"
	    "Cache-Control: no-store\r\n"
	    "Content-Disposition: attachment; filename=\"%s.mobileconfig\"",
	    a.domain);
	respond(200, type, &b, NULL);
}
