// fp_backend.h - what fingerprintd asks of a fingerprint reader backend
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// fingerprintd owns policy: records, callers, passwords, the lockout, the socket. A backend owns
// one kind of reader: finding its frames, its sessions, its prompts. A backend never sees a uid,
// a record or a client, and fingerprintd never parses what a reader sends.
//
// A kernel driver for a reader sets FingerprintBackend = "<name>" on its IOService (an IOKit
// personality property does that). fingerprintd looks for that property for every backend it
// was built with and opens the first service it finds, so no bus or ID is wired into the daemon.
//
// Rules for every backend:
// - open() runs as root before fingerprintd drops to its own user for good. Everything else runs
//   after that, so a backend must not need root once its device is open.
// - Every wait is bounded by limit_ms or by the backend's own short limits, and
//   hooks->cancelled is checked while waiting for a finger.
// - When the answer is in doubt, return FP_R_DEVICE, never FP_R_MATCH.
// - Images never leave the backend: not to fingerprintd, not to a log, not to disk.
// - Secrets the backend derives from fp_ctx stay in memory it wipes, mlock'd where it can.
// - One device, one operation at a time: fingerprintd calls nothing concurrently.

#ifndef FP_BACKEND_H
#define FP_BACKEND_H

#include <stddef.h>
#include <stdint.h>

#define FP_BACKEND_PROPERTY "FingerprintBackend"

#define FP_SECRET_LEN 32        // random, made once per machine and backend, kept by fingerprintd
#define FP_USER_LEN 20          // random, made once per enrolled account
#define FP_PIN_MAX 32           // a hash naming the device's own key, for trust on first use
#define FP_REF_MAX 64           // what a match-on-chip backend needs to find a template again

enum fp_result {
	FP_R_MATCH = 1,
	FP_R_NOMATCH = 2,
	FP_R_DONE = 3,          // enroll finished
	FP_R_CANCELLED = 4,
	FP_R_TIMEOUT = 5,
	FP_R_BADSAMPLE = 6,     // the reader could not use the finger
	FP_R_DEVICE = 7,        // the reader or its replies failed: nothing it said can be trusted
	FP_R_WEDGED = 8,        // the reader needs a power cycle before it is opened again
	FP_R_PIN = 9,           // the reader's key is not the one pinned on first use
};

enum fp_match {
	FP_MATCH_ON_CHIP = 1,   // templates live and match in the reader; fingerprintd keeps a reference
	FP_MATCH_ON_HOST = 2,   // the reader gives features; fingerprintd keeps the template, encrypted
};

enum fp_sensor {
	FP_SENSOR_SWIPE = 1,
	FP_SENSOR_PRESS = 2,
};

// prompts, for whoever watches an enroll or a verify
enum {
	FP_P_TOUCH = 1,         // swipe or press now, sample is the enroll sample (0 in a verify)
	FP_P_AGAIN = 2,         // the last sample was not usable
	FP_P_TAKEN = 3,         // the sample was taken
};

struct fp_caps {
	const char *name;       // matches FP_BACKEND_PROPERTY, letters and digits
	int match;              // enum fp_match
	int sensor;             // enum fp_sensor
	int enroll_samples;     // how many samples an enroll takes, for progress text
	const char *prompt;     // one sentence telling the user how to touch this reader
	const char *again;      // one sentence for a sample that could not be used
};

// what fingerprintd hands a backend for one operation
struct fp_ctx {
	uint8_t secret[FP_SECRET_LEN];
	uint8_t user[FP_USER_LEN];
	uint8_t pin[FP_PIN_MAX];
	size_t pin_len;         // 0 while nothing is pinned yet
};

struct fp_hooks {
	void *ctx;
	void (*prompt)(void *ctx, int what, int sample);
	int (*cancelled)(void *ctx);
};

struct fp_backend {
	const struct fp_caps *caps;

	// opens the IOKit service that carried this backend's name, as root, 0 on success
	int (*open)(uint32_t service);
	// one harmless exchange after open, 0 when the reader answered
	int (*hello)(void);
	// set once the reader went away or lost frames; fingerprintd then starts over
	int (*lost)(void);
	void (*close)(void);

	// the device key the last operation went through with, its length, 0 when it has none;
	// fingerprintd pins the first one and passes it back in fp_ctx from then on
	size_t (*session_pin)(uint8_t out[FP_PIN_MAX]);

	// FP_MATCH_ON_CHIP: the template stays in the reader, ref names it for verify
	enum fp_result (*enroll)(const struct fp_ctx *c, const struct fp_hooks *h, int limit_ms,
	    uint8_t ref[FP_REF_MAX], size_t *ref_len);
	enum fp_result (*verify)(const struct fp_ctx *c, const uint8_t *ref, size_t ref_len,
	    const struct fp_hooks *h, int limit_ms);

	// FP_MATCH_ON_HOST, NULL otherwise and not used by fingerprintd yet: capture gives features
	// for one sample (never an image), match compares them with a template fingerprintd decrypted,
	// inside fingerprintd's process, 1 for a match
	enum fp_result (*capture)(const struct fp_ctx *c, const struct fp_hooks *h, int limit_ms,
	    uint8_t *features, size_t cap, size_t *len);
	int (*match)(const uint8_t *tmpl, size_t tlen, const uint8_t *features, size_t flen);
};

#endif
