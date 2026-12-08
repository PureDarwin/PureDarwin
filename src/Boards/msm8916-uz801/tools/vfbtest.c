// SPDX-License-Identifier: MIT
// vfbtest: draws into PDVirtualFramebuffer's flip pair through the presenter, as neuswc does
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include <IOKit/IOKitLib.h>
#include <mach/mach.h>

int
main(int argc, char **argv)
{
	int frames = argc > 1 ? atoi(argv[1]) : 300;
	io_connect_t conn;
	mach_vm_address_t map[2];
	mach_vm_size_t len[2];
	uint64_t info[4];
	uint32_t count = 4;

	setvbuf(stdout, NULL, _IOLBF, 0);
	io_service_t service = IOServiceGetMatchingService(kIOMasterPortDefault,
	    IOServiceMatching("PDVirtualFramebuffer"));
	if (service == IO_OBJECT_NULL || IOServiceOpen(service, mach_task_self(), 'pdpf', &conn) != KERN_SUCCESS ||
	    IOConnectCallScalarMethod(conn, 0, NULL, 0, info, &count) != KERN_SUCCESS) {
		fprintf(stderr, "vfbtest: no presenter\n");
		return 1;
	}
	for (int i = 0; i < 2; i++)
		if (IOConnectMapMemory64(conn, i, mach_task_self(), &map[i], &len[i], kIOMapAnywhere) != KERN_SUCCESS)
			return 1;
	uint32_t w = (uint32_t)info[0], h = (uint32_t)info[1], pitch = (uint32_t)info[2];
	printf("vfbtest: %ux%u pitch %u, %llu buffers\n", w, h, pitch, (unsigned long long)info[3]);
	struct timeval t0, t1;
	gettimeofday(&t0, NULL);
	for (int f = 0; f < frames; f++) {
		int back = f & 1;
		uint8_t *base = (uint8_t *)(uintptr_t)map[back];
		// a grey desktop with a box crossing it
		for (uint32_t y = 0; y < h; y++) {
			uint32_t *row = (uint32_t *)(base + (size_t)y * pitch);
			for (uint32_t x = 0; x < w; x++)
				row[x] = 0x404858;
		}
		uint32_t bx = (uint32_t)(f * 6) % (w - 80), by = h / 2 - 40;
		for (uint32_t y = by; y < by + 80; y++) {
			uint32_t *row = (uint32_t *)(base + (size_t)y * pitch);
			for (uint32_t x = bx; x < bx + 80; x++)
				row[x] = 0xffa020;
		}
		uint64_t in = (uint64_t)back, out[2];
		uint32_t n = 2;
		if (IOConnectCallScalarMethod(conn, 1, &in, 1, out, &n) != KERN_SUCCESS)
			return 1;
	}
	gettimeofday(&t1, NULL);
	printf("vfbtest: %.1f flips/s\n", frames / ((t1.tv_sec - t0.tv_sec) + (t1.tv_usec - t0.tv_usec) / 1e6));
	return 0;
}
