// fp_crypto_openssl.c - fp_crypto.h over OpenSSL, for the tests on the build host only
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "fp_crypto.h"

#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <string.h>

int
fpc_random(void *buf, size_t n)
{
	return RAND_bytes(buf, (int)n) == 1 ? 0 : -1;
}

void
fpc_sha1(const struct fpc_iov *v, int count, uint8_t out[20])
{
	SHA_CTX c;

	SHA1_Init(&c);
	for (int i = 0; i < count; i++)
		SHA1_Update(&c, v[i].p, v[i].n);
	SHA1_Final(out, &c);
}

void
fpc_hmac_sha1(const uint8_t key[20], const struct fpc_iov *v, int count, uint8_t out[20])
{
	HMAC_CTX *c = HMAC_CTX_new();
	unsigned int n = 20;

	HMAC_Init_ex(c, key, 20, EVP_sha1(), NULL);
	for (int i = 0; i < count; i++)
		HMAC_Update(c, v[i].p, v[i].n);
	HMAC_Final(c, out, &n);
	HMAC_CTX_free(c);
}

int
fpc_aes_cbc(int encrypt, const uint8_t key[16], const uint8_t iv[16], const void *in, size_t n, void *out)
{
	EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
	int a = 0, b = 0, ok;

	if (n % 16 != 0)
		return -1;
	ok = EVP_CipherInit_ex(c, EVP_aes_128_cbc(), NULL, key, iv, encrypt) == 1 && EVP_CIPHER_CTX_set_padding(c, 0) == 1 &&
	    EVP_CipherUpdate(c, out, &a, in, (int)n) == 1 && EVP_CipherFinal_ex(c, (uint8_t *)out + a, &b) == 1 &&
	    (size_t)(a + b) == n;
	EVP_CIPHER_CTX_free(c);
	return ok ? 0 : -1;
}
