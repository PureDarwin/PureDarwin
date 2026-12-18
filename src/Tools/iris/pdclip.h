// pdclip.h - the test clips of mkclips.py (*.pdclip), for pdiristest and pdirisdec --selftest
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDCLIP_H
#define PDCLIP_H

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PDCLIP_DIR "/usr/local/share/pdiristest"

// A .pdclip file (mkclips.py makes them), little-endian:
//   "PDCL", u32 version (2), u32 codec (1 H.264, 2 HEVC, 3 VP9), u32 width, u32 height,
//   u32 access units, u32 frames, u32 0
//   per access unit, in decode order: i64 pts in nanoseconds, u32 length, the bytes
//   per frame, in presentation order: i64 pts, u32 CRC-32 (zlib's) of the frame as tight NV12,
//   u32 width, u32 height
// The header's size is the first frame's. H.264 and HEVC access units are Annex B, each starting
// at an access unit delimiter. A VP9 access unit is one IVF packet
typedef struct {
	char name[64];
	uint32_t codec, width, height, units, frames;
	uint8_t *data;                  // the whole file
	const uint8_t **unit;           // per access unit, decode order
	uint32_t *unitLen;
	int64_t *unitPts;
	int64_t *framePts;              // per frame, presentation order
	uint32_t *frameCrc, *frameW, *frameH;
} PDClip;

static inline uint32_t
pdclip_le32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline int64_t
pdclip_le64(const uint8_t *p)
{
	return (int64_t)((uint64_t)pdclip_le32(p) | (uint64_t)pdclip_le32(p + 4) << 32);
}

static inline uint32_t
pdclip_crc32(uint32_t crc, const uint8_t *p, size_t n)
{
	static uint32_t table[256];

	if (table[1] == 0)
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t v = i;
			for (int k = 0; k < 8; k++)
				v = (v >> 1) ^ (0xedb88320u & (0u - (v & 1)));
			table[i] = v;
		}
	crc = ~crc;
	for (size_t i = 0; i < n; i++)
		crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
	return ~crc;
}

// width x height luma bytes, then the interleaved CbCr rows: the layout the clips' CRCs cover
static inline uint32_t
pdclip_nv12_bytes(uint32_t w, uint32_t h)
{
	return w * h + ((w + 1) & ~1u) * ((h + 1) / 2);
}

static inline void
pdclip_free(PDClip *c)
{
	free(c->data);
	free(c->unit);
	free(c->unitLen);
	free(c->unitPts);
	free(c->framePts);
	free(c->frameCrc);
	free(c->frameW);
	free(c->frameH);
	memset(c, 0, sizeof(*c));
}

// 0, or -1 with the reason in why
static inline int
pdclip_load(PDClip *c, const char *path, char *why, size_t whyLen)
{
	int fd = open(path, O_RDONLY);
	off_t size = fd >= 0 ? lseek(fd, 0, SEEK_END) : -1;
	uint8_t *d = size > 32 && size < (1 << 28) ? malloc((size_t)size) : NULL;
	const char *base = strrchr(path, '/');

	memset(c, 0, sizeof(*c));
	if (d == NULL || pread(fd, d, (size_t)size, 0) != size || memcmp(d, "PDCL", 4) != 0 ||
	    (pdclip_le32(d + 4) != 1 && pdclip_le32(d + 4) != 2)) {
		snprintf(why, whyLen, "%s is not a clip", path);
		if (fd >= 0)
			close(fd);
		free(d);
		return -1;
	}
	close(fd);
	strlcpy(c->name, base != NULL ? base + 1 : path, sizeof(c->name));
	char *dot = strrchr(c->name, '.');
	if (dot != NULL)
		*dot = 0;
	uint32_t version = pdclip_le32(d + 4);
	c->data = d;
	c->codec = pdclip_le32(d + 8);
	c->width = pdclip_le32(d + 12);
	c->height = pdclip_le32(d + 16);
	c->units = pdclip_le32(d + 20);
	c->frames = pdclip_le32(d + 24);
	if (c->units == 0 || c->units > 100000 || c->frames == 0 || c->frames > 100000) {
		snprintf(why, whyLen, "%s: bad counts", path);
		pdclip_free(c);
		return -1;
	}
	c->unit = calloc(c->units, sizeof(*c->unit));
	c->unitLen = calloc(c->units, sizeof(*c->unitLen));
	c->unitPts = calloc(c->units, sizeof(*c->unitPts));
	c->framePts = calloc(c->frames, sizeof(*c->framePts));
	c->frameCrc = calloc(c->frames, sizeof(*c->frameCrc));
	c->frameW = calloc(c->frames, sizeof(*c->frameW));
	c->frameH = calloc(c->frames, sizeof(*c->frameH));
	if (c->unit == NULL || c->unitLen == NULL || c->unitPts == NULL || c->framePts == NULL || c->frameCrc == NULL ||
	    c->frameW == NULL || c->frameH == NULL) {
		snprintf(why, whyLen, "%s: no memory", path);
		pdclip_free(c);
		return -1;
	}
	size_t at = 32;
	for (uint32_t i = 0; i < c->units; i++) {
		if (at + 12 > (size_t)size)
			goto truncated;
		c->unitPts[i] = pdclip_le64(d + at);
		c->unitLen[i] = pdclip_le32(d + at + 8);
		c->unit[i] = d + at + 12;
		at += 12 + (size_t)c->unitLen[i];
		if (at > (size_t)size)
			goto truncated;
	}
	for (uint32_t i = 0; i < c->frames; i++) {
		size_t entry = version == 2 ? 20 : 12;

		if (at + entry > (size_t)size)
			goto truncated;
		c->framePts[i] = pdclip_le64(d + at);
		c->frameCrc[i] = pdclip_le32(d + at + 8);
		c->frameW[i] = version == 2 ? pdclip_le32(d + at + 12) : c->width;
		c->frameH[i] = version == 2 ? pdclip_le32(d + at + 16) : c->height;
		at += entry;
	}
	return 0;
truncated:
	snprintf(why, whyLen, "%s: truncated", path);
	pdclip_free(c);
	return -1;
}

#endif
