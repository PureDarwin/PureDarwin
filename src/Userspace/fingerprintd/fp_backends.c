// fp_backends.c - the backends this build of fingerprintd has, and how one is picked
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "fp_backends.h"
#include "backends/controlvault/cv_backend.h"

#include <stddef.h>

const struct fp_backend *const fp_backends[] = {
	&fp_controlvault,
	NULL,
};

const struct fp_backend *
fp_pick(const struct fp_backend *const *list, uint32_t (*lookup)(const char *name, void *ctx), void *ctx,
    uint32_t *service)
{
	for (int i = 0; list[i] != NULL; i++) {
		uint32_t s = lookup(list[i]->caps->name, ctx);

		if (s != 0) {
			*service = s;
			return list[i];
		}
	}
	*service = 0;
	return NULL;
}
