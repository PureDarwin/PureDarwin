// fp_policy.h - fingerprintd's decisions about a verify, apart from sockets and readers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef FP_POLICY_H
#define FP_POLICY_H

#include "fp_backend.h"
#include "store.h"

// before a verify: have is store_load's answer, backend the fitted reader's name or NULL.
// "none" or "locked" when the reader must not be asked, NULL when it may be.
const char *fp_verify_gate(const struct fp_user *u, int have, const char *backend);

// after the reader answered: updates the failure count, sets *save when the record changed,
// and gives the word for the caller: match, nomatch, locked, retry or unavailable
const char *fp_verify_outcome(struct fp_user *u, enum fp_result r, int *save);

#endif
