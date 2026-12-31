/* Copyright (c) 2026 Jonathan McAvin (Vali), SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
// a64x - A64 to x86-64 block translator, user mode.
//
// struct cpu is addressed from rbp (cpu + BIAS, so SP_EL0 and x0-x29 take a disp8).
// Inside a block, guest registers live in host registers once used (rbx, rsi, rdi,
// r8-r11) and go back to struct cpu at exits, calls and cold paths. Guest memory is
// host memory at a fixed offset in r15, checked against a limit when the harness has
// one (user.c), unchecked when guest addresses are host addresses (PDPolyglot). Stores
// look at a page map in r14 first: pages with translated code, and the page below
// each, send the store to the interpreter, so a write to code ends the block and the
// dispatcher flushes. Scalar FP and the common AdvSIMD moves run on SSE, with NaN
// results redone by the interpreter. Anything without a translation runs through
// interp_one(), so the interpreter defines semantics.
// System mode keeps the interpreter: it needs the softmmu TLB this backend leaves out.
//
// Switches, for bisecting: A64X_NOJIT (in user.c), A64X_JITCHECK (run every block on
// the interpreter too and compare), A64X_JITFUZZ=n[:seed], A64X_JITSTATS, A64X_JITDUMP=file,
// A64X_NOCHAIN, A64X_NOSUPER, A64X_NOFUSE, A64X_NORA, A64X_NOFP, A64X_NOFMA,
// A64X_NOLZCNT, A64X_MAXINSN=n, A64X_CODEKB=n.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <sys/mman.h>
#include <signal.h>
#include <unistd.h>
#include <pthread.h>
#include <sched.h>
#include <sys/wait.h>
#include "a64.h"

#if defined(__x86_64__)
#include <cpuid.h>

// The harness's guest window: host = gbase + va, va < gsize. gsize 0 means guest
// addresses are host addresses with no limit.
extern u8 *user_gbase;
extern u64 user_gsize;

#define MAX_INSNS 64

enum { RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
enum { CC_O = 0, CC_NO, CC_B, CC_AE, CC_E, CC_NE, CC_BE, CC_A, CC_S, CC_NS, CC_P, CC_NP, CC_L, CC_GE, CC_LE, CC_G };
enum { A_ADD, A_OR, A_ADC, A_SBB, A_AND, A_SUB, A_XOR, A_CMP };
enum { S_ROL = 0, S_ROR = 1, S_SHL = 4, S_SHR = 5, S_SAR = 7 };

static u8 *code_buf, *code_ptr, *code_end, *code_base;
static size_t code_size = 64u << 20;
static u8 *E;
static int jit_fail;

// ---------- byte emitter ----------

static void b1(u32 v) { if (E >= code_end) { jit_fail = 1; return; } *E++ = v; }
static void b2(u32 v) { b1(v); b1(v >> 8); }
static void b4(u32 v) { b2(v); b2(v >> 16); }
static void b8(u64 v) { b4(v); b4(v >> 32); }

// operand: a register, or memory at [base + index * scale + disp]
struct op { int mem, reg, base, index, scale; s32 disp; };
static struct op R(int r) { return (struct op){ 0, r, 0, -1, 1, 0 }; }
static struct op M(int base, s32 d) { return (struct op){ 1, 0, base, -1, 1, d }; }
static struct op MX(int base, int index, int scale, s32 d) { return (struct op){ 1, 0, base, index, scale, d }; }

enum { W = 1, P66 = 2, PF2 = 4, PF3 = 8, BYTE = 16 };

// one instruction: prefixes, REX, opcode (1 to 3 bytes, high byte first), modrm, sib, disp
static void enc(int fl, u32 opc, int reg, struct op m)
{
	if (fl & P66) b1(0x66);
	if (fl & PF2) b1(0xf2);
	if (fl & PF3) b1(0xf3);
	int rex = (fl & W ? 8 : 0) | (reg & 8 ? 4 : 0);
	if (m.mem) { if (m.index >= 0 && (m.index & 8)) rex |= 2; if (m.base & 8) rex |= 1; }
	else if (m.reg & 8) rex |= 1;
	// byte ops on sil/dil/spl/bpl need a REX to not mean ah/ch/dh/bh
	int force = (fl & BYTE) && ((reg >= 4 && reg < 8) || (!m.mem && m.reg >= 4 && m.reg < 8));
	if (rex || force) b1(0x40 | rex);
	if (opc > 0xffff) b1(opc >> 16);
	if (opc > 0xff) b1(opc >> 8);
	b1(opc);
	reg &= 7;
	if (!m.mem) { b1(0xc0 | reg << 3 | (m.reg & 7)); return; }
	int base = m.base & 7, mod;
	s32 d = m.disp;
	if (d == 0 && base != 5) mod = 0;	// rbp and r13 always take a displacement
	else if (d >= -128 && d < 128) mod = 1;
	else mod = 2;
	if (m.index >= 0 || base == 4) {	// rsp and r12 bases need a sib
		int idx = m.index >= 0 ? m.index & 7 : 4;
		int ss = m.scale == 8 ? 3 : m.scale == 4 ? 2 : m.scale == 2 ? 1 : 0;
		b1(mod << 6 | reg << 3 | 4);
		b1(ss << 6 | idx << 3 | base);
	} else b1(mod << 6 | reg << 3 | base);
	if (mod == 1) b1(d); else if (mod == 2) b4(d);
}

static int fits8(s64 v) { return v >= -128 && v < 128; }
static int fits32(s64 v) { return v >= INT32_MIN && v <= INT32_MAX; }

static void alu_rr(int w, int op, int d, int s) { enc(w, op << 3 | 1, s, R(d)); }
static void alu_rm(int w, int op, int d, struct op m) { enc(w, op << 3 | 3, d, m); }
static void alu_ri(int w, int op, int d, s32 v)
{
	if (fits8(v)) { enc(w, 0x83, op, R(d)); b1(v); }
	else { enc(w, 0x81, op, R(d)); b4(v); }
}
static void alu_mi(int w, int op, struct op m, s32 v)
{
	if (fits8(v)) { enc(w, 0x83, op, m); b1(v); }
	else { enc(w, 0x81, op, m); b4(v); }
}
static void mov_rr(int w, int d, int s) { if (d != s || !w) enc(w, 0x89, s, R(d)); }
static void ld(int w, int d, struct op m) { enc(w, 0x8b, d, m); }
static void st(int w, struct op m, int s) { enc(w, 0x89, s, m); }
// never xor: these keep the host flags
static void movi(int r, u64 v)
{
	if (v <= 0xffffffffull) { if (r & 8) b1(0x41); b1(0xb8 + (r & 7)); b4(v); }
	else if (fits32((s64)v)) { enc(W, 0xc7, 0, R(r)); b4(v); }
	else { b1(0x48 | (r & 8 ? 1 : 0)); b1(0xb8 + (r & 7)); b8(v); }
}
static void sti64(struct op m, u64 v)	// clobbers rax when v needs 64 bits
{
	if (fits32((s64)v)) { enc(W, 0xc7, 0, m); b4(v); }
	else { movi(RAX, v); st(W, m, RAX); }
}
static void sti32(struct op m, u32 v) { enc(0, 0xc7, 0, m); b4(v); }
static void sh_ri(int w, int op, int r, int n) { if (n) { enc(w, 0xc1, op, R(r)); b1(n); } }
static void sh_cl(int w, int op, int r) { enc(w, 0xd3, op, R(r)); }
static void not_r(int w, int r) { enc(w, 0xf7, 2, R(r)); }
static void neg_r(int w, int r) { enc(w, 0xf7, 3, R(r)); }
static void lea(int w, int d, struct op m) { enc(w, 0x8d, d, m); }
static void cmov(int w, int cc, int d, int s) { enc(w, 0x0f40 | cc, d, R(s)); }
static u8 *jcc(int cc) { b1(0x0f); b1(0x80 | cc); b4(0); return E - 4; }
static u8 *jmp(void) { b1(0xe9); b4(0); return E - 4; }
static void patch(u8 *slot, u8 *to) { if (slot) { s32 r = (s32)(to - (slot + 4)); memcpy(slot, &r, 4); } }
static void jmp_to(u8 *to) { patch(jmp(), to); }
static void call_abs(void *fn) { movi(RAX, (u64)(uintptr_t)fn); enc(0, 0xff, 2, R(RAX)); }

// ---------- guest state ----------

// rbp = cpu + BIAS: SP_EL0 and x0-x29 sit in the disp8 range
#define BIAS 128
_Static_assert(offsetof(struct cpu, sp) == 0, "sp first");
_Static_assert(offsetof(struct cpu, x) + 29 * 8 - BIAS < 128, "BIAS");
#define XOFF(r) ((int)offsetof(struct cpu, x) + 8 * (r))
#define SPOFF ((int)offsetof(struct cpu, sp))
#define PCOFF ((int)offsetof(struct cpu, pc))
#define NZCVOFF ((int)offsetof(struct cpu, nzcv))
#define BUDOFF ((int)offsetof(struct cpu, jit_budget))
#define LASTOFF ((int)offsetof(struct cpu, jit_last_exit))
#define DIRTYOFF ((int)offsetof(struct cpu, jit_dirty))
#define ICOFF ((int)offsetof(struct cpu, icount))
#define VOFF(r) ((int)offsetof(struct cpu, v) + 16 * (r))
#define EXADDR ((int)offsetof(struct cpu, excl_addr))
#define EXVALID ((int)offsetof(struct cpu, excl_valid))
#define EXVAL ((int)offsetof(struct cpu, excl_val))
#define JCXOFF ((int)offsetof(struct cpu, jcx))
#define SVCOFF ((int)offsetof(struct cpu, svc_exit))

static struct op C(int off) { return M(RBP, off - BIAS); }
static struct op gslot(int g) { return C(g == 31 ? SPOFF : XOFF(g)); }

// ---------- guest register cache ----------

// Inside a block, guest registers (31 = SP) live in host registers once used, and go
// back to struct cpu at exits and before calls. rax, rcx and rdx stay scratch. Only
// flag-free moves are emitted here, so the host flags survive a load or an eviction.
static const u8 pool[] = { RBX, RSI, RDI, R8, R9, R10, R11 };
#define NPOOL ((int)sizeof pool)
struct ra { s8 g2h[32], h2g[16]; u32 dirty; };
static struct ra ra;
static u32 hpinned, hlru[16], ra_tick;
static int ra_off;	// A64X_NORA: every guest register access goes to memory

static void ra_reset(void) { memset(ra.g2h, -1, sizeof ra.g2h); memset(ra.h2g, -1, sizeof ra.h2g); ra.dirty = 0; }
static int ra_alloc(int g)
{
	int best = -1;
	for (int i = 0; i < NPOOL && best < 0; i++) if (ra.h2g[pool[i]] < 0) best = pool[i];
	if (best < 0) {
		u32 bt = ~0u;
		for (int i = 0; i < NPOOL; i++) {
			int h = pool[i];
			if (!(hpinned >> h & 1) && hlru[h] < bt) { bt = hlru[h]; best = h; }
		}
		int o = ra.h2g[best];
		if (ra.dirty >> o & 1) st(W, gslot(o), best);
		ra.dirty &= ~(1u << o);
		ra.g2h[o] = -1;
	}
	ra.h2g[best] = g;
	ra.g2h[g] = best;
	return best;
}
// host register holding guest g, loaded on first use
static int ra_get(int g)
{
	int h = ra.g2h[g];
	if (h < 0) { h = ra_alloc(g); ld(W, h, gslot(g)); }
	hpinned |= 1u << h;
	hlru[h] = ++ra_tick;
	return h;
}
// host register to write a new value of guest g into
static int ra_def(int g)
{
	int h = ra.g2h[g];
	if (h < 0) h = ra_alloc(g);
	hpinned |= 1u << h;
	hlru[h] = ++ra_tick;
	ra.dirty |= 1u << g;
	return h;
}
// write back what changed, the mapping stays (exits on one path of a branch)
static void ra_flush(void) { for (int g = 0; g < 32; g++) if (ra.dirty >> g & 1) st(W, gslot(g), ra.g2h[g]); }
// around a call: memory gets every change, then nothing cached survives
static void ra_sync(void) { ra_flush(); ra.dirty = 0; }
static void ra_drop(void) { ra_reset(); }
// cold paths: write back the changes of a snapshot, or reload one's registers
static void ra_store_snap(const struct ra *s) { for (int g = 0; g < 32; g++) if (s->dirty >> g & 1) st(W, gslot(g), s->g2h[g]); }
static void ra_load_snap(const struct ra *s) { for (int g = 0; g < 32; g++) if (s->g2h[g] >= 0) ld(W, s->g2h[g], gslot(g)); }

// load a guest register: r31 is XZR unless sp. 32-bit loads zero the top half.
static void gld(int h, int r, int sp, int sf)
{
	if (r == 31 && !sp) movi(h, 0);
	else if (ra_off) ld(sf, h, gslot(r));
	else enc(sf, 0x89, ra_get(r), R(h));	// mov h, cached
}
// store a guest register, 32-bit results are already zero-extended in h
static void gst(int h, int r, int sp)
{
	if (r == 31 && !sp) return;
	if (ra_off) st(W, gslot(r), h);
	else mov_rr(W, ra_def(r), h);
}
// set a guest register to a constant
static void gsti(int r, u64 v)
{
	if (r == 31) return;
	if (ra_off) sti64(gslot(r), v);
	else movi(ra_def(r), v);
}
// cache a register now, before code that branches and merges uses it
static void ra_pre(int r) { if (!ra_off && r != 31) ra_get(r); }
// operand for reading a guest register in place (r != 31 or sp)
static struct op gop(int r) { return ra_off ? gslot(r) : R(ra_get(r)); }
// read-modify-write in place: the cached register, marked changed
static struct op gop_rw(int r) { if (ra_off) return gslot(r); int h = ra_get(r); ra.dirty |= 1u << r; return R(h); }
static void store_pc(u64 pc) { sti64(C(PCOFF), pc); }
static void cpu_arg(void) { lea(W, RDI, M(RBP, -BIAS)); }

// ---------- flags ----------

// nzcv_tab[sub][AH * 2 + OF]: guest NZCV from LAHF's SF, ZF, CF and OF. Subtraction
// stores the inverted carry, since x86 CF is a borrow.
static u32 nzcv_tab[2][512] __attribute__((aligned(64)));
static void flags_init(void)
{
	for (int i = 0; i < 512; i++) {
		u32 ah = i >> 1, of = i & 1, n = ah >> 7 & 1, z = ah >> 6 & 1, cf = ah & 1;
		nzcv_tab[0][i] = n << 31 | z << 30 | cf << 29 | of << 28;
		nzcv_tab[1][i] = n << 31 | z << 30 | (!cf) << 29 | of << 28;
	}
}

// What the host flags hold for the next guest instruction: none, or the result of an
// add-like (C = CF) or sub-like (C = !CF) op. Only the very next instruction reads them.
enum { HF_NONE, HF_ADD, HF_SUB };
static int hf, hf_next, fuse_off, fp_off;

// guest NZCV from the host flags into c->nzcv, with flag-free instructions only, so a
// following B.cond or CSEL can still use the host flags. Clobbers rax, rcx.
static void flags_store(int sub)
{
	movi(RAX, 0);
	b1(0x9f);				// lahf
	b1(0x0f); b1(0x90); b1(0xc0);		// seto al
	b1(0x0f); b1(0xb6); b1(0xcc);		// movzx ecx, ah
	b1(0x0f); b1(0xb6); b1(0xc0);		// movzx eax, al
	lea(0, RCX, MX(RAX, RCX, 2, 0));
	ld(0, RAX, MX(R12, RCX, 4, sub ? 2048 : 0));
	st(0, C(NZCVOFF), RAX);
	hf_next = fuse_off ? HF_NONE : sub ? HF_SUB : HF_ADD;
}

// x86 condition for a guest one when the host flags are valid, else -1
static int host_cc(int cond)
{
	static const s8 sub_cc[8] = { CC_E, CC_AE, CC_S, CC_O, CC_A, CC_GE, CC_G, -1 };
	static const s8 add_cc[8] = { CC_E, CC_B, CC_S, CC_O, -1, CC_GE, CC_G, -1 };
	int cc = (hf == HF_SUB ? sub_cc : add_cc)[cond >> 1];
	if (cc < 0) return -1;
	return cond & 1 ? cc ^ 1 : cc;
}

static u16 cond_mask[16];
static void cond_init(void)
{
	for (int cond = 0; cond < 16; cond++)
		for (int f = 0; f < 16; f++) {
			int n = f >> 3 & 1, z = f >> 2 & 1, cy = f >> 1 & 1, v = f & 1, r;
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
			if (r) cond_mask[cond] |= 1 << f;
		}
}

// x86 condition code that holds when the guest condition does (cond < 14).
// Uses the host flags when valid, else tests c->nzcv. Clobbers rax, rcx.
static int cond_cc(int cond)
{
	if (hf) { int cc = host_cc(cond); if (cc >= 0) return cc; }
	if (cond < 8) {
		static const u8 bit[4] = { 0x40, 0x20, 0x80, 0x10 };	// Z C N V in the top byte
		enc(0, 0xf6, 0, C(NZCVOFF + 3)); b1(bit[cond >> 1]);	// test byte [nzcv+3], bit
		return cond & 1 ? CC_E : CC_NE;
	}
	ld(0, RAX, C(NZCVOFF));
	sh_ri(0, S_SHR, RAX, 28);
	movi(RCX, cond_mask[cond]);
	enc(0, 0x0fa3, RAX, R(RCX));	// bt ecx, eax
	return CC_B;
}

// ---------- block context ----------

static u64 cur_pc;
static u32 cur_insn;
static int cur_n;
static u64 mem_base, mem_limit;
static u8 *smap;		// store map: code pages and the page below each
static u64 smap_mask;		// nonzero: smap is indexed by page & mask (no limit)
static u64 smap_pages;
static int chain_on = 1, superblock_off, max_insns = MAX_INSNS, jit_stats, has_lzcnt;
static int jit_check;
static FILE *dump_f;	// A64X_JITDUMP=file: every block's code, for objdump
static u8 *enter_stub, *epi_stub, *exit_stub32, *exit_stub64;

// slow paths at the end of the block: one per instruction that can leave its fast path
// pre: the register cache when the fast path leaves, post: when it rejoins at back
struct cold { u8 *slot[6]; int ns; u8 *back; u64 pc; u32 insn; int n, kind; struct ra pre, post; };
enum { K_INTERP, K_DIRTY, K_BUDGET };
#define MAX_COLD (MAX_INSNS * 2 + 8)
static struct cold colds[MAX_COLD];
static int ncold;
static struct { u8 *imm; int n; } icfix[MAX_COLD + MAX_INSNS];
static int nicfix;

static struct cold *cold_new(int kind)
{
	if (ncold >= MAX_COLD) { jit_fail = 1; ncold = 0; }
	struct cold *k = &colds[ncold++];
	k->ns = 0; k->back = NULL; k->pc = cur_pc; k->insn = cur_insn; k->n = cur_n; k->kind = kind;
	return k;
}
static void cold_jcc(struct cold *k, int cc)
{
	if (!k->ns) k->pre = ra;
	if (k->ns < 6) k->slot[k->ns++] = jcc(cc); else jit_fail = 1;
}
static void cold_back(struct cold *k) { k->back = E; k->post = ra; }

// remaining instructions of the block are not run: take them back off the icount
static void ic_giveback(int n)
{
	enc(W, 0x81, A_SUB, C(ICOFF));
	icfix[nicfix].imm = E; icfix[nicfix++].n = n; b4(0);
}

// ---------- exits ----------

static void exit_epi(void) { jmp_to(epi_stub); }
static void exit_plain(void) { ra_flush(); exit_epi(); }

// direct exit: a jmp that chaining patches, then the pc and a call to the exit stub,
// which finds the jmp from its return address
static void exit_direct(u64 target)
{
	if (!chain_on) { store_pc(target); exit_plain(); return; }
	ra_flush();
	while (((uintptr_t)E + 1) & 3) b1(0x90);	// patched while other threads run it: one aligned write
	b1(0xe9); b4(0);
	if (target <= 0xffffffffull) { b1(0xb8); b4(target); b1(0xe8); b4((u32)(exit_stub32 - (E + 4))); }
	else { b1(0x48); b1(0xb8); b8(target); b1(0xe8); b4((u32)(exit_stub64 - (E + 4))); }
}

// indirect exit: target in rax, already in c->pc. Probe the jump cache.
#define JC_N 8192
struct jcent { u64 va; u8 *body; };	// each CPU has its own, so an entry is never half written
static void exit_indirect(void)
{
	ra_flush();
	if (chain_on) {
		mov_rr(0, RCX, RAX);
		sh_ri(0, S_SHR, RCX, 2);
		alu_ri(0, A_AND, RCX, JC_N - 1);
		sh_ri(0, S_SHL, RCX, 4);
		alu_rm(W, A_CMP, RAX, MX(R13, RCX, 1, 0));
		u8 *miss = jcc(CC_NE);
		enc(0, 0xff, 4, MX(R13, RCX, 1, 8));	// jmp [r13 + rcx + 8]
		patch(miss, E);
	}
	exit_plain();
}

// ---------- helpers called from translated code ----------

static u64 nfallback, fb_h12[4096];
static u32 fb_ex[4096];
static void interp_counted(struct cpu *c, u32 insn)
{
	nfallback++;
	fb_h12[insn >> 20]++; fb_ex[insn >> 20] = insn;
	interp_one(c, insn);
}
static void emit_interp_raw(u64 pc, u32 insn)
{
	store_pc(pc);
	cpu_arg();
	movi(RSI, insn);
	call_abs(jit_stats ? (void *)interp_counted : (void *)interp_one);
}
static void emit_interp(u64 pc, u32 insn) { ra_sync(); emit_interp_raw(pc, insn); ra_drop(); }

static u64 h_rbit(u64 a, int sf)
{
	u64 r = 0;
	for (int i = 0; i < 64; i++) r |= (a >> i & 1) << (63 - i);
	return sf ? r : r >> 32;
}
static u64 h_rev16(u64 a, int sf)
{
	u64 r = (a & 0x00ff00ff00ff00ffull) << 8 | (a >> 8 & 0x00ff00ff00ff00ffull);
	return sf ? r : (u32)r;
}
static u64 h_cls(u64 a, int sf)
{
	if (!sf) { s32 x = (s32)a; u32 y = (u32)(x ^ (x >> 1)); return y ? __builtin_clz(y) - 1 : 31; }
	u64 y = a ^ (u64)((s64)a >> 1);
	return y ? __builtin_clzll(y) - 1 : 63;
}
static u64 jx_cnt(struct cpu *c) { return c->m->counter ? c->m->counter(c) : c->icount; }

// rax = helper(Rn, sf)
static void pure_call(void *fn, int rn, int sf)
{
	ra_sync();
	gld(RDI, rn, 0, sf);
	movi(RSI, sf);
	call_abs(fn);
	ra_drop();
}

// ---------- memory ----------

// Every host instruction that touches guest memory, in code order: when it faults, this
// says which guest instruction that is and which guest registers only live in the host's
struct access { u32 at; u8 dirty; s8 g[7]; u64 pc; };
static struct access *accs;
static u32 naccs, maxaccs;
static void note_access(void)
{
	if (!accs) return;
	if (naccs >= maxaccs) { jit_fail = 1; return; }
	struct access *a = &accs[naccs];
	a->at = (u32)(E - code_buf);
	a->pc = cur_pc;
	a->dirty = 0;
	for (int i = 0; i < NPOOL; i++) {
		int g = ra.h2g[pool[i]];
		a->g[i] = g;
		if (g >= 0 && (ra.dirty >> g & 1)) a->dirty |= 1 << i;
	}
	naccs++;
}

// host address of the guest address in rax, the instruction that uses it comes next
static struct op gmem(int d) { note_access(); return mem_base ? MX(R15, RAX, 1, d) : M(RAX, d); }

// the access [rax, rax + total) must be inside the harness's window
static void chk_bounds(struct cold *k, int total)
{
	if (!mem_limit) return;
	alu_ri(W, A_CMP, RAX, (s32)(mem_limit - total));
	cold_jcc(k, CC_A);
}
// stores: code pages and the page below each go to the interpreter, which notes the
// write. The page below covers stores that cross into a code page. Clobbers rcx.
static void chk_store(struct cold *k)
{
	mov_rr(W, RCX, RAX);
	sh_ri(W, S_SHR, RCX, 12);
	if (smap_mask) alu_ri(0, A_AND, RCX, (s32)smap_mask);
	enc(0, 0x80, 7, MX(R14, RCX, 1, 0)); b1(0);	// cmp byte [r14 + rcx], 0
	cold_jcc(k, CC_NE);
}

// load size bytes at host [rax + d] into h, zero or sign extended to 32 or 64 bits
static void load_h(int h, int size, int sign, int sf, int d)
{
	switch (size) {
	case 1: enc(sign && sf ? W : 0, sign ? 0x0fbe : 0x0fb6, h, gmem(d)); break;
	case 2: enc(sign && sf ? W : 0, sign ? 0x0fbf : 0x0fb7, h, gmem(d)); break;
	case 4: if (sign && sf) enc(W, 0x63, h, gmem(d)); else ld(0, h, gmem(d)); break;
	default: ld(W, h, gmem(d)); break;
	}
}
static void store_h(int h, int size, int d)
{
	switch (size) {
	case 1: enc(BYTE, 0x88, h, gmem(d)); break;
	case 2: enc(P66, 0x89, h, gmem(d)); break;
	case 4: st(0, gmem(d), h); break;
	default: st(W, gmem(d), h); break;
	}
}
// vector register <-> memory at [rax + d], scalar loads clear the rest of the register
static void vload(int rt, int size, int d)
{
	if (size == 16) {
		enc(0, 0x0f10, 0, gmem(d));		// movups xmm0, [mem]
		enc(0, 0x0f11, 0, C(VOFF(rt)));		// movups [v], xmm0
		return;
	}
	load_h(RDX, size, 0, 0, d);
	st(W, C(VOFF(rt)), RDX);
	sti64(C(VOFF(rt) + 8), 0);
}
static void vstore(int rt, int size, int d)
{
	if (size == 16) {
		enc(0, 0x0f10, 0, C(VOFF(rt)));
		enc(0, 0x0f11, 0, gmem(d));
		return;
	}
	ld(size == 8 ? W : 0, RDX, C(VOFF(rt)));
	store_h(RDX, size, d);
}

// rax = Rn(sp) + off
static void base_plus(int rn, s64 off)
{
	gld(RAX, rn, 1, 1);
	if (off) { if (fits32(off)) lea(W, RAX, M(RAX, off)); else { movi(RCX, off); alu_rr(W, A_ADD, RAX, RCX); } }
}
static void writeback(int rn, s64 delta)
{
	if (delta) lea(W, RAX, M(RAX, delta));
	gst(RAX, rn, 1);
}

static int t_ldst_excl(u32 insn)
{
	int size = BITS(insn, 31, 30), o2 = BIT(insn, 23), l = BIT(insn, 22), o1 = BIT(insn, 21);
	int rs = BITS(insn, 20, 16), rn = BITS(insn, 9, 5), rt = BITS(insn, 4, 0);
	int n = 1 << size;
	if (o1) return 0;	// pairs and CAS: interpreter
	struct cold *k = cold_new(K_INTERP);
	gld(RAX, rn, 1, 1);
	chk_bounds(k, n);
	if (o2) {	// LDAR, STLR: x86 loads are ordered, xchg keeps a later LDAR behind the store
		if (l) { load_h(RDX, n, 0, 0, 0); gst(RDX, rt, 0); }
		else {
			chk_store(k);
			gld(RDX, rt, 0, 1);
			struct op m = gmem(0);
			enc(n == 8 ? W : n == 2 ? P66 : n == 1 ? BYTE : 0, n == 1 ? 0x86 : 0x87, RDX, m);
		}
		cold_back(k);
		return 1;
	}
	if (l) {	// LDXR: arm the monitor at this address
		load_h(RDX, n, 0, 0, 0);
		st(W, C(EXVAL), RDX);
		gst(RDX, rt, 0);
		st(W, C(EXADDR), RAX);
		sti32(C(EXVALID), 1);
		cold_back(k);
		return 1;
	}
	// STXR: stores and reports 0 while the monitor holds this address and the memory
	// still has what LDXR read
	chk_store(k);
	ra_pre(rt);
	alu_mi(0, A_CMP, C(EXVALID), 0);
	u8 *f1 = jcc(CC_E);
	alu_rm(W, A_CMP, RAX, C(EXADDR));
	u8 *f2 = jcc(CC_NE);
	gld(RDX, rt, 0, 1);
	mov_rr(W, RCX, RAX);
	ld(W, RAX, C(EXVAL));
	note_access();
	b1(0xf0);
	enc(n == 8 ? W : n == 2 ? P66 : n == 1 ? BYTE : 0, n == 1 ? 0x0fb0 : 0x0fb1, RDX, mem_base ? MX(R15, RCX, 1, 0) : M(RCX, 0));
	movi(RDX, 0);
	u8 *f3 = jcc(CC_NE);
	u8 *d = jmp();
	patch(f1, E); patch(f2, E); patch(f3, E);
	movi(RDX, 1);
	patch(d, E);
	gst(RDX, rs, 0);
	sti32(C(EXVALID), 0);
	cold_back(k);
	return 1;
}

static int t_ldst(u32 insn)
{
	int rt = BITS(insn, 4, 0), rn = BITS(insn, 9, 5), vec = BIT(insn, 26);
	int size = BITS(insn, 31, 30), opc = BITS(insn, 23, 22);
	if ((insn & 0x3f000000) == 0x08000000) return t_ldst_excl(insn);
	if ((insn & 0x3a000000) == 0x28000000) {	// pairs
		int mode = BITS(insn, 24, 23), l = BIT(insn, 22), rt2 = BITS(insn, 14, 10);
		int sz, sign = 0;
		if (vec) { if (size == 3) return 0; sz = 4 << size; }
		else {
			if (size == 3 || (size == 1 && !l)) return 0;
			if (size == 1 && mode == 0) return 0;
			sz = size == 2 ? 8 : 4;
			sign = size == 1;
		}
		if (l && rt == rt2) return 0;
		s64 off = sext(BITS(insn, 21, 15), 7) * sz;
		int pre = mode == 3, post = mode == 1;
		if ((pre || post) && !vec && l && (rt == rn || rt2 == rn) && rn != 31) return 0;
		struct cold *k = cold_new(K_INTERP);
		base_plus(rn, post ? 0 : off);
		chk_bounds(k, 2 * sz);
		if (!l) chk_store(k);
		if (vec) {
			if (sz == 16) {
				if (l) {
					enc(0, 0x0f10, 0, gmem(0)); enc(0, 0x0f10, 1, gmem(16));
					enc(0, 0x0f11, 0, C(VOFF(rt))); enc(0, 0x0f11, 1, C(VOFF(rt2)));
				} else {
					enc(0, 0x0f10, 0, C(VOFF(rt))); enc(0, 0x0f10, 1, C(VOFF(rt2)));
					enc(0, 0x0f11, 0, gmem(0)); enc(0, 0x0f11, 1, gmem(16));
				}
			} else if (l) { vload(rt, sz, 0); vload(rt2, sz, sz); }
			else { vstore(rt, sz, 0); vstore(rt2, sz, sz); }
		} else if (l) {
			load_h(RDX, sz, sign, 1, 0);
			load_h(RCX, sz, sign, 1, sz);
			gst(RDX, rt, 0);
			gst(RCX, rt2, 0);
		} else {
			gld(RDX, rt, 0, sz == 8);
			gld(RCX, rt2, 0, sz == 8);
			store_h(RDX, sz, 0);
			store_h(RCX, sz, sz);
		}
		if (pre) writeback(rn, 0);
		if (post) writeback(rn, off);
		cold_back(k);
		return 1;
	}
	int ui = (insn & 0x3b000000) == 0x39000000;
	int imm9 = (insn & 0x3b200000) == 0x38000000;
	int rof = (insn & 0x3b200c00) == 0x38200800;
	if (ui || imm9 || rof) {
		int sz, load, sign = 0, sf = 0;
		if (vec) {
			sz = 1 << size;
			if (opc & 2) { if (size) return 0; sz = 16; }
			load = opc & 1;
		} else {
			sz = 1 << size;
			if (opc == 0) load = 0;
			else if (opc == 1) load = 1;
			else {
				// PRFM, PRFUM: nothing to do. The writeback forms are unallocated: the interpreter
				if (size == 3) return imm9 && (BITS(insn, 11, 10) & 1) ? 0 : 1;
				if (size == 2 && opc == 3) return 0;
				load = 1; sign = 1; sf = opc == 2;
			}
		}
		struct cold *k;
		if (ui) {
			k = cold_new(K_INTERP);
			base_plus(rn, (s64)BITS(insn, 21, 10) * sz);
		} else if (rof) {
			int rm = BITS(insn, 20, 16), option = BITS(insn, 15, 13), s = BIT(insn, 12);
			int sh = s ? (sz == 16 ? 4 : size) : 0;
			if (option != 2 && option != 3 && option != 6 && option != 7) return 0;
			k = cold_new(K_INTERP);
			gld(RCX, rm, 0, option & 1);
			if (option == 6) enc(W, 0x63, RCX, R(RCX));	// movsxd rcx, ecx
			gld(RAX, rn, 1, 1);
			if (sh < 4) lea(W, RAX, MX(RAX, RCX, 1 << sh, 0));
			else { sh_ri(W, S_SHL, RCX, sh); alu_rr(W, A_ADD, RAX, RCX); }
		} else {
			int idx = BITS(insn, 11, 10);
			s64 off = sext(BITS(insn, 20, 12), 9);
			// LDTR/STTR act as the plain forms at EL0
			if (idx & 1) {
				if (!vec && load && rt == rn && rn != 31) return 0;
				k = cold_new(K_INTERP);
				base_plus(rn, idx == 3 ? off : 0);
				chk_bounds(k, sz);
				if (!load) chk_store(k);
				if (vec) { if (load) vload(rt, sz, 0); else vstore(rt, sz, 0); }
				else if (load) { load_h(RDX, sz, sign, sf, 0); gst(RDX, rt, 0); }
				else { gld(RDX, rt, 0, sz == 8); store_h(RDX, sz, 0); }
				writeback(rn, idx == 3 ? 0 : off);
				cold_back(k);
				return 1;
			}
			k = cold_new(K_INTERP);
			base_plus(rn, off);
		}
		chk_bounds(k, sz);
		if (!load) chk_store(k);
		if (vec) { if (load) vload(rt, sz, 0); else vstore(rt, sz, 0); }
		else if (load) { load_h(RDX, sz, sign, sf, 0); gst(RDX, rt, 0); }
		else { gld(RDX, rt, 0, sz == 8); store_h(RDX, sz, 0); }
		cold_back(k);
		return 1;
	}
	if ((insn & 0x3b000000) == 0x18000000) {	// LDR literal
		u64 a = cur_pc + sext(BITS(insn, 23, 5), 19) * 4;
		int o = BITS(insn, 31, 30);
		if (!vec && o == 3) return 1;	// PRFM literal
		if (vec && o == 3) return 0;
		struct cold *k = cold_new(K_INTERP);
		movi(RAX, a);
		int sz = vec ? 4 << o : o == 0 ? 4 : 8;
		chk_bounds(k, sz);
		if (vec) vload(rt, sz, 0);
		else { load_h(RDX, o == 2 ? 4 : sz, o == 2, 1, 0); gst(RDX, rt, 0); }
		cold_back(k);
		return 1;
	}
	return 0;
}

// ---------- data processing ----------

static const int aop_log[4] = { A_AND, A_OR, A_XOR, A_AND };
static const int shop[4] = { S_SHL, S_SHR, S_SAR, S_ROR };

static int t_dp_imm(u32 insn)
{
	int rd = BITS(insn, 4, 0), rn = BITS(insn, 9, 5), sf = BIT(insn, 31);
	u32 op = BITS(insn, 28, 23);
	if (op == 0x27) {	// EXTR
		int rm = BITS(insn, 20, 16), lsb = BITS(insn, 15, 10);
		if (BIT(insn, 22) != sf || BITS(insn, 30, 29) || BIT(insn, 21) || (!sf && lsb > 31)) return 0;
		gld(RAX, rm, 0, sf);
		if (lsb) {
			if (rn == rm) sh_ri(sf, S_ROR, RAX, lsb);
			else { gld(RDX, rn, 0, sf); enc(sf, 0x0fac, RDX, R(RAX)); b1(lsb); }	// shrd rax, rdx, lsb
		}
		gst(RAX, rd, 0);
		return 1;
	}
	if ((op >> 1) == 0x10) {	// ADR, ADRP
		s64 imm = sext(BITS(insn, 23, 5) << 2 | BITS(insn, 30, 29), 21);
		u64 v = BIT(insn, 31) ? (cur_pc & ~0xfffull) + (imm << 12) : cur_pc + imm;
		gsti(rd, v);
		return 1;
	}
	if (op == 0x22) {	// add/sub imm
		int sub = BIT(insn, 30), s = BIT(insn, 29);
		u32 imm = BITS(insn, 21, 10) << (BIT(insn, 22) ? 12 : 0);
		if (!s && sf && rd == rn) {
			if (imm) { struct op o = gop_rw(rd); if (o.mem) alu_mi(W, sub ? A_SUB : A_ADD, o, imm); else alu_ri(W, sub ? A_SUB : A_ADD, o.reg, imm); }
			return 1;
		}
		gld(RAX, rn, 1, sf);
		if (imm || s) alu_ri(sf, sub ? A_SUB : A_ADD, RAX, imm);
		gst(RAX, rd, !s);
		if (s) flags_store(sub);
		return 1;
	}
	if (op == 0x24) {	// logical imm
		int opc = BITS(insn, 30, 29), n = BIT(insn, 22);
		u64 wm, tm;
		if (!sf && n) return 0;
		if (!decode_bitmasks(n, BITS(insn, 15, 10), BITS(insn, 21, 16), sf, &wm, &tm, 1)) return 0;
		gld(RAX, rn, 0, sf);
		if (!sf || fits32((s64)wm)) alu_ri(sf, aop_log[opc], RAX, (s32)wm);
		else { movi(RCX, wm); alu_rr(W, aop_log[opc], RAX, RCX); }
		gst(RAX, rd, opc != 3);
		if (opc == 3) flags_store(0);
		return 1;
	}
	if (op == 0x25) {	// move wide
		int opc = BITS(insn, 30, 29), hw = BITS(insn, 22, 21);
		u64 imm = (u64)BITS(insn, 20, 5) << (16 * hw);
		if (opc == 1 || (!sf && hw > 1)) return 0;
		if (rd == 31) return 1;
		if (opc == 3) {	// MOVK
			gld(RAX, rd, 0, sf);
			movi(RCX, ~(0xffffull << (16 * hw)));
			alu_rr(sf, A_AND, RAX, RCX);
			movi(RCX, imm);
			alu_rr(sf, A_OR, RAX, RCX);
			gst(RAX, rd, 0);
			return 1;
		}
		if (opc == 0) imm = ~imm;
		if (!sf) imm &= 0xffffffffull;
		gsti(rd, imm);
		return 1;
	}
	if (op == 0x26) {	// bitfield
		int opc = BITS(insn, 30, 29), immr = BITS(insn, 21, 16), imms = BITS(insn, 15, 10);
		int bits = sf ? 64 : 32;
		if (opc == 3 || BIT(insn, 22) != sf || (!sf && (immr > 31 || imms > 31))) return 0;
		gld(RAX, rn, 0, sf);
		if (opc == 1) {	// BFM: insert the field into Rd
			int w, pos;
			if (imms >= immr) { w = imms - immr + 1; pos = 0; sh_ri(sf, S_SHR, RAX, immr); }
			else { w = imms + 1; pos = bits - immr; sh_ri(sf, S_SHL, RAX, pos); }
			u64 m = (w == 64 ? ~0ull : ((1ull << w) - 1)) << pos;
			if (!sf) m &= 0xffffffffull;
			gld(RDX, rd, 0, sf);
			movi(RCX, m);
			alu_rr(sf, A_AND, RAX, RCX);
			not_r(sf, RCX);
			alu_rr(sf, A_AND, RDX, RCX);
			alu_rr(sf, A_OR, RAX, RDX);
			gst(RAX, rd, 0);
			return 1;
		}
		// field to the top, then down with sign or zero fill
		int l = bits - 1 - imms, r = imms >= immr ? l + immr : immr - imms - 1;
		if (opc == 0 && immr == 0 && (imms == 7 || imms == 15 || (imms == 31 && sf))) {	// SXTB, SXTH, SXTW
			if (imms == 31) enc(W, 0x63, RAX, R(RAX));
			else enc(sf, imms == 7 ? 0x0fbe : 0x0fbf, RAX, R(RAX));
		} else if (opc == 2 && immr == 0 && (imms == 7 || imms == 15)) {	// UXTB, UXTH
			enc(0, imms == 7 ? 0x0fb6 : 0x0fb7, RAX, R(RAX));
		} else {
			sh_ri(sf, S_SHL, RAX, l);
			sh_ri(sf, opc == 0 ? S_SAR : S_SHR, RAX, r);
		}
		gst(RAX, rd, 0);
		return 1;
	}
	return 0;
}

// shifted-register operand into rcx
static void opnd_shift(int rm, int type, int amt, int sf)
{
	gld(RCX, rm, 0, sf);
	sh_ri(sf, shop[type], RCX, amt);
}

static int t_dp_reg(u32 insn)
{
	int rd = BITS(insn, 4, 0), rn = BITS(insn, 9, 5), rm = BITS(insn, 20, 16), sf = BIT(insn, 31);
	if ((insn & 0x1f000000) == 0x0a000000) {	// logical shifted
		int opc = BITS(insn, 30, 29), n = BIT(insn, 21), amt = BITS(insn, 15, 10), type = BITS(insn, 23, 22);
		if (!sf && amt > 31) return 0;
		if (opc == 1 && rn == 31 && !n && !amt) {	// MOV
			gld(RAX, rm, 0, sf);
			gst(RAX, rd, 0);
			return 1;
		}
		opnd_shift(rm, type, amt, sf);
		if (n) not_r(sf, RCX);
		gld(RAX, rn, 0, sf);
		alu_rr(sf, aop_log[opc], RAX, RCX);
		gst(RAX, rd, 0);
		if (opc == 3) flags_store(0);
		return 1;
	}
	if ((insn & 0x1f200000) == 0x0b000000) {	// add/sub shifted
		int sub = BIT(insn, 30), s = BIT(insn, 29), type = BITS(insn, 23, 22), amt = BITS(insn, 15, 10);
		if (type == 3 || (!sf && amt > 31)) return 0;
		opnd_shift(rm, type, amt, sf);
		gld(RAX, rn, 0, sf);
		alu_rr(sf, sub ? A_SUB : A_ADD, RAX, RCX);
		gst(RAX, rd, 0);
		if (s) flags_store(sub);
		return 1;
	}
	if ((insn & 0x1f200000) == 0x0b200000) {	// add/sub extended
		int sub = BIT(insn, 30), s = BIT(insn, 29), option = BITS(insn, 15, 13), amt = BITS(insn, 12, 10);
		if (amt > 4 || BITS(insn, 23, 22)) return 0;
		gld(RCX, rm, 0, 1);
		switch (option) {
		case 0: enc(0, 0x0fb6, RCX, R(RCX)); break;
		case 1: enc(0, 0x0fb7, RCX, R(RCX)); break;
		case 2: mov_rr(0, RCX, RCX); break;
		case 4: enc(W, 0x0fbe, RCX, R(RCX)); break;
		case 5: enc(W, 0x0fbf, RCX, R(RCX)); break;
		case 6: enc(W, 0x63, RCX, R(RCX)); break;
		default: break;
		}
		sh_ri(W, S_SHL, RCX, amt);
		gld(RAX, rn, 1, sf);
		alu_rr(sf, sub ? A_SUB : A_ADD, RAX, RCX);
		gst(RAX, rd, !s);
		if (s) flags_store(sub);
		return 1;
	}
	if ((insn & 0x1fe0fc00) == 0x1a000000) {	// ADC, SBC
		int sub = BIT(insn, 30), s = BIT(insn, 29);
		gld(RAX, rn, 0, sf);
		gld(RCX, rm, 0, sf);
		enc(0, 0x0fba, 4, C(NZCVOFF)); b1(29);	// bt dword [nzcv], 29: CF = C
		if (sub) b1(0xf5);			// cmc: sbb wants the borrow
		alu_rr(sf, sub ? A_SBB : A_ADC, RAX, RCX);
		gst(RAX, rd, 0);
		if (s) flags_store(sub);
		return 1;
	}
	if ((insn & 0x1fe00000) == 0x1a800000) {	// conditional select
		int op = BIT(insn, 30), op2 = BITS(insn, 11, 10), cond = BITS(insn, 15, 12);
		if (BIT(insn, 29) || op2 > 1) return 0;
		// the condition first: what follows only moves, so the flags hold
		int cc = cond < 14 ? cond_cc(cond) : -1;
		gld(RAX, rn, 0, sf);
		if (cc >= 0) {
			gld(RDX, rm, 0, sf);
			if (op) not_r(sf, RDX);			// not and lea keep the flags
			if (op2) lea(sf, RDX, M(RDX, 1));
			cmov(sf, cc ^ 1, RAX, RDX);
		}
		gst(RAX, rd, 0);
		return 1;
	}
	if ((insn & 0x1fe00410) == 0x1a400000 && BIT(insn, 29)) {	// CCMP, CCMN
		int sub = BIT(insn, 30), cond = BITS(insn, 15, 12), nzcv = BITS(insn, 3, 0);
		u8 *f = NULL;
		// the operands are cached before the branch: the paths must leave the cache alike
		ra_pre(rn);
		if (!BIT(insn, 11)) ra_pre(rm);
		if (cond < 14) f = jcc(cond_cc(cond) ^ 1);
		gld(RAX, rn, 0, sf);
		if (BIT(insn, 11)) alu_ri(sf, sub ? A_CMP : A_ADD, RAX, rm);
		else { gld(RCX, rm, 0, sf); alu_rr(sf, sub ? A_CMP : A_ADD, RAX, RCX); }
		flags_store(sub);
		if (f) {
			u8 *d = jmp();
			patch(f, E);
			sti32(C(NZCVOFF), nzcv << 28);
			patch(d, E);
			hf_next = HF_NONE;
		}
		return 1;
	}
	if ((insn & 0x7f000000) == 0x1b000000) {	// multiply
		int op31 = BITS(insn, 23, 21), o0 = BIT(insn, 15), ra = BITS(insn, 14, 10);
		if (op31 == 0) {
			gld(RAX, rn, 0, sf);
			gld(RCX, rm, 0, sf);
			enc(sf, 0x0faf, RAX, R(RCX));		// imul rax, rcx
		} else if ((op31 == 1 || op31 == 5) && sf) {	// SMADDL, UMADDL and the subtracting forms
			gld(RAX, rn, 0, 0);
			gld(RCX, rm, 0, 0);
			if (op31 == 1) { enc(W, 0x63, RAX, R(RAX)); enc(W, 0x63, RCX, R(RCX)); }
			enc(W, 0x0faf, RAX, R(RCX));
		} else if ((op31 == 2 || op31 == 6) && sf && !o0) {	// SMULH, UMULH
			gld(RAX, rn, 0, 1);
			gld(RCX, rm, 0, 1);
			enc(W, 0xf7, op31 == 2 ? 5 : 4, R(RCX));	// imul/mul rcx: rdx = high half
			gst(RDX, rd, 0);
			return 1;
		} else return 0;
		if (ra != 31 || o0) {
			int w = op31 ? 1 : sf;
			gld(RCX, ra, 0, w);
			if (o0) { alu_rr(w, A_SUB, RCX, RAX); mov_rr(W, RAX, RCX); }
			else alu_rr(w, A_ADD, RAX, RCX);
		}
		gst(RAX, rd, 0);
		return 1;
	}
	if ((insn & 0x7fff0000) == 0x5ac00000) {	// 1-source
		int opc = BITS(insn, 15, 10);
		switch (opc) {
		case 0: pure_call((void *)h_rbit, rn, sf); gst(RAX, rd, 0); return 1;
		case 1: pure_call((void *)h_rev16, rn, sf); gst(RAX, rd, 0); return 1;
		case 2:	// REV (32-bit), REV32
			gld(RAX, rn, 0, sf);
			if (sf) b1(0x48);
			b1(0x0f); b1(0xc8);			// bswap eax / rax
			if (sf) sh_ri(W, S_ROR, RAX, 32);
			gst(RAX, rd, 0);
			return 1;
		case 3:
			if (!sf) return 0;
			gld(RAX, rn, 0, 1);
			b1(0x48); b1(0x0f); b1(0xc8);		// bswap rax
			gst(RAX, rd, 0);
			return 1;
		case 4:	// CLZ
			gld(RAX, rn, 0, sf);
			if (has_lzcnt) enc(sf | PF3, 0x0fbd, RAX, R(RAX));
			else {
				movi(RCX, sf ? 127 : 63);
				enc(sf, 0x0fbd, RAX, R(RAX));		// bsr: ZF when the input is zero
				cmov(sf, CC_E, RAX, RCX);
				alu_ri(sf, A_XOR, RAX, sf ? 63 : 31);
			}
			gst(RAX, rd, 0);
			return 1;
		case 5: pure_call((void *)h_cls, rn, sf); gst(RAX, rd, 0); return 1;
		}
		return 0;
	}
	if ((insn & 0x5fe00000) == 0x1ac00000 && !BIT(insn, 29)) {	// 2-source
		int opc = BITS(insn, 15, 10);
		if (opc >= 8 && opc <= 11) {	// x86 masks the count to 6 or 5 bits, as A64 does
			gld(RCX, rm, 0, 0);
			gld(RAX, rn, 0, sf);
			static const int sop[4] = { S_SHL, S_SHR, S_SAR, S_ROR };
			sh_cl(sf, sop[opc - 8], RAX);
			gst(RAX, rd, 0);
			return 1;
		}
		if (opc == 2 || opc == 3) {	// UDIV, SDIV: x / 0 = 0, INT_MIN / -1 = INT_MIN
			gld(RAX, rn, 0, sf);
			gld(RCX, rm, 0, sf);
			alu_rr(sf, A_AND, RCX, RCX);
			u8 *z = jcc(CC_E), *d1 = NULL;
			if (opc == 3) {
				alu_ri(sf, A_CMP, RCX, -1);
				u8 *ok = jcc(CC_NE);
				neg_r(sf, RAX);
				d1 = jmp();
				patch(ok, E);
				if (sf) b1(0x48);
				b1(0x99);				// cqo / cdq
				enc(sf, 0xf7, 7, R(RCX));		// idiv
			} else {
				movi(RDX, 0);
				enc(sf, 0xf7, 6, R(RCX));		// div
			}
			u8 *d2 = jmp();
			patch(z, E);
			movi(RAX, 0);
			patch(d1, E); patch(d2, E);
			gst(RAX, rd, 0);
			return 1;
		}
		return 0;
	}
	return 0;
}

// ---------- branches ----------

static int side_ok;

// conditional branch: the jcc that skips the taken path. Superblocks side-exit when
// taken and go on, returns 1 when the block ends here.
static int cond_tail(u8 *nt, u64 t)
{
	if (side_ok) {
		ic_giveback(cur_n);
		exit_direct(t);
		patch(nt, E);
		return 0;
	}
	exit_direct(t);
	patch(nt, E);
	exit_direct(cur_pc + 4);
	return 1;
}

// 1 if the instruction ends the block, -1 if not a branch this translates
static int t_branch(u32 insn)
{
	u64 pc = cur_pc;
	if ((insn & 0x7c000000) == 0x14000000) {	// B, BL
		u64 t = pc + sext(BITS(insn, 25, 0), 26) * 4;
		if (BIT(insn, 31)) gsti(30, pc + 4);
		exit_direct(t);
		return 1;
	}
	if ((insn & 0xff000010) == 0x54000000) {	// B.cond
		u64 t = pc + sext(BITS(insn, 23, 5), 19) * 4;
		int cond = BITS(insn, 3, 0);
		if (cond >= 14) { exit_direct(t); return 1; }
		return cond_tail(jcc(cond_cc(cond) ^ 1), t);
	}
	if ((insn & 0x7e000000) == 0x34000000) {	// CBZ, CBNZ
		u64 t = pc + sext(BITS(insn, 23, 5), 19) * 4;
		int rt = BITS(insn, 4, 0), sf = BIT(insn, 31), nz = BIT(insn, 24);
		if (rt == 31) { exit_direct(nz ? pc + 4 : t); return 1; }
		struct op o = gop(rt);
		if (o.mem) alu_mi(sf, A_CMP, o, 0); else enc(sf, 0x85, o.reg, o);	// test
		return cond_tail(jcc(nz ? CC_E : CC_NE), t);
	}
	if ((insn & 0x7e000000) == 0x36000000) {	// TBZ, TBNZ
		u64 t = pc + sext(BITS(insn, 18, 5), 14) * 4;
		int rt = BITS(insn, 4, 0), bit = BIT(insn, 31) << 5 | BITS(insn, 23, 19), nz = BIT(insn, 24);
		if (rt == 31) { exit_direct(nz ? pc + 4 : t); return 1; }
		enc(W, 0x0fba, 4, gop(rt)); b1(bit);	// bt: CF = the bit
		return cond_tail(jcc(nz ? CC_AE : CC_B), t);
	}
	if ((insn & 0xfe1ffc1f) == 0xd61f0000 && BITS(insn, 24, 21) <= 2) {	// BR, BLR, RET
		gld(RAX, BITS(insn, 9, 5), 0, 1);
		if (BITS(insn, 24, 21) == 1) gsti(30, pc + 4);	// BLR, after reading the target
		st(W, C(PCOFF), RAX);
		exit_indirect();
		return 1;
	}
	return -1;
}

// ---------- system ----------

// 1 handled, 0 interpreter and go on, -1 interpreter and end the block
static int t_system(u32 insn)
{
	int rt = BITS(insn, 4, 0);
	if ((insn & 0xfffff01f) == 0xd503201f) return 1;	// hints, PAC and BTI hints: no-ops here
	if ((insn & 0xfffff0ff) == 0xd503305f) { sti32(C(EXVALID), 0); return 1; }	// CLREX
	if ((insn & 0xfffff01f) == 0xd503301f) {	// DSB, DMB, ISB, SB: x86 only lets loads pass older stores
		int op2 = BITS(insn, 7, 5);
		if ((op2 == 4 || op2 == 5) && BITS(insn, 9, 8) == 3) {	// the full ones: lock or dword [rsp], 0
			b1(0xf0); b1(0x83); b1(0x0c); b1(0x24); b1(0);
		}
		return 1;
	}
	u32 r = insn & 0xffdfffe0;
	int off = -1, rd = BIT(insn, 21);
	if (r == 0xd51bd040) off = offsetof(struct cpu, tpidr0);
	else if (r == 0xd51bd060 && rd) off = offsetof(struct cpu, tpidrro0);
	if (off >= 0) {
		if (rd) { ld(W, RAX, C(off)); gst(RAX, rt, 0); }
		else { gld(RAX, rt, 0, 1); st(W, C(off), RAX); }
		return 1;
	}
	if ((r == 0xd51b4400 || r == 0xd51b4420) && !fp_off) {	// FPCR, FPSR: plain storage here
		int o = r == 0xd51b4400 ? (int)offsetof(struct cpu, fpcr) : (int)offsetof(struct cpu, fpsr);
		if (rd) { ld(0, RAX, C(o)); gst(RAX, rt, 0); }
		else { gld(RAX, rt, 0, 0); st(0, C(o), RAX); }
		return 1;
	}
	if (r == 0xd51b4200) {	// NZCV
		if (rd) { ld(0, RAX, C(NZCVOFF)); gst(RAX, rt, 0); }
		else { gld(RAX, rt, 0, 0); alu_ri(0, A_AND, RAX, (s32)0xf0000000); st(0, C(NZCVOFF), RAX); }
		return 1;
	}
	if ((insn & 0xffffffe0) == 0xd53b0020) {	// CTR_EL0
		gsti(rt, 0x8444c004);
		return 1;
	}
	if ((insn & 0xffffff80) == 0xd53be000 && BIT(insn, 5) != BIT(insn, 6)) {	// CNTPCT, CNTVCT
		ra_sync();
		cpu_arg();
		call_abs((void *)jx_cnt);
		ra_drop();
		gst(RAX, rt, 0);
		return 1;
	}
	if ((insn & 0xfff8f000) == 0xd5087000) return -1;	// DC, IC: DC ZVA writes memory
	return 0;
}

// ---------- FP and AdvSIMD ----------

// Vector registers stay in struct cpu. Scalar FP runs on SSE2, which rounds as the
// interpreter's host doubles do, a NaN result goes to the interpreter for the A64 NaN
// rules (x86 makes a negative default NaN and picks NaN operands differently).
static int has_fma, has_ssse3;
// pshufb masks that reverse elements of 1 << size bytes inside containers, per REV64/16/32
static u8 rev_mask[3][3][16] __attribute__((aligned(16)));
static void rev_init(void)
{
	static const int cont[3] = { 8, 2, 4 };
	for (int op = 0; op < 3; op++)
		for (int size = 0; size < 3; size++) {
			int cb = cont[op], eb = 1 << size;
			for (int i = 0; i < 16; i++) {
				int base = i - i % cb, j = (i % cb) / eb, k = i % eb;
				rev_mask[op][size][i] = cb >= eb ? base + (cb / eb - 1 - j) * eb + k : i;
			}
		}
}
static struct op vop(int r, int off) { return C(VOFF(r) + off); }

// rax holds the low 64 bits of a scalar result, zero-extended: into Vd, the rest zero
static void vres_gp(int rd)
{
	st(W, vop(rd, 0), RAX);
	sti64(vop(rd, 8), 0);
}
// scalar result in xmm0 into Vd
static void vres(int rd, int dbl)
{
	enc(dbl ? W | P66 : P66, 0x0f7e, 0, R(RAX));	// movq rax, xmm0 / movd eax, xmm0
	vres_gp(rd);
}
// a NaN in xmm0: the interpreter redoes the instruction
static struct cold *nan_cold(int dbl)
{
	struct cold *k = cold_new(K_INTERP);
	enc(dbl ? P66 : 0, 0x0f2e, 0, R(0));		// ucomisd/ucomiss xmm0, xmm0
	cold_jcc(k, CC_P);
	return k;
}
static void vldx(int x, int r, int dbl) { enc(dbl ? PF2 : PF3, 0x0f10, x, vop(r, 0)); }	// movsd/movss xmm, [v]

static u64 fp_imm(int imm8, int dbl)
{
	int sign = imm8 >> 7, b6 = imm8 >> 6 & 1;
	if (dbl) {
		u64 e = (u64)!b6 << 10 | (b6 ? 0xffull : 0) << 2 | (imm8 >> 4 & 3);
		return (u64)sign << 63 | e << 52 | (u64)(imm8 & 15) << 48;
	}
	u32 e = !b6 << 7 | (b6 ? 0x1f : 0) << 2 | (imm8 >> 4 & 3);
	return (u32)sign << 31 | e << 23 | (imm8 & 15) << 19;
}

static int t_fp(u32 insn)
{
	int rd = BITS(insn, 4, 0), rn = BITS(insn, 9, 5), rm = BITS(insn, 20, 16);
	switch (insn & 0xfffffc00) {	// FMOV between general and vector registers
	case 0x1e260000: ld(0, RAX, vop(rn, 0)); gst(RAX, rd, 0); return 1;	// Wd, Sn
	case 0x9e660000: ld(W, RAX, vop(rn, 0)); gst(RAX, rd, 0); return 1;	// Xd, Dn
	case 0x9eae0000: ld(W, RAX, vop(rn, 8)); gst(RAX, rd, 0); return 1;	// Xd, Vn.D[1]
	case 0x1e270000: gld(RAX, rn, 0, 0); vres_gp(rd); return 1;		// Sd, Wn
	case 0x9e670000: gld(RAX, rn, 0, 1); vres_gp(rd); return 1;		// Dd, Xn
	case 0x9eaf0000: gld(RAX, rn, 0, 1); st(W, vop(rd, 8), RAX); return 1;	// Vd.D[1], Xn
	}
	int type = BITS(insn, 23, 22), dbl = type == 1, pf = dbl ? PF2 : PF3;
	if (type > 1) return 0;
	if (BITS(insn, 31, 24) == 0x1f) {	// FMADD, FMSUB, FNMADD, FNMSUB: one rounding, as FMA3
		int o1 = BIT(insn, 21), o0 = BIT(insn, 15), ra = BITS(insn, 14, 10);
		if (!has_fma) return 0;
		ld(dbl, RAX, vop(ra, 0));
		ld(dbl, RDX, vop(rn, 0));
		if (o1) { enc(dbl, 0x0fba, 7, R(RAX)); b1(dbl ? 63 : 31); }		// btc: negate a
		if (o0 != o1) { enc(dbl, 0x0fba, 7, R(RDX)); b1(dbl ? 63 : 31); }	// negate n
		enc(dbl | P66, 0x0f6e, 0, R(RAX));
		enc(dbl | P66, 0x0f6e, 1, R(RDX));
		enc(pf, 0x0f10, 2, vop(rm, 0));
		b1(0xc4); b1(0xe2); b1(dbl ? 0xf1 : 0x71); b1(0xb9); b1(0xc2);	// vfmadd231sd/ss xmm0, xmm1, xmm2
		struct cold *k = nan_cold(dbl);
		vres(rd, dbl);
		cold_back(k);
		return 1;
	}
	if (BITS(insn, 30, 24) != 0x1e || !BIT(insn, 21)) return 0;
	if (!BITS(insn, 15, 10)) {	// conversions with general registers
		int sf = BIT(insn, 31), rmode = BITS(insn, 20, 19), opc = BITS(insn, 18, 16);
		if (!rmode && (opc == 2 || (opc == 3 && !sf))) {	// SCVTF, UCVTF from 32 bits
			gld(RAX, rn, 0, sf);
			if (!sf && opc == 2) enc(W, 0x63, RAX, R(RAX));
			enc(0, 0x0f57, 0, R(0));		// xorps xmm0, xmm0: no false dependency
			enc(pf | W, 0x0f2a, 0, R(RAX));		// cvtsi2sd/ss xmm0, rax
			vres(rd, dbl);
			return 1;
		}
		if (rmode == 3 && (opc == 0 || (opc == 1 && !sf))) {	// FCVTZS, FCVTZU to 32 bits
			int w = sf || opc == 1;
			vldx(0, rn, dbl);
			enc(pf | (w ? W : 0), 0x0f2c, RAX, R(0));	// cvttsd2si / cvttss2si
			struct cold *k = cold_new(K_INTERP);
			// out of range or NaN: x86 gives the indefinite integer, A64 saturates
			if (opc == 1) { mov_rr(W, RCX, RAX); sh_ri(W, S_SHR, RCX, 32); cold_jcc(k, CC_NE); }
			else if (sf) { movi(RCX, 0x8000000000000000ull); alu_rr(W, A_CMP, RAX, RCX); cold_jcc(k, CC_E); }
			else { alu_ri(0, A_CMP, RAX, (s32)0x80000000); cold_jcc(k, CC_E); }
			gst(RAX, rd, 0);
			cold_back(k);
			return 1;
		}
		return 0;
	}
	if (BIT(insn, 31)) return 0;
	int op10 = BITS(insn, 11, 10);
	if (op10 == 2) {	// two-source arithmetic
		int opc = BITS(insn, 15, 12);
		static const u8 sop[9] = { 0x59, 0x5e, 0x58, 0x5c, 0, 0, 0, 0, 0x59 };	// mul div add sub, fnmul
		if (opc > 8 || !sop[opc]) return 0;
		vldx(0, rn, dbl);
		enc(pf, 0x0f00 | sop[opc], 0, vop(rm, 0));
		struct cold *k = nan_cold(dbl);
		enc(dbl ? W | P66 : P66, 0x0f7e, 0, R(RAX));
		if (opc == 8) { enc(dbl, 0x0fba, 7, R(RAX)); b1(dbl ? 63 : 31); }	// FNMUL: negate after
		vres_gp(rd);
		cold_back(k);
		return 1;
	}
	if (op10 == 3) {	// FCSEL
		int cond = BITS(insn, 15, 12);
		int cc = cond < 14 ? cond_cc(cond) : -1;
		ld(dbl, RAX, vop(rn, 0));
		if (cc >= 0) { ld(dbl, RDX, vop(rm, 0)); cmov(dbl, cc ^ 1, RAX, RDX); }
		vres_gp(rd);
		return 1;
	}
	if (op10 == 1) return 0;	// FCCMP: the interpreter
	if (BITS(insn, 13, 10) == 8) {	// FCMP, FCMPE
		vldx(0, rn, dbl);
		if (BIT(insn, 3)) enc(0, 0x0f57, 1, R(1));	// xorps xmm1, xmm1: compare with +0
		else vldx(1, rm, dbl);
		enc(dbl ? P66 : 0, 0x0f2e, 0, R(1));		// ucomisd xmm0, xmm1
		// unordered sets ZF, PF and CF: the last cmov wins
		movi(RAX, 0x20000000);
		movi(RCX, 0x80000000); cmov(0, CC_B, RAX, RCX);
		movi(RCX, 0x60000000); cmov(0, CC_E, RAX, RCX);
		movi(RCX, 0x30000000); cmov(0, CC_P, RAX, RCX);
		st(0, C(NZCVOFF), RAX);
		return 1;
	}
	if (BITS(insn, 12, 10) == 4) {	// FMOV immediate
		movi(RAX, fp_imm(BITS(insn, 20, 13), dbl));
		vres_gp(rd);
		return 1;
	}
	if (BITS(insn, 14, 10) == 0x10) {	// one source
		int opc = BITS(insn, 20, 15);
		if (opc <= 2) {	// FMOV, FABS, FNEG: bit operations, NaNs kept
			ld(dbl, RAX, vop(rn, 0));
			if (opc) { enc(dbl, 0x0fba, opc == 1 ? 6 : 7, R(RAX)); b1(dbl ? 63 : 31); }	// btr / btc
			vres_gp(rd);
			return 1;
		}
		if (opc == 3 || (opc == 5 && !dbl) || (opc == 4 && dbl)) {	// FSQRT, FCVT
			int od = opc == 3 ? dbl : opc == 5;
			enc(pf, opc == 3 ? 0x0f51 : 0x0f5a, 0, vop(rn, 0));	// sqrts? / cvts?2s?
			struct cold *k = nan_cold(od);
			vres(rd, od);
			cold_back(k);
			return 1;
		}
		return 0;
	}
	return 0;
}

// a vector result in xmm0 into Vd: q = 0 clears the top half
static void vstore_q(int rd, int q)
{
	if (q) enc(0, 0x0f11, 0, vop(rd, 0));		// movups
	else { enc(P66, 0x0fd6, 0, vop(rd, 0)); sti64(vop(rd, 8), 0); }	// movq [v], xmm0
}

static int t_simd(u32 insn)
{
	int rd = BITS(insn, 4, 0), rn = BITS(insn, 9, 5), rm = BITS(insn, 20, 16), q = BIT(insn, 30);
	int size = BITS(insn, 23, 22);
	if ((insn & 0x9ff80400) == 0x0f000400 && !BIT(insn, 11)) {	// MOVI, MVNI, FMOV vector immediate
		int op = BIT(insn, 29), cmode = BITS(insn, 15, 12), imm8 = BITS(insn, 18, 16) << 5 | BITS(insn, 9, 5);
		if (cmode < 12 && (cmode & 1)) return 0;	// ORR, BIC: they read Vd
		if (op && cmode == 15 && !q) return 0;
		u64 imm = 0;
		switch (cmode >> 1) {
		case 0: case 1: case 2: case 3: imm = (u64)imm8 << (8 * (cmode >> 1)); imm |= imm << 32; break;
		case 4: case 5: imm = (u64)imm8 << (8 * ((cmode >> 1) & 1)); imm |= imm << 16; imm |= imm << 32; break;
		case 6: imm = cmode & 1 ? (u64)imm8 << 16 | 0xffff : (u64)imm8 << 8 | 0xff; imm |= imm << 32; break;
		default:
			if (!(cmode & 1) && !op) imm = imm8 * 0x0101010101010101ull;
			else if (!(cmode & 1)) { for (int i = 0; i < 8; i++) if (imm8 >> i & 1) imm |= 0xffull << (8 * i); }
			else if (!op) { imm = fp_imm(imm8, 0); imm |= imm << 32; }
			else imm = fp_imm(imm8, 1);
			break;
		}
		if (op && cmode < 14) imm = ~imm;	// MVNI
		movi(RAX, imm);
		st(W, vop(rd, 0), RAX);
		if (q) st(W, vop(rd, 8), RAX); else sti64(vop(rd, 8), 0);
		return 1;
	}
	if ((insn & 0xbfe0fc00) == 0x0e000c00) {	// DUP Vd.T, general
		int imm5 = BITS(insn, 20, 16), esz = __builtin_ctz(imm5 | 0x20);
		if (esz > 3 || (esz == 3 && !q)) return 0;
		static const u64 rep[4] = { 0x0101010101010101ull, 0x0001000100010001ull, 0x0000000100000001ull, 1 };
		gld(RAX, rn, 0, esz == 3);
		if (esz == 0) enc(0, 0x0fb6, RAX, R(RAX));
		if (esz == 1) enc(0, 0x0fb7, RAX, R(RAX));
		if (esz < 3) { movi(RCX, rep[esz]); enc(W, 0x0faf, RAX, R(RCX)); }
		st(W, vop(rd, 0), RAX);
		if (q) st(W, vop(rd, 8), RAX); else sti64(vop(rd, 8), 0);
		return 1;
	}
	if ((insn & 0xbfe0fc00) == 0x0e003c00 || (insn & 0xbfe0fc00) == 0x0e002c00) {	// UMOV, SMOV
		int imm5 = BITS(insn, 20, 16), esz = __builtin_ctz(imm5 | 0x20), sx = BIT(insn, 12) == 0;
		if (esz > 3) return 0;
		if (!sx && (esz == 3) != q) return 0;
		if (sx && (esz > 2 || (esz == 2 && !q))) return 0;
		int off = (imm5 >> (esz + 1)) << esz;
		struct op m = vop(rn, off);
		if (esz == 3) ld(W, RAX, m);
		else if (esz == 2) { if (sx) enc(W, 0x63, RAX, m); else ld(0, RAX, m); }
		else enc(sx && q ? W : 0, esz ? (sx ? 0x0fbf : 0x0fb7) : (sx ? 0x0fbe : 0x0fb6), RAX, m);
		gst(RAX, rd, 0);
		return 1;
	}
	if ((insn & 0xffe0fc00) == 0x4e001c00) {	// INS Vd.T[i], general
		int imm5 = BITS(insn, 20, 16), esz = __builtin_ctz(imm5 | 0x20);
		if (esz > 3) return 0;
		int off = (imm5 >> (esz + 1)) << esz;
		gld(RAX, rn, 0, esz == 3);
		struct op m = vop(rd, off);
		if (esz == 0) enc(BYTE, 0x88, RAX, m);
		else if (esz == 1) enc(P66, 0x89, RAX, m);
		else st(esz == 3, m, RAX);
		return 1;
	}
	if ((insn & 0x9f20fc00) == 0x0e201c00) {	// AND, BIC, ORR, ORN, EOR (vector)
		int u = BIT(insn, 29);
		if (u && size) return 0;	// BSL, BIT, BIF: the interpreter
		enc(0, 0x0f10, 1, vop(rn, 0));	// movups xmm1, Vn
		enc(0, 0x0f10, 0, vop(rm, 0));	// movups xmm0, Vm
		if (u) enc(P66, 0x0fef, 0, R(1));			// pxor
		else switch (size) {
		case 0: enc(P66, 0x0fdb, 0, R(1)); break;		// pand
		case 1: enc(P66, 0x0fdf, 0, R(1)); break;		// pandn: ~m & n
		case 2: enc(P66, 0x0feb, 0, R(1)); break;		// por
		default:
			enc(P66, 0x0f76, 2, R(2));			// pcmpeqd xmm2, xmm2: all ones
			enc(P66, 0x0fef, 0, R(2));
			enc(P66, 0x0feb, 0, R(1));
			break;
		}
		vstore_q(rd, q);
		return 1;
	}
	if ((insn & 0x9f20fc00) == 0x0e208400 || ((insn & 0xbf20fc00) == 0x2e208c00 && size < 3)) {	// ADD, SUB, CMEQ (vector)
		int u = BIT(insn, 29), cmeq = (insn & 0xbf20fc00) == 0x2e208c00;
		if (size == 3 && !q) return 0;
		static const u8 add[4] = { 0xfc, 0xfd, 0xfe, 0xd4 }, sub[4] = { 0xf8, 0xf9, 0xfa, 0xfb }, eq[3] = { 0x74, 0x75, 0x76 };
		enc(0, 0x0f10, 0, vop(rn, 0));
		enc(0, 0x0f10, 1, vop(rm, 0));
		enc(P66, 0x0f00 | (cmeq ? eq[size] : u ? sub[size] : add[size]), 0, R(1));
		vstore_q(rd, q);
		return 1;
	}
	if ((insn & 0x9f3fec00) == 0x0e200800 && has_ssse3) {	// REV64, REV32, REV16 (vector): one pshufb
		int op = BIT(insn, 29) << 1 | BIT(insn, 12);	// 0 REV64, 1 REV16, 2 REV32
		static const int cont[3] = { 3, 1, 2 };	// container, log2 bytes
		if (op == 3 || size >= cont[op]) return 0;
		u8 *m = rev_mask[op][size];
		movi(RCX, (u64)(uintptr_t)m);
		enc(0, 0x0f10, 0, vop(rn, 0));
		enc(P66, 0x0f3800, 0, M(RCX, 0));		// pshufb xmm0, [mask]
		vstore_q(rd, q);
		return 1;
	}
	if ((insn & 0xbf3ffc00) == 0x0e209800 && size < 3) {	// CMEQ (zero)
		static const u8 eq[3] = { 0x74, 0x75, 0x76 };
		enc(0, 0x0f10, 0, vop(rn, 0));
		enc(0, 0x0f57, 1, R(1));
		enc(P66, 0x0f00 | eq[size], 0, R(1));
		vstore_q(rd, q);
		return 1;
	}
	return 0;
}

// ---------- block translation ----------

static u64 nblocks, n_dispatch, nchecked, nskipped;
static volatile u64 nflushes;	// also the generation of the code cache
static int blk_nocheck, blk_svc;

static void cold_emit(void)
{
	for (int i = 0; i < ncold; i++) {
		struct cold *k = &colds[i];
		for (int j = 0; j < k->ns; j++) patch(k->slot[j], E);
		if (k->kind == K_BUDGET) { store_pc(k->pc); exit_epi(); continue; }
		if (k->kind == K_INTERP) {	// the whole instruction again, from memory
			ra_store_snap(&k->pre);
			emit_interp_raw(k->pc, k->insn);
		}
		// the interpreter may have written translated code: leave with pc past it
		alu_mi(0, A_CMP, C(DIRTYOFF), 0);
		u8 *nd = jcc(CC_E);
		ic_giveback(k->n);
		exit_epi();
		patch(nd, E);
		if (k->back) { ra_load_snap(&k->post); jmp_to(k->back); }
		else exit_epi();
	}
}

static u8 *translate(struct cpu *c, u64 va, int *ninsn)
{
	(void)c;
	if ((size_t)(code_end - code_ptr) < 65536) return NULL;
	E = code_ptr;
	jit_fail = 0;
	ncold = 0;
	nicfix = 0;
	hf = hf_next = HF_NONE;
	blk_nocheck = blk_svc = 0;
	cur_pc = va;
	u32 accs0 = naccs;
	u8 *start = E;
	struct cold *bud = cold_new(K_BUDGET);
	bud->pc = va;
	enc(0, 0xff, 1, C(BUDOFF));		// dec dword [budget]
	cold_jcc(bud, CC_S);
	enc(W, 0x81, A_ADD, C(ICOFF));		// add qword [icount], n
	u8 *icimm = E; b4(0);
	ra_reset();
	u64 pc = va;
	int n = 0, ended = 0;
	while (n < max_insns && !ended) {
		u32 insn;
		memcpy(&insn, (u8 *)(uintptr_t)(mem_base + pc), 4);
		// the lockstep check runs system calls on their own
		if (jit_check && (insn & 0xffe0001f) == 0xd4000001 && n) break;
		cur_pc = pc; cur_insn = insn;
		n++;
		cur_n = n;
		hf = hf_next;
		hpinned = 0;
		hf_next = HF_NONE;
		u32 op0 = BITS(insn, 28, 25);
		int handled = 0;
		if ((insn & 0xffc00000) == 0xd5000000) {
			int k = t_system(insn);
			if ((insn & 0xffffff80) == 0xd53be000) blk_nocheck = 1;
			if (k > 0) handled = 1;
			else {	// the interpreter, and DC/IC go back to the dispatcher, which sees any write to code
				emit_interp(cur_pc, insn);
				if (k < 0) { exit_plain(); ended = 1; break; }
				handled = 1;
			}
		} else if (op0 == 10 || op0 == 11) {
			side_ok = n < max_insns && ((pc + 4) & 0xfff) && !superblock_off;
			int k = t_branch(insn);
			if (k < 0) {	// SVC, BRK, pointer-auth branches, ERET: interpreter, then the dispatcher
				if ((insn & 0xffe0001f) == 0xd4000001) {
					// the call runs outside of the block: it may sleep, and never return
					blk_svc = 1;
					ra_flush();
					store_pc(cur_pc);
					sti32(C(SVCOFF), BITS(insn, 20, 5) + 1);
					exit_epi();
					ended = 1;
					break;
				}
				emit_interp(cur_pc, insn);
				exit_plain();
				ended = 1;
				break;
			}
			if (k) { ended = 1; break; }
			handled = 1;
		} else if (op0 == 8 || op0 == 9) handled = t_dp_imm(insn);
		else if ((op0 == 7 || op0 == 15) && !fp_off) {
			int c0 = ncold;
			handled = BIT(insn, 28) ? t_fp(insn) : t_simd(insn);
			if (!handled) ncold = c0;
		}
		else if (op0 == 5 || op0 == 13) handled = t_dp_reg(insn);
		else if ((op0 & 5) == 4) {
			int c0 = ncold;
			handled = t_ldst(insn);
			if (!handled) ncold = c0;
			else if (ncold == c0 + 1 && !colds[c0].ns) ncold = c0;	// no slow path was needed
		}
		if (!handled) {
			emit_interp(cur_pc, insn);
			if ((op0 & 5) == 4) {	// a store may have hit translated code
				struct cold *d = cold_new(K_DIRTY);
				alu_mi(0, A_CMP, C(DIRTYOFF), 0);
				cold_jcc(d, CC_NE);
			}
		}
		pc += 4;
		if (!(pc & 0xfff)) break;	// blocks stay inside one page
	}
	if (!ended) exit_direct(pc);
	cold_emit();
	memcpy(icimm, &n, 4);
	for (int i = 0; i < nicfix; i++) { u32 k = n - icfix[i].n; memcpy(icfix[i].imm, &k, 4); }
	if (jit_fail) { naccs = accs0; return NULL; }
	code_ptr = E;
	*ninsn = n;
	return start;
}

// ---------- block cache ----------

struct jblock { u64 va; u8 *body; };
static struct jblock *htab;
static u32 hmask, hcount;
static u64 *cpages;		// pages holding translated code, open addressing, 0 = empty
static u32 cpmask, cpcount;

static u32 hash64(u64 v) { v ^= v >> 29; v *= 0xbf58476d1ce4e5b9ull; return (u32)(v ^ v >> 32); }

static struct jblock *hfind(u64 va)
{
	u32 h = hash64(va) & hmask;
	while (htab[h].body && htab[h].va != va) h = (h + 1) & hmask;
	return &htab[h];
}
static void hgrow(void)
{
	struct jblock *old = htab;
	u32 on = hmask + 1;
	hmask = on * 2 - 1;
	htab = calloc(hmask + 1, sizeof *htab);
	for (u32 i = 0; i < on; i++) if (old[i].body) *hfind(old[i].va) = old[i];
	free(old);
}
static int cpage_has(u64 pg)
{
	u32 h = hash64(pg) & cpmask;
	while (cpages[h]) { if (cpages[h] == pg + 1) return 1; h = (h + 1) & cpmask; }
	return 0;
}
static void cpage_add(u64 pg)
{
	if (cpage_has(pg)) return;
	if (++cpcount * 2 > cpmask) {
		u64 *old = cpages;
		u32 on = cpmask + 1;
		cpmask = on * 2 - 1;
		cpages = calloc(cpmask + 1, sizeof *cpages);
		cpcount = 1;
		for (u32 i = 0; i < on; i++) if (old[i]) { u32 h = hash64(old[i] - 1) & cpmask; while (cpages[h]) h = (h + 1) & cpmask; cpages[h] = old[i]; cpcount++; }
		free(old);
	}
	u32 h = hash64(pg) & cpmask;
	while (cpages[h]) h = (h + 1) & cpmask;
	cpages[h] = pg + 1;
}

static u64 smap_idx(u64 pg) { return smap_mask ? pg & smap_mask : pg; }

// a block on page pg: stores there and on the page below take the slow path
static void mark_code(struct cpu *c, u64 va)
{
	u64 pg = va >> 12;
	cpage_add(pg);
	if (!smap_mask && pg >= smap_pages) return;
	smap[smap_idx(pg)] = 1;
	if (pg) smap[smap_idx(pg - 1)] = 1;
	if (c->codemap) {
		if (c->codemap_mask) c->codemap[pg & c->codemap_mask] = 1;
		else if (va >= c->codemap_base && ((va - c->codemap_base) >> 12) < c->codemap_pages) c->codemap[(va - c->codemap_base) >> 12] = 1;
	}
}

// ---------- threads ----------

// Translating, chaining and flushing happen under one lock. Translated code runs without
// it, so before a flush reuses the code, every other CPU has to be out of it: their
// budgets are taken away, which ends the current block chain, and new entries wait.
static pthread_mutex_t jit_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct cpu *jit_cpus;
static volatile int jit_stop;

static void lock_jit(struct cpu *c) { pthread_mutex_lock(&jit_mutex); c->jit_locked = 1; }
static void unlock_jit(struct cpu *c) { c->jit_locked = 0; pthread_mutex_unlock(&jit_mutex); }

static void stop_others(struct cpu *c)
{
	__atomic_store_n(&jit_stop, 1, __ATOMIC_SEQ_CST);
	for (struct cpu *o = jit_cpus; o; o = o->jnext) {
		if (o == c) continue;
		for (int i = 0; __atomic_load_n(&o->in_code, __ATOMIC_SEQ_CST); i++) {
			// again each time: a dec in the block can overwrite it
			__atomic_store_n(&o->jit_budget, 0, __ATOMIC_SEQ_CST);
			if (i > 100) sched_yield();
		}
	}
}

static void jit_flush(struct cpu *c)
{
	stop_others(c);
	memset(htab, 0, (hmask + 1) * sizeof *htab);
	hcount = 0;
	memset(cpages, 0, (cpmask + 1) * sizeof *cpages);
	cpcount = 0;
	memset(smap, 0, smap_mask ? smap_mask + 1 : smap_pages);
	if (c->codemap) memset(c->codemap, 0, c->codemap_mask ? c->codemap_mask + 1 : c->codemap_pages);
	code_ptr = code_base;
	naccs = 0;
	__atomic_store_n(&nflushes, nflushes + 1, __ATOMIC_SEQ_CST);
	__atomic_store_n(&jit_stop, 0, __ATOMIC_SEQ_CST);
}

// back in the dispatcher by a longjmp out of a helper or a fault
void jit_unlock_cpu(struct cpu *c)
{
	__atomic_store_n(&c->in_code, 0, __ATOMIC_SEQ_CST);
	c->svc_exit = 0;
	if (c->jit_locked) { wlog.on = 0; unlock_jit(c); }
}

static void jc_clear(struct cpu *c)
{
	struct jcent *jc = c->jcx;
	for (int i = 0; i < JC_N; i++) jc[i].va = 1;	// never a valid pc
	c->jit_gen = nflushes;
}

void jit_add_cpu(struct cpu *c)
{
	if (posix_memalign(&c->jcx, 64, JC_N * sizeof(struct jcent))) return;
	lock_jit(c);
	jc_clear(c);
	c->jnext = jit_cpus;
	jit_cpus = c;
	c->jit = 1;
	unlock_jit(c);
}

void jit_remove_cpu(struct cpu *c)
{
	if (!c->jcx) return;
	lock_jit(c);
	for (struct cpu **p = &jit_cpus; *p; p = &(*p)->jnext)
		if (*p == c) { *p = c->jnext; break; }
	unlock_jit(c);
	free(c->jcx);
	c->jcx = NULL;
	c->jit = 0;
}

void jit_fork_lock(struct cpu *c) { lock_jit(c); }
void jit_fork_unlock(struct cpu *c, int child)
{
	if (child) { jit_cpus = c; c->jnext = NULL; }	// the other threads stayed behind
	unlock_jit(c);
}

int jit_in_code(u64 pc) { return code_buf && pc >= (u64)(uintptr_t)code_buf && pc < (u64)(uintptr_t)code_end; }
u64 jit_leave_pc(void) { return (u64)(uintptr_t)epi_stub; }

int jit_fault_state(struct cpu *c, u64 pc, const u64 *regs)
{
	u32 at = (u32)(pc - (u64)(uintptr_t)code_buf), lo = 0, n = __atomic_load_n(&naccs, __ATOMIC_ACQUIRE), hi = n;
	while (lo < hi) {
		u32 mid = lo + (hi - lo) / 2;
		if (accs[mid].at < at) lo = mid + 1; else hi = mid;
	}
	const struct access *a = &accs[lo];
	if (lo >= n || a->at != at) return 0;
	for (int i = 0; i < NPOOL; i++) {
		if (!(a->dirty >> i & 1)) continue;
		int g = a->g[i];
		if (g == 31) c->sp[0] = regs[pool[i]]; else c->x[g] = regs[pool[i]];
	}
	c->pc = a->pc;
	return 1;
}

// a store noted a code page: flush when any noted page really holds translations
static void handle_dirty(struct cpu *c)
{
	int n = c->ndirty, hit = n > DIRTY_MAX;
	for (int i = 0; i < n && i < DIRTY_MAX && !hit; i++) hit = cpage_has((c->dirty_pg[i] - c->codemap_base) >> 12);
	c->ndirty = 0;
	c->jit_dirty = 0;
	if (hit) jit_flush(c);
	jit_inval_total += hit;
}

// ---------- stubs ----------

static void gen_stubs(void)
{
	E = code_buf;
	// enter(cpu, body): save the callee-saved registers, set the fixed ones, jump in.
	// Six pushes and the sub keep rsp 16-byte aligned for calls from blocks.
	enter_stub = E;
	b1(0x55); b1(0x53); b1(0x41); b1(0x54); b1(0x41); b1(0x55); b1(0x41); b1(0x56); b1(0x41); b1(0x57);
	alu_ri(W, A_SUB, RSP, 8);
	lea(W, RBP, M(RDI, BIAS));
	movi(R15, mem_base);
	movi(R14, (u64)(uintptr_t)smap);
	ld(W, R13, C(JCXOFF));
	movi(R12, (u64)(uintptr_t)nzcv_tab);
	enc(0, 0xff, 4, R(RSI));		// jmp rsi
	epi_stub = E;
	alu_ri(W, A_ADD, RSP, 8);
	b1(0x41); b1(0x5f); b1(0x41); b1(0x5e); b1(0x41); b1(0x5d); b1(0x41); b1(0x5c); b1(0x5b); b1(0x5d); b1(0xc3);
	// direct exits: pc in rax, the return address past "jmp rel32; mov; call"
	for (int v = 0; v < 2; v++) {
		u8 **p = v ? &exit_stub64 : &exit_stub32;
		*p = E;
		b1(0x59);					// pop rcx
		alu_ri(W, A_SUB, RCX, v ? 19 : 14);		// back to the jmp's rel32
		st(W, C(PCOFF), RAX);
		movi(RDX, (u64)(uintptr_t)code_buf);
		alu_rr(W, A_SUB, RCX, RDX);
		st(0, C(LASTOFF), RCX);
		exit_plain();
	}
	code_base = (u8 *)(((uintptr_t)E + 63) & ~(uintptr_t)63);
	code_ptr = code_base;
}

// ---------- lockstep check ----------

// A64X_JITCHECK: every block runs in the interpreter first, its memory writes logged
// with the old values and undone, then translated from the same state. Registers and
// the written memory must agree.
typedef void (*enterfn)(struct cpu *, u8 *);
static struct cpu snap, ires;
static u8 *host(u64 va) { return (u8 *)(uintptr_t)(mem_base + va); }
static void run_one(struct cpu *c, u8 *body)
{
	c->jit_budget = 1;
	c->jit_last_exit = 0;
	((enterfn)enter_stub)(c, body);
}

static void check_block(struct cpu *c, u8 *body, int n, u64 va)
{
	if (blk_nocheck || blk_svc) { run_one(c, body); nskipped++; return; }
	memcpy(&snap, c, offsetof(struct cpu, tlb));
	memset(&wlog, 0, sizeof wlog);
	wlog.on = 1;
	for (int i = 0; i < n; i++) {
		u32 insn;
		memcpy(&insn, host(c->pc), 4);
		c->icount++;
		interp_one(c, insn);
	}
	wlog.on = 0;
	struct wlog wi = wlog;
	int big = 0;
	for (int k = 0; k < wi.n; k++) big |= wi.e[k].size > 8;
	if (wi.n >= 16 || big) { nskipped++; return; }	// writes the log cannot undo: the interpreter's result stands
	memcpy(&ires, c, offsetof(struct cpu, tlb));
	for (int k = wi.n - 1; k >= 0; k--) memcpy(host(wi.e[k].va), &wi.e[k].old, wi.e[k].size);
	memcpy(c, &snap, offsetof(struct cpu, tlb));
	run_one(c, body);
	nchecked++;
	u8 got[16][8];
	for (int k = 0; k < wi.n; k++) memcpy(got[k], host(wi.e[k].va), wi.e[k].size);
	for (int k = wi.n - 1; k >= 0; k--) memcpy(host(wi.e[k].va), &wi.e[k].old, wi.e[k].size);
	for (int k = 0; k < wi.n; k++) memcpy(host(wi.e[k].va), &wi.e[k].v, wi.e[k].size);
	int bad = memcmp(ires.x, c->x, sizeof c->x) || ires.sp[0] != c->sp[0] || ires.pc != c->pc ||
	    ires.nzcv != c->nzcv || memcmp(ires.v, c->v, sizeof c->v) || ires.tpidr0 != c->tpidr0;
	int badmem = 0;
	for (int k = 0; k < wi.n; k++) badmem |= memcmp(got[k], host(wi.e[k].va), wi.e[k].size) != 0;
	if (!bad && !badmem) return;
	fprintf(stderr, "a64x: JIT MISMATCH block %llx, %d insns\n", (unsigned long long)va, n);
	for (int i = 0; i < n; i++) { u32 w; memcpy(&w, host(va + 4 * i), 4); fprintf(stderr, "  %llx: %08x\n", (unsigned long long)(va + 4 * i), w); }
	for (int i = 0; i < 31; i++)
		if (ires.x[i] != c->x[i])
			fprintf(stderr, "  x%d before=%llx jit=%llx interp=%llx\n", i, (unsigned long long)snap.x[i],
			    (unsigned long long)c->x[i], (unsigned long long)ires.x[i]);
	for (int i = 0; i < 32; i++)
		if (memcmp(&ires.v[i], &c->v[i], 16))
			fprintf(stderr, "  v%d jit=%016llx:%016llx interp=%016llx:%016llx\n", i, (unsigned long long)c->v[i].d[1],
			    (unsigned long long)c->v[i].d[0], (unsigned long long)ires.v[i].d[1], (unsigned long long)ires.v[i].d[0]);
	for (int k = 0; k < wi.n; k++) {
		u64 g = 0;
		memcpy(&g, got[k], wi.e[k].size);
		fprintf(stderr, "  write %llx/%d interp=%llx jit=%llx\n", (unsigned long long)wi.e[k].va, wi.e[k].size,
		    (unsigned long long)wi.e[k].v, (unsigned long long)g);
	}
	fprintf(stderr, "  sp jit=%llx interp=%llx pc jit=%llx interp=%llx nzcv before=%x jit=%x interp=%x\n",
	    (unsigned long long)c->sp[0], (unsigned long long)ires.sp[0], (unsigned long long)c->pc,
	    (unsigned long long)ires.pc, snap.nzcv, c->nzcv, ires.nzcv);
	exit(3);
}

// A64X_JITFUZZ=n[:seed]: n random instructions from the classes this backend
// translates, each from a random state, checked like A64X_JITCHECK in a forked child so
// faults and undefined encodings only end that case
static u64 rng = 88172645463325252ull;
static int fuzz_fp;
static u64 rnd(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return rng; }

static void fuzz_state(struct cpu *c, u64 data)
{
	for (int i = 0; i < 31; i++) {
		switch (rnd() % 4) {
		case 0: c->x[i] = data + 0x8000 + (rnd() % 0x2000) - 0x1000; break;
		case 1: c->x[i] = rnd() % 256; break;
		case 2: c->x[i] = (s64)(s32)rnd(); break;
		default: c->x[i] = rnd(); break;
		}
	}
	c->sp[0] = data + 0x8000 + (rnd() % 0x1000) * 16 - 0x8000 / 2;
	c->nzcv = (u32)rnd() & 0xf0000000;
	for (int i = 0; i < 32; i++) {
		// random bits are mostly huge or tiny as floats, so also small whole and halved numbers
		switch (rnd() % 3) {
		case 0: c->v[i].d[0] = rnd(); c->v[i].d[1] = rnd(); break;
		case 1: c->v[i].df[0] = (double)(s32)(rnd() % 2001 - 1000) / 2; c->v[i].d[1] = rnd(); break;
		default:
			for (int j = 0; j < 4; j++) c->v[i].f[j] = (float)(s32)(rnd() % 2001 - 1000) / 4;
			break;
		}
	}
	c->excl_valid = rnd() & 1;
	c->excl_addr = c->x[rnd() % 31];
}

// the FP and AdvSIMD forms the translator takes, fixed bits and their values, so the
// fuzzer reaches them more often than random bits would
static const u32 fuzz_fp_forms[][2] = {
	{ 0x9f3fec00, 0x0e200800 }, { 0xbf3ffc00, 0x0e209800 }, { 0x9f20fc00, 0x0e208400 },
	{ 0xbf20fc00, 0x2e208c00 }, { 0x9f20fc00, 0x0e201c00 }, { 0xffe0fc00, 0x4e001c00 },
	{ 0xbfe0fc00, 0x0e003c00 }, { 0xbfe0fc00, 0x0e002c00 }, { 0xbfe0fc00, 0x0e000c00 },
	{ 0x9ff80c00, 0x0f000400 }, { 0xff200c00, 0x1e200800 }, { 0xff20fc07, 0x1e202000 },
	{ 0xff200c00, 0x1e200c00 }, { 0xff207c00, 0x1e204000 }, { 0xff201fe0, 0x1e201000 },
	{ 0x7f20fc00, 0x1e200000 }, { 0xff000000, 0x1f000000 },
};

static u32 fuzz_insn(void)
{
	if (fuzz_fp && rnd() % 4 == 0) {
		const u32 *f = fuzz_fp_forms[rnd() % (sizeof fuzz_fp_forms / sizeof fuzz_fp_forms[0])];
		return ((u32)rnd() & ~f[0]) | f[1];
	}
	for (;;) {
		u32 w = (u32)rnd();
		switch (rnd() % (fuzz_fp ? 8 : 5)) {
		case 5: w = (w & ~0x0e000000u) | 0x0e000000u; break;		// FP and AdvSIMD
		case 6: w = (w & ~0x7e000000u) | 0x1e000000u | (rnd() % 4 ? 0 : 0x01000000u); break;	// scalar FP
		case 7: w = (w & ~0x9f000000u) | (rnd() % 2 ? 0x0e000000u : 0x0f000000u); break;	// vector
		case 0: w = (w & ~0x1c000000u) | 0x10000000u; break;		// data processing, immediate
		case 1: case 2: w = (w & ~0x0e000000u) | 0x0a000000u; break;	// data processing, register
		case 3: w = (w & ~0x0a000000u) | 0x08000000u; break;		// loads and stores
		default: w = (w & ~0x1c000000u) | 0x14000000u; break;		// branches and system
		}
		if ((w & 0xff000000u) == 0xd4000000u) continue;	// SVC and friends would run real system calls
		if ((w & 0xffc00000u) == 0xd5000000u && rnd() % 8) continue;	// mostly skip system
		return w;
	}
}

static void jit_fuzz(struct cpu *c, const char *arg)
{
	u64 n = strtoull(arg, NULL, 0), ok = 0, fault = 0, undef = 0, bad = 0;
	const char *sd = strchr(arg, ':');
	if (sd) rng = strtoull(sd + 1, NULL, 0) * 2 + 1;
	fuzz_fp = !fp_off;
	u64 code = 0x10200000, data = 0x10400000;
	if (mem_limit && data + 0x20000 > mem_limit) { fprintf(stderr, "a64x: no room to fuzz\n"); exit(1); }
	max_insns = 1;
	for (u64 i = 0; i < n; i++) {
		u32 insn = fuzz_insn();
		u64 pc = code + 0x800;
		memcpy(host(pc), &insn, 4);
		pid_t p = getenv("A64X_JITFUZZ_NOFORK") && i == n - 1 ? 0 : fork();	// the last case in-process, for a debugger
		if (!p) {
			c->pc = pc;
			fuzz_state(c, data);
			code_ptr = code_base;
			int len;
			u8 *fn = translate(c, pc, &len);
			if (!fn) _exit(4);
			mark_code(c, pc);
			blk_nocheck = blk_svc = 0;
			check_block(c, fn, len, pc);
			_exit(0);
		}
		int st;
		waitpid(p, &st, 0);
		if (WIFEXITED(st) && WEXITSTATUS(st) == 0) ok++;
		else if (WIFEXITED(st) && WEXITSTATUS(st) == 139) fault++;
		else if (WIFEXITED(st) && WEXITSTATUS(st) == 132) undef++;
		else {
			bad++;
			fprintf(stderr, "a64x: fuzz case %llu insn %08x: %s %d\n", (unsigned long long)i, insn,
			    WIFSIGNALED(st) ? "signal" : "exit", WIFSIGNALED(st) ? WTERMSIG(st) : WEXITSTATUS(st));
			if (bad >= 20) break;
		}
	}
	fprintf(stderr, "[jitfuzz: %llu ok, %llu guest faults, %llu undefined, %llu bad]\n", (unsigned long long)ok,
	    (unsigned long long)fault, (unsigned long long)undef, (unsigned long long)bad);
	exit(bad ? 3 : 0);
}

// ---------- dispatcher ----------

int jit_available(void) { return 1; }
static void stats_sigterm(int sig) { (void)sig; exit(0); }

static void jit_report(struct cpu *c)
{
	fprintf(stderr, "[jit-x86_64: %llu blocks, %llu flushes, %llu dispatches, %llu fallbacks, code %u KB, icount %llu]\n",
	    (unsigned long long)nblocks, (unsigned long long)nflushes, (unsigned long long)n_dispatch,
	    (unsigned long long)nfallback, (unsigned)((code_ptr - code_base) >> 10), (unsigned long long)c->icount);
	if (jit_check) fprintf(stderr, "  jitcheck: %llu blocks compared, %llu skipped\n", (unsigned long long)nchecked, (unsigned long long)nskipped);
	for (int i = 0; i < 4096; i++)
		if (fb_h12[i] * 200 > nfallback && fb_h12[i]) fprintf(stderr, "  fallback %08x x%llu\n", fb_ex[i], (unsigned long long)fb_h12[i]);
}
static struct cpu *stats_cpu;
static void stats_exit(void) { if (stats_cpu) jit_report(stats_cpu); }

void jit_init(struct cpu *c)
{
	if (!c->user) return;	// system mode: the interpreter, until this backend has a TLB path
	mem_base = (u64)(uintptr_t)user_gbase;
	mem_limit = user_gsize;
	if (getenv("A64X_CODEKB")) code_size = (size_t)atoi(getenv("A64X_CODEKB")) << 10;
	code_buf = mmap(NULL, code_size, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (code_buf == MAP_FAILED) { code_buf = NULL; perror("a64x: jit mmap"); return; }
	// one for each 8 bytes of code is more than there can be, only what is used takes memory
	maxaccs = code_size / 8;
	accs = mmap(NULL, maxaccs * sizeof *accs, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (accs == MAP_FAILED) { accs = NULL; perror("a64x: jit mmap"); return; }
	code_end = code_buf + code_size;
	if (mem_limit) { smap_pages = mem_limit >> 12; smap_mask = 0; }
	else { smap_mask = (1u << 22) - 1; smap_pages = smap_mask + 1; }
	smap = calloc(smap_pages, 1);
	hmask = 65535;
	htab = calloc(hmask + 1, sizeof *htab);
	cpmask = 4095;
	cpages = calloc(cpmask + 1, sizeof *cpages);
	flags_init();
	cond_init();
	unsigned a, b, cx, d;
	has_lzcnt = __get_cpuid(0x80000001, &a, &b, &cx, &d) && (cx & (1u << 5)) && !getenv("A64X_NOLZCNT");
	// FMA3, and the OS saving AVX state, for the fused multiply-adds
	has_fma = __get_cpuid(1, &a, &b, &cx, &d) && (cx & (1u << 12)) && (cx & (1u << 27)) && !getenv("A64X_NOFMA");
	has_ssse3 = __get_cpuid(1, &a, &b, &cx, &d) && (cx & (1u << 9));
	rev_init();
	fp_off = getenv("A64X_NOFP") != NULL;
	if (getenv("A64X_JITCHECK")) { jit_check = 1; chain_on = 0; superblock_off = 1; }
	if (getenv("A64X_NOCHAIN")) chain_on = 0;
	if (getenv("A64X_NOSUPER")) superblock_off = 1;
	if (getenv("A64X_NOFUSE")) fuse_off = 1;
	if (getenv("A64X_NORA")) ra_off = 1;
	if (getenv("A64X_MAXINSN")) max_insns = atoi(getenv("A64X_MAXINSN"));
	if (max_insns > MAX_INSNS) max_insns = MAX_INSNS;
	if (max_insns < 1) max_insns = 1;
	jit_stats = getenv("A64X_JITSTATS") != NULL;
	if (getenv("A64X_JITDUMP")) dump_f = fopen(getenv("A64X_JITDUMP"), "wb");
	if (jit_stats || jit_check) { signal(SIGTERM, stats_sigterm); stats_cpu = c; atexit(stats_exit); }
	gen_stubs();
	jit_add_cpu(c);
}

// the block at va, translated if need be. Under the lock, NULL never comes back
static u8 *find_block(struct cpu *c, u64 va)
{
	struct jblock *b = hfind(va);
	if (b->body) return b->body;
	int n = 0;
	// marked before the code is read, so a store by another thread meanwhile is noticed
	mark_code(c, va);
	u8 *fn = translate(c, va, &n);
	if (!fn) {
		jit_flush(c);
		mark_code(c, va);
		fn = translate(c, va, &n);
		if (!fn) { fprintf(stderr, "a64x: jit translate failed at %llx\n", (unsigned long long)va); exit(1); }
		b = hfind(va);
	}
	if (dump_f) { fprintf(dump_f, "B %llx %d %u\n", (unsigned long long)va, n, (unsigned)(code_ptr - fn)); fwrite(fn, 1, code_ptr - fn, dump_f); fputc('\n', dump_f); }
	b->va = va; b->body = fn;
	nblocks++;
	jit_blocks_total++;
	if (++hcount * 2 > hmask) hgrow();
	return fn;
}

// the system call a block ended at, outside of the code cache
static void run_svc(struct cpu *c)
{
	u32 imm = c->svc_exit - 1;
	c->svc_exit = 0;
	c->cur_insn = 0xd4000001 | imm << 5;
	c->pc += 4;
	c->m->svc(c, imm);
}

void jit_loop(struct cpu *c, u64 end)
{
	u8 *prev_slot = NULL;
	u64 prev_target = 0, prev_gen = 0;
	if (getenv("A64X_JITFUZZ")) jit_fuzz(c, getenv("A64X_JITFUZZ"));
	while (c->icount < end && !c->halted) {
		if (c->events && c->m->event) { c->events = 0; c->m->event(c); prev_slot = NULL; }
		if (c->jit_dirty) { lock_jit(c); handle_dirty(c); unlock_jit(c); prev_slot = NULL; }
		u64 va = c->pc;
		if (mem_limit && ((va & 3) || va >= mem_limit - 4)) { c->jit = 0; cpu_run(c, end - c->icount); return; }
		if (va & 3) raise_exc(c, 0x22, 0, va, 1);
		if (jit_check) {	// a fresh translation every time, checked against the interpreter
			int n = 0;
			(void)*(volatile u32 *)(uintptr_t)(mem_base + va);
			lock_jit(c);
			code_ptr = code_base;
			naccs = 0;
			mark_code(c, va);
			u8 *fn = translate(c, va, &n);
			if (!fn) { fprintf(stderr, "a64x: jit translate failed at %llx\n", (unsigned long long)va); exit(1); }
			check_block(c, fn, n, va);
			unlock_jit(c);
			if (c->svc_exit) run_svc(c);
			continue;
		}
		if (c->jit_gen != nflushes) { jc_clear(c); prev_slot = NULL; }
		struct jcent *jc = (struct jcent *)c->jcx + ((va >> 2) & (JC_N - 1));
		u8 *body = jc->va == va ? jc->body : NULL;
		if (!body || prev_slot) {
			// an unmapped pc faults here, before the lock. A block stays inside of its page
			if (!body) (void)*(volatile u32 *)(uintptr_t)(mem_base + va);
			lock_jit(c);
			body = find_block(c, va);
			if (c->jit_gen != nflushes) { jc_clear(c); prev_slot = NULL; }
			jc->va = va;
			jc->body = body;
			if (prev_slot && prev_target == va && prev_gen == nflushes)
				__atomic_store_n((s32 *)(void *)prev_slot, (s32)(body - (prev_slot + 4)), __ATOMIC_RELEASE);
			unlock_jit(c);
		}
		c->jit_budget = 4096;
		c->jit_last_exit = 0;
		__atomic_store_n(&c->in_code, 1, __ATOMIC_SEQ_CST);
		if (__atomic_load_n(&jit_stop, __ATOMIC_SEQ_CST) || c->jit_gen != __atomic_load_n(&nflushes, __ATOMIC_SEQ_CST)) {
			// a flush came in between: wait for it, the block is gone
			__atomic_store_n(&c->in_code, 0, __ATOMIC_SEQ_CST);
			lock_jit(c);
			unlock_jit(c);
			prev_slot = NULL;
			continue;
		}
		((enterfn)enter_stub)(c, body);
		__atomic_store_n(&c->in_code, 0, __ATOMIC_RELEASE);
		if (jit_stats) n_dispatch++;
		if (c->svc_exit) { prev_slot = NULL; run_svc(c); continue; }
		prev_slot = c->jit_last_exit ? code_buf + c->jit_last_exit : NULL;
		prev_target = c->pc;
		prev_gen = c->jit_gen;
	}
}

#endif
