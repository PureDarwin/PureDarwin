#!/bin/sh
# Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
# usage: gl-stand-in.sh stub.tbd > out.s
# AppKit links libGL. Until OpenGL calls go to the native driver, a translated program gets a library
# that exports the same names, says once that nothing is drawn, and returns 0.
set -e
names=$(tr -s " ,[]'\"" '\n' < "$1" | grep -E '^_[A-Za-z0-9_]+$' | sort -u)
[ -n "$names" ]
said="PDPolyglot: OpenGL is not available to translated programs yet"
echo '.text'
echo '.p2align 2'
for n in $names; do
  echo ".globl $n"
  echo "$n:"
done
cat <<S
  adrp x9, said@PAGE
  ldr w10, [x9, said@PAGEOFF]
  cbnz w10, 1f
  mov w10, #1
  str w10, [x9, said@PAGEOFF]
  stp x29, x30, [sp, #-16]!
  mov x29, sp
  mov w0, #2
  adrp x1, text@PAGE
  add x1, x1, text@PAGEOFF
  mov x2, #$((${#said} + 1))
  bl _write
  ldp x29, x30, [sp], #16
1:
  mov x0, #0
  ret
.cstring
text: .asciz "$said\\n"
.data
.p2align 2
said: .long 0
S
