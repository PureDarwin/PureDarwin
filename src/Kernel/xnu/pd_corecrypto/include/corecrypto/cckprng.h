// cckprng.h - the xnu view of the external corecrypto kernel PRNG interface
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PD_CCKPRNG_H_
#define _PD_CCKPRNG_H_

// the ipc headers get the lock types through prng/random.h, which comes here
#include <corecrypto/cc_lock.h>
#include_next <corecrypto/cckprng.h>

#endif
