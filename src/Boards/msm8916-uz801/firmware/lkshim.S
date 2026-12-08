// lkshim.S - runs qualcomm's 32-bit aboot on top of 64-bit tf-a on msm8916, from the hyp partition
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// tf-a enters here at el2 in aarch64. the shim drops to aboot at el1 in aarch32 and traps its smcs,
// since tf-a has none of qualcomm's scm calls. a 32-to-64 milestone call starts the kernel at el2.

	.equ	ABOOT_ENTRY, 0x8f600000
	.equ	LOG_BASE, 0x86440000		// smc log, inside the hyp region aboot never touches
	.equ	LOG_SLOTS, 1024			// 32 bytes each, after a 64-byte header

	.equ	LED_GREEN, 0x01047004
	.equ	LED_RED, 0x01048004
	.equ	LED_BLUE, 0x01049004

	.equ	FID_IS_CALL_AVAIL, 0x02000601
	.equ	FID_MILESTONE_32_64, 0x0200010f

	.equ	HCR_RW, (1 << 31)
	.equ	HCR_TSC, (1 << 19)

	.macro	led r, g, b
	// output enable first, the pins are still inputs before aboot runs
	mov	w10, #0x200
	ldr	x9, =(LED_RED - 4)
	str	w10, [x9]
	ldr	x9, =(LED_GREEN - 4)
	str	w10, [x9]
	ldr	x9, =(LED_BLUE - 4)
	str	w10, [x9]
	ldr	x9, =LED_RED
	mov	w10, #(\r << 1)
	str	w10, [x9]
	ldr	x9, =LED_GREEN
	mov	w10, #(\g << 1)
	str	w10, [x9]
	ldr	x9, =LED_BLUE
	mov	w10, #(\b << 1)
	str	w10, [x9]
	dsb	sy
	.endm

	.section .text.entry, "ax"
	.globl	_start
_start:
	msr	daifset, #0xf

	// log header: magic, count of smcs seen
	ldr	x0, =LOG_BASE
	ldr	x1, =0x4b484c53			// "SLHK"
	str	w1, [x0]
	str	wzr, [x0, #4]

	adr	x0, vectors
	msr	vbar_el2, x0
	adrp	x0, stack_top
	add	x0, x0, :lo12:stack_top
	mov	sp, x0

	// el1 runs aarch32 and its smcs trap here, timers and fp are left to it
	mov	x0, #HCR_TSC
	msr	hcr_el2, x0
	mrs	x0, cnthctl_el2
	orr	x0, x0, #3
	msr	cnthctl_el2, x0
	msr	cntvoff_el2, xzr
	mrs	x0, midr_el1
	msr	vpidr_el2, x0
	mrs	x0, mpidr_el1
	msr	vmpidr_el2, x0
	mov	x0, #0x33ff
	msr	cptr_el2, x0
	msr	hstr_el2, xzr
	ldr	x0, =0x00c50838			// aarch32 sctlr reset value, mmu and caches off
	msr	sctlr_el1, x0
	isb

	// bring the rpm out of reset, the stock hyp's job (address from the qhypstub readme). by
	// observation the register holds 0x3 in reset and 0x2 once stock hyp has released it
	ldr	x0, =0x01860000
	ldr	w1, [x0]
	bic	w1, w1, #1
	str	w1, [x0]
	dsb	sy

	// ask aboot for fastboot: stock android cannot run without qualcomm's tz
	ldr	x0, =0x0860065c
	ldr	w1, =0x77665500
	str	w1, [x0]
	dsb	sy

	// aarch32 svc mode with a, i and f masked
	mov	x0, #0x1d3
	msr	spsr_el2, x0
	ldr	x0, =ABOOT_ENTRY
	msr	elr_el2, x0
	mov	x0, xzr
	mov	x1, xzr
	mov	x2, xzr
	mov	x3, xzr
	eret

// everything but a trapped smc from aarch32 el1 is unexpected: red led, and stop
unexpected:
	led	1, 0, 0
1:	wfe
	b	1b

// a trapped smc: x0-x5 are aboot's r0-r5
smc_trap:
	sub	sp, sp, #(32 * 8)
	stp	x0, x1, [sp, #0]
	stp	x2, x3, [sp, #16]
	stp	x4, x5, [sp, #32]
	stp	x6, x7, [sp, #48]
	stp	x8, x9, [sp, #64]
	stp	x10, x11, [sp, #80]
	stp	x12, x13, [sp, #96]
	stp	x14, x15, [sp, #112]
	stp	x16, x17, [sp, #128]
	stp	x18, x30, [sp, #144]

	mrs	x9, esr_el2
	lsr	x10, x9, #26
	cmp	x10, #0x13			// smc from aarch32
	b.ne	unexpected

	// log fid and r1-r5 into the next slot
	ldr	x9, =LOG_BASE
	ldr	w10, [x9, #4]
	add	w11, w10, #1
	str	w11, [x9, #4]
	and	w10, w10, #(LOG_SLOTS - 1)
	add	x10, x9, x10, lsl #5
	add	x10, x10, #64
	stp	w0, w1, [x10, #0]
	stp	w2, w3, [x10, #8]
	stp	w4, w5, [x10, #16]
	dsb	sy

	// the trapped smc returns to the instruction after it
	mrs	x9, elr_el2
	add	x9, x9, #4
	msr	elr_el2, x9

	cmp	w0, #1				// legacy armv7 scm: r2 is a command buffer
	b.eq	legacy
	bic	w12, w0, #0x80000000		// drop the atomic bit
	ldr	w13, =FID_IS_CALL_AVAIL
	cmp	w12, w13
	b.eq	call_avail
	ldr	w13, =FID_MILESTONE_32_64
	cmp	w12, w13
	b.eq	milestone
	lsr	w13, w12, #24
	cmp	w13, #0x84			// psci from aarch32: pass it to tf-a
	b.eq	psci

	// any other scm call: report success with nothing returned
	mov	x0, xzr
	mov	x1, xzr
	mov	x2, xzr
	mov	x3, xzr
	b	smc_return

// legacy scm: the response header sits resp_hdr_offset into the command, aboot polls is_complete.
// the response data is zeroed, so every call reads as done with nothing to report
legacy:
	mov	w9, w2
	ldr	w10, [x9, #8]			// resp_hdr_offset
	add	x10, x9, x10
	ldr	w11, [x10, #0]			// response len
	ldr	w12, [x10, #4]			// response data offset
	add	x13, x10, x12
	add	x14, x10, x11
1:	cmp	x13, x14
	b.hs	2f
	str	wzr, [x13], #4
	b	1b
2:	mov	w11, #1
	str	w11, [x10, #8]			// is_complete
	dsb	sy
	mov	x0, xzr
	mov	x1, xzr
	mov	x2, xzr
	mov	x3, xzr
	b	smc_return

// only the availability query itself is "available", aboot then skips the optional tz services
call_avail:
	ldr	x9, [sp, #16]			// r2: the call asked about
	bic	w9, w9, #0x80000000
	ldr	w10, =FID_IS_CALL_AVAIL
	cmp	w9, w10
	cset	x1, eq
	mov	x0, xzr
	mov	x2, xzr
	mov	x3, xzr
	b	smc_return

psci:
	ldp	x0, x1, [sp, #0]
	ldp	x2, x3, [sp, #16]
	smc	#0
	b	smc_return

smc_return:
	stp	x0, x1, [sp, #0]
	stp	x2, x3, [sp, #16]
	ldp	x0, x1, [sp, #0]
	ldp	x2, x3, [sp, #16]
	ldp	x4, x5, [sp, #32]
	ldp	x6, x7, [sp, #48]
	ldp	x8, x9, [sp, #64]
	ldp	x10, x11, [sp, #80]
	ldp	x12, x13, [sp, #96]
	ldp	x14, x15, [sp, #112]
	ldp	x16, x17, [sp, #128]
	ldp	x18, x30, [sp, #144]
	add	sp, sp, #(32 * 8)
	eret

// r2 holds an el1_system_param block (x0-x8, then the entry point), the kernel starts at el2 in aarch64
milestone:
	mov	w9, w2
	ldr	x10, [x9, #(9 * 8)]
	msr	elr_el2, x10
	mov	x10, #0x3c9			// el2h, daif masked
	msr	spsr_el2, x10
	mov	x10, #HCR_RW			// el1 back to aarch64, no traps left
	msr	hcr_el2, x10
	msr	vbar_el2, xzr
	isb
	ldp	x0, x1, [x9, #0]
	ldp	x2, x3, [x9, #16]
	ldp	x4, x5, [x9, #32]
	ldp	x6, x7, [x9, #48]
	ldr	x8, [x9, #64]
	mov	x10, xzr
	mov	sp, x10
	eret

	.ltorg

	.balign	0x800
vectors:
	// current el with sp_el0, then sp_elx
	.rept	8
	b	unexpected
	.balign	0x80
	.endr
	// lower el in aarch64
	.rept	4
	b	unexpected
	.balign	0x80
	.endr
	// lower el in aarch32: synchronous, irq, fiq, serror
	b	smc_trap
	.balign	0x80
	.rept	3
	b	unexpected
	.balign	0x80
	.endr

	.section .bss
	.balign	16
	.space	0x2000
stack_top:
