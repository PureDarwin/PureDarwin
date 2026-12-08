// linux/uaccess.h for the host tests: user memory is the test's own
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_SHIM_UACCESS_H
#define PD_MSM_SHIM_UACCESS_H

extern int fake_copy_fail;      // copies left before copy_from_user faults, -1 never
static inline void *u64_to_user_ptr(u64 v) { return ((void *)(uintptr_t)v); }
static inline unsigned long
copy_from_user(void *to, const void *from, unsigned long n)
{
    if (fake_copy_fail == 0)
        return (n);
    if (fake_copy_fail > 0)
        fake_copy_fail--;
    memcpy(to, from, n);
    return (0);
}

#endif
