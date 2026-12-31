// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// the reference side, runs in qemu-aarch64: ref CLASS FIRST COUNT, records on stdout
#include "gen.h"
static long sys(long n, long a, long b, long c, long d, long e, long f)
{
	register long x8 __asm__("x8") = n, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c, x3 __asm__("x3") = d, x4 __asm__("x4") = e, x5 __asm__("x5") = f;
	__asm__ volatile("svc 0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory", "cc");
	return x0;
}
void *memset(void *p, int c, unsigned long n) { for (unsigned long i = 0; i < n; i++) ((volatile char *)p)[i] = c; return p; }
void *memcpy(void *p, const void *q, unsigned long n) { for (unsigned long i = 0; i < n; i++) ((volatile char *)p)[i] = ((const char *)q)[i]; return p; }
state in, out;
unsigned long saved[16];
volatile int hit;
extern char slot[], leave[], enter[];
__asm__(".text\n.globl enter\nenter:\n"
"adrp x9, saved\nadd x9, x9, :lo12:saved\nstp x19,x20,[x9]\nstp x21,x22,[x9,#16]\nstp x23,x24,[x9,#32]\nstp x25,x26,[x9,#48]\nstp x27,x28,[x9,#64]\nstp x29,x30,[x9,#80]\nmov x10, sp\nstr x10,[x9,#96]\n"
"adrp x30, in\nadd x30, x30, :lo12:in\n"
"ldr x0,[x30,#248]\nmov sp,x0\nldr x0,[x30,#768]\nmsr nzcv,x0\nmsr fpcr,xzr\n"
"add x1,x30,#256\nld1 {v0.2d-v3.2d},[x1],#64\nld1 {v4.2d-v7.2d},[x1],#64\nld1 {v8.2d-v11.2d},[x1],#64\nld1 {v12.2d-v15.2d},[x1],#64\nld1 {v16.2d-v19.2d},[x1],#64\nld1 {v20.2d-v23.2d},[x1],#64\nld1 {v24.2d-v27.2d},[x1],#64\nld1 {v28.2d-v31.2d},[x1],#64\n"
"ldp x0,x1,[x30]\nldp x2,x3,[x30,#16]\nldp x4,x5,[x30,#32]\nldp x6,x7,[x30,#48]\nldp x8,x9,[x30,#64]\nldp x10,x11,[x30,#80]\nldp x12,x13,[x30,#96]\nldp x14,x15,[x30,#112]\nldp x16,x17,[x30,#128]\nldp x18,x19,[x30,#144]\nldp x20,x21,[x30,#160]\nldp x22,x23,[x30,#176]\nldp x24,x25,[x30,#192]\nldp x26,x27,[x30,#208]\nldp x28,x29,[x30,#224]\nldr x30,[x30,#240]\n"
"b slot\n"
".globl leave\nleave:\nmsr tpidr_el0,x30\nadrp x30, out\nadd x30, x30, :lo12:out\n"
"stp x0,x1,[x30]\nstp x2,x3,[x30,#16]\nstp x4,x5,[x30,#32]\nstp x6,x7,[x30,#48]\nstp x8,x9,[x30,#64]\nstp x10,x11,[x30,#80]\nstp x12,x13,[x30,#96]\nstp x14,x15,[x30,#112]\nstp x16,x17,[x30,#128]\nstp x18,x19,[x30,#144]\nstp x20,x21,[x30,#160]\nstp x22,x23,[x30,#176]\nstp x24,x25,[x30,#192]\nstp x26,x27,[x30,#208]\nstp x28,x29,[x30,#224]\nmrs x0,tpidr_el0\nstr x0,[x30,#240]\nmov x0,sp\nstr x0,[x30,#248]\nmrs x0,nzcv\nstr x0,[x30,#768]\n"
"add x1,x30,#256\nst1 {v0.2d-v3.2d},[x1],#64\nst1 {v4.2d-v7.2d},[x1],#64\nst1 {v8.2d-v11.2d},[x1],#64\nst1 {v12.2d-v15.2d},[x1],#64\nst1 {v16.2d-v19.2d},[x1],#64\nst1 {v20.2d-v23.2d},[x1],#64\nst1 {v24.2d-v27.2d},[x1],#64\nst1 {v28.2d-v31.2d},[x1],#64\n"
"adrp x9, saved\nadd x9, x9, :lo12:saved\nldp x19,x20,[x9]\nldp x21,x22,[x9,#16]\nldp x23,x24,[x9,#32]\nldp x25,x26,[x9,#48]\nldp x27,x28,[x9,#64]\nldp x29,x30,[x9,#80]\nldr x10,[x9,#96]\nmov sp,x10\nret\n"
".globl rest\nrest:\nmov x8,#139\nsvc #0\n"
".section slots,\"awx\",@progbits\n.p2align 12\nslot:\nnop\nb leave\n.space 4088\n"
".text\n.globl _start\n_start:\nmov x0, sp\nbl main\n");
static void handler(int sig, void *info, char *uc)
{
	hit = sig == 4 ? 1 : 2;
	*(unsigned long *)(uc + 176 + 8 + 256) = (unsigned long)leave;   // ucontext: 168 bytes, aligned to 16, then fault address and x0-x30, sp, pc
}
extern char rest[];
static char alt[65536];
static record buf[64];
static long num(const char *s) { long v = 0; while (*s) v = v * 10 + *s++ - '0'; return v; }
int main(long *sp)
{
	char **argv = (char **)(sp + 1);
	long cls = num(argv[1]), first = num(argv[2]), count = num(argv[3]);
	struct { void *sp; int fl; unsigned long sz; } ss = { alt, 0, sizeof alt };
	struct { void *h; unsigned long fl; void *r; unsigned long mask; } sa = { handler, 0x4 | 0x08000000 | 0x40000000 | 0x04000000, rest, 0 };
	sys(132, (long)&ss, 0, 0, 0, 0, 0);
	sys(134, 4, (long)&sa, 0, 8, 0, 0); sys(134, 11, (long)&sa, 0, 8, 0, 0); sys(134, 7, (long)&sa, 0, 8, 0, 0); sys(134, 5, (long)&sa, 0, 8, 0, 0);
	uint8_t *m = (uint8_t *)sys(222, BUF, BUFLEN, 3, 0x32, -1, 0);
	for (long i = 0, k = 0; i < count; i++) {
		record *r = &buf[k];
		uint32_t w = gen(cls, first + i, &in);
		if (cls == 2) fill(m);
		*(volatile uint32_t *)slot = w;
		__asm__ volatile("dc cvau, %0\ndsb ish\nic ivau, %0\ndsb ish\nisb" : : "r"(slot) : "memory");
		hit = 0;
		((void (*)(void))enter)();
		r->insn = w; r->kind = hit; r->s = out; r->mem = cls == 2 ? sum(m) : 0;
		if (++k == 64 || i == count - 1) {
			char *p = (char *)buf; long left = k * sizeof *r;
			while (left > 0) { long n = sys(64, 1, (long)p, left, 0, 0, 0); if (n <= 0) sys(94, 1, 0, 0, 0, 0, 0); p += n; left -= n; }
			k = 0;
		}
	}
	sys(94, 0, 0, 0, 0, 0, 0);
	return 0;
}
