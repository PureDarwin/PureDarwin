/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
// absolute address of an import, same problem
	.text
	.globl _baz
	.p2align 2
_baz:
	lui t1, %hi(_foo_counter)
	sw zero, %lo(_foo_counter)(t1)
	ret
