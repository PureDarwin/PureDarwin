/* Copyright (c) 2026 Jonathan McAvin, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
/*
 * a64x - the rest of AdvSIMD and floating point, for what simd.c refuses: half precision, by-element,
 * saturating and rounding forms, estimates, dot product, complex numbers and crypto, as Apple's M1 has them.
 * Written for coverage, simd.c keeps the common forms. FPSR's sticky bits are not kept.
 */
#include <string.h>
#include <math.h>
#include "a64.h"
#include "fp.h"

typedef __int128 s128;
typedef unsigned __int128 u128;

static u64 mask(int esz) { return esz == 3 ? ~0ull : (1ull << (8 << esz)) - 1; }
static s64 sx(u64 v, int esz) { return (s64)sext(v, 8 << esz); }
static u64 get(const vreg *v, int esz, int i)
{
	return esz == 0 ? v->b[i] : esz == 1 ? v->h[i] : esz == 2 ? v->s[i] : v->d[i];
}
static void set(vreg *v, int esz, int i, u64 x)
{
	if (esz == 0) v->b[i] = x; else if (esz == 1) v->h[i] = x; else if (esz == 2) v->s[i] = x; else v->d[i] = x;
}
static u64 sats(s128 v, int esz)
{
	s128 mx = (s128)(mask(esz) >> 1);
	return (u64)(v > mx ? mx : v < -mx - 1 ? -mx - 1 : v) & mask(esz);
}
static u64 satu(s128 v, int esz) { return v < 0 ? 0 : v > (s128)mask(esz) ? mask(esz) : (u64)v; }

/* ---------- floating point by element size: 1 half, 2 single, 3 double ---------- */

static double B2D(u64 x) { double d; memcpy(&d, &x, 8); return d; }
static u64 D2B(double d) { u64 x; memcpy(&x, &d, 8); return x; }
static const int fbits[4] = { 0, 10, 23, 52 }, ebits[4] = { 0, 5, 8, 11 };

static u64 fsign(int e) { return 1ull << ((8 << e) - 1); }
static u64 finf(int e) { return ((1ull << ebits[e]) - 1) << fbits[e]; }
static u64 fquiet(int e) { return 1ull << (fbits[e] - 1); }
static u64 fdef(int e) { return finf(e) | fquiet(e); }
static int fnan(u64 x, int e) { return (x & ~fsign(e)) > finf(e); }
static int fsnan(u64 x, int e) { return fnan(x, e) && !(x & fquiet(e)); }
static int fisinf(u64 x, int e) { return (x & ~fsign(e)) == finf(e); }
static int fzero(u64 x, int e) { return !(x & ~fsign(e)); }
static u64 fnanout(u64 x, int e) { return fp_dn ? fdef(e) : x | fquiet(e); }

static int nan2(u64 a, u64 b, int e, u64 *r)
{
	if (!fnan(a, e) && !fnan(b, e)) return 0;
	*r = fnanout(fsnan(a, e) ? a : fsnan(b, e) ? b : fnan(a, e) ? a : b, e);
	return 1;
}

/* the value as a double, exact for every size, not for NaN */
static double fval(u64 x, int e)
{
	if (e == 3) return B2D(x);
	if (e == 2) { float f; u32 u = x; memcpy(&f, &u, 4); return f; }
	int ex = x >> 10 & 31, m = x & 1023;
	double d = ex == 31 ? INFINITY : ex ? ldexp(1024 + m, ex - 25) : ldexp(m, -24);
	return x & 0x8000 ? -d : d;
}

/* a double to half, rounded once to nearest even */
static u64 half_of(double d)
{
	u64 b = D2B(d), s = b >> 63 << 15;
	double a = fabs(d);
	if (a >= 65520.0) return s | 0x7c00;
	if (a < 0x1p-14) return s | (u64)nearbyint(a * 0x1p24);	/* may round up into the smallest normal */
	int ex = (int)(b >> 52 & 0x7ff) - 1023;
	u64 m = (u64)nearbyint(ldexp(a, 10 - ex));
	return s | (((u64)(ex + 14) << 10) + m);	/* m has bit 10 set, it adds the missing 1 */
}
static u64 fmake(double d, int e)
{
	if (d != d) return fdef(e);
	if (e == 3) return D2B(d);
	if (e == 2) { volatile float f = (float)d; u32 u; memcpy(&u, (void *)&f, 4); return u; }
	return half_of(d);
}

/* between sizes */
static u64 fconv(u64 x, int from, int to)
{
	if (fnan(x, from)) {
		if (fp_dn) return fdef(to);
		u64 m = x & ((1ull << fbits[from]) - 1), s = x & fsign(from) ? fsign(to) : 0;
		m = fbits[to] > fbits[from] ? m << (fbits[to] - fbits[from]) : m >> (fbits[from] - fbits[to]);
		return s | finf(to) | m | fquiet(to);
	}
	return fmake(fval(x, from), to);
}

/* half only: x * y + a through integers, all terms are multiples of 2^-48 */
static u64 half_fma(u64 a, u64 x, u64 y)
{
	double p = fval(x, 1) * fval(y, 1), q = fval(a, 1);
	if (isinf(p) || isinf(q)) return fmake(p + q, 1);
	s128 t = (s128)ldexp(p, 48) + (s128)ldexp(q, 48);
	if (!t) return fmake(p + q, 1);		/* the sign of an exact zero */
	int neg = t < 0, sh = 0;
	u128 u = neg ? -(u128)t : (u128)t;
	while (u >> 53) { u = u >> 1 | (u & 1); sh++; }	/* odd rounding, the last step rounds to nearest */
	double d = ldexp((double)(u64)u, sh - 48);
	return fmake(neg ? -d : d, 1);
}

static u64 fma_e(u64 a, u64 x, u64 y, int e)
{
	if (e == 3) return f64_fma(a, x, y);
	if (e == 2) return f32_fma(a, x, y);
	int zi = (fzero(x, 1) && fisinf(y, 1)) || (fzero(y, 1) && fisinf(x, 1));
	if (zi && fnan(a, 1) && !fsnan(a, 1)) return fdef(1);
	if (fnan(a, 1) || fnan(x, 1) || fnan(y, 1)) {
		u64 v = fsnan(a, 1) ? a : fsnan(x, 1) ? x : fsnan(y, 1) ? y : fnan(a, 1) ? a : fnan(x, 1) ? x : y;
		return fnanout(v, 1);
	}
	return zi ? fdef(1) : half_fma(a, x, y);
}

static u64 fbin(int op, u64 a, u64 b, int e)
{
	u64 r;
	if (e == 3) return f64_bin(op, a, b);
	if (e == 2) return f32_bin(op, a, b);
	if (op == FOP_ABD) return fbin(FOP_SUB, a, b, 1) & 0x7fff;
	if (op == FOP_NMUL) return fbin(FOP_MUL, a, b, 1) ^ 0x8000;
	if (op == FOP_MAXNM || op == FOP_MINNM) {
		if (fnan(a, 1) && !fsnan(a, 1) && !fnan(b, 1)) return b;
		if (fnan(b, 1) && !fsnan(b, 1) && !fnan(a, 1)) return a;
	}
	if (nan2(a, b, 1, &r)) return r;
	double x = fval(a, 1), y = fval(b, 1);
	switch (op) {
	case FOP_ADD: return fmake(x + y, 1);
	case FOP_SUB: return fmake(x - y, 1);
	case FOP_MUL: return fmake(x * y, 1);
	case FOP_DIV: return fmake(x / y, 1);
	case FOP_MAX: case FOP_MAXNM: return x == y ? a & b : x > y ? a : b;
	default: return x == y ? a | b : x < y ? a : b;
	}
}

static u64 fsqrt_e(u64 a, int e)
{
	if (e == 3) return f64_sqrt(a);
	if (e == 2) return f32_sqrt(a);
	if (fnan(a, 1)) return fnanout(a, 1);
	return fmake(sqrt(fval(a, 1)), 1);
}

static u64 fmulx(u64 a, u64 b, int e)
{
	if ((fisinf(a, e) && fzero(b, e)) || (fzero(a, e) && fisinf(b, e))) return ((a ^ b) & fsign(e)) | fmake(2.0, e);
	return fbin(FOP_MUL, a, b, e);
}

/* FRECPS 2 - a*b, FRSQRTS (3 - a*b) / 2, each rounded once */
static u64 fstep(u64 a, u64 b, int e, int rsqrt)
{
	u64 r;
	a ^= fsign(e);
	if (nan2(a, b, e, &r)) return r;
	if ((fisinf(a, e) && fzero(b, e)) || (fzero(a, e) && fisinf(b, e))) return fmake(rsqrt ? 1.5 : 2.0, e);
	if (!rsqrt) return fma_e(fmake(2.0, e), a, b, e);
	if (e < 3) {
		double p = fval(a, e) * fval(b, e);	/* exact */
		if (isinf(p)) return fmake(p, e);
		if (e == 1) return fma_e(fmake(1.5, 1), fval(a, 1) > 2 || fval(a, 1) < -2 ? fmake(fval(a, 1) / 2, 1) : a, fval(a, 1) > 2 || fval(a, 1) < -2 ? b : fmake(fval(b, 1) / 2, 1), 1);
		double s = 3.0 + p, z = s - 3.0, err = (3.0 - (s - z)) + (p - z);
		if (err != 0) {			/* odd rounding before the one to single */
			u64 bits = D2B(s);
			if (!(bits & 1)) bits += (err > 0) == (s > 0) ? 1 : -1;
			s = B2D(bits);
		}
		return fmake(s / 2, 2);
	}
	double x = B2D(a), y = B2D(b);
	if (fabs(x) > fabs(y)) x /= 2; else y /= 2;
	return D2B(fma(x, y, 1.5));
}

static double rnd(double x, int rm)
{
	switch (rm) {
	case 0: return nearbyint(x);
	case 1: return ceil(x);
	case 2: return floor(x);
	case 3: return trunc(x);
	default: return round(x);
	}
}

/* to a saturated integer of w bits */
static u64 toint(double x, int rm, int w, int uns)
{
	if (x != x) return 0;
	x = rnd(x, rm);
	u64 m = w == 64 ? ~0ull : (1ull << w) - 1;
	if (uns) return x <= 0 ? 0 : x >= ldexp(1, w) ? m : (u64)x;
	if (x >= ldexp(1, w - 1)) return m >> 1;
	if (x < -ldexp(1, w - 1)) return m & ~(m >> 1);
	return (u64)(s64)x & m;
}

/* x / 2^frac, rounded once */
static u64 fromint(u64 x, int sgn, int frac, int e)
{
	if (e == 3) { double d = B2D(i64_to_f64(x, sgn)); return D2B(ldexp(d, -frac)); }
	int neg = sgn && (s64)x < 0, sh = 0;
	if (neg) x = -x;
	while (x >> 53) { x = x >> 1 | (x & 1); sh++; }
	double d = ldexp((double)x, sh - frac);
	return fmake(neg ? -d : d, e);
}

static u64 frint(u64 x, int e, int rm)
{
	if (fnan(x, e)) return fnanout(x, e);
	return fmake(copysign(rnd(fval(x, e), rm), fval(x, e)), e);
}
/* FRINT32/FRINT64: out of range gives the most negative integer */
static u64 frintn(u64 x, int e, int rm, int bits)
{
	double lim = ldexp(1, bits - 1), d;
	if (fnan(x, e)) return fmake(-lim, e);
	d = rnd(fval(x, e), rm);
	if (d >= lim || d < -lim) return fmake(-lim, e);
	return fmake(copysign(d, fval(x, e)), e);
}

static u32 recip_est(u32 a) { return ((1u << 19) / (a * 2 + 1) + 1) / 2; }
static u32 rsqrt_est(u32 a)
{
	u32 b = 512;
	a = a < 256 ? a * 2 + 1 : ((a >> 1 << 1) + 1) * 2;
	while ((u64)a * (b + 1) * (b + 1) < 1u << 28) b++;
	return (b + 1) / 2;
}
static u64 frecpe(u64 x, int e)
{
	int F = fbits[e], bias2 = e == 3 ? 2045 : e == 2 ? 253 : 29;
	u64 s = x & fsign(e);
	if (fnan(x, e)) return fnanout(x, e);
	if (fisinf(x, e)) return s;
	int ex = (x & finf(e)) >> F;
	u64 f = (x & ((1ull << F) - 1)) << (52 - F);
	if (!ex && f < 1ull << 50) return s | finf(e);	/* zero, or the result is too big */
	if (!ex) {
		if (!(f >> 51)) { ex = -1; f = f << 2 & 0xfffffffffffffull; }
		else f = f << 1 & 0xfffffffffffffull;
	}
	u32 est = recip_est(256 | (f >> 44));
	int re = bias2 - ex;
	f = (u64)(est & 255) << 44;
	if (re == 0) f = 1ull << 51 | f >> 1;
	else if (re == -1) { f = 1ull << 50 | f >> 2; re = 0; }
	return s | (u64)re << F | f >> (52 - F);
}
static u64 frsqrte(u64 x, int e)
{
	int F = fbits[e], bias3 = e == 3 ? 3068 : e == 2 ? 380 : 44;
	if (fnan(x, e)) return fnanout(x, e);
	if (fzero(x, e)) return x | finf(e);
	if (x & fsign(e)) return fdef(e);
	if (fisinf(x, e)) return 0;
	int ex = (x & finf(e)) >> F;
	u64 f = (x & ((1ull << F) - 1)) << (52 - F);
	if (!ex) {
		while (!(f >> 51)) { f <<= 1; ex--; }
		f = f << 1 & 0xfffffffffffffull;
	}
	u32 est = rsqrt_est(ex & 1 ? 128 | (f >> 45) : 256 | (f >> 44));
	return (u64)((bias3 - ex) >> 1) << F | (u64)(est & 255) << 44 >> (52 - F);
}
static u64 frecpx(u64 x, int e)
{
	if (fnan(x, e)) return fnanout(x, e);
	u64 ex = x & finf(e);
	return (x & fsign(e)) | (ex ? ~ex & finf(e) : finf(e) - (1ull << fbits[e]));
}

/* comparison: 0 eq, 1 ge, 2 gt. The result of a NaN is false */
static u64 fcmp(u64 a, u64 b, int e, int how, int absolute)
{
	if (fnan(a, e) || fnan(b, e)) return 0;
	double x = fval(a, e), y = fval(b, e);
	if (absolute) { x = fabs(x); y = fabs(y); }
	return (how == 0 ? x == y : how == 1 ? x >= y : x > y) ? mask(e) : 0;
}

/* ---------- integer lanes ---------- */

/* a shift by a signed amount, left when positive */
static u64 shl(u64 v, int sh, int esz, int uns, int round, int sat)
{
	int w = 8 << esz;
	s128 x = uns ? (s128)(v & mask(esz)) : (s128)sx(v, esz), r;
	if (sh >= 0) {
		if (sh >= w) {
			if (!sat || !x) return 0;
			return uns ? mask(esz) : x < 0 ? (mask(esz) >> 1) + 1 : mask(esz) >> 1;
		}
		r = (s128)((u128)x << sh);
	} else {
		int n = -sh;
		if (n > w) return round || x >= 0 ? 0 : mask(esz);
		if (round) x += (s128)1 << (n - 1);
		r = x >> n;
	}
	if (!sat) return (u64)r & mask(esz);
	return uns ? satu(r, esz) : sats(r, esz);
}

static u64 sqdmulh(u64 a, u64 b, int esz, int round)
{
	s128 p = (s128)sx(a, esz) * sx(b, esz) * 2;
	if (round) p += (s128)1 << ((8 << esz) - 1);
	return sats(p >> (8 << esz), esz);
}
/* SQRDMLAH and SQRDMLSH */
static u64 sqrdmlah(u64 d, u64 a, u64 b, int esz, int sub)
{
	int w = 8 << esz;
	s128 p = (s128)sx(a, esz) * sx(b, esz) * 2, acc = (s128)sx(d, esz) * ((s128)1 << w);
	return sats((acc + (sub ? -p : p) + ((s128)1 << (w - 1))) >> w, esz);
}
/* SQDMULL and with an accumulator: 0 none, 1 add, 2 subtract. esz is the source's */
static u64 sqdmull(u64 d, u64 a, u64 b, int esz, int acc)
{
	s64 p = sx(sats((s128)sx(a, esz) * sx(b, esz) * 2, esz + 1), esz + 1);
	if (!acc) return (u64)p & mask(esz + 1);
	s128 t = sx(d, esz + 1);
	return sats(acc == 1 ? t + p : t - p, esz + 1);
}

/* three registers of one size, key is U:opcode. 0 when there is no such instruction */
static int same_int(int key, int esz, u64 x, u64 y, u64 z, u64 *o)
{
	int u = key >> 5, sh = (s8)y;
	s64 a = sx(x, esz), b = sx(y, esz);
	switch (key) {
	case 0x00: *o = (u64)(((s128)a + b) >> 1); break;
	case 0x20: *o = (u64)(((u128)x + y) >> 1); break;
	case 0x02: *o = (u64)(((s128)a + b + 1) >> 1); break;
	case 0x22: *o = (u64)(((u128)x + y + 1) >> 1); break;
	case 0x04: *o = (u64)(((s128)a - b) >> 1); break;
	case 0x24: *o = (u64)(((s128)x - y) >> 1); break;
	case 0x01: *o = sats((s128)a + b, esz); break;
	case 0x21: *o = satu((s128)x + y, esz); break;
	case 0x05: *o = sats((s128)a - b, esz); break;
	case 0x25: *o = satu((s128)x - y, esz); break;
	case 0x06: *o = a > b ? ~0ull : 0; break;
	case 0x26: *o = x > y ? ~0ull : 0; break;
	case 0x07: *o = a >= b ? ~0ull : 0; break;
	case 0x27: *o = x >= y ? ~0ull : 0; break;
	case 0x08: case 0x28: *o = shl(x, sh, esz, u, 0, 0); break;
	case 0x09: case 0x29: *o = shl(x, sh, esz, u, 0, 1); break;
	case 0x0a: case 0x2a: *o = shl(x, sh, esz, u, 1, 0); break;
	case 0x0b: case 0x2b: *o = shl(x, sh, esz, u, 1, 1); break;
	case 0x0e: *o = (u64)(a > b ? a - b : b - a); break;
	case 0x2e: *o = x > y ? x - y : y - x; break;
	case 0x0f: *o = z + (u64)(a > b ? a - b : b - a); break;
	case 0x2f: *o = z + (x > y ? x - y : y - x); break;
	case 0x10: *o = x + y; break;
	case 0x30: *o = x - y; break;
	case 0x11: *o = x & y ? ~0ull : 0; break;
	case 0x31: *o = x == y ? ~0ull : 0; break;
	case 0x33: {	/* PMUL */
		if (esz) return 0;
		*o = 0;
		for (int i = 0; i < 8; i++) if (y >> i & 1) *o ^= x << i;
		break;
	}
	case 0x16: case 0x36:
		if (esz != 1 && esz != 2) return 0;
		*o = sqdmulh(x, y, esz, u);
		break;
	default: return 0;
	}
	*o &= mask(esz);
	return 1;
}

/* floating point, key is U:a:opcode. 0 when there is no such instruction, pairwise ones are the caller's */
static int same_fp(int key, int e, u64 x, u64 y, u64 z, u64 *o)
{
	switch (key) {
	case 0x18: *o = fbin(FOP_MAXNM, x, y, e); return 1;
	case 0x38: *o = fbin(FOP_MINNM, x, y, e); return 1;
	case 0x19: *o = fma_e(z, x, y, e); return 1;
	case 0x39: *o = fma_e(z, x ^ fsign(e), y, e); return 1;
	case 0x1a: *o = fbin(FOP_ADD, x, y, e); return 1;
	case 0x3a: *o = fbin(FOP_SUB, x, y, e); return 1;
	case 0x7a: *o = fbin(FOP_ABD, x, y, e); return 1;
	case 0x1b: *o = fmulx(x, y, e); return 1;
	case 0x5b: *o = fbin(FOP_MUL, x, y, e); return 1;
	case 0x5f: *o = fbin(FOP_DIV, x, y, e); return 1;
	case 0x1c: *o = fcmp(x, y, e, 0, 0); return 1;
	case 0x5c: *o = fcmp(x, y, e, 1, 0); return 1;
	case 0x7c: *o = fcmp(x, y, e, 2, 0); return 1;
	case 0x5d: *o = fcmp(x, y, e, 1, 1); return 1;
	case 0x7d: *o = fcmp(x, y, e, 2, 1); return 1;
	case 0x1e: *o = fbin(FOP_MAX, x, y, e); return 1;
	case 0x3e: *o = fbin(FOP_MIN, x, y, e); return 1;
	case 0x1f: *o = fstep(x, y, e, 0); return 1;
	case 0x3f: *o = fstep(x, y, e, 1); return 1;
	}
	return 0;
}
static int pair_op(int key)
{
	switch (key) {
	case 0x58: return FOP_MAXNM;
	case 0x78: return FOP_MINNM;
	case 0x5a: return FOP_ADD;
	case 0x5e: return FOP_MAX;
	case 0x7e: return FOP_MIN;
	}
	return -1;
}

/* one register, floating point, key is U:a:opcode */
static int misc_fp(int key, int e, u64 x, u64 *o)
{
	int w = 8 << e;
	double v = fnan(x, e) ? NAN : fval(x, e);
	switch (key) {
	case 0x18: *o = frint(x, e, 0); break;
	case 0x19: *o = frint(x, e, 2); break;
	case 0x38: *o = frint(x, e, 1); break;
	case 0x39: *o = frint(x, e, 3); break;
	case 0x58: *o = frint(x, e, 4); break;
	case 0x59: case 0x79: *o = frint(x, e, 0); break;
	case 0x1e: case 0x5e: case 0x1f: case 0x5f:
		if (e == 1) return 0;
		*o = frintn(x, e, key & 0x40 ? 0 : 3, key & 1 ? 64 : 32);
		break;
	case 0x1a: case 0x5a: *o = toint(v, 0, w, key >> 6); break;
	case 0x1b: case 0x5b: *o = toint(v, 2, w, key >> 6); break;
	case 0x1c: case 0x5c: *o = toint(v, 4, w, key >> 6); break;
	case 0x3a: case 0x7a: *o = toint(v, 1, w, key >> 6); break;
	case 0x3b: case 0x7b: *o = toint(v, 3, w, key >> 6); break;
	case 0x1d: *o = fromint((u64)sx(x, e), 1, 0, e); break;
	case 0x5d: *o = fromint(x, 0, 0, e); break;
	case 0x2c: *o = fcmp(x, 0, e, 2, 0); break;
	case 0x2d: *o = fcmp(x, 0, e, 0, 0); break;
	case 0x2e: *o = fcmp(0, x, e, 2, 0); break;
	case 0x6c: *o = fcmp(x, 0, e, 1, 0); break;
	case 0x6d: *o = fcmp(0, x, e, 1, 0); break;
	case 0x2f: *o = x & ~fsign(e); break;
	case 0x6f: *o = x ^ fsign(e); break;
	case 0x3c: case 0x7c:
		if (e != 2) return 0;
		if (key == 0x3c) *o = x >> 31 ? (u64)recip_est(x >> 23) << 23 : 0xffffffffu;
		else *o = x >> 30 ? (u64)rsqrt_est(x >> 23) << 23 : 0xffffffffu;
		break;
	case 0x3d: *o = frecpe(x, e); break;
	case 0x7d: *o = frsqrte(x, e); break;
	case 0x7f: *o = fsqrt_e(x, e); break;
	default: return 0;
	}
	return 1;
}

/* double to single, rounded to odd: FCVTXN */
static u64 fcvtxn(u64 x)
{
	if (fnan(x, 3)) return fconv(x, 3, 2);
	double d = B2D(x), a = fabs(d);
	u64 s = x >> 63 << 31;
	if (isinf(d)) return s | 0x7f800000;
	volatile float f = (float)a;
	u32 u;
	memcpy(&u, (void *)&f, 4);
	if ((double)f != a) {
		if ((double)f > a) u--;
		u |= 1;
	}
	return s | u;
}

/* ---------- decoding ---------- */

static u64 GX(struct cpu *c, int r) { return r == 31 ? 0 : c->x[r]; }
static void PX(struct cpu *c, int r, u64 v) { if (r != 31) c->x[r] = v; }

static u64 fpimm(int imm8, int e)
{
	int E = ebits[e], F = fbits[e], b6 = imm8 >> 6 & 1;
	u64 ex = (u64)!b6 << (E - 1) | (b6 ? ((1ull << (E - 3)) - 1) << 2 : 0) | (imm8 >> 4 & 3);
	return (u64)(imm8 >> 7) << (E + F) | ex << F | (u64)(imm8 & 15) << (F - 4);
}

static int cond(struct cpu *c, int k)
{
	int n = c->nzcv >> 31, z = c->nzcv >> 30 & 1, cy = c->nzcv >> 29 & 1, v = c->nzcv >> 28 & 1, r;
	switch (k >> 1) {
	case 0: r = z; break;
	case 1: r = cy; break;
	case 2: r = n; break;
	case 3: r = v; break;
	case 4: r = cy && !z; break;
	case 5: r = n == v; break;
	case 6: r = n == v && !z; break;
	default: return 1;
	}
	return r ^ (k & 1);
}
static void fflags(struct cpu *c, u64 a, u64 b, int e)
{
	if (fnan(a, e) || fnan(b, e)) c->nzcv = 0x30000000;
	else {
		double x = fval(a, e), y = fval(b, e);
		c->nzcv = x == y ? 0x60000000 : x < y ? 0x80000000 : 0x20000000;
	}
}

static int scalar_fp(struct cpu *c, u32 insn)
{
	static const int size[4] = { 2, 3, 0, 1 };
	static const int two[9] = { FOP_MUL, FOP_DIV, FOP_ADD, FOP_SUB, FOP_MAX, FOP_MIN, FOP_MAXNM, FOP_MINNM, FOP_NMUL };
	int e = size[BITS(insn, 23, 22)], rd = BITS(insn, 4, 0), rn = BITS(insn, 9, 5), rm = BITS(insn, 20, 16), sf = BIT(insn, 31);
	if (!e) return 0;
	u64 x = c->v[rn].d[0] & mask(e), y = c->v[rm].d[0] & mask(e), o;
	if (BITS(insn, 28, 24) == 0x1f) {
		int o1 = BIT(insn, 21), o0 = BIT(insn, 15);
		if (sf) return 0;
		u64 a = c->v[BITS(insn, 14, 10)].d[0] & mask(e);
		o = fma_e(o1 ? a ^ fsign(e) : a, o0 != o1 ? x ^ fsign(e) : x, y, e);
		goto vec;
	}
	if (!BIT(insn, 21)) {	/* fixed point */
		int rmode = BITS(insn, 20, 19), opc = BITS(insn, 18, 16), frac = 64 - BITS(insn, 15, 10);
		if (!sf && frac > 32) return 0;
		if (rmode == 3 && opc < 2) {
			PX(c, rd, toint(fnan(x, e) ? NAN : ldexp(fval(x, e), frac), 3, sf ? 64 : 32, opc));
			return 1;
		}
		if (rmode || (opc != 2 && opc != 3)) return 0;
		u64 v = GX(c, rn);
		if (!sf) v = opc == 2 ? (u64)(s64)(s32)v : (u32)v;
		o = fromint(v, opc == 2, frac, e);
		goto vec;
	}
	if (BITS(insn, 15, 10) == 0) {
		int rmode = BITS(insn, 20, 19), opc = BITS(insn, 18, 16);
		static const int rms[4] = { 0, 1, 2, 3 };
		if (e == 3 && !sf && rmode == 3 && opc == 6) {	/* FJCVTZS: modulo 2^32, Z says the value was kept */
			double d = fnan(x, 3) ? NAN : B2D(x), t = trunc(d);
			u32 r = 0;
			if (isfinite(d)) r = (u32)(s64)fmod(t, 4294967296.0);
			c->nzcv = d == (double)(s32)r && !(fzero(x, 3) && x) ? 0x40000000 : 0;
			PX(c, rd, r);
			return 1;
		}
		if (opc < 2 || ((opc == 4 || opc == 5) && !rmode)) {
			PX(c, rd, toint(fnan(x, e) ? NAN : fval(x, e), opc >= 4 ? 4 : rms[rmode], sf ? 64 : 32, opc & 1));
			return 1;
		}
		if (rmode) return 0;
		u64 v = GX(c, rn);
		if (opc == 2 || opc == 3) {
			if (!sf) v = opc == 2 ? (u64)(s64)(s32)v : (u32)v;
			o = fromint(v, opc == 2, 0, e);
			goto vec;
		}
		if (e != 1) return 0;	/* FMOV, half */
		if (opc == 6) { PX(c, rd, x); return 1; }
		o = v & 0xffff;
		goto vec;
	}
	if (sf) return 0;
	switch (BITS(insn, 11, 10)) {
	case 2:
		if (BITS(insn, 15, 12) > 8) return 0;
		o = fbin(two[BITS(insn, 15, 12)], x, y, e);
		goto vec;
	case 3: o = cond(c, BITS(insn, 15, 12)) ? x : y; goto vec;
	case 1:
		if (cond(c, BITS(insn, 15, 12))) fflags(c, x, y, e); else c->nzcv = BITS(insn, 3, 0) << 28;
		return 1;
	}
	if (BITS(insn, 13, 10) == 8) {
		if (BITS(insn, 15, 14) || BITS(insn, 2, 0)) return 0;
		fflags(c, x, BIT(insn, 3) ? 0 : y, e);
		return 1;
	}
	if (BIT(insn, 12)) {
		if (rn) return 0;
		o = fpimm(BITS(insn, 20, 13), e);
		goto vec;
	}
	if (BITS(insn, 14, 10) != 0x10) return 0;
	switch (BITS(insn, 20, 15)) {
	case 0: o = x; break;
	case 1: o = x & ~fsign(e); break;
	case 2: o = x ^ fsign(e); break;
	case 3: o = fsqrt_e(x, e); break;
	case 4: if (e == 2) return 0; o = fconv(x, e, 2); break;
	case 5: if (e == 3) return 0; o = fconv(x, e, 3); break;
	case 7: if (e == 1) return 0; o = fconv(x, e, 1); break;
	case 8: o = frint(x, e, 0); break;
	case 9: o = frint(x, e, 1); break;
	case 10: o = frint(x, e, 2); break;
	case 11: o = frint(x, e, 3); break;
	case 12: o = frint(x, e, 4); break;
	case 14: case 15: o = frint(x, e, 0); break;
	case 16: case 17: case 18: case 19:
		if (e == 1) return 0;
		o = frintn(x, e, BIT(insn, 15) ? 0 : 3, BIT(insn, 16) ? 64 : 32);
		break;
	default: return 0;
	}
vec:
	c->v[rd].d[0] = o;
	c->v[rd].d[1] = 0;
	return 1;
}

static u128 pmull64(u64 a, u64 b)
{
	u128 r = 0;
	for (int i = 0; i < 64; i++) if (b >> i & 1) r ^= (u128)a << i;
	return r;
}

static int three_same(struct cpu *c, u32 insn, int scalar)
{
	int q = BIT(insn, 30) || scalar, u = BIT(insn, 29), esz = BITS(insn, 23, 22), opc = BITS(insn, 15, 11);
	int rd = BITS(insn, 4, 0), n;
	vreg a = c->v[BITS(insn, 9, 5)], b = c->v[BITS(insn, 20, 16)], d = c->v[rd], r = { 0 };
	u64 o;
	if (opc >= 0x18) {
		int e = 2 + BIT(insn, 22), key = u << 6 | BIT(insn, 23) << 5 | opc, p = pair_op(key);
		if (!scalar && !BIT(insn, 22) && ((!u && opc == 0x1d) || (u && opc == 0x19))) {	/* FMLAL, FMLSL and the upper halves */
			int off = u ? (q ? 4 : 2) : 0;
			n = q ? 4 : 2;
			for (int i = 0; i < n; i++) {
				u64 x = a.h[off + i], y = b.h[off + i];
				if (BIT(insn, 23)) x ^= 0x8000;
				/* a signalling NaN stays one until the sum looks at it */
				#define WIDE(v) (fnan(v, 1) ? ((v) & 0x8000) << 16 | 0x7f800000 | ((v) & 0x3ff) << 13 : fconv(v, 1, 2))
				r.s[i] = f32_fma(d.s[i], WIDE(x), WIDE(y));
			}
			goto done;
		}
		if (e == 3 && !q) return 0;
		n = scalar ? 1 : (q ? 16 : 8) >> e;
		if (p >= 0) {
			if (scalar) return 0;
			for (int i = 0; i < n; i++) {
				vreg *s = i < n / 2 ? &a : &b;
				int j = i % (n / 2) * 2;
				set(&r, e, i, fbin(p, get(s, e, j), get(s, e, j + 1), e));
			}
			goto done;
		}
		if (scalar) switch (key) {
			case 0x1b: case 0x1c: case 0x1f: case 0x3f: case 0x5c: case 0x5d: case 0x7a: case 0x7c: case 0x7d: break;
			default: return 0;
		}
		for (int i = 0; i < n; i++) {
			if (!same_fp(key, e, get(&a, e, i), get(&b, e, i), get(&d, e, i), &o)) return 0;
			set(&r, e, i, o);
		}
		goto done;
	}
	int sat = opc == 1 || opc == 5 || opc == 9 || opc == 11 || opc == 0x16;
	if (scalar && opc != 6 && opc != 7 && opc != 8 && opc != 10 && opc != 0x10 && opc != 0x11 && !sat) return 0;
	if (scalar && !sat && esz != 3) return 0;
	if (esz == 3 && (!q || opc == 0 || opc == 2 || opc == 4 || opc == 0xe || opc == 0xf)) return 0;
	n = scalar ? 1 : (q ? 16 : 8) >> esz;
	for (int i = 0; i < n; i++) {
		if (!same_int(u << 5 | opc, esz, get(&a, esz, i), get(&b, esz, i), get(&d, esz, i), &o)) return 0;
		set(&r, esz, i, o);
	}
done:
	c->v[rd] = r;
	return 1;
}

static int three_same_half(struct cpu *c, u32 insn, int scalar)
{
	int n = scalar ? 1 : BIT(insn, 30) ? 8 : 4, rd = BITS(insn, 4, 0);
	int key = BIT(insn, 29) << 6 | BIT(insn, 23) << 5 | 0x18 | BITS(insn, 13, 11), p = pair_op(key);
	vreg a = c->v[BITS(insn, 9, 5)], b = c->v[BITS(insn, 20, 16)], d = c->v[rd], r = { 0 };
	u64 o;
	if (scalar) switch (key) {
		case 0x1b: case 0x1c: case 0x1f: case 0x3f: case 0x5c: case 0x5d: case 0x7a: case 0x7c: case 0x7d: break;
		default: return 0;
	}
	for (int i = 0; i < n; i++) {
		if (p >= 0) {
			vreg *s = i < n / 2 ? &a : &b;
			int j = i % (n / 2) * 2;
			o = fbin(p, s->h[j], s->h[j + 1], 1);
		} else if (!same_fp(key, 1, a.h[i], b.h[i], d.h[i], &o)) return 0;
		r.h[i] = o;
	}
	c->v[rd] = r;
	return 1;
}

static u64 dot(u64 acc, u64 x, u64 y, int uns)
{
	for (int k = 0; k < 4; k++) acc += uns ? (u64)(u8)(x >> 8 * k) * (u8)(y >> 8 * k) : (u64)((s64)(s8)(x >> 8 * k) * (s8)(y >> 8 * k));
	return (u32)acc;
}

/* one complex pair: d += n * m, turned by rot quarters */
static void fcmla(vreg *r, const vreg *d, const vreg *n, u64 mre, u64 mim, int i, int e, int rot)
{
	u64 nre = get(n, e, 2 * i), nim = get(n, e, 2 * i + 1), s = fsign(e), e1, e2, e3;
	switch (rot) {
	case 0: e1 = mre; e2 = nre; e3 = mim; break;
	case 1: e1 = mim ^ s; e2 = nim; e3 = mre; break;
	case 2: e1 = mre ^ s; e2 = nre; e3 = mim ^ s; break;
	default: e1 = mim; e2 = nim; e3 = mre ^ s; break;
	}
	set(r, e, 2 * i, fma_e(get(d, e, 2 * i), e2, e1, e));
	set(r, e, 2 * i + 1, fma_e(get(d, e, 2 * i + 1), e2, e3, e));
}

static int three_extra(struct cpu *c, u32 insn, int scalar)
{
	int q = BIT(insn, 30) || scalar, u = BIT(insn, 29), esz = BITS(insn, 23, 22), opc = BITS(insn, 14, 11), rd = BITS(insn, 4, 0);
	int n = scalar ? 1 : (q ? 16 : 8) >> esz;
	vreg a = c->v[BITS(insn, 9, 5)], b = c->v[BITS(insn, 20, 16)], d = c->v[rd], r = { 0 };
	if (u && opc < 2) {
		if (esz != 1 && esz != 2) return 0;
		for (int i = 0; i < n; i++) set(&r, esz, i, sqrdmlah(get(&d, esz, i), get(&a, esz, i), get(&b, esz, i), esz, opc));
	} else if (scalar) {
		return 0;
	} else if (opc == 2) {
		if (esz != 2) return 0;
		for (int i = 0; i < n; i++) r.s[i] = dot(d.s[i], a.s[i], b.s[i], u);
	} else if (u && opc >= 8 && (opc < 12 || opc == 12 || opc == 14)) {
		if (!esz || (esz == 3 && !q)) return 0;
		for (int i = 0; i < n / 2; i++) {
			u64 mre = get(&b, esz, 2 * i), mim = get(&b, esz, 2 * i + 1);
			if (opc < 12) { fcmla(&r, &d, &a, mre, mim, i, esz, opc & 3); continue; }
			if (opc == 12) mim ^= fsign(esz); else mre ^= fsign(esz);	/* FCADD */
			set(&r, esz, 2 * i, fbin(FOP_ADD, get(&a, esz, 2 * i), mim, esz));
			set(&r, esz, 2 * i + 1, fbin(FOP_ADD, get(&a, esz, 2 * i + 1), mre, esz));
		}
	} else return 0;
	c->v[rd] = r;
	return 1;
}

static int narrow(struct cpu *c, int rd, int q, int scalar, int esz, const u64 *v)
{
	int ne = scalar ? 1 : 8 >> esz;
	vreg out = { 0 };
	if (q && !scalar) out.d[0] = c->v[rd].d[0];
	for (int i = 0; i < ne; i++) set(&out, esz, (q && !scalar ? ne : 0) + i, v[i]);
	c->v[rd] = out;
	return 1;
}

static int two_misc(struct cpu *c, u32 insn, int scalar)
{
	int q = BIT(insn, 30) || scalar, u = BIT(insn, 29), esz = BITS(insn, 23, 22), opc = BITS(insn, 16, 12), rd = BITS(insn, 4, 0);
	int key = u << 5 | opc, n;
	vreg a = c->v[BITS(insn, 9, 5)], d = c->v[rd], r = { 0 };
	u64 o, v[8];
	if (key == 0x12 || key == 0x14 || key == 0x32 || key == 0x34) {
		if (esz == 3 || (scalar && key == 0x12)) return 0;
		for (int i = 0; i < (scalar ? 1 : 8 >> esz); i++) {
			u64 x = get(&a, esz + 1, i);
			v[i] = key == 0x12 ? x : key == 0x14 ? sats(sx(x, esz + 1), esz) : key == 0x32 ? satu(sx(x, esz + 1), esz) : satu((s128)x, esz);
		}
		return narrow(c, rd, q, scalar, esz, v);
	}
	if (key == 0x33) {	/* SHLL */
		if (esz == 3 || scalar) return 0;
		n = 8 >> esz;
		for (int i = 0; i < n; i++) set(&r, esz + 1, i, get(&a, esz, (q ? n : 0) + i) << (8 << esz));
		c->v[rd] = r;
		return 1;
	}
	if (key == 3 || key == 0x23 || key == 7 || key == 0x27) {
		if (esz == 3 && !q) return 0;
		n = scalar ? 1 : (q ? 16 : 8) >> esz;
		for (int i = 0; i < n; i++) {
			u64 x = get(&a, esz, i), y = get(&d, esz, i);
			s64 s = sx(x, esz);
			if (key == 3) o = sats((s128)sx(y, esz) + x, esz);
			else if (key == 0x23) o = satu((s128)y + s, esz);
			else o = sats(key == 7 && s >= 0 ? (s128)s : -(s128)s, esz);
			set(&r, esz, i, o);
		}
		c->v[rd] = r;
		return 1;
	}
	if (scalar && esz == 3 && (key == 0x28 || key == 0x29)) {	/* CMGE CMLE with zero */
		r.d[0] = (key == 0x28 ? (s64)a.d[0] >= 0 : (s64)a.d[0] <= 0) ? ~0ull : 0;
		c->v[rd] = r;
		return 1;
	}
	if (key == 0x25 && esz == 1 && !scalar) {	/* RBIT */
		for (int i = 0; i < (q ? 16 : 8); i++) for (int k = 0; k < 8; k++) r.b[i] |= (a.b[i] >> k & 1) << (7 - k);
		c->v[rd] = r;
		return 1;
	}
	if (opc < 0x0c || (opc < 0x10 && !BIT(insn, 23)) || (opc > 0x0f && opc < 0x16)) return 0;
	/* floating point */
	int e = 2 + BIT(insn, 22), hi = BIT(insn, 23);
	key = u << 6 | hi << 5 | opc;
	if (key == 0x16 || key == 0x56) {	/* FCVTN, FCVTXN: from e to the size below */
		if (key == 0x16 ? scalar : e != 3) return 0;
		if (key == 0x16) e = BIT(insn, 22) ? 3 : 2;
		for (int i = 0; i < (scalar ? 1 : 16 >> e); i++) v[i] = key == 0x56 ? fcvtxn(get(&a, e, i)) : fconv(get(&a, e, i), e, e - 1);
		return narrow(c, rd, q, scalar, e - 1, v);
	}
	if (key == 0x17) {	/* FCVTL */
		if (scalar) return 0;
		n = 16 >> e;
		for (int i = 0; i < n; i++) set(&r, e, i, fconv(get(&a, e - 1, (q ? n : 0) + i), e - 1, e));
		c->v[rd] = r;
		return 1;
	}
	if (e == 3 && !q) return 0;
	if (scalar) switch (key) {
		case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x2c: case 0x2d: case 0x2e: case 0x3a: case 0x3b: case 0x3d:
		case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x6c: case 0x6d: case 0x7a: case 0x7b: case 0x7d: break;
		case 0x3f: set(&r, e, 0, frecpx(get(&a, e, 0), e)); c->v[rd] = r; return 1;
		default: return 0;
	}
	for (int i = 0; i < (scalar ? 1 : (q ? 16 : 8) >> e); i++) {
		if (!misc_fp(key, e, get(&a, e, i), &o)) return 0;
		set(&r, e, i, o);
	}
	c->v[rd] = r;
	return 1;
}

static int two_misc_half(struct cpu *c, u32 insn, int scalar)
{
	int q = BIT(insn, 30), rd = BITS(insn, 4, 0), opc = BITS(insn, 16, 12), key = BIT(insn, 29) << 6 | BIT(insn, 23) << 5 | opc;
	vreg a = c->v[BITS(insn, 9, 5)], r = { 0 };
	u64 o;
	if (opc < 0x0c || (opc < 0x10 && !BIT(insn, 23)) || (opc > 0x0f && opc < 0x18)) return 0;
	if (scalar) switch (key) {
		case 0x1a: case 0x1b: case 0x1c: case 0x1d: case 0x2c: case 0x2d: case 0x2e: case 0x3a: case 0x3b: case 0x3d:
		case 0x5a: case 0x5b: case 0x5c: case 0x5d: case 0x6c: case 0x6d: case 0x7a: case 0x7b: case 0x7d: break;
		case 0x3f: r.h[0] = frecpx(a.h[0], 1); c->v[rd] = r; return 1;
		default: return 0;
	}
	for (int i = 0; i < (scalar ? 1 : q ? 8 : 4); i++) {
		if (!misc_fp(key, 1, a.h[i], &o)) return 0;
		r.h[i] = o;
	}
	c->v[rd] = r;
	return 1;
}

/* scalar pairwise, and across all lanes */
static int across(struct cpu *c, u32 insn, int scalar)
{
	int q = BIT(insn, 30), u = BIT(insn, 29), opc = BITS(insn, 16, 12), rd = BITS(insn, 4, 0), n;
	int e = u ? 2 + BIT(insn, 22) : 1, op;
	vreg a = c->v[BITS(insn, 9, 5)], r = { 0 };
	if (!u && BIT(insn, 22)) return 0;
	switch (opc) {
	case 0x0c: op = BIT(insn, 23) ? FOP_MINNM : FOP_MAXNM; break;
	case 0x0f: op = BIT(insn, 23) ? FOP_MIN : FOP_MAX; break;
	case 0x0d: if (!scalar || BIT(insn, 23)) return 0; op = FOP_ADD; break;
	default: return 0;
	}
	if (!scalar && (e == 3 || (e == 2 && !q))) return 0;
	n = scalar ? 2 : (q ? 16 : 8) >> e;
	u64 v[8];
	for (int i = 0; i < n; i++) v[i] = get(&a, e, i);
	for (; n > 1; n /= 2) for (int i = 0; i < n / 2; i++) v[i] = fbin(op, v[2 * i], v[2 * i + 1], e);
	set(&r, e, 0, v[0]);
	c->v[rd] = r;
	return 1;
}

static int three_diff(struct cpu *c, u32 insn, int scalar)
{
	int q = BIT(insn, 30) && !scalar, u = BIT(insn, 29), esz = BITS(insn, 23, 22), opc = BITS(insn, 15, 12), rd = BITS(insn, 4, 0);
	int n = scalar ? 1 : 8 >> esz, off = q ? 8 >> esz : 0;
	vreg a = c->v[BITS(insn, 9, 5)], b = c->v[BITS(insn, 20, 16)], d = c->v[rd], r = { 0 };
	if (u) return 0;
	if (opc == 14 && !scalar) {	/* PMULL */
		if (esz == 3) {
			u128 p = pmull64(a.d[q], b.d[q]);
			r.d[0] = (u64)p; r.d[1] = (u64)(p >> 64);
		} else if (esz == 0) {
			for (int i = 0; i < 8; i++) for (int k = 0; k < 8; k++) if (b.b[off + i] >> k & 1) r.h[i] ^= a.b[off + i] << k;
		} else return 0;
	} else if ((opc == 9 || opc == 11 || opc == 13) && (esz == 1 || esz == 2)) {
		for (int i = 0; i < n; i++)
			set(&r, esz + 1, i, sqdmull(get(&d, esz + 1, i), get(&a, esz, off + i), get(&b, esz, off + i), esz, opc == 13 ? 0 : opc == 9 ? 1 : 2));
	} else return 0;
	c->v[rd] = r;
	return 1;
}

static int shift_imm(struct cpu *c, u32 insn, int scalar)
{
	int q = BIT(insn, 30) || scalar, u = BIT(insn, 29), immh = BITS(insn, 22, 19), opc = BITS(insn, 15, 11), rd = BITS(insn, 4, 0);
	if (!immh) return 0;
	int esz = 31 - __builtin_clz(immh), w = 8 << esz, imm = BITS(insn, 22, 16), rsh = 2 * w - imm, lsh = imm - w;
	vreg a = c->v[BITS(insn, 9, 5)], d = c->v[rd], r = { 0 };
	u64 v[8], o;
	if (opc >= 0x10 && opc <= 0x13) {	/* narrowing */
		if (esz == 3 || (scalar && opc < 0x12 && !u)) return 0;
		for (int i = 0; i < (scalar ? 1 : 8 >> esz); i++) {
			u64 x = get(&a, esz + 1, i);
			int uns = u && opc >= 0x12;
			s128 t = uns ? (s128)x : (s128)sx(x, esz + 1);
			if (opc & 1) t += (s128)1 << (rsh - 1);
			t >>= rsh;
			v[i] = opc < 0x12 && !u ? (u64)t & mask(esz) : u ? satu(t, esz) : sats(t, esz);
		}
		return narrow(c, rd, BIT(insn, 30), scalar, esz, v);
	}
	if (esz == 3 && !q) return 0;
	int n = scalar ? 1 : (q ? 16 : 8) >> esz;
	if (scalar && opc < 0x0c && esz != 3) return 0;
	for (int i = 0; i < n; i++) {
		u64 x = get(&a, esz, i), z = get(&d, esz, i);
		switch (u << 5 | opc) {
		case 0x00: case 0x20: o = shl(x, -rsh, esz, u, 0, 0); break;
		case 0x02: case 0x22: o = z + shl(x, -rsh, esz, u, 0, 0); break;
		case 0x04: case 0x24: o = shl(x, -rsh, esz, u, 1, 0); break;
		case 0x06: case 0x26: o = z + shl(x, -rsh, esz, u, 1, 0); break;
		case 0x28: { u64 m = rsh == w ? 0 : mask(esz) >> rsh; o = (z & ~m) | (rsh == w ? 0 : x >> rsh); break; }
		case 0x0a: o = x << lsh; break;
		case 0x2a: { u64 m = mask(esz) << lsh; o = (z & ~m) | (x << lsh & m); break; }
		case 0x2c: o = satu((s128)sx(x, esz) << lsh, esz); break;
		case 0x0e: case 0x2e: o = shl(x, lsh, esz, u, 0, 1); break;
		case 0x1c: case 0x3c:
			if (!esz) return 0;
			o = fromint(u ? x : (u64)sx(x, esz), !u, rsh, esz);
			break;
		case 0x1f: case 0x3f:
			if (!esz) return 0;
			o = toint(fnan(x, esz) ? NAN : ldexp(fval(x, esz), rsh), 3, w, u);
			break;
		default: return 0;
		}
		set(&r, esz, i, o & mask(esz));
	}
	c->v[rd] = r;
	return 1;
}

static int by_element(struct cpu *c, u32 insn, int scalar)
{
	int q = BIT(insn, 30) || scalar, u = BIT(insn, 29), size = BITS(insn, 23, 22), opc = BITS(insn, 15, 12), rd = BITS(insn, 4, 0);
	int h = BIT(insn, 11), l = BIT(insn, 21), m = BIT(insn, 20), key = u << 4 | opc, n;
	vreg a = c->v[BITS(insn, 9, 5)], d = c->v[rd], r = { 0 }, *lo = &c->v[BITS(insn, 19, 16)], *full = &c->v[BITS(insn, 20, 16)];
	switch (key) {
	case 0x01: case 0x05: case 0x09: case 0x19: {	/* FMLA FMLS FMUL FMULX */
		if (size == 1 || (size == 3 && (l || !q))) return 0;
		int e = size ? size : 1;
		u64 y = e == 1 ? lo->h[h << 2 | l << 1 | m] : e == 2 ? full->s[h << 1 | l] : full->d[h];
		n = scalar ? 1 : (q ? 16 : 8) >> e;
		for (int i = 0; i < n; i++) {
			u64 x = get(&a, e, i), z = get(&d, e, i);
			set(&r, e, i, key == 0x01 ? fma_e(z, x, y, e) : key == 0x05 ? fma_e(z, x ^ fsign(e), y, e) : key == 0x09 ? fbin(FOP_MUL, x, y, e) : fmulx(x, y, e));
		}
		goto done;
	}
	case 0x00: case 0x04: case 0x18: case 0x1c: {	/* FMLAL FMLSL */
		if (scalar || size != 2) return 0;
		int off = u ? (q ? 4 : 2) : 0;
		u64 y = lo->h[h << 2 | l << 1 | m];
		for (int i = 0; i < (q ? 4 : 2); i++) {
			u64 x = a.h[off + i] ^ (opc & 4 ? 0x8000 : 0);
			r.s[i] = f32_fma(d.s[i], WIDE(x), WIDE(y));
		}
		goto done;
	}
	case 0x0e: case 0x1e:	/* SDOT UDOT */
		if (scalar || size != 2) return 0;
		for (int i = 0; i < (q ? 4 : 2); i++) r.s[i] = dot(d.s[i], a.s[i], full->s[h << 1 | l], u);
		goto done;
	case 0x11: case 0x13: case 0x15: case 0x17: {	/* FCMLA */
		if (scalar || (size != 1 && size != 2) || (size == 1 && h && !q) || (size == 2 && (l || !q))) return 0;
		int k = size == 1 ? h << 1 | l : h;
		u64 re = get(full, size, 2 * k), im = get(full, size, 2 * k + 1);
		for (int i = 0; i < (q ? 8 : 4) >> size; i++) fcmla(&r, &d, &a, re, im, i, size, opc >> 1 & 3);
		goto done;
	}
	}
	if (size != 1 && size != 2) return 0;
	u64 y = size == 1 ? lo->h[h << 2 | l << 1 | m] : full->s[h << 1 | l];
	switch (key) {
	case 0x08: case 0x10: case 0x14:
		if (scalar) return 0;
		/* fall through */
	case 0x0c: case 0x0d: case 0x1d: case 0x1f:
		n = scalar ? 1 : (q ? 16 : 8) >> size;
		for (int i = 0; i < n; i++) {
			u64 x = get(&a, size, i), z = get(&d, size, i);
			set(&r, size, i, key == 0x08 ? x * y : key == 0x10 ? z + x * y : key == 0x14 ? z - x * y :
			    key == 0x0c ? sqdmulh(x, y, size, 0) : key == 0x0d ? sqdmulh(x, y, size, 1) : sqrdmlah(z, x, y, size, key == 0x1f));
		}
		goto done;
	case 0x02: case 0x12: case 0x06: case 0x16: case 0x0a: case 0x1a:
		if (scalar) return 0;
		/* fall through */
	case 0x03: case 0x07: case 0x0b: {
		int off = q && !scalar ? 8 >> size : 0;
		n = scalar ? 1 : 8 >> size;
		for (int i = 0; i < n; i++) {
			u64 x = get(&a, size, off + i), z = get(&d, size + 1, i), p = u ? x * y : (u64)(sx(x, size) * sx(y, size)), o;
			if (opc & 1) o = sqdmull(z, x, y, size, opc == 11 ? 0 : opc == 3 ? 1 : 2);
			else o = opc == 10 ? p : opc == 2 ? z + p : z - p;
			set(&r, size + 1, i, o);
		}
		goto done;
	}
	}
	return 0;
done:
	c->v[rd] = r;
	return 1;
}

/* ---------- crypto ---------- */

static u8 sbox[256], isbox[256];
static u8 gmul(u8 a, u8 b)
{
	u8 r = 0;
	for (; b; b >>= 1, a = a << 1 ^ (a >> 7) * 0x1b) if (b & 1) r ^= a;
	return r;
}
__attribute__((constructor)) static void aes_init(void)
{
	for (int i = 0; i < 256; i++) {
		u8 v = 1;
		for (int k = 0; k < 254; k++) v = gmul(v, i);	/* i^254, the inverse */
		if (!i) v = 0;
		v ^= (u8)(v << 1 | v >> 7) ^ (u8)(v << 2 | v >> 6) ^ (u8)(v << 3 | v >> 5) ^ (u8)(v << 4 | v >> 4) ^ 0x63;
		sbox[i] = v;
		isbox[v] = i;
	}
}
static int aes(struct cpu *c, u32 insn)
{
	int rd = BITS(insn, 4, 0), opc = BITS(insn, 16, 12);
	vreg a = c->v[BITS(insn, 9, 5)], r;
	if (opc < 4 || opc > 7) return 0;
	if (opc < 6) {
		for (int i = 0; i < 16; i++) a.b[i] ^= c->v[rd].b[i];
		for (int i = 0; i < 16; i++) r.b[i] = opc == 4 ? sbox[a.b[(i + 4 * (i & 3)) & 15]] : isbox[a.b[(i - 4 * (i & 3)) & 15]];
	} else {
		int inv = opc == 7;
		for (int i = 0; i < 16; i++) {
			u8 *p = a.b + (i & ~3);
			int k = i & 3;
			r.b[i] = gmul(p[k], inv ? 14 : 2) ^ gmul(p[(k + 1) & 3], inv ? 11 : 3) ^ gmul(p[(k + 2) & 3], inv ? 13 : 1) ^ gmul(p[(k + 3) & 3], inv ? 9 : 1);
		}
	}
	c->v[rd] = r;
	return 1;
}

static u32 rol(u32 x, int n) { return x << n | x >> (32 - n); }
static u32 ror(u32 x, int n) { return x >> n | x << (32 - n); }
static u64 ror64(u64 x, int n) { return n ? x >> n | x << (64 - n) : x; }
static u32 choose(u32 x, u32 y, u32 z) { return ((y ^ z) & x) ^ z; }
static u32 major(u32 x, u32 y, u32 z) { return (x & y) | ((x | y) & z); }

static vreg sha256(vreg x, vreg y, vreg w, int part1)
{
	for (int e = 0; e < 4; e++) {
		u32 t = y.s[3] + (ror(y.s[0], 6) ^ ror(y.s[0], 11) ^ ror(y.s[0], 25)) + choose(y.s[0], y.s[1], y.s[2]) + w.s[e];
		u32 nx = t + (ror(x.s[0], 2) ^ ror(x.s[0], 13) ^ ror(x.s[0], 22)) + major(x.s[0], x.s[1], x.s[2]), ny = t + x.s[3];
		x = (vreg){ .s = { nx, x.s[0], x.s[1], x.s[2] } };
		y = (vreg){ .s = { ny, y.s[0], y.s[1], y.s[2] } };
	}
	return part1 ? x : y;
}

static int sha_three(struct cpu *c, u32 insn)
{
	int rd = BITS(insn, 4, 0), opc = BITS(insn, 14, 12);
	vreg n = c->v[BITS(insn, 9, 5)], m = c->v[BITS(insn, 20, 16)], d = c->v[rd], r;
	switch (opc) {
	case 0: case 1: case 2: {	/* SHA1C SHA1P SHA1M */
		u32 y = n.s[0];
		for (int e = 0; e < 4; e++) {
			u32 t = opc == 0 ? choose(d.s[1], d.s[2], d.s[3]) : opc == 1 ? d.s[1] ^ d.s[2] ^ d.s[3] : major(d.s[1], d.s[2], d.s[3]);
			y += rol(d.s[0], 5) + t + m.s[e];
			u32 last = d.s[3];
			d = (vreg){ .s = { y, d.s[0], rol(d.s[1], 30), d.s[2] } };
			y = last;
		}
		r = d;
		break;
	}
	case 3:
		r.d[0] = d.d[1] ^ d.d[0] ^ m.d[0];
		r.d[1] = n.d[0] ^ d.d[1] ^ m.d[1];
		break;
	case 4: r = sha256(d, n, m, 1); break;
	case 5: r = sha256(n, d, m, 0); break;
	case 6: {	/* SHA256SU1 */
		u32 t0[4] = { n.s[1], n.s[2], n.s[3], m.s[0] };
		for (int e = 0; e < 4; e++) {
			u32 x = e < 2 ? m.s[2 + e] : r.s[e - 2];
			r.s[e] = (ror(x, 17) ^ ror(x, 19) ^ x >> 10) + d.s[e] + t0[e];
		}
		break;
	}
	default: return 0;
	}
	c->v[rd] = r;
	return 1;
}

static int sha_two(struct cpu *c, u32 insn)
{
	int rd = BITS(insn, 4, 0), opc = BITS(insn, 16, 12);
	vreg n = c->v[BITS(insn, 9, 5)], d = c->v[rd], r = { 0 };
	if (opc == 0) r.s[0] = rol(n.s[0], 30);
	else if (opc == 1) {
		u32 t[4] = { d.s[0] ^ n.s[1], d.s[1] ^ n.s[2], d.s[2] ^ n.s[3], d.s[3] };
		for (int i = 0; i < 4; i++) r.s[i] = rol(t[i], 1);
		r.s[3] ^= rol(t[0], 2);
	} else if (opc == 2) {
		u32 t[4] = { d.s[1], d.s[2], d.s[3], n.s[0] };
		for (int i = 0; i < 4; i++) r.s[i] = d.s[i] + (ror(t[i], 7) ^ ror(t[i], 18) ^ t[i] >> 3);
	} else return 0;
	c->v[rd] = r;
	return 1;
}

static int sha_late(struct cpu *c, u32 insn)
{
	int rd = BITS(insn, 4, 0);
	vreg x = c->v[BITS(insn, 9, 5)], y = c->v[BITS(insn, 20, 16)], a = c->v[BITS(insn, 14, 10)], w = c->v[rd], r;
	#define S0(v) (ror64(v, 28) ^ ror64(v, 34) ^ ror64(v, 39))
	#define S1(v) (ror64(v, 14) ^ ror64(v, 18) ^ ror64(v, 41))
	#define s0(v) (ror64(v, 1) ^ ror64(v, 8) ^ (v) >> 7)
	#define s1(v) (ror64(v, 19) ^ ror64(v, 61) ^ (v) >> 6)
	#define MAJ(p, q, s) (((p) & (q)) ^ ((p) & (s)) ^ ((q) & (s)))
	if ((insn & 0xff808000) == 0xce000000 && !BIT(insn, 22)) {	/* EOR3 BCAX */
		for (int i = 0; i < 2; i++) r.d[i] = BIT(insn, 21) ? x.d[i] ^ (y.d[i] & ~a.d[i]) : x.d[i] ^ y.d[i] ^ a.d[i];
	} else if ((insn & 0xffe00000) == 0xce800000) {	/* XAR */
		for (int i = 0; i < 2; i++) r.d[i] = ror64(x.d[i] ^ y.d[i], BITS(insn, 15, 10));
	} else if ((insn & 0xfffffc00) == 0xcec08000) {	/* SHA512SU0 */
		r.d[0] = w.d[0] + s0(w.d[1]);
		r.d[1] = w.d[1] + s0(x.d[0]);
	} else if ((insn & 0xffe0f000) == 0xce608000) switch (BITS(insn, 11, 10)) {
		case 0:
			r.d[1] = ((y.d[1] & x.d[0]) ^ (~y.d[1] & x.d[1])) + S1(y.d[1]) + w.d[1];
			a.d[0] = r.d[1] + y.d[0];
			r.d[0] = ((a.d[0] & y.d[1]) ^ (~a.d[0] & x.d[0])) + S1(a.d[0]) + w.d[0];
			break;
		case 1:
			r.d[1] = MAJ(x.d[0], y.d[1], y.d[0]) + S0(y.d[0]) + w.d[1];
			r.d[0] = MAJ(r.d[1], y.d[0], y.d[1]) + S0(r.d[1]) + w.d[0];
			break;
		case 2: for (int i = 0; i < 2; i++) r.d[i] = w.d[i] + s1(x.d[i]) + y.d[i]; break;
		default: for (int i = 0; i < 2; i++) r.d[i] = x.d[i] ^ ror64(y.d[i], 63); break;
	} else return 0;
	c->v[rd] = r;
	return 1;
}

int simd_more(struct cpu *c, u32 insn)
{
	if (BITS(insn, 31, 24) == 0xce) return sha_late(c, insn);
	if ((insn & 0x7e000000) == 0x1e000000) return scalar_fp(c, insn);
	if (insn >> 31) return 0;
	if ((insn & 0xff3e0c00) == 0x4e280800) return BITS(insn, 23, 22) ? 0 : aes(c, insn);
	int scalar = BITS(insn, 28, 28) && BIT(insn, 30);
	if (!scalar && BIT(insn, 28)) return 0;
	if (BIT(insn, 24)) {
		if (!BIT(insn, 10)) return by_element(c, insn, scalar);
		if (BIT(insn, 23)) return 0;
		if (!scalar && !BITS(insn, 22, 19) && BITS(insn, 15, 11) == 0x1f && !BIT(insn, 29)) {	/* FMOV, half */
			u64 v = fpimm(BITS(insn, 18, 16) << 5 | BITS(insn, 9, 5), 1) * 0x0001000100010001ull;
			c->v[BITS(insn, 4, 0)] = (vreg){ .d = { v, BIT(insn, 30) ? v : 0 } };
			return 1;
		}
		return shift_imm(c, insn, scalar);
	}
	if (scalar && !BIT(insn, 29) && !BITS(insn, 23, 22)) {
		if (!BIT(insn, 21) && !BIT(insn, 15) && !BITS(insn, 11, 10)) return sha_three(c, insn);
		if (BITS(insn, 21, 17) == 0x14 && BITS(insn, 11, 10) == 2) return sha_two(c, insn);
	}
	if (BIT(insn, 21)) {
		if (BIT(insn, 10)) return three_same(c, insn, scalar);
		if (!BIT(insn, 11)) return three_diff(c, insn, scalar);
		switch (BITS(insn, 20, 17)) {
		case 0: return two_misc(c, insn, scalar);
		case 8: return across(c, insn, scalar);
		case 12: return BIT(insn, 22) ? two_misc_half(c, insn, scalar) : 0;
		}
		return 0;
	}
	if (BIT(insn, 15) && BIT(insn, 10)) return three_extra(c, insn, scalar);
	if (BIT(insn, 22) && !BITS(insn, 15, 14) && BIT(insn, 10)) return three_same_half(c, insn, scalar);
	return 0;
}
