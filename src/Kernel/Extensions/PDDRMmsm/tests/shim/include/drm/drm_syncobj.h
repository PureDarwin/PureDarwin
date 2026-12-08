// drm/drm_syncobj.h for the host tests: binary syncobjs in a per-test handle table (fake_sync.c)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_SHIM_DRM_SYNCOBJ_H
#define PD_MSM_SHIM_DRM_SYNCOBJ_H

struct drm_syncobj {
    int refcount;
    struct dma_fence *fence;
};

struct drm_syncobj *drm_syncobj_find(struct drm_file *file, u32 handle);
void drm_syncobj_put(struct drm_syncobj *so);
void drm_syncobj_replace_fence(struct drm_syncobj *so, struct dma_fence *f);
int drm_syncobj_find_fence(struct drm_file *file, u32 handle, u64 point, u64 flags, struct dma_fence **f);

#endif
