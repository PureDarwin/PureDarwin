// rootless.h - what the shared cache tools include it for, PureDarwin has no rootless volumes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_ROOTLESS_H
#define PD_ROOTLESS_H

#include <sys/types.h>

int rootless_protected_volume(const char *path);
int rootless_check_trusted_class(const char *path, const char *rootless_class);
int rootless_mkdir_restricted(const char *path, mode_t mode, const char *rootless_class);

#endif
