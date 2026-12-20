// cv_rsa.c - RSAES-PKCS1-v1_5 encryption (RFC 8017, 7.2.1) under a 2048-bit key with exponent 65537
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Only the public operation the key exchange needs. Montgomery multiplication on 32-bit limbs, with
// no branch or index that depends on the message, which carries the secret host nonce.

#include "cv_rsa.h"
#include "fp_crypto.h"

#include <string.h>

#define LIMBS 64

typedef uint32_t limb;

// r = a * b / 2^2048 mod n, every input below n
static void
mont_mul(limb *r, const limb *a, const limb *b, const limb *n, limb n0inv)
{
	limb t[LIMBS + 2] = { 0 }, s[LIMBS];
	uint64_t c;

	for (int i = 0; i < LIMBS; i++) {
		limb m;

		c = 0;
		for (int j = 0; j < LIMBS; j++) {
			c += (uint64_t)t[j] + (uint64_t)a[j] * b[i];
			t[j] = (limb)c;
			c >>= 32;
		}
		c += t[LIMBS];
		t[LIMBS] = (limb)c;
		t[LIMBS + 1] = (limb)(c >> 32);

		m = t[0] * n0inv;
		c = ((uint64_t)t[0] + (uint64_t)m * n[0]) >> 32;
		for (int j = 1; j < LIMBS; j++) {
			c += (uint64_t)t[j] + (uint64_t)m * n[j];
			t[j - 1] = (limb)c;
			c >>= 32;
		}
		c += t[LIMBS];
		t[LIMBS - 1] = (limb)c;
		t[LIMBS] = t[LIMBS + 1] + (limb)(c >> 32);
	}
	// t < 2n: subtract n, keep the difference unless it borrowed, chosen by mask
	{
		int64_t borrow = 0;
		limb keep;

		for (int j = 0; j < LIMBS; j++) {
			int64_t d = (int64_t)t[j] - n[j] + borrow;
			s[j] = (limb)d;
			borrow = d >> 32;
		}
		borrow += t[LIMBS];
		keep = (limb)0 - (limb)(borrow < 0);
		for (int j = 0; j < LIMBS; j++)
			r[j] = (t[j] & keep) | (s[j] & ~keep);
	}
	fpc_wipe(t, sizeof(t));
	fpc_wipe(s, sizeof(s));
}

static void
from_be(limb *x, const uint8_t *b)
{
	for (int i = 0; i < LIMBS; i++) {
		const uint8_t *p = b + 256 - 4 * (i + 1);
		x[i] = (limb)p[0] << 24 | (limb)p[1] << 16 | (limb)p[2] << 8 | p[3];
	}
}

static void
to_be(uint8_t *b, const limb *x)
{
	for (int i = 0; i < LIMBS; i++) {
		uint8_t *p = b + 256 - 4 * (i + 1);
		p[0] = (uint8_t)(x[i] >> 24);
		p[1] = (uint8_t)(x[i] >> 16);
		p[2] = (uint8_t)(x[i] >> 8);
		p[3] = (uint8_t)x[i];
	}
}

// x = 2x mod n, x below n; n is public, so this may branch
static void
double_mod(limb *x, const limb *n)
{
	limb top = x[LIMBS - 1] >> 31;
	int ge = 1;

	for (int i = LIMBS - 1; i > 0; i--)
		x[i] = x[i] << 1 | x[i - 1] >> 31;
	x[0] <<= 1;
	if (!top) {
		for (int i = LIMBS - 1; i >= 0; i--) {
			if (x[i] != n[i]) {
				ge = x[i] > n[i];
				break;
			}
		}
	}
	if (top || ge) {
		int64_t borrow = 0;
		for (int i = 0; i < LIMBS; i++) {
			int64_t d = (int64_t)x[i] - n[i] + borrow;
			x[i] = (limb)d;
			borrow = d >> 32;
		}
	}
}

int
cv_rsa_encrypt(const uint8_t modulus[256], const void *msg, size_t n, uint8_t out[256])
{
	limb N[LIMBS], R2[LIMBS], x[LIMBS], y[LIMBS], one[LIMBS] = { 1 }, inv = 1;
	uint8_t em[256];
	size_t ps = 256 - 3 - n;

	// a real 2048-bit modulus is odd with its top bit set; PKCS1 v1.5 wants at least 8 bytes of padding
	if (n > 256 - 11 || !(modulus[0] & 0x80) || !(modulus[255] & 1))
		return -1;
	from_be(N, modulus);
	// -1/n mod 2^32 by Newton's iteration
	for (int i = 0; i < 5; i++)
		inv *= 2 - N[0] * inv;
	inv = (limb)0 - inv;
	// 2^4096 mod n, from 1 doubled 4096 times
	memset(R2, 0, sizeof(R2));
	R2[0] = 1;
	for (int i = 0; i < 4096; i++)
		double_mod(R2, N);

	em[0] = 0;
	em[1] = 2;
	for (size_t i = 0; i < ps;) {
		uint8_t b;
		if (fpc_random(&b, 1) != 0)
			return -1;
		if (b != 0)
			em[2 + i++] = b;
	}
	em[2 + ps] = 0;
	memcpy(em + 3 + ps, msg, n);
	from_be(x, em);

	// x^65537: into Montgomery form, sixteen squarings, one multiply, back out
	mont_mul(x, x, R2, N, inv);
	memcpy(y, x, sizeof(y));
	for (int i = 0; i < 16; i++)
		mont_mul(y, y, y, N, inv);
	mont_mul(y, y, x, N, inv);
	mont_mul(y, y, one, N, inv);
	to_be(out, y);

	fpc_wipe(em, sizeof(em));
	fpc_wipe(x, sizeof(x));
	fpc_wipe(y, sizeof(y));
	return 0;
}
