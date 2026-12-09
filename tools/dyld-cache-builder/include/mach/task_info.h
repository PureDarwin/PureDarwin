// task_info.h - the dyld info flavor of task_info, for the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <mach/mach.h>
typedef integer_t *task_info_t;
struct task_dyld_info { uint64_t all_image_info_addr; uint64_t all_image_info_size; integer_t all_image_info_format; };
typedef struct task_dyld_info task_dyld_info_data_t;
#define TASK_DYLD_INFO 17
#define TASK_DYLD_INFO_COUNT ((mach_msg_type_number_t)(sizeof(task_dyld_info_data_t) / sizeof(natural_t)))
