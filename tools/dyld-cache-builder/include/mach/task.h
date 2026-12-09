// task.h - no task calls on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <mach/mach.h>
typedef mach_port_t task_port_t;
typedef mach_port_t task_name_t;
#include <mach/task_info.h>
