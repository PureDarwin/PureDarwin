// pd_host_compat.h - force-included into the dyld cache builder, what a Linux host lacks for dyld-1335
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_COMPAT_H
#define PD_HOST_COMPAT_H
#include <Availability.h>
#include <TargetConditionals.h>
#include <stddef.h>
#include <stdint.h>

// newer mach-o/loader.h constants, values from the public cctools headers
#ifndef PLATFORM_FIRMWARE
#define PLATFORM_FIRMWARE 13
#endif
#ifndef PLATFORM_SEPOS
#define PLATFORM_SEPOS 14
#endif
#ifndef PLATFORM_IOSMAC
#define PLATFORM_IOSMAC 6
#endif
#ifndef PLATFORM_UNKNOWN
#define PLATFORM_UNKNOWN 0
#endif
#ifndef TOOL_LLD
#define TOOL_LLD 4
#endif
#ifndef N_COLD_FUNC
#define N_COLD_FUNC 0x0400
#endif

#include <sys/cdefs.h>
#ifndef __printflike
#define __printflike(a, b) __attribute__((format(printf, a, b)))
#endif
#ifndef __unused
#define __unused __attribute__((unused))
#endif
#ifndef __dead2
#define __dead2 __attribute__((noreturn))
#endif

// Darwin's file system object id
typedef struct fsobj_id { uint32_t fid_objno; uint32_t fid_generation; } fsobj_id_t;

#include <mach/mach.h>
#define mach_vm_round_page(x) (((mach_vm_offset_t)(x) + PAGE_MASK) & ~((mach_vm_offset_t)PAGE_MASK))
#define mach_vm_trunc_page(x) ((mach_vm_offset_t)(x) & ~((mach_vm_offset_t)PAGE_MASK))

#include <libkern/OSByteOrder.h>
#include <mach/task.h>
#include <arpa/inet.h>
#include <strings.h>
#include <unistd.h>

#ifndef AR_EFMT1
#define AR_EFMT1 "#1/"
#endif

static inline int fls(int x) { return x ? 32 - __builtin_clz((unsigned)x) : 0; }
static inline int flsl(long x) { return x ? 64 - __builtin_clzl((unsigned long)x) : 0; }
static inline kern_return_t vm_copy(vm_map_t t, vm_address_t src, vm_size_t size, vm_address_t dst)
{
    (void)t;
    __builtin_memmove((void *)dst, (const void *)src, size);
    return KERN_SUCCESS;
}
#include <uuid/uuid.h>
#include <fcntl.h>
#ifndef DYLD_DRIVERKIT_UNAVAILABLE
#define DYLD_DRIVERKIT_UNAVAILABLE
#endif
#ifndef DYLD_EXCLAVEKIT_UNAVAILABLE
#define DYLD_EXCLAVEKIT_UNAVAILABLE
#endif
#define CCSHA1_OUTPUT_SIZE 20
#define CCSHA256_OUTPUT_SIZE 32
#define CCSHA384_OUTPUT_SIZE 48
// F_GETPATH is answered from /proc/self/fd on the Linux host, see pd_host_fcntl
#define F_GETPATH 50
#ifdef __cplusplus
extern "C" {
#endif
void abort_report_np(const char *fmt, ...) __attribute__((noreturn, format(printf, 1, 2)));
kern_return_t mach_port_deallocate(mach_port_t task, mach_port_t name);
int sysctlbyname(const char *name, void *oldp, size_t *oldlenp, void *newp, size_t newlen);
int pd_host_fcntl(int fd, int cmd, ...);
#ifdef __cplusplus
}
#endif
#define fcntl pd_host_fcntl
#ifdef __cplusplus
extern "C"
#endif
ssize_t fsgetpath(char *buf, size_t size, fsid_t *fsid, uint64_t objid);
#ifndef __offsetof
#define __offsetof(t, f) __builtin_offsetof(t, f)
#endif
// Darwin's raw uptime clock, the monotonic clock serves on the Linux host
#ifndef CLOCK_UPTIME_RAW
#define CLOCK_UPTIME_RAW CLOCK_MONOTONIC_RAW
#endif
#include <time.h>
static inline uint64_t clock_gettime_nsec_np(clockid_t c)
{
    struct timespec ts;
    clock_gettime(c, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}
#define htonll(x) __builtin_bswap64(x)
#define ntohll(x) __builtin_bswap64(x)
#ifdef __cplusplus
extern "C" {
#endif
int issetugid(void);
mach_port_t mach_thread_self(void);
mach_port_t task_self_trap(void);
kern_return_t thread_switch(mach_port_t thread, int option, uint32_t time);
#ifdef __cplusplus
}
#endif
#include <pd_host_darwin_calls.h>
#ifdef __cplusplus
#include <dispatch/dispatch.h>
#endif
#ifndef MAP_RESILIENT_CODESIGN
#define MAP_RESILIENT_CODESIGN 0
#endif
#ifndef O_EXLOCK
#define O_EXLOCK 0
#endif
#endif
