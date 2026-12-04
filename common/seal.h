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
 * Sealed requests, from password.cgi(8) to piwakawaka-passwd(8).
 *
 * The CGI holds only the public half of an X25519 key pair; root holds
 * the private half. Each request is sealed to the public key with a
 * fresh key pair of the CGI's own, so that nothing the CGI keeps, and
 * nothing in the spool, can be read without root's key:
 *
 *   "PWK1" | ephemeral public key (32) | nonce (12) | ciphertext | tag (16)
 *
 * The AES-256-GCM key is SHA-256 of a label, the shared secret, the
 * ephemeral public key and the recipient's public key. The first 36
 * bytes are authenticated too.
 */

#define SEAL_KEYLEN	32
#define SEAL_MAGIC	"PWK1"
#define SEAL_HEADLEN	(4 + SEAL_KEYLEN + 12)
#define SEAL_OVERHEAD	(SEAL_HEADLEN + 16)

int	seal(const unsigned char *, const unsigned char *, size_t,
	    unsigned char **, size_t *);
int	unseal(const unsigned char *, const unsigned char *, size_t,
	    unsigned char **, size_t *);
int	seal_keygen(unsigned char *, unsigned char *);
int	seal_readkey(const char *, unsigned char *);
void	seal_hex(const unsigned char *, char *);
