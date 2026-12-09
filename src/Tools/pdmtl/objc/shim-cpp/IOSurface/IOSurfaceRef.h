// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// metal-cpp names IOSurfaceRef in texture signatures; PD's Metal has no IOSurface-backed textures yet
#ifndef PD_IOSURFACE_IOSURFACEREF_H
#define PD_IOSURFACE_IOSURFACEREF_H
typedef struct __IOSurface *IOSurfaceRef;
#endif
