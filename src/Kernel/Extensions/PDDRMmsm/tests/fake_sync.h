// fake_sync.h - the dma-fence core and drm syncobjs test_syncobj runs pd_msm_sync.c against
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_FAKE_SYNC_H
#define PD_MSM_FAKE_SYNC_H

#include "fake.h"
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/dma-fence.h>
#include <linux/uaccess.h>
#include <drm/drm_file.h>
#include <drm/drm_syncobj.h>

extern long fake_fences;                // dma_fences initialised and not yet released
extern long fake_syncobj_finds;         // lookups of syncobj handles
// a wait on a pending fence: the hook plays the gpu (signal it, return 0) or a signal (return < 0)
extern long (*fake_fence_wait_hook)(struct dma_fence *f);

// handles index this table; fake_syncobj_new puts one in with a reference to f (may be NULL)
#define FAKE_SYNCOBJS   16
extern struct drm_syncobj *fake_syncobjs[FAKE_SYNCOBJS];
struct drm_syncobj *fake_syncobj_new(u32 handle, struct dma_fence *f);
void fake_syncobjs_free(void);

#endif
