#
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
#
# POSIX make. `make test` needs only Node.js 22.6 or later, no packages.
# The other targets need `npm ci` first, for wrangler and TypeScript.

.POSIX:

NODE =		node
STRIP =		--experimental-strip-types
TESTFLAGS =	$(STRIP) --test

all: test

# test/ is a directory, so the target needs forcing.
test: FORCE
	$(NODE) $(TESTFLAGS) test/*.test.ts
	sh tools/check-licence .

regress: test

typecheck:
	npx tsc --noEmit

# Bundles the Worker as a deploy would, without deploying it.
build:
	npx wrangler deploy --dry-run --outdir .wrangler/dry-run

check: test typecheck build

dev:
	npx wrangler dev

# From the CONFIG environment variable: the deployment's wrangler
# configuration, and the DNS records each mail domain needs.
deploy.json: FORCE
	$(NODE) $(STRIP) tools/deploy-config.ts > deploy.json

records:
	@$(NODE) $(STRIP) tools/deploy-config.ts records

FORCE:
