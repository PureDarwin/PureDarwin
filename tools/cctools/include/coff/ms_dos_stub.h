// ms_dos_stub.h - MS-DOS header and stub program that start a PE image
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
// Written from the Microsoft PE Format specification (learn.microsoft.com/windows/win32/debug/pe-format).
#ifndef _COFF_MS_DOS_STUB_H
#define _COFF_MS_DOS_STUB_H

#include <stdint.h>

#define DOSMAGIC 0x5a4d		/* "MZ" */

/* The 64-byte MS-DOS header followed by a 64-byte stub program. */
struct ms_dos_stub {
    uint16_t e_magic;
    uint16_t e_cblp;
    uint16_t e_cp;
    uint16_t e_crlc;
    uint16_t e_cparhdr;
    uint16_t e_minalloc;
    uint16_t e_maxalloc;
    uint16_t e_ss;
    uint16_t e_sp;
    uint16_t e_csum;
    uint16_t e_ip;
    uint16_t e_cs;
    uint16_t e_lfarlc;
    uint16_t e_ovno;
    uint16_t e_res[4];
    uint16_t e_oemid;
    uint16_t e_oeminfo;
    uint16_t e_res2[10];
    uint32_t e_lfanew;		/* file offset of the PE signature */
    uint8_t dos_program[64];
};

#endif /* _COFF_MS_DOS_STUB_H */
