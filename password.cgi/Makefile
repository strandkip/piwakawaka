# Copyright (c) 2026 Joe Abley
#
# Permission to use, copy, modify, and distribute this software for any
# purpose with or without fee is hereby granted, provided that the above
# copyright notice and this permission notice appear in all copies.
#
# THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
# WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
# MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
# ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
# WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
# ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
# OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
#
# Where any part of this software is not protected by copyright, the
# author claims no rights in it, and anyone may use, copy, modify and
# distribute it for any purpose without restriction. The disclaimer
# above applies to it too.

PROG=	password.cgi
SRCS=	password.cgi.c seal.c
MAN=	password.cgi.8
BINDIR=	/var/piwakawaka/password/cgi-bin
MANDIR=	/usr/local/man/man

.PATH:	${.CURDIR}/../common
CFLAGS+=	-I${.CURDIR}/../common

# slowcgi(8) runs it chrooted to /var/piwakawaka/password, which has no
# shared libraries.
LDSTATIC=	${STATIC}
LDADD+=		-lcrypto
DPADD+=		${LIBCRYPTO}

CFLAGS+=	-Wall -Wextra -Wstrict-prototypes -Wmissing-prototypes
CFLAGS+=	-Wmissing-declarations -Wshadow -Wpointer-arith -Wcast-qual
CFLAGS+=	-Wsign-compare

# The chroot, beside autoconfig's: root's, with an etc that only
# _piwakawaka_pw may read, which piwakawaka(8) fills; run, where
# dovecot(1) puts its socket; and the spool, where _piwakawaka_pw may
# leave files but not list them, and root takes them.
beforeinstall:
.if empty(DESTDIR)
	@id _piwakawaka_pw >/dev/null 2>&1 || { \
		echo "There is no _piwakawaka_pw user: see docs/setup.md."; \
		exit 1; }
	${INSTALL} -d -o root -g wheel -m 0755 /var/piwakawaka \
	    /var/piwakawaka/password /var/piwakawaka/password/cgi-bin \
	    /var/piwakawaka/password/run
	${INSTALL} -d -o root -g _piwakawaka_pw -m 0750 \
	    /var/piwakawaka/password/etc
	${INSTALL} -d -o root -g _piwakawaka_pw -m 0730 \
	    /var/piwakawaka/password/spool
.else
	${INSTALL} -d ${DESTDIR}${BINDIR} ${DESTDIR}${MANDIR}8
.endif

.include <bsd.prog.mk>
