// filehdr.h - COFF file header that follows the PE signature
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
// Written from the Microsoft PE Format specification (learn.microsoft.com/windows/win32/debug/pe-format).
#ifndef _COFF_FILEHDR_H
#define _COFF_FILEHDR_H

#include <stdint.h>

struct filehdr {
    uint16_t f_magic;		/* Machine */
    uint16_t f_nscns;		/* NumberOfSections */
    uint32_t f_timdat;		/* TimeDateStamp */
    uint32_t f_symptr;		/* PointerToSymbolTable */
    uint32_t f_nsyms;		/* NumberOfSymbols */
    uint16_t f_opthdr;		/* SizeOfOptionalHeader */
    uint16_t f_flags;		/* Characteristics */
};

/* Machine types */
#define IMAGE_FILE_MACHINE_UNKNOWN	0x0
#define IMAGE_FILE_MACHINE_I386		0x14c
#define IMAGE_FILE_MACHINE_ARM		0x1c0
#define IMAGE_FILE_MACHINE_THUMB	0x1c2
#define IMAGE_FILE_MACHINE_ARMNT	0x1c4
#define IMAGE_FILE_MACHINE_EBC		0xebc
#define IMAGE_FILE_MACHINE_AMD64	0x8664
#define IMAGE_FILE_MACHINE_ARM64	0xaa64

/* Characteristics */
#define IMAGE_FILE_RELOCS_STRIPPED		0x0001
#define IMAGE_FILE_EXECUTABLE_IMAGE		0x0002
#define IMAGE_FILE_LINE_NUMS_STRIPPED		0x0004
#define IMAGE_FILE_LOCAL_SYMS_STRIPPED		0x0008
#define IMAGE_FILE_AGGRESSIVE_WS_TRIM		0x0010
#define IMAGE_FILE_LARGE_ADDRESS_AWARE		0x0020
#define IMAGE_FILE_BYTES_REVERSED_LO		0x0080
#define IMAGE_FILE_32BIT_MACHINE		0x0100
#define IMAGE_FILE_DEBUG_STRIPPED		0x0200
#define IMAGE_FILE_REMOVABLE_RUN_FROM_SWAP	0x0400
#define IMAGE_FILE_NET_RUN_FROM_SWAP		0x0800
#define IMAGE_FILE_SYSTEM			0x1000
#define IMAGE_FILE_DLL				0x2000
#define IMAGE_FILE_UP_SYSTEM_ONLY		0x4000
#define IMAGE_FILE_BYTES_REVERSED_HI		0x8000

#endif /* _COFF_FILEHDR_H */
