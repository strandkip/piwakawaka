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

#	piwakawaka: see README.md.
#
#	make && doas make install	build and install every part
#	make test			run the tests
#	make lint			check the manual pages

SUBDIR=	piwakawaka autoconfig.cgi password.cgi piwakawaka-passwd

test:
	sh ${.CURDIR}/tests/run-tests.sh
	sh ${.CURDIR}/tools/check-licence ${.CURDIR}

lint:
	mandoc -T lint -W warning ${.CURDIR}/piwakawaka/*.[58] \
	    ${.CURDIR}/autoconfig.cgi/*.8 ${.CURDIR}/password.cgi/*.8 \
	    ${.CURDIR}/piwakawaka-passwd/*.8

.include <bsd.subdir.mk>
