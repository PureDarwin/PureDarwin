// elfaot_format.h - the records elfaot appends to a converted x86-64 or AArch64 ELF
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ELFAOT_FORMAT_H
#define ELFAOT_FORMAT_H

#include <stdint.h>

#define ELFAOT_MAGIC "PDAOT003"
#define ELFAOT_MAX_SYSCALLS 65536U

// AArch64 AOT instruction encodings:
// - svc #0 -> brk #0x515c (recorded in sites[])
// - mrs Xt, tpidr_el0 -> mrs Xt, tpidrro_el0 (runs natively against Darwin TPIDRRO_EL0)
// - msr tpidr_el0, Xt -> brk #(0x5160 + Rt) (recorded in sites[]; trap handler updates guest TLS)
// - brk #0x515f is elftrans's internal restore-all-registers trap for FRAME_SIGNAL
#define ELFAOT_A64_SVC0        0xd4000001U
#define ELFAOT_A64_BRK_SYSCALL 0xd42a2b80U
#define ELFAOT_A64_BRK_RESTORE 0xd42a2be0U
#define ELFAOT_A64_BRK_SET_TP  0xd42a2c00U
#define ELFAOT_A64_BRK_TP_MASK 0xfffffc1fU
#define ELFAOT_A64_MRS_TPIDR   0xd53bd040U
#define ELFAOT_A64_MRS_TPIDRRO 0xd53bd060U
#define ELFAOT_A64_MSR_TPIDR   0xd51bd040U

// after the ELF's own bytes: the trap sites (ELF virtual addresses), then this footer
typedef struct {
    char magic[8];
    uint64_t syscall_count;
    // the file it was made from, the cache uses it only while that file is unchanged
    uint64_t source_dev, source_ino, source_size;
    int64_t source_mtime_sec, source_mtime_nsec;
} AotFooter;

#endif
