// syment.h - COFF symbol table entry
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
// Written from the Microsoft PE Format specification (learn.microsoft.com/windows/win32/debug/pe-format).
#ifndef _COFF_SYMENT_H
#define _COFF_SYMENT_H

#include <stdint.h>

#define E_SYMNMLEN 8

/* 18 bytes on disk, so the struct is packed. */
struct syment {
    union {
	char e_name[E_SYMNMLEN];	/* short name, NUL padded */
	struct {
	    uint32_t e_zeroes;		/* zero when the name is in the string table */
	    uint32_t e_offset;		/* string table offset */
	} e;
    } e;
    uint32_t e_value;
    int16_t e_scnum;		/* SectionNumber, 1-based */
    uint16_t e_type;
    uint8_t e_sclass;		/* StorageClass */
    uint8_t e_numaux;		/* NumberOfAuxSymbols */
} __attribute__((packed));

/* Special section numbers */
#define IMAGE_SYM_UNDEFINED	0
#define IMAGE_SYM_ABSOLUTE	(-1)
#define IMAGE_SYM_DEBUG		(-2)

/* Storage classes */
#define IMAGE_SYM_CLASS_NULL		0
#define IMAGE_SYM_CLASS_EXTERNAL	2
#define IMAGE_SYM_CLASS_STATIC		3
#define IMAGE_SYM_CLASS_LABEL		6
#define IMAGE_SYM_CLASS_FUNCTION	101
#define IMAGE_SYM_CLASS_FILE		103

#endif /* _COFF_SYMENT_H */
