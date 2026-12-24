// GLNames.S - the GL functions the driver has and libGL does not export, mostly the ARB and EXT names
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A Mac program looks these up in OpenGL.framework with dlsym, and calls through null when one is missing.
// The first call asks the driver for the function, later calls jump straight to it.

#if defined(__x86_64__)

.macro pd_gl sym, str
	.section __TEXT,__cstring,cstring_literals
Lname\@:
	.asciz "\str"
	.section __DATA,__data
	.p2align 3
Lslot\@:
	.quad 0
	.quad Lname\@
	.section __TEXT,__text,regular,pure_instructions
	.globl \sym
	.p2align 4
\sym:
	leaq Lslot\@(%rip), %r11
	cmpq $0, (%r11)
	je Lfirst
	jmpq *(%r11)
.endm

	.section __TEXT,__text,regular,pure_instructions
	.p2align 4
Lfirst:
	pushq %rbp
	movq %rsp, %rbp
	subq $192, %rsp
	movq %rdi, 0(%rsp)
	movq %rsi, 8(%rsp)
	movq %rdx, 16(%rsp)
	movq %rcx, 24(%rsp)
	movq %r8, 32(%rsp)
	movq %r9, 40(%rsp)
	movaps %xmm0, 64(%rsp)
	movaps %xmm1, 80(%rsp)
	movaps %xmm2, 96(%rsp)
	movaps %xmm3, 112(%rsp)
	movaps %xmm4, 128(%rsp)
	movaps %xmm5, 144(%rsp)
	movaps %xmm6, 160(%rsp)
	movaps %xmm7, 176(%rsp)
	movq %r11, %rdi
	callq _pd_gl_resolve
	movq %rax, %r11
	movq 0(%rsp), %rdi
	movq 8(%rsp), %rsi
	movq 16(%rsp), %rdx
	movq 24(%rsp), %rcx
	movq 32(%rsp), %r8
	movq 40(%rsp), %r9
	movaps 64(%rsp), %xmm0
	movaps 80(%rsp), %xmm1
	movaps 96(%rsp), %xmm2
	movaps 112(%rsp), %xmm3
	movaps 128(%rsp), %xmm4
	movaps 144(%rsp), %xmm5
	movaps 160(%rsp), %xmm6
	movaps 176(%rsp), %xmm7
	leave
	jmpq *%r11

#elif defined(__arm64__) || defined(__aarch64__)

.macro pd_gl sym, str
	.section __TEXT,__cstring,cstring_literals
Lname\@:
	.asciz "\str"
	.section __DATA,__data
	.p2align 3
Lslot\@:
	.quad 0
	.quad Lname\@
	.section __TEXT,__text,regular,pure_instructions
	.globl \sym
	.p2align 2
\sym:
	adrp x16, Lslot\@@PAGE
	add x16, x16, Lslot\@@PAGEOFF
	ldr x17, [x16]
	cbnz x17, Lgo\@
	b Lfirst
Lgo\@:
	br x17
.endm

	.section __TEXT,__text,regular,pure_instructions
	.p2align 2
Lfirst:
	stp x29, x30, [sp, #-16]!
	mov x29, sp
	sub sp, sp, #192
	stp x0, x1, [sp, #0]
	stp x2, x3, [sp, #16]
	stp x4, x5, [sp, #32]
	stp x6, x7, [sp, #48]
	stp q0, q1, [sp, #64]
	stp q2, q3, [sp, #96]
	stp q4, q5, [sp, #128]
	stp q6, q7, [sp, #160]
	mov x0, x16
	bl _pd_gl_resolve
	mov x17, x0
	ldp x0, x1, [sp, #0]
	ldp x2, x3, [sp, #16]
	ldp x4, x5, [sp, #32]
	ldp x6, x7, [sp, #48]
	ldp q0, q1, [sp, #64]
	ldp q2, q3, [sp, #96]
	ldp q4, q5, [sp, #128]
	ldp q6, q7, [sp, #160]
	mov sp, x29
	ldp x29, x30, [sp], #16
	br x17

#else
#error no GL forwarders for this processor
#endif

#define PD_GL(name) pd_gl _##name, name
#include "GLNames.inc"
