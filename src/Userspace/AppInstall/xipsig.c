// xipsig.c - check a xar archive's RSA signature and its certificate chain to Apple's root
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Written from public specifications only:
// - X.509 certificate layout: RFC 5280 section 4.1, DER encoding: ITU-T X.690
// - RSA PKCS #1 v1.5 signatures and the DigestInfo prefixes: RFC 8017 sections 8.2 and 9.2
// - the trust anchor is Apple Root CA, the "Apple Inc. Root" certificate Apple publishes at
//   https://www.apple.com/certificateauthority/ (AppleIncRootCertificate.cer). Its SHA-256 is pinned below.
// What is not checked: validity dates, revocation (CRL/OCSP), key usage and certificate policies.

#include "xipsig.h"
#include "sha.h"

#include <stdio.h>
#include <string.h>

static const uint8_t appleRootSha256[32] = {
    0xb0, 0xb1, 0x73, 0x0e, 0xcb, 0xc7, 0xff, 0x45, 0x05, 0x14, 0x2c, 0x49, 0xf1, 0x29, 0x5e, 0x6e,
    0xda, 0x6b, 0xca, 0xed, 0x7e, 0x2c, 0x68, 0xc5, 0xbe, 0x91, 0xb5, 0xa1, 0x10, 0x01, 0xf0, 0x24,
};

// ---- DER

struct der {
    const uint8_t *p, *end;
};

// the next element: its tag, its contents in *in, and the whole element in *all; -1 when malformed
static int derNext(struct der *d, int *tag, struct der *in, struct der *all)
{
    const uint8_t *p = d->p;
    size_t len;

    if (d->end - p < 2)
        return -1;
    *tag = *p++;
    len = *p++;
    if (len & 0x80) {
        int n = len & 0x7f;
        if (n == 0 || n > 4 || d->end - p < n)
            return -1;
        for (len = 0; n--;)
            len = len << 8 | *p++;
    }
    if ((size_t)(d->end - p) < len)
        return -1;
    if (all)
        all->p = d->p, all->end = p + len;
    in->p = p;
    in->end = p + len;
    d->p = p + len;
    return 0;
}

struct cert {
    struct der tbs, issuer, subject, n, e, sigAlg, sig;
};

static int parseCert(const uint8_t *buf, size_t len, struct cert *c)
{
    struct der top = { buf, buf + len }, cert, x, tbs, alg, sig;
    int tag;

    memset(c, 0, sizeof(*c));
    if (derNext(&top, &tag, &cert, NULL) || tag != 0x30)
        return -1;
    if (derNext(&cert, &tag, &tbs, &c->tbs) || tag != 0x30)
        return -1;
    if (derNext(&cert, &tag, &alg, NULL) || tag != 0x30 || derNext(&alg, &tag, &c->sigAlg, NULL) || tag != 0x06)
        return -1;
    if (derNext(&cert, &tag, &sig, NULL) || tag != 0x03 || sig.end - sig.p < 2 || sig.p[0] != 0)
        return -1;
    c->sig.p = sig.p + 1, c->sig.end = sig.end;

    // tbsCertificate: [0] version, serial, signature, issuer, validity, subject, subjectPublicKeyInfo
    if (derNext(&tbs, &tag, &x, NULL))
        return -1;
    if (tag == 0xa0 && derNext(&tbs, &tag, &x, NULL))
        return -1;
    if (derNext(&tbs, &tag, &x, NULL))                       // signature algorithm
        return -1;
    if (derNext(&tbs, &tag, &x, &c->issuer) || tag != 0x30)
        return -1;
    if (derNext(&tbs, &tag, &x, NULL))                       // validity
        return -1;
    if (derNext(&tbs, &tag, &x, &c->subject) || tag != 0x30)
        return -1;
    struct der spki, keyAlg, bits, key;
    if (derNext(&tbs, &tag, &spki, NULL) || tag != 0x30)
        return -1;
    if (derNext(&spki, &tag, &keyAlg, NULL) || derNext(&spki, &tag, &bits, NULL) || tag != 0x03 || bits.p[0] != 0)
        return -1;
    bits.p++;
    if (derNext(&bits, &tag, &key, NULL) || tag != 0x30)
        return -1;
    if (derNext(&key, &tag, &c->n, NULL) || tag != 0x02 || derNext(&key, &tag, &c->e, NULL) || tag != 0x02)
        return -1;
    while (c->n.p < c->n.end && *c->n.p == 0)
        c->n.p++;
    return 0;
}

// the first commonName (2.5.4.3) in a Name
static void commonName(const struct der *name, char *out, size_t len)
{
    static const uint8_t cn[] = { 0x06, 0x03, 0x55, 0x04, 0x03 };

    snprintf(out, len, "(no common name)");
    for (const uint8_t *p = name->p; p + sizeof(cn) + 2 <= name->end; p++) {
        if (memcmp(p, cn, sizeof(cn)) == 0) {
            const uint8_t *s = p + sizeof(cn);
            size_t l = s[1];
            if (s + 2 + l <= name->end && l < 128) {
                snprintf(out, len, "%.*s", (int)l, (const char *)s + 2);
                return;
            }
        }
    }
}

// ---- RSA, numbers as little-endian 32-bit words, at most 4096 bits

#define WORDS 129

typedef uint32_t big[WORDS];

static void bigFrom(big r, const uint8_t *p, size_t len)
{
    memset(r, 0, sizeof(big));
    for (size_t i = 0; i < len && i < (WORDS - 1) * 4; i++)
        r[i / 4] |= (uint32_t)p[len - 1 - i] << (8 * (i % 4));
}

static int bigCmp(const big a, const big b)
{
    for (int i = WORDS - 1; i >= 0; i--)
        if (a[i] != b[i])
            return a[i] < b[i] ? -1 : 1;
    return 0;
}

static int bigTop(const big a)
{
    for (int i = WORDS * 32 - 1; i >= 0; i--)
        if (a[i / 32] >> (i % 32) & 1)
            return i;
    return -1;
}

static void bigSub(big a, const big b)
{
    uint64_t borrow = 0;

    for (int i = 0; i < WORDS; i++) {
        uint64_t d = (uint64_t)a[i] - b[i] - borrow;
        a[i] = (uint32_t)d;
        borrow = (d >> 63) & 1;
    }
}

// a = (a + b) mod n, with a and b below n
static void addMod(big a, const big b, const big n)
{
    uint64_t carry = 0;

    for (int i = 0; i < WORDS; i++) {
        uint64_t s = (uint64_t)a[i] + b[i] + carry;
        a[i] = (uint32_t)s;
        carry = s >> 32;
    }
    if (bigCmp(a, n) >= 0)
        bigSub(a, n);
}

// r = a * b mod n by doubling and adding, slow but plain
static void mulMod(big r, const big a, const big b, const big n)
{
    big acc;

    memset(acc, 0, sizeof(acc));
    for (int i = bigTop(a); i >= 0; i--) {
        big t;
        memcpy(t, acc, sizeof(t));
        addMod(acc, t, n);
        if (a[i / 32] >> (i % 32) & 1)
            addMod(acc, b, n);
    }
    memcpy(r, acc, sizeof(acc));
}

// the signature raised to the public exponent, as len big-endian bytes
static int rsaPublic(const struct cert *c, const uint8_t *sig, size_t sigLen, uint8_t *out, size_t len)
{
    big n, s, r, e;
    size_t nLen = c->n.end - c->n.p;

    if (nLen > (WORDS - 1) * 4 || sigLen != nLen || len != nLen)
        return -1;
    bigFrom(n, c->n.p, nLen);
    bigFrom(s, sig, sigLen);
    bigFrom(e, c->e.p, c->e.end - c->e.p);
    if (bigCmp(s, n) >= 0)
        return -1;
    memset(r, 0, sizeof(r));
    r[0] = 1;
    for (int i = bigTop(e); i >= 0; i--) {
        mulMod(r, r, r, n);
        if (e[i / 32] >> (i % 32) & 1)
            mulMod(r, r, s, n);
    }
    for (size_t i = 0; i < len; i++)
        out[len - 1 - i] = (uint8_t)(r[i / 4] >> (8 * (i % 4)));
    return 0;
}

// RFC 8017 9.2 note 1: the DER DigestInfo prefixes for SHA-1 and SHA-256
static const uint8_t prefixSha1[] = { 0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e, 0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14 };
static const uint8_t prefixSha256[] = { 0x30, 0x31, 0x30, 0x0d, 0x06, 0x09, 0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04,
                                        0x02, 0x01, 0x05, 0x00, 0x04, 0x20 };

// a PKCS #1 v1.5 signature over a digest of the given kind (1 or 256)
static int pkcs1Verify(const struct cert *key, int bits, const uint8_t *digest, const uint8_t *sig, size_t sigLen)
{
    uint8_t em[512];
    const uint8_t *prefix = bits == 1 ? prefixSha1 : prefixSha256;
    size_t pLen = bits == 1 ? sizeof(prefixSha1) : sizeof(prefixSha256), dLen = bits == 1 ? 20 : 32;
    size_t k = key->n.end - key->n.p;

    if (k > sizeof(em) || k < pLen + dLen + 11 || rsaPublic(key, sig, sigLen, em, k) != 0)
        return -1;
    size_t ps = k - 3 - pLen - dLen;
    if (em[0] != 0 || em[1] != 1 || em[2 + ps] != 0)
        return -1;
    for (size_t i = 0; i < ps; i++)
        if (em[2 + i] != 0xff)
            return -1;
    if (memcmp(em + 3 + ps, prefix, pLen) != 0 || memcmp(em + 3 + ps + pLen, digest, dLen) != 0)
        return -1;
    return 0;
}

// 1.2.840.113549.1.1.5 sha1WithRSAEncryption, .11 sha256WithRSAEncryption
static int sigAlgBits(const struct cert *c)
{
    static const uint8_t base[] = { 0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01 };

    if (c->sigAlg.end - c->sigAlg.p != 9 || memcmp(c->sigAlg.p, base, 8) != 0)
        return 0;
    return c->sigAlg.p[8] == 5 ? 1 : c->sigAlg.p[8] == 11 ? 256 : 0;
}

// cert c signed by issuer
static int certSignedBy(const struct cert *c, const struct cert *issuer)
{
    int bits = sigAlgBits(c);
    struct sha s;
    uint8_t d[32];

    if (bits == 0)
        return -1;
    if (c->issuer.end - c->issuer.p != issuer->subject.end - issuer->subject.p ||
        memcmp(c->issuer.p, issuer->subject.p, c->issuer.end - c->issuer.p) != 0)
        return -1;
    shaInit(&s, bits);
    shaUpdate(&s, c->tbs.p, c->tbs.end - c->tbs.p);
    shaFinal(&s, d);
    return pkcs1Verify(issuer, bits, d, c->sig.p, c->sig.end - c->sig.p);
}

int xipVerifyChain(const uint8_t *const *certs, const size_t *certLens, int count, const uint8_t *digest,
                   const uint8_t *sig, size_t sigLen, char *signer, size_t signerLen, char *why, size_t whyLen)
{
    struct cert c[8];
    uint8_t h[32];
    struct sha s;

    snprintf(signer, signerLen, "(unknown)");
    if (count < 1 || count > 8) {
        snprintf(why, whyLen, "%d certificates", count);
        return -1;
    }
    for (int i = 0; i < count; i++) {
        if (parseCert(certs[i], certLens[i], &c[i]) != 0) {
            snprintf(why, whyLen, "certificate %d is malformed", i);
            return -1;
        }
    }
    commonName(&c[0].subject, signer, signerLen);
    if (pkcs1Verify(&c[0], 1, digest, sig, sigLen) != 0) {
        snprintf(why, whyLen, "the signature does not match the table of contents");
        return -1;
    }
    for (int i = 0; i + 1 < count; i++) {
        if (certSignedBy(&c[i], &c[i + 1]) != 0) {
            snprintf(why, whyLen, "certificate %d is not signed by certificate %d", i, i + 1);
            return -1;
        }
    }
    // the last one must be the pinned root, which signs itself
    shaInit(&s, 256);
    shaUpdate(&s, certs[count - 1], certLens[count - 1]);
    shaFinal(&s, h);
    if (memcmp(h, appleRootSha256, 32) != 0 || certSignedBy(&c[count - 1], &c[count - 1]) != 0) {
        snprintf(why, whyLen, "the chain does not end at Apple Root CA");
        return -1;
    }
    snprintf(why, whyLen, "chain to Apple Root CA verified");
    return 0;
}
