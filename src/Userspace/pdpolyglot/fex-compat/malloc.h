// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Linux <malloc.h> for FEXCore on Darwin
#pragma once
#include <stdlib.h>
#include <malloc/malloc.h>
static inline size_t malloc_usable_size(void* p) {
  return malloc_size(p);
}
static inline void* memalign(size_t align, size_t size) {
  void* p = NULL;
  if (align < sizeof(void*)) {
    align = sizeof(void*);
  }
  return posix_memalign(&p, align, size) == 0 ? p : NULL;
}
