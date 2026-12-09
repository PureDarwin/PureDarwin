/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
// through the got, the one way an import can be addressed
	.text
	.globl _qux
	.p2align 2
_qux:
	lga t1, _foo_counter
	sw zero, 0(t1)
	ret
