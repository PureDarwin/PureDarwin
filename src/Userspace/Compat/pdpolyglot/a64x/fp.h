/* Copyright (c) 2026 Jonathan McAvin, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
/* a64x - AArch64 FP semantics helpers (bit patterns in, bit patterns out) */
#ifndef FP_H
#define FP_H
enum { FOP_ADD, FOP_SUB, FOP_MUL, FOP_DIV, FOP_MAX, FOP_MIN, FOP_MAXNM, FOP_MINNM, FOP_ABD, FOP_NMUL };
extern int fp_dn, x87_mode;
u64 f64_bin(int op, u64 a, u64 b);
u32 f32_bin(int op, u32 a, u32 b);
u64 f64_fma(u64 a, u64 n, u64 m);
u32 f32_fma(u32 a, u32 n, u32 m);
u64 f64_sqrt(u64 a);
u32 f32_sqrt(u32 a);
u32 f64_to_f32(u64 a);
u64 f32_to_f64(u32 a);
void fp_host_init(void);
int host_has_sse2(void);

u64 i64_to_f64(u64 x, int sgn);
u32 i64_to_f32(u64 x, int sgn);
#endif
