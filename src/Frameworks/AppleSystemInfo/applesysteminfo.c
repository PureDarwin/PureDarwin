// applesysteminfo.c - clean-room AppleSystemInfo host hardware queries over sysctl
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreFoundation/CoreFoundation.h>
#include <stdint.h>
#include <sys/sysctl.h>

uint64_t ASI_BusSpeedInHz(void)
{
	uint64_t v = 0;
	size_t len = sizeof(v);
	if (sysctlbyname("hw.busfrequency", &v, &len, NULL, 0) == 0 && v > 0)
		return v;
	return 100000000ULL;
}

uint64_t ASI_CPUSpeedInHz(void)
{
	uint64_t v = 0;
	size_t len = sizeof(v);
	if (sysctlbyname("hw.cpufrequency", &v, &len, NULL, 0) == 0 && v > 0)
		return v;
	return 3000000000ULL;
}

uint32_t ASI_NumberOfCPUs(void)
{
	uint32_t v = 0;
	size_t len = sizeof(v);
	if (sysctlbyname("hw.ncpu", &v, &len, NULL, 0) == 0 && v > 0)
		return v;
	return 4;
}

uint64_t ASI_PhysicalMemorySize(void)
{
	uint64_t v = 0;
	size_t len = sizeof(v);
	if (sysctlbyname("hw.memsize", &v, &len, NULL, 0) == 0 && v > 0)
		return v;
	return 8ULL * 1024 * 1024 * 1024;
}

CFStringRef ASI_CopyComputerModelName(int includeYear)
{
	(void)includeYear;
	char buf[128] = {0};
	size_t len = sizeof(buf) - 1;
	if (sysctlbyname("hw.model", buf, &len, NULL, 0) == 0 && buf[0])
		return CFStringCreateWithCString(kCFAllocatorDefault, buf, kCFStringEncodingUTF8);
	return CFRetain(CFSTR("PureDarwin Mac"));
}

CFStringRef ASI_CopyCurrentCPUDescription(void)
{
	char buf[128] = {0};
	size_t len = sizeof(buf) - 1;
	if (sysctlbyname("machdep.cpu.brand_string", buf, &len, NULL, 0) == 0 && buf[0])
		return CFStringCreateWithCString(kCFAllocatorDefault, buf, kCFStringEncodingUTF8);
	return CFRetain(CFSTR("x86_64 CPU"));
}

CFStringRef ASI_GetCurrentCPUDescriptionWithFormat(int format)
{
	(void)format;
	return CFSTR("x86_64 CPU");
}
