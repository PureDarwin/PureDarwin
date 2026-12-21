/* Copyright (c) 2026 Jonathan McAvin, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
/*
 * a64x - AArch64 scalar FP semantics on any host: NaN rules, signed zeros,
 * and exact double results on x87 (no excess precision, no double rounding).
 */
#include <string.h>
#include <math.h>
#include "a64.h"
#include "fp.h"

static inline double D(u64 x) { double d; memcpy(&d, &x, 8); return d; }
static inline u64 DB(double d) { u64 x; memcpy(&x, &d, 8); return x; }
static inline float F(u32 x) { float f; memcpy(&f, &x, 4); return f; }
static inline u32 FB(float f) { u32 x; memcpy(&x, &f, 4); return x; }

#define D_NAN(x) (((x) & 0x7fffffffffffffffull) > 0x7ff0000000000000ull)
#define D_SNAN(x) (D_NAN(x) && !((x) & 0x0008000000000000ull))
#define F_NAN(x) (((x) & 0x7fffffffu) > 0x7f800000u)
#define F_SNAN(x) (F_NAN(x) && !((x) & 0x00400000u))
#define D_DEFNAN 0x7ff8000000000000ull
#define F_DEFNAN 0x7fc00000u

int fp_dn;	/* FPCR.DN: default NaN */

/* AArch64 NaN propagation: first SNaN, then first QNaN, quieted */
static int nan2_d(u64 a, u64 b, u64 *r)
{
	if (!D_NAN(a) && !D_NAN(b)) return 0;
	if (fp_dn) *r = D_DEFNAN;
	else if (D_SNAN(a)) *r = a | 0x0008000000000000ull;
	else if (D_SNAN(b)) *r = b | 0x0008000000000000ull;
	else *r = D_NAN(a) ? a : b;
	return 1;
}
static int nan2_f(u32 a, u32 b, u32 *r)
{
	if (!F_NAN(a) && !F_NAN(b)) return 0;
	if (fp_dn) *r = F_DEFNAN;
	else if (F_SNAN(a)) *r = a | 0x00400000u;
	else if (F_SNAN(b)) *r = b | 0x00400000u;
	else *r = F_NAN(a) ? a : b;
	return 1;
}
static int nan3_d(u64 a, u64 b, u64 c, u64 *r)
{
	if (!D_NAN(a) && !D_NAN(b) && !D_NAN(c)) return 0;
	if (fp_dn) { *r = D_DEFNAN; return 1; }
	if (D_SNAN(a)) *r = a; else if (D_SNAN(b)) *r = b; else if (D_SNAN(c)) *r = c;
	else *r = D_NAN(a) ? a : D_NAN(b) ? b : c;
	*r |= 0x0008000000000000ull;
	return 1;
}
static int nan3_f(u32 a, u32 b, u32 c, u32 *r)
{
	if (!F_NAN(a) && !F_NAN(b) && !F_NAN(c)) return 0;
	if (fp_dn) { *r = F_DEFNAN; return 1; }
	if (F_SNAN(a)) *r = a; else if (F_SNAN(b)) *r = b; else if (F_SNAN(c)) *r = c;
	else *r = F_NAN(a) ? a : F_NAN(b) ? b : c;
	*r |= 0x00400000u;
	return 1;
}

/* ---- exact double mul/div for results below 2^-1022 (x87 double-rounds there) ---- */

/* round a positive value m * 2^e (m has its top bit at 63, plus sticky) into a double */
static u64 pack_d(int sign, int e, u64 m, int sticky)
{
	/* value = m * 2^(e-63); biased exponent if normal: e + 1023 */
	int be = e + 1023;
	int shift = 11;			/* 64 - 53 */
	if (be <= 0) shift += 1 - be, be = 0;
	u64 q, rem, half;
	if (shift > 64) return (u64)sign << 63;	/* below half the smallest subnormal */
	if (shift == 64) { q = 0; rem = m; half = 1ull << 63; }
	else { q = m >> shift; rem = m & ((1ull << shift) - 1); half = 1ull << (shift - 1); }
	if (rem > half || (rem == half && (sticky || (q & 1)))) q++;
	u64 bits;
	if (be == 0) bits = q;		/* subnormal, may round up into the smallest normal */
	else {
		if (q >> 53) { q >>= 1; be++; }
		if (be >= 0x7ff) return (u64)sign << 63 | 0x7ff0000000000000ull;
		bits = (u64)be << 52 | (q & 0xfffffffffffffull);
	}
	return (u64)sign << 63 | bits;
}

static void unpack_d(u64 x, int *e, u64 *m)
{
	int be = (x >> 52) & 0x7ff;
	u64 f = x & 0xfffffffffffffull;
	if (be) { *m = f | 1ull << 52; *e = be - 1023; }
	else { *e = -1022; *m = f; while (!(*m >> 52)) { *m <<= 1; (*e)--; } }
}

static u64 soft_mul_d(u64 a, u64 b)
{
	int ea, eb, s = (a ^ b) >> 63;
	u64 ma, mb;
	unpack_d(a, &ea, &ma); unpack_d(b, &eb, &mb);
	/* 53x53 -> 106 bits */
	u64 al = ma & 0xffffffff, ah = ma >> 32, bl = mb & 0xffffffff, bh = mb >> 32;
	u64 ll = al * bl, lh = al * bh, hl = ah * bl, hh = ah * bh;
	u64 mid = (ll >> 32) + (lh & 0xffffffff) + (hl & 0xffffffff);
	u64 lo = (ll & 0xffffffff) | mid << 32;
	u64 hi = hh + (lh >> 32) + (hl >> 32) + (mid >> 32);
	/* product = hi:lo * 2^(ea+eb-104); top bit at 104 or 105 */
	int e = ea + eb;
	int top = hi >> 41 ? 105 : 104;
	if (top == 105) e++;
	int sh = top - 63;	/* move top bit to 63 */
	u64 m = hi << (64 - sh) | lo >> sh;
	int sticky = (lo << (64 - sh)) != 0;
	return pack_d(s, e, m, sticky);
}

static u64 soft_div_d(u64 a, u64 b)
{
	int ea, eb, s = (a ^ b) >> 63;
	u64 ma, mb;
	unpack_d(a, &ea, &ma); unpack_d(b, &eb, &mb);
	int e = ea - eb;
	if (ma < mb) { ma <<= 1; e--; }
	/* quotient bits: ma/mb in [1,2), produce 64 bits with top at 63 */
	u64 q = 0, r = ma;
	for (int i = 0; i < 64; i++) {
		q <<= 1;
		if (r >= mb) { r -= mb; q |= 1; }
		r <<= 1;
	}
	return pack_d(s, e, q, r != 0);
}

static int tiny_d(u64 r) { return (r & 0x7ff0000000000000ull) == 0 && (r << 1); }

/* ---- host arithmetic cores ---- */

#if defined(__i386__) && !defined(__SSE2_MATH__)
#define X87 1
#endif

static u64 core_d(int op, u64 a, u64 b)
{
	volatile double r;
	switch (op) {
	case FOP_ADD: r = D(a) + D(b); break;
	case FOP_SUB: r = D(a) - D(b); break;
	case FOP_MUL: r = D(a) * D(b); break;
	default: r = D(a) / D(b); break;
	}
	u64 x = DB(r);
#ifdef X87
	if (x87_mode && (op == FOP_MUL || op == FOP_DIV) && (tiny_d(x) || !(x << 1))) {
		/* recompute exactly unless an input was zero or inf */
		int az = !(a << 1), bz = !(b << 1);
		int ai = (a << 1) == 0xffe0000000000000ull, bi = (b << 1) == 0xffe0000000000000ull;
		if (op == FOP_MUL && !az && !bz && !ai && !bi) x = soft_mul_d(a, b);
		if (op == FOP_DIV && !az && !bz && !ai && !bi) x = soft_div_d(a, b);
	}
#endif
	return x;
}

#ifdef X87
int x87_mode = 1;
#ifdef HAVE_SSE2_PATH
__attribute__((target("sse2,fpmath=sse")))
static u64 core_d_sse(int op, u64 a, u64 b)
{
	double r;
	switch (op) {
	case FOP_ADD: r = D(a) + D(b); break;
	case FOP_SUB: r = D(a) - D(b); break;
	case FOP_MUL: r = D(a) * D(b); break;
	default: r = D(a) / D(b); break;
	}
	return DB(r);
}
__attribute__((target("sse2,fpmath=sse")))
static u32 core_f_sse(int op, u32 a, u32 b)
{
	float r;
	switch (op) {
	case FOP_ADD: r = F(a) + F(b); break;
	case FOP_SUB: r = F(a) - F(b); break;
	case FOP_MUL: r = F(a) * F(b); break;
	default: r = F(a) / F(b); break;
	}
	return FB(r);
}
#endif
#else
int x87_mode = 0;
#endif

/* float ops via double: one rounding to float is exact for + - * / sqrt */
static u32 core_f(int op, u32 a, u32 b)
{
#if defined(X87) && defined(HAVE_SSE2_PATH)
	if (!x87_mode) return core_f_sse(op, a, b);
#endif
	volatile double r;
	double x = F(a), y = F(b);
	switch (op) {
	case FOP_ADD: r = x + y; break;
	case FOP_SUB: r = x - y; break;
	case FOP_MUL: r = x * y; break;
	default: r = x / y; break;
	}
	volatile float f = (float)r;
	return FB(f);
}

static u64 maxmin_d(int op, u64 a, u64 b)
{
	int max = op == FOP_MAX || op == FOP_MAXNM;
	if (op == FOP_MAXNM || op == FOP_MINNM) {
		/* one quiet NaN and a number: the number */
		if (D_NAN(a) && !D_SNAN(a) && !D_NAN(b)) return b;
		if (D_NAN(b) && !D_SNAN(b) && !D_NAN(a)) return a;
	}
	u64 r;
	if (nan2_d(a, b, &r)) return r;
	if (!((a | b) << 1)) return max ? a & b : a | b;	/* +0 vs -0 */
	int lt = D(a) < D(b);
	return max ? (lt ? b : a) : (lt ? a : b);
}
static u32 maxmin_f(int op, u32 a, u32 b)
{
	int max = op == FOP_MAX || op == FOP_MAXNM;
	if (op == FOP_MAXNM || op == FOP_MINNM) {
		if (F_NAN(a) && !F_SNAN(a) && !F_NAN(b)) return b;
		if (F_NAN(b) && !F_SNAN(b) && !F_NAN(a)) return a;
	}
	u32 r;
	if (nan2_f(a, b, &r)) return r;
	if (!((a | b) << 1)) return max ? a & b : a | b;
	int lt = F(a) < F(b);
	return max ? (lt ? b : a) : (lt ? a : b);
}

u64 f64_bin(int op, u64 a, u64 b)
{
	u64 r;
	if (op >= FOP_MAX) {
		if (op == FOP_ABD) { r = f64_bin(FOP_SUB, a, b); return D_NAN(r) ? r : r & ~(1ull << 63); }
		if (op == FOP_NMUL) { r = f64_bin(FOP_MUL, a, b); return D_NAN(r) ? r : r ^ 1ull << 63; }
		return maxmin_d(op, a, b);
	}
	if (nan2_d(a, b, &r)) return r;
#if defined(X87) && defined(HAVE_SSE2_PATH)
	if (!x87_mode) r = core_d_sse(op, a, b); else
#endif
	r = core_d(op, a, b);
	if (D_NAN(r)) r = D_DEFNAN;	/* invalid op: inf-inf, 0*inf, 0/0 */
	return r;
}

u32 f32_bin(int op, u32 a, u32 b)
{
	u32 r;
	if (op >= FOP_MAX) {
		if (op == FOP_ABD) { r = f32_bin(FOP_SUB, a, b); return F_NAN(r) ? r : r & ~(1u << 31); }
		if (op == FOP_NMUL) { r = f32_bin(FOP_MUL, a, b); return F_NAN(r) ? r : r ^ 1u << 31; }
		return maxmin_f(op, a, b);
	}
	if (nan2_f(a, b, &r)) return r;
	r = core_f(op, a, b);
	if (F_NAN(r)) r = F_DEFNAN;
	return r;
}

/* a + n*m, fused */
u64 f64_fma(u64 a, u64 n, u64 m)
{
	u64 r;
	/* 0*inf with a quiet NaN addend gives the default NaN */
	int zi = ((!(n << 1)) && (m << 1) == 0xffe0000000000000ull) || ((!(m << 1)) && (n << 1) == 0xffe0000000000000ull);
	if (zi && D_NAN(a) && !D_SNAN(a)) return D_DEFNAN;
	if (nan3_d(a, n, m, &r)) return r;
	volatile double v = fma(D(n), D(m), D(a));
	r = DB(v);
	return D_NAN(r) ? D_DEFNAN : r;
}
u32 f32_fma(u32 a, u32 n, u32 m)
{
	u32 r;
	int zi = ((!(n << 1)) && (m << 1) == 0xff000000u) || ((!(m << 1)) && (n << 1) == 0xff000000u);
	if (zi && F_NAN(a) && !F_SNAN(a)) return F_DEFNAN;
	if (nan3_f(a, n, m, &r)) return r;
	volatile float v = fmaf(F(n), F(m), F(a));
	r = FB(v);
	return F_NAN(r) ? F_DEFNAN : r;
}

u64 f64_sqrt(u64 a)
{
	if (D_NAN(a)) return fp_dn ? D_DEFNAN : a | 0x0008000000000000ull;
	if ((a >> 63) && (a << 1)) return D_DEFNAN;
	volatile double v = sqrt(D(a));
	return DB(v);
}
u32 f32_sqrt(u32 a)
{
	if (F_NAN(a)) return fp_dn ? F_DEFNAN : a | 0x00400000u;
	if ((a >> 31) && (a << 1)) return F_DEFNAN;
	volatile double v = sqrt((double)F(a));
	volatile float f = (float)v;
	return FB(f);
}

u32 f64_to_f32(u64 a)
{
	if (D_NAN(a)) return fp_dn ? F_DEFNAN : (u32)(a >> 32 & 0x80000000u) | 0x7fc00000u | (u32)(a >> 29 & 0x3fffff);
	volatile float f = (float)D(a);
	return FB(f);
}
u64 f32_to_f64(u32 a)
{
	if (F_NAN(a)) return fp_dn ? D_DEFNAN : (u64)(a >> 31) << 63 | 0x7ff8000000000000ull | (u64)(a & 0x3fffff) << 29;
	volatile double d = F(a);
	return DB(d);
}

void fp_host_init(void)
{
#ifdef X87
	/* x87: 53-bit precision, round to nearest, all exceptions masked */
	unsigned short cw = 0x027f;
	__asm__ volatile("fldcw %0" :: "m"(cw));
#ifdef HAVE_SSE2_PATH
	if (host_has_sse2()) x87_mode = 0;
#endif
#endif
}

/* integer to fp, rounded once to nearest even in integer arithmetic */
static u64 rnd_shift(u64 m, int sh)
{
	if (sh <= 0) return m << -sh;
	u64 q = m >> sh, rem = m & ((1ull << sh) - 1), half = 1ull << (sh - 1);
	if (rem > half || (rem == half && (q & 1))) q++;
	return q;
}
static u64 i2f(u64 x, int sgn, int mant, int bias)
{
	int s = 0;
	if (sgn && (s64)x < 0) { s = 1; x = -x; }
	if (!x) return 0;
	int top = 63;
	while (!(x >> top)) top--;
	u64 q = rnd_shift(x, top - mant);
	int e = top;
	if (q >> (mant + 1)) { q >>= 1; e++; }
	return (u64)s << (mant + (bias == 1023 ? 11 : 8)) | (u64)(e + bias) << mant | (q & ((1ull << mant) - 1));
}
u64 i64_to_f64(u64 x, int sgn) { return i2f(x, sgn, 52, 1023); }
u32 i64_to_f32(u64 x, int sgn) { return (u32)i2f(x, sgn, 23, 127); }
