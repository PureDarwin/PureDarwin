// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// test cases shared by both sides: an instruction and a full register state from a seed
#include <stdint.h>
typedef struct { uint64_t x[31], sp; uint64_t v[64]; uint64_t nzcv; } state;
#define BUF 0x40000000ull
#define BUFLEN 0x4000
static uint64_t rs;
static uint64_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return rs * 0x2545f4914f6cdd1dull; }
static const uint64_t dsp[] = { 0, 1, 0x000fffffffffffffull, 0x0010000000000000ull, 0x3ff0000000000000ull, 0x3fe0000000000000ull, 0x3ff8000000000000ull,
	0x4000000000000000ull, 0x4008000000000000ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull, 0x7ff0000000000001ull, 0x7ff8000000000000ull, 0x7ff8000000001234ull,
	0x41e0000000000000ull, 0x41dfffffffc00000ull, 0x43e0000000000000ull, 0x43f0000000000000ull, 0x4330000000000001ull, 0x3ff0000000000001ull, 0x4004000000000000ull, 0x7ffb0db7a0000000ull };
static const uint32_t ssp[] = { 0, 1, 0x7fffff, 0x800000, 0x3f800000, 0x3f000000, 0x3fc00000, 0x40000000, 0x40400000, 0x7f7fffff, 0x7f800000, 0x7f800001,
	0x7fc00000, 0x7fc01234, 0x4f000000, 0x4effffff, 0x5f000000, 0x5f800000, 0x4b000001, 0x40200000, 0x33800000, 0x00200000 };
static const uint16_t hsp[] = { 0, 1, 0x3ff, 0x400, 0x3c00, 0x3800, 0x3e00, 0x4000, 0x4200, 0x7bff, 0x7c00, 0x7c01, 0x7e00, 0x7e12, 0x7800, 0x77ff, 0x3c01, 0x4100, 0x0100, 0x0080 };
#define N(a) (sizeof a / sizeof *a)
static uint64_t lane64(void)
{
	uint64_t r = rnd(), k = r & 15, o = 0;
	switch (k) {
	case 0: case 1: return dsp[rnd() % N(dsp)] | (rnd() & 1) << 63;
	case 2: case 3: for (int i = 0; i < 2; i++) o |= (uint64_t)(ssp[rnd() % N(ssp)] | (uint32_t)(rnd() & 1) << 31) << 32 * i; return o;
	case 4: case 5: for (int i = 0; i < 4; i++) o |= (uint64_t)(uint16_t)(hsp[rnd() % N(hsp)] | (rnd() & 1) << 15) << 16 * i; return o;
	case 6: { double d = (double)(int64_t)(rnd() >> (rnd() & 63)) / 16; __builtin_memcpy(&o, &d, 8); return o | (rnd() & 1) << 63; }
	case 7: for (int i = 0; i < 2; i++) { float f = (float)(int64_t)(rnd() >> (20 + (rnd() & 40))) / 8; uint32_t u; __builtin_memcpy(&u, &f, 4); o |= (uint64_t)(u ^ (uint32_t)(rnd() & 1) << 31) << 32 * i; } return o;
	case 8: for (int i = 0; i < 4; i++) o |= (uint64_t)(uint16_t)(0x3000 + rnd() % 0x3000 + ((rnd() & 1) << 15)) << 16 * i; return o;
	case 9: for (int i = 0; i < 8; i++) { static const uint8_t b[] = { 0, 1, 0x7f, 0x80, 0xff, 0xfe, 2, 0x40 }; o |= (uint64_t)b[rnd() & 7] << 8 * i; } return o;
	case 10: return rnd() >> (rnd() & 63);
	case 11: return ~(rnd() >> (rnd() & 63));
	default: return rnd();
	}
}
// cls: 0 vector and float data processing, 1 integer data processing, 2 loads and stores
static uint32_t gen(int cls, uint64_t n, state *s)
{
	uint32_t w;
	rs = (n + 1) * 0x9e3779b97f4a7c15ull ^ (uint64_t)cls << 60 ^ 0x1234567;
	rnd(); rnd();
	for (int i = 0; i < 64; i++) s->v[i] = lane64();
	for (int i = 0; i < 31; i++) s->x[i] = lane64();
	s->sp = BUF + BUFLEN / 2;
	s->nzcv = (rnd() & 15) << 28;
	w = (uint32_t)(rnd() >> 13);
	if (cls == 0) {
		w = (w & ~0x0e000000u) | 0x0e000000u;
		uint32_t t = rnd() & 31;
		if (t < 4) w = (w & ~0xff3e0c00u) | 0x4e280800u;
		else if (t < 6) w = (w & ~0xfe000000u) | 0xce000000u;
		else if (t < 8) w = (w & ~0xff000000u) | 0x5e000000u;
		else if (t < 18) w &= ~0x80000000u;
		else if (t < 24) w = (w & ~0xff000000u) | 0x1e000000u | (w & 0x81000000u);
		if ((w & 0x9f000000) == 0x0e000000 || (w & 0xdf000000) == 0x5e000000) {
			t = rnd() & 7;
			if (t < 2) w = (w & ~0x003e0c00u) | 0x00200800u;
			else if (t == 2) w = (w & ~0x007e0c00u) | 0x00780800u;
			else if (t == 3) w = (w & ~0x003e0c00u) | 0x00300800u;
		}
		if ((w & 0x7f000000) == 0x1e000000) {
			t = rnd() & 7;
			if (t < 2) w = (w & ~0x00207c00u) | 0x00204000u;
			else if (t < 5) w = (w & ~0x0020fc00u) | 0x00200000u;
		}
	} else if (cls == 1) {
		do {
			w = (uint32_t)(rnd() >> 13);
			w = (w & ~0x1e000000u) | (rnd() & 1 ? 0x0a000000u | (w & 0x10000000u) : 0x10000000u | (w & 0x02000000u));
			if ((w & 0x1fe00000) == 0x1ac00000 && (rnd() & 1)) w &= ~0x0000c000u;
		} while ((w & 0x1f000000) == 0x10000000);
	} else {
		w = (w & ~0x0a000000u) | 0x08000000u;
		s->x[w >> 5 & 31 % 31] = BUF + BUFLEN / 2 + (rnd() & 3 ? (rnd() & 0x7f) * 16 : rnd() & 0xff);
		if ((w >> 5 & 31) != 31) s->x[w >> 5 & 31] = BUF + BUFLEN / 2 + (rnd() & 3 ? (rnd() & 0x7f) * 16 : rnd() & 0xff);
		if ((w >> 16 & 31) != (w >> 5 & 31) && (w >> 16 & 31) != 31) s->x[w >> 16 & 31] = (int64_t)(rnd() & 0x1ff) - 256;
	}
	return w;
}
static void fill(uint8_t *b) { uint64_t t = rs | 1; for (int i = 0; i < BUFLEN; i += 8) { t ^= t << 13; t ^= t >> 7; t ^= t << 17; __builtin_memcpy(b + i, &t, 8); } }
static uint64_t sum(const uint8_t *b) { uint64_t h = 1; for (int i = 0; i < BUFLEN; i += 8) { uint64_t t; __builtin_memcpy(&t, b + i, 8); h = (h ^ t) * 0x100000001b3ull; h ^= h >> 29; } return h; }
typedef struct { uint32_t insn, kind; state s; uint64_t mem; } record;
