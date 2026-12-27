/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
/* a 32-bit program without libc: a thread pointer in %gs, registers kept over a system call, write and exit */
.global _start
.text
_start:
    /* set_thread_area: any entry, base at block, limit in pages, 32-bit */
    mov $243, %eax
    mov $entry, %ebx
    int $0x80
    test %eax, %eax
    jnz bad
    mov entry, %eax
    lea 3(,%eax,8), %eax
    mov %ax, %gs
    cmpl $0x12345678, %gs:4
    jne bad

    /* getpid leaves everything but %eax alone */
    mov $20, %eax
    mov $0x11111111, %ecx
    mov $0x22222222, %edx
    mov $0x33333333, %ebp
    int $0x80
    test %eax, %eax
    jle bad
    cmp $0x11111111, %ecx
    jne bad
    cmp $0x22222222, %edx
    jne bad
    cmp $0x33333333, %ebp
    jne bad
    cmpl $0x12345678, %gs:4
    jne bad

    mov $4, %eax
    mov $1, %ebx
    mov $message, %ecx
    mov $message_end-message, %edx
    int $0x80
    xor %ebx, %ebx
    jmp out
bad:
    mov $1, %ebx
out:
    mov $1, %eax
    int $0x80

.data
entry:
    .long -1, block, 0xfffff, 0x51
block:
    .long 0, 0x12345678
.section .rodata
message:
    .ascii "hello from 32-bit Linux ELF on XNU\n"
message_end:
