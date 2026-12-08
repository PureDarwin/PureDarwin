// JSStringRefCF.h - conversion between script strings and CFString
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef JSSTRINGREFCF_H
#define JSSTRINGREFCF_H

#include "JSBase.h"
#include <CoreFoundation/CoreFoundation.h>

#ifdef __cplusplus
extern "C" {
#endif

JS_EXPORT JSStringRef JSStringCreateWithCFString(CFStringRef string);
JS_EXPORT CFStringRef JSStringCopyCFString(CFAllocatorRef alloc, JSStringRef string) CF_RETURNS_RETAINED;

#ifdef __cplusplus
}
#endif

#endif
