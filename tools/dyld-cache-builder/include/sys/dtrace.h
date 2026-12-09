// dtrace.h - the DOF ioctl type dyld names, for the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <stdint.h>
typedef struct dof_ioctl_data { uint64_t dofiod_count; } dof_ioctl_data_t;
