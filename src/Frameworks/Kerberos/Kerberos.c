// Kerberos.c - CCAPI entry points for legacy clients, none implemented
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <stddef.h>
#include <stdint.h>

struct cc_context_d;

int32_t cc_initialize(struct cc_context_d **context, int32_t version,
                      int32_t *supported_version, const char **vendor)
{
    (void)version;
    if (context != NULL)
        *context = NULL;
    if (supported_version != NULL)
        *supported_version = 0;
    if (vendor != NULL)
        *vendor = NULL;
    return 228; /* ccErrNotImplemented */
}
