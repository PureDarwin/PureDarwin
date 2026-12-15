/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */

/* setbuffer is a BSD extension PureDarwin libc does not export yet, ed only sizes its stdin buffer with it */
#include <stdio.h>

void
pd_setbuffer(FILE *f, char *buf, int size)
{
	setvbuf(f, buf, buf != NULL ? _IOFBF : _IONBF, (size_t)size);
}
