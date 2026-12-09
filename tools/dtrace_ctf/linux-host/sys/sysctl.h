// sysctl.h - the few sysctls the CTF tools ask, answered from the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <string.h>
#include <unistd.h>
#define CTL_KERN 1
#define CTL_HW 6
#define KERN_OSTYPE 1
#define KERN_OSRELEASE 2
#define HW_NCPU 3
static inline int sysctl(int *mib, unsigned n, void *buf, size_t *len, void *nb, size_t nl)
{
	(void)n; (void)nb; (void)nl;
	if (mib[0] == CTL_HW && mib[1] == HW_NCPU) {
		*(int *)buf = (int)sysconf(_SC_NPROCESSORS_ONLN);
		return 0;
	}
	strncpy(buf, mib[1] == KERN_OSTYPE ? "Linux" : "0", *len);
	return 0;
}
