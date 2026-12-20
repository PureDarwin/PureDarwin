// cv_backend.c - the ControlVault reader as a fingerprintd backend: match on chip, swipe sensor
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "cv_backend.h"
#include "cv_session.h"
#include "cv_usb.h"
#include "fp_crypto.h"

#include <string.h>

static struct cv_transport dev;

static const struct fp_caps caps = {
	.name = "controlvault",
	.match = FP_MATCH_ON_CHIP,
	.sensor = FP_SENSOR_SWIPE,
	.enroll_samples = 4,
	.prompt = "Lightly swipe from the first finger joint toward the fingertip, stop, and lift. Do not apply pressure.",
	.again = "That swipe could not be read. Swipe again.",
};

// The chip takes a 16-byte application ID and a 16-character passphrase of letters and digits.
// Both come from the machine secret: the ID is its first half, the passphrase is drawn without
// bias from SHA-1 over its second half and a counter.
int
cv_ids_from(const struct fp_ctx *c, struct cv_ids *ids)
{
	static const char set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789";
	uint8_t block[20], ctr[4] = { 0 };
	int i = 0;

	memset(ids, 0, sizeof(*ids));
	memcpy(ids->app, c->secret, CV_APPID_LEN);
	memcpy(ids->user, c->user, CV_USERID_LEN);
	while (i < CV_PASS_LEN) {
		struct fpc_iov v[2] = { { c->secret + 16, 16 }, { ctr, 4 } };

		if (ctr[0] == 0xff) {
			fpc_wipe(block, sizeof(block));
			return -1;
		}
		fpc_sha1(v, 2, block);
		ctr[0]++;
		for (int j = 0; j < 20 && i < CV_PASS_LEN; j++)
			if (block[j] < 248)
				ids->pass[i++] = (uint8_t)set[block[j] % 62];
	}
	fpc_wipe(block, sizeof(block));
	if (c->pin_len == CV_KEY_HASH_LEN) {
		memcpy(ids->key, c->pin, CV_KEY_HASH_LEN);
		ids->key_known = 1;
	}
	return 0;
}

static enum fp_result
result_of(enum cv_result r)
{
	switch (r) {
	case CV_R_MATCH:
		return FP_R_MATCH;
	case CV_R_NOMATCH:
		return FP_R_NOMATCH;
	case CV_R_DONE:
		return FP_R_DONE;
	case CV_R_CANCELLED:
		return FP_R_CANCELLED;
	case CV_R_TIMEOUT:
		return FP_R_TIMEOUT;
	case CV_R_BADSWIPE:
		return FP_R_BADSAMPLE;
	case CV_R_WEDGED:
		return FP_R_WEDGED;
	case CV_R_KEY:
		return FP_R_PIN;
	case CV_R_DEVICE:
		break;
	}
	return FP_R_DEVICE;
}

static int
cv_open(uint32_t service)
{
	return cv_usb_open(service, &dev);
}

static int
cv_hello_(void)
{
	return cv_hello(&dev);
}

static int
cv_lost(void)
{
	return cv_usb_lost();
}

static void
cv_close(void)
{
	cv_usb_close();
}

static size_t
cv_pin(uint8_t out[FP_PIN_MAX])
{
	return cv_session_key(out) ? CV_KEY_HASH_LEN : 0;
}

// the prompt numbers are the same on both sides
static struct cv_hooks
hooks_of(const struct fp_hooks *h)
{
	struct cv_hooks c = { 0 };

	if (h != NULL) {
		c.ctx = h->ctx;
		c.prompt = h->prompt;
		c.cancelled = h->cancelled;
	}
	return c;
}

static enum fp_result
cv_enroll_(const struct fp_ctx *c, const struct fp_hooks *h, int limit_ms, uint8_t ref[FP_REF_MAX], size_t *ref_len)
{
	struct cv_ids ids;
	struct cv_hooks ch = hooks_of(h);
	uint32_t handle = 0;
	enum cv_result r;

	*ref_len = 0;
	if (cv_ids_from(c, &ids) != 0)
		return FP_R_DEVICE;
	r = cv_enroll(&dev, &ids, h ? &ch : NULL, limit_ms, &handle);
	fpc_wipe(&ids, sizeof(ids));
	if (r == CV_R_DONE) {
		ref[0] = (uint8_t)(handle >> 24);
		ref[1] = (uint8_t)(handle >> 16);
		ref[2] = (uint8_t)(handle >> 8);
		ref[3] = (uint8_t)handle;
		*ref_len = 4;
	}
	return result_of(r);
}

static enum fp_result
cv_verify_(const struct fp_ctx *c, const uint8_t *ref, size_t ref_len, const struct fp_hooks *h, int limit_ms)
{
	struct cv_ids ids;
	struct cv_hooks ch = hooks_of(h);
	enum cv_result r;

	if (ref_len != 4 || cv_ids_from(c, &ids) != 0)
		return FP_R_DEVICE;
	r = cv_verify(&dev, &ids, (uint32_t)ref[0] << 24 | (uint32_t)ref[1] << 16 | (uint32_t)ref[2] << 8 | ref[3],
	    h ? &ch : NULL, limit_ms);
	fpc_wipe(&ids, sizeof(ids));
	return result_of(r);
}

const struct fp_backend fp_controlvault = {
	.caps = &caps,
	.open = cv_open,
	.hello = cv_hello_,
	.lost = cv_lost,
	.close = cv_close,
	.session_pin = cv_pin,
	.enroll = cv_enroll_,
	.verify = cv_verify_,
};

void
cv_backend_use(const struct cv_transport *t)
{
	dev = *t;
}
