/*
 * Copyright (c) 2000-2024 Apple Inc. All rights reserved.
 */
/*
 *	Copyright (C) 1990,  NeXT, Inc.
 *
 *	File:	next/kern_machdep.c
 *	Author:	John Seamons
 *
 *	Machine-specific kernel routines.
 */

#include        <sys/types.h>
#include        <mach/machine.h>
#include        <kern/cpu_number.h>
#include        <libkern/libkern.h>
#include        <machine/exec.h>

int ml_grade_binary(cpu_type_t, cpu_subtype_t, cpu_subtype_t, bool);

// Routine: ml_grade_binary(), relative preference for exectypes and execsubtypes in fat files.
// The higher the grade, the higher the preference. A grade of 0 means not acceptable.
int
ml_grade_binary(cpu_type_t exectype, cpu_subtype_t execsubtype, cpu_subtype_t execfeatures __unused, bool allow_simulator_binary __unused)
{
	// only rv64 processes exist, and there is a single subtype so far
	switch (exectype) {
	case CPU_TYPE_RISCV64:
		switch (execsubtype) {
		case CPU_SUBTYPE_RISCV_ALL:
			return 10;
		}
		break;
	}

	return 0;
}

/*
 * PD riscv64 bring-up: when PID 1 dies before it can log anything, print its registers and the
 * code addresses on its stack, each with the Mach-O image it lands in, so the crash can be traced.
 */
#include <kern/thread.h>
#include <riscv/thread.h>
#include <mach/machine/thread_status.h>
#include <mach-o/loader.h>
#include <sys/systm.h>

static uint64_t
pd_rv_image_of(uint64_t addr, char *name, size_t namelen)
{
	uint64_t page = addr & ~0xfffULL;
	uint32_t magic;

	name[0] = 0;
	for (int i = 0; i < 16384; i++, page -= 0x1000) {
		if (copyin((user_addr_t)page, &magic, sizeof(magic)) != 0 || magic != MH_MAGIC_64) {
			continue;
		}
		struct mach_header_64 mh;
		if (copyin((user_addr_t)page, &mh, sizeof(mh)) != 0) {
			return 0;
		}
		uint64_t off = page + sizeof(mh);
		for (uint32_t c = 0; c < mh.ncmds && c < 128; c++) {
			struct load_command lc;
			if (copyin((user_addr_t)off, &lc, sizeof(lc)) != 0 || lc.cmdsize == 0) {
				break;
			}
			if (lc.cmd == LC_ID_DYLIB || lc.cmd == LC_ID_DYLINKER) {
				struct dylib_command dc;
				if (copyin((user_addr_t)off, &dc, sizeof(dc)) == 0) {
					size_t done = 0;
					(void)copyinstr((user_addr_t)(off + dc.dylib.name.offset), name, namelen, &done);
				}
				break;
			}
			off += lc.cmdsize;
		}
		if (name[0] == 0) {
			strlcpy(name, mh.filetype == MH_EXECUTE ? "(executable)" : "?", namelen);
		}
		return page;
	}
	return 0;
}

void pd_riscv_dump_initproc_stack(void);

void
pd_riscv_dump_initproc_stack(void)
{
	riscv_saved_state_t *ss = find_user_regs(current_thread());
	char name[96];
	uint64_t base;

	if (ss == NULL) {
		return;
	}
	uint64_t sp = ss->x[2];
	printf("initproc: pc 0x%llx ra 0x%llx sp 0x%llx s0 0x%llx scause 0x%llx stval 0x%llx\n",
	    ss->pc, ss->x[1], sp, ss->x[8], ss->scause, ss->stval);
	base = pd_rv_image_of(ss->pc, name, sizeof(name));
	printf("initproc: pc in %s at 0x%llx+0x%llx\n", name, base, ss->pc - base);
	base = pd_rv_image_of(ss->x[1], name, sizeof(name));
	printf("initproc: ra in %s at 0x%llx+0x%llx\n", name, base, ss->x[1] - base);

	// a recursion fills the stack from sp upward, so the words nearest sp show the cycle
	int shown = 0;
	// an overflow leaves sp in the guard page, so an unreadable page is skipped, not the end
	for (uint64_t a = sp; a < sp + 0x10000 && shown < 48; a += 8) {
		uint64_t w;
		if (copyin((user_addr_t)a, &w, sizeof(w)) != 0) {
			a |= 0xfff;
			a -= 7;
			continue;
		}
		if (w < 0x100000000ULL || w >= 0x800000000ULL) {
			continue;
		}
		base = pd_rv_image_of(w, name, sizeof(name));
		if (base == 0) {
			continue;
		}
		printf("initproc: sp+0x%llx 0x%llx %s+0x%llx\n", a - sp, w, name, w - base);
		shown++;
	}
}

