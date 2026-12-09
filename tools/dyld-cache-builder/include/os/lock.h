// lock.h - os_unfair_lock as a spin lock that yields, for the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_OS_LOCK_H
#define PD_HOST_OS_LOCK_H
#include <stdint.h>
#include <sched.h>
typedef struct os_unfair_lock_s { uint32_t _os_unfair_lock_opaque; } os_unfair_lock, *os_unfair_lock_t;
typedef uint32_t os_unfair_lock_options_t;
#define OS_UNFAIR_LOCK_INIT ((os_unfair_lock){0})
#define OS_UNFAIR_LOCK_NONE 0
#define OS_UNFAIR_LOCK_DATA_SYNCHRONIZATION 0x10000
static inline void os_unfair_lock_lock(os_unfair_lock_t l)
{
    while ( __atomic_exchange_n(&l->_os_unfair_lock_opaque, 1, __ATOMIC_ACQUIRE) )
        sched_yield();
}
static inline void os_unfair_lock_lock_with_options(os_unfair_lock_t l, os_unfair_lock_options_t o) { (void)o; os_unfair_lock_lock(l); }
static inline int os_unfair_lock_trylock(os_unfair_lock_t l) { return !__atomic_exchange_n(&l->_os_unfair_lock_opaque, 1, __ATOMIC_ACQUIRE); }
static inline void os_unfair_lock_unlock(os_unfair_lock_t l) { __atomic_store_n(&l->_os_unfair_lock_opaque, 0, __ATOMIC_RELEASE); }
static inline void os_unfair_lock_assert_owner(const os_unfair_lock *l) { (void)l; }
static inline void os_unfair_lock_assert_not_owner(const os_unfair_lock *l) { (void)l; }
typedef struct os_unfair_recursive_lock_s { os_unfair_lock ourl_lock; uint32_t ourl_count; } os_unfair_recursive_lock, *os_unfair_recursive_lock_t;
#define OS_UNFAIR_RECURSIVE_LOCK_INIT ((os_unfair_recursive_lock){OS_UNFAIR_LOCK_INIT, 0})
#endif
