// cv_session.h - one fingerprint operation on a ControlVault: handshake, open, enroll or verify, close
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef CV_SESSION_H
#define CV_SESSION_H

#include <stddef.h>
#include <stdint.h>

#define CV_APPID_LEN 16
#define CV_USERID_LEN 20
#define CV_PASS_LEN 16
#define CV_KEY_HASH_LEN 20  // SHA-1 of the reader's RSA modulus

// what the transport hands up, as the kext queues it
enum {
	CVT_FRAME = 1,
	CVT_EVENT = 2,
	CVT_DROPPED = 3,
	CVT_GONE = 4,
	CVT_OVERFLOW = 5,
	CVT_TIMEOUT = 100,
	CVT_ERROR = 101,
};

struct cv_transport {
	void *ctx;
	int (*send)(void *ctx, const uint8_t *f, size_t n);
	// waits up to ms for the next entry, its kind, or CVT_TIMEOUT
	int (*recv)(void *ctx, int ms, uint8_t *buf, size_t cap, size_t *n);
	int64_t (*now_ms)(void *ctx);
	void (*sleep_ms)(void *ctx, int ms);
	void (*log)(void *ctx, const char *fmt, ...);
};

enum cv_result {
	CV_R_MATCH = 1,
	CV_R_NOMATCH = 2,
	CV_R_DONE = 3,          // enroll stored a template
	CV_R_CANCELLED = 4,
	CV_R_TIMEOUT = 5,
	CV_R_BADSWIPE = 6,      // the device could not use the swipes
	CV_R_DEVICE = 7,        // the device or its replies failed: no answer can be trusted
	CV_R_WEDGED = 8,        // the device needs a power cycle
	CV_R_KEY = 9,           // the reader offered an RSA key other than the pinned one
};

// prompts, for whoever watches an enroll
enum {
	CV_P_SWIPE = 1,         // swipe, detail is the sample number (0 outside enroll)
	CV_P_AGAIN = 2,         // the last swipe was not usable
	CV_P_TAKEN = 3,         // the sample was taken
};

struct cv_ids {
	uint8_t app[CV_APPID_LEN];
	uint8_t user[CV_USERID_LEN];
	uint8_t pass[CV_PASS_LEN];
	// the reader's key as first seen; when known, any other key is refused
	uint8_t key[CV_KEY_HASH_LEN];
	int key_known;
};

struct cv_hooks {
	void *ctx;
	void (*prompt)(void *ctx, int what, int detail);
	int (*cancelled)(void *ctx);
};

// one plaintext version query after the device was opened, 0 when it answered
int cv_hello(const struct cv_transport *t);

// the template stays on the chip, its handle comes back
enum cv_result cv_enroll(const struct cv_transport *t, const struct cv_ids *ids, const struct cv_hooks *hooks,
    int limit_ms, uint32_t *handle);

enum cv_result cv_verify(const struct cv_transport *t, const struct cv_ids *ids, uint32_t handle,
    const struct cv_hooks *hooks, int limit_ms);

// 1 with the hash of the key the last handshake accepted, 0 when none was
int cv_session_key(uint8_t out[CV_KEY_HASH_LEN]);

#endif
