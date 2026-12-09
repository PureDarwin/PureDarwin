// hello-sud-macho.c - the Mach-O half of hello-sud
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
long probe(void)
{
    long gs8, ret;
    __asm__ volatile("movq %%gs:8, %0" : "=r"(gs8));
    __asm__ volatile("syscall" : "=a"(ret) : "a"(0x2000014L) : "rcx", "r11", "memory");
    return ret * 1000 + gs8;
}
