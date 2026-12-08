// pd_dyld4_dyld_glue.c - what dyld itself links from libSystem archives that PureDarwin's lack
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// AMFI's dyld policy, answered by the amfi kext through its policy syscall
extern int __mac_syscall(const char *policy, int call, void *arg);

int
amfi_check_dyld_policy_self(uint64_t input_flags, uint64_t *output_flags)
{
	uint64_t args[2] = { input_flags, (uint64_t)(uintptr_t)output_flags };
	if (output_flags != NULL)
		*output_flags = 0;
	return __mac_syscall("AMFI", 90, args);
}

// dyld asks whether a syscall is sandboxed, PureDarwin's sandbox_check allows every operation
int
sandbox_check(int pid, const char *operation, unsigned int type, ...)
{
	(void)pid;
	(void)operation;
	(void)type;
	return 0;
}

// libc's printf extension tables allocate with calloc, dyld's malloc is the one it links
void *
calloc(size_t count, size_t size)
{
	size_t n;
	if (__builtin_mul_overflow(count, size, &n))
		return NULL;
	void *p = malloc(n);
	if (p != NULL)
		memset(p, 0, n);
	return p;
}

// dyld is built without exceptions, nothing in it unwinds. The C++ runtime archives
// still name the unwinder from their personality and demangler, these stop the process
// if that path is ever reached.
#define PD_NO_UNWIND(name) \
	void name(void) __attribute__((noreturn)); \
	void name(void) { abort(); }
PD_NO_UNWIND(_Unwind_GetIP)
PD_NO_UNWIND(_Unwind_GetLanguageSpecificData)
PD_NO_UNWIND(_Unwind_GetRegionStart)
PD_NO_UNWIND(_Unwind_Resume)
PD_NO_UNWIND(_Unwind_SetGR)
PD_NO_UNWIND(_Unwind_SetIP)
