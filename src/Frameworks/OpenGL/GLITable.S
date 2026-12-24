// GLITable.S - the entries of the function table a CGL context starts with, see GLITable.c
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "GLITable.h"

#if defined(__x86_64__)

	.section __TEXT,__text,regular,pure_instructions
	.private_extern _pd_gli_stubs
	.p2align 4
_pd_gli_stubs:
	.set index, 0
	.rept PD_GLI_SLOTS
	.p2align 4
	pushq $index
	jmp Lcall
	.set index, index + 1
	.endr

// an entry gets the context's first field before the function's own arguments, which move up by one place here
	.p2align 4
Lcall:
	pushq %rbp
	movq %rsp, %rbp
	subq $200, %rsp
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
	movq 8(%rbp), %rdi
	movq %rsp, %rsi
	leaq 24(%rbp), %rdx
	callq _pd_gli_find
	testq %rax, %rax
	je Lnone
	movq %rax, %r11
	movq 8(%rsp), %rdi
	movq 16(%rsp), %rsi
	movq 24(%rsp), %rdx
	movq 32(%rsp), %rcx
	movq 40(%rsp), %r8
	movq 24(%rbp), %r9
	movaps 64(%rsp), %xmm0
	movaps 80(%rsp), %xmm1
	movaps 96(%rsp), %xmm2
	movaps 112(%rsp), %xmm3
	movaps 128(%rsp), %xmm4
	movaps 144(%rsp), %xmm5
	movaps 160(%rsp), %xmm6
	movaps 176(%rsp), %xmm7
	pushq 88(%rbp)
	pushq 80(%rbp)
	pushq 72(%rbp)
	pushq 64(%rbp)
	pushq 56(%rbp)
	pushq 48(%rbp)
	pushq 40(%rbp)
	pushq 32(%rbp)
	callq *%r11
Lnone:
	leave
	leaq 8(%rsp), %rsp
	retq

#endif

	.subsections_via_symbols
