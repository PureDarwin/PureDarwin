// OSAtomic.h - the two OSAtomic calls dyld names, over the compiler builtins on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_OSATOMIC_H
#define PD_HOST_OSATOMIC_H
#include <stdbool.h>
static inline void OSMemoryBarrier(void) { __atomic_thread_fence(__ATOMIC_SEQ_CST); }
static inline bool OSAtomicCompareAndSwapPtrBarrier(void *o, void *n, void * volatile *v)
{
    return __atomic_compare_exchange_n(v, &o, n, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
}
#endif
