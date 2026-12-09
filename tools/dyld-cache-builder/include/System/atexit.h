// atexit.h - no __cxa_finalize_ranges on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <stddef.h>
struct __cxa_range_t { const void *addr; size_t length; };
static inline void __cxa_finalize_ranges(const struct __cxa_range_t *r, unsigned int n) { (void)r; (void)n; }
