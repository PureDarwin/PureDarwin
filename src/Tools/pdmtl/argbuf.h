// argbuf.h - argument buffers for an executor that only knows bound resources
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDMTL_ARGBUF_H
#define PDMTL_ARGBUF_H

#include <llvm-c/Core.h>

#include "pdmtl.h"

// turns each resource the entry function name loads from a buffer into a parameter with a free Metal index. Returns how
// many refs it filled, 0 when the module is unchanged, -1 with err when a load cannot be followed. taken has a bit for
// each buffer index something else uses
int pd_argbuf_flatten(LLVMModuleRef mod, const char *name, uint32_t taken, struct pdmtl_argref *refs, char *err,
                      size_t errlen);

// the members of the struct bound at a buffer index, and that struct's size and alignment
unsigned pd_argbuf_members(LLVMModuleRef mod, const char *name, unsigned buffer, struct pdmtl_argmember *out,
                           unsigned max, uint32_t *size, uint32_t *align);

#endif
