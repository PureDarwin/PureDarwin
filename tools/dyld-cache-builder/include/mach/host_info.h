// host_info.h - no host_info on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <mach/mach.h>
struct host_basic_info {
    integer_t max_cpus;
    integer_t avail_cpus;
    natural_t memory_size;
    cpu_type_t cpu_type;
    cpu_subtype_t cpu_subtype;
    cpu_threadtype_t cpu_threadtype;
    integer_t physical_cpu;
    integer_t physical_cpu_max;
    integer_t logical_cpu;
    integer_t logical_cpu_max;
    uint64_t max_mem;
};
typedef struct host_basic_info host_basic_info_data_t;
typedef integer_t *host_info_t;
#define HOST_BASIC_INFO 1
#define HOST_BASIC_INFO_COUNT ((mach_msg_type_number_t)(sizeof(host_basic_info_data_t) / sizeof(integer_t)))
typedef mach_port_t host_t;
static inline host_t mach_host_self(void) { return 1; }
// the host is reported as a plain x86_64 Mac
static inline kern_return_t host_info(host_t h, int flavor, host_info_t info, mach_msg_type_number_t *count)
{
    (void)h; (void)flavor; (void)count;
    struct host_basic_info *b = (struct host_basic_info *)info;
    __builtin_memset(b, 0, sizeof(*b));
    b->cpu_type = CPU_TYPE_X86_64;
    b->cpu_subtype = CPU_SUBTYPE_X86_64_ALL;
    return 0;
}
