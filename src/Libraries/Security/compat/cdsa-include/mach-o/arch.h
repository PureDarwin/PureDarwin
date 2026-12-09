/*
 * mach-o/arch.h - architecture names and cpu types, as libSystem's NXGetArchInfo calls report them
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#ifndef PD_MACHO_ARCH_H
#define PD_MACHO_ARCH_H

#include <mach/machine.h>
#include <stdint.h>
#include <architecture/byte_order.h>
#include <mach-o/fat.h>

#ifdef __cplusplus
extern "C" {
#endif


typedef struct {
    const char *name;
    cpu_type_t cputype;
    cpu_subtype_t cpusubtype;
    enum NXByteOrder byteorder;
    const char *description;
} NXArchInfo;

extern const NXArchInfo *NXGetAllArchInfos(void);
extern const NXArchInfo *NXGetLocalArchInfo(void);
extern const NXArchInfo *NXGetArchInfoFromName(const char *name);
extern const NXArchInfo *NXGetArchInfoFromCpuType(cpu_type_t cputype, cpu_subtype_t cpusubtype);
extern struct fat_arch *NXFindBestFatArch(cpu_type_t cputype, cpu_subtype_t cpusubtype,
                                          struct fat_arch *fat_archs, uint32_t nfat_archs);

#ifdef __cplusplus
}
#endif

#endif
