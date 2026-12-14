// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Force-included into every FEXCore translation unit built for arm64 Darwin.
// FEXCore targets Linux and Windows; this fills in the Linux names it uses
// with Darwin equivalents so the core builds without a Linux libc.
#pragma once

#ifdef __APPLE__
#include <sys/types.h>
#include <sys/mman.h>
#include <errno.h>

#ifdef __cplusplus
extern "C" {
#endif
// The few Linux system calls FEXCore issues directly (futex, gettid, getcpu,
// rt_sigprocmask, tgkill), emulated on Darwin primitives in pd_fex_compat.c
long pd_linux_syscall(long number, ...);
#ifdef __cplusplus
}
#endif

// executable FEX allocations are JIT code buffers
#define PD_MAP_JIT(exec) ((exec) ? MAP_JIT : 0)

#ifndef MADV_HUGEPAGE
#define MADV_HUGEPAGE 14
#endif
#ifndef MADV_NOHUGEPAGE
#define MADV_NOHUGEPAGE 15
#endif
#ifndef MAP_NORESERVE
#define MAP_NORESERVE 0
#endif
#ifndef MAP_POPULATE
#define MAP_POPULATE 0
#endif
#else
#define PD_MAP_JIT(exec) 0
#endif /* __APPLE__ */

#ifdef __APPLE__
#include <math.h>
// glibc's sincos family, Darwin only has the __sincos builtins
static inline void sincos(double x, double* s, double* c) {
  *s = sin(x);
  *c = cos(x);
}
static inline void sincosf(float x, float* s, float* c) {
  *s = sinf(x);
  *c = cosf(x);
}
static inline void sincosl(long double x, long double* s, long double* c) {
  *s = sinl(x);
  *c = cosl(x);
}
#endif /* __APPLE__ */
