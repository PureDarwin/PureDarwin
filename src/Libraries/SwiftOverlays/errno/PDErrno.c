// PDErrno.c - the Darwin errno calls apps built against macOS 15 bind from libswift_errno, PD's live in libswiftDarwin
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <dlfcn.h>
#include <errno.h>
#include <stddef.h>

// Darwin.errno's getter: the C errno, returned as Swift returns an Int32
int pd_errno_get(void) __asm__("_$s6Darwin5errnos5Int32Vvg");
int pd_errno_get(void)
{
	return errno;
}

// POSIXErrorCode(rawValue:) keeps Darwin's own code and enum layout: the export jumps to libswiftDarwin's, found at load
void *pd_posix_init;

__attribute__((constructor)) static void pd_errno_bind(void)
{
	void *darwin = dlopen("/usr/lib/swift/libswiftDarwin.dylib", RTLD_LAZY | RTLD_NOLOAD);
	if (darwin == NULL)
		darwin = dlopen("/usr/lib/swift/libswiftDarwin.dylib", RTLD_LAZY);
	pd_posix_init = darwin ? dlsym(darwin, "$s6Darwin14POSIXErrorCodeO8rawValueACSgs5Int32V_tcfC") : NULL;
}

#if defined(__x86_64__)
__asm__(".globl _$s6Darwin14POSIXErrorCodeO8rawValueACSgs5Int32V_tcfC\n"
	"_$s6Darwin14POSIXErrorCodeO8rawValueACSgs5Int32V_tcfC:\n"
	"\tjmpq *_pd_posix_init(%rip)\n");
#elif defined(__arm64__)
__asm__(".globl _$s6Darwin14POSIXErrorCodeO8rawValueACSgs5Int32V_tcfC\n"
	".p2align 2\n"
	"_$s6Darwin14POSIXErrorCodeO8rawValueACSgs5Int32V_tcfC:\n"
	"\tadrp x16, _pd_posix_init@PAGE\n"
	"\tldr x16, [x16, _pd_posix_init@PAGEOFF]\n"
	"\tbr x16\n");
#endif
