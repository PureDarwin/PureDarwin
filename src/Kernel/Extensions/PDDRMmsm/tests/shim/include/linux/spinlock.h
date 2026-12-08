// linux/spinlock.h for the host tests: one thread, so the lock only catches nesting
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_SHIM_SPINLOCK_H
#define PD_MSM_SHIM_SPINLOCK_H

typedef struct { int held; } spinlock_t;

static inline void spin_lock_init(spinlock_t *l) { l->held = 0; }
void fake_spin_lock(spinlock_t *l);         // fake.c: aborts on a lock taken twice
void fake_spin_unlock(spinlock_t *l);
#define spin_lock_irqsave(l, flags)         do { (flags) = 0; fake_spin_lock(l); } while (0)
#define spin_unlock_irqrestore(l, flags)    do { (void)(flags); fake_spin_unlock(l); } while (0)

#endif
