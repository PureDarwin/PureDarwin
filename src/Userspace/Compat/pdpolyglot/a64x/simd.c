/* Copyright (c) 2026 Jonathan McAvin, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
/*
 * a64x - A64 SIMD and floating point (interpreter subset).
 */
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "a64.h"
#include "fp.h"

static inline u64 GX(struct cpu *c, int r) { return r == 31 ? 0 : c->x[r]; }
static inline u64 GXS(struct cpu *c, int r)
{
	return r == 31 ? c->sp[(c->el && c->spsel) ? 1 : 0] : c->x[r];
}
static inline void PX(struct cpu *c, int r, u64 v) { if (r != 31) c->x[r] = v; }
static inline void PXS(struct cpu *c, int r, u64 v)
{
	if (r == 31) c->sp[(c->el && c->spsel) ? 1 : 0] = v; else c->x[r] = v;
}

void fp_check(struct cpu *c)
{
	if (c->user) return;
	int fpen = BITS(c->cpacr, 21, 20);
	if (fpen == 3 || (fpen == 1 && c->el == 1)) return;
	raise_exc(c, 0x07, 0x1e00000, 0, 0);
}

/* element access */
static u64 vget(vreg *v, int esz, int i)
{
	switch (esz) {
	case 0: return v->b[i];
	case 1: return v->h[i];
	case 2: return v->s[i];
	default: return v->d[i];
	}
}
static void vset(vreg *v, int esz, int i, u64 x)
{
	switch (esz) {
	case 0: v->b[i] = x; break;
	case 1: v->h[i] = x; break;
	case 2: v->s[i] = x; break;
	default: v->d[i] = x; break;
	}
}

static void vld(struct cpu *c, int rt, u64 addr, int nbytes)
{
	vreg t;
	memset(&t, 0, sizeof t);
	if (nbytes == 16) {
		t.d[0] = mem_rd(c, addr, 8, ACC_R, 0);
		t.d[1] = mem_rd(c, addr + 8, 8, ACC_R, 0);
	} else {
		t.d[0] = mem_rd(c, addr, nbytes, ACC_R, 0);
	}
	c->v[rt] = t;
}

static void vst(struct cpu *c, int rt, u64 addr, int nbytes)
{
	if (nbytes == 16) {
		mem_wr(c, addr, 8, c->v[rt].d[0], 0);
		mem_wr(c, addr + 8, 8, c->v[rt].d[1], 0);
	} else {
		mem_wr(c, addr, nbytes, c->v[rt].d[0], 0);
	}
}

static int ldst_multi(struct cpu *c, u32 insn)
{
	/* LD1-4 / ST1-4 multiple structures, and single structure */
	int q = BIT(insn, 30), l = BIT(insn, 22), post = BIT(insn, 23);
	int rm = BITS(insn, 20, 16), rn = BITS(insn, 9, 5), rt = BITS(insn, 4, 0);
	int esz = BITS(insn, 11, 10);
	u64 base = GXS(c, rn), addr = base;
	int nb = 1 << esz;
	int total;
	if (!BIT(insn, 24)) {
		int opc = BITS(insn, 15, 12), regs, sel;
		switch (opc) {
		case 0: regs = 4; sel = 4; break;
		case 2: regs = 4; sel = 1; break;
		case 4: regs = 3; sel = 3; break;
		case 6: regs = 3; sel = 1; break;
		case 7: regs = 1; sel = 1; break;
		case 8: regs = 2; sel = 2; break;
		case 10: regs = 2; sel = 1; break;
		default: return 0;
		}
		int elems = (q ? 16 : 8) / nb;
		int rpt = regs / sel;
		for (int r = 0; r < rpt; r++) {
			for (int e = 0; e < elems; e++) {
				for (int s = 0; s < sel; s++) {
					int reg = (rt + r + s) & 31;
					if (l) vset(&c->v[reg], esz, e, mem_rd(c, addr, nb, ACC_R, 0));
					else mem_wr(c, addr, nb, vget(&c->v[reg], esz, e), 0);
					addr += nb;
				}
			}
		}
		if (l && !q)
			for (int r = 0; r < regs; r++) c->v[(rt + r) & 31].d[1] = 0;
		total = regs * (q ? 16 : 8);
	} else {
		/* single structure */
		int opc = BITS(insn, 15, 13), s = BIT(insn, 12), sel = (BIT(insn, 13) << 1 | BIT(insn, 21)) + 1;
		int scale = opc >> 1, idx;
		if (opc == 6 || opc == 7) {	/* LDnR replicate */
			scale = esz;
			nb = 1 << scale;
			for (int k = 0; k < sel; k++) {
				u64 v = mem_rd(c, addr + k * nb, nb, ACC_R, 0);
				vreg t; memset(&t, 0, sizeof t);
				for (int e = 0; e < (q ? 16 : 8) / nb; e++) vset(&t, scale, e, v);
				c->v[(rt + k) & 31] = t;
			}
			total = sel * nb;
		} else {
			nb = 1 << scale;
			switch (scale) {
			case 0: idx = (q << 3) | (s << 2) | esz; break;
			case 1: idx = (q << 2) | (s << 1) | (esz >> 1); break;
			case 2:
				if (esz & 1) { scale = 3; nb = 8; idx = q; }
				else idx = (q << 1) | s;
				break;
			default: return 0;
			}
			for (int k = 0; k < sel; k++) {
				int reg = (rt + k) & 31;
				if (l) vset(&c->v[reg], scale, idx, mem_rd(c, addr, nb, ACC_R, 0));
				else mem_wr(c, addr, nb, vget(&c->v[reg], scale, idx), 0);
				addr += nb;
			}
			total = sel * nb;
		}
	}
	if (post) PXS(c, rn, base + (rm == 31 ? (u64)total : GX(c, rm)));
	return 1;
}

int simd_ldst(struct cpu *c, u32 insn)
{
	fp_check(c);
	int rt = BITS(insn, 4, 0), rn = BITS(insn, 9, 5);
	u32 op = BITS(insn, 29, 24);
	if ((insn & 0xbe000000) == 0x0c000000 && BITS(insn, 29, 24) == 0x0c)
		return ldst_multi(c, insn);
	if ((insn & 0xbf000000) == 0x0d000000)
		return ldst_multi(c, insn);
	if ((op & 0x3b) == 0x18) {	/* literal */
		int opc = BITS(insn, 31, 30);
		u64 addr = c->pc + (sext(BITS(insn, 23, 5), 19) << 2);
		vld(c, rt, addr, 4 << opc);
		return 1;
	}
	if ((op & 0x38) == 0x28) {	/* pair */
		int opc = BITS(insn, 31, 30), l = BIT(insn, 22), mode = BITS(insn, 24, 23);
		int rt2 = BITS(insn, 14, 10);
		int sz = 4 << opc;
		s64 off = sext(BITS(insn, 21, 15), 7) * sz;
		u64 base = GXS(c, rn);
		u64 addr = mode == 1 ? base : base + off;
		if (l) { vld(c, rt, addr, sz); vld(c, rt2, addr + sz, sz); }
		else { vst(c, rt, addr, sz); vst(c, rt2, addr + sz, sz); }
		if (mode == 1 || mode == 3) PXS(c, rn, base + off);
		return 1;
	}
	if ((op & 0x38) == 0x38) {
		int size = BITS(insn, 31, 30), opc = BITS(insn, 23, 22);
		int sc = size | ((opc & 2) << 1);
		if (sc > 4) return 0;
		int nb = 1 << sc, l = opc & 1;
		u64 addr;
		if (BIT(insn, 24)) {
			addr = GXS(c, rn) + ((u64)BITS(insn, 21, 10) << sc);
		} else if (BIT(insn, 21)) {
			if (BITS(insn, 11, 10) != 2) return 0;
			int rm = BITS(insn, 20, 16), opt = BITS(insn, 15, 13), s = BIT(insn, 12);
			u64 off = GX(c, rm);
			switch (opt) {
			case 2: off = (u32)off; break;
			case 6: off = (u64)(s64)(s32)off; break;
			default: break;
			}
			addr = GXS(c, rn) + (off << (s ? sc : 0));
		} else {
			int mode = BITS(insn, 11, 10);
			s64 off = sext(BITS(insn, 20, 12), 9);
			u64 base = GXS(c, rn);
			addr = mode == 1 ? base : base + off;
			if (l) vld(c, rt, addr, nb); else vst(c, rt, addr, nb);
			if (mode == 1 || mode == 3) PXS(c, rn, base + off);
			return 1;
		}
		if (l) vld(c, rt, addr, nb); else vst(c, rt, addr, nb);
		return 1;
	}
	return 0;
}

/* ---------- floating point helpers ---------- */

static float fs(struct cpu *c, int r) { return c->v[r].f[0]; }
static double fd(struct cpu *c, int r) { return c->v[r].df[0]; }
static void sfs(struct cpu *c, int r, float x)
{
	memset(&c->v[r], 0, 16);
	c->v[r].f[0] = x;
}
static void sfd(struct cpu *c, int r, double x)
{
	memset(&c->v[r], 0, 16);
	c->v[r].df[0] = x;
}
static void sbs(struct cpu *c, int r, u32 x) { memset(&c->v[r], 0, 16); c->v[r].s[0] = x; }
static void sbd(struct cpu *c, int r, u64 x) { memset(&c->v[r], 0, 16); c->v[r].d[0] = x; }
static const int fop2[9] = { FOP_MUL, FOP_DIV, FOP_ADD, FOP_SUB, FOP_MAX, FOP_MIN, FOP_MAXNM, FOP_MINNM, FOP_NMUL };

static void fcmp_flags(struct cpu *c, double a, double b)
{
	if (isnan(a) || isnan(b)) c->nzcv = 0x30000000;
	else if (a == b) c->nzcv = 0x60000000;
	else if (a < b) c->nzcv = 0x80000000;
	else c->nzcv = 0x20000000;
}

static int cond_ok(struct cpu *c, int cond)
{
	u32 f = c->nzcv;
	int n = BIT(f, 31), z = BIT(f, 30), cy = BIT(f, 29), v = BIT(f, 28), r;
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

static double round_mode(double x, int rm)
{
	switch (rm) {
	case 0: return nearbyint(x);	/* host default is nearest-even */
	case 1: return ceil(x);
	case 2: return floor(x);
	case 3: return trunc(x);
	default: return round(x);	/* ties away */
	}
}

static u64 fcvt_int(double x, int rm, int sf, int uns)
{
	if (isnan(x)) return 0;
	x = round_mode(x, rm);
	if (uns) {
		if (x <= 0) return 0;
		if (sf) return x >= 18446744073709551616.0 ? ~0ull : (u64)x;
		return x >= 4294967296.0 ? 0xffffffffu : (u32)x;
	}
	if (sf) {
		if (x >= 9223372036854775808.0) return 0x7fffffffffffffffull;
		if (x < -9223372036854775808.0) return 0x8000000000000000ull;
		return (u64)(s64)x;
	}
	if (x >= 2147483648.0) return 0x7fffffff;
	if (x < -2147483648.0) return 0x80000000u;
	return (u32)(s32)x;
}

static u64 vfp_expand_imm(int imm8, int dbl)
{
	int sign = imm8 >> 7, b6 = (imm8 >> 6) & 1;
	if (dbl) {
		u64 e = ((u64)(!b6) << 10) | ((b6 ? 0xffull : 0) << 2) | ((imm8 >> 4) & 3);
		/* exponent: NOT(b6):Replicate(b6,8):imm8<5:4> -> 11 bits */
		e = ((u64)(!b6) << 10) | ((b6 ? 0xff : 0) << 2) | ((imm8 >> 4) & 3);
		return ((u64)sign << 63) | (e << 52) | ((u64)(imm8 & 15) << 48);
	}
	u32 e = ((!b6) << 7) | ((b6 ? 0x1f : 0) << 2) | ((imm8 >> 4) & 3);
	return ((u32)sign << 31) | (e << 23) | ((imm8 & 15) << 19);
}

static int fp_scalar(struct cpu *c, u32 insn)
{
	int type = BITS(insn, 23, 22), rd = BITS(insn, 4, 0), rn = BITS(insn, 9, 5);
	int rm = BITS(insn, 20, 16);
	int dbl = type == 1;
	if (type == 2 && (insn & 0xfffefc00) == 0x9eae0000) {	/* FMOV Xd <-> Vn.D[1] */
		if (BIT(insn, 16)) c->v[rd].d[1] = GX(c, rn);
		else PX(c, rd, c->v[rn].d[1]);
		return 1;
	}
	if (type > 1) return 0;	/* no half precision */

	/* conversions between fp and integer */
	if (BITS(insn, 30, 24) == 0x1e && BIT(insn, 21) && BITS(insn, 15, 10) == 0) {
		int sf = BIT(insn, 31), rmode = BITS(insn, 20, 19), opc = BITS(insn, 18, 16);
		switch ((rmode << 3) | opc) {
		case 0x06:	/* FMOV gpr <- fp */
			PX(c, rd, dbl ? c->v[rn].d[0] : c->v[rn].s[0]);
			return 1;
		case 0x07: {	/* FMOV fp <- gpr */
			u64 x = GX(c, rn);
			memset(&c->v[rd], 0, 16);
			if (dbl) c->v[rd].d[0] = x; else c->v[rd].s[0] = x;
			return 1;
		}
		case 0x0e:	/* FMOV Xd, Vn.D[1] */
			PX(c, rd, c->v[rn].d[1]);
			return 1;
		case 0x0f:
			c->v[rd].d[1] = GX(c, rn);
			return 1;
		case 0x02: case 0x03: {	/* SCVTF / UCVTF */
			u64 x = GX(c, rn);
			if (!sf) x = opc == 2 ? (u64)(s64)(s32)x : (u32)x;
			if (dbl) sbd(c, rd, i64_to_f64(x, opc == 2));
			else sbs(c, rd, i64_to_f32(x, opc == 2));
			return 1;
		}
		default: {
			int rmd;
			if (opc == 0 || opc == 1) {
				rmd = rmode == 0 ? 0 : rmode == 1 ? 1 : rmode == 2 ? 2 : 3;
			} else if (opc == 4 || opc == 5) {
				if (rmode) return 0;
				rmd = 4;	/* FCVTAS/AU */
			} else return 0;
			double x = dbl ? fd(c, rn) : fs(c, rn);
			PX(c, rd, fcvt_int(x, rmd, sf, opc & 1));
			return 1;
		}
		}
	}
	/* fixed point conversions: FCVTZS/U (scalar, fixed), SCVTF fixed */
	if (BITS(insn, 30, 24) == 0x1e && !BIT(insn, 21)) {
		int sf = BIT(insn, 31), rmode = BITS(insn, 20, 19), opc = BITS(insn, 18, 16);
		int fbits = 64 - BITS(insn, 15, 10);
		double scale = ldexp(1.0, fbits);
		if (rmode == 3 && (opc == 0 || opc == 1)) {
			double x = (dbl ? fd(c, rn) : fs(c, rn)) * scale;
			PX(c, rd, fcvt_int(x, 3, sf, opc & 1));
			return 1;
		}
		if (rmode == 0 && (opc == 2 || opc == 3)) {
			u64 x = GX(c, rn);
			double r;
			if (opc == 2) r = sf ? (double)(s64)x : (double)(s32)x;
			else r = sf ? (double)x : (double)(u32)x;
			r /= scale;
			if (dbl) sfd(c, rd, r); else sfs(c, rd, (float)r);
			return 1;
		}
		return 0;
	}
	if (BITS(insn, 31, 24) != 0x1e) {
		/* FMADD family 0x1f */
		if (BITS(insn, 31, 24) == 0x1f) {
			int o1 = BIT(insn, 21), o0 = BIT(insn, 15), ra = BITS(insn, 14, 10);
			if (dbl) {
				u64 a = c->v[ra].d[0], n = c->v[rn].d[0], m = c->v[rm].d[0];
				if (o1) a ^= 1ull << 63;
				if (o0 != o1) n ^= 1ull << 63;
				sbd(c, rd, f64_fma(a, n, m));
			} else {
				u32 a = c->v[ra].s[0], n = c->v[rn].s[0], m = c->v[rm].s[0];
				if (o1) a ^= 1u << 31;
				if (o0 != o1) n ^= 1u << 31;
				sbs(c, rd, f32_fma(a, n, m));
			}
			return 1;
		}
		return 0;
	}
	if (!BIT(insn, 21)) return 0;
	int op10 = BITS(insn, 11, 10);
	if (op10 == 2) {	/* 2 source */
		int opc = BITS(insn, 15, 12);
		if (opc > 8) return 0;
		if (dbl) sbd(c, rd, f64_bin(fop2[opc], c->v[rn].d[0], c->v[rm].d[0]));
		else sbs(c, rd, f32_bin(fop2[opc], c->v[rn].s[0], c->v[rm].s[0]));
		return 1;
	}
	if (op10 == 3) {	/* FCSEL */
		int cond = BITS(insn, 15, 12);
		vreg t = c->v[cond_ok(c, cond) ? rn : rm];
		memset(&c->v[rd], 0, 16);
		if (dbl) c->v[rd].d[0] = t.d[0]; else c->v[rd].s[0] = t.s[0];
		return 1;
	}
	if (op10 == 1) {	/* FCCMP */
		int cond = BITS(insn, 15, 12);
		if (cond_ok(c, cond)) {
			if (dbl) fcmp_flags(c, fd(c, rn), fd(c, rm));
			else fcmp_flags(c, fs(c, rn), fs(c, rm));
		} else c->nzcv = BITS(insn, 3, 0) << 28;
		return 1;
	}
	if (BITS(insn, 13, 10) == 8) {	/* FCMP */
		int zero = BIT(insn, 3);
		if (dbl) fcmp_flags(c, fd(c, rn), zero ? 0.0 : fd(c, rm));
		else fcmp_flags(c, fs(c, rn), zero ? 0.0f : fs(c, rm));
		return 1;
	}
	if (BITS(insn, 12, 10) == 4) {	/* FMOV imm */
		u64 v = vfp_expand_imm(BITS(insn, 20, 13), dbl);
		memset(&c->v[rd], 0, 16);
		if (dbl) c->v[rd].d[0] = v; else c->v[rd].s[0] = v;
		return 1;
	}
	if (BITS(insn, 14, 10) == 0x10) {	/* 1 source */
		int opc = BITS(insn, 20, 15);
		if (opc == 0) {	/* FMOV */
			vreg t = c->v[rn];
			memset(&c->v[rd], 0, 16);
			if (dbl) c->v[rd].d[0] = t.d[0]; else c->v[rd].s[0] = t.s[0];
			return 1;
		}
		if (opc == 4 || opc == 5) {	/* FCVT */
			int to = opc & 1 ? 1 : 0;
			if (opc == 5 && !dbl) { sbd(c, rd, f32_to_f64(c->v[rn].s[0])); return 1; }
			if (opc == 4 && dbl) { sbs(c, rd, f64_to_f32(c->v[rn].d[0])); return 1; }
			(void)to;
			return 0;
		}
		if (opc >= 1 && opc <= 3) {	/* FABS FNEG FSQRT: bitwise, NaNs kept */
			if (dbl) {
				u64 a = c->v[rn].d[0];
				sbd(c, rd, opc == 1 ? a & ~(1ull << 63) : opc == 2 ? a ^ 1ull << 63 : f64_sqrt(a));
			} else {
				u32 a = c->v[rn].s[0];
				sbs(c, rd, opc == 1 ? a & ~(1u << 31) : opc == 2 ? a ^ 1u << 31 : f32_sqrt(a));
			}
			return 1;
		}
		if (dbl) {
			double a = fd(c, rn), r;
			switch (opc) {
			case 1: r = fabs(a); break;
			case 2: r = -a; break;
			case 3: r = sqrt(a); break;
			case 8: r = round_mode(a, 0); break;
			case 9: r = ceil(a); break;
			case 10: r = floor(a); break;
			case 11: r = trunc(a); break;
			case 12: r = round(a); break;
			case 14: case 15: r = nearbyint(a); break;
			default: return 0;
			}
			sfd(c, rd, r);
		} else {
			float a = fs(c, rn), r;
			switch (opc) {
			case 1: r = fabsf(a); break;
			case 2: r = -a; break;
			case 3: r = sqrtf(a); break;
			case 8: r = nearbyintf(a); break;
			case 9: r = ceilf(a); break;
			case 10: r = floorf(a); break;
			case 11: r = truncf(a); break;
			case 12: r = roundf(a); break;
			case 14: case 15: r = nearbyintf(a); break;
			default: return 0;
			}
			sfs(c, rd, r);
		}
		return 1;
	}
	return 0;
}

/* ---------- advanced SIMD ---------- */

static u64 adv_simd_imm(int op, int cmode, int imm8)
{
	u64 imm = 0;
	switch (cmode >> 1) {
	case 0: imm = (u64)imm8; imm |= imm << 32; break;
	case 1: imm = (u64)imm8 << 8; imm |= imm << 32; break;
	case 2: imm = (u64)imm8 << 16; imm |= imm << 32; break;
	case 3: imm = (u64)imm8 << 24; imm |= imm << 32; break;
	case 4: imm = imm8; imm |= imm << 16; imm |= imm << 32; break;
	case 5: imm = (u64)imm8 << 8; imm |= imm << 16; imm |= imm << 32; break;
	case 6:
		if (cmode & 1) imm = ((u64)imm8 << 16) | 0xffff;
		else imm = ((u64)imm8 << 8) | 0xff;
		imm |= imm << 32;
		break;
	case 7:
		if (!(cmode & 1) && !op) {
			imm = imm8 * 0x0101010101010101ull;
		} else if (!(cmode & 1) && op) {
			for (int i = 0; i < 8; i++)
				if ((imm8 >> i) & 1) imm |= 0xffull << (8 * i);
		} else if (!op) {
			u64 f = vfp_expand_imm(imm8, 0);
			imm = f | (f << 32);
		} else {
			imm = vfp_expand_imm(imm8, 1);
		}
		break;
	}
	return imm;
}

static void vclear_hi(vreg *v, int q)
{
	if (!q) v->d[1] = 0;
}

static s64 sx(u64 v, int esz) { return (s64)sext(v, 8 << esz); }

static u64 emask(int esz) { return esz == 3 ? ~0ull : ((1ull << (8 << esz)) - 1); }

static int simd_three_same(struct cpu *c, u32 insn)
{
	int q = BIT(insn, 30), u = BIT(insn, 29), esz = BITS(insn, 23, 22);
	int rm = BITS(insn, 20, 16), rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0);
	int opc = BITS(insn, 15, 11);
	vreg a = c->v[rn], b = c->v[rm], d = c->v[rd], r;
	memset(&r, 0, sizeof r);
	int n = (q ? 16 : 8) >> esz;
	if (opc == 3) {	/* logical */
		u64 *pa = a.d, *pb = b.d, *pd = d.d;
		for (int i = 0; i < 2; i++) {
			u64 x;
			switch ((u << 2) | esz) {
			case 0: x = pa[i] & pb[i]; break;
			case 1: x = pa[i] & ~pb[i]; break;
			case 2: x = pa[i] | pb[i]; break;
			case 3: x = pa[i] | ~pb[i]; break;
			case 4: x = pa[i] ^ pb[i]; break;
			case 5: x = (pd[i] & pa[i]) | (~pd[i] & pb[i]); break;	/* BSL */
			case 6: x = (pd[i] & ~pb[i]) | (pa[i] & pb[i]); break;	/* BIT */
			default: x = (pd[i] & pb[i]) | (pa[i] & ~pb[i]); break;	/* BIF */
			}
			r.d[i] = x;
		}
		vclear_hi(&r, q);
		c->v[rd] = r;
		return 1;
	}
	if (opc >= 0x18) {	/* fp vector */
		int sz = BIT(insn, 22), o = (u << 6) | (BIT(insn, 23) << 5) | opc;
		int ne = sz ? 2 : 4;
		if (!q) ne >>= 1;
		if (sz && !q) return 0;
		for (int i = 0; i < ne; i++) {
			u64 x = sz ? a.d[i] : a.s[i], y = sz ? b.d[i] : b.s[i], z = sz ? d.d[i] : d.s[i], o2;
			int op = -1;
			u64 cmp = 0; int iscmp = 0;
			double xf = sz ? a.df[i] : a.f[i], yf = sz ? b.df[i] : b.f[i];
			switch (o) {
			case 0x1a: op = FOP_ADD; break;
			case 0x3a: op = FOP_SUB; break;
			case 0x5b: op = FOP_MUL; break;
			case 0x5f: op = FOP_DIV; break;
			case 0x1e: op = FOP_MAX; break;
			case 0x3e: op = FOP_MIN; break;
			case 0x18: op = FOP_MAXNM; break;
			case 0x38: op = FOP_MINNM; break;
			case 0x7a: op = FOP_ABD; break;
			case 0x19: case 0x39:	/* FMLA FMLS: fused */
				if (o == 0x39) x ^= sz ? 1ull << 63 : 1u << 31;
				o2 = sz ? f64_fma(z, x, y) : f32_fma(z, x, y);
				break;
			case 0x1c: iscmp = 1; cmp = xf == yf; break;
			case 0x5c: iscmp = 1; cmp = xf >= yf; break;
			case 0x7c: iscmp = 1; cmp = xf > yf; break;
			case 0x5a: {	/* FADDP */
				int half = ne / 2;
				if (!half) return 0;	/* one lane: reserved */
				vreg *src = i < half ? &a : &b;
				int j = (i % half) * 2;
				x = sz ? src->d[j] : src->s[j];
				y = sz ? src->d[j + 1] : src->s[j + 1];
				op = FOP_ADD;
				break;
			}
			default: return 0;
			}
			if (op >= 0) o2 = sz ? f64_bin(op, x, y) : f32_bin(op, x, y);
			if (iscmp) {
				if (sz) r.d[i] = cmp ? ~0ull : 0; else r.s[i] = cmp ? ~0u : 0;
			} else {
				if (sz) r.d[i] = o2; else r.s[i] = o2;
			}
		}
		c->v[rd] = r;
		return 1;
	}
	for (int i = 0; i < n; i++) {
		u64 x = vget(&a, esz, i), y = vget(&b, esz, i), z = vget(&d, esz, i), o;
		s64 sxv = sx(x, esz), syv = sx(y, esz);
		switch ((u << 5) | opc) {
		case 0x10: o = x + y; break;			/* ADD */
		case 0x30: o = x - y; break;			/* SUB */
		case 0x06: o = sxv > syv ? ~0ull : 0; break;	/* CMGT */
		case 0x07: o = sxv >= syv ? ~0ull : 0; break;	/* CMGE */
		case 0x26: o = x > y ? ~0ull : 0; break;	/* CMHI */
		case 0x27: o = x >= y ? ~0ull : 0; break;	/* CMHS */
		case 0x31: o = x == y ? ~0ull : 0; break;	/* CMEQ */
		case 0x11: o = (x & y) ? ~0ull : 0; break;	/* CMTST */
		case 0x13: o = x * y; break;			/* MUL */
		case 0x12: o = z + x * y; break;		/* MLA */
		case 0x32: o = z - x * y; break;		/* MLS */
		case 0x0c: o = sxv > syv ? x : y; break;	/* SMAX */
		case 0x0d: o = sxv < syv ? x : y; break;	/* SMIN */
		case 0x2c: o = x > y ? x : y; break;		/* UMAX */
		case 0x2d: o = x < y ? x : y; break;		/* UMIN */
		case 0x0e: o = (u64)(sxv > syv ? sxv - syv : syv - sxv); break; /* SABD */
		case 0x2e: o = x > y ? x - y : y - x; break;	/* UABD */
		case 0x08: case 0x28: {	/* SSHL/USHL */
			s8 sh = (s8)y;
			int w = 8 << esz;
			if (sh >= 0) o = sh >= w ? 0 : x << sh;
			else if (u) o = -sh >= w ? 0 : x >> -sh;
			else o = -sh >= w ? (sxv < 0 ? ~0ull : 0) : (u64)(sxv >> -sh);
			break;
		}
		case 0x01: case 0x21: {	/* SQADD/UQADD */
			if (esz == 3) return 0;
			if (u) { u64 s = x + y; o = s > emask(esz) || s < x ? emask(esz) : s; }
			else {
				s64 s = sxv + syv, mx = (s64)(emask(esz) >> 1), mn = -mx - 1;
				o = s > mx ? (u64)mx : s < mn ? (u64)mn : (u64)s;
			}
			break;
		}
		case 0x05: case 0x25: {	/* SQSUB/UQSUB */
			if (esz == 3) return 0;
			if (u) o = x > y ? x - y : 0;
			else {
				s64 s = sxv - syv, mx = (s64)(emask(esz) >> 1), mn = -mx - 1;
				o = s > mx ? (u64)mx : s < mn ? (u64)mn : (u64)s;
			}
			break;
		}
		case 0x00: case 0x20: o = u ? (x + y) >> 1 : (u64)((sxv + syv) >> 1); break; /* HADD */
		case 0x02: case 0x22: o = u ? (x + y + 1) >> 1 : (u64)((sxv + syv + 1) >> 1); break;
		case 0x17: case 0x37: {	/* ADDP / ... */
			if (u) return 0;
			int half = n / 2;
			if (!half) return 0;	/* one lane: reserved */
			vreg *src = i < half ? &a : &b;
			int j = (i % half) * 2;
			o = vget(src, esz, j) + vget(src, esz, j + 1);
			break;
		}
		case 0x14: case 0x15: case 0x34: case 0x35: {	/* SMAXP/SMINP/UMAXP/UMINP */
			int half = n / 2;
			if (!half) return 0;	/* one lane: reserved */
			vreg *src = i < half ? &a : &b;
			int j = (i % half) * 2;
			u64 p = vget(src, esz, j), p2 = vget(src, esz, j + 1);
			int mn = opc & 1;
			if (u) o = mn ? (p < p2 ? p : p2) : (p > p2 ? p : p2);
			else {
				s64 sp = sx(p, esz), sp2 = sx(p2, esz);
				o = mn ? (sp < sp2 ? p : p2) : (sp > sp2 ? p : p2);
			}
			break;
		}
		default: return 0;
		}
		vset(&r, esz, i, o & emask(esz));
	}
	c->v[rd] = r;
	return 1;
}

static int simd_two_reg_misc(struct cpu *c, u32 insn)
{
	int q = BIT(insn, 30), u = BIT(insn, 29), esz = BITS(insn, 23, 22);
	int rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0), opc = BITS(insn, 16, 12);
	vreg a = c->v[rn], a_ = c->v[rn], r;
	memset(&r, 0, sizeof r);
	int n = (q ? 16 : 8) >> esz;
	int key = (u << 5) | opc;
	int fa = BIT(insn, 23), sz = BIT(insn, 22);
	if ((opc >= 0x0c && opc <= 0x0f && fa) || opc == 0x16 || opc == 0x17 || opc >= 0x18) {
		/* floating point */
		if (opc == 0x17 && !u && !fa) {	/* FCVTL/FCVTL2: s -> d (sz=1) */
			if (!sz) return 0;
			int base = q ? 2 : 0;
			r.d[0] = f32_to_f64(c->v[rn].s[base]); r.d[1] = f32_to_f64(c->v[rn].s[base + 1]);
			c->v[rd] = r;
			return 1;
		}
		if (opc == 0x16 && !u && !fa) {	/* FCVTN/FCVTN2: d -> s */
			if (!sz) return 0;
			vreg out = q ? c->v[rd] : r;
			int base = q ? 2 : 0;
			out.s[base] = f64_to_f32(a_.d[0]); out.s[base + 1] = f64_to_f32(a_.d[1]);
			c->v[rd] = out;
			return 1;
		}
		int ne = sz ? (q ? 2 : 1) : (q ? 4 : 2);
		if (sz && !q) return 0;
		for (int i = 0; i < ne; i++) {
			double x = sz ? a_.df[i] : a_.f[i], o = 0;
			u64 bitsr = 0;
			int isbits = 0;
			switch ((u << 6) | (fa << 5) | opc) {
			case 0x2f: isbits = 1; bitsr = sz ? a_.d[i] & ~(1ull << 63) : a_.s[i] & ~(1u << 31); break;
			case 0x6f: isbits = 1; bitsr = sz ? a_.d[i] ^ 1ull << 63 : a_.s[i] ^ 1u << 31; break;
			case 0x7f: isbits = 1; bitsr = sz ? f64_sqrt(a_.d[i]) : f32_sqrt(a_.s[i]); break;
			case 0x1d: isbits = 1; bitsr = sz ? i64_to_f64(a_.d[i], 1) : i64_to_f32((u64)(s64)(s32)a_.s[i], 1); break;
			case 0x5d: isbits = 1; bitsr = sz ? i64_to_f64(a_.d[i], 0) : i64_to_f32(a_.s[i], 0); break;
			case 0x3b: case 0x7b: {	/* FCVTZS/FCVTZU */
				isbits = 1;
				int uns = u;
				if (x != x) bitsr = 0;
				else if (sz) {
					if (uns) bitsr = x <= 0 ? 0 : x >= 18446744073709551616.0 ? ~0ull : (u64)x;
					else bitsr = x >= 9223372036854775808.0 ? 0x7fffffffffffffffull : x < -9223372036854775808.0 ? 0x8000000000000000ull : (u64)(s64)x;
				} else {
					if (uns) bitsr = x <= 0 ? 0 : x >= 4294967296.0 ? 0xffffffffu : (u32)x;
					else bitsr = x >= 2147483648.0 ? 0x7fffffff : x < -2147483648.0 ? 0x80000000u : (u32)(s32)x;
				}
				break;
			}
			case 0x18: o = nearbyint(x); break;	/* FRINTN */
			case 0x19: o = floor(x); break;		/* FRINTM */
			case 0x38: o = ceil(x); break;		/* FRINTP */
			case 0x39: o = trunc(x); break;		/* FRINTZ */
			case 0x58: o = round(x); break;		/* FRINTA */
			case 0x59: case 0x79: o = nearbyint(x); break;	/* FRINTX/I */
			case 0x2c: isbits = 1; bitsr = x > 0 ? ~0ull : 0; break;	/* FCMGT #0 */
			case 0x2d: isbits = 1; bitsr = x == 0 ? ~0ull : 0; break;	/* FCMEQ #0 */
			case 0x2e: isbits = 1; bitsr = x < 0 ? ~0ull : 0; break;	/* FCMLT #0 */
			case 0x6c: isbits = 1; bitsr = x >= 0 ? ~0ull : 0; break;	/* FCMGE #0 */
			case 0x6d: isbits = 1; bitsr = x <= 0 ? ~0ull : 0; break;	/* FCMLE #0 */
			default: return 0;
			}
			if (isbits) { if (sz) r.d[i] = bitsr; else r.s[i] = (u32)bitsr; }
			else if (sz) r.df[i] = o;
			else r.f[i] = (float)o;
		}
		c->v[rd] = r;
		return 1;
	}
	if (opc == 0x02 || opc == 0x06) {	/* [SU]ADDLP, [SU]ADALP: pairwise add long */
		if (esz == 3) return 0;
		int ne = n / 2;
		vreg acc = c->v[rd];
		for (int i = 0; i < ne; i++) {
			u64 x = vget(&a, esz, 2 * i), y = vget(&a, esz, 2 * i + 1);
			u64 o = u ? x + y : (u64)(sx(x, esz) + sx(y, esz));
			if (opc == 0x06) o += vget(&acc, esz + 1, i);
			vset(&r, esz + 1, i, o & emask(esz + 1));
		}
		c->v[rd] = r;
		return 1;
	}
	if (key == 0x12 || key == 0x14 || key == 0x32 || key == 0x34) {
		/* XTN/SQXTN/SQXTUN/UQXTN: narrow, write to lower or upper half */
		int ne = 8 >> esz;
		vreg out = q ? c->v[rd] : r;
		for (int i = 0; i < ne; i++) {
			u64 x = vget(&a, esz + 1, i);
			u64 mx = emask(esz);
			if (key == 0x14) { s64 s = sx(x, esz + 1); s64 m = (s64)(mx >> 1);
				x = s > m ? (u64)m : s < -m - 1 ? (u64)(-m - 1) : (u64)s; }
			else if (key == 0x34) { if (x > mx) x = mx; }
			else if (key == 0x32) { s64 s = sx(x, esz + 1); x = s < 0 ? 0 : (u64)s > mx ? mx : (u64)s; }
			vset(&out, esz, (q ? ne : 0) + i, x & mx);
		}
		c->v[rd] = out;
		return 1;
	}
	for (int i = 0; i < n; i++) {
		u64 x = vget(&a, esz, i), o;
		s64 s = sx(x, esz);
		switch (key) {
		case 0x00: {	/* REV64 */
			int per = 8 >> esz;
			int base = (i / per) * per;
			o = vget(&a, esz, base + per - 1 - (i - base));
			break;
		}
		case 0x20: {	/* REV32 */
			int per = 4 >> esz;
			if (per < 1) return 0;
			int base = (i / per) * per;
			o = vget(&a, esz, base + per - 1 - (i - base));
			break;
		}
		case 0x01: {	/* REV16 */
			if (esz) return 0;
			o = vget(&a, 0, i ^ 1);
			break;
		}
		case 0x05:	/* CNT */
			o = __builtin_popcountll(x);
			if (u) o = ~x;	/* NOT */
			break;
		case 0x25:
			o = esz == 0 ? (u8)~x : 0;
			if (esz == 1) {	/* RBIT */
				return 0;
			}
			break;
		case 0x08: o = s > 0 ? ~0ull : 0; break;	/* CMGT #0 */
		case 0x09: o = x == 0 ? ~0ull : 0; break;	/* CMEQ #0 */
		case 0x0a: o = s < 0 ? ~0ull : 0; break;	/* CMLT #0 */
		case 0x28: o = s >= 0 ? ~0ull : 0; break;	/* CMGE #0 */
		case 0x29: o = s <= 0 ? ~0ull : 0; break;	/* CMLE #0 */
		case 0x0b: o = s < 0 ? -s : s; break;	/* ABS */
		case 0x2b: o = -s; break;		/* NEG */
		case 0x04: {	/* CLS */
			int w = 8 << esz; int cnt = 0;
			for (int b = w - 2; b >= 0 && ((x >> b) & 1) == ((x >> (w - 1)) & 1); b--) cnt++;
			o = cnt;
			break;
		}
		case 0x24: {	/* CLZ */
			int w = 8 << esz; int cnt = 0;
			for (int b = w - 1; b >= 0 && !((x >> b) & 1); b--) cnt++;
			o = cnt;
			break;
		}
		default: return 0;
		}
		vset(&r, esz, i, o & emask(esz));
	}
	vclear_hi(&r, q);
	c->v[rd] = r;
	return 1;
}

static int simd_across(struct cpu *c, u32 insn)
{
	int q = BIT(insn, 30), u = BIT(insn, 29), esz = BITS(insn, 23, 22);
	int rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0), opc = BITS(insn, 16, 12);
	int n = (q ? 16 : 8) >> esz;
	vreg *a = &c->v[rn];
	u64 acc = vget(a, esz, 0);
	for (int i = 1; i < n; i++) {
		u64 x = vget(a, esz, i);
		switch (opc) {
		case 0x1b: acc += x; break;	/* ADDV */
		case 0x0a:	/* SMAXV/UMAXV */
			if (u ? x > acc : sx(x, esz) > sx(acc, esz)) acc = x; break;
		case 0x1a:
			if (u ? x < acc : sx(x, esz) < sx(acc, esz)) acc = x; break;
		case 0x03: break;
		default: return 0;
		}
	}
	if (opc == 0x03) {	/* SADDLV/UADDLV */
		acc = 0;
		for (int i = 0; i < n; i++) acc += u ? vget(a, esz, i) : (u64)sx(vget(a, esz, i), esz);
		memset(&c->v[rd], 0, 16);
		vset(&c->v[rd], esz + 1, 0, acc & emask(esz + 1));
		return 1;
	}
	memset(&c->v[rd], 0, 16);
	vset(&c->v[rd], esz, 0, acc & emask(esz));
	return 1;
}

static int simd_copy(struct cpu *c, u32 insn)
{
	int q = BIT(insn, 30), op = BIT(insn, 29), imm5 = BITS(insn, 20, 16);
	int imm4 = BITS(insn, 14, 11), rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0);
	int esz = __builtin_ctz(imm5 | 0x20);
	if (esz > 3) return 0;
	int idx = imm5 >> (esz + 1);
	if (op) {	/* INS element */
		if (!q) return 0;
		int idx2 = imm4 >> esz;
		vset(&c->v[rd], esz, idx, vget(&c->v[rn], esz, idx2));
		return 1;
	}
	switch (imm4) {
	case 0: {	/* DUP element */
		u64 x = vget(&c->v[rn], esz, idx);
		vreg r; memset(&r, 0, sizeof r);
		for (int i = 0; i < ((q ? 16 : 8) >> esz); i++) vset(&r, esz, i, x);
		c->v[rd] = r;
		return 1;
	}
	case 1: {	/* DUP general */
		u64 x = GX(c, rn);
		vreg r; memset(&r, 0, sizeof r);
		for (int i = 0; i < ((q ? 16 : 8) >> esz); i++) vset(&r, esz, i, x & emask(esz));
		c->v[rd] = r;
		return 1;
	}
	case 3:		/* INS general */
		vset(&c->v[rd], esz, idx, GX(c, rn) & emask(esz));
		return 1;
	case 5: {	/* SMOV */
		u64 x = sext(vget(&c->v[rn], esz, idx), 8 << esz);
		PX(c, rd, q ? x : (u32)x);
		return 1;
	}
	case 7:		/* UMOV */
		PX(c, rd, vget(&c->v[rn], esz, idx));
		return 1;
	}
	return 0;
}

static int simd_shift_imm(struct cpu *c, u32 insn)
{
	int q = BIT(insn, 30), u = BIT(insn, 29), immh = BITS(insn, 22, 19), immb = BITS(insn, 18, 16);
	int opc = BITS(insn, 15, 11), rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0);
	if (!immh) return 0;
	int esz = 31 - __builtin_clz(immh);
	int w = 8 << esz;
	int imm = (immh << 3) | immb;
	vreg a = c->v[rn], d = c->v[rd], r;
	memset(&r, 0, sizeof r);
	int n = (q ? 16 : 8) >> esz;
	if (opc == 0x14) {	/* SSHLL/USHLL */
		int sh = imm - w;
		int ne = 8 >> esz;
		for (int i = 0; i < ne; i++) {
			u64 x = vget(&a, esz, (q ? ne : 0) + i);
			if (!u) x = sext(x, w);
			vset(&r, esz + 1, i, (x << sh) & emask(esz + 1));
		}
		c->v[rd] = r;
		return 1;
	}
	if (opc == 0x10 || opc == 0x11) {	/* SHRN/RSHRN */
		if (u) return 0;
		int sh = 2 * w - imm;
		int ne = 8 >> esz;
		vreg out = q ? d : r;
		for (int i = 0; i < ne; i++) {
			u64 x = vget(&a, esz + 1, i);
			if (opc == 0x11) x += 1ull << (sh - 1);
			vset(&out, esz, (q ? ne : 0) + i, (x >> sh) & emask(esz));
		}
		c->v[rd] = out;
		return 1;
	}
	for (int i = 0; i < n; i++) {
		u64 x = vget(&a, esz, i), o;
		int rsh = 2 * w - imm, lsh = imm - w;
		switch ((u << 5) | opc) {
		case 0x00: o = rsh >= w ? (sx(x, esz) < 0 ? ~0ull : 0) : (u64)(sx(x, esz) >> rsh); break;
		case 0x20: o = rsh >= w ? 0 : x >> rsh; break;
		case 0x02: o = vget(&d, esz, i) + (rsh >= w ? (sx(x, esz) < 0 ? ~0ull : 0) : (u64)(sx(x, esz) >> rsh)); break;
		case 0x22: o = vget(&d, esz, i) + (rsh >= w ? 0 : x >> rsh); break;
		case 0x0a: o = x << lsh; break;	/* SHL */
		case 0x2a: {	/* SLI */
			u64 m = emask(esz) << lsh;
			o = (vget(&d, esz, i) & ~m) | (x << lsh);
			break;
		}
		case 0x28: {	/* SRI */
			u64 m = rsh >= w ? 0 : emask(esz) >> rsh;
			o = (vget(&d, esz, i) & ~m) | (rsh >= w ? 0 : x >> rsh);
			break;
		}
		default: return 0;
		}
		vset(&r, esz, i, o & emask(esz));
	}
	vclear_hi(&r, q);
	c->v[rd] = r;
	return 1;
}

static int simd_three_diff(struct cpu *c, u32 insn)
{
	int q = BIT(insn, 30), u = BIT(insn, 29), esz = BITS(insn, 23, 22);
	int rm = BITS(insn, 20, 16), rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0);
	int opc = BITS(insn, 15, 12);
	vreg a = c->v[rn], b = c->v[rm], d = c->v[rd], r;
	memset(&r, 0, sizeof r);
	int ne = 8 >> esz;
	int off = q ? ne : 0;
	if (opc == 4 || opc == 6) {	/* ADDHN/SUBHN (+R) */
		vreg out = q ? d : r;
		int w = 8 << esz;
		for (int i = 0; i < ne; i++) {
			u64 x = vget(&a, esz + 1, i), y = vget(&b, esz + 1, i);
			u64 s = opc == 4 ? x + y : x - y;
			if (u) s += 1ull << (w - 1);
			vset(&out, esz, off + i, (s >> w) & emask(esz));
		}
		c->v[rd] = out;
		return 1;
	}
	if (opc == 1 || opc == 3) {	/* SADDW/UADDW, SSUBW/USUBW */
		for (int i = 0; i < ne; i++) {
			u64 x = vget(&a, esz + 1, i), y = vget(&b, esz, off + i);
			if (!u) y = sext(y, 8 << esz);
			vset(&r, esz + 1, i, (opc == 1 ? x + y : x - y) & emask(esz + 1));
		}
		c->v[rd] = r;
		return 1;
	}
	for (int i = 0; i < ne; i++) {
		u64 x = vget(&a, esz, off + i), y = vget(&b, esz, off + i), o;
		if (!u) { x = sext(x, 8 << esz); y = sext(y, 8 << esz); }
		u64 acc = vget(&d, esz + 1, i);
		switch (opc) {
		case 0: o = x + y; break;	/* ADDL */
		case 2: o = x - y; break;	/* SUBL */
		case 8: o = acc + x * y; break;	/* MLAL */
		case 10: o = acc - x * y; break;
		case 12: o = x * y; break;	/* MULL */
		case 5: o = acc + (u ? (x > y ? x - y : y - x) : (u64)((s64)x > (s64)y ? (s64)x - (s64)y : (s64)y - (s64)x)); break;
		case 7: o = u ? (x > y ? x - y : y - x) : (u64)((s64)x > (s64)y ? (s64)x - (s64)y : (s64)y - (s64)x); break;
		default: return 0;
		}
		vset(&r, esz + 1, i, o & emask(esz + 1));
	}
	c->v[rd] = r;
	return 1;
}

static int simd_permute(struct cpu *c, u32 insn)
{
	int q = BIT(insn, 30), esz = BITS(insn, 23, 22), opc = BITS(insn, 14, 12);
	int rm = BITS(insn, 20, 16), rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0);
	vreg a = c->v[rn], b = c->v[rm], r;
	memset(&r, 0, sizeof r);
	int n = (q ? 16 : 8) >> esz, half = n / 2;
	for (int i = 0; i < n; i++) {
		u64 o;
		switch (opc) {
		case 1: case 5: {	/* UZP1/2 */
			int j = 2 * i + (opc == 5);
			o = j < n ? vget(&a, esz, j) : vget(&b, esz, j - n);
			break;
		}
		case 2: case 6: {	/* TRN1/2 */
			int p = i & 1, base = i & ~1;
			o = p ? vget(&b, esz, base + (opc == 6)) : vget(&a, esz, base + (opc == 6));
			break;
		}
		case 3: case 7: {	/* ZIP1/2 */
			int base = opc == 7 ? half : 0;
			o = (i & 1) ? vget(&b, esz, base + i / 2) : vget(&a, esz, base + i / 2);
			break;
		}
		default: return 0;
		}
		vset(&r, esz, i, o);
	}
	c->v[rd] = r;
	return 1;
}

static int simd_scalar(struct cpu *c, u32 insn)
{
	/* a few scalar advanced SIMD forms */
	int u = BIT(insn, 29), rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0);
	if ((insn & 0xdf200400) == 0x5e200400) {	/* scalar three same: ADD/SUB/CMxx D */
		int esz = BITS(insn, 23, 22), rm = BITS(insn, 20, 16), opc = BITS(insn, 15, 11);
		if (esz != 3) return 0;
		u64 x = c->v[rn].d[0], y = c->v[rm].d[0], o;
		switch ((u << 5) | opc) {
		case 0x10: o = x + y; break;
		case 0x30: o = x - y; break;
		case 0x26: o = x > y ? ~0ull : 0; break;
		case 0x27: o = x >= y ? ~0ull : 0; break;
		case 0x31: o = x == y ? ~0ull : 0; break;
		case 0x06: o = (s64)x > (s64)y ? ~0ull : 0; break;
		case 0x07: o = (s64)x >= (s64)y ? ~0ull : 0; break;
		case 0x11: o = (x & y) ? ~0ull : 0; break;
		case 0x08: case 0x28: {
			s8 sh = (s8)y;
			if (sh >= 0) o = sh >= 64 ? 0 : x << sh;
			else if (u) o = -sh >= 64 ? 0 : x >> -sh;
			else o = (u64)((s64)x >> (-sh >= 64 ? 63 : -sh));
			break;
		}
		default: return 0;
		}
		memset(&c->v[rd], 0, 16);
		c->v[rd].d[0] = o;
		return 1;
	}
	if ((insn & 0xdf800400) == 0x5f000400) {	/* scalar shift imm, D only */
		int immh = BITS(insn, 22, 19), immb = BITS(insn, 18, 16), opc = BITS(insn, 15, 11);
		if (!(immh & 8)) return 0;
		int imm = (immh << 3) | immb, rsh = 128 - imm, lsh = imm - 64;
		u64 x = c->v[rn].d[0], o;
		switch ((u << 5) | opc) {
		case 0x00: o = (u64)((s64)x >> (rsh >= 64 ? 63 : rsh)); break;
		case 0x20: o = rsh >= 64 ? 0 : x >> rsh; break;
		case 0x0a: o = x << lsh; break;
		case 0x02: o = c->v[rd].d[0] + (u64)((s64)x >> (rsh >= 64 ? 63 : rsh)); break;
		case 0x22: o = c->v[rd].d[0] + (rsh >= 64 ? 0 : x >> rsh); break;
		default: return 0;
		}
		memset(&c->v[rd], 0, 16);
		c->v[rd].d[0] = o;
		return 1;
	}
	if ((insn & 0xdf3e0c00) == 0x5e200800) {	/* scalar 2reg misc */
		int esz = BITS(insn, 23, 22), opc = BITS(insn, 16, 12);
		if (opc == 0x1b || opc == 0x1a || opc == 0x1c || opc == 0x1d) {
			int sz = BIT(insn, 22), hi = BIT(insn, 23);
			u64 o;
			if (opc == 0x1d && !hi) {	/* SCVTF/UCVTF */
				u64 x = sz ? c->v[rn].d[0] : c->v[rn].s[0];
				memset(&c->v[rd], 0, 16);
				if (sz) c->v[rd].d[0] = i64_to_f64(x, !u);
				else c->v[rd].s[0] = u ? i64_to_f32((u32)x, 0) : i64_to_f32((u64)(s64)(s32)x, 1);
				return 1;
			}
			/* FCVT{N,M,A,P,Z}{S,U} */
			int rm;
			if (opc == 0x1a) rm = hi ? 1 : 0;
			else if (opc == 0x1b) rm = hi ? 3 : 2;
			else if (opc == 0x1c && !hi) rm = 4;
			else return 0;
			double x = sz ? c->v[rn].df[0] : c->v[rn].f[0];
			o = fcvt_int(x, rm, sz, u);
			memset(&c->v[rd], 0, 16);
			c->v[rd].d[0] = sz ? o : (u32)o;
			return 1;
		}
		if (esz != 3) return 0;
		u64 x = c->v[rn].d[0], o;
		switch ((u << 5) | opc) {
		case 0x09: o = x == 0 ? ~0ull : 0; break;
		case 0x08: o = (s64)x > 0 ? ~0ull : 0; break;
		case 0x0a: o = (s64)x < 0 ? ~0ull : 0; break;
		case 0x2b: o = -x; break;
		case 0x0b: o = (s64)x < 0 ? -x : x; break;
		default: return 0;
		}
		memset(&c->v[rd], 0, 16);
		c->v[rd].d[0] = o;
		return 1;
	}
	if ((insn & 0xdf3e0c00) == 0x5e300800 && BITS(insn, 16, 12) == 0x1b) {	/* ADDP scalar */
		if (BITS(insn, 23, 22) != 3) return 0;
		u64 o = c->v[rn].d[0] + c->v[rn].d[1];
		memset(&c->v[rd], 0, 16);
		c->v[rd].d[0] = o;
		return 1;
	}
	if ((insn & 0xdfe08400) == 0x5e000400) {	/* DUP scalar element (MOV) */
		int imm5 = BITS(insn, 20, 16);
		int esz = __builtin_ctz(imm5 | 0x20);
		if (esz > 3) return 0;
		u64 x = vget(&c->v[rn], esz, imm5 >> (esz + 1));
		memset(&c->v[rd], 0, 16);
		vset(&c->v[rd], esz, 0, x);
		return 1;
	}
	return 0;
}

static int simd_some(struct cpu *c, u32 insn)
{
	/* scalar FP */
	if ((insn & 0x5f000000) == 0x1e000000 || (insn & 0x5f000000) == 0x1f000000)
		return fp_scalar(c, insn);
	if ((insn & 0xdf000000) == 0x5e000000 || (insn & 0xdf000000) == 0x5f000000)
		return simd_scalar(c, insn);
	if ((insn & 0x9f000000) != 0x0e000000 && (insn & 0x9f000000) != 0x0f000000)
		return 0;
	/* vector */
	if ((insn & 0x9f000400) == 0x0f000400) {
		if (BITS(insn, 22, 19) == 0) {	/* modified immediate */
			int q = BIT(insn, 30), op = BIT(insn, 29), cmode = BITS(insn, 15, 12);
			int imm8 = (BITS(insn, 18, 16) << 5) | BITS(insn, 9, 5);
			int rd = BITS(insn, 4, 0);
			u64 imm = adv_simd_imm(op, cmode, imm8);
			vreg r = c->v[rd];
			if (BIT(insn, 11)) return 0;	/* FMOV, half */
			int isorr = (cmode < 12 && (cmode & 1)) && (cmode < 8 || cmode < 12);
			if (cmode == 14 || cmode == 15 || cmode >= 12 || !(cmode & 1)) isorr = 0;
			if (cmode < 12 && (cmode & 1)) {
				/* ORR / BIC */
				for (int i = 0; i < 2; i++) r.d[i] = op ? r.d[i] & ~imm : r.d[i] | imm;
			} else {
				u64 v = (op && cmode != 14 && cmode != 15) ? ~imm : imm;
				if (op && cmode == 15) v = imm;
				r.d[0] = v;
				r.d[1] = v;
			}
			(void)isorr;
			vclear_hi(&r, q);
			c->v[rd] = r;
			return 1;
		}
		return simd_shift_imm(c, insn);
	}
	if ((insn & 0x9f000000) == 0x0f000000)
		return 0;	/* vector x indexed element: not yet */
	if ((insn & 0x9fe08400) == 0x0e000400)
		return simd_copy(c, insn);
	if ((insn & 0xbfe08400) == 0x2e000000) {	/* EXT */
		int q = BIT(insn, 30), idx = BITS(insn, 14, 11);
		int rm = BITS(insn, 20, 16), rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0);
		if (!q && idx >= 8) return 0;	/* UNDEFINED, and it would read past cat */
		u8 cat[32];
		int n = q ? 16 : 8;
		memcpy(cat, c->v[rn].b, n);
		memcpy(cat + n, c->v[rm].b, n);
		vreg r; memset(&r, 0, sizeof r);
		memcpy(r.b, cat + idx, n);
		c->v[rd] = r;
		return 1;
	}
	if ((insn & 0xbf208c00) == 0x0e000000) {	/* TBL/TBX */
		int q = BIT(insn, 30), len = BITS(insn, 14, 13) + 1, tbx = BIT(insn, 12);
		int rm = BITS(insn, 20, 16), rn = BITS(insn, 9, 5), rd = BITS(insn, 4, 0);
		u8 tab[64];
		for (int i = 0; i < len; i++) memcpy(tab + 16 * i, c->v[(rn + i) & 31].b, 16);
		vreg r = tbx ? c->v[rd] : (vreg){0};
		vreg idx = c->v[rm];
		for (int i = 0; i < (q ? 16 : 8); i++) {
			if (idx.b[i] < 16 * len) r.b[i] = tab[idx.b[i]];
			else if (!tbx) r.b[i] = 0;
		}
		vclear_hi(&r, q);
		c->v[rd] = r;
		return 1;
	}
	if ((insn & 0xbf208c00) == 0x0e000800)
		return simd_permute(c, insn);
	if ((insn & 0x9f200400) == 0x0e200400)
		return simd_three_same(c, insn);
	if ((insn & 0x9f3e0c00) == 0x0e200800)
		return simd_two_reg_misc(c, insn);
	if ((insn & 0x9f3e0c00) == 0x0e300800)
		return simd_across(c, insn);
	if ((insn & 0x9f200c00) == 0x0e200000)
		return simd_three_diff(c, insn);
	return 0;
}

int simd_exec(struct cpu *c, u32 insn)
{
	return simd_some(c, insn) || simd_more(c, insn);
}
