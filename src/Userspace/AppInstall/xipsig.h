// xipsig.h - check a xar archive's RSA signature and its certificate chain to Apple's root
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef XIPSIG_H
#define XIPSIG_H

#include <stddef.h>
#include <stdint.h>

// certs: DER certificates, leaf first, as the table of contents lists them. digest: the SHA-1 of the
// compressed table of contents. sig: the RSA signature from the heap. 0 when the signature is the leaf's,
// every certificate is signed by the next and the last is Apple Root CA; why not in why. signer gets the
// leaf's common name.
int xipVerifyChain(const uint8_t *const *certs, const size_t *certLens, int count, const uint8_t *digest,
                   const uint8_t *sig, size_t sigLen, char *signer, size_t signerLen, char *why, size_t whyLen);

#endif
