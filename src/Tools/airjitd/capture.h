// capture.h - replay files of a program's draws and kernels
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PD_CAPTURE_H
#define PD_CAPTURE_H

#include <stdint.h>

#include "bridge.h"

// true when this job is written: its bytes follow with after 0 before it runs and after 1 behind it
int pd_capture_draw(const struct PDDrawRequest *r);
int pd_capture_compute(const struct PDComputeRequest *r);
void pd_capture_draw_bytes(const struct PDDrawRequest *r, uint8_t *base, uint32_t size, int after);
void pd_capture_compute_bytes(const struct PDComputeRequest *r, uint8_t *base, uint32_t size, int after);
// the bytes a texture spans with its levels and slices (exec.c)
uint32_t pd_tex_span(const struct PDDrawTex *t, const struct PDTexLayout *l);

#endif
