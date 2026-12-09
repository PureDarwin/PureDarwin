// pd_virtio_kms.c - modesetting on scanout 0: dumb buffers as 2d resources, shown by IOVirtIOGPU's presenter
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>

#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_drv.h>
#include <drm/drm_edid.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_mode_config.h>
#include <drm/drm_modeset_helper.h>
#include <drm/drm_modeset_helper_vtables.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_vblank.h>

#include "pd_fbsd_os.h"
#include "pd_virtio.h"

static const uint32_t pd_vgpu_formats[] = { DRM_FORMAT_XRGB8888, DRM_FORMAT_ARGB8888 };

// a linear 32 bit buffer the host keeps as a 2d resource on its contiguous guest pages
int
pd_vgpu_dumb_create(struct drm_file *file, struct drm_device *drm, struct drm_mode_create_dumb *args)
{
	struct pd_vgpu *vg = to_vg(drm);
	struct pd_vgpu_bo *bo;
	int error;

	if (args->bpp != 32 || args->width == 0 || args->height == 0 || args->width > 8192 ||
	    args->height > 8192)
		return (-EINVAL);
	args->pitch = args->width * 4;
	args->size = round_up((u64)args->pitch * args->height, PAGE_SIZE);
	bo = pd_vgpu_bo_new(drm, file, args->size);
	if (bo == NULL)
		return (-ENOMEM);
	bo->alloc = pdos_malloc_contig(bo->base.size, PAGE_SIZE, ~0ull, &bo->phys);
	if (bo->alloc == NULL) {
		drm_gem_object_put(&bo->base);
		return (-ENOMEM);
	}
	memset(bo->alloc, 0, bo->base.size);
	bo->dumb = true;
	bo->width = args->width;
	bo->height = args->height;
	bo->res = pd_vgpu_res_id(vg->hw);
	if (pd_vgpu_res_create_2d(vg->hw, bo->res, args->width, args->height) != 0) {
		bo->res = 0;
		drm_gem_object_put(&bo->base);
		return (-EIO);
	}
	if (pd_vgpu_res_attach_backing(vg->hw, bo->res, bo->phys, bo->base.size) != 0) {
		drm_gem_object_put(&bo->base);
		return (-EIO);
	}
	error = drm_gem_handle_create(file, &bo->base, &args->handle);
	drm_gem_object_put(&bo->base);
	return (error);
}

// framebuffers

static int
fb_dirty(struct drm_framebuffer *fb, struct drm_file *file, unsigned int flags, unsigned int color,
    struct drm_clip_rect *clips, unsigned int nclips)
{
	struct pd_vgpu *vg = to_vg(fb->dev);
	struct pd_vgpu_bo *bo = to_bo(fb->obj[0]);
	u32 x1 = 0, y1 = 0, x2 = fb->width, y2 = fb->height;

	if (nclips != 0) {
		x1 = fb->width;
		y1 = fb->height;
		x2 = y2 = 0;
		for (unsigned int i = 0; i < nclips; i++) {
			x1 = min_t(u32, x1, clips[i].x1);
			y1 = min_t(u32, y1, clips[i].y1);
			x2 = max_t(u32, x2, min_t(u32, clips[i].x2, fb->width));
			y2 = max_t(u32, y2, min_t(u32, clips[i].y2, fb->height));
		}
		if (x2 <= x1 || y2 <= y1)
			return (0);
	}
	return (pd_vgpu_flush(vg->hw, bo->res, x1, y1, x2 - x1, y2 - y1) != 0 ? -EIO : 0);
}

static const struct drm_framebuffer_funcs pd_vgpu_fb_funcs = {
	.destroy = drm_gem_fb_destroy,
	.create_handle = drm_gem_fb_create_handle,
	.dirty = fb_dirty,
};

static struct drm_framebuffer *
fb_create(struct drm_device *drm, struct drm_file *file, const struct drm_mode_fb_cmd2 *cmd)
{
	struct drm_gem_object *obj;
	struct drm_framebuffer *fb;
	struct pd_vgpu_bo *bo;
	int error;

	if ((cmd->pixel_format != DRM_FORMAT_XRGB8888 && cmd->pixel_format != DRM_FORMAT_ARGB8888) ||
	    cmd->offsets[0] != 0)
		return (ERR_PTR(-EINVAL));
	obj = drm_gem_object_lookup(file, cmd->handles[0]);
	if (obj == NULL)
		return (ERR_PTR(-ENOENT));
	bo = to_bo(obj);
	// the host resource is the buffer's own size, so the frame must be all of it
	if (!bo->dumb || cmd->width != bo->width || cmd->height != bo->height ||
	    cmd->pitches[0] != bo->width * 4) {
		drm_gem_object_put(obj);
		return (ERR_PTR(-EINVAL));
	}
	fb = kzalloc(sizeof(*fb), GFP_KERNEL);
	if (fb == NULL) {
		drm_gem_object_put(obj);
		return (ERR_PTR(-ENOMEM));
	}
	drm_helper_mode_fill_fb_struct(drm, fb, cmd);
	fb->obj[0] = obj;
	if ((error = drm_framebuffer_init(drm, fb, &pd_vgpu_fb_funcs)) != 0) {
		drm_gem_object_put(obj);
		kfree(fb);
		return (ERR_PTR(error));
	}
	return (fb);
}

static const struct drm_mode_config_funcs pd_vgpu_mode_funcs = {
	.fb_create = fb_create,
	.atomic_check = drm_atomic_helper_check,
	.atomic_commit = drm_atomic_helper_commit,
};

// the plane: a flip is the presenter showing the buffer's resource

static int
plane_atomic_check(struct drm_plane *plane, struct drm_atomic_state *state)
{
	struct drm_plane_state *ps = drm_atomic_get_new_plane_state(state, plane);
	struct drm_crtc_state *cs;
	u32 w, h;
	int error;

	if (ps->crtc == NULL)
		return (0);
	cs = drm_atomic_get_new_crtc_state(state, ps->crtc);
	error = drm_atomic_helper_check_plane_state(ps, cs, DRM_PLANE_NO_SCALING, DRM_PLANE_NO_SCALING,
	    false, true);
	if (error != 0 || ps->fb == NULL)
		return (error);
	if (pd_vgpu_scanout_size(to_vg(plane->dev)->hw, 0, &w, &h) != 0 || ps->fb->width != w ||
	    ps->fb->height != h || ps->src_x != 0 || ps->src_y != 0)
		return (-EINVAL);
	return (0);
}

static void
plane_atomic_update(struct drm_plane *plane, struct drm_atomic_state *state)
{
	struct drm_plane_state *ps = drm_atomic_get_new_plane_state(state, plane);
	struct pd_vgpu *vg = to_vg(plane->dev);
	struct pd_vgpu_bo *bo;

	if (ps->fb == NULL || ps->crtc == NULL || !vg->presenting)
		return;
	bo = to_bo(ps->fb->obj[0]);
	if (pd_vgpu_present_show(vg->hw, 0, bo->res, ps->fb->width, ps->fb->height) != 0)
		drm_err(plane->dev, "scanout 0 refused resource %u\n", bo->res);
}

static const struct drm_plane_helper_funcs pd_vgpu_plane_helpers = {
	.atomic_check = plane_atomic_check,
	.atomic_update = plane_atomic_update,
};

static const struct drm_plane_funcs pd_vgpu_plane_funcs = {
	.update_plane = drm_atomic_helper_update_plane,
	.disable_plane = drm_atomic_helper_disable_plane,
	.destroy = drm_plane_cleanup,
	.reset = drm_atomic_helper_plane_reset,
	.atomic_duplicate_state = drm_atomic_helper_plane_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_plane_destroy_state,
};

// the cursor plane: the host's 64x64 cursor, its image copied from the buffer when the buffer changes

static int
cursor_atomic_check(struct drm_plane *plane, struct drm_atomic_state *state)
{
	struct drm_plane_state *ps = drm_atomic_get_new_plane_state(state, plane);
	struct drm_crtc_state *cs;

	if (ps->crtc == NULL || ps->fb == NULL)
		return (0);
	cs = drm_atomic_get_new_crtc_state(state, ps->crtc);
	if (ps->fb->width > 64 || ps->fb->height > 64 || ps->src_x != 0 || ps->src_y != 0)
		return (-EINVAL);
	return (drm_atomic_helper_check_plane_state(ps, cs, DRM_PLANE_NO_SCALING, DRM_PLANE_NO_SCALING,
	    true, true));
}

static void
cursor_atomic_update(struct drm_plane *plane, struct drm_atomic_state *state)
{
	struct drm_plane_state *ps = drm_atomic_get_new_plane_state(state, plane);
	struct pd_vgpu *vg = to_vg(plane->dev);

	if (ps->fb == NULL || ps->crtc == NULL || !ps->visible) {
		if (vg->cursor_fb != NULL)
			pd_vgpu_cursor_set(vg->hw, NULL, 0, 0);
		vg->cursor_fb = NULL;
		return;
	}
	// copied every time: compositors redraw the same cursor buffer and set it again
	pd_vgpu_cursor_set(vg->hw, to_bo(ps->fb->obj[0])->alloc, ps->fb->width, ps->fb->height);
	vg->cursor_fb = ps->fb;
	pd_vgpu_cursor_move(vg->hw, ps->crtc_x < 0 ? 0 : ps->crtc_x, ps->crtc_y < 0 ? 0 : ps->crtc_y);
}

static const struct drm_plane_helper_funcs pd_vgpu_cursor_helpers = {
	.atomic_check = cursor_atomic_check,
	.atomic_update = cursor_atomic_update,
};

static const uint32_t pd_vgpu_cursor_formats[] = { DRM_FORMAT_ARGB8888 };

// the crtc: no vblank interrupt, flip events go out when the commit is done

static int
crtc_atomic_check(struct drm_crtc *crtc, struct drm_atomic_state *state)
{
	struct drm_crtc_state *cs = drm_atomic_get_new_crtc_state(state, crtc);

	cs->no_vblank = true;
	return (0);
}

static void
crtc_atomic_enable(struct drm_crtc *crtc, struct drm_atomic_state *state)
{
	struct pd_vgpu *vg = to_vg(crtc->dev);

	if (!vg->presenting && pd_vgpu_present_begin(vg->hw, 0) == 0)
		vg->presenting = true;
}

static void
crtc_atomic_disable(struct drm_crtc *crtc, struct drm_atomic_state *state)
{
	struct pd_vgpu *vg = to_vg(crtc->dev);

	if (vg->presenting) {
		pd_vgpu_present_end(vg->hw, 0);
		vg->presenting = false;
	}
}

static void
crtc_atomic_flush(struct drm_crtc *crtc, struct drm_atomic_state *state)
{
	struct drm_pending_vblank_event *ev = crtc->state->event;

	if (ev != NULL) {
		crtc->state->event = NULL;
		spin_lock_irq(&crtc->dev->event_lock);
		drm_crtc_send_vblank_event(crtc, ev);
		spin_unlock_irq(&crtc->dev->event_lock);
	}
}

static const struct drm_crtc_helper_funcs pd_vgpu_crtc_helpers = {
	.atomic_check = crtc_atomic_check,
	.atomic_enable = crtc_atomic_enable,
	.atomic_disable = crtc_atomic_disable,
	.atomic_flush = crtc_atomic_flush,
};

static const struct drm_crtc_funcs pd_vgpu_crtc_funcs = {
	.set_config = drm_atomic_helper_set_config,
	.page_flip = drm_atomic_helper_page_flip,
	.destroy = drm_crtc_cleanup,
	.reset = drm_atomic_helper_crtc_reset,
	.atomic_duplicate_state = drm_atomic_helper_crtc_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_crtc_destroy_state,
};

static const struct drm_encoder_funcs pd_vgpu_encoder_funcs = {
	.destroy = drm_encoder_cleanup,
};

// the connector: the host window's current size is the one mode

static int
conn_get_modes(struct drm_connector *conn)
{
	struct drm_display_mode *mode;
	u32 w, h;

	if (pd_vgpu_scanout_size(to_vg(conn->dev)->hw, 0, &w, &h) != 0 || w == 0 || h == 0)
		return (0);
	mode = drm_cvt_mode(conn->dev, w, h, 60, false, false, false);
	if (mode == NULL)
		return (0);
	mode->type |= DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(conn, mode);
	return (1);
}

static const struct drm_connector_helper_funcs pd_vgpu_conn_helpers = {
	.get_modes = conn_get_modes,
};

static const struct drm_connector_funcs pd_vgpu_conn_funcs = {
	.fill_modes = drm_helper_probe_single_connector_modes,
	.destroy = drm_connector_cleanup,
	.reset = drm_atomic_helper_connector_reset,
	.atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
};

int
pd_vgpu_kms_init(struct pd_vgpu *vg)
{
	struct drm_device *drm = &vg->drm;
	int error;

	if ((error = drmm_mode_config_init(drm)) != 0)
		return (error);
	drm->mode_config.min_width = 64;
	drm->mode_config.min_height = 64;
	drm->mode_config.max_width = 8192;
	drm->mode_config.max_height = 8192;
	drm->mode_config.preferred_depth = 24;
	drm->mode_config.funcs = &pd_vgpu_mode_funcs;

	error = drm_universal_plane_init(drm, &vg->plane, 1, &pd_vgpu_plane_funcs, pd_vgpu_formats,
	    ARRAY_SIZE(pd_vgpu_formats), NULL, DRM_PLANE_TYPE_PRIMARY, NULL);
	if (error != 0)
		return (error);
	drm_plane_helper_add(&vg->plane, &pd_vgpu_plane_helpers);
	error = drm_universal_plane_init(drm, &vg->cursor, 1, &pd_vgpu_plane_funcs, pd_vgpu_cursor_formats,
	    ARRAY_SIZE(pd_vgpu_cursor_formats), NULL, DRM_PLANE_TYPE_CURSOR, NULL);
	if (error != 0)
		return (error);
	drm_plane_helper_add(&vg->cursor, &pd_vgpu_cursor_helpers);
	drm->mode_config.cursor_width = 64;
	drm->mode_config.cursor_height = 64;
	error = drm_crtc_init_with_planes(drm, &vg->crtc, &vg->plane, &vg->cursor, &pd_vgpu_crtc_funcs,
	    NULL);
	if (error != 0)
		return (error);
	drm_crtc_helper_add(&vg->crtc, &pd_vgpu_crtc_helpers);
	error = drm_encoder_init(drm, &vg->encoder, &pd_vgpu_encoder_funcs, DRM_MODE_ENCODER_VIRTUAL, NULL);
	if (error != 0)
		return (error);
	vg->encoder.possible_crtcs = 1;
	error = drm_connector_init(drm, &vg->connector, &pd_vgpu_conn_funcs, DRM_MODE_CONNECTOR_VIRTUAL);
	if (error != 0)
		return (error);
	drm_connector_helper_add(&vg->connector, &pd_vgpu_conn_helpers);
	if ((error = drm_connector_attach_encoder(&vg->connector, &vg->encoder)) != 0)
		return (error);
	drm_mode_config_reset(drm);
	return (0);
}
