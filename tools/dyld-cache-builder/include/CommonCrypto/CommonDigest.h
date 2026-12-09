// CommonDigest.h - the SHA calls the cache builder makes, over OpenSSL on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_COMMONDIGEST_H
#define PD_HOST_COMMONDIGEST_H
#include <stdint.h>
#include <openssl/sha.h>
typedef uint32_t CC_LONG;
#define CC_SHA1_DIGEST_LENGTH 20
#define CC_SHA256_DIGEST_LENGTH 32
#define CC_SHA384_DIGEST_LENGTH 48
#define CC_SHA1_BLOCK_BYTES 64
#define CC_SHA256_BLOCK_BYTES 64
typedef SHA_CTX CC_SHA1_CTX;
typedef SHA256_CTX CC_SHA256_CTX;
#define CC_SHA1_Init SHA1_Init
#define CC_SHA1_Update SHA1_Update
#define CC_SHA1_Final SHA1_Final
#define CC_SHA256_Init SHA256_Init
#define CC_SHA256_Update SHA256_Update
#define CC_SHA256_Final SHA256_Final
#define CC_SHA1(d, l, md) SHA1((const unsigned char *)(d), (l), (md))
#define CC_SHA256(d, l, md) SHA256((const unsigned char *)(d), (l), (md))
#include <openssl/hmac.h>
#include <openssl/evp.h>
// CCDigest with the two formats the builder signs with
enum { kCCDigestNone = 0, kCCDigestSHA1 = 1, kCCDigestSHA256 = 4 };
static inline int CCDigest(uint32_t alg, const uint8_t *data, size_t len, uint8_t *out)
{
    if ( alg == kCCDigestSHA1 )
        SHA1(data, len, out);
    else
        SHA256(data, len, out);
    return 0;
}
enum { kCCHmacAlgSHA1 = 0, kCCHmacAlgSHA256 = 2 };
static inline void CCHmac(int alg, const void *key, size_t keyLen, const void *data, size_t dataLen, void *macOut)
{
    HMAC(alg == kCCHmacAlgSHA1 ? EVP_sha1() : EVP_sha256(), key, (int)keyLen, (const unsigned char *)data, dataLen, (unsigned char *)macOut, NULL);
}
#endif
