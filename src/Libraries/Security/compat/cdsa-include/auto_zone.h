/*
 * auto_zone.h - the garbage collector's zone API, which PureDarwin does not have
 *
 * Security's C++ utilities only reach it when collection is on, so every call
 * here is a no-op and the zone is never present.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#ifndef PD_AUTO_ZONE_H
#define PD_AUTO_ZONE_H

#include <malloc/malloc.h>

/* libobjc's objc_collectableZone() returns nil, so the type is its zone type */
typedef malloc_zone_t auto_zone_t;

static inline void auto_zone_retain(auto_zone_t *z, void *p) { (void)z; (void)p; }
static inline void auto_zone_release(auto_zone_t *z, void *p) { (void)z; (void)p; }
static inline unsigned auto_zone_retain_count(auto_zone_t *z, const void *p) { (void)z; (void)p; return 0; }

#endif
