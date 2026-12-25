/*
 * Copyright (c) 2026 The PureDarwin Project
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
 *
 * x1e-regdump: read-only dump of clock controller and RSC words through /dev/mem.
 *
 * usage: sudo ./x1e-regdump PHYS LEN [PHYS LEN ...]
 *
 * PHYS and LEN are hex. The tool prints "address value" for each 32-bit word.
 * A word whose read aborts prints "bus error" and the dump goes on.
 * It uses 32-bit reads only. It refuses windows of the GPU, GMU, RSCC and SMMU,
 * because those need power checks that x1e-capture does. Linux must boot with
 * iomem=relaxed for windows that a driver owns.
 */

#include <fcntl.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <unistd.h>

#define GPU_LO 0x03d00000ull
#define GPU_HI 0x03d90000ull	/* gpucc starts here */
#define SMMU_LO 0x03da0000ull
#define SMMU_HI 0x03de0000ull

static sigjmp_buf abort_jmp;

static void
on_sigbus(int sig)
{
	(void)sig;
	siglongjmp(abort_jmp, 1);
}

static int
refused(uint64_t pa, uint64_t len)
{
	uint64_t end = pa + len;

	return (pa < GPU_HI && end > GPU_LO) || (pa < SMMU_HI && end > SMMU_LO);
}

static int
dump(int mem, uint64_t pa, uint64_t len)
{
	uint64_t base = pa & ~0xfffull;
	uint64_t span = (pa - base + len + 0xfff) & ~0xfffull;
	void *p;

	if (len == 0 || (pa & 3) || (len & 3)) {
		fprintf(stderr, "0x%llx: address and length must be word aligned\n",
		    (unsigned long long)pa);
		return 1;
	}
	if (refused(pa, len)) {
		fprintf(stderr, "0x%llx: refused, use x1e-capture for gpu windows\n",
		    (unsigned long long)pa);
		return 1;
	}
	p = mmap(NULL, span, PROT_READ, MAP_SHARED, mem, base);
	if (p == MAP_FAILED) {
		fprintf(stderr, "0x%llx: not mapped\n", (unsigned long long)pa);
		return 1;
	}
	volatile uint32_t *w = (volatile uint32_t *)((char *)p + (pa - base));
	for (uint64_t i = 0; i < len / 4; i++) {
		unsigned long long a = pa + 4 * i;

		if (sigsetjmp(abort_jmp, 1)) {
			printf("0x%08llx bus error\n", a);
			continue;
		}
		uint32_t v = w[i];
		printf("0x%08llx 0x%08x\n", a, v);
	}
	fflush(stdout);
	munmap(p, span);
	return 0;
}

int
main(int argc, char **argv)
{
	int mem, rc = 0;

	if (argc < 3 || (argc - 1) % 2) {
		fprintf(stderr, "usage: x1e-regdump PHYS LEN [PHYS LEN ...]\n");
		return 2;
	}
	signal(SIGBUS, on_sigbus);
	mem = open("/dev/mem", O_RDONLY | O_SYNC);
	if (mem < 0) {
		perror("/dev/mem");
		return 1;
	}
	for (int i = 1; i + 1 < argc; i += 2)
		rc |= dump(mem, strtoull(argv[i], NULL, 16), strtoull(argv[i + 1], NULL, 16));
	close(mem);
	return rc;
}
