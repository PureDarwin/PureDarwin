// xshmfence_ulock.h - the fence of Linux's layout on ulock, for X servers that wait and trigger it with a futex
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// libxshmfence's pthread variant keeps a mutex and condition variable in the shared memory, which only a client
// that is itself this library can use. A Linux X server uses one 32 bit word with futexes, so this takes that
// layout and waits on it with the shared ulock calls, which pdlinux turns into shared futexes

#ifndef _XSHMFENCE_ULOCK_H_
#define _XSHMFENCE_ULOCK_H_

#include <errno.h>
#include <stdint.h>

extern int __ulock_wait(uint32_t op, void *addr, uint64_t value, uint32_t timeout);
extern int __ulock_wake(uint32_t op, void *addr, uint64_t wake_value);

#define UL_COMPARE_AND_WAIT_SHARED 3
#define ULF_WAKE_ALL 0x100

static inline int futex_wake(int32_t *addr)
{
	__ulock_wake(UL_COMPARE_AND_WAIT_SHARED | ULF_WAKE_ALL, addr, 0);
	return 0;
}

static inline int futex_wait(int32_t *addr, int32_t value)
{
	return __ulock_wait(UL_COMPARE_AND_WAIT_SHARED, addr, (uint32_t)value, 0) < 0 ? -1 : 0;
}

#define barrier() __asm__ __volatile__("" : : : "memory")

static inline void atomic_store(int32_t *f, int32_t v)
{
	barrier();
	*f = v;
	barrier();
}

static inline int32_t atomic_fetch(int32_t *a)
{
	int32_t v;

	barrier();
	v = *a;
	barrier();
	return v;
}

struct xshmfence {
	int32_t v;
};

#define xshmfence_init(fd)

#endif
