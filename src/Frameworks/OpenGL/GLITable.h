// GLITable.h - the function table at the start of a CGL context
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_GLITABLE_H
#define PD_GLITABLE_H

// more than any program was seen to use
#define PD_GLI_SLOTS 1200

#ifndef __ASSEMBLER__
__attribute__((visibility("hidden"))) void pd_gli_fill(void *slots[PD_GLI_SLOTS]);
#endif

#endif
