// ccsha2.h - the xnu view of the external corecrypto SHA-2 interface
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PD_CCSHA2_H_
#define _PD_CCSHA2_H_

#include_next <corecrypto/ccsha2.h>

// the digest OIDs by the names the RSA verify callers use, DER encoded like ccoid_*
#ifndef CC_DIGEST_OID_SHA224
#define CC_DIGEST_OID_SHA224 ccoid_sha224
#endif
#ifndef CC_DIGEST_OID_SHA256
#define CC_DIGEST_OID_SHA256 ccoid_sha256
#endif
#ifndef CC_DIGEST_OID_SHA384
#define CC_DIGEST_OID_SHA384 ccoid_sha384
#endif
#ifndef CC_DIGEST_OID_SHA512
#define CC_DIGEST_OID_SHA512 ccoid_sha512
#endif

#endif
