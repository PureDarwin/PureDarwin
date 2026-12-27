// compat32.h - what the two halves of 32-bit x86 support share
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef COMPAT32_H
#define COMPAT32_H

#include "elftrans.h"
#include "linux_nr.h"

typedef struct {
    uint32_t entry, base, limit, flags;
} LinuxUserDesc;

// a thread's three entries and the LDT slots they are in, 0 for an empty one
typedef struct {
    int slot[3];
    LinuxUserDesc desc[3];
} Compat32Tls;

typedef struct {
    uint32_t sp;
    int32_t flags;
    uint32_t size;
} LinuxStack32;

typedef struct {
    int32_t word[32];
} LinuxSiginfo32;

#ifdef ELFTRANS_COMPAT32
extern int compat32_exec_all;
extern __thread uint32_t compat32_robust_head;
_Noreturn void elftrans_restore32(const GuestRegs *r);
// a system call by its x86-64 number, with x86-64 structures
long compat32_call(long nr, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f);
uintptr_t compat32_take(uintptr_t address, size_t length);
long compat32_give(uintptr_t at, size_t length);
long compat32_mmap(uintptr_t at, size_t length, int prot, unsigned flags, int fd, uint64_t offset);
long compat32_mprotect(uintptr_t at, size_t length, int prot);
long compat32_mremap(uintptr_t old, size_t old_size, size_t new_size, unsigned flags, uintptr_t wanted);
long compat32_brk(uintptr_t wanted);
long compat32_set_thread_area(LinuxUserDesc *d);
long compat32_get_thread_area(LinuxUserDesc *d);
void *compat32_tls_clone(GuestRegs *child, const LinuxUserDesc *d, long *error);
long compat32_sigreturn(GuestRegs *r, int rt);
void compat32_siginfo_out(LinuxSiginfo32 *out, const void *from);
void compat32_siginfo_in(void *to, const LinuxSiginfo32 *in);
void compat32_build_frame(GuestRegs *r, int sig, const LinuxSigaction *action, const void *info, uint64_t before,
    const LinuxStack32 *stack, uintptr_t at, const uint64_t *fault);
#endif

#endif
