// fp_policy.c - fingerprintd's decisions about a verify, apart from sockets and readers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "fp_policy.h"

#include <string.h>

const char *
fp_verify_gate(const struct fp_user *u, int have, const char *backend)
{
	// a record from another reader names templates this one doesn't have
	if (have != 0 || u->count == 0 || backend == NULL || strcmp(u->backend, backend) != 0)
		return "none";
	if (u->fails >= FP_LOCKOUT)
		return "locked";
	return NULL;
}

const char *
fp_verify_outcome(struct fp_user *u, enum fp_result r, int *save)
{
	*save = 0;
	switch (r) {
	case FP_R_MATCH:
		if (u->fails != 0) {
			u->fails = 0;
			*save = 1;
		}
		return "match";
	case FP_R_NOMATCH:
		if (u->fails < FP_LOCKOUT)
			u->fails++;
		*save = 1;
		return u->fails >= FP_LOCKOUT ? "locked" : "nomatch";
	case FP_R_BADSAMPLE:
	case FP_R_TIMEOUT:
	case FP_R_CANCELLED:
		return "retry";
	default:
		return "unavailable";
	}
}
