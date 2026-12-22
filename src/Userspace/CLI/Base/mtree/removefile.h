// removefile.h - only mtree -m calls removefile, to seal a system volume. PureDarwin has neither, so it fails
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <errno.h>
#include <stddef.h>

typedef void *removefile_state_t;
#define REMOVEFILE_RECURSIVE 1

static inline removefile_state_t removefile_state_alloc(void) { return NULL; }
static inline int removefile_state_free(removefile_state_t s) { (void)s; return 0; }
static inline int removefile(const char *path, removefile_state_t s, int flags)
{
    (void)path, (void)s, (void)flags;
    errno = ENOTSUP;
    return -1;
}
