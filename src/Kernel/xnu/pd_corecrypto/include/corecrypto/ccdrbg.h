// ccdrbg.h - the xnu view of the external corecrypto DRBG interface
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PD_CCDRBG_H_
#define _PD_CCDRBG_H_

#include_next <corecrypto/ccdrbg.h>

CC_BEGIN_DECLS

// the HMAC DRBG (NIST SP 800-90A 10.1.2) early_random() runs before corecrypto.kext loads
void ccdrbg_factory_nisthmac(struct ccdrbg_info *info, const struct ccdrbg_nisthmac_custom *custom);

CC_END_DECLS

#endif
