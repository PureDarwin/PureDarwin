// fp_crypto_common.c - the parts of fp_crypto.h that need no library, and the known-answer checks
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "fp_crypto.h"

#include <string.h>

int
fpc_equal(const void *a, const void *b, size_t n)
{
	const volatile uint8_t *x = a, *y = b;
	uint8_t d = 0;

	for (size_t i = 0; i < n; i++)
		d |= x[i] ^ y[i];
	return d == 0;
}

void
fpc_wipe(void *p, size_t n)
{
	volatile uint8_t *v = p;

	while (n--)
		*v++ = 0;
}

static int
hex(const char *s, uint8_t *out, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		unsigned v;
		char b[3] = { s[2 * i], s[2 * i + 1], 0 };
		const char *digits = "0123456789abcdef";
		const char *h = strchr(digits, b[0]), *l = strchr(digits, b[1]);
		if (h == NULL || l == NULL || b[0] == 0 || b[1] == 0)
			return -1;
		v = (unsigned)((h - digits) << 4 | (l - digits));
		out[i] = (uint8_t)v;
	}
	return 0;
}

// SHA-1 of "abc" (FIPS 180), HMAC-SHA1 test case 1 of RFC 2202, and AES-128 of FIPS 197
// appendix C.1 as one CBC block under a zero IV, then one draw from the random source
int
fpc_selftest(void)
{
	uint8_t want[20], got[20], key[20], blk[16], iv[16] = { 0 }, ct[16];
	struct fpc_iov abc = { "abc", 3 };
	struct fpc_iov hi = { "Hi There", 8 };

	if (hex("a9993e364706816aba3e25717850c26c9cd0d89d", want, 20) != 0)
		return -1;
	fpc_sha1(&abc, 1, got);
	if (!fpc_equal(got, want, 20))
		return -1;

	memset(key, 0x0b, 20);
	if (hex("b617318655057264e28bc0b6fb378c8ef146be00", want, 20) != 0)
		return -1;
	fpc_hmac_sha1(key, &hi, 1, got);
	if (!fpc_equal(got, want, 20))
		return -1;

	if (hex("000102030405060708090a0b0c0d0e0f", key, 16) != 0 ||
	    hex("00112233445566778899aabbccddeeff", blk, 16) != 0 ||
	    hex("69c4e0d86a7b0430d8cdb78070b4c55a", want, 16) != 0)
		return -1;
	if (fpc_aes_cbc(1, key, iv, blk, 16, ct) != 0 || !fpc_equal(ct, want, 16))
		return -1;
	if (fpc_aes_cbc(0, key, iv, ct, 16, got) != 0 || !fpc_equal(got, blk, 16))
		return -1;

	if (fpc_random(got, 20) != 0)
		return -1;
	return 0;
}
