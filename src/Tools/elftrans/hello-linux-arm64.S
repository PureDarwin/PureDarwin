// hello-linux-arm64.S - freestanding AArch64 Linux write + exit_group
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
.text
.globl _start
_start:
    mov x0, #1
    adr x1, msg
    mov x2, #18
    mov x8, #64
    svc #0
    mov x0, #0
    mov x8, #94
    svc #0
msg:
    .ascii "hello from arm64!\n"
