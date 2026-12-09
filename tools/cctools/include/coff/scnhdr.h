// scnhdr.h - PE/COFF section header
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
// Written from the Microsoft PE Format specification (learn.microsoft.com/windows/win32/debug/pe-format).
#ifndef _COFF_SCNHDR_H
#define _COFF_SCNHDR_H

#include <stdint.h>

struct scnhdr {
    char s_name[8];
    uint32_t s_vsize;		/* VirtualSize */
    uint32_t s_vaddr;		/* VirtualAddress */
    uint32_t s_size;		/* SizeOfRawData */
    uint32_t s_scnptr;		/* PointerToRawData */
    uint32_t s_relptr;		/* PointerToRelocations */
    uint32_t s_lnnoptr;		/* PointerToLinenumbers */
    uint16_t s_nreloc;		/* NumberOfRelocations */
    uint16_t s_nlnno;		/* NumberOfLinenumbers */
    uint32_t s_flags;		/* Characteristics */
};

/* Characteristics */
#define IMAGE_SCN_TYPE_NO_PAD			0x00000008
#define IMAGE_SCN_CNT_CODE			0x00000020
#define IMAGE_SCN_CNT_INITIALIZED_DATA		0x00000040
#define IMAGE_SCN_CNT_UNINITIALIZED_DATA	0x00000080
#define IMAGE_SCN_LNK_INFO			0x00000200
#define IMAGE_SCN_LNK_REMOVE			0x00000800
#define IMAGE_SCN_LNK_COMDAT			0x00001000
#define IMAGE_SCN_LNK_NRELOC_OVFL		0x01000000
#define IMAGE_SCN_MEM_DISCARDABLE		0x02000000
#define IMAGE_SCN_MEM_NOT_CACHED		0x04000000
#define IMAGE_SCN_MEM_NOT_PAGED			0x08000000
#define IMAGE_SCN_MEM_SHARED			0x10000000
#define IMAGE_SCN_MEM_EXECUTE			0x20000000
#define IMAGE_SCN_MEM_READ			0x40000000
#define IMAGE_SCN_MEM_WRITE			0x80000000

#endif /* _COFF_SCNHDR_H */
