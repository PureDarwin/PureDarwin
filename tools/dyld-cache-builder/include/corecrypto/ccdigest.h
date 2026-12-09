// ccdigest.h - the corecrypto digest calls dyld makes, over OpenSSL on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_CCDIGEST_H
#define PD_HOST_CCDIGEST_H
#include <openssl/evp.h>
struct ccdigest_info { const EVP_MD *(*md)(void); size_t output_size; };
#define ccdigest_di_decl(di, name) EVP_MD_CTX *name = EVP_MD_CTX_new()
#define ccdigest_init(di, ctx) EVP_DigestInit_ex((ctx), (di)->md(), NULL)
#define ccdigest_update(di, ctx, len, data) EVP_DigestUpdate((ctx), (data), (len))
#define ccdigest_final(di, ctx, out) EVP_DigestFinal_ex((ctx), (unsigned char *)(out), NULL)
#define ccdigest_di_clear(di, ctx) EVP_MD_CTX_free(ctx)
static inline const struct ccdigest_info *ccsha1_di(void) { static const struct ccdigest_info i = { EVP_sha1, 20 }; return &i; }
static inline const struct ccdigest_info *ccsha256_di(void) { static const struct ccdigest_info i = { EVP_sha256, 32 }; return &i; }
static inline const struct ccdigest_info *ccsha384_di(void) { static const struct ccdigest_info i = { EVP_sha384, 48 }; return &i; }
#endif
