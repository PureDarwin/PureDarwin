// cpu_capabilities.h - no commpage on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <stdint.h>
// the CRC32C code reads the SSE4.2 bit, every x86_64 host the builder runs on has it
static const uint64_t pd_host_cpu_capabilities = 0x00000100;
#define _COMM_PAGE_CPU_CAPABILITIES64 (&pd_host_cpu_capabilities)
#define kHasSSE4_2 0x00000100
