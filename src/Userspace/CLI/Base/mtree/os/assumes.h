// assumes.h - os_assumes_zero and os_assert for mtree, where a hash that fails must not look like a file's hash
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <err.h>

#define os_assert(e) ((e) ? (void)0 : errx(1, "failed: %s", #e))

static inline long os_assumes_zero(long r)
{
    if (r != 0)
        errx(1, "cannot compute a digest");
    return r;
}
