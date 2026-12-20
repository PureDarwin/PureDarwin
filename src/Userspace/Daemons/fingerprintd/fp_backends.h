// fp_backends.h - picking the backend for the reader IOKit has
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef FP_BACKENDS_H
#define FP_BACKENDS_H

#include "fp_backend.h"

// the backends this build has, NULL-terminated
extern const struct fp_backend *const fp_backends[];

// the first backend in list for which lookup finds a service carrying its name, NULL when none
// does; lookup gives the service, 0 for none, and the service found goes to *service
const struct fp_backend *fp_pick(const struct fp_backend *const *list,
    uint32_t (*lookup)(const char *name, void *ctx), void *ctx, uint32_t *service);

#endif
