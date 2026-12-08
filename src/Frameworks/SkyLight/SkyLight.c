// SkyLight.c - private window server calls apps reach directly, answered with nothing to report
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <stdint.h>

// no per-display link object
void *SLSGetDisplayLink(uint32_t display)
{
    return 0;
}
