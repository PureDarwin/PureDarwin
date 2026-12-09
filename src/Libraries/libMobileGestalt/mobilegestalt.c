// mobilegestalt.c - clean-room MGCopyAnswer for macOS host queries
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreFoundation/CoreFoundation.h>
#include <sys/sysctl.h>

CFTypeRef MGCopyAnswer(CFStringRef question, CFDictionaryRef options)
{
	(void)options;
	if (!question)
		return NULL;
	if (CFEqual(question, CFSTR("DeviceClass")))
		return CFRetain(CFSTR("Mac"));
	if (CFEqual(question, CFSTR("ProductName")))
		return CFRetain(CFSTR("macOS"));
	if (CFEqual(question, CFSTR("ProductVersion")))
		return CFRetain(CFSTR("26.5"));
	if (CFEqual(question, CFSTR("BuildVersion")))
		return CFRetain(CFSTR("25F74"));
	if (CFEqual(question, CFSTR("CPUArchitecture"))) {
#if defined(__aarch64__)
		return CFRetain(CFSTR("arm64"));
#else
		return CFRetain(CFSTR("x86_64"));
#endif
	}
	if (CFEqual(question, CFSTR("UniqueDeviceID")))
		return CFRetain(CFSTR("00000000-0000-0000-0000-000000000001"));
	if (CFEqual(question, CFSTR("ProductType")) || CFEqual(question, CFSTR("HWModelStr"))) {
		char buf[128] = {0};
		size_t len = sizeof(buf) - 1;
		if (sysctlbyname("hw.model", buf, &len, NULL, 0) == 0 && buf[0])
			return CFStringCreateWithCString(kCFAllocatorDefault, buf, kCFStringEncodingUTF8);
		return CFRetain(CFSTR("Mac14,2"));
	}
	return NULL;
}
