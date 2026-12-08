// cv_proto.c - ControlVault frames, from PD's ControlVault protocol notes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "cv_proto.h"
#include "fp_crypto.h"

#include <string.h>

static uint32_t
get32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint16_t
get16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static void
set32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static void
set16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

int
cv_hdr_parse(const uint8_t *f, size_t n, struct cv_hdr *h)
{
	if (n < CV_HDR || n > CV_MAX_FRAME)
		return -1;
	if (get32(f) != 1 || get32(f + 4) != n || get16(f + 12) != 2 || get16(f + 14) != 0)
		return -1;
	h->len = (uint32_t)n;
	h->cmd = get16(f + 8);
	h->flags = get16(f + 10);
	h->session = get32(f + 16);
	h->status = get32(f + 20);
	memcpy(h->iv, f + 24, 16);
	h->plen = get32(f + 40);
	return 0;
}

void
cv_hdr_write(uint8_t *f, const struct cv_hdr *h)
{
	set32(f, 1);
	set32(f + 4, h->len);
	set16(f + 8, h->cmd);
	set16(f + 10, h->flags);
	set16(f + 12, 2);
	set16(f + 14, 0);
	set32(f + 16, h->session);
	set32(f + 20, h->status);
	memcpy(f + 24, h->iv, 16);
	set32(f + 40, h->plen);
}

void
cv_put(struct cv_params *p, uint32_t type, const void *v, uint32_t n)
{
	size_t pad = (4 - n % 4) % 4;

	if (p->err || n > CV_MAX_PARAMS || p->len + 8 + n + pad > sizeof(p->b)) {
		p->err = 1;
		return;
	}
	set32(p->b + p->len, type);
	set32(p->b + p->len + 4, n);
	if (n)
		memcpy(p->b + p->len + 8, v, n);
	memset(p->b + p->len + 8 + n, 0, pad);
	p->len += 8 + n + pad;
}

void
cv_put_u32(struct cv_params *p, uint32_t v)
{
	uint8_t b[4];

	set32(b, v);
	cv_put(p, 0, b, 4);
}

void
cv_put_cap(struct cv_params *p, uint32_t cap)
{
	if (p->err || p->len + 8 > sizeof(p->b)) {
		p->err = 1;
		return;
	}
	set32(p->b + p->len, 3);
	set32(p->b + p->len + 4, cap);
	p->len += 8;
}

int
cv_tlv_parse(const uint8_t *b, size_t n, struct cv_tlv *out, int max)
{
	size_t off = 0;
	int count = 0;

	while (off < n) {
		uint32_t type, len;
		size_t padded;

		if (n - off < 8 || count >= max)
			return -1;
		type = get32(b + off);
		len = get32(b + off + 4);
		if (type > 3 || len > n)
			return -1;
		padded = ((size_t)len + 3) & ~(size_t)3;
		if (padded > n - off - 8)
			return -1;
		out[count].type = type;
		out[count].len = len;
		out[count].v = b + off + 8;
		count++;
		off += 8 + padded;
	}
	return count;
}

size_t
cv_plain(uint16_t cmd, uint16_t flags, uint32_t session, const void *body, size_t n, uint8_t *out, size_t cap)
{
	struct cv_hdr h = { 0 };

	if (n > CV_MAX_FRAME - CV_HDR || CV_HDR + n > cap)
		return 0;
	h.len = (uint32_t)(CV_HDR + n);
	h.cmd = cmd;
	h.flags = flags;
	h.session = session;
	h.plen = (uint32_t)n;
	cv_hdr_write(out, &h);
	if (n)
		memcpy(out + CV_HDR, body, n);
	return CV_HDR + n;
}

static void
mac_of(const struct cv_keys *k, const uint8_t *hdr, const void *params, size_t n, uint32_t seq, uint8_t out[20])
{
	uint8_t s[4];
	struct fpc_iov v[3] = { { hdr, CV_HDR }, { params, n }, { s, 4 } };

	set32(s, seq);
	fpc_hmac_sha1(k->mac, v, 3, out);
}

// parameters, MAC, then PKCS#7 padding to the block: the device takes and sends this form
size_t
cv_seal(const struct cv_keys *k, uint32_t seq, uint16_t cmd, uint16_t flags, uint32_t session,
    uint32_t status, const void *params, size_t n, const uint8_t iv[16], uint8_t *out, size_t cap)
{
	uint8_t pt[CV_MAX_PARAMS + CV_MAC + 16];
	struct cv_hdr h = { 0 };
	size_t body, pad;

	if (n > CV_MAX_PARAMS)
		return 0;
	pad = 16 - (n + CV_MAC) % 16;
	body = n + CV_MAC + pad;
	if (CV_HDR + body > cap || CV_HDR + body > CV_MAX_FRAME)
		return 0;
	h.len = (uint32_t)(CV_HDR + body);
	h.cmd = cmd;
	h.flags = flags | CV_FLAG_SECURE | CV_FLAG_CHANNEL;
	h.session = session;
	h.status = status;
	memcpy(h.iv, iv, 16);
	h.plen = (uint32_t)n;
	cv_hdr_write(out, &h);
	if (n)
		memcpy(pt, params, n);
	mac_of(k, out, params, n, seq, pt + n);
	memset(pt + n + CV_MAC, (int)pad, pad);
	if (fpc_aes_cbc(1, k->aes, iv, pt, body, out + CV_HDR) != 0) {
		fpc_wipe(pt, sizeof(pt));
		return 0;
	}
	fpc_wipe(pt, sizeof(pt));
	return CV_HDR + body;
}

int
cv_unseal(const struct cv_keys *k, uint32_t seq, const uint8_t *f, size_t n, struct cv_hdr *h,
    uint8_t *params, size_t cap, size_t *plen)
{
	uint8_t pt[CV_MAX_FRAME];
	uint8_t want[CV_MAC];
	size_t body, pad, used;
	int ok = 1;

	*plen = 0;
	if (cv_hdr_parse(f, n, h) != 0 || !(h->flags & CV_FLAG_SECURE))
		return CV_OPEN_BAD;
	body = n - CV_HDR;
	if (body == 0)
		return h->plen == 0 ? CV_OPEN_EMPTY : CV_OPEN_BAD;
	if (body % 16 != 0 || h->plen > body || (size_t)h->plen + CV_MAC + 1 > body || h->plen > cap)
		return CV_OPEN_BAD;
	if (fpc_aes_cbc(0, k->aes, h->iv, f + CV_HDR, body, pt) != 0)
		return CV_OPEN_BAD;
	// the padding must be whole and fill the body after the MAC exactly; one answer for any fault
	pad = pt[body - 1];
	used = (size_t)h->plen + CV_MAC;
	if (pad == 0 || pad > 16 || used + pad != body)
		ok = 0;
	// the same 16 reads whatever pad is; a byte counts only when it lies in the padding
	for (size_t i = 0; i < 16; i++) {
		unsigned mask = 0u - (unsigned)(16 - i <= pad);
		unsigned diff = (unsigned)(pt[body - 16 + i] ^ pad) & mask;
		ok &= (int)(((diff | (0u - diff)) >> (sizeof(unsigned) * 8 - 1)) ^ 1u);
	}
	mac_of(k, f, pt, h->plen, seq, want);
	ok &= fpc_equal(want, pt + h->plen, CV_MAC);
	if (ok) {
		memcpy(params, pt, h->plen);
		*plen = h->plen;
	}
	fpc_wipe(pt, sizeof(pt));
	return ok ? CV_OPEN_OK : CV_OPEN_BAD;
}
