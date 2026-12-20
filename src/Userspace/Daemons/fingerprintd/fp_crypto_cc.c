// fp_crypto_cc.c - fp_crypto.h over CommonCrypto
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "fp_crypto.h"

#include <CommonCrypto/CommonCrypto.h>
#include <CommonCrypto/CommonRandom.h>
#include <string.h>

int
fpc_random(void *buf, size_t n)
{
	return CCRandomGenerateBytes(buf, n) == kCCSuccess ? 0 : -1;
}

void
fpc_sha1(const struct fpc_iov *v, int count, uint8_t out[20])
{
	CC_SHA1_CTX c;

	CC_SHA1_Init(&c);
	for (int i = 0; i < count; i++)
		CC_SHA1_Update(&c, v[i].p, (CC_LONG)v[i].n);
	CC_SHA1_Final(out, &c);
	fpc_wipe(&c, sizeof(c));
}

void
fpc_hmac_sha1(const uint8_t key[20], const struct fpc_iov *v, int count, uint8_t out[20])
{
	CCHmacContext c;

	CCHmacInit(&c, kCCHmacAlgSHA1, key, 20);
	for (int i = 0; i < count; i++)
		CCHmacUpdate(&c, v[i].p, v[i].n);
	CCHmacFinal(&c, out);
	fpc_wipe(&c, sizeof(c));
}

int
fpc_aes_cbc(int encrypt, const uint8_t key[16], const uint8_t iv[16], const void *in, size_t n, void *out)
{
	size_t done = 0;

	if (n % 16 != 0)
		return -1;
	return CCCrypt(encrypt ? kCCEncrypt : kCCDecrypt, kCCAlgorithmAES, 0, key, 16, iv, in, n, out, n,
	    &done) == kCCSuccess && done == n ? 0 : -1;
}
