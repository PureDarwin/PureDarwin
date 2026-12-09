// _simple.h - libplatform's simple string and print calls, over stdio on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_SIMPLE_H
#define PD_HOST_SIMPLE_H
#include <stdarg.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef void *_SIMPLE_STRING;
_SIMPLE_STRING _simple_salloc(void);
int _simple_sresize(_SIMPLE_STRING b);
void _simple_sfree(_SIMPLE_STRING b);
const char *_simple_string(_SIMPLE_STRING b);
int _simple_sprintf(_SIMPLE_STRING b, const char *fmt, ...);
int _simple_vsprintf(_SIMPLE_STRING b, const char *fmt, va_list ap);
int _simple_sappend(_SIMPLE_STRING b, const char *str);
int _simple_vsnprintf(char *str, size_t size, const char *fmt, va_list ap);
int _simple_snprintf(char *str, size_t size, const char *fmt, ...);
void _simple_dprintf(int fd, const char *fmt, ...);
void _simple_vdprintf(int fd, const char *fmt, va_list ap);
const char *_simple_getenv(const char *envp[], const char *var);
#ifdef __cplusplus
}
#endif
#endif
