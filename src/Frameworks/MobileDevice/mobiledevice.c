// mobiledevice.c - clean-room MobileDevice stubs (no USB iOS devices attached)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>

static CFStringRef mkstr(const char *s)
{
	return CFStringCreateWithCString(kCFAllocatorDefault, s, kCFStringEncodingUTF8);
}

int AMDeviceNotificationSubscribe(void *callback, uint32_t unused0, uint32_t unused1, void *cookie, void **subscription)
{
	(void)callback;
	(void)unused0;
	(void)unused1;
	(void)cookie;
	if (subscription)
		*subscription = NULL;
	return -1;
}

int AMDeviceNotificationSubscribeWithOptions(void *callback, uint32_t unused0, uint32_t unused1, void *cookie, void **subscription, CFDictionaryRef options)
{
	(void)options;
	return AMDeviceNotificationSubscribe(callback, unused0, unused1, cookie, subscription);
}

int AMDeviceNotificationUnsubscribe(void *subscription)
{
	(void)subscription;
	return 0;
}

CFArrayRef AMDCopyArrayOfDevicesMatchingQuery(void *a, void *b, void *c)
{
	(void)a;
	(void)b;
	(void)c;
	return CFArrayCreate(kCFAllocatorDefault, NULL, 0, &kCFTypeArrayCallBacks);
}

CFStringRef AMDGetBundleVersion(void)
{
	return mkstr("1.0");
}

CFStringRef AMDCopySystemBonjourUniqueID(void)
{
	return mkstr("00000000-0000-0000-0000-000000000001");
}

const char *AMDErrorString(int err)
{
	(void)err;
	return "kAMDUndefinedError";
}

CFStringRef AMDCopyErrorText(int err)
{
	(void)err;
	return mkstr("kAMDUndefinedError");
}

int AMSInitialize(CFStringRef path)
{
	(void)path;
	return 0;
}

int AMSCleanup(void)
{
	return 0;
}
