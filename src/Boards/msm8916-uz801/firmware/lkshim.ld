/* lkshim.ld - links the shim where sbl1 loads the hyp image */
/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
ENTRY(_start)
SECTIONS
{
	. = 0x86400000;
	.text : { *(.text.entry) *(.text*) *(.rodata*) }
	.bss (NOLOAD) : ALIGN(16) { *(.bss*) }
}
