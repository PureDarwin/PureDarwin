/* tzswitch.ld - bl31 at its link address, the switcher above it inside stock tz's region */
/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
ENTRY(_start)
SECTIONS
{
	.bl31 0x86500000 : { *(.bl31) }
	.text 0x86560000 : { *(.text.entry) *(.text*) }
}
