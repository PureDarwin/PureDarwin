// pd_dyld4_glue.c - libplatform and libproc calls dyld-1335 expects and PureDarwin's predate
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <stdarg.h>
#include <string.h>
#include <_simple.h>

// vsnprintf over the _simple string builder, the length it returns is the whole formatted length
__attribute__((visibility("hidden"))) int
_simple_vsnprintf(char *str, size_t size, const char *fmt, va_list ap)
{
	_SIMPLE_STRING b = _simple_salloc();
	if (b == NULL) {
		if (size)
			str[0] = 0;
		return 0;
	}
	_simple_vsprintf(b, fmt, ap);
	const char *s = _simple_string(b);
	size_t len = strlen(s);
	if (size) {
		size_t n = len < size - 1 ? len : size - 1;
		memcpy(str, s, n);
		str[n] = 0;
	}
	_simple_sfree(b);
	return (int)len;
}

// libproc's setter for the image list address, xnu answers it in proc_info
#include <unistd.h>
#include <sys/proc_info_private.h>
extern int __proc_info(int callnum, int pid, int flavor, uint64_t arg, void *buffer, int buffersize);

__attribute__((visibility("hidden"))) int
proc_set_dyld_all_image_info(void *buffer, int buffersize)
{
	return __proc_info(PROC_INFO_CALL_SET_DYLD_IMAGES, getpid(), 0, 0, buffer, buffersize);
}
