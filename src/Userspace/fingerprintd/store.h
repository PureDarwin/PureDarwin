// store.h - fingerprintd's per-machine secrets and per-user records, readable by its user only
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef FP_STORE_H
#define FP_STORE_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

#include "fp_backend.h"

#define FP_DIR "/var/db/fingerprintd"
#define FP_MAX_FINGERS 1        // a verify checks against one template
#define FP_LABEL_MAX 32
#define FP_NAME_MAX 31          // a backend name
#define FP_LOCKOUT 5

struct fp_finger {
	uint8_t ref[FP_REF_MAX];
	size_t ref_len;
	char label[FP_LABEL_MAX + 1];
};

struct fp_user {
	char backend[FP_NAME_MAX + 1];  // the backend the fingers were enrolled with
	uint8_t userid[FP_USER_LEN];
	uint32_t fails;                 // no-matches in a row, cleared by a match or a correct password
	int count;
	struct fp_finger f[FP_MAX_FINGERS];
};

// the directory, made if missing; with owner set (by root) it is given to that user
int store_open(const char *dir, uid_t owner, gid_t group);

// the backend's machine secret, made from the random source on first use, and the device key
// pinned for it (*pin_len 0 before that)
int store_machine(const char *backend, uint8_t secret[FP_SECRET_LEN], uint8_t pin[FP_PIN_MAX], size_t *pin_len);
// pins the device key, for good: a key already pinned is never replaced from here
int store_pin(const char *backend, const uint8_t *pin, size_t len);

// 0 with the record, 1 when the user has none, -1 when it can't be read or is not well formed
int store_load(uid_t uid, struct fp_user *u);
int store_save(uid_t uid, const struct fp_user *u);
int store_remove(uid_t uid);

// a new record for backend with a random user ID
int store_new(struct fp_user *u, const char *backend);

// letters, digits, space, '-' and '_', 1 to FP_LABEL_MAX of them
int store_label_ok(const char *s);
// lowercase letters and digits, 1 to FP_NAME_MAX of them
int store_name_ok(const char *s);

// the parsers, for tests
int store_parse_user(const char *text, size_t n, struct fp_user *u);
int store_format_user(const struct fp_user *u, char *out, size_t cap);
int store_parse_machine(const char *text, size_t n, uint8_t secret[FP_SECRET_LEN], uint8_t pin[FP_PIN_MAX],
    size_t *pin_len);

#endif
