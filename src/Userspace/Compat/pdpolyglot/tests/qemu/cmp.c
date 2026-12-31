// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// the a64x side: reads the reference's records, runs the same cases, prints one line per difference
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a64.h"
#undef N	// gen.h has its own
#include "gen.h"
static u8 mem[BUFLEN] __attribute__((aligned(4096)));
static jmp_buf out;
static int code;
static u8 *page(struct cpu *c, u64 va, int acc) { va &= ~0xfffull; return va >= BUF && va < BUF + BUFLEN ? mem + (va - BUF) : NULL; }
static void svc(struct cpu *c, u32 i) { }
static void fault(struct cpu *c, u32 ec, u32 iss, u64 far) { code = ec; longjmp(out, 1); }
static u64 counter(struct cpu *c) { return 1; }
static struct machine m = { .user_page = page, .svc = svc, .fault = fault, .counter = counter };
int main(int argc, char **argv)
{
	int cls = atoi(argv[1]); long i = atol(argv[2]);
	struct cpu *c = aligned_alloc(4096, (sizeof *c + 4095) & ~4095ul);
	record r; state in; long same = 0, bad = 0;
	memset(c, 0, sizeof *c);
	for (; fread(&r, sizeof r, 1, stdin) == 1; i++) {
		u32 w = gen(cls, i, &in);
		if (w != r.insn) { fprintf(stderr, "out of step at %ld\n", i); return 1; }
		if (cls == 2) fill(mem);
		cpu_reset(c);
		c->user = 1; c->el = 0; c->m = &m; c->cpacr = 3 << 20; c->pc = 0x1000; c->daif = 0; c->nzcv = in.nzcv; c->fpcr = 0;
		memcpy(c->x, in.x, sizeof c->x); c->sp[0] = in.sp; memcpy(c->v, in.v, 512);
		code = -1;
		if (!setjmp(out)) interp_one(c, w);
		int kind = code < 0 ? 0 : code == 0 ? 1 : 2;
		const char *why = NULL;
		if (kind != r.kind) why = kind == 1 ? "refused" : r.kind == 1 ? "accepted" : "fault";
		else if (!kind) {
			if (memcmp(c->v, r.s.v, 512)) why = "vector";
			else if (memcmp(c->x, r.s.x, sizeof c->x) || c->sp[0] != r.s.sp) why = "integer";
			else if (c->nzcv != r.s.nzcv) why = "flags";
			else if (cls == 2 && sum(mem) != r.mem) why = "memory";
		}
		if (!why) { same++; continue; }
		bad++;
		int d = w & 31, n = w >> 5 & 31, k = w >> 16 & 31;
		printf("%s 0x%02x,0x%02x,0x%02x,0x%02x case %ld n %016lx:%016lx m %016lx:%016lx d %016lx:%016lx got %016lx:%016lx want %016lx:%016lx x %lx %lx f %x %lx\n", why, w & 255, w >> 8 & 255, w >> 16 & 255, w >> 24, i,
		    in.v[2 * n + 1], in.v[2 * n], in.v[2 * k + 1], in.v[2 * k], in.v[2 * d + 1], in.v[2 * d], c->v[d].d[1], c->v[d].d[0], r.s.v[2 * d + 1], r.s.v[2 * d],
		    d < 31 ? c->x[d] : 0, d < 31 ? r.s.x[d] : 0, c->nzcv, r.s.nzcv);
	}
	fprintf(stderr, "%ld the same, %ld different\n", same, bad);
	return 0;
}
