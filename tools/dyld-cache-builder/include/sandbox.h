// sandbox.h - every sandbox check passes on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <sys/types.h>
enum sandbox_filter_type { SANDBOX_FILTER_NONE = 0, SANDBOX_FILTER_PATH = 1 };
#define SANDBOX_CHECK_NO_REPORT 0x40000000
static inline int sandbox_check(pid_t pid, const char *op, int type, ...) { (void)pid; (void)op; (void)type; return 0; }
