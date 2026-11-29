// ccmode.h - the xnu view of the external corecrypto modes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PD_CCMODE_H_
#define _PD_CCMODE_H_

#include_next <corecrypto/ccmode.h>

// GCM sizes the hibernation image header uses (NIST SP 800-38D)
#ifndef CCGCM_IV_NBYTES
#define CCGCM_IV_NBYTES 12
#endif
#ifndef CCGCM_BLOCK_NBYTES
#define CCGCM_BLOCK_NBYTES 16
#endif

#endif
