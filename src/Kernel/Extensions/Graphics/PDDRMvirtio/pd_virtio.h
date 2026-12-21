// pd_virtio.h - the virtio-gpu drm driver's device, file and buffer objects
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PD_VIRTIO_H_
#define _PD_VIRTIO_H_

#include <linux/workqueue.h>
#include <drm/drm_device.h>
#include <drm/drm_gem.h>
#include <drm/drm_plane.h>
#include <drm/drm_crtc.h>
#include <drm/drm_encoder.h>
#include <drm/drm_connector.h>

#include "pd_vgpu_bridge.h"

#define MAX_RINGS	64

struct pd_vgpu {
	struct drm_device	drm;
	void			*hw;
	struct pd_vgpu_info	info;
	u64			fence_context;
	spinlock_t		fence_lock;
	struct list_head	pending;
	struct workqueue_struct	*wq;
	struct work_struct	poll_work;
	bool			stopping;
	// kms: one pipe on scanout 0
	struct drm_plane	plane;
	struct drm_plane	cursor;
	struct drm_framebuffer	*cursor_fb;
	struct drm_crtc		crtc;
	struct drm_encoder	encoder;
	struct drm_connector	connector;
	bool			presenting;
};

struct pd_vgpu_file {
	struct mutex	lock;
	u32		ctx;
	u32		capset;
	u32		num_rings;
};

struct pd_vgpu_bo {
	struct drm_gem_object	base;
	u32			res;
	u32			blob_mem, blob_flags;
	bool			blob;
	struct drm_file		*owner;
	// guest backing: wired pages in pieces, mem is their pd_vgpu_mem_alloc handle
	void			*alloc;
	void			*mem;
	// a host3d blob once mapped into the host visible window
	bool			mapped;
	u64			map_phys;
	u32			map_cache;
	struct dma_fence	*fence;
	// a dumb buffer: its 2d resource's size
	bool			dumb;
	u32			width, height;
};

struct pd_vgpu_fence {
	struct dma_fence	base;
	struct pd_vgpu		*vg;
	u64			id;
	struct list_head	link;
};

#define to_vg(d)	container_of(d, struct pd_vgpu, drm)
#define to_bo(o)	container_of(o, struct pd_vgpu_bo, base)

struct pd_vgpu_bo *pd_vgpu_bo_new(struct drm_device *drm, struct drm_file *file, size_t size);
int	pd_vgpu_kms_init(struct pd_vgpu *vg);
int	pd_vgpu_dumb_create(struct drm_file *file, struct drm_device *drm, struct drm_mode_create_dumb *args);

#endif
