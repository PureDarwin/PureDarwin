#define _DARWIN_C_SOURCE
// nvgl.c - neuwld client renderer talking to the pdnvgl NVIDIA EGL daemon
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "pdnvgl_proto.h"
#include "wld-private.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

#define NVGL_SHM_SIZE (64u * 1024u * 1024u)
#define NVGL_UPLOAD_BASE (32u * 1024u * 1024u)
#define NVGL_MAX_TARGETS 4
#define NVGL_MAX_UPLOADS 64

struct nvgl_target {
	struct wld_buffer *buffer;
	uint32_t id;
	uint32_t width, height;
};

struct nvgl_upload {
	struct wld_buffer *buffer;
	uint32_t tex_id;
	uint32_t width, height;
	uint64_t dirty_seq;
	uint64_t used;
	bool valid;
};

struct nvgl_renderer {
	struct wld_renderer base;
	int fd;
	uint8_t *shm;
	size_t shm_size;
	size_t upload_pos;
	char renderer_name[128];
	bool has_dmabuf;
	bool failed;

	uint8_t *cmd_buf;
	size_t cmd_len, cmd_cap;

	struct nvgl_target targets[NVGL_MAX_TARGETS];
	struct nvgl_target *target;
	uint32_t next_target_id;

	struct nvgl_upload uploads[NVGL_MAX_UPLOADS];
	uint64_t upload_serial;
	uint32_t next_tex_id;

	unsigned mask_generation;
	uint32_t mask_w, mask_h;
};

static const struct wld_renderer_impl nvgl_impl;

bool wld_nvgl_is(struct wld_renderer *base)
{
	return base && base->impl == &nvgl_impl;
}

static inline struct nvgl_renderer *nvgl_renderer(struct wld_renderer *base)
{
	return (struct nvgl_renderer *)base;
}

static bool write_exact(int fd, const void *buf, size_t n)
{
	const uint8_t *p = buf;
	while (n > 0) {
		ssize_t r = write(fd, p, n);
		if (r <= 0) {
			if (r < 0 && errno == EINTR) continue;
			return false;
		}
		p += r;
		n -= (size_t)r;
	}
	return true;
}

static bool read_exact(int fd, void *buf, size_t n)
{
	uint8_t *p = buf;
	while (n > 0) {
		ssize_t r = read(fd, p, n);
		if (r <= 0) {
			if (r < 0 && errno == EINTR) continue;
			return false;
		}
		p += r;
		n -= (size_t)r;
	}
	return true;
}

static void *cmd_alloc(struct nvgl_renderer *r, uint16_t cmd, size_t size)
{
	if (r->failed) return NULL;
	if (r->cmd_len + size > r->cmd_cap) {
		size_t ncap = r->cmd_cap ? r->cmd_cap * 2 : 65536;
		while (ncap < r->cmd_len + size) ncap *= 2;
		uint8_t *nb = realloc(r->cmd_buf, ncap);
		if (!nb) { r->failed = true; return NULL; }
		r->cmd_buf = nb;
		r->cmd_cap = ncap;
	}
	struct pdnvgl_cmd_hdr *h = (struct pdnvgl_cmd_hdr *)(r->cmd_buf + r->cmd_len);
	memset(h, 0, size);
	h->cmd = cmd;
	h->size = (uint16_t)size;
	r->cmd_len += size;
	return h;
}

static bool flush_cmds(struct nvgl_renderer *r)
{
	if (r->failed) return false;
	if (r->cmd_len == 0) return true;
	struct pdnvgl_req req = { PDNVGL_MAGIC, PDNVGL_OP_FRAME, (uint32_t)r->cmd_len, 0 };
	struct pdnvgl_rep rep = { -1, 0, 0, 0 };
	if (!write_exact(r->fd, &req, sizeof(req)) ||
	    !write_exact(r->fd, r->cmd_buf, r->cmd_len) ||
	    !read_exact(r->fd, &rep, sizeof(rep)) ||
	    rep.status != 0) {
		r->failed = true;
		r->cmd_len = 0;
		r->upload_pos = NVGL_UPLOAD_BASE;
		return false;
	}
	r->cmd_len = 0;
	r->upload_pos = NVGL_UPLOAD_BASE;
	return true;
}

static size_t shm_alloc(struct nvgl_renderer *r, size_t bytes)
{
	bytes = (bytes + 63u) & ~63u;
	if (r->upload_pos + bytes > r->shm_size) {
		if (!flush_cmds(r)) return 0;
		if (r->upload_pos + bytes > r->shm_size) return 0;
	}
	size_t off = r->upload_pos;
	r->upload_pos += bytes;
	return off;
}

static uint32_t upload_buffer(struct nvgl_renderer *r, struct wld_buffer *src,
                              const pixman_box32_t *boxes, int count)
{
	if (!src) return 0;
	(void)boxes; (void)count;
	struct nvgl_upload *slot = NULL, *free_slot = NULL, *lru_slot = &r->uploads[0];
	for (int i = 0; i < NVGL_MAX_UPLOADS; i++) {
		if (r->uploads[i].buffer == src) { slot = &r->uploads[i]; break; }
		if (!r->uploads[i].buffer && !free_slot) free_slot = &r->uploads[i];
		if (r->uploads[i].used < lru_slot->used) lru_slot = &r->uploads[i];
	}
	if (!slot)
		slot = free_slot ? free_slot : lru_slot;
	if (slot->buffer != src) {
		if (slot->buffer) {
			struct pdnvgl_cmd_destroy_tex *d = cmd_alloc(r, PDNVGL_CMD_DESTROY_TEX, sizeof(*d));
			if (d) d->tex_id = slot->tex_id;
			wld_buffer_unreference(slot->buffer);
		}
		wld_buffer_reference(src);
		slot->buffer = src;
		slot->tex_id = ++r->next_tex_id;
		slot->width = 0;
		slot->height = 0;
		slot->dirty_seq = 0;
		slot->valid = false;
	}
	slot->used = ++r->upload_serial;

	bool alloc = (!slot->valid || slot->width != src->width || slot->height != src->height);
	if (!alloc && slot->dirty_seq == src->dirty_seq)
		return slot->tex_id;

	if (!wld_map(src)) return 0;

	if (alloc || src->dirty_full) {
		size_t pitch = (size_t)src->width * 4;
		size_t sz = pitch * src->height;
		size_t off = shm_alloc(r, sz);
		if (!off) { wld_unmap(src); return 0; }
		for (uint32_t y = 0; y < src->height; y++)
			memcpy(r->shm + off + (size_t)y * pitch, (const uint8_t *)src->map + (size_t)y * src->pitch, pitch);
		struct pdnvgl_cmd_upload_tex *u = cmd_alloc(r, PDNVGL_CMD_UPLOAD_TEX, sizeof(*u));
		if (u) {
			u->tex_id = slot->tex_id;
			u->width = src->width; u->height = src->height;
			u->pitch = (uint32_t)pitch; u->shm_offset = (uint32_t)off;
			u->x = 0; u->y = 0; u->w = (int32_t)src->width; u->h = (int32_t)src->height;
			u->full_alloc = alloc ? 1 : 0;
		}
		slot->width = src->width;
		slot->height = src->height;
		slot->valid = true;
	} else if (pixman_region32_not_empty(&src->dirty_region)) {
		int dcount = 0;
		pixman_box32_t *dboxes = pixman_region32_rectangles(&src->dirty_region, &dcount);
		pixman_box32_t fallback;
		if (dcount > 64) {
			fallback = *pixman_region32_extents(&src->dirty_region);
			dboxes = &fallback;
			dcount = 1;
		}
		for (int i = 0; i < dcount; i++) {
			int x1 = dboxes[i].x1 < 0 ? 0 : dboxes[i].x1;
			int y1 = dboxes[i].y1 < 0 ? 0 : dboxes[i].y1;
			int x2 = dboxes[i].x2 > (int)src->width ? (int)src->width : dboxes[i].x2;
			int y2 = dboxes[i].y2 > (int)src->height ? (int)src->height : dboxes[i].y2;
			if (x2 <= x1 || y2 <= y1) continue;
			size_t row = (size_t)(x2 - x1) * 4;
			size_t sz = row * (size_t)(y2 - y1);
			size_t off = shm_alloc(r, sz);
			if (!off) { wld_unmap(src); return 0; }
			for (int y = y1; y < y2; y++)
				memcpy(r->shm + off + (size_t)(y - y1) * row,
				       (const uint8_t *)src->map + (size_t)y * src->pitch + (size_t)x1 * 4, row);
			struct pdnvgl_cmd_upload_tex *u = cmd_alloc(r, PDNVGL_CMD_UPLOAD_TEX, sizeof(*u));
			if (u) {
				u->tex_id = slot->tex_id;
				u->width = src->width; u->height = src->height;
				u->pitch = (uint32_t)row; u->shm_offset = (uint32_t)off;
				u->x = x1; u->y = y1; u->w = x2 - x1; u->h = y2 - y1;
				u->full_alloc = 0;
			}
		}
	}
	src->dirty_full = false;
	pixman_region32_clear(&src->dirty_region);
	slot->dirty_seq = src->dirty_seq;
	wld_unmap(src);
	return slot->tex_id;
}

static bool ensure_mask(struct nvgl_renderer *r, pixman_image_t *mask, unsigned generation)
{
	if (!mask) return false;
	if (r->mask_generation == generation && generation != 0)
		return true;
	int w = pixman_image_get_width(mask);
	int h = pixman_image_get_height(mask);
	int stride = pixman_image_get_stride(mask);
	const uint8_t *data = (const uint8_t *)pixman_image_get_data(mask);
	if (w <= 0 || h <= 0 || stride <= 0 || !data) return false;
	size_t sz = (size_t)stride * (size_t)h;
	size_t off = shm_alloc(r, sz);
	if (!off) return false;
	memcpy(r->shm + off, data, sz);
	struct pdnvgl_cmd_upload_mask *u = cmd_alloc(r, PDNVGL_CMD_UPLOAD_MASK, sizeof(*u));
	if (!u) return false;
	u->mask_id = 1;
	u->width = (uint32_t)w; u->height = (uint32_t)h;
	u->stride = (uint32_t)stride; u->shm_offset = (uint32_t)off;
	r->mask_generation = generation;
	r->mask_w = (uint32_t)w;
	r->mask_h = (uint32_t)h;
	return true;
}

static uint32_t capabilities(struct wld_renderer *base, struct buffer *buffer)
{
	(void)base; (void)buffer;
	return WLD_CAPABILITY_READ | WLD_CAPABILITY_WRITE;
}

static bool set_target(struct wld_renderer *base, struct buffer *buffer)
{
	struct nvgl_renderer *r = nvgl_renderer(base);
	if (!buffer) { r->target = NULL; return true; }
	struct wld_buffer *wb = &buffer->base;
	struct nvgl_target *slot = NULL;
	for (int i = 0; i < NVGL_MAX_TARGETS; i++) {
		if (r->targets[i].buffer == wb) { slot = &r->targets[i]; break; }
		if (!slot && !r->targets[i].buffer) slot = &r->targets[i];
	}
	if (!slot) slot = &r->targets[0];
	if (slot->buffer != wb) {
		if (slot->buffer) wld_buffer_unreference(slot->buffer);
		wld_buffer_reference(wb);
		slot->buffer = wb;
		if (!slot->id) slot->id = ++r->next_target_id;
	}
	slot->width = wb->width;
	slot->height = wb->height;
	r->target = slot;
	struct pdnvgl_cmd_set_target *c = cmd_alloc(r, PDNVGL_CMD_SET_TARGET, sizeof(*c));
	if (c) { c->target_id = slot->id; c->width = wb->width; c->height = wb->height; }
	return !r->failed;
}

static void fill_rectangle(struct wld_renderer *base, uint32_t color, int32_t x, int32_t y, uint32_t w, uint32_t h)
{
	struct nvgl_renderer *r = nvgl_renderer(base);
	struct pdnvgl_cmd_fill *c = cmd_alloc(r, PDNVGL_CMD_FILL, sizeof(*c));
	if (c) { c->x = x; c->y = y; c->w = (int32_t)w; c->h = (int32_t)h; c->color = color; }
}

static void fill_region(struct wld_renderer *base, uint32_t color, pixman_region32_t *region)
{
	int count;
	pixman_box32_t *boxes = pixman_region32_rectangles(region, &count);
	for (int i = 0; i < count; i++)
		fill_rectangle(base, color, boxes[i].x1, boxes[i].y1,
		               (uint32_t)(boxes[i].x2 - boxes[i].x1), (uint32_t)(boxes[i].y2 - boxes[i].y1));
}

static void blit_boxes(struct nvgl_renderer *r, struct buffer *src_buf, int32_t dst_x, int32_t dst_y,
                       pixman_region32_t *region, bool blend,
                       pixman_image_t *mask, unsigned gen, int32_t mx, int32_t my)
{
	if (!src_buf || !r->target) return;
	struct wld_buffer *src = &src_buf->base;
	int count;
	pixman_box32_t *boxes = pixman_region32_rectangles(region, &count);
	if (count <= 0) return;

	uint32_t tex_id = upload_buffer(r, src, boxes, count);
	if (!tex_id) return;
	bool use_mask = mask && ensure_mask(r, mask, gen);
	uint32_t opaque = (src->format == WLD_FORMAT_XRGB8888) ? 1 : 0;

	for (int i = 0; i < count; i++) {
		int sx = boxes[i].x1, sy = boxes[i].y1;
		int bw = boxes[i].x2 - boxes[i].x1, bh = boxes[i].y2 - boxes[i].y1;
		if (bw <= 0 || bh <= 0) continue;
		if (use_mask) {
			struct pdnvgl_cmd_blit_mask *c = cmd_alloc(r, PDNVGL_CMD_BLIT_MASK, sizeof(*c));
			if (c) {
				c->tex_id = tex_id;
				c->sx = sx; c->sy = sy; c->sw = bw; c->sh = bh;
				c->dx = dst_x + sx; c->dy = dst_y + sy; c->dw = bw; c->dh = bh;
				c->mask_id = 1; c->mx = mx; c->my = my; c->mw = (int32_t)r->mask_w; c->mh = (int32_t)r->mask_h;
				c->opaque = opaque;
			}
		} else {
			struct pdnvgl_cmd_blit *c = cmd_alloc(r, PDNVGL_CMD_BLIT, sizeof(*c));
			if (c) {
				c->tex_id = tex_id;
				c->sx = sx; c->sy = sy; c->sw = bw; c->sh = bh;
				c->dx = dst_x + sx; c->dy = dst_y + sy; c->dw = bw; c->dh = bh;
				c->blend = blend ? 1 : 0;
				c->opaque = opaque;
			}
		}
	}
}

static void copy_rectangle(struct wld_renderer *base, struct buffer *src,
                           int32_t dst_x, int32_t dst_y, int32_t src_x, int32_t src_y, uint32_t w, uint32_t h)
{
	struct nvgl_renderer *r = nvgl_renderer(base);
	if (!src || !r->target) return;
	pixman_box32_t sb = { src_x, src_y, src_x + (int32_t)w, src_y + (int32_t)h };
	uint32_t tex_id = upload_buffer(r, &src->base, &sb, 1);
	if (!tex_id) return;
	struct pdnvgl_cmd_blit *c = cmd_alloc(r, PDNVGL_CMD_BLIT, sizeof(*c));
	if (c) {
		c->tex_id = tex_id;
		c->sx = src_x; c->sy = src_y; c->sw = (int32_t)w; c->sh = (int32_t)h;
		c->dx = dst_x; c->dy = dst_y; c->dw = (int32_t)w; c->dh = (int32_t)h;
		c->blend = 0;
		c->opaque = (src->base.format == WLD_FORMAT_XRGB8888) ? 1 : 0;
	}
}

static void copy_region(struct wld_renderer *base, struct buffer *src,
                        int32_t dst_x, int32_t dst_y, pixman_region32_t *region)
{
	blit_boxes(nvgl_renderer(base), src, dst_x, dst_y, region, false, NULL, 0, 0, 0);
}

static void blend_region(struct wld_renderer *base, struct buffer *src,
                         int32_t dst_x, int32_t dst_y, pixman_region32_t *region)
{
	blit_boxes(nvgl_renderer(base), src, dst_x, dst_y, region, true, NULL, 0, 0, 0);
}

static void blend_region_mask(struct wld_renderer *base, struct buffer *src,
                              int32_t dst_x, int32_t dst_y, pixman_region32_t *region,
                              pixman_image_t *mask, unsigned generation,
                              int32_t mask_x, int32_t mask_y)
{
	blit_boxes(nvgl_renderer(base), src, dst_x, dst_y, region, true, mask, generation, mask_x, mask_y);
}

static void fill_region_mask(struct wld_renderer *base, uint32_t color, pixman_region32_t *region,
                             pixman_image_t *mask, unsigned generation, int32_t mask_x, int32_t mask_y)
{
	struct nvgl_renderer *r = nvgl_renderer(base);
	if (!r->target || !ensure_mask(r, mask, generation)) return;
	int count;
	pixman_box32_t *boxes = pixman_region32_rectangles(region, &count);
	for (int i = 0; i < count; i++) {
		struct pdnvgl_cmd_fill_mask *c = cmd_alloc(r, PDNVGL_CMD_FILL_MASK, sizeof(*c));
		if (c) {
			c->x = boxes[i].x1; c->y = boxes[i].y1;
			c->w = boxes[i].x2 - boxes[i].x1; c->h = boxes[i].y2 - boxes[i].y1;
			c->color = color; c->mask_id = 1;
			c->mx = mask_x; c->my = mask_y;
			c->mw = (int32_t)r->mask_w; c->mh = (int32_t)r->mask_h;
		}
	}
}

static void blur_region(struct wld_renderer *base, pixman_region32_t *region, uint32_t radius)
{
	struct nvgl_renderer *r = nvgl_renderer(base);
	if (!r->target || !pixman_region32_not_empty(region)) return;
	int count;
	pixman_box32_t *boxes = pixman_region32_rectangles(region, &count);
	if (count <= 0) return;
	if (count > 256) count = 256;
	pixman_box32_t *e = pixman_region32_extents(region);
	size_t sz = sizeof(struct pdnvgl_cmd_blur) + (size_t)count * sizeof(struct pdnvgl_rect);
	struct pdnvgl_cmd_blur *c = cmd_alloc(r, PDNVGL_CMD_BLUR, sz);
	if (!c) return;
	c->ex1 = e->x1; c->ey1 = e->y1; c->ex2 = e->x2; c->ey2 = e->y2;
	c->radius = radius;
	c->nboxes = (uint32_t)count;
	struct pdnvgl_rect *out = (struct pdnvgl_rect *)(c + 1);
	for (int i = 0; i < count; i++)
		out[i] = (struct pdnvgl_rect){ boxes[i].x1, boxes[i].y1, boxes[i].x2, boxes[i].y2 };
}

// the composite lives in the daemon, which has no command that draws from it
static bool draw_scaled(struct wld_renderer *base, struct buffer *src, float scale, int32_t offset_x, int32_t offset_y,
                        pixman_region32_t *region, bool blend)
{
	(void)base; (void)src; (void)scale; (void)offset_x; (void)offset_y; (void)region; (void)blend;
	return false;
}

static void draw_text(struct wld_renderer *base, struct font *font, uint32_t color,
                      int32_t x, int32_t y, const char *text, uint32_t length, struct wld_extents *extents)
{
	(void)base; (void)font; (void)color; (void)x; (void)y; (void)text; (void)length;
	if (extents) extents->advance = 0;
}

static void flush(struct wld_renderer *base)
{
	(void)base;
}

static void destroy(struct wld_renderer *base)
{
	struct nvgl_renderer *r = nvgl_renderer(base);
	for (int i = 0; i < NVGL_MAX_TARGETS; i++)
		if (r->targets[i].buffer) wld_buffer_unreference(r->targets[i].buffer);
	for (int i = 0; i < NVGL_MAX_UPLOADS; i++)
		if (r->uploads[i].buffer) wld_buffer_unreference(r->uploads[i].buffer);
	if (r->shm) munmap(r->shm, r->shm_size);
	if (r->fd >= 0) close(r->fd);
	free(r->cmd_buf);
	free(r);
}

static const struct wld_renderer_impl nvgl_impl = {
	.capabilities = capabilities,
	.set_target = set_target,
	.fill_rectangle = fill_rectangle,
	.fill_region = fill_region,
	.copy_rectangle = copy_rectangle,
	.copy_region = copy_region,
	.blend_region = blend_region,
	.blur_region = blur_region,
	.draw_scaled = draw_scaled,
	.draw_circle = wld_draw_circle,
	.draw_line = wld_draw_line,
	.draw_text = draw_text,
	.flush = flush,
	.destroy = destroy,
	.blend_region_mask = blend_region_mask,
	.fill_region_mask = fill_region_mask,
};

bool wld_nvgl_set_scanout_dmabufs(struct wld_renderer *base, const int *fds, int count,
                                  uint32_t width, uint32_t height, uint32_t pitch)
{
	struct nvgl_renderer *r = nvgl_renderer(base);
	if (r->failed || !r->has_dmabuf || count < 1 || count > 2) return false;
	struct pdnvgl_req req = { PDNVGL_MAGIC, PDNVGL_OP_SET_SCANOUT_DMABUFS, sizeof(struct pdnvgl_set_scanout), 0 };
	struct pdnvgl_set_scanout msg = { (uint32_t)count, width, height, pitch };
	if (!write_exact(r->fd, &req, sizeof(req))) return false;

	struct iovec iov = { &msg, sizeof(msg) };
	char cbuf[CMSG_SPACE(sizeof(int) * 2)];
	memset(cbuf, 0, sizeof(cbuf));
	struct msghdr mh;
	memset(&mh, 0, sizeof(mh));
	mh.msg_iov = &iov;
	mh.msg_iovlen = 1;
	mh.msg_control = cbuf;
	mh.msg_controllen = CMSG_SPACE((size_t)count * sizeof(int));
	struct cmsghdr *cm = CMSG_FIRSTHDR(&mh);
	cm->cmsg_level = SOL_SOCKET;
	cm->cmsg_type = SCM_RIGHTS;
	cm->cmsg_len = CMSG_LEN((size_t)count * sizeof(int));
	memcpy(CMSG_DATA(cm), fds, (size_t)count * sizeof(int));
	if (sendmsg(r->fd, &mh, 0) != (ssize_t)sizeof(msg)) return false;

	struct pdnvgl_rep rep = { -1, 0, 0, 0 };
	if (!read_exact(r->fd, &rep, sizeof(rep))) return false;
	return rep.status == 0;
}

static struct nvgl_target *find_target(struct nvgl_renderer *r, struct wld_buffer *buffer)
{
	for (int i = 0; i < NVGL_MAX_TARGETS; i++)
		if (r->targets[i].buffer == buffer) return &r->targets[i];
	return NULL;
}

static enum wld_gl_present_result present_common(struct nvgl_renderer *r, struct wld_buffer *buffer,
                                                 struct wld_buffer *cursor, int32_t cx, int32_t cy,
                                                 const pixman_region32_t *damage,
                                                 uint32_t *pixels, size_t pitch, int scanout_idx)
{
	if (!buffer || r->failed) return WLD_GL_PRESENT_FAILED;
	struct nvgl_target *t = find_target(r, buffer);
	if (!t) return WLD_GL_PRESENT_FAILED;

	uint32_t cursor_tex = 0;
	if (cursor) cursor_tex = upload_buffer(r, cursor, NULL, 0);

	int nboxes = 0;
	pixman_box32_t *boxes = NULL;
	if (damage && pixman_region32_not_empty((pixman_region32_t *)damage))
		boxes = pixman_region32_rectangles((pixman_region32_t *)damage, &nboxes);
	if (nboxes > 256) nboxes = 0;

	bool scanout = (scanout_idx >= 0);
	uint16_t cmd = scanout ? PDNVGL_CMD_PRESENT_SCANOUT : PDNVGL_CMD_PRESENT_READBACK;
	size_t sz = sizeof(struct pdnvgl_cmd_present) + (size_t)nboxes * sizeof(struct pdnvgl_rect);
	struct pdnvgl_cmd_present *p = cmd_alloc(r, cmd, sz);
	if (!p) return WLD_GL_PRESENT_FAILED;
	p->target_id = t->id;
	p->index_or_offset = scanout ? (uint32_t)scanout_idx : 0u;
	p->has_cursor = cursor_tex != 0;
	p->cursor_tex_id = cursor_tex;
	p->cx = cx; p->cy = cy;
	p->cw = cursor ? cursor->width : 0;
	p->ch = cursor ? cursor->height : 0;
	p->nboxes = (uint32_t)nboxes;
	p->whole = (damage == NULL) ? 1u : 0u;
	struct pdnvgl_rect *out = (struct pdnvgl_rect *)(p + 1);
	for (int i = 0; i < nboxes; i++)
		out[i] = (struct pdnvgl_rect){ boxes[i].x1, boxes[i].y1, boxes[i].x2, boxes[i].y2 };

	if (!flush_cmds(r)) return WLD_GL_PRESENT_FAILED;
	if (scanout) return WLD_GL_PRESENT_ON_GPU;

	if (pixels) {
		size_t src_pitch = (size_t)buffer->width * 4;
		int w = (int)buffer->width, h = (int)buffer->height;
		if (nboxes > 0) {
			for (int i = 0; i < nboxes; i++) {
				int x1 = boxes[i].x1 < 0 ? 0 : boxes[i].x1;
				int y1 = boxes[i].y1 < 0 ? 0 : boxes[i].y1;
				int x2 = boxes[i].x2 > w ? w : boxes[i].x2;
				int y2 = boxes[i].y2 > h ? h : boxes[i].y2;
				if (x2 <= x1 || y2 <= y1) continue;
				size_t row = (size_t)(x2 - x1) * 4;
				for (int y = y1; y < y2; y++)
					memcpy((uint8_t *)pixels + (size_t)y * pitch + (size_t)x1 * 4,
					       r->shm + (size_t)y * src_pitch + (size_t)x1 * 4, row);
			}
		} else {
			for (int y = 0; y < h; y++)
				memcpy((uint8_t *)pixels + (size_t)y * pitch,
				       r->shm + (size_t)y * src_pitch, src_pitch);
		}
		return WLD_GL_PRESENT_READ_BACK;
	}
	return WLD_GL_PRESENT_ON_GPU;
}

enum wld_gl_present_result wld_nvgl_present_damage(struct wld_renderer *base, struct wld_buffer *buffer,
                                                   struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                   const pixman_region32_t *damage, uint32_t *pixels, size_t pitch)
{
	return present_common(nvgl_renderer(base), buffer, cursor, cursor_x, cursor_y, damage, pixels, pitch, -1);
}

enum wld_gl_present_result wld_nvgl_present_scanout(struct wld_renderer *base, struct wld_buffer *buffer,
                                                    struct wld_buffer *cursor, int32_t cursor_x, int32_t cursor_y,
                                                    const pixman_region32_t *damage, int index)
{
	return present_common(nvgl_renderer(base), buffer, cursor, cursor_x, cursor_y, damage, NULL, 0, index);
}

const char *wld_nvgl_renderer_name(struct wld_renderer *base)
{
	return nvgl_renderer(base)->renderer_name;
}

EXPORT struct wld_renderer *wld_gl_create_renderer_nvgl(void)
{
	const char *sock_path = getenv("PDNVGL_SOCK");
	if (!sock_path || !*sock_path) sock_path = PDNVGL_DEFAULT_SOCK;

	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0) return NULL;
	struct sockaddr_un un;
	memset(&un, 0, sizeof(un));
	un.sun_family = AF_UNIX;
	snprintf(un.sun_path, sizeof(un.sun_path), "%s", sock_path);
	if (connect(fd, (struct sockaddr *)&un, sizeof(un)) < 0) {
		close(fd);
		return NULL;
	}

	struct pdnvgl_req hreq = { PDNVGL_MAGIC, PDNVGL_OP_HELLO, 0, 0 };
	struct pdnvgl_hello_rep hrep;
	if (!write_exact(fd, &hreq, sizeof(hreq)) || !read_exact(fd, &hrep, sizeof(hrep)) || hrep.hdr.status != 0) {
		close(fd);
		return NULL;
	}

	char shm_path[128];
	snprintf(shm_path, sizeof(shm_path), "/tmp/pdnvgl-shm.%d", (int)getpid());
	unlink(shm_path);
	int sfd = open(shm_path, O_RDWR | O_CREAT | O_EXCL, 0600);
	if (sfd < 0) { close(fd); return NULL; }
	if (ftruncate(sfd, NVGL_SHM_SIZE) != 0) { close(sfd); unlink(shm_path); close(fd); return NULL; }
	uint8_t *shm = mmap(NULL, NVGL_SHM_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED, sfd, 0);
	close(sfd);
	if (shm == MAP_FAILED) { unlink(shm_path); close(fd); return NULL; }

	struct pdnvgl_req sreq = { PDNVGL_MAGIC, PDNVGL_OP_OPEN_SHM, sizeof(struct pdnvgl_open_shm), 0 };
	struct pdnvgl_open_shm smsg;
	memset(&smsg, 0, sizeof(smsg));
	smsg.size = NVGL_SHM_SIZE;
	snprintf(smsg.path, sizeof(smsg.path), "%s", shm_path);
	struct pdnvgl_rep srep = { -1, 0, 0, 0 };
	bool ok = write_exact(fd, &sreq, sizeof(sreq)) && write_exact(fd, &smsg, sizeof(smsg)) &&
	          read_exact(fd, &srep, sizeof(srep)) && srep.status == 0;
	unlink(shm_path);
	if (!ok) {
		munmap(shm, NVGL_SHM_SIZE);
		close(fd);
		return NULL;
	}

	struct nvgl_renderer *r = calloc(1, sizeof(*r));
	if (!r) { munmap(shm, NVGL_SHM_SIZE); close(fd); return NULL; }
	r->fd = fd;
	r->shm = shm;
	r->shm_size = NVGL_SHM_SIZE;
	r->upload_pos = NVGL_UPLOAD_BASE;
	r->has_dmabuf = (hrep.hdr.flags & PDNVGL_FLAG_DMABUF) != 0;
	snprintf(r->renderer_name, sizeof(r->renderer_name), "%s", hrep.renderer);
	renderer_initialize(&r->base, &nvgl_impl);
	fprintf(stderr, "neuwld: connected to pdnvgl (%s, dmabuf=%d)\n", r->renderer_name, r->has_dmabuf);
	return &r->base;
}
