// pd_host.h - what the CTF tools take from Darwin's libc, for a Linux build host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE 1
#endif
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <mach-o/loader.h>
typedef unsigned long ulong_t;
#ifndef __unused
#define __unused __attribute__((unused))
#endif
#ifndef __cplusplus
static inline int fls(int x) { return x ? 32 - __builtin_clz((unsigned)x) : 0; }
// BSD qsort_r passes its thunk first, glibc's passes it last
struct pd_qsort_thunk { void *t; int (*c)(void *, const void *, const void *); };
static inline int pd_qsort_cb(const void *a, const void *b, void *p) { struct pd_qsort_thunk *k = p; return k->c(k->t, a, b); }
#define qsort_r(base, n, sz, thunk, cmp) do { struct pd_qsort_thunk _k = { (thunk), (cmp) }; \
	qsort_r((base), (n), (sz), pd_qsort_cb, &_k); } while (0)
#endif
