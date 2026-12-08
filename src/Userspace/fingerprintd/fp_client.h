// fp_client.h - asking fingerprintd, the fingerprint service, over its socket
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// This is the whole interface for logging in and for settings: callers never see which reader
// is fitted or how it works.

#ifndef FP_CLIENT_H
#define FP_CLIENT_H

#include <stddef.h>

#define FP_SOCKET "/var/run/fingerprintd.sock"

// 1 only when the service says this finger matches user's enrolled one. A missing service, a
// reader error, a lockout, a timeout, a cancel and a no-match all give 0. Only root may ask.
// cancel_fd, when not -1, ends the wait as soon as it becomes readable.
int fp_verify(const char *user, int timeout_s, int cancel_fd);
// the same, with the service's word for the outcome in result: match, nomatch, locked, retry,
// busy, none, unavailable, or empty when the service could not be reached
int fp_verify_result(const char *user, int timeout_s, int cancel_fd, char *result, size_t len);

// whether the user has a finger enrolled on the fitted reader, 0 when unknown
int fp_has_finger(const char *user);

// after a correct password: clears the user's run of failed fingerprint tries (root only)
void fp_password_ok(const char *user);

// the sentence that tells the user how to touch the fitted reader, 0 when there is one
int fp_prompt(char *prompt, size_t len);

// enroll for the caller (or user, for root), progress lines go to progress, 0 on success,
// otherwise -1 and the service's reason in message
int fp_enroll(const char *user, const char *label, const char *password,
    void (*progress)(const char *line, void *ctx), void *ctx, char *message, size_t len);
int fp_delete(const char *user, char *message, size_t len);
// the label of the enrolled finger, or an empty string
int fp_list(const char *user, char *label, size_t llen, char *message, size_t len);

#endif
