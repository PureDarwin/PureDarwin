// fp_crypto.h - the few primitives fingerprintd and its backends need, over CommonCrypto
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef FP_CRYPTO_H
#define FP_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

struct fpc_iov {
	const void *p;
	size_t n;
};

// 0 on success, -1 when the system random source fails
int fpc_random(void *buf, size_t n);

void fpc_sha1(const struct fpc_iov *v, int count, uint8_t out[20]);
void fpc_hmac_sha1(const uint8_t key[20], const struct fpc_iov *v, int count, uint8_t out[20]);

// AES-128-CBC without padding, n a multiple of 16, 0 on success
int fpc_aes_cbc(int encrypt, const uint8_t key[16], const uint8_t iv[16], const void *in, size_t n, void *out);

// equal in time that depends only on n
int fpc_equal(const void *a, const void *b, size_t n);

// clears memory the compiler may not skip
void fpc_wipe(void *p, size_t n);

// known-answer checks of every primitive, 0 when all pass
int fpc_selftest(void);

#endif
