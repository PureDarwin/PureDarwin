// pd_msm_chips.c - the chips the driver knows: what each reports to userspace and the compatibles that name it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/of.h>

#include "pd_msm.h"

// what each reports to userspace as the reference driver does and its generation
// (observations/msm-uapi-params.txt). adding one is an entry here and a compatible below
static const struct pd_msm_info a306_info = {
	.name = "adreno 306",
	.model = "Qualcomm Adreno 306",
	.gpu_id = 307,
	.chip_id = 0x03000600ull,
	.gmem_size = 0x20000,
	.gmem_base = 0x100000,
	.max_freq = 400000000,
	.core_clk = "gfx3d",
	// a3xx addresses are 32 bits, the kernel's own buffers sit at the top
	.va_start = 0x01000000ull,
	.va_end = 0xfff00000ull,
	.funcs = &pd_msm_a3xx_funcs,
};

// the a690 on sc8280xp (thinkpad x13s). observed no gpu id, mesa matches the chip id instead
static const struct pd_msm_info a690_info = {
    .name = "adreno 690",
    .model = "Qualcomm Adreno 690",
    .gpu_id = 0,
    .chip_id = 0xffff06090000ull,
    .gmem_size = 0x400000,
    .gmem_base = 0,
    .max_freq = 690000000,
    .core_clk = NULL,               // the gmu sets the gpu clock through hfi votes
    // Linux's layout [A690 spec 6.3, msm-uapi.md]: each file's buffers in its own TTBR0 table, from
    // VA_START to 2^48 (VA_SIZE 0xffff00000000), the kernel's in the TTBR1 half, bit 48 set
    // with UCHE_TRAP_BASE at its top as Linux reports it
    .va_start = 0x100000000ull,
    .va_end = 0x0001000000000000ull,
    .kva_start = 0x0001000000000000ull,
    .kva_end = 0x0001fffffffff000ull,
    .dma_max = ~0ull,
    .uche_trap_base = 0x0001fffffffff000ull,
    .highest_bank_bit = 16,
    .ubwc_swizzle = 6,
    .macrotile_mode = 1,
    .funcs = &pd_msm_a6xx_funcs,
};

// the a618 on sc7180 (lenovo duet 3, acer chromebook 513), what the reference driver reported
// [a618 spec 1]: each file's buffers from 4 GB to 8 GB in its own table, the kernel's in the TTBR1
// half as on the a690, with UCHE_TRAP_BASE at its top [a618 spec appendix A]
static const struct pd_msm_info a618_info = {
    .name = "adreno 618",
    .model = "Qualcomm Adreno 618",
    .gpu_id = 618,
    .chip_id = 0x06010800ull,
    .gmem_size = 0x80000,
    .gmem_base = 0x100000,
    .max_freq = 825000000,
    .core_clk = NULL,               // the gmu sets the gpu clock through its dcvs registers
    .va_start = 0x100000000ull,
    .va_end = 0x200000000ull,
    .kva_start = 0x0001000000000000ull,
    .kva_end = 0x0001fffffffff000ull,
    .dma_max = ~0ull,
    .uche_trap_base = 0x0001fffffffff000ull,
    .highest_bank_bit = 14,
    .ubwc_swizzle = 6,
    .macrotile_mode = 0,
    .funcs = &pd_msm_a6xx_funcs,
    .gen = &a6xx_chip_a618,
};

// by the gpu node's first compatible, qcom,adreno-<core><major><minor>.<patch>
const struct of_device_id pd_msm_match[] = {
	{ .compatible = "qcom,adreno-306.0", .data = &a306_info },
    { .compatible = "qcom,adreno-690.0", .data = &a690_info },
    { .compatible = "qcom,adreno-618.0", .data = &a618_info },
	{ }
};
