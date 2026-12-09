/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
	.text
	.globl __dyld_start
	.p2align 2
__dyld_start:
	call __dyld_start_c
1:	j 1b
