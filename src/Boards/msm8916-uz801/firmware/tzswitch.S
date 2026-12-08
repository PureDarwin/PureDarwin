// tzswitch.S - 32-bit tz for stock msm8916 sbl1 that warm-resets the cpu into aarch64 at tf-a's bl31
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// sbl1 enters at el3 in aarch32. the boot remapper sends the next reset of this core to bl31
// and the aa64 select bit makes it start in aarch64, then rmr requests that reset.

	.syntax	unified
	.arm

	.equ	BL31_BASE, 0x86500000
	.equ	BL31_SIZE, 0x00020000
	.equ	APCS_BOOT_START_ADDR_SEC, 0x0b010004
	.equ	APCS_AA64NAA32, 0x0b01000c
	.equ	TCSR_BOOT_MISC_DETECT, 0x0193d100

	.section .text.entry, "ax"
	.globl	_start
_start:
	cpsid	aif
	.ifdef EDL_ON_RESET
	// source: xnu-port/NOTES.md, observed el3 cookie returning the next full reset to edl
	ldr	r0, =TCSR_BOOT_MISC_DETECT
	mov	r1, #1
	str	r1, [r0]
	dsb	sy
	.endif
	// sbl1 may have left bl31 in the data cache, push it out to dram
	ldr	r0, =BL31_BASE
	ldr	r1, =(BL31_BASE + BL31_SIZE)
1:	mcr	p15, 0, r0, c7, c10, 1		// dccmvac
	add	r0, r0, #64
	cmp	r0, r1
	blo	1b
	dsb	sy

	ldr	r0, =APCS_BOOT_START_ADDR_SEC
	ldr	r1, =(BL31_BASE | 1)
	str	r1, [r0]
	ldr	r0, =APCS_AA64NAA32
	mov	r1, #1
	str	r1, [r0]
	dsb	sy
	isb

	// rmr: aa64 and rr, a warm reset of this core into aarch64
	mrc	p15, 0, r0, c12, c0, 2
	orr	r0, r0, #3
	mcr	p15, 0, r0, c12, c0, 2
	isb
	dsb	sy
	// the power controller acts on the reset request once the core is in wfi
	wfi
	// still here: the reset request did nothing
2:	wfe
	b	2b
	.ltorg

	// lets a setup tool tell this tz from qualcomm's
	.ascii	"PDTZSWITCH1"

	// bl31's loadable bytes, placed where it was linked
	.section .bl31, "ax"
	.incbin	"bl31.bin"
