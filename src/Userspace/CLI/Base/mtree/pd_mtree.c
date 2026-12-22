// pd_mtree.c - what mtree uses and libSystem does not export, the streaming CCDigest calls and getwd
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CommonCrypto/CommonCryptoError.h>
#include <CommonCrypto/CommonDigest.h>
#include <CommonCrypto/CommonDigestSPI.h>
#include <sys/param.h>
#include <unistd.h>

struct pd_digest {
    CCDigestAlgorithm alg;
    union {
        CC_MD5_CTX md5;
        CC_SHA1_CTX sha1;
        CC_SHA256_CTX sha256;
    } u;
};

int CCDigestInit(CCDigestAlgorithm alg, CCDigestRef c)
{
    struct pd_digest *d = (struct pd_digest *)c;

    _Static_assert(sizeof(struct pd_digest) <= sizeof(CCDigestCtx), "the context has room for each hash");
    d->alg = alg;
    switch (alg) {
    case kCCDigestMD5: return !CC_MD5_Init(&d->u.md5);
    case kCCDigestSHA1: return !CC_SHA1_Init(&d->u.sha1);
    case kCCDigestSHA256: return !CC_SHA256_Init(&d->u.sha256);
    default: return kCCUnimplemented;
    }
}

int CCDigestUpdate(CCDigestRef c, const void *data, size_t len)
{
    struct pd_digest *d = (struct pd_digest *)c;

    // CC_LONG is 32 bits
    while (len > 0) {
        CC_LONG n = len > 1u << 30 ? 1u << 30 : (CC_LONG)len;

        switch (d->alg) {
        case kCCDigestMD5: CC_MD5_Update(&d->u.md5, data, n); break;
        case kCCDigestSHA1: CC_SHA1_Update(&d->u.sha1, data, n); break;
        case kCCDigestSHA256: CC_SHA256_Update(&d->u.sha256, data, n); break;
        default: return kCCUnimplemented;
        }
        data = (const char *)data + n;
        len -= n;
    }
    return 0;
}

int CCDigestFinal(CCDigestRef c, uint8_t *out)
{
    struct pd_digest *d = (struct pd_digest *)c;

    switch (d->alg) {
    case kCCDigestMD5: return !CC_MD5_Final(out, &d->u.md5);
    case kCCDigestSHA1: return !CC_SHA1_Final(out, &d->u.sha1);
    case kCCDigestSHA256: return !CC_SHA256_Final(out, &d->u.sha256);
    default: return kCCUnimplemented;
    }
}

size_t CCDigestOutputSize(CCDigestRef c)
{
    struct pd_digest *d = (struct pd_digest *)c;

    return d->alg == kCCDigestMD5 ? CC_MD5_DIGEST_LENGTH : d->alg == kCCDigestSHA1 ? CC_SHA1_DIGEST_LENGTH
        : CC_SHA256_DIGEST_LENGTH;
}

// mtree is compiled with getwd named pd_getwd
char *pd_getwd(char *buf)
{
    return getcwd(buf, MAXPATHLEN);
}
