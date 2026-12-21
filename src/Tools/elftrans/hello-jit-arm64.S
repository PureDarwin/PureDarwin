// hello-jit-arm64.S - unconverted svc #0 in JIT memory (tests EXC_SYSCALL on arm64)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
.text
.globl _start
_start:
    // mmap(NULL, 16384, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANON, -1, 0)
    mov x0, #0
    mov x1, #16384
    mov x2, #3
    mov x3, #0x22
    mov x4, #-1
    mov x5, #0
    mov x8, #222
    svc #0
    mov x19, x0
    // emit: svc #0 (0xd4000001); ret (0xd65f03c0)
    movz w1, #0x0001
    movk w1, #0xd400, lsl #16
    str w1, [x19, #0]
    movz w1, #0x03c0
    movk w1, #0xd65f, lsl #16
    str w1, [x19, #4]
    dc cvau, x19
    dsb ish
    ic ivau, x19
    dsb ish
    isb
    // mprotect(x19, 16384, PROT_READ|PROT_EXEC)
    mov x0, x19
    mov x1, #16384
    mov x2, #5
    mov x8, #226
    svc #0
    // call JIT svc #0: write(1, msg, 16)
    mov x0, #1
    adr x1, msg
    mov x2, #16
    mov x8, #64
    blr x19
    mov x0, #0
    mov x8, #94
    svc #0
msg:
    .ascii "hello from jit!\n"
