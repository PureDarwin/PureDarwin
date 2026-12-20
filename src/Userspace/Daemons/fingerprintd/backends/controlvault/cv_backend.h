// cv_backend.h - the ControlVault backend, and what its tests reach into
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef CV_BACKEND_H
#define CV_BACKEND_H

#include "cv_session.h"
#include "fp_backend.h"

extern const struct fp_backend fp_controlvault;

// the chip's IDs and the pinned key from what fingerprintd hands over, 0 on success
int cv_ids_from(const struct fp_ctx *c, struct cv_ids *ids);

// runs the backend over another transport, for the tests
void cv_backend_use(const struct cv_transport *t);

#endif
