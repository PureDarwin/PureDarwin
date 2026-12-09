// malloc.h - malloc_size over glibc's malloc_usable_size on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_MALLOC_H
#define PD_HOST_MALLOC_H
#include <malloc.h>
typedef struct _malloc_zone_t malloc_zone_t;
static inline size_t malloc_size(const void *p) { return malloc_usable_size((void *)p); }
#ifdef __cplusplus
extern "C"
#endif
malloc_zone_t *malloc_zone_from_ptr(const void *p);
#endif
