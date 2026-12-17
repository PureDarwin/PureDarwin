/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
#ifndef _IOSURFACE_TYPES_H
#define _IOSURFACE_TYPES_H

#include <IOSurface/IOSurfaceBase.h>

typedef uint32_t IOSurfaceID;
enum { kIOSurfaceSuccess = 0 };

typedef CF_OPTIONS(uint32_t, IOSurfaceLockOptions) {
    kIOSurfaceLockReadOnly  = 0x00000001,
    kIOSurfaceLockAvoidSync = 0x00000002,
};

typedef CF_OPTIONS(uint32_t, IOSurfacePurgeabilityState) {
    kIOSurfacePurgeableNonVolatile = 0,
    kIOSurfacePurgeableVolatile    = 1,
    kIOSurfacePurgeableEmpty       = 2,
    kIOSurfacePurgeableKeepCurrent = 3,
};

enum {
    kIOSurfaceDefaultCache        = 0,
    kIOSurfaceInhibitCache        = 1,
    kIOSurfaceWriteThruCache      = 2,
    kIOSurfaceCopybackCache       = 3,
    kIOSurfaceWriteCombineCache   = 4,
    kIOSurfaceCopybackInnerCache  = 5,
    kIOSurfaceMapCacheShift       = 8,
    kIOSurfaceMapDefaultCache     = kIOSurfaceDefaultCache << kIOSurfaceMapCacheShift,
    kIOSurfaceMapInhibitCache     = kIOSurfaceInhibitCache << kIOSurfaceMapCacheShift,
    kIOSurfaceMapWriteThruCache   = kIOSurfaceWriteThruCache << kIOSurfaceMapCacheShift,
    kIOSurfaceMapCopybackCache    = kIOSurfaceCopybackCache << kIOSurfaceMapCacheShift,
    kIOSurfaceMapWriteCombineCache = kIOSurfaceWriteCombineCache << kIOSurfaceMapCacheShift,
    kIOSurfaceMapCopybackInnerCache = kIOSurfaceCopybackInnerCache << kIOSurfaceMapCacheShift,
};

#endif /* _IOSURFACE_TYPES_H */
