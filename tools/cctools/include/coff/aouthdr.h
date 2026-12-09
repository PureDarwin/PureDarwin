// aouthdr.h - PE32 and PE32+ optional headers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
// Written from the Microsoft PE Format specification (learn.microsoft.com/windows/win32/debug/pe-format).
#ifndef _COFF_AOUTHDR_H
#define _COFF_AOUTHDR_H

#include <stdint.h>

#define PE32MAGIC	0x10b
#define PE32PMAGIC	0x20b

#define IMAGE_NUMBEROF_DIRECTORY_ENTRIES 16

/*
 * DataDirectory[i][0] is the RVA and [i][1] the size.  vstamp holds the
 * linker major version in its low byte and the minor version in its high byte.
 */
struct aouthdr {
    uint16_t magic;
    uint16_t vstamp;
    uint32_t tsize;		/* SizeOfCode */
    uint32_t dsize;		/* SizeOfInitializedData */
    uint32_t bsize;		/* SizeOfUninitializedData */
    uint32_t entry;		/* AddressOfEntryPoint */
    uint32_t text_start;	/* BaseOfCode */
    uint32_t data_start;	/* BaseOfData */
    uint32_t ImageBase;
    uint32_t SectionAlignment;
    uint32_t FileAlignment;
    uint16_t MajorOperatingSystemVersion;
    uint16_t MinorOperatingSystemVersion;
    uint16_t MajorImageVersion;
    uint16_t MinorImageVersion;
    uint16_t MajorSubsystemVersion;
    uint16_t MinorSubsystemVersion;
    uint32_t Win32VersionValue;
    uint32_t SizeOfImage;
    uint32_t SizeOfHeaders;
    uint32_t CheckSum;
    uint16_t Subsystem;
    uint16_t DllCharacteristics;
    uint32_t SizeOfStackReserve;
    uint32_t SizeOfStackCommit;
    uint32_t SizeOfHeapReserve;
    uint32_t SizeOfHeapCommit;
    uint32_t LoaderFlags;
    uint32_t NumberOfRvaAndSizes;
    uint32_t DataDirectory[IMAGE_NUMBEROF_DIRECTORY_ENTRIES][2];
};

/* PE32+ has no BaseOfData and widens ImageBase and the stack and heap sizes. */
struct aouthdr_64 {
    uint16_t magic;
    uint16_t vstamp;
    uint32_t tsize;
    uint32_t dsize;
    uint32_t bsize;
    uint32_t entry;
    uint32_t text_start;
    uint64_t ImageBase;
    uint32_t SectionAlignment;
    uint32_t FileAlignment;
    uint16_t MajorOperatingSystemVersion;
    uint16_t MinorOperatingSystemVersion;
    uint16_t MajorImageVersion;
    uint16_t MinorImageVersion;
    uint16_t MajorSubsystemVersion;
    uint16_t MinorSubsystemVersion;
    uint32_t Win32VersionValue;
    uint32_t SizeOfImage;
    uint32_t SizeOfHeaders;
    uint32_t CheckSum;
    uint16_t Subsystem;
    uint16_t DllCharacteristics;
    uint64_t SizeOfStackReserve;
    uint64_t SizeOfStackCommit;
    uint64_t SizeOfHeapReserve;
    uint64_t SizeOfHeapCommit;
    uint32_t LoaderFlags;
    uint32_t NumberOfRvaAndSizes;
    uint32_t DataDirectory[IMAGE_NUMBEROF_DIRECTORY_ENTRIES][2];
};

/* Subsystem */
#define IMAGE_SUBSYSTEM_UNKNOWN			0
#define IMAGE_SUBSYSTEM_NATIVE			1
#define IMAGE_SUBSYSTEM_WINDOWS_GUI		2
#define IMAGE_SUBSYSTEM_WINDOWS_CUI		3
#define IMAGE_SUBSYSTEM_EFI_APPLICATION		10
#define IMAGE_SUBSYSTEM_EFI_BOOT_SERVICE_DRIVER	11
#define IMAGE_SUBSYSTEM_EFI_RUNTIME_DRIVER	12
#define IMAGE_SUBSYSTEM_EFI_ROM			13

/* DataDirectory indexes */
#define IMAGE_DIRECTORY_ENTRY_EXPORT		0
#define IMAGE_DIRECTORY_ENTRY_IMPORT		1
#define IMAGE_DIRECTORY_ENTRY_RESOURCE		2
#define IMAGE_DIRECTORY_ENTRY_EXCEPTION		3
#define IMAGE_DIRECTORY_ENTRY_SECURITY		4
#define IMAGE_DIRECTORY_ENTRY_BASERELOC		5
#define IMAGE_DIRECTORY_ENTRY_DEBUG		6

#endif /* _COFF_AOUTHDR_H */
