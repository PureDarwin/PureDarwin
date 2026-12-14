// pdnvgl_proto.h - wire protocol between neuwld and the pdnvgl NVIDIA EGL daemon
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDNVGL_PROTO_H
#define PDNVGL_PROTO_H

#include <stdint.h>

#define PDNVGL_DEFAULT_SOCK "/var/run/pdnvgl.sock"
#define PDNVGL_MAGIC 0x5044474cu /* "PDGL" */
#define PDNVGL_VERSION 1

enum {
	PDNVGL_OP_HELLO = 1,
	PDNVGL_OP_OPEN_SHM = 2,
	PDNVGL_OP_SET_SCANOUT_DMABUFS = 3,
	PDNVGL_OP_FRAME = 4,
};

enum {
	PDNVGL_FLAG_DMABUF = 1u << 0,
};

enum {
	PDNVGL_CMD_SET_TARGET = 1,
	PDNVGL_CMD_UPLOAD_TEX = 2,
	PDNVGL_CMD_UPLOAD_MASK = 3,
	PDNVGL_CMD_DESTROY_TEX = 4,
	PDNVGL_CMD_FILL = 5,
	PDNVGL_CMD_FILL_MASK = 6,
	PDNVGL_CMD_BLIT = 7,
	PDNVGL_CMD_BLIT_MASK = 8,
	PDNVGL_CMD_BLUR = 9,
	PDNVGL_CMD_PRESENT_SCANOUT = 10,
	PDNVGL_CMD_PRESENT_READBACK = 11,
};

struct pdnvgl_req {
	uint32_t magic;
	uint32_t op;
	uint32_t payload_bytes;
	uint32_t arg0;
};

struct pdnvgl_rep {
	int32_t status;
	uint32_t flags;
	uint32_t value;
	uint32_t reserved;
};

struct pdnvgl_hello_rep {
	struct pdnvgl_rep hdr;
	char renderer[128];
};

struct pdnvgl_open_shm {
	uint64_t size;
	char path[128];
};

struct pdnvgl_set_scanout {
	uint32_t count;
	uint32_t width;
	uint32_t height;
	uint32_t pitch;
};

struct pdnvgl_cmd_hdr {
	uint16_t cmd;
	uint16_t size;
};

struct pdnvgl_rect {
	int32_t x1, y1, x2, y2;
};

struct pdnvgl_cmd_set_target {
	struct pdnvgl_cmd_hdr hdr;
	uint32_t target_id;
	uint32_t width;
	uint32_t height;
};

struct pdnvgl_cmd_upload_tex {
	struct pdnvgl_cmd_hdr hdr;
	uint32_t tex_id;
	uint32_t width;
	uint32_t height;
	uint32_t pitch;
	uint32_t shm_offset;
	int32_t x, y, w, h;
	uint32_t full_alloc;
};

struct pdnvgl_cmd_upload_mask {
	struct pdnvgl_cmd_hdr hdr;
	uint32_t mask_id;
	uint32_t width;
	uint32_t height;
	uint32_t stride;
	uint32_t shm_offset;
};

struct pdnvgl_cmd_destroy_tex {
	struct pdnvgl_cmd_hdr hdr;
	uint32_t tex_id;
};

struct pdnvgl_cmd_fill {
	struct pdnvgl_cmd_hdr hdr;
	int32_t x, y, w, h;
	uint32_t color;
};

struct pdnvgl_cmd_fill_mask {
	struct pdnvgl_cmd_hdr hdr;
	int32_t x, y, w, h;
	uint32_t color;
	uint32_t mask_id;
	int32_t mx, my, mw, mh;
};

struct pdnvgl_cmd_blit {
	struct pdnvgl_cmd_hdr hdr;
	uint32_t tex_id;
	int32_t sx, sy, sw, sh;
	int32_t dx, dy, dw, dh;
	uint32_t blend;
	uint32_t opaque;
};

struct pdnvgl_cmd_blit_mask {
	struct pdnvgl_cmd_hdr hdr;
	uint32_t tex_id;
	int32_t sx, sy, sw, sh;
	int32_t dx, dy, dw, dh;
	uint32_t mask_id;
	int32_t mx, my, mw, mh;
	uint32_t opaque;
};

struct pdnvgl_cmd_blur {
	struct pdnvgl_cmd_hdr hdr;
	int32_t ex1, ey1, ex2, ey2;
	uint32_t radius;
	uint32_t nboxes;
	/* followed by nboxes * struct pdnvgl_rect */
};

struct pdnvgl_cmd_present {
	struct pdnvgl_cmd_hdr hdr;
	uint32_t target_id;
	uint32_t index_or_offset;
	uint32_t has_cursor;
	uint32_t cursor_tex_id;
	int32_t cx, cy;
	uint32_t cw, ch;
	uint32_t nboxes;
	uint32_t whole;
	/* followed by nboxes * struct pdnvgl_rect */
};

#endif
