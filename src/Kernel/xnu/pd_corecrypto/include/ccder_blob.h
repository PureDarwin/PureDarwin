// ccder_blob.h - the xnu view of the external corecrypto DER blobs
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PD_CCDER_BLOB_H_
#define _PD_CCDER_BLOB_H_

#include_next <ccder_blob.h>

// CoreEntitlements names the blobs without the struct tag
typedef struct ccder_blob ccder_blob;
typedef struct ccder_read_blob ccder_read_blob;

#endif
