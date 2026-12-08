// pd_dyld4_compat.h - force-included into dyld4, what PureDarwin's SDK lacks for dyld-1335
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_DYLD4_COMPAT_H
#define PD_DYLD4_COMPAT_H
#include <Availability.h>
#include <TargetConditionals.h>
#include <stddef.h>
#include <stdint.h>
#include "compat-include/pd_compiler_limits.h"
#if __has_include(<ptrauth.h>)
#include <ptrauth.h>
#endif
#include <os/availability.h>

// platforms the SDK's availability macros do not know
#ifndef __API_AVAILABLE_PLATFORM_bridgeos
#define __API_AVAILABLE_PLATFORM_bridgeos(x) bridgeos,introduced=x
#endif
#ifndef __API_DEPRECATED_PLATFORM_bridgeos
#define __API_DEPRECATED_PLATFORM_bridgeos(x,y) bridgeos,introduced=x,deprecated=y
#endif
#ifndef __API_UNAVAILABLE_PLATFORM_bridgeos
#define __API_UNAVAILABLE_PLATFORM_bridgeos bridgeos,unavailable
#endif
#ifndef TARGET_OS_BRIDGE
#define TARGET_OS_BRIDGE 0
#endif
#ifndef TARGET_OS_EXCLAVEKIT
#define TARGET_OS_EXCLAVEKIT 0
#endif
#ifndef TARGET_OS_EXCLAVECORE
#define TARGET_OS_EXCLAVECORE 0
#endif
#ifndef TARGET_OS_VISION
#define TARGET_OS_VISION 0
#endif
#ifndef TARGET_OS_DRIVERKIT
#define TARGET_OS_DRIVERKIT 0
#endif

// xnu keeps these in the kernel-private half of sys/reason.h, the values are the ABI
#ifndef EXIT_REASON_USER_DESC_MAX_LEN
#define EXIT_REASON_USER_DESC_MAX_LEN 1024
#endif
#ifndef EXIT_REASON_PAYLOAD_MAX_LEN
#define EXIT_REASON_PAYLOAD_MAX_LEN 2048
#endif

#ifndef DYLD_EXCLAVEKIT_UNAVAILABLE
#define DYLD_EXCLAVEKIT_UNAVAILABLE
#endif

// newer mach-o/loader.h and nlist.h constants, values from the public cctools headers
#ifndef PLATFORM_FIRMWARE
#define PLATFORM_FIRMWARE 13
#endif
#ifndef PLATFORM_SEPOS
#define PLATFORM_SEPOS 14
#endif
#ifndef TOOL_LLD
#define TOOL_LLD 4
#endif
#ifndef N_COLD_FUNC
#define N_COLD_FUNC 0x0400
#endif

// pd_dyld4_glue.c
#include <stdarg.h>
#ifdef __cplusplus
extern "C"
#endif
int _simple_vsnprintf(char *str, size_t size, const char *fmt, va_list ap);
#ifdef __cplusplus
extern "C"
#endif
int proc_set_dyld_all_image_info(void *buffer, int buffersize);

#ifndef PLATFORM_UNKNOWN
#define PLATFORM_UNKNOWN 0
#endif
#ifndef PLATFORM_IOSMAC
#define PLATFORM_IOSMAC 6
#endif
#ifndef PLATFORM_VISIONOS
#define PLATFORM_VISIONOS 11
#endif

// AMFI dyld policy bits newer than PureDarwin's libamfi.h, the amfi kext grants every bit
#define AMFI_DYLD_OUTPUT_ALLOW_DEVELOPMENT_VARS (1 << 7)
#define AMFI_DYLD_OUTPUT_ALLOW_EMBEDDED_VARS (1 << 8)
#define AMFI_DYLD_OUTPUT_ALLOW_LIBSYSTEM_OVERRIDE (1 << 9)

// the OSAtomic calls dyld's syscall vector names, libkern/OSAtomic.h declares them only for C
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif
void OSMemoryBarrier(void);
bool OSAtomicCompareAndSwapPtrBarrier(void *oldValue, void *newValue, void * volatile *value);
#ifdef __cplusplus
}
#endif

#endif
