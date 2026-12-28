// SPDX-License-Identifier: MIT
// scanout buffers for the drm display client on nouveau, pinned contiguous in vram and reached through BAR 1

#include <linux/err.h>
#include <linux/iosys-map.h>
#include <linux/slab.h>
#include <asm/barrier.h>

#include <drm/drm_client.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_print.h>
#include <drm/ttm/ttm_bo.h>

#include "nouveau_drv.h"
#include "nouveau_bo.h"
#include "nouveau_gem.h"

#ifdef PD_DRM_FB_CURSOR
#include <drm/drm_atomic.h>
#include <drm/drm_drv.h>
#include "dispnv50/wndw.h"

int pd_drm_fb_move_cursor(struct drm_plane *plane, s32 x, s32 y);
#endif

struct drm_client_buffer *pd_drm_fb_alloc_pinned(struct drm_client_dev *client,
    u32 width, u32 height, u64 *phys);
void pd_drm_fb_free_pinned(struct drm_client_buffer *buf);
void pd_amdgpu_fb_register(struct drm_device *dev);
void pd_nouveau_fb_register(struct drm_device *dev);

struct drm_client_buffer *
pd_drm_fb_alloc_pinned(struct drm_client_dev *client, u32 width, u32 height, u64 *phys)
{
	struct drm_client_buffer *buf;
	struct nouveau_bo *nvbo;
	struct ttm_resource *res;
	struct iosys_map map;
	int ret;

	buf = drm_client_framebuffer_create(client, width, height, DRM_FORMAT_XRGB8888);
	if (IS_ERR(buf))
		return buf;

	// dumb buffers are linear vram, the pin keeps them in one place for the display and the cpu
	nvbo = nouveau_gem_object(buf->gem);
	ret = nouveau_bo_pin(nvbo, NOUVEAU_GEM_DOMAIN_VRAM, true);
	if (ret != 0) {
		drm_err(client->dev, "pdfb: pin in vram failed %d\n", ret);
		drm_client_framebuffer_delete(buf);
		return ERR_PTR(ret);
	}
	ret = ttm_bo_reserve(&nvbo->bo, false, false, NULL);
	if (ret == 0) {
		res = nvbo->bo.resource;
		ret = ttm_mem_io_reserve(nvbo->bo.bdev, res);
		if (ret == 0 && !res->bus.is_iomem)
			ret = -EINVAL;
		if (ret == 0)
			*phys = res->bus.offset;
		ttm_bo_unreserve(&nvbo->bo);
	}
	if (ret != 0) {
		drm_err(client->dev, "pdfb: no BAR 1 mapping for the buffer %d\n", ret);
		nouveau_bo_unpin(nvbo);
		drm_client_framebuffer_delete(buf);
		return ERR_PTR(ret);
	}
	if (drm_client_buffer_vmap(buf, &map) == 0)
		iosys_map_memset(&map, 0, 0, (size_t)buf->fb->pitches[0] * height);

	drm_info(client->dev, "pdfb: %ux%u buffer at vram 0x%llx, cpu 0x%llx\n", width, height,
	    (unsigned long long)nvbo->offset, (unsigned long long)*phys);
	return buf;
}

void
pd_drm_fb_free_pinned(struct drm_client_buffer *buf)
{
	nouveau_bo_unpin(nouveau_gem_object(buf->gem));
	drm_client_framebuffer_delete(buf);
}

#ifdef PD_DRM_FB_CURSOR
void
pd_drm_fb_flush_cursor(void)
{
	// Complete the writes through the write-combined BAR1 mapping before arming the plane.
	wmb();
}

int
pd_drm_fb_move_cursor(struct drm_plane *plane, s32 x, s32 y)
{
	struct nv50_wndw_atom point = { .point = { .x = x, .y = y } };
	u32 interlock[NV50_DISP_INTERLOCK__SIZE] = { 0 };
	struct nv50_wndw *wndw;
	struct drm_plane_state *state;
	int idx, ret;

	if (plane == NULL || plane->funcs != &nv50_wndw)
		return -EOPNOTSUPP;
	wndw = nv50_wndw(plane);
	if (wndw->immd == NULL)
		return -EOPNOTSUPP;
	if (!drm_dev_enter(plane->dev, &idx))
		return -ENODEV;

	ret = drm_modeset_lock(&plane->mutex, NULL);
	if (ret)
		goto exit;
	state = plane->state;
	if (state->fb == NULL || state->crtc == NULL) {
		ret = -ENODEV;
		goto unlock;
	}
	// An atomic update of this plane can still be programming the same channel.
	if (state->commit != NULL && !wait_for_completion_timeout(&state->commit->hw_done,
	    msecs_to_jiffies(100))) {
		ret = -ETIMEDOUT;
		goto unlock;
	}
	ret = wndw->immd->point(wndw, &point);
	if (ret == 0)
		ret = wndw->immd->update(wndw, interlock);
	if (ret == 0) {
		// Keep the next atomic cursor update in sync with the immediate channel.
		state->crtc_x = x;
		state->crtc_y = y;
		nv50_wndw_atom(state)->point = point.point;
	}
unlock:
	drm_modeset_unlock(&plane->mutex);
exit:
	drm_dev_exit(idx);
	return ret;
}
#endif

// called once nouveau has registered its drm device, a gpu without heads gets no client
void
pd_nouveau_fb_register(struct drm_device *dev)
{
	if (dev->mode_config.num_crtc == 0)
		return;
	pd_amdgpu_fb_register(dev);
}
