/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */

/* setgroupent is not in PureDarwin libc yet, pax only uses it to keep the group file open */
#include <grp.h>

int
setgroupent(int stayopen)
{
	(void)stayopen;
	setgrent();
	return 1;
}
