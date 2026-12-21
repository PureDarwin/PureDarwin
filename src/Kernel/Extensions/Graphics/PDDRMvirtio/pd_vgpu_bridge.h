// pd_vgpu_bridge.h - the virtio-gpu calls the drm driver makes on IOVirtIOGPU
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef _PD_VGPU_BRIDGE_H_
#define _PD_VGPU_BRIDGE_H_

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// the cache modes of a mapped blob, VIRTIO_GPU_MAP_CACHE_*
#define PD_VGPU_MAP_CACHE_MASK	0x0f
#define PD_VGPU_MAP_CACHE_CACHED	0x01
#define PD_VGPU_MAP_CACHE_WC	0x03

struct pd_vgpu_info {
	uint32_t	features;	// VIRTIO_GPU_F_* bits the driver acked
	uint32_t	capset_mask;	// 1 << capset id for each capset the host offers
	int		virgl, venus;
	uint64_t	hostmem_size;
};

// the IOVirtIOGPU the glue attached to, NULL before
void	*pd_vgpu_device(void);
void	pd_vgpu_get_info(void *dev, struct pd_vgpu_info *info);
int	pd_vgpu_get_caps(void *dev, uint32_t id, uint32_t version, void *out, uint32_t *size);

uint32_t pd_vgpu_ctx_create(void *dev, uint32_t capset, const char *name);
void	pd_vgpu_ctx_destroy(void *dev, uint32_t ctx);
int	pd_vgpu_ctx_attach(void *dev, uint32_t ctx, uint32_t res);
int	pd_vgpu_ctx_detach(void *dev, uint32_t ctx, uint32_t res);

uint32_t pd_vgpu_res_id(void *dev);
uint64_t pd_vgpu_fence_id(void *dev);
// fields as RESOURCE_CREATE_3D carries them, target first
int	pd_vgpu_res_create_3d(void *dev, uint32_t res, const uint32_t fields[10]);
// zeroed wired guest pages for a resource's backing, not contiguous: the host takes them as a list.
// returns the kernel address, *mem is the handle the others take
void	*pd_vgpu_mem_alloc(size_t size, void **mem);
void	pd_vgpu_mem_free(void *mem);
// the physical address of the page at offset
uint64_t pd_vgpu_mem_page(void *mem, uint64_t offset);
int	pd_vgpu_res_attach_backing(void *dev, uint32_t res, void *mem, uint64_t size);
int	pd_vgpu_res_unref(void *dev, uint32_t res);

// a host3d blob: created, attached to ctx and tracked by the device's blob table
int	pd_vgpu_blob_create(void *dev, uint32_t ctx, uint32_t res, uint32_t mem, uint32_t flags,
	    uint64_t blob_id, uint64_t size);
void	pd_vgpu_blob_release(void *dev, uint32_t res);
// maps it into the host visible window, its physical address and cache mode
int	pd_vgpu_blob_map(void *dev, uint32_t res, uint64_t *phys, uint32_t *cache);

// fence 0 waits for the host, otherwise returns once queued
int	pd_vgpu_submit(void *dev, uint32_t ctx, int use_ring, uint32_t ring, const void *cmd,
	    uint32_t len, uint64_t fence);
int	pd_vgpu_transfer(void *dev, int to_host, uint32_t ctx, uint32_t res, const uint32_t box[6],
	    uint32_t level, uint32_t stride, uint32_t layer_stride, uint64_t offset, uint64_t fence);
int	pd_vgpu_fence_done(void *dev, uint64_t fence);
// blocks until any fence completes or the timeout, returns the completion generation
uint64_t pd_vgpu_wait_progress(void *dev, uint64_t seen, uint64_t timeout_us);

// kms: linear B8G8R8A8 resources shown through IOVirtIOGPU's presenter, one per scanout
int	pd_vgpu_res_create_2d(void *dev, uint32_t res, uint32_t width, uint32_t height);
int	pd_vgpu_scanout_size(void *dev, uint32_t scanout, uint32_t *width, uint32_t *height);
int	pd_vgpu_present_begin(void *dev, uint32_t scanout);
int	pd_vgpu_present_show(void *dev, uint32_t scanout, uint32_t res, uint32_t width, uint32_t height);
void	pd_vgpu_present_end(void *dev, uint32_t scanout);
// the 64x64 cursor queue, a NULL image hides it
int	pd_vgpu_cursor_set(void *dev, const void *argb, uint32_t width, uint32_t height);
void	pd_vgpu_cursor_move(void *dev, uint32_t x, uint32_t y);
int	pd_vgpu_flush(void *dev, uint32_t res, uint32_t x, uint32_t y, uint32_t width, uint32_t height);

#ifdef __cplusplus
}
#endif

#endif
