// mach_time.h - mach_absolute_time over clock_gettime on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <stdint.h>
#include <time.h>
typedef struct mach_timebase_info { uint32_t numer; uint32_t denom; } mach_timebase_info_data_t, *mach_timebase_info_t;
static inline uint64_t mach_absolute_time(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
static inline uint64_t mach_continuous_time(void) { return mach_absolute_time(); }
static inline int mach_timebase_info(mach_timebase_info_t i) { i->numer = 1; i->denom = 1; return 0; }
