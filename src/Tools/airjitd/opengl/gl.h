// gl.h - the OpenGL executor's entry points
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef AIRJITD_GL_H
#define AIRJITD_GL_H

#include "../bridge.h"

#define PD_GL_FALLBACK 1

// nonzero when OpenGL is the chosen backend (see select.h)
int pd_gl_enabled(void);
// brings the context up: nonzero when it is ready
int pd_gl_available(void);
int pd_gl_compute(struct PDComputeRequest *r, uint8_t *base, uint32_t size);
int pd_gl_clear(const struct PDDrawTex *t, const float color[4], uint8_t *base, uint32_t size);
int pd_gl_draw(struct PDDrawRequest *r, uint8_t *base, uint32_t size);
const char *pd_gl_reason(void);
const char *pd_gl_renderer(void);
int pd_gl_hardware(void);
// accept a software renderer (llvmpipe), before the first pd_gl_available call: the choice with no Vulkan device does
void pd_gl_allow_software(void);
// Optional native Mesa framebuffer bridge; caller owns the display connection.
int pd_gl_present(uint32_t target);
void pd_gl_set_resident(int on);
int pd_gl_sync(uint32_t off, uint32_t len);
// Read a resident BGRA8 render target to a caller-owned system-memory buffer.
// Returns 1 when the target cannot use this path, 0 on success, or -1 on failure.
int pd_gl_present_copy(uint32_t off, void *destination, uint32_t pitch);
int pd_gl_present_copy_async(uint32_t off, void *destination, uint32_t pitch,
                             void **ready, uint32_t *ready_w, uint32_t *ready_h);
void pd_gl_dirty(uint32_t off, uint32_t len);
// a command buffer ended: the CPU may write shared memory before the next
void pd_gl_finish(void);

#endif
