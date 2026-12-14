// X1E80100.h - the lenovo yoga slim 7x (qualcomm x1e80100): the sc8280xp configuration on 4 KiB pages
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef _PEXPERT_ARM_X1E80100_H
#define _PEXPERT_ARM_X1E80100_H

#define X1E80100

#define NO_MONITOR 1
#define NO_ECORE 1

#define ARM_ARCH_TIMER

// pe_serial.c's console in DRAM (xnu-loader's ram log), picked by "pd,ramlog" on /arm-io/uart0,
// for qualcomm phones whose UART nobody can reach (the pixel 3a)
#define PD_RAMLOG_UART
// pe_serial.c's qualcomm GENI debug uart, picked by "qcom,geni-debug-uart" on /arm-io/uart0 (the pixel 3a's
// usb-c sideband serial)
#define PD_GENI_UART

/* The Yoga loader hands off with 4 KiB pages. */
#define __ARM_ARCH__              8
#define __ARM_VMSA__              8
#define __ARM_VFP__               4
#define __ARM_COHERENT_CACHE__    1
#define __ARM_DEBUG__             7
#if !ARM_LARGE_MEMORY
#define __ARM64_PMAP_SUBPAGE_L1__ 1
#endif
#define __ARM_PAN_AVAILABLE__     1

#ifndef ASSEMBLER

#define HAS_GICV3_FIQ             1
#define GIC_SPURIOUS_IRQ          1023

#define QEMUVIRT_IPI_SGI          0     /* sleh.c's name; must match GIC_IPI_SGI in PDArmGIC.cpp */
#define QEMUVIRT_GICD_BASE_PHYS   0x17000000ULL
#define QEMUVIRT_GICD_SIZE        0x10000ULL
#define QEMUVIRT_GICR_BASE_PHYS   0x17080000ULL
#define QEMUVIRT_GICR_SIZE        0x300000ULL

/* X1E80100 timer PPIs */
#define QEMUVIRT_TIMER_PPI_SEC    29
#define QEMUVIRT_TIMER_PPI_NONSEC 30
#define QEMUVIRT_TIMER_PPI_VIRT   27
#define QEMUVIRT_TIMER_PPI_HYP    26

#define QEMUVIRT_RAM_BASE_PHYS    0x80000000ULL

#endif /* ! ASSEMBLER */

#endif /* ! _PEXPERT_ARM_X1E80100_H */
