// amdgpu_ids.h - AMD GPU marketing names from libdrm's amdgpu.ids, which the image ships for mesa
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef AMDGPU_IDS_H
#define AMDGPU_IDS_H

#include <stddef.h>

// the name for a PCI device id and revision id from the list at path, or from the places libdrm installs it when
// path is NULL. An exact pair wins, otherwise the device id alone when all its rows agree. 1 when found.
int pd_amdgpu_name(const char *path, unsigned device, unsigned revision, char *out, size_t len);

#endif
