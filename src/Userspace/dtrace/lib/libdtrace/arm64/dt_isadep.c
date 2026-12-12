/*
 * CDDL HEADER START
 *
 * The contents of this file are subject to the terms of the
 * Common Development and Distribution License (the "License").
 * You may not use this file except in compliance with the License.
 *
 * You can obtain a copy of the license at usr/src/OPENSOLARIS.LICENSE
 * or http://www.opensolaris.org/os/licensing.
 * See the License for the specific language governing permissions
 * and limitations under the License.
 *
 * When distributing Covered Code, include this CDDL HEADER in each
 * file and include the License file at usr/src/OPENSOLARIS.LICENSE.
 * If applicable, add the following below this CDDL HEADER, with the
 * fields enclosed by brackets "[]" replaced with your own identifying
 * information: Portions Copyright [yyyy] [name of copyright owner]
 *
 * CDDL HEADER END
 */

/*
 * Copyright 2006 Sun Microsystems, Inc.  All rights reserved.
 * Use is subject to license terms.
 */

/*
 * Portions Copyright 2026 The PureDarwin Project
 */

// dt_isadep.c - the pid provider's arm64 probe placement, following the i386 dt_isadep.c
//
// arm64 instructions are 4 bytes and 4 aligned, so every offset is found without a disassembler.
// clang puts jump tables in __TEXT,__const, never inline in the code, so there is no jump table pass.

#if defined(__arm64__)

#include <stdlib.h>
#include <errno.h>
#include <string.h>

#include <dt_impl.h>
#include <dt_pid.h>

#define DT_A64_INSTR_SIZE 4

// ret {xN}, retaa, retab
#define DT_A64_IS_RET(i)   (((i) & 0xfffffc1fu) == 0xd65f0000u)
#define DT_A64_IS_RETAB(i) ((i) == 0xd65f0bffu || (i) == 0xd65f0fffu)
// b imm26, a tail call when it leaves the function
// indirect tail calls (br xN, braa and friends) are not found, so returns through them are missed
#define DT_A64_IS_B(i)     (((i) & 0xfc000000u) == 0x14000000u)

// the instruction at text[off], the original one where the fasttrap provider already put its trap
static uint32_t
dt_a64_instr(dtrace_hdl_t *dtp, pid_t pid, const uint8_t *text, uint64_t pc, ulong_t off)
{
	uint32_t instr;
	memcpy(&instr, &text[off], sizeof (instr));

	if (instr == FASTTRAP_ARM64_INSTR || instr == FASTTRAP_ARM64_RET_INSTR) {
		fasttrap_instr_query_t q;
		memset(&q, 0, sizeof (q));
		q.ftiq_pid = pid;
		q.ftiq_pc = pc + off;
		if (ioctl(dtp->dt_ftfd, FASTTRAPIOC_GETINSTR, &q) == 0)
			instr = q.ftiq_instr.instr32;
	}
	return (instr);
}

static uint8_t *
dt_a64_read_text(struct ps_prochandle *P, const GElf_Sym *symp)
{
	uint8_t *text;

	if ((text = malloc(symp->st_size + DT_A64_INSTR_SIZE)) == NULL) {
		dt_dprintf("mr sparkle: malloc() failed");
		return (NULL);
	}
	if (Pread(P, text, symp->st_size, symp->st_value) != symp->st_size) {
		dt_dprintf("mr sparkle: Pread() failed");
		free(text);
		return (NULL);
	}
	return (text);
}

static int
dt_a64_make_probe(dtrace_hdl_t *dtp, fasttrap_probe_spec_t *ftp)
{
	if (ioctl(dtp->dt_ftfd, FASTTRAPIOC_MAKEPROBE, ftp) != 0) {
		dt_dprintf("fasttrap probe creation ioctl failed: %s", strerror(errno));
		return (dt_set_errno(dtp, errno));
	}
	return (0);
}

static void
dt_a64_spec(fasttrap_probe_spec_t *ftp, fasttrap_probe_type_t type, const GElf_Sym *symp)
{
	ftp->ftps_probe_type = type;
	ftp->ftps_arch_subinfo = FASTTRAP_FN_ARM64;
	ftp->ftps_pc = symp->st_value;
	ftp->ftps_size = (size_t)symp->st_size;
	ftp->ftps_noffs = 0;
}

int
dt_pid_create_entry_probe(struct ps_prochandle *P, dtrace_hdl_t *dtp,
    fasttrap_probe_spec_t *ftp, const GElf_Sym *symp)
{
#pragma unused(P)
	dt_a64_spec(ftp, DTFTP_ENTRY, symp);
	ftp->ftps_noffs = 1;
	ftp->ftps_offs[0] = 0;

	if (dt_a64_make_probe(dtp, ftp) != 0)
		return (-1);
	return (1);
}

int
dt_pid_create_return_probe(struct ps_prochandle *P, dtrace_hdl_t *dtp,
    fasttrap_probe_spec_t *ftp, const GElf_Sym *symp, uint64_t *stret)
{
#pragma unused(stret)
	pid_t pid = Pstatus(P)->pr_pid;
	uint8_t *text;
	ulong_t i, end;

	if ((text = dt_a64_read_text(P, symp)) == NULL)
		return (DT_PROC_ERR);

	dt_a64_spec(ftp, DTFTP_RETURN, symp);
	end = ftp->ftps_size & ~(ulong_t)(DT_A64_INSTR_SIZE - 1);

	for (i = 0; i < end; i += DT_A64_INSTR_SIZE) {
		uint32_t instr = dt_a64_instr(dtp, pid, text, symp->st_value, i);

		if (DT_A64_IS_RET(instr) || DT_A64_IS_RETAB(instr))
			goto is_ret;

		if (DT_A64_IS_B(instr)) {
			// imm26 is a signed word offset from this instruction
			int64_t disp = (int64_t)((int32_t)(instr << 6) >> 6) * DT_A64_INSTR_SIZE;
			int64_t target = (int64_t)i + disp;
			if (target < 0 || (uint64_t)target >= symp->st_size)
				goto is_ret;
		}
		continue;
is_ret:
		dt_dprintf("return at offset %lx", i);
		ftp->ftps_offs[ftp->ftps_noffs++] = i;
	}

	free(text);
	if (ftp->ftps_noffs > 0 && dt_a64_make_probe(dtp, ftp) != 0)
		return (-1);

	return (ftp->ftps_noffs);
}

int
dt_pid_create_offset_probe(struct ps_prochandle *P, dtrace_hdl_t *dtp,
    fasttrap_probe_spec_t *ftp, const GElf_Sym *symp, ulong_t off)
{
#pragma unused(P)
	dt_a64_spec(ftp, DTFTP_OFFSETS, symp);

	// a named function's offset has to land on an instruction inside it
	if (strcmp("-", ftp->ftps_func) != 0 &&
	    ((off & (DT_A64_INSTR_SIZE - 1)) != 0 || off >= symp->st_size))
		return (DT_PROC_ALIGN);

	ftp->ftps_noffs = 1;
	ftp->ftps_offs[0] = off;

	if (dt_a64_make_probe(dtp, ftp) != 0)
		return (-1);
	return (ftp->ftps_noffs);
}

int
dt_pid_create_glob_offset_probes(struct ps_prochandle *P, dtrace_hdl_t *dtp,
    fasttrap_probe_spec_t *ftp, const GElf_Sym *symp, const char *pattern)
{
#pragma unused(P)
	ulong_t i, end;
	int all = (strcmp("*", pattern) == 0);
	char name[sizeof (i) * 2 + 1];

	dt_a64_spec(ftp, DTFTP_OFFSETS, symp);
	end = ftp->ftps_size & ~(ulong_t)(DT_A64_INSTR_SIZE - 1);

	for (i = 0; i < end; i += DT_A64_INSTR_SIZE) {
		if (!all) {
			(void) snprintf(name, sizeof (name), "%lx", i);
			if (!gmatch(name, pattern))
				continue;
		}
		ftp->ftps_offs[ftp->ftps_noffs++] = i;
	}

	if (ftp->ftps_noffs > 0 && dt_a64_make_probe(dtp, ftp) != 0)
		return (-1);

	return (ftp->ftps_noffs);
}

#endif // __arm64__
