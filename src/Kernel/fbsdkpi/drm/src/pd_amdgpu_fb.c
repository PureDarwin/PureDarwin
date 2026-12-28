// SPDX-License-Identifier: MIT
// the display client behind PDDRMFramebuffer, XRGB8888 buffers pinned in visible vram
// every connected display is lit with its own buffer and mode, and follows connector changes
#include <linux/backlight.h>
#include <linux/delay.h>
#include <linux/iosys-map.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/fs.h>
#include <linux/file.h>
#include <linux/dma-buf.h>
#include <linux/completion.h>
#include <linux/jiffies.h>
#include <linux/ktime.h>

#include <drm/drm_atomic.h>
#include <drm/drm_atomic_uapi.h>
#include <drm/drm_client.h>
#include <drm/drm_crtc.h>
#include <drm/drm_drv.h>
#include <drm/drm_modeset_lock.h>
#include <drm/drm_vblank.h>
#include <drm/drm_connector.h>
#include <drm/drm_device.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_modes.h>
#include <drm/drm_print.h>
#include <drm/drm_prime.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_gem.h>
#include <drm/drm_edid.h>

#ifndef PD_DRM_FB_DRIVER_BUFFERS
#include "amdgpu.h"
#include "amdgpu_gem.h"
#include "amdgpu_object.h"
#endif

#include "pd_drm_fb.h"

#define PD_FB_MAX_MODES	64
#define PD_FB_MAX_SETS	8
// modes added with add_mode per display, and EDID overrides at once
#define PD_FB_MAX_CUSTOM	8
#define PD_FB_MAX_OVERRIDES	8
#define PD_FB_CURSOR_SIZE	64
#define PD_FB_FLIP_TIMEOUT_MS	100

struct pd_drm_fb_ops *pd_drm_fb;

// every amdgpu device that registered, an apu and a discrete card can both be present
#define PD_FB_MAX_DEVS	4
static struct drm_device *pd_fb_devs[PD_FB_MAX_DEVS];
// one display client per device, made on its first probe and registered once it lights
static struct drm_client_dev pd_fb_clients[PD_FB_MAX_DEVS];
static bool pd_fb_client_inited[PD_FB_MAX_DEVS];
static int pd_fb_ndevs;

// one IOFramebuffer's display: the crtcs that scan its buffer (one, or all of them when mirrored),
// its buffers and the modes of its connector
struct pd_fb_display {
	// the connector it follows, so a monitor keeps its index across probes, 0 for a free slot
	int connector_id;
	bool lit;
	// lit, but its panel was turned off with set_power
	bool off;
	struct drm_mode_set *sets[PD_FB_MAX_SETS];
	int nsets;
	struct drm_client_buffer *buf;
	// a second scanout buffer for page flipping, made when a presenter asks
	struct drm_client_buffer *back;
	u64 back_phys;
	// which of buf (0) and back (1) the crtcs scan out
	int front;
	// the last nonblocking flip, until its vblank took it the other buffer is still on screen
	struct drm_crtc_commit *pending;
	unsigned long flip_deadline;
#ifdef PD_DRM_FB_CURSOR
	struct drm_client_buffer *cursor;
	s32 cursor_x, cursor_y;
#endif
	// the connector's modes, entry 0 is the one in use
	struct drm_display_mode *modes[PD_FB_MAX_MODES];
	int nmodes;
	// modes added with add_mode, they stay listed across probes until the display's slot is reused
	struct drm_display_mode *custom[PD_FB_MAX_CUSTOM];
	int ncustom;
	struct pd_drm_fb_info info;
};

static struct {
	struct mutex lock;
	struct drm_device *dev;
	// the client of the device that drives the displays
	struct drm_client_dev *client;
	bool client_ready;
	// drm_client_register calls hotplug at once, setup has just probed
	bool registering;
	// the newest buffer's kernel mapping, a pdfb_console=1 boot draws the console there
	void *vaddr;
	struct pd_fb_display displays[PD_DRM_FB_MAX_DISPLAYS];
	// display indices handed out so far, a dark one keeps its index for when it comes back
	int ndisplays;
} pdfb;

#if defined(PD_DRM_FB_CURSOR) && defined(CONFIG_DRM_NOUVEAU)
// Cursor motion reads the display routing under this lock, independently of scanout waits.
// Writers hold pdfb.lock first.
static DEFINE_MUTEX(pd_fb_cursor_mutex);
#endif

static void
pd_fb_lock_cursor(void)
{
#if defined(PD_DRM_FB_CURSOR) && defined(CONFIG_DRM_NOUVEAU)
	mutex_lock(&pd_fb_cursor_mutex);
#endif
}

static void
pd_fb_unlock_cursor(void)
{
#if defined(PD_DRM_FB_CURSOR) && defined(CONFIG_DRM_NOUVEAU)
	mutex_unlock(&pd_fb_cursor_mutex);
#endif
}

long pd_drm_tunable_long(const char *path, long def);
#ifdef I915
u32 pd_i915_backlight_floor(struct drm_connector *connector, u32 safe);
#endif

// EDIDs that replace a connector's own after each probe, set through set_edid
static struct {
	int connector_id;
	const struct drm_edid *edid;
} pd_fb_overrides[PD_FB_MAX_OVERRIDES];

#ifdef PD_DRM_FB_DRIVER_BUFFERS
// another driver (i915) places scanout buffers its own way, see pd_i915_fb.c
struct drm_client_buffer *pd_drm_fb_alloc_pinned(struct drm_client_dev *client,
    u32 width, u32 height, u64 *phys);
void pd_drm_fb_free_pinned(struct drm_client_buffer *buf);

static void
pd_fb_free_buffer(struct drm_client_buffer *buf)
{
	if (buf != NULL)
		pd_drm_fb_free_pinned(buf);
}

static struct drm_client_buffer *
pd_fb_alloc_pinned(u32 width, u32 height, u64 *phys)
{
	return pd_drm_fb_alloc_pinned(pdfb.client, width, height, phys);
}
#else
static void
pd_fb_free_buffer(struct drm_client_buffer *buf)
{
	struct amdgpu_bo *abo;

	if (buf == NULL)
		return;
	abo = gem_to_amdgpu_bo(buf->gem);
	if (amdgpu_bo_reserve(abo, true) == 0) {
		amdgpu_bo_unpin(abo);
		amdgpu_bo_unreserve(abo);
	}
	drm_client_framebuffer_delete(buf);
}

// eight colour bars across the buffer, to tell a scanout fault from a compositor one
static void
pd_fb_pattern(struct iosys_map *map, u32 width, u32 height, u32 pitch)
{
	static const u32 bars[8] = {
		0xffffff, 0xffff00, 0x00ffff, 0x00ff00, 0xff00ff, 0xff0000, 0x0000ff, 0x000000,
	};
	u32 *row;
	u32 x, y;

	row = kmalloc_array(width, sizeof(*row), GFP_KERNEL);
	if (row == NULL)
		return;
	for (x = 0; x < width; x++)
		row[x] = bars[x * 8 / width];
	for (y = 0; y < height; y++)
		iosys_map_memcpy_to(map, (size_t)y * pitch, row, width * sizeof(*row));
	kfree(row);
}

// a cleared XRGB8888 client buffer pinned in cpu visible vram, and where it is
static struct drm_client_buffer *
pd_fb_alloc_pinned(u32 width, u32 height, u64 *phys)
{
	struct amdgpu_device *adev = drm_to_adev(pdfb.dev);
	struct drm_client_buffer *buf;
	struct amdgpu_bo *abo;
	struct iosys_map map;
	u64 offset;
	int ret;

	buf = drm_client_framebuffer_create(pdfb.client, width, height, DRM_FORMAT_XRGB8888);
	if (IS_ERR(buf))
		return buf;

	// scanout and the cpu aperture both need it in visible vram, for good
	abo = gem_to_amdgpu_bo(buf->gem);
	ret = amdgpu_bo_reserve(abo, false);
	if (ret != 0) {
		drm_client_framebuffer_delete(buf);
		return ERR_PTR(ret);
	}
	abo->flags |= AMDGPU_GEM_CREATE_CPU_ACCESS_REQUIRED;
	ret = amdgpu_bo_pin(abo, AMDGPU_GEM_DOMAIN_VRAM);
	offset = ret == 0 ? amdgpu_bo_gpu_offset(abo) - adev->gmc.vram_start : 0;
	amdgpu_bo_unreserve(abo);
	if (ret != 0) {
		drm_err(pdfb.dev, "pdfb: pin in vram failed %d\n", ret);
		drm_client_framebuffer_delete(buf);
		return ERR_PTR(ret);
	}
	if (offset + (u64)buf->fb->pitches[0] * height > adev->gmc.visible_vram_size) {
		drm_err(pdfb.dev, "pdfb: buffer at 0x%llx is past visible vram\n", offset);
		pd_fb_free_buffer(buf);
		return ERR_PTR(-ENOSPC);
	}
	// boot-arg pdfb_clear=0 leaves the buffer as vram held it, the clear is the first cpu write this high
	// in a large bar
	drm_info(pdfb.dev, "pdfb: buffer at vram offset 0x%llx, clearing through the bar\n", offset);
	pdfb.vaddr = NULL;
	if (drm_client_buffer_vmap(buf, &map) == 0) {
		pdfb.vaddr = map.is_iomem ? (void *)map.vaddr_iomem : map.vaddr;
		if (pd_drm_tunable_long("pdfb.clear", 1) != 0)
			iosys_map_memset(&map, 0, 0, (size_t)buf->fb->pitches[0] * height);
		// boot-arg pdfb_pattern=1 draws colour bars where the clear left black
		if (pd_drm_tunable_long("pdfb.pattern", 0) != 0)
			pd_fb_pattern(&map, width, height, buf->fb->pitches[0]);
	}
	drm_info(pdfb.dev, "pdfb: buffer ready\n");
	*phys = adev->gmc.aper_base + offset;
	return buf;
}
#endif

// waits for the display's last nonblocking flip to reach the screen, a frame at most. Takes pdfb.lock
static int
pd_fb_wait_flip(struct pd_fb_display *d)
{
	struct drm_crtc_commit *commit = d->pending;
	int ret = 0;

	if (commit == NULL)
		return 0;
	// 100 ms is several frames at any refresh rate, longer means the CRTC stopped.
	if (wait_for_completion_timeout(&commit->flip_done, msecs_to_jiffies(PD_FB_FLIP_TIMEOUT_MS)) == 0) {
		drm_dbg_kms(pdfb.dev, "pdfb: timed out waiting for flip\n");
		ret = -EBUSY;
	}
	d->pending = NULL;
	drm_crtc_commit_put(commit);
	return ret;
}

static void
pd_fb_drop_back(struct pd_fb_display *d)
{
	(void)pd_fb_wait_flip(d);
	pd_fb_free_buffer(d->back);
	d->back = NULL;
	d->front = 0;
}

static void
pd_fb_forget_modes(struct pd_fb_display *d)
{
	int i;

	for (i = 0; i < d->nmodes; i++)
		drm_mode_destroy(pdfb.dev, d->modes[i]);
	d->nmodes = 0;
}

static struct pd_fb_display *
pd_fb_display(int index)
{
	if (index < 0 || index >= pdfb.ndisplays)
		return NULL;
	return &pdfb.displays[index];
}

// snapshots the display's connector modes, the current one first
static void
pd_fb_collect_modes(struct pd_fb_display *d)
{
	struct drm_mode_set *modeset = d->sets[0];
	struct drm_connector *connector = modeset->connectors[0];
	struct drm_display_mode *mode;

	pd_fb_forget_modes(d);
	d->modes[d->nmodes++] = drm_mode_duplicate(pdfb.dev, modeset->mode);
	mutex_lock(&pdfb.dev->mode_config.mutex);
	list_for_each_entry(mode, &connector->modes, head) {
		if (d->nmodes == PD_FB_MAX_MODES)
			break;
		if (drm_mode_match(mode, modeset->mode, DRM_MODE_MATCH_TIMINGS))
			continue;
		d->modes[d->nmodes++] = drm_mode_duplicate(pdfb.dev, mode);
	}
	mutex_unlock(&pdfb.dev->mode_config.mutex);
	for (int i = 0; i < d->ncustom && d->nmodes < PD_FB_MAX_MODES; i++) {
		if (!drm_mode_match(d->custom[i], modeset->mode, DRM_MODE_MATCH_TIMINGS))
			d->modes[d->nmodes++] = drm_mode_duplicate(pdfb.dev, d->custom[i]);
	}
}

// a mode's refresh in mHz from its timing, rounding as drm_mode_vrefresh does for Hz
static u32
pd_fb_mode_mhz(const struct drm_display_mode *mode)
{
	u64 num, den;

	if (mode->htotal == 0 || mode->vtotal == 0)
		return 0;
	num = (u64)mode->clock * 1000 * 1000;
	den = (u64)mode->htotal * mode->vtotal;
	if (mode->flags & DRM_MODE_FLAG_INTERLACE)
		num *= 2;
	if (mode->flags & DRM_MODE_FLAG_DBLSCAN)
		den *= 2;
	if (mode->vscan > 1)
		den *= mode->vscan;
	return (u32)((num + den / 2) / den);
}

// the connector's EDID override, NULL when it has none
static const struct drm_edid *
pd_fb_override(int connector_id)
{
	for (int i = 0; i < PD_FB_MAX_OVERRIDES; i++) {
		if (pd_fb_overrides[i].edid != NULL && pd_fb_overrides[i].connector_id == connector_id)
			return pd_fb_overrides[i].edid;
	}
	return NULL;
}

// a connector with an override gets the override's modes in place of the ones the driver read, and
// its modeset the override's preferred mode. The driver's own EDID read comes back with the next
// probe, so this runs after every probe
static void
pd_fb_apply_overrides(void)
{
	struct drm_mode_set *modeset;

	mutex_lock(&pdfb.client->modeset_mutex);
	drm_client_for_each_modeset(modeset, pdfb.client) {
		struct drm_display_mode *mode, *tmp, *pick = NULL;
		struct drm_connector *connector;
		const struct drm_edid *edid;
		int count;

		if (modeset->mode == NULL || modeset->num_connectors != 1)
			continue;
		connector = modeset->connectors[0];
		edid = pd_fb_override(connector->base.id);
		if (edid == NULL)
			continue;
		mutex_lock(&pdfb.dev->mode_config.mutex);
		drm_edid_connector_update(connector, edid);
		list_for_each_entry_safe(mode, tmp, &connector->modes, head) {
			list_del(&mode->head);
			drm_mode_destroy(pdfb.dev, mode);
		}
		count = drm_edid_connector_add_modes(connector);
		list_for_each_entry_safe(mode, tmp, &connector->probed_modes, head)
			list_move_tail(&mode->head, &connector->modes);
		list_for_each_entry(mode, &connector->modes, head) {
			if (pick == NULL || (mode->type & DRM_MODE_TYPE_PREFERRED) != 0) {
				pick = mode;
				if ((mode->type & DRM_MODE_TYPE_PREFERRED) != 0)
					break;
			}
		}
		if (pick != NULL) {
			drm_mode_destroy(pdfb.dev, modeset->mode);
			modeset->mode = drm_mode_duplicate(pdfb.dev, pick);
		}
		mutex_unlock(&pdfb.dev->mode_config.mutex);
		drm_info(pdfb.dev, "pdfb: %s uses its EDID override, %d modes\n", connector->name, count);
	}
	mutex_unlock(&pdfb.client->modeset_mutex);
}

// the probe picks the connector's preferred mode, which is the EDID's first detailed timing and
// usually 60 Hz. Each display gets that resolution at the highest refresh its connector lists, as a
// Linux desktop does. old[] keeps the modes it replaced so a commit the link refuses can go back.
// Boot-arg pdfb_maxrefresh=0 keeps the preferred mode as before
static int
pd_fb_prefer_max_refresh(struct drm_mode_set **sets, struct drm_display_mode **old, int max)
{
	struct drm_mode_set *modeset;
	int n = 0;

	if (pd_drm_tunable_long("pdfb.maxrefresh", 1) == 0)
		return 0;
	mutex_lock(&pdfb.client->modeset_mutex);
	mutex_lock(&pdfb.dev->mode_config.mutex);
	drm_client_for_each_modeset(modeset, pdfb.client) {
		struct drm_display_mode *cur = modeset->mode, *mode, *best = NULL;
		u32 best_mhz;

		// a mirrored modeset shows one mode on every connector, it stays as the probe chose
		if (cur == NULL || modeset->num_connectors != 1 || n == max)
			continue;
		best_mhz = pd_fb_mode_mhz(cur);
		list_for_each_entry(mode, &modeset->connectors[0]->modes, head) {
			u32 mhz;

			if (mode->hdisplay != cur->hdisplay || mode->vdisplay != cur->vdisplay ||
			    (mode->flags & DRM_MODE_FLAG_INTERLACE) != (cur->flags & DRM_MODE_FLAG_INTERLACE) ||
			    mode->status != MODE_OK)
				continue;
			mhz = pd_fb_mode_mhz(mode);
			if (mhz > best_mhz) {
				best = mode;
				best_mhz = mhz;
			}
		}
		if (best == NULL)
			continue;
		drm_info(pdfb.dev, "pdfb: %s %ux%u at %u.%03u Hz in place of %u.%03u Hz\n",
		    modeset->connectors[0]->name, best->hdisplay, best->vdisplay, best_mhz / 1000, best_mhz % 1000,
		    pd_fb_mode_mhz(cur) / 1000, pd_fb_mode_mhz(cur) % 1000);
		sets[n] = modeset;
		old[n++] = cur;
		modeset->mode = drm_mode_duplicate(pdfb.dev, best);
	}
	mutex_unlock(&pdfb.dev->mode_config.mutex);
	mutex_unlock(&pdfb.client->modeset_mutex);
	return n;
}

// gives every lit modeset a display: its connector's slot when it had one, else a free slot, and with
// boot-arg pdfb_mirror=1 all of them share display 0 as before
static int
pd_fb_assign_displays(void)
{
	struct drm_mode_set *modeset;
	bool mirror = pd_drm_tunable_long("pdfb.mirror", 0) != 0;
	int lit = 0;

	for (int i = 0; i < PD_DRM_FB_MAX_DISPLAYS; i++) {
		pdfb.displays[i].lit = false;
		pdfb.displays[i].nsets = 0;
	}
	drm_client_for_each_modeset(modeset, pdfb.client) {
		struct pd_fb_display *d = NULL;
		int id;

		if (modeset->mode == NULL || modeset->num_connectors == 0)
			continue;
		id = modeset->connectors[0]->base.id;
		if (mirror) {
			d = &pdfb.displays[0];
			if (d->connector_id == 0)
				d->connector_id = id;
		} else {
			for (int i = 0; i < PD_DRM_FB_MAX_DISPLAYS && d == NULL; i++) {
				if (pdfb.displays[i].connector_id == id)
					d = &pdfb.displays[i];
			}
			for (int i = 0; i < PD_DRM_FB_MAX_DISPLAYS && d == NULL; i++) {
				if (pdfb.displays[i].connector_id == 0) {
					d = &pdfb.displays[i];
					d->connector_id = id;
				}
			}
		}
		if (d == NULL || d->nsets == PD_FB_MAX_SETS) {
			drm_info(pdfb.dev, "pdfb: no display slot left for %s\n", modeset->connectors[0]->name);
			continue;
		}
		d->sets[d->nsets++] = modeset;
		d->lit = true;
		lit++;
		if (d - pdfb.displays >= pdfb.ndisplays)
			pdfb.ndisplays = d - pdfb.displays + 1;
	}
	return lit;
}

// every crtc of a display keeps its own mode and scans the display's buffer from its top-left
// corner, so the buffer covers the largest and the drawing area the smallest
static void
pd_fb_bounds(struct pd_fb_display *d, u32 *maxw, u32 *maxh, u32 *minw, u32 *minh)
{
	*maxw = *maxh = 0;
	*minw = *minh = U32_MAX;
	for (int i = 0; i < d->nsets; i++) {
		*maxw = max_t(u32, *maxw, d->sets[i]->mode->hdisplay);
		*maxh = max_t(u32, *maxh, d->sets[i]->mode->vdisplay);
		*minw = min_t(u32, *minw, d->sets[i]->mode->hdisplay);
		*minh = min_t(u32, *minh, d->sets[i]->mode->vdisplay);
	}
}

static void
pd_fb_set_scanout(struct pd_fb_display *d, struct drm_client_buffer *buf)
{
	for (int i = 0; i < d->nsets; i++)
		d->sets[i]->fb = buf != NULL ? buf->fb : NULL;
}

#ifdef PD_DRM_FB_CURSOR
void pd_drm_fb_flush_cursor(void);
#ifdef CONFIG_DRM_NOUVEAU
int pd_drm_fb_move_cursor(struct drm_plane *plane, s32 x, s32 y);
#endif

// Only touch the cursor plane, without scheduling a primary plane flip.
static int
pd_fb_commit_cursor(struct pd_fb_display *d, struct drm_framebuffer *fb, s32 x, s32 y)
{
	struct drm_modeset_acquire_ctx ctx;
	struct drm_atomic_state *state;
	int ret;

	DRM_MODESET_LOCK_ALL_BEGIN(pdfb.dev, ctx, 0, ret);
	state = drm_atomic_state_alloc(pdfb.dev);
	if (state == NULL) {
		ret = -ENOMEM;
		goto unlock;
	}
	state->acquire_ctx = &ctx;
	state->allow_modeset = false;
#ifdef CONFIG_DRM_NOUVEAU
	// Match DRM's legacy cursor ioctl when changing the cursor image.
	state->legacy_cursor_update = true;
#endif
	for (int i = 0; i < d->nsets; i++) {
		struct drm_crtc *crtc = d->sets[i]->crtc;
		struct drm_plane *plane = crtc->cursor;
		struct drm_plane_state *ps;

		if (plane == NULL || (fb != NULL &&
		    !drm_plane_has_format(plane, DRM_FORMAT_ARGB8888, DRM_FORMAT_MOD_LINEAR))) {
			ret = -EOPNOTSUPP;
			goto put;
		}
		ps = drm_atomic_get_plane_state(state, plane);
		if (IS_ERR(ps)) {
			ret = PTR_ERR(ps);
			goto put;
		}
		ret = drm_atomic_set_crtc_for_plane(ps, fb != NULL ? crtc : NULL);
		if (ret != 0)
			goto put;
		drm_atomic_set_fb_for_plane(ps, fb);
		if (fb != NULL) {
			ps->crtc_x = x;
			ps->crtc_y = y;
			ps->crtc_w = fb->width;
			ps->crtc_h = fb->height;
			ps->src_x = 0;
			ps->src_y = 0;
			ps->src_w = fb->width << 16;
			ps->src_h = fb->height << 16;
		}
	}
	ret = drm_atomic_commit(state);
put:
	drm_atomic_state_put(state);
unlock:
	DRM_MODESET_LOCK_ALL_END(pdfb.dev, ctx, ret);
	return ret;
}

static int
pd_amdgpu_fb_cursor_image(int display, const u32 *pixels, u32 width, u32 height)
{
	struct drm_client_buffer *next = NULL;
	struct pd_fb_display *d;
	struct iosys_map map;
	int ret = -ENODEV;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d == NULL || !d->lit || d->nsets == 0)
		goto out;
	if (pixels == NULL && d->cursor == NULL) {
		ret = 0;
		goto out;
	}
	if (pixels != NULL) {
		u32 pitch;

		ret = -EOPNOTSUPP;
		if (pd_drm_tunable_long("pdfb.cursor", 1) == 0 ||
		    pdfb.dev->mode_config.cursor_width < PD_FB_CURSOR_SIZE ||
		    pdfb.dev->mode_config.cursor_height < PD_FB_CURSOR_SIZE ||
		    width == 0 || height == 0 || width > PD_FB_CURSOR_SIZE || height > PD_FB_CURSOR_SIZE)
			goto out;
		// The cursor plane wants a square surface. A 64px row also matches
		// Nouveau's 256-byte dumb-buffer alignment.
		next = drm_client_framebuffer_create(pdfb.client, PD_FB_CURSOR_SIZE,
		    PD_FB_CURSOR_SIZE, DRM_FORMAT_ARGB8888);
		if (IS_ERR(next)) {
			ret = PTR_ERR(next);
			next = NULL;
			goto out;
		}
		ret = drm_client_buffer_vmap(next, &map);
		if (ret != 0)
			goto out;
		pitch = next->fb->pitches[0];
		iosys_map_memset(&map, 0, 0, (size_t)pitch * PD_FB_CURSOR_SIZE);
		for (u32 row = 0; row < height; row++)
			iosys_map_memcpy_to(&map, (size_t)row * pitch,
			    pixels + row * width, width * sizeof(*pixels));
		pd_drm_fb_flush_cursor();
		drm_client_buffer_vunmap(next);
	}
	pd_fb_lock_cursor();
	ret = pd_fb_commit_cursor(d, next != NULL ? next->fb : NULL, d->cursor_x, d->cursor_y);
	if (ret == 0) {
		drm_client_framebuffer_delete(d->cursor);
		d->cursor = next;
		next = NULL;
	}
	pd_fb_unlock_cursor();
out:
	drm_client_framebuffer_delete(next);
	if (ret != 0 && pixels != NULL)
		drm_dbg_kms(pdfb.dev, "pdfb: cursor image rejected for display %d (%d)\n", display, ret);
	mutex_unlock(&pdfb.lock);
	return ret;
}

static int
pd_amdgpu_fb_cursor_move(int display, s32 x, s32 y)
{
	struct pd_fb_display *d;
	int ret = -ENODEV;

	// The cursor channel takes signed 16-bit coordinates.
	if (x < -32768 || x > 32767 || y < -32768 || y > 32767)
		return -EINVAL;
#ifdef CONFIG_DRM_NOUVEAU
	pd_fb_lock_cursor();
#else
	mutex_lock(&pdfb.lock);
#endif
	d = pd_fb_display(display);
	if (d != NULL && d->lit && d->nsets != 0 && d->cursor != NULL) {
		ret = 0;
		if (!d->off && (d->cursor_x != x || d->cursor_y != y)) {
#ifdef CONFIG_DRM_NOUVEAU
			for (int i = 0; i < d->nsets && ret == 0; i++)
				ret = pd_drm_fb_move_cursor(d->sets[i]->crtc->cursor, x, y);
#else
			ret = pd_fb_commit_cursor(d, d->cursor->fb, x, y);
#endif
		}
		if (ret == 0) {
			d->cursor_x = x;
			d->cursor_y = y;
		}
	}
#ifdef CONFIG_DRM_NOUVEAU
	pd_fb_unlock_cursor();
#else
	mutex_unlock(&pdfb.lock);
#endif
	return ret;
}
#endif

// a fresh pinned buffer for every lit display whose size changed, then one commit for all of them,
// the old buffers go once the new ones are on screen
static int
pd_fb_light(void)
{
	struct drm_client_buffer *fresh[PD_DRM_FB_MAX_DISPLAYS] = { NULL };
	struct drm_client_buffer *stale[PD_DRM_FB_MAX_DISPLAYS] = { NULL };
	u64 phys[PD_DRM_FB_MAX_DISPLAYS] = { 0 };
	u32 maxw, maxh, minw, minh;
	int ret = 0;

	for (int i = 0; i < pdfb.ndisplays; i++) {
		struct pd_fb_display *d = &pdfb.displays[i];

		if (!d->lit)
			continue;
		pd_fb_bounds(d, &maxw, &maxh, &minw, &minh);
		if (d->buf != NULL && d->buf->fb->width == maxw && d->buf->fb->height == maxh)
			continue;
		fresh[i] = pd_fb_alloc_pinned(maxw, maxh, &phys[i]);
		if (IS_ERR(fresh[i])) {
			ret = PTR_ERR(fresh[i]);
			fresh[i] = NULL;
			goto undo;
		}
	}

	// boot-arg pdfb_commit=0 makes and clears the buffers but never scans them out
	if (pd_drm_tunable_long("pdfb.commit", 1) == 0) {
		drm_info(pdfb.dev, "pdfb: pdfb_commit=0, not committing\n");
		ret = -ENODEV;
		goto undo;
	}
	// boot-arg pdfb_console=1 moves the console onto display 0's buffer first, so the commit's own
	// messages show on the screen it lights, drm_debug=N sets drm's debug categories
	if (pd_drm_tunable_long("pdfb.console", 0) != 0 && pdfb.vaddr != NULL && fresh[0] != NULL) {
		extern void pdos_console_redirect(void *va, u32 width, u32 height, u32 pitch);
		extern unsigned long __drm_debug;

		__drm_debug = (unsigned long)pd_drm_tunable_long("drm.debug", (long)__drm_debug);
		pd_fb_bounds(&pdfb.displays[0], &maxw, &maxh, &minw, &minh);
		pdos_console_redirect(pdfb.vaddr, minw, minh, fresh[0]->fb->pitches[0]);
	}
	for (int i = 0; i < pdfb.ndisplays; i++) {
		struct pd_fb_display *d = &pdfb.displays[i];

		if (!d->lit)
			continue;
		pd_fb_bounds(d, &maxw, &maxh, &minw, &minh);
		drm_info(pdfb.dev, "pdfb: committing display %d %ux%u on %s\n", i, maxw, maxh,
		    d->sets[0]->connectors[0]->name);
		pd_fb_set_scanout(d, fresh[i] != NULL ? fresh[i] : d->buf);
	}
	ret = drm_client_modeset_commit(pdfb.client);
	drm_info(pdfb.dev, "pdfb: commit returned %d\n", ret);
	if (ret != 0) {
		drm_err(pdfb.dev, "pdfb: commit failed %d\n", ret);
		for (int i = 0; i < pdfb.ndisplays; i++) {
			if (pdfb.displays[i].lit)
				pd_fb_set_scanout(&pdfb.displays[i], pdfb.displays[i].buf);
		}
		goto undo;
	}

	for (int i = 0; i < pdfb.ndisplays; i++) {
		struct pd_fb_display *d = &pdfb.displays[i];

		if (!d->lit) {
			// a display that went dark keeps its index, its buffers go
#ifdef PD_DRM_FB_CURSOR
			drm_client_framebuffer_delete(d->cursor);
			d->cursor = NULL;
#endif
			if (d->buf != NULL) {
				pd_fb_drop_back(d);
				stale[i] = d->buf;
				d->buf = NULL;
			}
			memset(&d->info, 0, sizeof(d->info));
			continue;
		}
		if (fresh[i] != NULL) {
			// a new size means new buffers, the flip pair is made again on demand
			pd_fb_drop_back(d);
			stale[i] = d->buf;
			d->buf = fresh[i];
			d->info.phys = phys[i];
		} else if (d->front != 0) {
			// a relight puts buffer 0 back on screen
			d->front = 0;
		}
		// the commit above turned every lit display on
		d->off = false;
		pd_fb_bounds(d, &maxw, &maxh, &minw, &minh);
		// the console and the compositor draw in the area every crtc of the display shows
		d->info.width = minw;
		d->info.height = minh;
		d->info.pitch = d->buf->fb->pitches[0];
		d->info.refresh = drm_mode_vrefresh(d->sets[0]->mode);
#ifdef PD_DRM_FB_CURSOR
		// drm_client_modeset_commit disables non-primary planes during a modeset.
		if (d->cursor != NULL)
			(void)pd_fb_commit_cursor(d, d->cursor->fb, d->cursor_x, d->cursor_y);
#endif
		if (minw != maxw || minh != maxh)
			drm_info(pdfb.dev, "pdfb: display %d mirrors unequal crtcs, buffer %ux%u, drawing in %ux%u\n",
			    i, maxw, maxh, minw, minh);
		drm_info(pdfb.dev, "pdfb: display %d is %ux%u@%u pitch %u at phys 0x%llx\n", i, d->info.width,
		    d->info.height, d->info.refresh, d->info.pitch, (unsigned long long)d->info.phys);
	}
	for (int i = 0; i < PD_DRM_FB_MAX_DISPLAYS; i++)
		pd_fb_free_buffer(stale[i]);
	return 0;

undo:
	for (int i = 0; i < PD_DRM_FB_MAX_DISPLAYS; i++)
		pd_fb_free_buffer(fresh[i]);
	return ret;
}

// probes, picks the preferred mode (or pdfb_mode=WxH) and lights it
// an output that reports a display but never answers on aux has no edid, training its link hangs the
// commit, so it stays dark as long as another output answered
static void
pd_fb_drop_silent_outputs(void)
{
	struct drm_mode_set *modeset;
	bool answered = false;

	mutex_lock(&pdfb.client->modeset_mutex);
	drm_client_for_each_modeset(modeset, pdfb.client) {
		if (modeset->mode != NULL && modeset->num_connectors > 0 &&
		    modeset->connectors[0]->edid_blob_ptr != NULL)
			answered = true;
	}
	drm_client_for_each_modeset(modeset, pdfb.client) {
		if (!answered || modeset->mode == NULL || modeset->num_connectors == 0 ||
		    modeset->connectors[0]->edid_blob_ptr != NULL)
			continue;
		drm_info(pdfb.dev, "pdfb: %s reports a display but gave no edid, leaving it dark\n",
		    modeset->connectors[0]->name);
		drm_mode_destroy(pdfb.dev, modeset->mode);
		modeset->mode = NULL;
		modeset->fb = NULL;
		for (unsigned int i = 0; i < modeset->num_connectors; i++)
			drm_connector_put(modeset->connectors[i]);
		modeset->num_connectors = 0;
	}
	mutex_unlock(&pdfb.client->modeset_mutex);
}

static bool
pd_fb_internal_type(int type)
{
	return type == DRM_MODE_CONNECTOR_eDP || type == DRM_MODE_CONNECTOR_LVDS ||
	    type == DRM_MODE_CONNECTOR_DSI;
}

// a lit output with a monitor behind it: connected with an EDID, or a built-in panel. An output that
// is lit only because nothing better was found (status unknown, or no EDID) does not count
static bool
pd_fb_has_real_display(void)
{
	struct drm_mode_set *modeset;
	bool found = false;

	mutex_lock(&pdfb.client->modeset_mutex);
	drm_client_for_each_modeset(modeset, pdfb.client) {
		struct drm_connector *connector;

		if (modeset->mode == NULL || modeset->num_connectors == 0)
			continue;
		connector = modeset->connectors[0];
		if (connector->status == connector_status_connected &&
		    (connector->edid_blob_ptr != NULL || pd_fb_internal_type(connector->connector_type)))
			found = true;
	}
	mutex_unlock(&pdfb.client->modeset_mutex);
	return found;
}

// strict leaves the device dark unless a real display is there, so a gpu with only a phantom
// output does not take the screens from one with a monitor
static int
pd_fb_probe_and_light(bool strict)
{
	struct drm_mode_set *modeset, *lit;
	struct drm_display_mode *mode;
	long want = pd_drm_tunable_long("pdfb.mode", 0);
	int ret;

	struct drm_connector_list_iter iter;
	struct drm_connector *connector;

	struct drm_mode_set *raised[PD_FB_MAX_SETS];
	struct drm_display_mode *lowered[PD_FB_MAX_SETS];
	int nraised = 0;

	ret = drm_client_modeset_probe(pdfb.client, 0, 0);
	if (ret != 0)
		return ret;
	pd_fb_drop_silent_outputs();
	pd_fb_apply_overrides();
	// each gpu reports its connectors, so a multi-gpu log shows which card has the monitor
	char summary[160] = "";
	size_t used = 0;
	drm_connector_list_iter_begin(pdfb.dev, &iter);
	drm_for_each_connector_iter(connector, &iter) {
		const char *state = connector->status == connector_status_connected ? "connected" :
		    connector->status == connector_status_disconnected ? "disconnected" : "unknown";
		const char *edid = connector->edid_blob_ptr != NULL ? "EDID read" : "no EDID";

		drm_info(pdfb.dev, "pdfb: %s (%s) %s, %s, %d modes\n", connector->name,
		    drm_get_connector_type_name(connector->connector_type), state, edid,
		    list_count_nodes(&connector->modes));
		if (used < sizeof(summary))
			used += snprintf(summary + used, sizeof(summary) - used, "%s%s %s %s",
			    used != 0 ? ", " : "", connector->name, state, edid);
	}
	drm_connector_list_iter_end(&iter);
	modeset = NULL;
	drm_client_for_each_modeset(lit, pdfb.client) {
		if (modeset == NULL && lit->mode != NULL && lit->num_connectors > 0)
			modeset = lit;
	}
	if (modeset == NULL) {
		// this line becomes the handover reason IOGOPFramebuffer prints
		drm_info(pdfb.dev, "no connected display: %s\n", summary);
		return -ENODEV;
	}
	if (strict && !pd_fb_has_real_display()) {
		drm_info(pdfb.dev, "pdfb: no monitor answered here (%s), trying the other gpus first\n", summary);
		return -ENODEV;
	}

	// boot-arg pdfb_mode=WWWWHHHH picks a listed mode for the first display, 12800720 is 1280x720
	if (want > 0) {
		struct drm_connector *connector = modeset->connectors[0];
		int w = want / 10000, h = want % 10000;

		mutex_lock(&pdfb.dev->mode_config.mutex);
		list_for_each_entry(mode, &connector->modes, head) {
			if (mode->hdisplay == w && mode->vdisplay == h) {
				drm_mode_destroy(pdfb.dev, modeset->mode);
				modeset->mode = drm_mode_duplicate(pdfb.dev, mode);
				break;
			}
		}
		mutex_unlock(&pdfb.dev->mode_config.mutex);
	} else {
		nraised = pd_fb_prefer_max_refresh(raised, lowered, PD_FB_MAX_SETS);
	}

	// boot-arg pdfb_light=0 probes and logs the mode but leaves the displays alone, to tell a hang
	// in the modeset from one before it
	if (pd_drm_tunable_long("pdfb.light", 1) == 0) {
		drm_info(pdfb.dev, "pdfb: would light %ux%u@%d, pdfb_light=0 leaves it dark\n",
		    modeset->mode->hdisplay, modeset->mode->vdisplay, drm_mode_vrefresh(modeset->mode));
		for (int i = 0; i < nraised; i++)
			drm_mode_destroy(pdfb.dev, lowered[i]);
		return -ENODEV;
	}
	pd_fb_lock_cursor();
	pd_fb_assign_displays();
	ret = pd_fb_light();
	// a link that cannot carry the faster mode (bandwidth, a cable) gets the preferred one back
	if (ret != 0 && nraised > 0) {
		drm_info(pdfb.dev, "pdfb: commit at the highest refresh failed (%d), back to the preferred modes\n", ret);
		mutex_lock(&pdfb.client->modeset_mutex);
		for (int i = 0; i < nraised; i++) {
			drm_mode_destroy(pdfb.dev, raised[i]->mode);
			raised[i]->mode = lowered[i];
		}
		mutex_unlock(&pdfb.client->modeset_mutex);
		nraised = 0;
		ret = pd_fb_light();
	}
	pd_fb_unlock_cursor();
	for (int i = 0; i < nraised; i++)
		drm_mode_destroy(pdfb.dev, lowered[i]);
	if (ret == 0) {
		for (int i = 0; i < pdfb.ndisplays; i++) {
			if (pdfb.displays[i].lit)
				pd_fb_collect_modes(&pdfb.displays[i]);
			else
				pd_fb_forget_modes(&pdfb.displays[i]);
		}
	}
	// boot-arg pdfb_register=0 lights the displays but keeps them from IOKit, to tell a hang in the
	// modeset from one in the framebuffer handover
	if (ret == 0 && pd_drm_tunable_long("pdfb.register", 1) == 0) {
		drm_info(pdfb.dev, "pdfb: lit, pdfb_register=0 keeps it from IOKit\n");
		return -ENODEV;
	}
	return ret;
}

static bool
pd_fb_any_lit(void)
{
	for (int i = 0; i < pdfb.ndisplays; i++) {
		if (pdfb.displays[i].buf != NULL)
			return true;
	}
	return false;
}

// a panel is off by request and no other connector gained or lost a monitor
static bool
pd_fb_only_panels_off(void)
{
	struct drm_connector_list_iter iter;
	struct drm_connector *connector;
	bool off = false, same = true;

	for (int i = 0; i < pdfb.ndisplays; i++)
		off = off || (pdfb.displays[i].lit && pdfb.displays[i].off);
	if (!off)
		return false;
	drm_connector_list_iter_begin(pdfb.dev, &iter);
	drm_for_each_connector_iter(connector, &iter) {
		bool lit = false;

		if (pd_fb_internal_type(connector->connector_type))
			continue;
		for (int i = 0; i < pdfb.ndisplays; i++) {
			if (pdfb.displays[i].lit && pdfb.displays[i].connector_id == connector->base.id)
				lit = true;
		}
		if ((drm_helper_probe_detect(connector, NULL, false) == connector_status_connected) != lit)
			same = false;
	}
	drm_connector_list_iter_end(&iter);
	return same;
}

static int
pd_fb_hotplug(struct drm_client_dev *client)
{
	int ret, count;

	mutex_lock(&pdfb.lock);
	if (!pd_fb_any_lit() || pdfb.registering) {
		mutex_unlock(&pdfb.lock);
		return 0;
	}
	// a panel that is off can drop its hotplug line, lighting it for that would turn it on again
	if (pd_fb_only_panels_off()) {
		mutex_unlock(&pdfb.lock);
		drm_info(pdfb.dev, "pdfb: connector change without a new monitor, the panel stays off\n");
		return 0;
	}
	// the probe rebuilds the modesets, the old buffers stay until the new commit
	ret = pd_fb_probe_and_light(false);
	count = pdfb.ndisplays;
	mutex_unlock(&pdfb.lock);
	drm_info(pdfb.dev, "pdfb: connector change handled (%d)\n", ret);
	// every display's framebuffer hears it, display 0 also makes framebuffers for new indices
	for (int i = 0; ret == 0 && i < count; i++) {
		if (pd_drm_fb->changed != NULL && pd_drm_fb->changed_context[i] != NULL)
			pd_drm_fb->changed(pd_drm_fb->changed_context[i]);
	}
	return 0;
}

static const struct drm_client_funcs pd_fb_client_funcs = {
	.owner = THIS_MODULE,
	.hotplug = pd_fb_hotplug,
};

static int
pd_amdgpu_fb_setup(struct pd_drm_fb_info *info)
{
	int ret = -ENODEV;
	bool registering = false;

	mutex_lock(&pdfb.lock);
	// one display client drives the screens, a second set of framebuffers would fight it
	if (pdfb.client_ready) {
		mutex_unlock(&pdfb.lock);
		return -EBUSY;
	}
	// the first device with a monitor wins, the monitors may sit on any of them: an apu's output that
	// claims a display without an EDID must not beat the discrete card's monitor, so the first pass
	// takes only a real display and the second any lit output, as before
	for (int i = 0; ret != 0 && i < 2 * pd_fb_ndevs; i++) {
		int dev = i % pd_fb_ndevs;

		// one device is the same either way, its second pass would only probe it again
		if (pd_fb_ndevs == 1 && i == 1)
			break;
		if (!pd_fb_client_inited[dev]) {
			if (drm_client_init(pd_fb_devs[dev], &pd_fb_clients[dev], "pdfb", &pd_fb_client_funcs) != 0)
				continue;
			pd_fb_client_inited[dev] = true;
		}
		pdfb.dev = pd_fb_devs[dev];
		pdfb.client = &pd_fb_clients[dev];
		ret = pd_fb_probe_and_light(pd_fb_ndevs > 1 && i < pd_fb_ndevs);
		if (ret == 0) {
			pdfb.client_ready = true;
			registering = true;
		}
	}
	if (ret == 0)
		*info = pdfb.displays[0].info;
	mutex_unlock(&pdfb.lock);

	// registering calls the hotplug hook at once, which takes the lock itself
	if (registering) {
		pdfb.registering = true;
		drm_client_register(pdfb.client);
		pdfb.registering = false;
	}
	return ret;
}

static int
pd_amdgpu_fb_display_count(void)
{
	return pdfb.ndisplays;
}

static int
pd_amdgpu_fb_on_screen(int display, struct pd_drm_fb_info *info)
{
	struct pd_fb_display *d;
	int ret = -ENODEV;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d != NULL && d->buf != NULL) {
		*info = d->info;
		ret = 0;
	}
	mutex_unlock(&pdfb.lock);
	return ret;
}

static int
pd_amdgpu_fb_mode_count(int display)
{
	struct pd_fb_display *d = pd_fb_display(display);

	return d != NULL && d->lit ? d->nmodes : 0;
}

static int
pd_amdgpu_fb_get_mode(int display, int index, struct pd_drm_fb_mode *out)
{
	const struct drm_display_mode *mode;
	struct pd_fb_display *d;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d == NULL || index < 0 || index >= d->nmodes) {
		mutex_unlock(&pdfb.lock);
		return -EINVAL;
	}
	mode = d->modes[index];
	out->width = mode->hdisplay;
	out->height = mode->vdisplay;
	out->refresh = drm_mode_vrefresh(mode);
	out->preferred = (mode->type & DRM_MODE_TYPE_PREFERRED) != 0;
	out->refresh_mhz = pd_fb_mode_mhz(mode);
	out->clock_khz = mode->clock;
	out->hsync_start = mode->hsync_start;
	out->hsync_end = mode->hsync_end;
	out->htotal = mode->htotal;
	out->vsync_start = mode->vsync_start;
	out->vsync_end = mode->vsync_end;
	out->vtotal = mode->vtotal;
	out->flags = ((mode->flags & DRM_MODE_FLAG_PHSYNC) ? PD_DRM_FB_MODE_PHSYNC : 0) |
	    ((mode->flags & DRM_MODE_FLAG_PVSYNC) ? PD_DRM_FB_MODE_PVSYNC : 0) |
	    ((mode->flags & DRM_MODE_FLAG_INTERLACE) ? PD_DRM_FB_MODE_INTERLACE : 0) |
	    ((mode->type & DRM_MODE_TYPE_USERDEF) ? PD_DRM_FB_MODE_CUSTOM : 0);
	mutex_unlock(&pdfb.lock);
	return 0;
}

// a mode from a timing the caller worked out, CVT or a monitor's datasheet. The commit checks it
// against the link when the display switches to it
static int
pd_amdgpu_fb_add_mode(int display, const struct pd_drm_fb_mode *t)
{
	struct drm_display_mode *mode;
	struct pd_fb_display *d;
	int ret;

	if (t->width == 0 || t->height == 0 || t->clock_khz == 0 || t->width > 16384 || t->height > 16384 ||
	    t->hsync_start < t->width || t->hsync_end <= t->hsync_start || t->htotal < t->hsync_end ||
	    t->htotal > 32768 || t->vsync_start < t->height || t->vsync_end <= t->vsync_start ||
	    t->vtotal < t->vsync_end || t->vtotal > 32768 || (t->flags & PD_DRM_FB_MODE_INTERLACE) != 0)
		return -EINVAL;
	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d == NULL || !d->lit) {
		ret = -ENODEV;
		goto out;
	}
	for (int i = 0; i < d->nmodes; i++) {
		mode = d->modes[i];
		if (mode->hdisplay == t->width && mode->vdisplay == t->height && mode->clock == (int)t->clock_khz &&
		    mode->hsync_start == t->hsync_start && mode->hsync_end == t->hsync_end &&
		    mode->htotal == t->htotal && mode->vsync_start == t->vsync_start &&
		    mode->vsync_end == t->vsync_end && mode->vtotal == t->vtotal) {
			ret = i;
			goto out;
		}
	}
	if (d->ncustom == PD_FB_MAX_CUSTOM || d->nmodes == PD_FB_MAX_MODES) {
		ret = -ENOSPC;
		goto out;
	}
	mode = drm_mode_create(pdfb.dev);
	if (mode == NULL) {
		ret = -ENOMEM;
		goto out;
	}
	mode->clock = t->clock_khz;
	mode->hdisplay = t->width;
	mode->hsync_start = t->hsync_start;
	mode->hsync_end = t->hsync_end;
	mode->htotal = t->htotal;
	mode->vdisplay = t->height;
	mode->vsync_start = t->vsync_start;
	mode->vsync_end = t->vsync_end;
	mode->vtotal = t->vtotal;
	mode->flags = ((t->flags & PD_DRM_FB_MODE_PHSYNC) ? DRM_MODE_FLAG_PHSYNC : DRM_MODE_FLAG_NHSYNC) |
	    ((t->flags & PD_DRM_FB_MODE_PVSYNC) ? DRM_MODE_FLAG_PVSYNC : DRM_MODE_FLAG_NVSYNC);
	mode->type = DRM_MODE_TYPE_USERDEF;
	drm_mode_set_name(mode);
	d->custom[d->ncustom++] = mode;
	d->modes[d->nmodes] = drm_mode_duplicate(pdfb.dev, mode);
	ret = d->nmodes++;
	drm_info(pdfb.dev, "pdfb: display %d has a custom mode %ux%u, %u kHz, totals %ux%u, as mode %d\n",
	    display, t->width, t->height, t->clock_khz, t->htotal, t->vtotal, ret);
out:
	mutex_unlock(&pdfb.lock);
	return ret;
}

static int
pd_amdgpu_fb_edid(int display, void *buf, uint32_t size)
{
	struct drm_connector *connector;
	struct pd_fb_display *d;
	int ret = -ENODEV;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d != NULL && d->lit && d->nsets > 0 && d->sets[0]->num_connectors > 0) {
		connector = d->sets[0]->connectors[0];
		mutex_lock(&pdfb.dev->mode_config.mutex);
		ret = 0;
		if (connector->edid_blob_ptr != NULL) {
			ret = (int)min_t(size_t, connector->edid_blob_ptr->length, size);
			memcpy(buf, connector->edid_blob_ptr->data, ret);
		}
		mutex_unlock(&pdfb.dev->mode_config.mutex);
	}
	mutex_unlock(&pdfb.lock);
	return ret;
}

static int pd_fb_hotplug(struct drm_client_dev *client);

static int
pd_amdgpu_fb_set_edid(int display, const void *data, uint32_t size)
{
	const struct drm_edid *edid = NULL, *stale = NULL;
	struct drm_connector *connector;
	struct pd_fb_display *d;
	int id, slot = -1, ret = 0;

	if (size != 0) {
		if (size < 128 || size % 128 != 0 || size > 32768)
			return -EINVAL;
		edid = drm_edid_alloc(data, size);
		if (edid == NULL)
			return -ENOMEM;
		if (!drm_edid_valid(edid)) {
			drm_edid_free(edid);
			return -EINVAL;
		}
	}
	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d == NULL || !d->lit || d->nsets == 0 || d->sets[0]->num_connectors == 0) {
		mutex_unlock(&pdfb.lock);
		drm_edid_free(edid);
		return -ENODEV;
	}
	connector = d->sets[0]->connectors[0];
	id = connector->base.id;
	for (int i = 0; i < PD_FB_MAX_OVERRIDES; i++) {
		if (pd_fb_overrides[i].edid != NULL && pd_fb_overrides[i].connector_id == id)
			slot = i;
	}
	for (int i = 0; slot < 0 && i < PD_FB_MAX_OVERRIDES; i++) {
		if (pd_fb_overrides[i].edid == NULL)
			slot = i;
	}
	if (slot < 0) {
		ret = -ENOSPC;
	} else {
		stale = pd_fb_overrides[slot].edid;
		if (stale != NULL)
			drm_connector_get(connector);
		pd_fb_overrides[slot].connector_id = id;
		pd_fb_overrides[slot].edid = edid;
		edid = NULL;
		drm_info(pdfb.dev, "pdfb: display %d %s its EDID override\n", display, size != 0 ? "has" : "dropped");
	}
	mutex_unlock(&pdfb.lock);
	drm_edid_free(edid);
	if (ret != 0)
		return ret;
	// the modes it lists are gone, the probe makes the connector read its own EDID again
	if (stale != NULL) {
		mutex_lock(&pdfb.dev->mode_config.mutex);
		drm_edid_connector_update(connector, NULL);
		mutex_unlock(&pdfb.dev->mode_config.mutex);
		drm_connector_put(connector);
		drm_edid_free(stale);
	}
	return pd_fb_hotplug(pdfb.client);
}

// the display's crtcs take the mode, the others keep theirs and their buffers
static int
pd_amdgpu_fb_set_mode(int display, int index, struct pd_drm_fb_info *info)
{
	struct pd_fb_display *d;
	int ret;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d == NULL || !d->lit || index < 0 || index >= d->nmodes) {
		mutex_unlock(&pdfb.lock);
		return -EINVAL;
	}
	mutex_lock(&pdfb.client->modeset_mutex);
	for (int i = 0; i < d->nsets; i++) {
		drm_mode_destroy(pdfb.dev, d->sets[i]->mode);
		d->sets[i]->mode = drm_mode_duplicate(pdfb.dev, d->modes[index]);
	}
	mutex_unlock(&pdfb.client->modeset_mutex);
	pd_fb_lock_cursor();
	ret = pd_fb_light();
	pd_fb_unlock_cursor();
	if (ret == 0)
		*info = d->info;
	mutex_unlock(&pdfb.lock);
	return ret;
}

static void
pd_amdgpu_fb_release(void)
{
	struct drm_mode_set *modeset;

	mutex_lock(&pdfb.lock);
	pd_fb_lock_cursor();
	if (pd_fb_any_lit()) {
		// dark first, so nothing scans out of the buffers being freed
		drm_client_modeset_dpms(pdfb.client, DRM_MODE_DPMS_OFF);
		drm_client_for_each_modeset(modeset, pdfb.client)
			modeset->fb = NULL;
	}
	for (int i = 0; i < pdfb.ndisplays; i++) {
		struct pd_fb_display *d = &pdfb.displays[i];

#ifdef PD_DRM_FB_CURSOR
		drm_client_framebuffer_delete(d->cursor);
		d->cursor = NULL;
#endif
		pd_fb_drop_back(d);
		if (d->buf != NULL) {
			pd_fb_free_buffer(d->buf);
			d->buf = NULL;
			drm_info(pdfb.dev, "pdfb: display %d scanout buffer released\n", i);
		}
		pd_fb_forget_modes(d);
	}
	pd_fb_unlock_cursor();
	mutex_unlock(&pdfb.lock);
}

// the flip pair: buffer 0 is the one the display was lit with, buffer 1 is made here
static int
pd_amdgpu_fb_buffer(int display, int index, uint64_t *phys)
{
	struct pd_fb_display *d;
	int ret = 0;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d == NULL || d->buf == NULL || index < 0 || index > 1) {
		ret = -EINVAL;
	} else if (index == 0) {
		*phys = d->info.phys;
	} else {
		if (d->back == NULL) {
			// the same size as the scanout buffer, which can be larger than the drawing area
			struct drm_client_buffer *back = pd_fb_alloc_pinned(d->buf->fb->width,
			    d->buf->fb->height, &d->back_phys);
			if (IS_ERR(back))
				ret = PTR_ERR(back);
			else
				d->back = back;
		}
		if (ret == 0)
			*phys = d->back_phys;
	}
	mutex_unlock(&pdfb.lock);
	return ret;
}

#ifdef PD_DRM_FB_CUSTOM_COMMIT
static void
pd_fb_release_crtc_commit(struct completion *completion)
{
	struct drm_crtc_commit *commit = container_of(completion,
	    struct drm_crtc_commit, flip_done);

	drm_crtc_commit_put(commit);
}

static struct drm_pending_vblank_event *
pd_fb_alloc_flip_event(struct drm_crtc *crtc, struct drm_crtc_commit **out_commit)
{
	struct drm_crtc_commit *commit;
	struct drm_pending_vblank_event *event;

	commit = kzalloc(sizeof(*commit), GFP_KERNEL);
	event = kzalloc(sizeof(*event), GFP_KERNEL);
	if (commit == NULL || event == NULL) {
		kfree(event);
		kfree(commit);
		return NULL;
	}
	init_completion(&commit->flip_done);
	init_completion(&commit->hw_done);
	init_completion(&commit->cleanup_done);
	INIT_LIST_HEAD(&commit->commit_entry);
	kref_init(&commit->ref);
	commit->crtc = crtc;
	event->event.base.type = DRM_EVENT_FLIP_COMPLETE;
	event->event.base.length = sizeof(event->event.vbl);
	event->base.completion = &commit->flip_done;
	event->base.completion_release = pd_fb_release_crtc_commit;
	drm_crtc_commit_get(commit);
	*out_commit = commit;
	return event;
}
#endif

static int
pd_fb_commit_flip(struct pd_fb_display *d, struct drm_crtc *crtc, struct drm_framebuffer *fb,
    bool nonblock, struct drm_crtc_commit **out_commit)
{
	struct drm_modeset_acquire_ctx ctx;
	struct drm_atomic_state *state;
	struct drm_plane_state *plane_state;
	struct drm_crtc_state *crtc_state;
	struct drm_crtc_commit *commit = NULL;
#ifdef PD_DRM_FB_CUSTOM_COMMIT
	struct drm_pending_vblank_event *event = NULL;
#endif
	bool atomic = drm_drv_uses_atomic_modeset(pdfb.dev);
	bool lock_all = true;
	int ret;

	*out_commit = NULL;
#if defined(PD_DRM_FB_CURSOR) && defined(CONFIG_DRM_NOUVEAU)
	// Let the atomic state acquire the affected planes, leaving the cursor plane
	// available for immediate moves while the primary commit waits for vblank.
	lock_all = !atomic;
#endif
	/*
	 * The lock and backoff sequence below is adapted from DRM_MODESET_LOCK_ALL_BEGIN/END
	 * in Linux include/drm/drm_modeset_lock.h.
	 * https://git.kernel.org/pub/scm/linux/kernel/git/torvalds/linux.git/tree/include/drm/drm_modeset_lock.h?h=v6.14
	 *
	 * Copyright (C) 2014 Red Hat
	 * Author: Rob Clark <robdclark@gmail.com>
	 *
	 * Permission is hereby granted, free of charge, to any person obtaining a
	 * copy of this software and associated documentation files (the "Software"),
	 * to deal in the Software without restriction, including without limitation
	 * the rights to use, copy, modify, merge, publish, distribute, sublicense,
	 * and/or sell copies of the Software, and to permit persons to whom the
	 * Software is furnished to do so, subject to the following conditions:
	 *
	 * The above copyright notice and this permission notice shall be included in
	 * all copies or substantial portions of the Software.
	 *
	 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
	 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
	 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.  IN NO EVENT SHALL
	 * THE COPYRIGHT HOLDER(S) OR AUTHOR(S) BE LIABLE FOR ANY CLAIM, DAMAGES OR
	 * OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
	 * ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
	 * OTHER DEALINGS IN THE SOFTWARE.
	 */
	if (!atomic)
		mutex_lock(&pdfb.dev->mode_config.mutex);
	drm_modeset_acquire_init(&ctx, 0);
retry:
	if (lock_all) {
		ret = drm_modeset_lock_all_ctx(pdfb.dev, &ctx);
		if (ret)
			goto unlock;
	}
	if (!atomic) {
		// legacy display (nv04) has no atomic state, set_config swaps the base address only
		for (int i = 0; i < d->nsets; i++) {
			struct drm_mode_set set = *d->sets[i];

			set.fb = fb;
			ret = drm_mode_set_config_internal(&set);
			if (ret != 0)
				break;
		}
		goto unlock;
	}
	state = drm_atomic_state_alloc(pdfb.dev);
	if (state == NULL) {
		ret = -ENOMEM;
		goto unlock;
	}
	state->acquire_ctx = &ctx;
	// the display's crtcs flip in one commit, the other displays are left alone
	for (int i = 0; i < d->nsets; i++) {
		plane_state = drm_atomic_get_plane_state(state, d->sets[i]->crtc->primary);
		if (IS_ERR(plane_state)) {
			ret = PTR_ERR(plane_state);
			goto put;
		}
		drm_atomic_set_fb_for_plane(plane_state, fb);
	}
	// the crtc in the state, so the commit it gets can be waited on
	crtc_state = drm_atomic_get_crtc_state(state, crtc);
	if (IS_ERR(crtc_state)) {
		ret = PTR_ERR(crtc_state);
		goto put;
	}
	if (nonblock) {
#ifdef PD_DRM_FB_CUSTOM_COMMIT
		// drivers without drm_atomic_helper_setup_commit() (nvidia-drm) leave crtc_state->commit NULL;
		// attach a pending vblank event tied to our commit->flip_done completion so wait_flip paces flips
		if (crtc_state->active) {
			event = pd_fb_alloc_flip_event(crtc, &commit);
			if (event == NULL) {
				ret = -ENOMEM;
				goto put;
			}
			crtc_state->event = event;
		}
		ret = drm_atomic_nonblocking_commit(state);
		if (ret != 0) {
			if (event != NULL) {
				if (crtc_state->event == event) {
					crtc_state->event = NULL;
					kfree(event);
					drm_crtc_commit_put(commit);
				}
				event = NULL;
			}
			if (commit != NULL) {
				drm_crtc_commit_put(commit);
				commit = NULL;
			}
		}
#else
		ret = drm_atomic_nonblocking_commit(state);
		if (ret == 0) {
			crtc_state = drm_atomic_get_new_crtc_state(state, crtc);
			if (crtc_state != NULL && crtc_state->commit != NULL)
				commit = drm_crtc_commit_get(crtc_state->commit);
		}
#endif
	} else {
		// a blocking commit returns after flip_done, at the vblank that took it
		ret = drm_atomic_commit(state);
	}
put:
	drm_atomic_state_put(state);
unlock:
	if (ret == -EDEADLK) {
		ret = drm_modeset_backoff(&ctx);
		if (ret == 0)
			goto retry;
	}
	drm_modeset_drop_locks(&ctx);
	drm_modeset_acquire_fini(&ctx);
	if (!atomic)
		mutex_unlock(&pdfb.dev->mode_config.mutex);

	if (ret == 0)
		*out_commit = commit;
	else if (commit != NULL)
		drm_crtc_commit_put(commit);
	return ret;
}

// scans out buffer index on the display's crtcs from the next vblank on. Atomic drivers commit
// without blocking: the call returns at once with the last vblank's count and time, and the buffer
// that was on screen stays there until that flip is done (wait_flip). Boot-arg pdfb_nonblock=0
// blocks until the flip as before. Legacy drivers block
static int
pd_amdgpu_fb_flip(int display, int index, uint64_t *sequence, uint64_t *nanoseconds)
{
	struct drm_crtc_commit *commit = NULL;
	struct drm_framebuffer *fb;
	struct pd_fb_display *d;
	struct drm_crtc *crtc;
	bool nonblock;
	ktime_t when;
	int ret;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	fb = d == NULL ? NULL : index == 0 ? (d->buf != NULL ? d->buf->fb : NULL) :
	    (d->back != NULL ? d->back->fb : NULL);
	if (d == NULL || !d->lit || d->nsets == 0 || fb == NULL) {
		mutex_unlock(&pdfb.lock);
		return -EINVAL;
	}
	// nothing to scan out while the panel is off, set_power shows this buffer when it comes back
	if (d->off) {
		d->front = index;
		mutex_unlock(&pdfb.lock);
		*sequence = 0;
		*nanoseconds = ktime_to_ns(ktime_get());
		// about the pace of a display, for a compositor that draws as fast as it is allowed to
		msleep(16);
		return 0;
	}
	crtc = d->sets[0]->crtc;
	nonblock = drm_drv_uses_atomic_modeset(pdfb.dev) && pd_drm_tunable_long("pdfb.nonblock", 1) != 0;
	// one flip in flight per display, the helpers refuse a second nonblocking one with EBUSY
	(void)pd_fb_wait_flip(d);

	ret = pd_fb_commit_flip(d, crtc, fb, nonblock, &commit);
#ifdef PD_DRM_FB_CUSTOM_COMMIT
	// Another CRTC or a timed-out wait can leave a flip in flight. Retry once synchronously.
	if (nonblock && ret == -EBUSY)
		ret = pd_fb_commit_flip(d, crtc, fb, false, &commit);
#endif

	if (ret == 0) {
		d->front = index;
		d->pending = commit;
		if (commit != NULL)
			d->flip_deadline = jiffies + msecs_to_jiffies(PD_FB_FLIP_TIMEOUT_MS);
		if (!drm_drv_uses_atomic_modeset(pdfb.dev))
			drm_crtc_wait_one_vblank(crtc);
		if (drm_dev_has_vblank(pdfb.dev)) {
			*sequence = drm_crtc_vblank_count_and_time(crtc, &when);
		} else {
			*sequence = 0;
			when = ktime_get();
		}
		*nanoseconds = ktime_to_ns(when);
	} else if (commit != NULL) {
		drm_crtc_commit_put(commit);
	}
	mutex_unlock(&pdfb.lock);
	return ret;
}

// returns once the display's last flip is on screen, so the buffer it replaced can be drawn into
static int
pd_amdgpu_fb_wait_flip(int display)
{
	struct pd_fb_display *d;
	int ret = -EINVAL;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d != NULL)
		ret = pd_fb_wait_flip(d);
	mutex_unlock(&pdfb.lock);
	return ret;
}

static int
pd_amdgpu_fb_try_wait_flip(int display)
{
	struct pd_fb_display *d;
	int ret = -EINVAL;

	if (!mutex_trylock(&pdfb.lock))
		return -EBUSY;
	d = pd_fb_display(display);
	if (d != NULL) {
		if (d->pending != NULL && !completion_done(&d->pending->flip_done)) {
			// Keep the pending reference while its buffer may still be scanned out.
			ret = time_after_eq(jiffies, d->flip_deadline) ? -ETIMEDOUT : -EBUSY;
		} else {
			ret = pd_fb_wait_flip(d);
		}
	}
	mutex_unlock(&pdfb.lock);
	return ret;
}

// the flip buffer as a dma-buf fd of the caller, the gpu driver imports it back as the same bo
static int
pd_amdgpu_fb_export_fd(int display, int index, int *fd)
{
	struct drm_client_buffer *buf;
	struct pd_fb_display *d;
	struct dma_buf *dmabuf;
	uint64_t phys;
	int ret;

	ret = pd_amdgpu_fb_buffer(display, index, &phys);
	if (ret != 0)
		return ret;
	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	buf = d == NULL ? NULL : index == 0 ? d->buf : d->back;
	if (buf == NULL) {
		mutex_unlock(&pdfb.lock);
		return -EINVAL;
	}
	dmabuf = buf->gem->funcs->export != NULL ? buf->gem->funcs->export(buf->gem, O_RDWR) :
	    drm_gem_prime_export(buf->gem, O_RDWR);
	mutex_unlock(&pdfb.lock);
	if (IS_ERR(dmabuf))
		return PTR_ERR(dmabuf);
	ret = dma_buf_fd(dmabuf, O_CLOEXEC);
	if (ret < 0) {
		dma_buf_put(dmabuf);
		return ret;
	}
	*fd = ret;
	return 0;
}

static int
pd_amdgpu_fb_connector(int display, struct pd_drm_fb_connector *out)
{
	struct pd_fb_display *d;
	int ret = -ENODEV;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d != NULL && d->lit && d->nsets > 0 && d->sets[0]->num_connectors > 0) {
		struct drm_connector *connector = d->sets[0]->connectors[0];

		memset(out, 0, sizeof(*out));
		snprintf(out->type, sizeof(out->type), "%s", drm_get_connector_type_name(connector->connector_type));
		out->connected = connector->status == connector_status_connected;
		out->edid = connector->edid_blob_ptr != NULL;
		out->internal = pd_fb_internal_type(connector->connector_type);
		snprintf(out->name, sizeof(out->name), "%s", connector->name);
		ret = 0;
	}
	mutex_unlock(&pdfb.lock);
	return ret;
}

// the backlight device the driver registered for the display's connector, on the connector or on the gpu itself
static struct backlight_device *
pd_fb_backlight(struct pd_fb_display *d)
{
	struct drm_connector *connector;

	if (d == NULL || !d->lit || d->nsets == 0 || d->sets[0]->num_connectors == 0)
		return NULL;
	connector = d->sets[0]->connectors[0];
	if (!pd_fb_internal_type(connector->connector_type))
		return NULL;
	if (connector->kdev != NULL && connector->kdev->bd != NULL)
		return connector->kdev->bd;
	return pdfb.dev->dev->bd;
}

// the lowest level that can still be seen. Where the driver's level 0 is the panel's own minimum that is 0, elsewhere
// 0 switches the light off and a twentieth is what firmware commonly allows
static u32
pd_fb_backlight_floor(struct pd_fb_display *d, struct backlight_device *bd)
{
	u32 safe = DIV_ROUND_UP(bd->props.max_brightness, 20);

#if defined(I915)
	return pd_i915_backlight_floor(d->sets[0]->connectors[0], safe);
#elif !defined(PD_DRM_FB_DRIVER_BUFFERS) && defined(CONFIG_DRM_AMD_DC)
	struct amdgpu_device *adev = drm_to_adev(pdfb.dev);
	struct amdgpu_dm_backlight_caps *caps = &adev->dm.backlight_caps[0];

	if (amdgpu_device_has_dc_support(adev) &&
	    (caps->aux_support ? caps->aux_min_input_signal : caps->min_input_signal) > 0)
		return 0;
#endif
	return safe;
}

static int
pd_amdgpu_fb_get_brightness(int display, u32 *level, u32 *minimum, u32 *maximum)
{
	struct backlight_device *bd;
	struct pd_fb_display *d;
	int ret = -EOPNOTSUPP;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	bd = pd_fb_backlight(d);
	if (bd != NULL && bd->props.max_brightness > 0) {
		*level = bd->props.brightness;
		*minimum = pd_fb_backlight_floor(d, bd);
		*maximum = bd->props.max_brightness;
		ret = 0;
	}
	mutex_unlock(&pdfb.lock);
	return ret;
}

static int
pd_amdgpu_fb_set_brightness(int display, u32 level)
{
	struct backlight_device *bd;
	int ret = -EOPNOTSUPP;

	mutex_lock(&pdfb.lock);
	bd = pd_fb_backlight(pd_fb_display(display));
	if (bd != NULL)
		ret = level > (u32)bd->props.max_brightness ? -EINVAL :
		    backlight_device_set_brightness(bd, level);
	mutex_unlock(&pdfb.lock);
	return ret;
}

// one commit for all crtcs of the display, on comes back with the buffer the compositor flipped to last
static int
pd_fb_commit_power(struct pd_fb_display *d, bool on)
{
	struct drm_framebuffer *fb = d->front != 0 && d->back != NULL ? d->back->fb : d->buf->fb;
	int dpms = on ? DRM_MODE_DPMS_ON : DRM_MODE_DPMS_OFF;
	struct drm_modeset_acquire_ctx ctx;
	struct drm_atomic_state *state;
	int ret;

	DRM_MODESET_LOCK_ALL_BEGIN(pdfb.dev, ctx, 0, ret);
	if (!drm_drv_uses_atomic_modeset(pdfb.dev)) {
		for (int i = 0; i < d->nsets; i++) {
			struct drm_mode_set set = *d->sets[i];

			for (unsigned int j = 0; j < set.num_connectors; j++) {
				struct drm_connector *connector = set.connectors[j];

				connector->funcs->dpms(connector, dpms);
				drm_object_property_set_value(&connector->base,
				    pdfb.dev->mode_config.dpms_property, dpms);
			}
			set.fb = fb;
			if (on && ret == 0)
				ret = drm_mode_set_config_internal(&set);
		}
		goto unlock;
	}
	state = drm_atomic_state_alloc(pdfb.dev);
	if (state == NULL) {
		ret = -ENOMEM;
		goto unlock;
	}
	state->acquire_ctx = &ctx;
	for (int i = 0; i < d->nsets; i++) {
		struct drm_crtc *crtc = d->sets[i]->crtc;
		struct drm_plane_state *plane_state;
		struct drm_crtc_state *crtc_state;

		crtc_state = drm_atomic_get_crtc_state(state, crtc);
		if (IS_ERR(crtc_state)) {
			ret = PTR_ERR(crtc_state);
			goto put;
		}
		ret = drm_atomic_add_affected_connectors(state, crtc);
		if (ret != 0)
			goto put;
		crtc_state->active = on;
		plane_state = drm_atomic_get_plane_state(state, crtc->primary);
		if (IS_ERR(plane_state)) {
			ret = PTR_ERR(plane_state);
			goto put;
		}
		drm_atomic_set_fb_for_plane(plane_state, fb);
	}
	ret = drm_atomic_commit(state);
	if (ret == 0) {
		for (int i = 0; i < d->nsets; i++) {
			for (unsigned int j = 0; j < d->sets[i]->num_connectors; j++)
				d->sets[i]->connectors[j]->dpms = dpms;
		}
	}
put:
	drm_atomic_state_put(state);
unlock:
	DRM_MODESET_LOCK_ALL_END(pdfb.dev, ctx, ret);
	return ret;
}

static int
pd_amdgpu_fb_set_power(int display, int enabled)
{
	struct pd_fb_display *d;
	int ret = -ENODEV;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	if (d != NULL && d->lit && d->nsets != 0 && d->buf != NULL) {
		ret = 0;
		if (d->off == (enabled != 0)) {
			(void)pd_fb_wait_flip(d);
			pd_fb_lock_cursor();
			ret = pd_fb_commit_power(d, enabled != 0);
			if (ret == 0) {
				d->off = enabled == 0;
#ifdef PD_DRM_FB_CURSOR
				if (enabled && d->cursor != NULL)
					(void)pd_fb_commit_cursor(d, d->cursor->fb, d->cursor_x, d->cursor_y);
#endif
			}
			pd_fb_unlock_cursor();
			drm_info(pdfb.dev, "pdfb: display %d %s (%d)\n", display, enabled ? "on" : "off", ret);
		}
	}
	mutex_unlock(&pdfb.lock);
	return ret;
}

static int
pd_amdgpu_fb_get_power(int display)
{
	struct pd_fb_display *d;
	int on;

	mutex_lock(&pdfb.lock);
	d = pd_fb_display(display);
	on = d != NULL && d->lit && !d->off;
	mutex_unlock(&pdfb.lock);
	return on;
}

static struct pd_drm_fb_ops pd_amdgpu_fb_ops = {
	.connector = pd_amdgpu_fb_connector,
	.setup = pd_amdgpu_fb_setup,
	.display_count = pd_amdgpu_fb_display_count,
	.on_screen = pd_amdgpu_fb_on_screen,
	.mode_count = pd_amdgpu_fb_mode_count,
	.get_mode = pd_amdgpu_fb_get_mode,
	.set_mode = pd_amdgpu_fb_set_mode,
	.release = pd_amdgpu_fb_release,
	.buffer = pd_amdgpu_fb_buffer,
	.flip = pd_amdgpu_fb_flip,
	.export_fd = pd_amdgpu_fb_export_fd,
	.wait_flip = pd_amdgpu_fb_wait_flip,
	.try_wait_flip = pd_amdgpu_fb_try_wait_flip,
	.add_mode = pd_amdgpu_fb_add_mode,
	.edid = pd_amdgpu_fb_edid,
	.set_edid = pd_amdgpu_fb_set_edid,
	.get_brightness = pd_amdgpu_fb_get_brightness,
	.set_brightness = pd_amdgpu_fb_set_brightness,
	.set_power = pd_amdgpu_fb_set_power,
	.get_power = pd_amdgpu_fb_get_power,
#ifdef PD_DRM_FB_CURSOR
	.cursor_image = pd_amdgpu_fb_cursor_image,
	.cursor_move = pd_amdgpu_fb_cursor_move,
#endif
};

// called from amdgpu_pci_probe once the drm device is registered
void pd_amdgpu_fb_register(struct drm_device *dev);
void pd_amdgpu_mmap_register(void);

void
pd_amdgpu_fb_register(struct drm_device *dev)
{
	if (pd_fb_ndevs == 0)
		mutex_init(&pdfb.lock);
	if (pd_fb_ndevs < PD_FB_MAX_DEVS)
		pd_fb_devs[pd_fb_ndevs++] = dev;
	if (pdfb.dev == NULL) {
		pdfb.dev = dev;
		pdfb.client = &pd_fb_clients[0];
	}
	pd_drm_fb = &pd_amdgpu_fb_ops;
#ifndef PD_DRM_FB_DRIVER_BUFFERS
	pd_amdgpu_mmap_register();
#endif
}
