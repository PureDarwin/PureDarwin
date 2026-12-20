// pdbt_mbedtls_config.h - the part of Mbed TLS the pairing crypto (NimBLE's ble_sm_alg.c) uses:
// AES-128, AES-CMAC and ECDH on P-256; the random numbers come from the controller
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PDBT_MBEDTLS_CONFIG_H
#define PDBT_MBEDTLS_CONFIG_H

#define MBEDTLS_AES_C
#define MBEDTLS_CIPHER_C
#define MBEDTLS_CMAC_C
#define MBEDTLS_BIGNUM_C
#define MBEDTLS_ECP_C
#define MBEDTLS_ECDH_C
#define MBEDTLS_ECP_DP_SECP256R1_ENABLED
#define MBEDTLS_ECP_NIST_OPTIM
#define MBEDTLS_HAVE_ASM
#define MBEDTLS_PLATFORM_C

#endif
