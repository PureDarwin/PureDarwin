// SPDX-License-Identifier: MIT
// pdfb: a framebuffer stream from a headless board to a host window, over one usb bulk pair
#ifndef PDFB_PROTO_H
#define PDFB_PROTO_H

#include <stdint.h>

// usb side: vendor interface ff/50/44 on the gadget (1209:0001), bulk in = board to host
#define PDFB_USB_VENDOR		0x1209
#define PDFB_IF_CLASS		0xff
#define PDFB_IF_SUBCLASS	0x50
#define PDFB_IF_PROTOCOL	0x44

// every message starts with this header, little endian, then `length` bytes of payload
#define PDFB_MAGIC		0x42464450u	// "PDFB"
#define PDFB_VERSION		1

enum pdfb_type {
	PDFB_HELLO = 1,		// either way: version and the sender's role, no payload, from the host
				// it also asks for a whole frame
	PDFB_MODE = 2,		// board to host: a new size, payload struct pdfb_mode
	PDFB_RECT = 3,		// board to host: pixels of one rectangle, payload struct pdfb_rect + pixels
	PDFB_FRAME_END = 4,	// board to host: the rectangles since the last one form a frame, payload
				// struct pdfb_frame_end, optional

	PDFB_INPUT = 5,		// host to board: one input event, payload struct pdfb_input
	PDFB_ACK = 6,		// host to board: frame `seq` was shown, for pacing
};

enum pdfb_format {
	PDFB_XRGB8888 = 1,	// 32 bits per pixel, b g r x in memory
	PDFB_RGB565 = 2,	// 16 bits per pixel
};

struct pdfb_header {
	uint32_t	magic;
	uint16_t	version;
	uint16_t	type;
	uint32_t	seq;		// frame number for MODE, RECT, FRAME_END and ACK
	uint32_t	length;		// payload bytes after this header
};

struct pdfb_mode {
	uint32_t	width, height;
	uint32_t	format;
};

// pixels follow row by row, w * bytes-per-pixel each, no padding
struct pdfb_rect {
	uint32_t	x, y, w, h;
};

enum pdfb_input_kind {
	PDFB_KEY = 1,		// code = x11 keysym, value = 1 down / 0 up
	PDFB_POINTER = 2,	// x, y in frame pixels, value = button mask
};

struct pdfb_input {
	uint32_t	kind;
	uint32_t	code;
	int32_t		x, y;
	uint32_t	value;
};

// what the frame's rectangles carried, so the host can tell a damaged stream from a good one
struct pdfb_frame_end {
	uint32_t	rects;
	uint32_t	sum;		// pdfb_sum over every pixel row of every rect, in order
};

// fnv-1a style over 32-bit little endian words, then the odd bytes, one call per pixel row;
// running: start from PDFB_SUM_INIT
#define PDFB_SUM_INIT	2166136261u
static inline uint32_t
pdfb_sum(uint32_t h, const unsigned char *p, size_t n)
{
	size_t i = 0;

	for (; i + 4 <= n; i += 4) {
		uint32_t w = (uint32_t)p[i] | (uint32_t)p[i + 1] << 8 | (uint32_t)p[i + 2] << 16 |
		    (uint32_t)p[i + 3] << 24;
		h = (h ^ w) * 16777619u;
	}
	for (; i < n; i++)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

static inline uint32_t
pdfb_bpp(uint32_t format)
{
	return format == PDFB_RGB565 ? 2 : 4;
}

#endif
