#ifndef _PEXPERT_ARM_BCM2837_H
#define _PEXPERT_ARM_BCM2837_H

// Broadcom BCM2837 (Raspberry Pi 3), Cortex-A53. No 16KB granule on the A53, so 4KB pages, no __ARM_16K_PG__

#define NO_MONITOR 1
#define NO_ECORE 1

#define BCM2837
// the generic timer arrives as an FIQ through the SoC's per-core interrupt block, sleh_fiq() takes it as is.
// Device interrupts go through the legacy controller, PDBcm2835IC in the platform expert
#define ARM_ARCH_TIMER

#define __ARM_ARCH__              8
#define __ARM_VMSA__              8
#define __ARM_VFP__               4
#define __ARM_COHERENT_CACHE__    1
#define __ARM_DEBUG__             7
#if !ARM_LARGE_MEMORY
#define __ARM64_PMAP_SUBPAGE_L1__ 1
#endif
// No __ARM_PAN_AVAILABLE__: PAN is ARMv8.1 and Cortex-A53 is ARMv8.0

#ifndef ASSEMBLER

// the loader sets up the PL011 and publishes it as /arm-io/uart0, "arm,pl011"
#define PL011_UART

// no fixed panic log: the loader reports 64MB of RAM, any address picked here would be outside it
#endif // ! ASSEMBLER

#endif // ! _PEXPERT_ARM_BCM2837_H
