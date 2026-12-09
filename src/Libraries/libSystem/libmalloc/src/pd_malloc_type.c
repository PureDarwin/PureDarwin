// pd_malloc_type.c - the typed allocation entry points, the type descriptor is ignored
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <malloc/malloc.h>
#include <stdlib.h>
#include <stddef.h>

typedef unsigned long long pd_malloc_type_id_t;

#define PD_EXPORT __attribute__((visibility("default")))

PD_EXPORT void *malloc_type_malloc(size_t size, pd_malloc_type_id_t t) { (void)t; return malloc(size); }

PD_EXPORT void *malloc_type_calloc(size_t count, size_t size, pd_malloc_type_id_t t) { (void)t; return calloc(count, size); }

PD_EXPORT void *malloc_type_realloc(void *ptr, size_t size, pd_malloc_type_id_t t) { (void)t; return realloc(ptr, size); }

PD_EXPORT void malloc_type_free(void *ptr, pd_malloc_type_id_t t) { (void)t; free(ptr); }

PD_EXPORT void *malloc_type_valloc(size_t size, pd_malloc_type_id_t t) { (void)t; return valloc(size); }

PD_EXPORT void *malloc_type_aligned_alloc(size_t align, size_t size, pd_malloc_type_id_t t)
{
    (void)t;
    return aligned_alloc(align, size);
}

PD_EXPORT int malloc_type_posix_memalign(void **out, size_t align, size_t size, pd_malloc_type_id_t t)
{
    (void)t;
    return posix_memalign(out, align, size);
}

PD_EXPORT void *malloc_type_zone_malloc(malloc_zone_t *z, size_t size, pd_malloc_type_id_t t)
{
    (void)t;
    return malloc_zone_malloc(z, size);
}

PD_EXPORT void *malloc_type_zone_calloc(malloc_zone_t *z, size_t count, size_t size, pd_malloc_type_id_t t)
{
    (void)t;
    return malloc_zone_calloc(z, count, size);
}

PD_EXPORT void *malloc_type_zone_realloc(malloc_zone_t *z, void *ptr, size_t size, pd_malloc_type_id_t t)
{
    (void)t;
    return malloc_zone_realloc(z, ptr, size);
}

PD_EXPORT void malloc_type_zone_free(malloc_zone_t *z, void *ptr, pd_malloc_type_id_t t)
{
    (void)t;
    malloc_zone_free(z, ptr);
}

PD_EXPORT void *malloc_type_zone_valloc(malloc_zone_t *z, size_t size, pd_malloc_type_id_t t)
{
    (void)t;
    return malloc_zone_valloc(z, size);
}

PD_EXPORT void *malloc_type_zone_memalign(malloc_zone_t *z, size_t align, size_t size, pd_malloc_type_id_t t)
{
    (void)t;
    return malloc_zone_memalign(z, align, size);
}
