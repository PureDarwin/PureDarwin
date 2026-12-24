// OpenItems.h - between LaunchServices and AppKit: files and addresses for an app to open, see OpenItems.c
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_OPEN_ITEMS_H
#define PD_OPEN_ITEMS_H

#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/LaunchServices.h>
#include <sys/types.h>

// items are strings, a path or an address. Asked in advance each is only "/" or a scheme with its colon
typedef Boolean (*_LSTakesItems)(CFArrayRef items);
typedef void (*_LSOpenItems)(CFArrayRef items);

// an address of an app's own scheme, which only that app is to see
CF_EXPORT Boolean _LSItemIsPrivate(CFURLRef url);
// noErr when the app has the items, errAEEventNotHandled when it does not take them, procNotFound when it has no port or
// quits. errAETimeout is for a private address and an app that hangs: it was not opened yet and may never be
CF_EXPORT OSStatus _LSGiveItems(pid_t pid, CFArrayRef urls);
CF_EXPORT void _LSListenForItems(_LSTakesItems takes, _LSOpenItems open, CFStringRef otherMode);
CF_EXPORT int _LSOpenItemsPipe(CFArrayRef urls);
CF_EXPORT const char *_LSItemsPipeVariable(void);
// what the app was started with, once
CF_EXPORT CFArrayRef _LSCopyLaunchItems(void);

#endif
