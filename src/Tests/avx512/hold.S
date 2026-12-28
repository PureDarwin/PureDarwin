// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Load every vector register, stay in user code with them live, store them again. No C code runs in between, so
// whatever differs afterwards was changed by the kernel or by a signal handler's return.
// struct hold in avx512test.c gives the offsets.
#define IN 0
#define OUT 8
#define FLAG 16
#define SPINS 24
#define NR 32
#define A1 40
#define A2 48
#define A3 56
#define TOUCH 64
#define PAGES 72
#define RET 80
#define RET2 88
#define FAILED 96
#define READY 104
#define KREGS 2048
#define MXCSR 2112

.macro EACH16 op
	\op 0
	\op 1
	\op 2
	\op 3
	\op 4
	\op 5
	\op 6
	\op 7
	\op 8
	\op 9
	\op 10
	\op 11
	\op 12
	\op 13
	\op 14
	\op 15
.endm
.macro EACH32 op
	EACH16 \op
	\op 16
	\op 17
	\op 18
	\op 19
	\op 20
	\op 21
	\op 22
	\op 23
	\op 24
	\op 25
	\op 26
	\op 27
	\op 28
	\op 29
	\op 30
	\op 31
.endm
.macro EACH8 op
	\op 0
	\op 1
	\op 2
	\op 3
	\op 4
	\op 5
	\op 6
	\op 7
.endm
.macro LDZ n
	vmovdqu64 (\n*64)(%rax), %zmm\n
.endm
.macro STZ n
	vmovdqu64 %zmm\n, (\n*64)(%rdi)
.endm
.macro LDK n
	kmovq (KREGS+\n*8)(%rax), %k\n
.endm
.macro STK n
	kmovq %k\n, (KREGS+\n*8)(%rdi)
.endm
.macro LDY n
	vmovdqu (\n*64)(%rax), %ymm\n
.endm
.macro STY n
	vmovdqu %ymm\n, (\n*64)(%rdi)
.endm

// a macro without named parameters would take the immediates for positional ones
.macro MIDDLE page
	movq	READY(%rbx), %rcx
	testq	%rcx, %rcx
	jz	9f
	movl	$1, (%rcx)
9:	movq	TOUCH(%rbx), %rdx
	movq	PAGES(%rbx), %rcx
	testq	%rcx, %rcx
	jz	2f
1:	incq	(%rdx)
	addq	$\page, %rdx
	decq	%rcx
	jnz	1b
2:	movq	SPINS(%rbx), %rcx
3:	pause
	subq	$1, %rcx
	jg	3b
	movq	NR(%rbx), %rax
	testq	%rax, %rax
	jz	4f
	movq	A1(%rbx), %rdi
	movq	A2(%rbx), %rsi
	movq	A3(%rbx), %rdx
	syscall
	movq	%rax, RET(%rbx)
	movq	%rdx, RET2(%rbx)
	setc	%al
	movzbl	%al, %eax
	movq	%rax, FAILED(%rbx)
4:	movq	FLAG(%rbx), %rdx
	testq	%rdx, %rdx
	jz	6f
5:	pause
	cmpl	$0, (%rdx)
	je	5b
6:	movq	SPINS(%rbx), %rcx
7:	pause
	subq	$1, %rcx
	jg	7b
.endm

	.text
	.globl	_hold512
	.p2align 4
_hold512:
	pushq	%rbx
	subq	$16, %rsp
	movq	%rdi, %rbx
	movq	IN(%rbx), %rax
	EACH32 LDZ
	EACH8 LDK
	ldmxcsr	MXCSR(%rax)
	MIDDLE 4096
	movq	OUT(%rbx), %rdi
	EACH32 STZ
	EACH8 STK
	stmxcsr	MXCSR(%rdi)
	jmp	Ldone

	.globl	_hold256
	.p2align 4
_hold256:
	pushq	%rbx
	subq	$16, %rsp
	movq	%rdi, %rbx
	movq	IN(%rbx), %rax
	EACH16 LDY
	ldmxcsr	MXCSR(%rax)
	MIDDLE 4096
	movq	OUT(%rbx), %rdi
	EACH16 STY
	stmxcsr	MXCSR(%rdi)
Ldone:
	vzeroupper
	movl	$0x1f80, (%rsp)
	ldmxcsr	(%rsp)
	addq	$16, %rsp
	popq	%rbx
	ret

// what the registers hold right now, nothing loaded first
	.globl	_store512
	.p2align 4
_store512:
	EACH32 STZ
	EACH8 STK
	stmxcsr	MXCSR(%rdi)
	ret

	.globl	_load512
	.p2align 4
_load512:
	movq	%rdi, %rax
	EACH32 LDZ
	EACH8 LDK
	ret
