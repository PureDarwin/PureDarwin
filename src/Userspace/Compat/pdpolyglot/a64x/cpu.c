/* Copyright (c) 2026 Jonathan McAvin, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
/*
 * a64x - A64 integer core, MMU and exceptions (interpreter).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "a64.h"

/* ---------- registers ---------- */

static inline u64 *spp(struct cpu *c)
{
	return &c->sp[(c->el && c->spsel) ? 1 : 0];
}
static inline u64 X(struct cpu *c, int r) { return r == 31 ? 0 : c->x[r]; }
static inline u64 XS(struct cpu *c, int r) { return r == 31 ? *spp(c) : c->x[r]; }
static inline void SX(struct cpu *c, int r, u64 v) { if (r != 31) c->x[r] = v; }
static inline void SXS(struct cpu *c, int r, u64 v)
{
	if (r == 31) *spp(c) = v; else c->x[r] = v;
}

static u32 pstate_get(struct cpu *c)
{
	return c->nzcv | c->daif | (c->el << 2) | (c->el ? c->spsel : 0) | (c->pan << 22);
}

static void pstate_set(struct cpu *c, u32 v)
{
	c->nzcv = v & 0xf0000000;
	c->daif = v & 0x3c0;
	c->el = (v >> 2) & 3;
	if (c->el > 1) c->el = 1;
	c->spsel = v & 1;
	c->pan = (v >> 22) & 1;
}

/* ---------- TLB / MMU ---------- */

u64 stat_tlbfill, stat_tlbflush;
/* drop only user-half (TTBR0) translations; kernel entries stay warm */
u64 stat_tlbflush_user;
void tlb_flush_user(struct cpu *c)
{
	stat_tlbflush_user++;
	struct tlbent *base = &c->tlb[0][0][0];
	static int full = -1;
	if (full < 0) full = getenv("A64X_FULLUFLUSH") != NULL;
	if (full) c->ulog_ntlb = c->ulog_njc = ULOG_MAX + 1;
	if (c->ulog_ntlb > ULOG_MAX) {
		struct tlbent *e = base;
		for (int i = 0; i < 2 * 3 * TLB_SIZE; i++, e++)
			if (e->tag != ~0ull && !((e->tag >> 43) & 1)) { e->tag = ~0ull; e->flo = e->fhi = ~0u; }
	} else {
		for (int i = 0; i < c->ulog_ntlb; i++) {
			struct tlbent *e = base + c->ulog_tlb[i];
			if (e->tag != ~0ull && !((e->tag >> 43) & 1)) { e->tag = ~0ull; e->flo = e->fhi = ~0u; }
		}
	}
	c->ulog_ntlb = 0;
	c->fetch_tag = ~0ull;
	if (c->jc) {
		u32 *jc = c->jc;
		if (c->ulog_njc > ULOG_MAX) {
			u32 *j = jc;
			for (int i = 0; i < JC_SIZE; i++, j += 4)
				if (j[3] && !((j[1] >> 23) & 1)) j[0] = j[1] = j[3] = 0;
		} else {
			for (int i = 0; i < c->ulog_njc; i++) {
				u32 *j = jc + 4 * c->ulog_jc[i];
				if (j[3] && !((j[1] >> 23) & 1)) j[0] = j[1] = j[3] = 0;
			}
		}
	}
	c->ulog_njc = 0;
}

void tlb_flush(struct cpu *c)
{
	stat_tlbflush++;
	memset(c->tlb, 0xff, sizeof c->tlb);
	c->tlb_big = 0;
	c->nbig = 0;
	c->ulog_ntlb = c->ulog_njc = 0;
	c->fetch_tag = ~0ull;
	if (c->jc) memset(c->jc, 0, JC_SIZE * 16);
}

struct walk {
	u64 pa;
	int ap, uxn, pxn, level, fault;	/* fault: dfsc, 0 ok */
	int shift, g;			/* log2 of the mapping size and of the granule */
};

static u64 phys_rd64(struct cpu *c, u64 pa, int *ok)
{
	u8 *p = c->m->phys_page(c, pa & ~0xfffull);
	if (!p) { *ok = 0; return 0; }
	*ok = 1;
	u64 v;
	memcpy(&v, p + (pa & 0xfff), 8);
	return v;
}

static int mmu_walk(struct cpu *c, u64 va, struct walk *w)
{
	int hi = BIT(va, 55);
	u64 tcr = c->tcr;
	int tsz = hi ? BITS(tcr >> 16, 5, 0) : BITS(tcr, 5, 0);
	int tg, g;
	if (hi) {
		tg = BITS(tcr >> 30, 1, 0);
		g = tg == 1 ? 14 : tg == 3 ? 16 : 12;
	} else {
		tg = BITS(tcr >> 14, 1, 0);
		g = tg == 2 ? 14 : tg == 1 ? 16 : 12;
	}
	int epd = hi ? BIT(tcr, 23) : BIT(tcr, 7);
	int isz = 64 - tsz;
	memset(w, 0, sizeof *w);
	/* top bits must match bit 55 (no TBI for now except TBI0/1) */
	int tbi = hi ? BIT(tcr, 38) : BIT(tcr, 37);
	int top = tbi ? 56 : 64;
	if (isz < 64) {
		u64 mask = (top == 64 ? ~0ull : ((1ull << top) - 1)) & ~((1ull << isz) - 1);
		u64 t = va & mask;
		if (t != (hi ? mask : 0) || epd) {
			w->fault = 0x04;
			return 0;
		}
	}
	u64 table = (hi ? c->ttbr1 : c->ttbr0) & 0x0000fffffffffffeull;
	int stride = g - 3;
	int levels = (isz - g + stride - 1) / stride;
	int level = 4 - levels;
	int apt = 0, uxnt = 0, pxnt = 0;
	for (;;) {
		int shift = g + stride * (3 - level);
		int bits = isz - shift;
		if (bits > stride) bits = stride;
		u64 idx = (va >> shift) & ((1ull << bits) - 1);
		int ok;
		u64 d = phys_rd64(c, table + idx * 8, &ok);
		if (!ok || !(d & 1) || (level == 3 && !(d & 2)) ||
		    (!(d & 2) && level == 0)) {
			w->fault = 0x04 | (level & 3);
			w->level = level;
			return 0;
		}
		u64 oa = d & 0x0000ffffffffffffull & ~((1ull << g) - 1);
		if (level < 3 && (d & 2)) {
			apt |= BITS(d >> 61, 1, 0);
			uxnt |= BIT(d, 60);
			pxnt |= BIT(d, 59);
			table = oa;
			level++;
			continue;
		}
		/* block or page */
		u64 bmask = (1ull << shift) - 1;
		w->pa = (d & 0x0000ffffffffffffull & ~bmask) | (va & bmask);
		if (!(d & (1 << 10))) {
			w->fault = 0x08 | (level & 3);
			w->level = level;
			return 0;
		}
		int ap = BITS(d, 7, 6);
		if (apt & 2) ap |= 2;
		if (apt & 1) ap &= ~1;
		w->ap = ap;
		w->uxn = BIT(d, 54) | uxnt;
		w->pxn = BIT(d, 53) | pxnt;
		w->level = level;
		w->shift = shift;
		w->g = g;
		return 1;
	}
}

static void mem_fault(struct cpu *c, u64 va, int acc, int dfsc)
{
	if (c->user) {
		if (c->m->fault) c->m->fault(c, acc == ACC_X ? 0x20 : 0x24, dfsc | (acc == ACC_W ? 1 << 6 : 0), va);
		fprintf(stderr, "a64x: user fault va=%llx acc=%d pc=%llx\n",
		    (unsigned long long)va, acc, (unsigned long long)c->pc);
		exit(139);
	}
	u32 ec;
	u32 iss = dfsc;
	if (acc == ACC_X)
		ec = c->el ? 0x21 : 0x20;
	else {
		ec = c->el ? 0x25 : 0x24;
		if (acc == ACC_W) iss |= 1 << 6;
	}
	raise_exc(c, ec, iss, va, 1);
}

static int is_codepage(struct cpu *c, u64 pa)
{
	if (c->codemap_mask) return c->codemap && c->codemap[(pa >> 12) & c->codemap_mask];
	u64 pg = (pa - c->codemap_base) >> 12;
	return c->codemap && pa >= c->codemap_base && pg < c->codemap_pages && c->codemap[pg];
}

int jit_noslow_fast;
u64 jit_blocks_total, jit_inval_total;	/* translated blocks and code-page invalidations, for A64X_RATE */
static void tlb_set_fast(struct cpu *c, struct tlbent *e, u64 va, int acc)
{
	if (!jit_noslow_fast && e->host && !(acc == ACC_W && is_codepage(c, e->pa))) {
		e->flo = (u32)va >> 12;
		e->fhi = va >> 32;
	} else {
		e->flo = e->fhi = ~0u;
	}
}

void jit_note_write(struct cpu *c, u64 pa, u64 len)
{
	for (u64 p = pa & ~0xfffull; p < pa + len; p += 0x1000)
		if (is_codepage(c, p)) { code_hit(c, p); return; }
}

static struct tlbent *tlb_fill(struct cpu *c, u64 va, int acc, int el)
{
	stat_tlbfill++;
	u64 tag = va >> 12;
	struct tlbent *e = &c->tlb[el][acc][tag & (TLB_SIZE - 1)];
	if (c->user) {
		u8 *p = c->m->user_page(c, va & ~0xfffull, acc);
		if (!p) mem_fault(c, va, acc, 0x04);
		e->tag = tag; e->host = p; e->pa = va & ~0xfffull;
		tlb_set_fast(c, e, va, acc);
		return e;
	}
	u64 pa;
	e->pad = 12;
	if (!(c->sctlr & 1)) {
		pa = va & ~0xfffull;
	} else {
		struct walk w;
		if (!mmu_walk(c, va, &w)) mem_fault(c, va, acc, w.fault);
		int ok = 1;
		if (acc == ACC_W) {
			if (el == 0) ok = w.ap == 1;
			else ok = !(w.ap & 2);
		} else if (acc == ACC_R) {
			if (el == 0) ok = w.ap & 1;
		} else {
			if (el == 0) ok = !w.uxn;
			else ok = !w.pxn && w.ap != 1;
		}
		if (!ok) mem_fault(c, va, acc, 0x0c | (w.level & 3));
		pa = w.pa & ~0xfffull;
		e->pad = w.shift;	/* mapping size, for TLBI by VA */
		if (w.shift > w.g) {
			c->tlb_big = 1;
			if (c->nbig < BIG_MAX) c->big_idx[c->nbig++] = e - &c->tlb[0][0][0];
			else c->nbig = BIG_MAX + 1;
		}
	}
	e->tag = tag;
	e->pa = pa;
	e->host = c->m->phys_page(c, pa);
	tlb_set_fast(c, e, va, acc);
	if (!BIT(va, 55) && c->ulog_ntlb <= ULOG_MAX) {
		if (c->ulog_ntlb < ULOG_MAX) c->ulog_tlb[c->ulog_ntlb] = e - &c->tlb[0][0][0];
		c->ulog_ntlb++;
	}
	if (!e->host && acc == ACC_X) {
		e->tag = ~0ull;
		mem_fault(c, va, acc, 0x10);	/* sync external abort */
	}
	return e;
}

static inline struct tlbent *tlb_get(struct cpu *c, u64 va, int acc, int unpriv)
{
	int el = unpriv ? 0 : c->el;
	u64 tag = va >> 12;
	struct tlbent *e = &c->tlb[el][acc][tag & (TLB_SIZE - 1)];
	if (e->tag != tag)
		e = tlb_fill(c, va, acc, el);
	return e;
}

u8 *mem_host(struct cpu *c, u64 va, int acc, int unpriv)
{
	struct tlbent *e = tlb_get(c, va, acc, unpriv);
	return e->host ? e->host + (va & 0xfff) : NULL;
}

u64 mem_rd(struct cpu *c, u64 va, int size, int acc, int unpriv)
{
	if (((va & 0xfff) + size) > 0x1000) {
		u64 v = 0;
		for (int i = 0; i < size; i++)
			v |= mem_rd(c, va + i, 1, acc, unpriv) << (8 * i);
		return v;
	}
	struct tlbent *e = tlb_get(c, va, acc, unpriv);
	if (e->host) {
		u8 *p = e->host + (va & 0xfff);
		switch (size) {
		case 1: return *p;
		case 2: { u16 v; memcpy(&v, p, 2); return v; }
		case 4: { u32 v; memcpy(&v, p, 4); return v; }
		default: { u64 v; memcpy(&v, p, 8); return v; }
		}
	}
	u64 v = 0;
	if (!c->m->mmio_read(c, e->pa | (va & 0xfff), size, &v)) {
		e->tag = ~0ull;
		mem_fault(c, va, acc, 0x10);
	}
	return v;
}

struct wlog wlog;
void mem_wr(struct cpu *c, u64 va, int size, u64 v, int unpriv)
{
	if (wlog.on && wlog.n < 16) {
		wlog.e[wlog.n].va = va; wlog.e[wlog.n].size = size;
		wlog.e[wlog.n].old = c->user ? mem_rd(c, va, size, ACC_R, unpriv) : 0;	/* the x86-64 lockstep check undoes writes */
		wlog.e[wlog.n].v = size == 8 ? v : v & ((1ull << (8 * size)) - 1);
		wlog.n++;
	}
	if (((va & 0xfff) + size) > 0x1000) {
		/* probe both pages first so a fault leaves memory intact */
		tlb_get(c, va, ACC_W, unpriv);
		tlb_get(c, va + size - 1, ACC_W, unpriv);
		for (int i = 0; i < size; i++)
			mem_wr(c, va + i, 1, v >> (8 * i), unpriv);
		return;
	}
	struct tlbent *e = tlb_get(c, va, ACC_W, unpriv);
	if (c->excl_valid && (va & ~63ull) == (c->excl_addr & ~63ull))
		c->excl_valid = 0;
	if (e->host) {
		u8 *p = e->host + (va & 0xfff);
		if (c->codemap && is_codepage(c, e->pa)) code_hit(c, e->pa);
		switch (size) {
		case 1: *p = v; break;
		case 2: { u16 t = v; memcpy(p, &t, 2); break; }
		case 4: { u32 t = v; memcpy(p, &t, 4); break; }
		default: memcpy(p, &v, 8); break;
		}
		return;
	}
	if (!c->m->mmio_write(c, e->pa | (va & 0xfff), size, v)) {
		e->tag = ~0ull;
		mem_fault(c, va, ACC_W, 0x10);
	}
}

/* ---------- atomics across vCPUs ---------- */

/* host compare-and-swap; *old gets the value seen. n is 1, 2, 4 or 8 */
static int hcas(u8 *p, int n, u64 *old, u64 nv)
{
	int r;
	switch (n) {
	case 1: { u8 o = *old; r = __atomic_compare_exchange_n(p, &o, (u8)nv, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); *old = o; break; }
	case 2: { u16 o = *old; r = __atomic_compare_exchange_n((u16 *)p, &o, (u16)nv, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); *old = o; break; }
	case 4: { u32 o = *old; r = __atomic_compare_exchange_n((u32 *)p, &o, (u32)nv, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); *old = o; break; }
	default: r = __atomic_compare_exchange_n((u64 *)p, old, nv, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST); break;
	}
	return r;
}

static u64 hload(u8 *p, int n)
{
	switch (n) {
	case 1: return __atomic_load_n(p, __ATOMIC_SEQ_CST);
	case 2: return __atomic_load_n((u16 *)p, __ATOMIC_SEQ_CST);
	case 4: return __atomic_load_n((u32 *)p, __ATOMIC_SEQ_CST);
	}
	return __atomic_load_n((u64 *)p, __ATOMIC_SEQ_CST);
}

/* host pointer for an atomic access with more than one vCPU, else NULL
 * (one vCPU, MMIO, misaligned): the caller then uses plain accesses */
static u8 *atomic_ptr(struct cpu *c, u64 va, int n)
{
	if (!smp_on || (va & (n - 1))) return NULL;
	tlb_get(c, va, ACC_R, 0);
	struct tlbent *e = tlb_get(c, va, ACC_W, 0);
	if (!e->host) return NULL;
	if (c->codemap && is_codepage(c, e->pa)) code_hit(c, e->pa);
	return e->host + (va & 0xfff);
}

static volatile int wide_lock;	/* 128-bit pair atomics on hosts without an instruction for them */

/* 128-bit compare-and-swap, old gets the value seen. Other threads use plain accesses to the
 * halves too, so a lock of our own would not do where the host has the instruction */
#if defined(__x86_64__)
#define HAVE_HCAS16 1
static int hcas16(u8 *p, u64 old[2], u64 lo, u64 hi)
{
	u8 ok;
	__asm__ volatile("lock cmpxchg16b %1\n\tsete %0"
	    : "=q"(ok), "+m"(*(volatile struct { u64 d[2]; } *)p), "+a"(old[0]), "+d"(old[1])
	    : "b"(lo), "c"(hi) : "cc", "memory");
	return ok;
}
#endif

/* ---------- exceptions ---------- */

void raise_exc(struct cpu *c, u32 ec, u32 iss, u64 far, int to_far)
{
	if (c->user) {
		if (c->m->fault) c->m->fault(c, ec, iss, to_far ? far : c->pc);
		fprintf(stderr, "a64x: user exception ec=%x iss=%x pc=%llx insn=%08x\n",
		    ec, iss, (unsigned long long)c->pc, c->cur_insn);
		exit(132);
	}
	u64 off = c->el == 0 ? 0x400 : (c->spsel ? 0x200 : 0);
	c->spsr = pstate_get(c);
	c->elr = c->pc;
	c->esr = ((u64)ec << 26) | (1u << 25) | (iss & 0x1ffffff);
	if (to_far) c->far = far;
	c->el = 1;
	c->spsel = 1;
	c->daif = 0x3c0;
	if (!(c->sctlr & (1u << 23))) c->pan = 1;
	c->pc = c->vbar + off;
	c->excl_valid = 0;
	_longjmp(c->jb, 1);
}

void undef(struct cpu *c)
{
	static int warned;
	if (!(c->user && c->m->fault) && warned++ < 20)
		fprintf(stderr, "a64x: undefined insn %08x at %llx el%d\n",
		    c->cur_insn, (unsigned long long)c->pc, c->el);
	raise_exc(c, 0, 0, 0, 0);
}

static void take_async(struct cpu *c, u64 vec)
{
	u64 off = c->el == 0 ? 0x400 : (c->spsel ? 0x200 : 0);
	c->spsr = pstate_get(c);
	c->elr = c->pc;
	c->el = 1;
	c->spsel = 1;
	c->daif = 0x3c0;
	if (!(c->sctlr & (1u << 23))) c->pan = 1;
	c->pc = c->vbar + off + vec;
	c->excl_valid = 0;
}

void cpu_take_irq(struct cpu *c) { take_async(c, 0x80); }

/* pending bits from the machine: 1 IRQ, 2 FIQ */
int cpu_check_irq(struct cpu *c)
{
	int p = c->m->irq_pending(c);
	if ((p & 2) && !(c->daif & 0x40)) { take_async(c, 0x100); return 1; }
	if ((p & 1) && !(c->daif & 0x80)) { take_async(c, 0x80); return 1; }
	return 0;
}

/* ---------- helpers ---------- */

static int cond_holds(struct cpu *c, int cond)
{
	u32 f = c->nzcv;
	int n = BIT(f, 31), z = BIT(f, 30), cy = BIT(f, 29), v = BIT(f, 28);
	int r;
	switch (cond >> 1) {
	case 0: r = z; break;
	case 1: r = cy; break;
	case 2: r = n; break;
	case 3: r = v; break;
	case 4: r = cy && !z; break;
	case 5: r = n == v; break;
	case 6: r = n == v && !z; break;
	default: r = 1; break;
	}
	if ((cond & 1) && cond != 15) r = !r;
	return r;
}

static u64 add_flags(struct cpu *c, u64 a, u64 b, int carry, int sf, int setf)
{
	u64 r;
	if (sf) {
		r = a + b + carry;
		if (setf) {
			u32 f = 0;
			if ((s64)r < 0) f |= 1u << 31;
			if (r == 0) f |= 1u << 30;
			int cy = carry ? (r <= a) : (r < a);
			if (cy) f |= 1u << 29;
			if (((~(a ^ b)) & (a ^ r)) >> 63) f |= 1u << 28;
			c->nzcv = f;
		}
	} else {
		u32 a32 = a, b32 = b;
		u32 r32 = a32 + b32 + carry;
		r = r32;
		if (setf) {
			u32 f = 0;
			if ((s32)r32 < 0) f |= 1u << 31;
			if (r32 == 0) f |= 1u << 30;
			u64 wide = (u64)a32 + b32 + carry;
			if (wide >> 32) f |= 1u << 29;
			if (((~(a32 ^ b32)) & (a32 ^ r32)) >> 31) f |= 1u << 28;
			c->nzcv = f;
		}
	}
	return r;
}

static void logic_flags(struct cpu *c, u64 r, int sf)
{
	u32 f = 0;
	if (sf) {
		if ((s64)r < 0) f |= 1u << 31;
		if (r == 0) f |= 1u << 30;
	} else {
		if ((s32)r < 0) f |= 1u << 31;
		if ((u32)r == 0) f |= 1u << 30;
	}
	c->nzcv = f;
}

static u64 ror64(u64 v, int s, int w)
{
	if (w == 32) {
		u32 x = v;
		s &= 31;
		return s ? (u32)((x >> s) | (x << (32 - s))) : x;
	}
	s &= 63;
	return s ? (v >> s) | (v << (64 - s)) : v;
}

static u64 shift_reg(u64 v, int type, int amt, int sf)
{
	int w = sf ? 64 : 32;
	if (!sf) v = (u32)v;
	amt &= w - 1;
	switch (type) {
	case 0: v <<= amt; break;
	case 1: v >>= amt; break;
	case 2: v = sf ? (u64)((s64)v >> amt) : (u64)(u32)((s32)v >> amt); break;
	default: v = ror64(v, amt, w); break;
	}
	return sf ? v : (u32)v;
}

static u64 extend_reg(u64 v, int opt, int sh)
{
	switch (opt) {
	case 0: v = (u8)v; break;
	case 1: v = (u16)v; break;
	case 2: v = (u32)v; break;
	case 3: break;
	case 4: v = (u64)(s64)(s8)v; break;
	case 5: v = (u64)(s64)(s16)v; break;
	case 6: v = (u64)(s64)(s32)v; break;
	default: break;
	}
	return v << sh;
}

int decode_bitmasks(int n, int imms, int immr, int sf, u64 *wmask, u64 *tmask, int logical)
{
	int len = 31 - __builtin_clz((n << 6) | (~imms & 0x3f));
	if (len < 1) return 0;
	int esize = 1 << len;
	if (!sf && esize == 64) return 0;
	int levels = esize - 1;
	int s = imms & levels, r = immr & levels;
	if (logical && s == levels) return 0;
	int d = (s - r) & levels;
	u64 welem = (s + 1 == 64) ? ~0ull : ((1ull << (s + 1)) - 1);
	u64 telem = (d + 1 == 64) ? ~0ull : ((1ull << (d + 1)) - 1);
	u64 emask = esize == 64 ? ~0ull : ((1ull << esize) - 1);
	/* rotate welem right by r within esize */
	if (r) welem = ((welem >> r) | (welem << (esize - r))) & emask;
	u64 w = 0, t = 0;
	for (int i = 0; i < 64; i += esize) {
		w |= welem << i;
		t |= telem << i;
	}
	if (!sf) { w = (u32)w; t = (u32)t; }
	*wmask = w;
	*tmask = t;
	return 1;
}

static void umul128(u64 a, u64 b, u64 *hi, u64 *lo)
{
	u64 al = (u32)a, ah = a >> 32, bl = (u32)b, bh = b >> 32;
	u64 ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
	u64 mid = (ll >> 32) + (u32)lh + (u32)hl;
	*lo = (mid << 32) | (u32)ll;
	*hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
}

/* ---------- system registers ---------- */

#define SR(op0, op1, crn, crm, op2) (((op0) << 14) | ((op1) << 11) | ((crn) << 7) | ((crm) << 3) | (op2))

static u64 *sysreg_ptr(struct cpu *c, u32 key)
{
	switch (key) {
	case SR(3,0,1,0,0): return &c->sctlr;
	case SR(3,0,1,0,1): return &c->actlr;
	case SR(3,0,1,0,2): return &c->cpacr;
	case SR(3,0,2,0,0): return &c->ttbr0;
	case SR(3,0,2,0,1): return &c->ttbr1;
	case SR(3,0,2,0,2): return &c->tcr;
	case SR(3,0,4,0,0): return &c->spsr;
	case SR(3,0,4,0,1): return &c->elr;
	case SR(3,0,4,1,0): return &c->sp[0];
	case SR(3,0,5,1,0): return &c->afsr0;
	case SR(3,0,5,1,1): return &c->afsr1;
	case SR(3,0,5,2,0): return &c->esr;
	case SR(3,0,6,0,0): return &c->far;
	case SR(3,0,7,4,0): return &c->par;
	case SR(3,0,10,2,0): return &c->mair;
	case SR(3,0,10,3,0): return &c->amair;
	case SR(3,0,12,0,0): return &c->vbar;
	case SR(3,0,13,0,1): return &c->contextidr;
	case SR(3,0,13,0,4): return &c->tpidr1;
	case SR(3,3,13,0,2): return &c->tpidr0;
	case SR(3,3,13,0,3): return &c->tpidrro0;
	case SR(3,0,14,1,0): return &c->cntkctl;
	case SR(3,3,14,3,1): return &c->cntv_ctl;
	case SR(3,3,14,3,2): return &c->cntv_cval;
	case SR(3,3,14,2,1): return &c->cntp_ctl;
	case SR(3,3,14,2,2): return &c->cntp_cval;
	case SR(3,2,0,0,0): return &c->csselr;
	case SR(2,0,0,2,2): return &c->mdscr;
	case SR(2,0,1,0,4): return &c->oslar;
	case SR(2,0,0,2,0): return &c->mdccint;
	}
	return NULL;
}

static u64 sysreg_read(struct cpu *c, u32 key)
{
	u64 *p;
	if (c->m->sysreg) {
		u64 v;
		if (c->m->sysreg(c, key, 0, &v)) return v;
	}
	switch (key) {
	case SR(3,0,0,0,0): return 0x410fd034;	/* MIDR: generic A53-like */
	case SR(3,0,0,0,5): return 0x80000000 | c->cpu_id;	/* MPIDR: Aff0 = CPU */
	case SR(3,0,0,0,6): return 0;		/* REVIDR */
	case SR(3,0,0,4,0): return 0x11 | ((u64)c->gicv3 << 24);	/* ID_AA64PFR0: EL0/EL1 a64, FP+SIMD, GIC sysregs */
	case SR(3,0,0,6,0): return 0x0000000000200000ull;	/* ID_AA64ISAR0: LSE atomics */
	case SR(3,0,0,7,0): return 0x00100002;	/* ID_AA64MMFR0: 40-bit, 4K/16K/64K */
	case SR(3,3,0,0,1): return 0x8444c004;	/* CTR_EL0 */
	case SR(3,3,0,0,7): return 4;		/* DCZID_EL0: 64-byte blocks */
	case SR(3,1,0,0,0): return 0x2;		/* CCSIDR: 1 set, 1 way, 64-byte lines: set/way loops stay short */
	case SR(3,1,0,0,1): return 0x0a200023;	/* CLIDR */
	case SR(3,3,4,2,0): return c->nzcv;
	case SR(3,3,4,2,1): return c->daif;
	case SR(3,0,4,2,2): return (u64)c->el << 2;
	case SR(3,0,4,2,3): return (u64)c->pan << 22;	/* PAN */
	case SR(3,0,0,7,1): return 0x00100000;	/* ID_AA64MMFR1: PAN */
	case SR(3,0,4,2,0): return c->spsel;
	case SR(3,3,4,4,0): return c->fpcr;
	case SR(3,3,4,4,1): return c->fpsr;
	case SR(3,3,14,0,0): return 62500000;	/* CNTFRQ */
	case SR(3,3,14,0,1):			/* CNTPCT */
	case SR(3,3,14,0,2):			/* CNTVCT */
	case SR(3,3,14,0,5):			/* CNTPCTSS */
	case SR(3,3,14,0,6):
		return c->m->counter ? c->m->counter(c) : c->icount;
	case SR(3,3,14,3,0):			/* CNTV_TVAL */
		return (u32)(c->cntv_cval - c->m->counter(c));
	case SR(3,3,14,2,0):
		return (u32)(c->cntp_cval - c->m->counter(c));
	case SR(3,3,14,3,1): {
		u64 v = c->cntv_ctl & 3;
		if (c->m->counter && c->m->counter(c) >= c->cntv_cval) v |= 4;
		return v;
	}
	case SR(3,3,14,2,1): {
		u64 v = c->cntp_ctl & 3;
		if (c->m->counter && c->m->counter(c) >= c->cntp_cval) v |= 4;
		return v;
	}
	case SR(3,0,12,1,0): {	/* ISR */
		int p = c->m->irq_pending ? c->m->irq_pending(c) : 0;
		return ((p & 1) ? 0x80 : 0) | ((p & 2) ? 0x40 : 0);
	}
	case SR(2,0,1,1,4): return 0;		/* OSLSR */
	}
	p = sysreg_ptr(c, key);
	if (p) return *p;
	/* other ID space reads as zero */
	if ((key >> 14) == 3 && BITS(key, 10, 7) == 0)
		return 0;
	static int warned;
	if (warned++ < 30)
		fprintf(stderr, "a64x: mrs unknown %d,%d,c%d,c%d,%d pc=%llx\n",
		    key >> 14, BITS(key, 13, 11), BITS(key, 10, 7), BITS(key, 6, 3),
		    key & 7, (unsigned long long)c->pc);
	return 0;
}

static void sysreg_write(struct cpu *c, u32 key, u64 v)
{
	if (c->m->sysreg && c->m->sysreg(c, key, 1, &v)) return;
	switch (key) {
	case SR(3,3,4,2,0): c->nzcv = v & 0xf0000000; return;
	case SR(3,3,4,2,1): c->daif = v & 0x3c0; return;
	case SR(3,0,4,2,0): c->spsel = v & 1; return;
	case SR(3,0,4,2,3): c->pan = (v >> 22) & 1; return;
	case SR(3,3,4,4,0): c->fpcr = v; return;
	case SR(3,3,4,4,1): c->fpsr = v; return;
	case SR(3,3,14,3,0): c->cntv_cval = c->m->counter(c) + (u64)(s64)(s32)v; c->irq_dirty = 1; return;
	case SR(3,3,14,2,0): c->cntp_cval = c->m->counter(c) + (u64)(s64)(s32)v; c->irq_dirty = 1; return;
	case SR(3,3,14,3,1): case SR(3,3,14,3,2): case SR(3,3,14,2,1): case SR(3,3,14,2,2):
		c->irq_dirty = 1;
		break;
	}
	u64 *p = sysreg_ptr(c, key);
	if (p) {
		*p = v;
		switch (key) {
		case SR(3,0,2,0,0):	/* TTBR0: user address space switch */
			tlb_flush_user(c);
			break;
		case SR(3,0,1,0,0): case SR(3,0,2,0,1): case SR(3,0,2,0,2):
			tlb_flush(c);
			break;
		}
		return;
	}
	static int warned;
	if (warned++ < 30)
		fprintf(stderr, "a64x: msr unknown %d,%d,c%d,c%d,%d pc=%llx\n",
		    key >> 14, BITS(key, 13, 11), BITS(key, 10, 7), BITS(key, 6, 3),
		    key & 7, (unsigned long long)c->pc);
}

/* one TLBI on this CPU; xt is the operand register */
void tlbi_local(struct cpu *c, int crm, int op2, u64 xt)
{
	if ((crm == 3 || crm == 7) && (op2 & 1)) {	/* by VA: drop one granule */
		u64 va = sext((xt & 0xfffffffffffull) << 12, 56);
		int hi = BIT(va, 55), tg = hi ? BITS(c->tcr >> 30, 1, 0) : BITS(c->tcr >> 14, 1, 0);
		int g = hi ? (tg == 1 ? 14 : tg == 3 ? 16 : 12) : (tg == 2 ? 14 : tg == 1 ? 16 : 12);
		va &= ~((1ull << g) - 1);
		int jc_all = 0;
		for (u64 p = va; p < va + (1ull << g); p += 0x1000) {
			u64 tag = p >> 12;
			for (int el = 0; el < 2; el++)
				for (int acc = 0; acc < 3; acc++) {
					struct tlbent *e = &c->tlb[el][acc][tag & (TLB_SIZE - 1)];
					if (e->tag == tag) { e->tag = ~0ull; e->flo = e->fhi = ~0u; }
				}
		}
		if (c->tlb_big) {	/* block mappings that cover va: the listed ones, or all */
			struct tlbent *base = &c->tlb[0][0][0];
			int full = c->nbig > BIG_MAX, n = full ? 2 * 3 * TLB_SIZE : c->nbig, keep = 0;
			for (int i = 0; i < n; i++) {
				int k = full ? i : c->big_idx[i];
				struct tlbent *e = base + k;
				if (e->tag == ~0ull || e->pad <= 12 || e->pad >= 64) continue;	/* gone or replaced */
				if (((e->tag << 12) >> e->pad) == (va >> e->pad)) {
					e->tag = ~0ull; e->flo = e->fhi = ~0u;
					jc_all = 1;
				} else if (keep < BIG_MAX) c->big_idx[keep++] = k;
				else keep = BIG_MAX + 1;
			}
			c->nbig = keep;	/* compacted; a full scan rebuilds the list */
		}
		c->fetch_tag = ~0ull;
		if (c->jc && jc_all) memset(c->jc, 0, JC_SIZE * 16);
		else if (c->jc) {	/* drop this granule's jump cache entries */
			u32 *jc = c->jc;
			for (u64 p = va; p < va + (1ull << g); p += 0x1000)
				for (u32 off = 0; off < 0x1000; off += 4) {
					u32 v = (u32)p + off;
					u32 *je = jc + 4 * (((v ^ (v >> 12)) >> 2) & (JC_SIZE - 1));
					if ((je[0] & ~0xfffu) == ((u32)p & ~0xfffu)) je[0] = je[1] = je[3] = 0;
				}
		}
		return;
	}
	if ((crm == 3 || crm == 7) && op2 == 2) {	/* ASIDE1: non-global entries only */
		tlb_flush_user(c);
		return;
	}
	tlb_flush(c);
	return;
}

static void sys_insn(struct cpu *c, u32 insn)
{
	int op1 = BITS(insn, 18, 16), crn = BITS(insn, 15, 12), crm = BITS(insn, 11, 8);
	int op2 = BITS(insn, 7, 5), rt = BITS(insn, 4, 0);
	if (crn == 7 && op1 == 3 && crm == 4 && op2 == 1) {	/* DC ZVA */
		u64 a = X(c, rt) & ~63ull;
		u8 *p = mem_host(c, a, ACC_W, 0);
		if (p) { memset(p, 0, 64); if (c->codemap) jit_note_write(c, c->tlb[c->el][ACC_W][(a >> 12) & (TLB_SIZE - 1)].pa, 64); }
		else for (int i = 0; i < 64; i += 8) mem_wr(c, a + i, 8, 0, 0);
		return;
	}
	if (crn == 7 && crm == 8 && op1 == 0 && op2 < 4) {	/* AT S1E1x / S1E0x */
		u64 va = X(c, rt);
		struct walk w;
		if (!(c->sctlr & 1)) c->par = va & 0xfffffffff000ull;
		else if (mmu_walk(c, va, &w)) c->par = w.pa & 0xfffffffff000ull;
		else c->par = 1 | (w.fault << 1);
		return;
	}
	if (crn == 8) {		/* TLBI: inner-shareable forms reach every CPU */
		tlbi_local(c, crm, op2, X(c, rt));
		if (smp_on && crm == 3) smp_post(c, RQ_TLBI, (crm << 8) | op2, X(c, rt), 1);
		return;
	}
	if (crn == 7 && crm == 5 && op1 == 3 && op2 == 1 && c->user) {	/* IC IVAU: new code, even if its writes went unseen */
		if (c->codemap) jit_note_write(c, X(c, rt) & ~63ull, 64);
		return;
	}
	if (crn == 7 && crm == 5 && op2 == 0) {	/* IC IALLU / IVAU */
		c->fetch_tag = ~0ull;
		return;
	}
	/* other DC/IC: no-op */
}

/* ---------- loads and stores ---------- */

static void ldst_reg(struct cpu *c, u32 insn, u64 addr, int rt, int wb_pre)
{
	(void)wb_pre;
	int size = BITS(insn, 31, 30), opc = BITS(insn, 23, 22);
	int n = 1 << size;
	int unpriv = BITS(insn, 11, 10) == 2 && !BIT(insn, 21) && !BIT(insn, 24);
	if (opc == 0) {
		mem_wr(c, addr, n, X(c, rt), unpriv);
	} else if (opc == 1) {
		SX(c, rt, mem_rd(c, addr, n, ACC_R, unpriv));
	} else if (size == 3) {
		/* PRFM */
	} else {
		u64 v = sext(mem_rd(c, addr, n, ACC_R, unpriv), 8 * n);
		if (opc == 3) v = (u32)v;
		if (opc == 3 && size == 2) { undef(c); }
		SX(c, rt, v);
	}
}

static void exec_ldst(struct cpu *c, u32 insn)
{
	int rt = BITS(insn, 4, 0), rn = BITS(insn, 9, 5);
	int vbit = BIT(insn, 26);

	if (vbit) {
		if (!simd_ldst(c, insn)) undef(c);
		return;
	}
	u32 op = BITS(insn, 29, 24);

	if (op == 0x19 && !BIT(insn, 21) && !BITS(insn, 11, 10)) {	/* LDAPUR, STLUR: x86 and the interpreter keep the order */
		if (BITS(insn, 31, 30) == 3 && BIT(insn, 23)) undef(c);
		ldst_reg(c, insn & ~0x01000000u, XS(c, rn) + sext(BITS(insn, 20, 12), 9), rt, 0);
		return;
	}
	/* load/store exclusive & ordered */
	if (BITS(insn, 29, 24) == 0x08) {
		int size = BITS(insn, 31, 30), l = BIT(insn, 22), o2 = BIT(insn, 23);
		int o1 = BIT(insn, 21), rs = BITS(insn, 20, 16), rt2 = BITS(insn, 14, 10);
		int o0 = BIT(insn, 15);
		u64 addr = XS(c, rn);
		int n = 1 << size;
		(void)o0;
		if (o2 && !o1) {	/* LDAR/STLR, LDLAR/STLLR */
			if (l) SX(c, rt, mem_rd(c, addr, n, ACC_R, 0));
			else {
				mem_wr(c, addr, n, X(c, rt), 0);
				if (smp_on) __sync_synchronize();	/* a later LDAR may not pass it */
			}
			return;
		}
		if (o2 && o1) {		/* CAS */
			u64 cmp = X(c, rs);
			u64 mask = n == 8 ? ~0ull : ((1ull << (8 * n)) - 1);
			u8 *p = atomic_ptr(c, addr, n);
			if (p) {
				u64 v = cmp & mask;
				hcas(p, n, &v, X(c, rt));
				SX(c, rs, v);
				return;
			}
			u64 v = mem_rd(c, addr, n, ACC_R, 0);
			if ((v & mask) == (cmp & mask))
				mem_wr(c, addr, n, X(c, rt), 0);
			SX(c, rs, v);
			return;
		}
		if (!o1) {		/* LDXR/STXR */
			if (l) {
				u64 v = mem_rd(c, addr, n, ACC_R, 0);
				SX(c, rt, v);
				c->excl_addr = addr;
				c->excl_val = v;
				c->excl_valid = 1;
			} else {
				if (c->excl_valid && c->excl_addr == addr) {
					u8 *p = atomic_ptr(c, addr, n);
					c->excl_valid = 0;
					if (p) {	/* other vCPUs: succeed only if memory still holds the loaded value */
						u64 v = c->excl_val;
						SX(c, rs, !hcas(p, n, &v, X(c, rt)));
					} else {
						mem_wr(c, addr, n, X(c, rt), 0);
						SX(c, rs, 0);
					}
				} else {
					SX(c, rs, 1);
				}
				c->excl_valid = 0;
			}
			return;
		}
		/* LDXP/STXP (o1=1, o2=0) */
		if (size < 2) {	/* CASP: compare and swap a register pair */
			int sz = size ? 8 : 4;
			if ((rs & 1) || (rt & 1)) undef(c);
			u64 m = sz == 8 ? ~0ull : 0xffffffffull;
			u8 *p = sz == 4 ? atomic_ptr(c, addr, 8) : NULL;
			if (p) {
				u64 v = (X(c, rs) & m) | (X(c, rs + 1) << 32);
				hcas(p, 8, &v, (X(c, rt) & m) | (X(c, rt + 1) << 32));
				SX(c, rs, v & m);
				SX(c, rs + 1, v >> 32);
				return;
			}
#ifdef HAVE_HCAS16
			if (sz == 8 && (p = atomic_ptr(c, addr, 16))) {
				u64 v[2] = { X(c, rs), X(c, rs + 1) };
				hcas16(p, v, X(c, rt), X(c, rt + 1));
				SX(c, rs, v[0]);
				SX(c, rs + 1, v[1]);
				return;
			}
#endif
			if (smp_on) spin_lock(&wide_lock);
			u64 o1 = mem_rd(c, addr, sz, ACC_R, 0), o2 = mem_rd(c, addr + sz, sz, ACC_R, 0);
			if (o1 == (X(c, rs) & m) && o2 == (X(c, rs + 1) & m)) {
				mem_wr(c, addr, sz, X(c, rt), 0);
				mem_wr(c, addr + sz, sz, X(c, rt + 1), 0);
			}
			if (smp_on) spin_unlock(&wide_lock);
			SX(c, rs, o1);
			SX(c, rs + 1, o2);
			return;
		}
		{
			int sz = size == 3 ? 8 : 4;
			if (l) {
				u64 a = mem_rd(c, addr, sz, ACC_R, 0);
				u64 b = mem_rd(c, addr + sz, sz, ACC_R, 0);
				SX(c, rt, a); SX(c, rt2, b);
				c->excl_addr = addr; c->excl_valid = 1;
				c->excl_val = a; c->excl_val2 = b;
			} else {
				if (c->excl_valid && c->excl_addr == addr) {
					u64 m = sz == 8 ? ~0ull : 0xffffffffull;
					u8 *p = sz == 4 ? atomic_ptr(c, addr, 8) : NULL;
					c->excl_valid = 0;
					if (p) {
						u64 v = (c->excl_val & m) | (c->excl_val2 << 32);
						SX(c, rs, !hcas(p, 8, &v, (X(c, rt) & m) | (X(c, rt2) << 32)));
#ifdef HAVE_HCAS16
					} else if (sz == 8 && (p = atomic_ptr(c, addr, 16))) {
						u64 v[2] = { c->excl_val, c->excl_val2 };
						SX(c, rs, !hcas16(p, v, X(c, rt), X(c, rt2)));
#endif
					} else if (smp_on) {
						spin_lock(&wide_lock);
						int ok = mem_rd(c, addr, sz, ACC_R, 0) == c->excl_val &&
						    mem_rd(c, addr + sz, sz, ACC_R, 0) == c->excl_val2;
						if (ok) {
							mem_wr(c, addr, sz, X(c, rt), 0);
							mem_wr(c, addr + sz, sz, X(c, rt2), 0);
						}
						spin_unlock(&wide_lock);
						SX(c, rs, !ok);
					} else {
						mem_wr(c, addr, sz, X(c, rt), 0);
						mem_wr(c, addr + sz, sz, X(c, rt2), 0);
						SX(c, rs, 0);
					}
				} else SX(c, rs, 1);
				c->excl_valid = 0;
			}
		}
		return;
	}

	/* load literal */
	if ((op & 0x3b) == 0x18) {
		int opc = BITS(insn, 31, 30);
		u64 addr = c->pc + (sext(BITS(insn, 23, 5), 19) << 2);
		if (opc == 0) SX(c, rt, mem_rd(c, addr, 4, ACC_R, 0));
		else if (opc == 1) SX(c, rt, mem_rd(c, addr, 8, ACC_R, 0));
		else if (opc == 2) SX(c, rt, sext(mem_rd(c, addr, 4, ACC_R, 0), 32));
		return;
	}

	/* load/store pair */
	if ((op & 0x38) == 0x28) {
		int opc = BITS(insn, 31, 30), l = BIT(insn, 22);
		int mode = BITS(insn, 24, 23), rt2 = BITS(insn, 14, 10);
		int sz = opc == 2 ? 8 : 4;
		int sgn = opc == 1;
		s64 off = sext(BITS(insn, 21, 15), 7) * (opc == 2 ? 8 : 4);
		u64 base = XS(c, rn);
		u64 addr = mode == 1 ? base : base + off;
		if (l) {
			u64 a = mem_rd(c, addr, sz, ACC_R, 0);
			u64 b = mem_rd(c, addr + sz, sz, ACC_R, 0);
			if (sgn) { a = sext(a, 32); b = sext(b, 32); }
			SX(c, rt, a); SX(c, rt2, b);
		} else {
			u64 a = X(c, rt), b = X(c, rt2);
			mem_wr(c, addr, sz, a, 0);
			mem_wr(c, addr + sz, sz, b, 0);
		}
		if (mode == 1 || mode == 3) SXS(c, rn, base + off);
		return;
	}

	if ((op & 0x38) == 0x38) {
		int size = BITS(insn, 31, 30);
		if (BIT(insn, 24)) {	/* unsigned immediate */
			u64 addr = XS(c, rn) + ((u64)BITS(insn, 21, 10) << size);
			ldst_reg(c, insn, addr, rt, 0);
			return;
		}
		if (BIT(insn, 21)) {
			if (BITS(insn, 11, 10) == 2) {	/* register offset */
				int rm = BITS(insn, 20, 16), opt = BITS(insn, 15, 13);
				int s = BIT(insn, 12);
				u64 addr = XS(c, rn) + extend_reg(X(c, rm), opt, s ? size : 0);
				ldst_reg(c, insn, addr, rt, 0);
				return;
			}
			if (size == 3 && BIT(insn, 10)) {	/* LDRAA/LDRAB */
				s64 off = sext((BIT(insn, 22) << 9) | BITS(insn, 20, 12), 10) << 3;
				u64 base = XS(c, rn), addr = base + off;
				SX(c, rt, mem_rd(c, addr, 8, ACC_R, 0));
				if (BIT(insn, 11)) SXS(c, rn, addr);
				return;
			}
			if (BITS(insn, 11, 10) == 0) {	/* LSE atomics */
				int a_o3 = BIT(insn, 15), opc = BITS(insn, 14, 12);
				int rs = BITS(insn, 20, 16), n = 1 << size;
				u64 addr = XS(c, rn);
				u64 mask = n == 8 ? ~0ull : ((1ull << (8 * n)) - 1);
				if (a_o3 && opc == 4 && rs == 31) {	/* LDAPR */
					SX(c, rt, mem_rd(c, addr, n, ACC_R, 0) & mask);
					return;
				}
				u8 *hp = atomic_ptr(c, addr, n);
				u64 old = hp ? hload(hp, n) : mem_rd(c, addr, n, ACC_R, 0);
				u64 s = X(c, rs), nv;
			again:
				if (a_o3) {
					if (opc != 0) undef(c);
					nv = s;	/* SWP */
				} else {
					s64 so = sext(old & mask, 8 * n), ss = sext(s & mask, 8 * n);
					switch (opc) {
					case 0: nv = old + s; break;
					case 1: nv = old & ~s; break;
					case 2: nv = old ^ s; break;
					case 3: nv = old | s; break;
					case 4: nv = so > ss ? old : s; break;
					case 5: nv = so < ss ? old : s; break;
					case 6: nv = (old & mask) > (s & mask) ? old : s; break;
					default: nv = (old & mask) < (s & mask) ? old : s; break;
					}
				}
				if (hp) {
					if (!hcas(hp, n, &old, nv)) goto again;
				} else mem_wr(c, addr, n, nv, 0);
				SX(c, rt, old & mask);
				return;
			}
			undef(c);
		}
		/* unscaled / pre / post / unprivileged */
		int mode = BITS(insn, 11, 10);
		s64 off = sext(BITS(insn, 20, 12), 9);
		u64 base = XS(c, rn);
		u64 addr = mode == 1 ? base : base + off;
		ldst_reg(c, insn, addr, rt, 0);
		if (mode == 1 || mode == 3) SXS(c, rn, base + off);
		return;
	}
	undef(c);
}

/* ---------- data processing ---------- */

static void exec_dp_imm(struct cpu *c, u32 insn)
{
	int sf = BIT(insn, 31), rd = BITS(insn, 4, 0), rn = BITS(insn, 9, 5);
	int op = BITS(insn, 25, 23);
	switch (op) {
	case 0: case 1: {	/* ADR/ADRP */
		u64 imm = (BITS(insn, 23, 5) << 2) | BITS(insn, 30, 29);
		imm = sext(imm, 21);
		if (BIT(insn, 31))
			SX(c, rd, (c->pc & ~0xfffull) + (imm << 12));
		else
			SX(c, rd, c->pc + imm);
		return;
	}
	case 2: {		/* add/sub imm */
		u64 imm = BITS(insn, 21, 10);
		if (BIT(insn, 22)) imm <<= 12;
		int sub = BIT(insn, 30), s = BIT(insn, 29);
		u64 a = XS(c, rn);
		u64 r = sub ? add_flags(c, a, ~imm, 1, sf, s) : add_flags(c, a, imm, 0, sf, s);
		if (!sf) r = (u32)r;
		if (s) SX(c, rd, r); else SXS(c, rd, r);
		return;
	}
	case 4: {		/* logical imm */
		u64 wm, tm;
		if (!decode_bitmasks(BIT(insn, 22), BITS(insn, 15, 10), BITS(insn, 21, 16), sf, &wm, &tm, 1))
			undef(c);
		u64 a = X(c, rn), r;
		int opc = BITS(insn, 30, 29);
		switch (opc) {
		case 0: r = a & wm; break;
		case 1: r = a | wm; break;
		case 2: r = a ^ wm; break;
		default: r = a & wm; break;
		}
		if (!sf) r = (u32)r;
		if (opc == 3) { logic_flags(c, r, sf); SX(c, rd, r); }
		else SXS(c, rd, r);
		return;
	}
	case 5: {		/* move wide */
		int opc = BITS(insn, 30, 29), hw = BITS(insn, 22, 21);
		u64 imm = (u64)BITS(insn, 20, 5) << (16 * hw);
		u64 r;
		if (opc == 0) r = ~imm;
		else if (opc == 2) r = imm;
		else if (opc == 3) r = (X(c, rd) & ~(0xffffull << (16 * hw))) | imm;
		else { undef(c); return; }
		if (!sf) r = (u32)r;
		SX(c, rd, r);
		return;
	}
	case 6: {		/* bitfield */
		int opc = BITS(insn, 30, 29);
		int immr = BITS(insn, 21, 16), imms = BITS(insn, 15, 10);
		u64 wm, tm;
		if (!decode_bitmasks(BIT(insn, 22), imms, immr, sf, &wm, &tm, 0)) undef(c);
		int w = sf ? 64 : 32;
		u64 src = X(c, rn);
		u64 dst = opc == 1 ? X(c, rd) : 0;
		u64 bot = (dst & ~wm) | (ror64(src, immr, w) & wm);
		u64 top;
		if (opc == 0) {
			int sbit = (src >> imms) & 1;
			top = sbit ? ~0ull : 0;
		} else top = dst;
		if (opc == 2) top = 0;
		u64 r = (top & ~tm) | (bot & tm);
		if (!sf) r = (u32)r;
		SX(c, rd, r);
		return;
	}
	case 7: {		/* EXTR */
		int rm = BITS(insn, 20, 16), lsb = BITS(insn, 15, 10);
		u64 hi = X(c, rn), lo = X(c, rm), r;
		if (sf) r = lsb ? (lo >> lsb) | (hi << (64 - lsb)) : lo;
		else {
			u64 cat = ((u64)(u32)hi << 32) | (u32)lo;
			r = (u32)(cat >> lsb);
		}
		SX(c, rd, r);
		return;
	}
	}
	undef(c);
}

static void exec_dp_reg(struct cpu *c, u32 insn)
{
	int sf = BIT(insn, 31), rd = BITS(insn, 4, 0), rn = BITS(insn, 9, 5);
	int rm = BITS(insn, 20, 16);
	int op1 = BIT(insn, 28), op2 = BITS(insn, 24, 21);

	if (!op1) {
		if (!BIT(insn, 24)) {	/* logical shifted */
			int opc = BITS(insn, 30, 29), nbit = BIT(insn, 21);
			u64 b = shift_reg(X(c, rm), BITS(insn, 23, 22), BITS(insn, 15, 10), sf);
			if (nbit) b = ~b;
			u64 a = X(c, rn), r;
			switch (opc) {
			case 0: case 3: r = a & b; break;
			case 1: r = a | b; break;
			default: r = a ^ b; break;
			}
			if (!sf) r = (u32)r;
			if (opc == 3) logic_flags(c, r, sf);
			SX(c, rd, r);
			return;
		}
		/* add/sub shifted or extended */
		int sub = BIT(insn, 30), s = BIT(insn, 29);
		u64 a, b;
		if (BIT(insn, 21)) {	/* extended */
			a = XS(c, rn);
			b = extend_reg(X(c, rm), BITS(insn, 15, 13), BITS(insn, 12, 10));
		} else {
			a = X(c, rn);
			b = shift_reg(X(c, rm), BITS(insn, 23, 22), BITS(insn, 15, 10), sf);
		}
		u64 r = sub ? add_flags(c, a, ~b, 1, sf, s) : add_flags(c, a, b, 0, sf, s);
		if (!sf) r = (u32)r;
		if (BIT(insn, 21) && !s) SXS(c, rd, r);
		else SX(c, rd, r);
		return;
	}

	switch (op2) {
	case 0: {		/* ADC/SBC */
		if (BITS(insn, 14, 10) == 1 && BITS(insn, 31, 29) == 5 && !BIT(insn, 4)) {	/* RMIF */
			int sh = BITS(insn, 20, 15);
			u64 v = X(c, rn);
			u32 f = (u32)(sh ? v >> sh | v << (64 - sh) : v) << 28, m = BITS(insn, 3, 0) << 28;
			c->nzcv = (c->nzcv & ~m) | (f & m);
			return;
		}
		if ((insn & 0xffffbc1f) == 0x3a00080d) {	/* SETF8, SETF16: C stays */
			int top = BIT(insn, 14) ? 15 : 7;
			u32 v = (u32)X(c, rn);
			c->nzcv = (c->nzcv & 0x20000000) | BIT(v, top) << 31 | (u32)!(v << (31 - top)) << 30 | (BIT(v, top + 1) ^ BIT(v, top)) << 28;
			return;
		}
		if (BITS(insn, 15, 10)) undef(c);
		int sub = BIT(insn, 30), s = BIT(insn, 29);
		u64 b = X(c, rm);
		if (sub) b = ~b;
		u64 r = add_flags(c, X(c, rn), b, BIT(c->nzcv, 29), sf, s);
		if (!sf) r = (u32)r;
		SX(c, rd, r);
		return;
	}
	case 2: {		/* CCMN/CCMP */
		int sub = BIT(insn, 30);
		u64 b = BIT(insn, 11) ? (u64)rm : X(c, rm);
		if (cond_holds(c, BITS(insn, 15, 12))) {
			if (sub) add_flags(c, X(c, rn), ~b, 1, sf, 1);
			else add_flags(c, X(c, rn), b, 0, sf, 1);
		} else {
			c->nzcv = (u32)BITS(insn, 3, 0) << 28;
		}
		return;
	}
	case 4: {		/* conditional select */
		int op = BIT(insn, 30), o2 = BIT(insn, 10);
		u64 r;
		if (cond_holds(c, BITS(insn, 15, 12))) r = X(c, rn);
		else {
			r = X(c, rm);
			if (op) r = ~r;
			if (o2) r++;
		}
		if (!sf) r = (u32)r;
		SX(c, rd, r);
		return;
	}
	case 6:
		if (BIT(insn, 30) && BITS(insn, 20, 16) == 1) {	/* PAC*, AUT*, XPAC*: pointers carry no PAC */
			return;
		}
		if (BIT(insn, 30)) {	/* 1 source */
			int opc = BITS(insn, 15, 10);
			u64 a = X(c, rn), r = 0;
			switch (opc) {
			case 0:	/* RBIT */
				for (int i = 0; i < (sf ? 64 : 32); i++)
					if ((a >> i) & 1) r |= 1ull << ((sf ? 63 : 31) - i);
				break;
			case 1:	/* REV16 */
				r = ((a & 0x00ff00ff00ff00ffull) << 8) | ((a >> 8) & 0x00ff00ff00ff00ffull);
				break;
			case 2:	/* REV32 / REV (w) */
				r = ((u64)__builtin_bswap32(a >> 32) << 32) | __builtin_bswap32(a);
				break;
			case 3:
				r = __builtin_bswap64(a);
				break;
			case 4:	/* CLZ */
				if (sf) r = a ? __builtin_clzll(a) : 64;
				else r = (u32)a ? __builtin_clz((u32)a) : 32;
				break;
			case 5: {	/* CLS */
				if (sf) { u64 t = a ^ (u64)((s64)a >> 1); t &= ~(1ull << 63);
					r = t ? __builtin_clzll(t) - 1 : 63; }
				else { u32 t = (u32)a ^ (u32)((s32)a >> 1); t &= 0x7fffffff;
					r = t ? __builtin_clz(t) - 1 : 31; }
				break;
			}
			default:
				undef(c);
			}
			if (!sf) r = (u32)r;
			SX(c, rd, r);
			return;
		} else {		/* 2 source */
			int opc = BITS(insn, 15, 10);
			u64 a = X(c, rn), b = X(c, rm), r;
			switch (opc) {
			case 2:	/* UDIV */
				if (sf) r = b ? a / b : 0;
				else r = (u32)b ? (u32)a / (u32)b : 0;
				break;
			case 3:	/* SDIV */
				if (sf) {
					if (!b) r = 0;
					else if ((s64)a == INT64_MIN && (s64)b == -1) r = a;
					else r = (s64)a / (s64)b;
				} else {
					s32 x = a, y = b;
					if (!y) r = 0;
					else if (x == INT32_MIN && y == -1) r = (u32)x;
					else r = (u32)(x / y);
				}
				break;
			case 8: case 9: case 10: case 11:
				r = shift_reg(a, opc - 8, (int)(b & (sf ? 63 : 31)), sf);
				break;
			default:
				if (opc >= 16 && opc < 24) {	/* CRC32 */
					int sz = 1 << (opc & 3);
					u32 poly = (opc & 4) ? 0x82f63b78 : 0xedb88320;
					u32 crc = a;
					for (int i = 0; i < sz * 8; i++) {
						int bit = ((crc ^ (b >> i)) & 1);
						crc >>= 1;
						if (bit) crc ^= poly;
					}
					r = crc;
					break;
				}
				undef(c);
				return;
			}
			if (!sf) r = (u32)r;
			SX(c, rd, r);
			return;
		}
	default:
		if (op2 >= 8) {		/* 3 source */
			int op31 = BITS(insn, 23, 21), o0 = BIT(insn, 15), ra = BITS(insn, 14, 10);
			u64 a = X(c, rn), b = X(c, rm), acc = X(c, ra), r;
			switch (op31) {
			case 0:
				r = o0 ? acc - a * b : acc + a * b;
				if (!sf) r = (u32)r;
				break;
			case 1: {	/* SMADDL/SMSUBL */
				s64 p = (s64)(s32)a * (s64)(s32)b;
				r = o0 ? acc - p : acc + p;
				break;
			}
			case 5: {
				u64 p = (u64)(u32)a * (u32)b;
				r = o0 ? acc - p : acc + p;
				break;
			}
			case 2: {	/* SMULH */
				u64 hi, lo;
				umul128(a, b, &hi, &lo);
				if ((s64)a < 0) hi -= b;
				if ((s64)b < 0) hi -= a;
				r = hi;
				break;
			}
			case 6: {
				u64 hi, lo;
				umul128(a, b, &hi, &lo);
				r = hi;
				break;
			}
			default:
				undef(c);
				return;
			}
			SX(c, rd, r);
			return;
		}
	}
	undef(c);
}

/* ---------- branches, exceptions, system ---------- */

static int exec_branch(struct cpu *c, u32 insn)
{
	/* returns 1 if pc was set */
	if ((insn & 0x7c000000) == 0x14000000) {	/* B/BL */
		if (BIT(insn, 31)) c->x[30] = c->pc + 4;
		c->pc += sext(BITS(insn, 25, 0), 26) << 2;
		return 1;
	}
	if ((insn & 0x7e000000) == 0x34000000) {	/* CBZ/CBNZ */
		u64 v = X(c, BITS(insn, 4, 0));
		if (!BIT(insn, 31)) v = (u32)v;
		if ((v == 0) != BIT(insn, 24)) {
			c->pc += sext(BITS(insn, 23, 5), 19) << 2;
			return 1;
		}
		return 0;
	}
	if ((insn & 0x7e000000) == 0x36000000) {	/* TBZ/TBNZ */
		int b = (BIT(insn, 31) << 5) | BITS(insn, 23, 19);
		int bit = (X(c, BITS(insn, 4, 0)) >> b) & 1;
		if (bit == BIT(insn, 24)) {
			c->pc += sext(BITS(insn, 18, 5), 14) << 2;
			return 1;
		}
		return 0;
	}
	if ((insn & 0xff000010) == 0x54000000) {	/* B.cond */
		if (cond_holds(c, BITS(insn, 3, 0))) {
			c->pc += sext(BITS(insn, 23, 5), 19) << 2;
			return 1;
		}
		return 0;
	}
	if ((insn & 0xff000000) == 0xd4000000) {	/* exception gen */
		int opc = BITS(insn, 23, 21), ll = BITS(insn, 1, 0);
		u32 imm = BITS(insn, 20, 5);
		if (opc == 0 && ll == 1) {	/* SVC */
			if (c->user) { c->pc += 4; c->m->svc(c, imm); return 1; }
			c->pc += 4;
			raise_exc(c, 0x15, imm, 0, 0);
		}
		if (opc == 0 && (ll == 2 || ll == 3)) {	/* HVC/SMC: undefined w/o EL2/3 */
			if (!c->user && c->m->svc) {
				c->pc += 4;
				c->m->svc(c, 0x10000 | imm);	/* PSCI hook */
				return 1;
			}
			undef(c);
		}
		if (opc == 1) raise_exc(c, 0x3c, imm, 0, 0);	/* BRK */
		undef(c);
	}
	if ((insn & 0xfe000000) == 0xd6000000) {	/* unconditional branch reg */
		int opc = BITS(insn, 24, 21), rn = BITS(insn, 9, 5);
		if (opc == 4 && rn == 31) {	/* ERET */
			if (c->el == 0) undef(c);
			u64 elr = c->elr;
			pstate_set(c, c->spsr);
			c->pc = elr;
			c->excl_valid = 0;
			return 1;
		}
		if (opc == 4 && rn == 31) goto eret;
		if ((opc == 8 || opc == 9) || BITS(insn, 15, 11) == 1) {	/* BRAA/BLRAA/RETAA/ERETAA...: no PAC */
			opc &= 7;
			if (opc == 4) goto eret;
		}
		u64 t = X(c, rn);
		if (opc == 1) c->x[30] = c->pc + 4;
		else if (opc != 0 && opc != 2) undef(c);
		c->pc = t;
		return 1;
	eret:
		if (c->el == 0) undef(c);
		{
			u64 elr = c->elr;
			pstate_set(c, c->spsr);
			c->pc = elr;
			c->excl_valid = 0;
		}
		return 1;
	}
	if ((insn & 0xffc00000) == 0xd5000000) {	/* system */
		int l = BIT(insn, 21), op0 = BITS(insn, 20, 19);
		int crn = BITS(insn, 15, 12), op1 = BITS(insn, 18, 16), op2 = BITS(insn, 7, 5);
		int rt = BITS(insn, 4, 0);
		if (op0 == 0 && !l) {
			if (crn == 2) {	/* hints */
				int h = (BITS(insn, 11, 8) << 3) | op2;
				if (h == 3 && !c->user) { c->pc += 4; if (c->m->wfi) c->m->wfi(c); return 1; }
				return 0;
			}
			if (crn == 3) {	/* barriers */
				if (op2 == 2) c->excl_valid = 0;
				else if (smp_on) __sync_synchronize();
				return 0;
			}
			if (crn == 4) {	/* MSR imm */
				int crm = BITS(insn, 11, 8);
				if (op1 == 0 && op2 < 3) {	/* CFINV, XAFLAG, AXFLAG */
					u32 f = c->nzcv, n = f >> 31, z = BIT(f, 30), cy = BIT(f, 29), v = BIT(f, 28);
					if (op2 == 0) c->nzcv = f ^ 0x20000000;
					else if (op2 == 1) c->nzcv = (!cy & !z) << 31 | (z & cy) << 30 | (cy | z) << 29 | (!cy & z) << 28;
					else c->nzcv = (z | v) << 30 | (cy & !v) << 29;
					(void)n;
					return 0;
				}
				if (op1 == 3 && op2 == 6) { c->daif |= crm << 6; return 0; }
				if (op1 == 3 && op2 == 7) { c->daif &= ~(crm << 6); return 0; }
				if (op1 == 0 && op2 == 5) { c->spsel = crm & 1; return 0; }
				if (op1 == 0 && op2 == 4) { c->pan = crm & 1; return 0; }	/* PAN */
				if (op1 == 0 && op2 == 3) return 0;	/* UAO */
				return 0;
			}
			undef(c);
		}
		if (op0 == 1) {
			if (l) undef(c);
			sys_insn(c, insn);
			return 0;
		}
		u32 key = BITS(insn, 20, 5);
		if (c->el == 0 && !(op0 == 3 && op1 == 3)) {
			/* EL0 access only to op1==3 regs (and a few more) */
			undef(c);
		}
		if (l) SX(c, rt, sysreg_read(c, key));
		else sysreg_write(c, key, X(c, rt));
		return 0;
	}
	undef(c);
	return 0;
}

/* ---------- main loop ---------- */

void cpu_reset(struct cpu *c)
{
	memset(c->x, 0, sizeof c->x);
	c->pc = 0;
	c->el = 1;
	c->spsel = 1;
	c->daif = 0x3c0;
	c->sctlr = 0x30d00800;
	tlb_flush(c);
}

static inline u32 fetch(struct cpu *c)
{
	u64 tag = c->pc >> 12;
	if (tag != c->fetch_tag || c->el != c->fetch_el) {
		c->fetch_page = mem_host(c, c->pc & ~0xfffull, ACC_X, 0);
		c->fetch_tag = tag;
		c->fetch_el = c->el;
	}
	u32 v;
	memcpy(&v, c->fetch_page + (c->pc & 0xfff), 4);
	return v;
}

void interp_one(struct cpu *c, u32 insn)
{
	c->cur_insn = insn;
	u32 op0 = BITS(insn, 28, 25);
	switch (op0) {
	case 8: case 9:
		exec_dp_imm(c, insn);
		break;
	case 10: case 11:
		if (exec_branch(c, insn)) return;
		break;
	case 4: case 6: case 12: case 14:
		exec_ldst(c, insn);
		break;
	case 5: case 13:
		exec_dp_reg(c, insn);
		break;
	case 7: case 15:
		fp_check(c);
		if (!simd_exec(c, insn)) undef(c);
		break;
	default:
		undef(c);
	}
	c->pc += 4;
}

u32 fetch_insn(struct cpu *c, u64 va)
{
	u32 v;
	memcpy(&v, mem_host(c, va, ACC_X, 0), 4);
	return v;
}

static void step(struct cpu *c)
{
	if (c->pc & 3) raise_exc(c, 0x22, 0, c->pc, 1);
	u32 insn = fetch(c);
	if (c->trace && c->pc >= c->trace_lo && c->pc < c->trace_hi) {
		fprintf(stderr, "PC=%016llx NZCV=%x\n", (unsigned long long)c->pc, c->nzcv >> 28);
		for (int i = 0; i < 31; i++)
			fprintf(stderr, "X%02d=%016llx\n", i, (unsigned long long)c->x[i]);
		for (int i = 0; i < 32; i++)
			fprintf(stderr, "V%02d=%016llx:%016llx\n", i,
			    (unsigned long long)c->v[i].d[1], (unsigned long long)c->v[i].d[0]);
	}
	interp_one(c, insn);
}

void cpu_run(struct cpu *c, u64 steps)
{
	u64 end = c->icount + steps;
	_setjmp(c->jb);		/* not setjmp: that brings back an old signal mask on Darwin */
	if (c->jit) jit_unlock_cpu(c);
	/* exceptions longjmp here with pc pointing at the vector */
	c->fetch_tag = ~0ull;
	if (c->jit) {
		jit_loop(c, end);
		return;
	}
	while (c->icount < end && !c->halted) {
		if (c->rq_posted != c->rq_done) smp_service(c);
		if (!c->user && (c->daif & 0xc0) != 0xc0)
			cpu_check_irq(c);
		if (c->events && c->m->event) { c->events = 0; c->m->event(c); }
		for (int i = 0; i < 256; i++) {
			c->icount++;
			step(c);
		}
	}
}
