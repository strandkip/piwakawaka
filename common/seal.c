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

#include <sys/types.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <openssl/evp.h>
#include <openssl/rand.h>

#include "seal.h"

static const char LABEL[] = "piwakawaka seal 1";

static int
derive(EVP_PKEY *mine, const unsigned char *theirs, const unsigned char *epk,
    const unsigned char *pk, unsigned char *key)
{
	EVP_PKEY	*peer;
	EVP_PKEY_CTX	*ctx = NULL;
	EVP_MD_CTX	*md = NULL;
	unsigned char	 shared[SEAL_KEYLEN];
	size_t		 len = sizeof(shared);
	int		 ok = 0;

	if ((peer = EVP_PKEY_new_raw_public_key(EVP_PKEY_X25519, NULL, theirs,
	    SEAL_KEYLEN)) == NULL)
		return 0;
	if ((ctx = EVP_PKEY_CTX_new(mine, NULL)) == NULL ||
	    EVP_PKEY_derive_init(ctx) != 1 ||
	    EVP_PKEY_derive_set_peer(ctx, peer) != 1 ||
	    EVP_PKEY_derive(ctx, shared, &len) != 1 || len != SEAL_KEYLEN)
		goto done;
	if ((md = EVP_MD_CTX_new()) == NULL ||
	    EVP_DigestInit_ex(md, EVP_sha256(), NULL) != 1 ||
	    EVP_DigestUpdate(md, LABEL, sizeof(LABEL) - 1) != 1 ||
	    EVP_DigestUpdate(md, shared, sizeof(shared)) != 1 ||
	    EVP_DigestUpdate(md, epk, SEAL_KEYLEN) != 1 ||
	    EVP_DigestUpdate(md, pk, SEAL_KEYLEN) != 1 ||
	    EVP_DigestFinal_ex(md, key, NULL) != 1)
		goto done;
	ok = 1;
done:
	explicit_bzero(shared, sizeof(shared));
	EVP_MD_CTX_free(md);
	EVP_PKEY_CTX_free(ctx);
	EVP_PKEY_free(peer);
	return ok;
}

/* Seals pt to the public key pk. Returns 1, with *out to be freed. */
int
seal(const unsigned char *pk, const unsigned char *pt, size_t ptlen,
    unsigned char **out, size_t *outlen)
{
	EVP_PKEY	*eph = NULL;
	EVP_PKEY_CTX	*kctx = NULL;
	EVP_CIPHER_CTX	*c = NULL;
	unsigned char	 key[32], *o = NULL, *epk;
	size_t		 len = SEAL_KEYLEN;
	int		 n, ok = 0;

	if (ptlen > 65536 || (o = malloc(ptlen + SEAL_OVERHEAD)) == NULL)
		return 0;
	memcpy(o, SEAL_MAGIC, 4);
	epk = o + 4;
	if ((kctx = EVP_PKEY_CTX_new_id(EVP_PKEY_X25519, NULL)) == NULL ||
	    EVP_PKEY_keygen_init(kctx) != 1 ||
	    EVP_PKEY_keygen(kctx, &eph) != 1 ||
	    EVP_PKEY_get_raw_public_key(eph, epk, &len) != 1 ||
	    len != SEAL_KEYLEN)
		goto done;
	if (!derive(eph, pk, epk, pk, key))
		goto done;
	if (RAND_bytes(o + 4 + SEAL_KEYLEN, 12) != 1)
		goto done;
	if ((c = EVP_CIPHER_CTX_new()) == NULL ||
	    EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), NULL, key,
	    o + 4 + SEAL_KEYLEN) != 1 ||
	    EVP_EncryptUpdate(c, NULL, &n, o, 4 + SEAL_KEYLEN) != 1 ||
	    EVP_EncryptUpdate(c, o + SEAL_HEADLEN, &n, pt, (int)ptlen) != 1 ||
	    (size_t)n != ptlen ||
	    EVP_EncryptFinal_ex(c, o + SEAL_HEADLEN + n, &n) != 1 || n != 0 ||
	    EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16,
	    o + SEAL_HEADLEN + ptlen) != 1)
		goto done;
	*out = o;
	*outlen = ptlen + SEAL_OVERHEAD;
	o = NULL;
	ok = 1;
done:
	explicit_bzero(key, sizeof(key));
	free(o);
	EVP_CIPHER_CTX_free(c);
	EVP_PKEY_CTX_free(kctx);
	EVP_PKEY_free(eph);
	return ok;
}

/*
 * Opens what seal() made, with the private key sk. Returns 1, with *pt
 * to be cleared and freed and NUL-terminated beyond *ptlen; 0 for
 * anything that is not a sealed request to this key, unaltered.
 */
int
unseal(const unsigned char *sk, const unsigned char *in, size_t inlen,
    unsigned char **pt, size_t *ptlen)
{
	EVP_PKEY	*me = NULL;
	EVP_CIPHER_CTX	*c = NULL;
	unsigned char	 key[32], pk[SEAL_KEYLEN], tag[16], *p = NULL;
	size_t		 len = SEAL_KEYLEN, n;
	int		 m, ok = 0;

	if (inlen < SEAL_OVERHEAD || inlen > 65536 + SEAL_OVERHEAD ||
	    memcmp(in, SEAL_MAGIC, 4) != 0)
		return 0;
	n = inlen - SEAL_OVERHEAD;
	if ((p = malloc(n + 1)) == NULL)
		return 0;
	if ((me = EVP_PKEY_new_raw_private_key(EVP_PKEY_X25519, NULL, sk,
	    SEAL_KEYLEN)) == NULL ||
	    EVP_PKEY_get_raw_public_key(me, pk, &len) != 1 ||
	    len != SEAL_KEYLEN)
		goto done;
	if (!derive(me, in + 4, in + 4, pk, key))
		goto done;
	memcpy(tag, in + inlen - 16, 16);
	if ((c = EVP_CIPHER_CTX_new()) == NULL ||
	    EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), NULL, key,
	    in + 4 + SEAL_KEYLEN) != 1 ||
	    EVP_DecryptUpdate(c, NULL, &m, in, 4 + SEAL_KEYLEN) != 1 ||
	    EVP_DecryptUpdate(c, p, &m, in + SEAL_HEADLEN, (int)n) != 1 ||
	    (size_t)m != n ||
	    EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, tag) != 1 ||
	    EVP_DecryptFinal_ex(c, p + m, &m) != 1)
		goto done;
	p[n] = '\0';
	*pt = p;
	*ptlen = n;
	p = NULL;
	ok = 1;
done:
	explicit_bzero(key, sizeof(key));
	if (p != NULL) {
		explicit_bzero(p, n + 1);
		free(p);
	}
	EVP_CIPHER_CTX_free(c);
	EVP_PKEY_free(me);
	return ok;
}

/* A new key pair, raw. */
int
seal_keygen(unsigned char *sk, unsigned char *pk)
{
	EVP_PKEY	*k = NULL;
	EVP_PKEY_CTX	*ctx;
	size_t		 len;
	int		 ok = 0;

	if ((ctx = EVP_PKEY_CTX_new_id(EVP_PKEY_X25519, NULL)) == NULL)
		return 0;
	if (EVP_PKEY_keygen_init(ctx) == 1 && EVP_PKEY_keygen(ctx, &k) == 1 &&
	    (len = SEAL_KEYLEN, EVP_PKEY_get_raw_private_key(k, sk, &len)) == 1 &&
	    len == SEAL_KEYLEN &&
	    (len = SEAL_KEYLEN, EVP_PKEY_get_raw_public_key(k, pk, &len)) == 1 &&
	    len == SEAL_KEYLEN)
		ok = 1;
	EVP_PKEY_free(k);
	EVP_PKEY_CTX_free(ctx);
	return ok;
}

void
seal_hex(const unsigned char *k, char *out)
{
	static const char	 hex[] = "0123456789abcdef";
	int			 i;

	for (i = 0; i < SEAL_KEYLEN; i++) {
		out[2 * i] = hex[k[i] >> 4];
		out[2 * i + 1] = hex[k[i] & 0x0f];
	}
	out[2 * SEAL_KEYLEN] = '\0';
}

/* A key file: one line of 64 lowercase hexadecimal digits. */
int
seal_readkey(const char *path, unsigned char *k)
{
	FILE	*f;
	char	 line[2 * SEAL_KEYLEN + 3];
	int	 i, hi, lo, ok;

	if ((f = fopen(path, "r")) == NULL)
		return 0;
	ok = fgets(line, sizeof(line), f) != NULL;
	fclose(f);
	if (!ok)
		return 0;
	line[strcspn(line, "\n")] = '\0';
	if (strlen(line) != 2 * SEAL_KEYLEN ||
	    strspn(line, "0123456789abcdef") != 2 * SEAL_KEYLEN)
		ok = 0;
	for (i = 0; ok && i < SEAL_KEYLEN; i++) {
		hi = line[2 * i] <= '9' ? line[2 * i] - '0' :
		    line[2 * i] - 'a' + 10;
		lo = line[2 * i + 1] <= '9' ? line[2 * i + 1] - '0' :
		    line[2 * i + 1] - 'a' + 10;
		k[i] = hi * 16 + lo;
	}
	explicit_bzero(line, sizeof(line));
	return ok;
}
