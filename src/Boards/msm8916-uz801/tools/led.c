// led.c - sets the uz801 stick's status led: led red|green|blue|yellow|cyan|magenta|white|off|0-7
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <IOKit/IOKitLib.h>
#include <CoreFoundation/CoreFoundation.h>

static const char *names[] = { "off", "red", "green", "yellow", "blue", "magenta", "cyan", "white" };

int
main(int argc, char **argv)
{
	io_service_t s = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("PDUZ801LED"));
	int v = -1;

	if (s == IO_OBJECT_NULL) {
		fprintf(stderr, "led: no PDUZ801LED driver\n");
		return 1;
	}
	// no argument prints the colour now
	if (argc < 2) {
		CFNumberRef n = IORegistryEntryCreateCFProperty(s, CFSTR("led"), kCFAllocatorDefault, 0);
		int cur = 0;
		if (n != NULL) {
			CFNumberGetValue(n, kCFNumberIntType, &cur);
			CFRelease(n);
		}
		printf("%s\n", names[cur & 7]);
		return 0;
	}
	for (int i = 0; i < 8; i++)
		if (strcmp(argv[1], names[i]) == 0)
			v = i;
	if (v < 0 && argv[1][0] >= '0' && argv[1][0] <= '7' && argv[1][1] == 0)
		v = argv[1][0] - '0';
	if (v < 0) {
		fprintf(stderr, "usage: led red|green|blue|yellow|cyan|magenta|white|off|0-7\n");
		return 1;
	}
	CFNumberRef n = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &v);
	kern_return_t kr = IORegistryEntrySetCFProperty(s, CFSTR("led"), n);
	CFRelease(n);
	if (kr != KERN_SUCCESS) {
		fprintf(stderr, "led: driver refused (0x%x)\n", kr);
		return 1;
	}
	return 0;
}
