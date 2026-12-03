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

NOPROG=	yes
MAN=	piwakawaka.8 piwakawaka.conf.5
BINDIR=	/usr/local/sbin
MANDIR=	/usr/local/man/man
EXAMPLEDIR=	/usr/local/share/examples/piwakawaka

.if !empty(DESTDIR)
beforeinstall:
	${INSTALL} -d ${DESTDIR}${BINDIR} ${DESTDIR}${MANDIR}5 \
	    ${DESTDIR}${MANDIR}8
.endif

afterinstall:
	${INSTALL} ${INSTALL_COPY} -o ${BINOWN} -g ${BINGRP} -m ${BINMODE} \
	    ${.CURDIR}/piwakawaka.sh ${DESTDIR}${BINDIR}/piwakawaka
	${INSTALL} -d ${DESTDIR}${EXAMPLEDIR}
	${INSTALL} ${INSTALL_COPY} -o ${SHAREOWN} -g ${SHAREGRP} \
	    -m ${SHAREMODE} ${.CURDIR}/../piwakawaka.conf \
	    ${.CURDIR}/../httpd.conf ${DESTDIR}${EXAMPLEDIR}
.if empty(DESTDIR)
	@if [ ! -f /etc/piwakawaka.conf ]; then \
		echo "${INSTALL} -o root -g wheel -m 0644 piwakawaka.conf /etc"; \
		${INSTALL} -o root -g wheel -m 0644 \
		    ${.CURDIR}/../piwakawaka.conf /etc/piwakawaka.conf; \
	fi
.endif

.include <bsd.prog.mk>
