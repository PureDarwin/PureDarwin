// JSStringRef.h - immutable UTF-16 strings
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef JSSTRINGREF_H
#define JSSTRINGREF_H

#include "JSBase.h"

#ifdef __cplusplus
extern "C" {
#endif

#if !defined(__cplusplus) || (__cplusplus < 201103L)
typedef unsigned short JSChar;
#else
typedef char16_t JSChar;
#endif

JS_EXPORT JSStringRef JSStringCreateWithCharacters(const JSChar *chars, size_t numChars);
JS_EXPORT JSStringRef JSStringCreateWithUTF8CString(const char *string);
JS_EXPORT JSStringRef JSStringRetain(JSStringRef string);
JS_EXPORT void JSStringRelease(JSStringRef string);
JS_EXPORT size_t JSStringGetLength(JSStringRef string);
JS_EXPORT const JSChar *JSStringGetCharactersPtr(JSStringRef string);
JS_EXPORT size_t JSStringGetMaximumUTF8CStringSize(JSStringRef string);
JS_EXPORT size_t JSStringGetUTF8CString(JSStringRef string, char *buffer, size_t bufferSize);
JS_EXPORT bool JSStringIsEqual(JSStringRef a, JSStringRef b);
JS_EXPORT bool JSStringIsEqualToUTF8CString(JSStringRef a, const char *b);

#ifdef __cplusplus
}
#endif

#endif
