// cv_rsa.h - the RSA public key operation the ControlVault key exchange needs
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef CV_RSA_H
#define CV_RSA_H

#include <stddef.h>
#include <stdint.h>

// RSAES-PKCS1-v1_5 under a 2048-bit big-endian modulus and exponent 65537, out is 256 bytes
int cv_rsa_encrypt(const uint8_t modulus[256], const void *msg, size_t n, uint8_t out[256]);

#endif
