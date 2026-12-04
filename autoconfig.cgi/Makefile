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

PROG=	autoconfig.cgi
MAN=	autoconfig.cgi.8
BINDIR=	/var/piwakawaka/autoconfig/cgi-bin
MANDIR=	/usr/local/man/man

# slowcgi(8) runs it chrooted to /var/piwakawaka/autoconfig, which has
# no shared libraries.
LDSTATIC=	${STATIC}
LDADD+=		-lcrypto
DPADD+=		${LIBCRYPTO}

CFLAGS+=	-Wall -Wextra -Wstrict-prototypes -Wmissing-prototypes
CFLAGS+=	-Wmissing-declarations -Wshadow -Wpointer-arith -Wcast-qual
CFLAGS+=	-Wsign-compare

# The front door's text is door.html, made into C by mkdoor.awk.
CFLAGS+=	-I${.OBJDIR}
CLEANFILES+=	door.h
autoconfig.cgi.o: door.h
door.h: ${.CURDIR}/door.html ${.CURDIR}/mkdoor.awk
	awk -f ${.CURDIR}/mkdoor.awk ${.CURDIR}/door.html >$@.tmp
	mv -f $@.tmp $@

# The chroot, beside any other piwakawaka part's under /var/piwakawaka:
# root's, with an etc that only _piwakawaka may read, which
# piwakawaka(8) fills.
beforeinstall:
.if empty(DESTDIR)
	@id _piwakawaka >/dev/null 2>&1 || { \
		echo "There is no _piwakawaka user: see README.md."; exit 1; }
	${INSTALL} -d -o root -g wheel -m 0755 /var/piwakawaka \
	    /var/piwakawaka/autoconfig /var/piwakawaka/autoconfig/cgi-bin
	${INSTALL} -d -o root -g _piwakawaka -m 0750 \
	    /var/piwakawaka/autoconfig/etc
.else
	${INSTALL} -d ${DESTDIR}${BINDIR} ${DESTDIR}${MANDIR}8
.endif

.include <bsd.prog.mk>
