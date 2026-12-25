// the a7xx generation (adreno x1-85 on x1e80100): gmu boot, gx power, cp start, zap, submits, fences
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/interrupt.h>

#include "pd_fbsd_os.h"

#include "pd_msm_a7xx.h"

#define GMU_FIRMWARE    "qcom/gen70500_gmu.bin"
#define SQE_FIRMWARE    "qcom/gen70500_sqe.fw"
// the 83ED's zap-shader firmware-name (spec 2): the board whose bin the gmu tables are for
#define ZAP_83ED        "qcom/x1e80100/LENOVO/83ED/qcdxkmsuc8380.mbn"

#define RING_BYTES      (32 * 1024)     // spec 7.2
#define RING_DWORDS     (RING_BYTES / 4)
#define RB_CNTL_32K     0x0000020c
// the memptrs words of spec 7.8
#define MEMPTRS_FENCE   0x4
#define MEMPTRS_BV_RPTR 0x8
#define MEMPTRS_BV_FENCE 0xc
#define MEMPTRS_TTBR    0x810
#define SHADOW_BYTES    0x1000          // spec 7.2
#define REGLIST_BYTES   0x2000
#define CP_IDLE_US      1000000
#define FENCE_US        2000            // up to 220 us while gx powers up (spec 5.9)

// adreno_pm4.xml
#define CP_WAIT_TIMESTAMP               0x14
#define CP_THREAD_CONTROL               0x17
#define CP_RESET_CONTEXT_STATE          0x1f
#define CP_WAIT_REG_MEM                 0x3c
#define CP_MEM_WRITE                    0x3d
#define CP_INDIRECT_BUFFER              0x3f
#define CP_EVENT_WRITE7                 0x46
#define CP_ME_INIT                      0x48
#define CP_SMMU_TABLE_UPDATE            0x53
#define CP_SET_MARKER                   0x65
#define CP_SET_SECURE_MODE              0x66
#define THREAD_BR                       1
#define THREAD_BV                       2
#define THREAD_BOTH                     3
#define THREAD_CONCURRENT_BIN_DISABLE   (1u << 27)
#define THREAD_SYNC                     (1u << 31)
#define EV_CCU_INVALIDATE_DEPTH         0x18
#define EV_CCU_INVALIDATE_COLOR         0x19
#define EV_LRZ_CACHE_FLUSH              0x26
#define EV_CACHE_CLEAN                  0x31
#define EV_WRITE_ENABLED                (1u << 27)
#define EV_IRQ                          (1u << 31)
#define CX_BUSY_GPU                     (1u << 23)      // GPUBUSYIGNAHB
#define INT0_CACHE_FLUSH_TS             (1u << 20)      // spec 7.7

// spec 7.8's submit words without the page table switch, and the switch block
#define SUBMIT_DWORDS                   37
#define SWITCH_DWORDS                   39

static void
a7xx_release(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    void __iomem *maps[] = { st->gmu, st->rscc, st->pdc, st->cx_mem };

    for (int i = 0; i < nitems(maps); i++)
        if (maps[i] != NULL)
            iounmap(maps[i]);
    for (int i = 0; i < A7XX_NCLKS; i++)
        if (!IS_ERR_OR_NULL(st->clks[i]))
            clk_put(st->clks[i]);
    kfree(st);
    mdev->gpu.gen = NULL;
}

// probe: the generation's state, the gmu node and the zap carve-out. the gpu is still off
static int
a7xx_init(struct pd_msm_dev *mdev)
{
    struct device_node *zap, *mem;
    struct a7xx_state *st;
    struct resource res;
    int error;

    st = kzalloc(sizeof(*st), GFP_KERNEL);
    if (st == NULL)
        return (-ENOMEM);
    mdev->gpu.gen = st;
    mutex_init(&st->oob_lock);
    mutex_init(&st->ahb_fence_lock);
    if ((error = a7xx_gmu_find(mdev, st)) != 0) {
        a7xx_release(mdev);
        return (error);
    }
    zap = of_get_child_by_name(mdev->pdev->dev.of_node, "zap-shader");
    mem = zap != NULL ? of_parse_phandle(zap, "memory-region", 0) : NULL;
    if (mem != NULL && of_address_to_resource(mem, 0, &res) == 0) {
        st->zap_phys = res.start;
        st->zap_size = resource_size(&res);
    }
    printf("pd msm: a7xx: gmu node found, zap 0x%llx +0x%x, the gmu starts on first open\n",
        (unsigned long long)st->zap_phys, st->zap_size);
    return (0);
}

// the speed bin fuse is not read (spec 2), so only the 83ED gets its tables
static bool
a7xx_bin_known(struct pd_msm_dev *mdev)
{
    struct device_node *zap = of_get_child_by_name(mdev->pdev->dev.of_node, "zap-shader");

    return (zap != NULL && of_property_match_string(zap, "firmware-name", ZAP_83ED) >= 0);
}

// with the oob held the gmu has gx on: the two checks of spec 11 before any gx read
static int
a7xx_gx_check(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    u8 __iomem *cc = pd_msm_gpucc_x1e_window(1);
    u32 status = 0, gdsc = 0;

    for (int t = 0; t <= 10000; t += 10) {
        status = gmu_read(st, A7XX_GMU_SPTPRAC_PWR_CLK_STATUS);
        gdsc = cc != NULL ? readl(cc + X1E_GPUCC_GX_GDSCR) : 0;
        if ((status & 3) == 0 && (gdsc & X1E_GDSC_PWR_ON) != 0)
            break;
        udelay(10);
    }
    if ((status & 3) != 0 || (gdsc & X1E_GDSC_PWR_ON) == 0) {
        printf("pd msm: a7xx: gx did not come up: gx status 0x%08x, gx gdsc 0x%08x\n", status, gdsc);
        return (-EIO);
    }
    printf("pd msm: a7xx: gx up: gx status 0x%08x, gx gdsc 0x%08x, rbbm_status 0x%08x\n", status,
        gdsc, gpu_read(mdev, A7XX_RBBM_STATUS));
    return (0);
}

static void
gpu_write64(struct pd_msm_dev *mdev, u32 word, u64 v)
{
    gpu_write(mdev, word, (u32)v);
    gpu_write(mdev, word + 1, (u32)(v >> 32));
}

// a pd_msm_dma_alloc view is Device memory: aligned 32-bit stores only. the bytes from filesz
// to memsz, and a short tail, are zero
static void
dev_mem_fill(volatile u32 *d, const u8 *src, size_t filesz, size_t memsz)
{
    for (size_t i = 0; i < memsz; i += 4) {
        u32 w = 0;

        if (i < filesz)
            memcpy(&w, src + i, min_t(size_t, 4, filesz - i));
        d[i / 4] = w;
    }
}

static volatile u32 *
bo_words(struct pd_msm_bo *bo)
{
    return ((volatile u32 *)bo->cpu);
}

static u32
odd_parity(u32 v)
{
    v ^= v >> 16;
    v ^= v >> 8;
    v ^= v >> 4;
    return ((0x9669 >> (v & 0xf)) & 1);
}

static u32
pkt7(u32 opcode, u32 count)
{
    return (0x70000000 | count | odd_parity(count) << 15 | (opcode & 0x7f) << 16 |
        odd_parity(opcode) << 23);
}

static u32
ring_rptr(struct a7xx_state *st)
{
    return (bo_words(st->shadow)[0]);
}

static void
ring_emit(struct pd_msm_gpu *g, u32 w)
{
    bo_words(g->ring)[g->wptr] = w;
    g->wptr = (g->wptr + 1) % RING_DWORDS;
}

// spec 5.9: write again while bits 1:0 of the fence status are not 0. the status register is
// global, so the submit and the interrupt take ahb_fence_lock around each write and its status read
static int
gx_write_fenced(struct pd_msm_dev *mdev, u32 word, u32 v)
{
    struct a7xx_state *st = mdev->gpu.gen;
    u32 fs;

    mutex_lock(&st->ahb_fence_lock);
    for (u32 t = 0;; t += 10) {
        gpu_write(mdev, word, v);
        if (((fs = gmu_read(st, A7XX_GMU_AHB_FENCE_STATUS)) & 3) == 0) {
            mutex_unlock(&st->ahb_fence_lock);
            return (0);
        }
        if (t >= FENCE_US)
            break;
        udelay(10);
    }
    mutex_unlock(&st->ahb_fence_lock);
    printf("pd msm: a7xx: gpu word 0x%05x = 0x%08x: ahb fence status 0x%08x\n", word, v, fs);
    return (-ETIMEDOUT);
}

static int
ring_kick(struct pd_msm_dev *mdev)
{
    wmb();
    return (gx_write_fenced(mdev, A7XX_CP_RB_WPTR, mdev->gpu.wptr));
}

// the registers spec 7.3 and 10.1 read, and the smmu banks
static void
cp_dump(struct pd_msm_dev *mdev, const char *why)
{
    struct a7xx_state *st = mdev->gpu.gen;
    struct pd_msm_gpu *g = &mdev->gpu;

    printf("pd msm: a7xx: %s: rptr %u (reg %u) wptr %u, rbbm_status 0x%08x status3 0x%08x "
        "int0 0x%08x\n", why, ring_rptr(st), gpu_read(mdev, A7XX_CP_RB_RPTR), g->wptr,
        gpu_read(mdev, A7XX_RBBM_STATUS), gpu_read(mdev, A7XX_RBBM_STATUS3),
        gpu_read(mdev, A7XX_RBBM_INT_0_STATUS));
    printf("pd msm: a7xx: %s: hw_fault 0x%08x cp_int 0x%08x protect 0x%08x, cx busy 0x%08x, "
        "fence status 0x%08x\n", why, gpu_read(mdev, A7XX_CP_HW_FAULT),
        gpu_read(mdev, A7XX_CP_INTERRUPT_STATUS), gpu_read(mdev, A7XX_CP_PROTECT_STATUS),
        gmu_read(st, A7XX_GPU_GMU_AO_GPU_CX_BUSY_STATUS), gmu_read(st, A7XX_GMU_AHB_FENCE_STATUS));
    if (g->iommu->dump_fault != NULL)
        g->iommu->dump_fault(g->iommu_priv);
}

// spec 7.3: the read pointer reaches the write pointer, then the gpu busy bit clears
static int
ring_idle(struct pd_msm_dev *mdev, const char *step)
{
    struct a7xx_state *st = mdev->gpu.gen;
    struct pd_msm_gpu *g = &mdev->gpu;
    u32 t;

    for (t = 0; ring_rptr(st) != g->wptr ||
        (gmu_read(st, A7XX_GPU_GMU_AO_GPU_CX_BUSY_STATUS) & CX_BUSY_GPU) != 0; t += 10) {
        if (t >= CP_IDLE_US) {
            cp_dump(mdev, step);
            return (-ETIMEDOUT);
        }
        udelay(10);
    }
    printf("pd msm: a7xx: %s: idle after ~%u us, rptr %u wptr %u, fence status 0x%08x, cx busy "
        "0x%08x, rbbm_status 0x%08x int0 0x%08x\n", step, t, ring_rptr(st), g->wptr,
        gmu_read(st, A7XX_GMU_AHB_FENCE_STATUS), gmu_read(st, A7XX_GPU_GMU_AO_GPU_CX_BUSY_STATUS),
        gpu_read(mdev, A7XX_RBBM_STATUS), gpu_read(mdev, A7XX_RBBM_INT_0_STATUS));
    return (0);
}

#ifdef PD_MSM_HOST_TEST
// the linux host tests stand in for secure firmware
void pd_msm_test_smc(const u64 in[7], u64 out[4], u64 *out6);
#endif

// one arm smccc call, x0-x6 in, x0-x3 and x6 out
static void
a7xx_smc(const u64 in[7], u64 out[4], u64 *out6)
{
#ifdef PD_MSM_HOST_TEST
    pd_msm_test_smc(in, out, out6);
#else
    register u64 x0 __asm__("x0") = in[0];
    register u64 x1 __asm__("x1") = in[1];
    register u64 x2 __asm__("x2") = in[2];
    register u64 x3 __asm__("x3") = in[3];
    register u64 x4 __asm__("x4") = in[4];
    register u64 x5 __asm__("x5") = in[5];
    register u64 x6 __asm__("x6") = in[6];

    __asm__ volatile("smc #0" : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5),
        "+r"(x6) : : "x7", "x8", "x9", "x10", "x11", "x12", "x13", "x14", "x15", "x16",
        "x17", "memory");
    out[0] = x0;
    out[1] = x1;
    out[2] = x2;
    out[3] = x3;
    if (out6 != NULL)
        *out6 = x6;
#endif
}

// spec 8.3: at every start. a call that is not available is skipped
static int
a7xx_sip_c1b(void)
{
    u64 in[7] = { 0x42000601, 0x1, 0x02000c1b }, out[4], out6;

    a7xx_smc(in, out, &out6);
    if (out[0] != 0 || out[1] != 1) {
        printf("pd msm: a7xx: sip 0x42000c1b unavailable (x0 %lld x1 %lld), skipped\n",
            (long long)out[0], (long long)out[1]);
        return (0);
    }
    u64 call[7] = { 0x42000c1b, 0x4, 0xffff0000, 0xffffffff, 0xffffffff, 0xffffffff };

    a7xx_smc(call, out, &out6);
    printf("pd msm: a7xx: sip 0x42000c1b returned %lld\n", (long long)out[0]);
    return (out[0] == 0 ? 0 : -EIO);
}

struct a7xx_reg { u32 word, v; };

// spec 7.6's hardware clock gating table, in its order
static const struct a7xx_reg sHwcg[] = {
    { A7XX_RBBM_CLOCK_CNTL_SP0, 0x02222222 },       { A7XX_RBBM_CLOCK_CNTL2_SP0, 0x22022222 },
    { A7XX_RBBM_CLOCK_HYST_SP0, 0x003cf3cf },       { A7XX_RBBM_CLOCK_DELAY_SP0, 0x00000080 },
    { A7XX_RBBM_CLOCK_CNTL_TP0, 0x22222220 },       { A7XX_RBBM_CLOCK_CNTL2_TP0, 0x22222222 },
    { A7XX_RBBM_CLOCK_CNTL3_TP0, 0x22222222 },      { A7XX_RBBM_CLOCK_CNTL4_TP0, 0x00222222 },
    { A7XX_RBBM_CLOCK_HYST_TP0, 0x77777777 },       { A7XX_RBBM_CLOCK_HYST2_TP0, 0x77777777 },
    { A7XX_RBBM_CLOCK_HYST3_TP0, 0x77777777 },      { A7XX_RBBM_CLOCK_HYST4_TP0, 0x00077777 },
    { A7XX_RBBM_CLOCK_DELAY_TP0, 0x11111111 },      { A7XX_RBBM_CLOCK_DELAY2_TP0, 0x11111111 },
    { A7XX_RBBM_CLOCK_DELAY3_TP0, 0x11111111 },     { A7XX_RBBM_CLOCK_DELAY4_TP0, 0x00011111 },
    { A7XX_RBBM_CLOCK_CNTL_UCHE, 0x22222222 },      { A7XX_RBBM_CLOCK_CNTL2_UCHE, 0x00222222 },
    { A7XX_RBBM_CLOCK_HYST_UCHE, 0x00000444 },      { A7XX_RBBM_CLOCK_DELAY_UCHE, 0x00000222 },
    { A7XX_RBBM_CLOCK_CNTL_RB0, 0x22222222 },       { A7XX_RBBM_CLOCK_CNTL2_RB0, 0x01002222 },
    { A7XX_RBBM_CLOCK_CNTL_CCU0, 0x00002220 },      { A7XX_RBBM_CLOCK_HYST_RB_CCU0, 0x44000f00 },
    { A7XX_RBBM_CLOCK_CNTL_RAC, 0x25222022 },       { A7XX_RBBM_CLOCK_CNTL2_RAC, 0x00555555 },
    { A7XX_RBBM_CLOCK_DELAY_RAC, 0x00000011 },      { A7XX_RBBM_CLOCK_HYST_RAC, 0x00440044 },
    { A7XX_RBBM_CLOCK_CNTL_TSE_RAS_RBBM, 0x04222222 },
    { A7XX_RBBM_CLOCK_MODE2_GRAS, 0x00000222 },
    { A7XX_RBBM_CLOCK_MODE_BV_GRAS, 0x00222222 },   { A7XX_RBBM_CLOCK_MODE_GPC, 0x02222223 },
    { A7XX_RBBM_CLOCK_MODE_VFD, 0x00222222 },       { A7XX_RBBM_CLOCK_MODE_BV_GPC, 0x00222222 },
    { A7XX_RBBM_CLOCK_MODE_BV_VFD, 0x00002222 },
    { A7XX_RBBM_CLOCK_HYST_TSE_RAS_RBBM, 0 },       { A7XX_RBBM_CLOCK_HYST_GPC, 0x04104004 },
    { A7XX_RBBM_CLOCK_HYST_VFD, 0 },                { A7XX_RBBM_CLOCK_DELAY_TSE_RAS_RBBM, 0 },
    { A7XX_RBBM_CLOCK_DELAY_GPC, 0x00000200 },      { A7XX_RBBM_CLOCK_DELAY_VFD, 0 },
    { A7XX_RBBM_CLOCK_MODE_HLSQ, 0x00002222 },      { A7XX_RBBM_CLOCK_DELAY_HLSQ, 0 },
    { A7XX_RBBM_CLOCK_HYST_HLSQ, 0 },               { A7XX_RBBM_CLOCK_MODE_BV_LRZ, 0x55555552 },
    { A7XX_RBBM_CLOCK_HYST2_VFD, 0 },               { A7XX_RBBM_CLOCK_MODE_CP, 0x00000222 },
};

static const u32 sProtect[32] = {
    0x13fc0000, 0x0160050b, 0x8000050e, 0x80000510, 0x80000534, 0x027405fb, 0x87a40699, 0x802008a0,
    0x809008ab, 0x800408de, 0x052c08e7, 0x81340900, 0x82c8098d, 0x86f80a41, 0x80040df0, 0x80000e01,
    0x80200e07, 0x830c3c00, 0x7ffc3cc4, 0x873c8630, 0x80008e00, 0x80008e08, 0x807c8e50, 0x8a008e80,
    0x876c9624, 0x80009e40, 0x80349e64, 0x861c9e78, 0x873ca630, 0x8000ae02, 0x803cae50, 0x800cae66,
};

// past index 31, no xml name. 0x87d and 0x87e are not written
static const struct a7xx_reg sProtectMore[] = {
    { 0x870, 0x800cae6f }, { 0x871, 0x800cb604 }, { 0x872, 0xbffcec00 }, { 0x873, 0x7ffcfc00 },
    { 0x874, 0x814d8400 }, { 0x875, 0x00118454 }, { 0x876, 0xfffd8459 }, { 0x877, 0xfffda459 },
    { 0x878, 0xfffdc459 }, { 0x879, 0x910df400 }, { 0x87a, 0x01edf844 }, { 0x87b, 0x8001f860 },
    { 0x87c, 0x80a9f878 }, { 0x87f, 0x8001f8c0 },
};

static const u32 sBicubic[5] = { 0, 0x3fe05ff4, 0x3fa0ebee, 0x3f5193ed, 0x3f0243f0 };

// spec 7.6 values that the power-up register list also holds (spec 7.3.1)
#define PERFCTR_CNTL_V          0x00000001
#define TPL1_NC_MODE_V          0x00000010
#define SP_NC_MODE_V            0x00000420
#define PROTECT_CNTL_V          0x0000000b
#define UCHE_TRAP_BASE_V        0x0001fffffffff000ull   // also UCHE_WRITE_THRU_BASE
#define UCHE_GMEM_MIN_V         0x01000000ull
#define UCHE_GMEM_MAX_V         0x012fffffull           // reads back with bits 11:0 clear
#define UCHE_CACHE_WAYS_V       0x00800000
#define RB_NC_MODE_V            0x00000c10
#define RB_CMP_DBG_ECO_V        0x00004800
#define UCHE_GBIF_GX_V          0x010240e0
#define UCHE_CLIENT_PF_V        0x00000081
#define APERTURE_PIPE_BR        0x1000                  // CP_APERTURE_CNTL_HOST PIPE 1
#define APERTURE_PIPE_BV        0x2000

static void
reglist_pair(volatile u32 *w, u32 *n, u32 word, u32 v)
{
    w[(*n)++] = word;
    w[(*n)++] = v;
}

static void
reglist_pair64(volatile u32 *w, u32 *n, u32 word, u64 v)
{
    reglist_pair(w, n, word, (u32)v);
    reglist_pair(w, n, word + 1, (u32)(v >> 32));
}

// spec 7.3.1: the registers the cp writes again when gx powers up, with their read-back values.
// the buffer is Device memory, so every word is an aligned 32-bit store
static void
reglist_fill(struct a7xx_state *st)
{
    volatile u32 *w = bo_words(st->reglist);
    u32 n = 4, a, b, j = 0;

    for (int i = 0; i < REGLIST_BYTES / 4; i++)
        w[i] = 0;
    w[2] = 1;
    for (int i = 0; i < nitems(sBicubic); i++)
        reglist_pair(w, &n, A7XX_TPL1_BICUBIC_WEIGHTS_TABLE + i, sBicubic[i]);
    reglist_pair(w, &n, A7XX_RBBM_PERFCTR_CNTL, PERFCTR_CNTL_V);
    reglist_pair(w, &n, A7XX_TPL1_NC_MODE_CNTL, TPL1_NC_MODE_V);
    reglist_pair(w, &n, A7XX_SP_NC_MODE_CNTL, SP_NC_MODE_V);
    reglist_pair(w, &n, A7XX_CP_DBG_ECO_CNTL, 0);
    reglist_pair(w, &n, A7XX_CP_PROTECT_CNTL, PROTECT_CNTL_V);
    for (int i = 0; i < nitems(sProtect); i++)
        reglist_pair(w, &n, A7XX_CP_PROTECT + i, sProtect[i]);
    // 0x870 to 0x87f, the words that are not written read 0
    for (u32 word = 0x870; word <= 0x87f; word++) {
        u32 v = 0;

        if (j < nitems(sProtectMore) && sProtectMore[j].word == word)
            v = sProtectMore[j++].v;
        reglist_pair(w, &n, word, v);
    }
    a = (n - 4) / 2;
    reglist_pair64(w, &n, A7XX_UCHE_TRAP_BASE, UCHE_TRAP_BASE_V);
    reglist_pair64(w, &n, A7XX_UCHE_WRITE_THRU_BASE, UCHE_TRAP_BASE_V);
    reglist_pair64(w, &n, A7XX_UCHE_GMEM_RANGE_MIN, UCHE_GMEM_MIN_V & ~0xfffull);
    reglist_pair64(w, &n, A7XX_UCHE_GMEM_RANGE_MAX, UCHE_GMEM_MAX_V & ~0xfffull);
    reglist_pair(w, &n, A7XX_UCHE_CACHE_WAYS, UCHE_CACHE_WAYS_V);
    reglist_pair(w, &n, A7XX_UCHE_MODE_CNTL, 0);
    reglist_pair(w, &n, A7XX_RB_NC_MODE_CNTL, RB_NC_MODE_V);
    reglist_pair(w, &n, A7XX_RB_CMP_DBG_ECO_CNTL, RB_CMP_DBG_ECO_V);
    reglist_pair(w, &n, A7XX_RB_CONTEXT_SWITCH_GMEM_SAVE_RESTORE_ENABLE, 1);
    reglist_pair(w, &n, A7XX_UCHE_GBIF_GX_CONFIG, UCHE_GBIF_GX_V);
    reglist_pair(w, &n, A7XX_UCHE_CLIENT_PF, UCHE_CLIENT_PF_V);
    reglist_pair(w, &n, A7XX_TPL1_DBG_ECO_CNTL1, 0);
    b = (n - 4) / 2 - a;
    // GRAS_NC_MODE_CNTL once per pipe, as hw_init writes it
    w[n++] = APERTURE_PIPE_BR;
    w[n++] = A7XX_GRAS_NC_MODE_CNTL;
    w[n++] = 0;
    w[n++] = APERTURE_PIPE_BV;
    w[n++] = A7XX_GRAS_NC_MODE_CNTL;
    w[n++] = 0;
    w[3] = 2 << 16 | b << 8 | a;
}

// spec 7.6 in order, under the oob, then the cp registers of spec 7.8
static int
a7xx_hw_init(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    struct pd_msm_gpu *g = &mdev->gpu;
    u32 clock, sel0, eco;
    int error;

    gpu_write(mdev, A7XX_GBIF_HALT, 0);
    gpu_write(mdev, A7XX_RBBM_GBIF_HALT, 0);
    gpu_write(mdev, A7XX_RBBM_SECVID_TSB_CNTL, 0);
    gpu_write64(mdev, A7XX_RBBM_SECVID_TSB_TRUSTED_BASE, 0);
    gpu_write(mdev, A7XX_RBBM_SECVID_TSB_TRUSTED_SIZE, 0);
    gmu_write(st, A7XX_GPU_GMU_AO_GMU_CGC_MODE_CNTL, 0x00020202);
    gmu_write(st, A7XX_GPU_GMU_AO_GMU_CGC_DELAY_CNTL, 0x00010111);
    gmu_write(st, A7XX_GPU_GMU_AO_GMU_CGC_HYST_CNTL, 0x00005555);
    clock = gpu_read(mdev, A7XX_RBBM_CLOCK_CNTL);
    for (int i = 0; i < nitems(sHwcg); i++)
        gpu_write(mdev, sHwcg[i].word, sHwcg[i].v);
    gpu_write(mdev, A7XX_RBBM_CLOCK_CNTL, 0x8aa8aa82);
    gpu_write(mdev, A7XX_RBBM_ISDB_CNT, 0x00000182);
    gpu_write(mdev, A7XX_RBBM_RAC_THRESHOLD_CNT, 0);
    gpu_write(mdev, A7XX_RBBM_SP_HYST_CNT, 0);
    gpu_write(mdev, A7XX_RBBM_CLOCK_CNTL_GMU_GX, 0x00000222);
    gpu_write(mdev, A7XX_RBBM_CLOCK_DELAY_GMU_GX, 0x00000111);
    gpu_write(mdev, A7XX_RBBM_CLOCK_HYST_GMU_GX, 0x00000555);
    gpu_write(mdev, A7XX_RBBM_CLOCK_CNTL, 0x8aa8aa82);
    gpu_write(mdev, A7XX_RBBM_GBIF_CLIENT_QOS_CNTL, 0x02120212);
    gpu_write(mdev, A7XX_UCHE_GBIF_GX_CONFIG, UCHE_GBIF_GX_V);
    gpu_write(mdev, A7XX_RBBM_PERFCTR_GPU_BUSY_MASKED, 0xffffffff);
    gpu_write64(mdev, A7XX_UCHE_TRAP_BASE, UCHE_TRAP_BASE_V);
    gpu_write64(mdev, A7XX_UCHE_WRITE_THRU_BASE, UCHE_TRAP_BASE_V);
    gpu_write64(mdev, A7XX_UCHE_GMEM_RANGE_MIN, UCHE_GMEM_MIN_V);
    gpu_write64(mdev, A7XX_UCHE_GMEM_RANGE_MAX, UCHE_GMEM_MAX_V);
    gpu_write(mdev, A7XX_UCHE_CACHE_WAYS, UCHE_CACHE_WAYS_V);
    gpu_write(mdev, A7XX_CP_AHB_CNTL, 1);
    gpu_write(mdev, A7XX_RBBM_PERFCTR_CNTL, PERFCTR_CNTL_V);
    gmu_write(st, A7XX_GMU_CX_GMU_POWER_COUNTER_SELECT_1, 4);
    gpu_write(mdev, A7XX_CP_PERFCTR_CP_SEL, 0);
    gpu_write(mdev, A7XX_RB_NC_MODE_CNTL, RB_NC_MODE_V);
    gpu_write(mdev, A7XX_TPL1_NC_MODE_CNTL, TPL1_NC_MODE_V);
    gpu_write(mdev, A7XX_SP_NC_MODE_CNTL, SP_NC_MODE_V);
    // GRAS_NC_MODE_CNTL once per pipe, through the aperture
    gpu_write(mdev, A7XX_CP_APERTURE_CNTL_HOST, APERTURE_PIPE_BR);
    gpu_write(mdev, A7XX_GRAS_NC_MODE_CNTL, 0);
    gpu_write(mdev, A7XX_CP_APERTURE_CNTL_HOST, APERTURE_PIPE_BV);
    gpu_write(mdev, A7XX_GRAS_NC_MODE_CNTL, 0);
    gpu_write(mdev, A7XX_CP_APERTURE_CNTL_HOST, 0);
    gpu_write(mdev, A7XX_UCHE_MODE_CNTL, 0);
    gpu_write(mdev, A7XX_RBBM_NC_MODE_CNTL, 1);
    gpu_write(mdev, A7XX_RBBM_INTERFACE_HANG_INT_CNTL, 0x40cfffff);
    gpu_write(mdev, A7XX_UCHE_CLIENT_PF, UCHE_CLIENT_PF_V);
    for (int i = 0; i < nitems(sBicubic); i++)
        gpu_write(mdev, A7XX_TPL1_BICUBIC_WEIGHTS_TABLE + i, sBicubic[i]);
    gmu_write(st, A7XX_GPU_GMU_AO_GPU_CX_BUSY_MASK, 0xff000000);
    sel0 = gmu_read(st, A7XX_GMU_CX_GMU_POWER_COUNTER_SELECT_0);
    gmu_write(st, A7XX_GMU_CX_GMU_POWER_COUNTER_SELECT_0, 0x20);
    gmu_write(st, A7XX_GMU_CX_GMU_POWER_COUNTER_ENABLE, 1);
    gpu_write(mdev, A7XX_CP_PROTECT_CNTL, PROTECT_CNTL_V);
    for (int i = 0; i < nitems(sProtect); i++)
        gpu_write(mdev, A7XX_CP_PROTECT + i, sProtect[i]);
    for (int i = 0; i < nitems(sProtectMore); i++)
        gpu_write(mdev, sProtectMore[i].word, sProtectMore[i].v);
    gpu_write(mdev, A7XX_UCHE_CMDQ_CONFIG, 0x0006690e);
    gpu_write(mdev, A7XX_CP_APRIV_CNTL, 0x6f);
    gpu_write(mdev, A7XX_CP_BV_APRIV_CNTL, 0xf);
    gpu_write(mdev, A7XX_CP_LPAC_APRIV_CNTL, 0xf);
    eco = gpu_read(mdev, A7XX_RB_CMP_DBG_ECO_CNTL);
    gpu_write(mdev, A7XX_RB_CMP_DBG_ECO_CNTL, RB_CMP_DBG_ECO_V);
    gpu_write(mdev, A7XX_RBBM_INT_0_MASK, 0x33d283c2);
    printf("pd msm: a7xx: gpu registers set: clock_cntl was 0x%08x, power select 0 0x%08x, "
        "rb_cmp_dbg_eco 0x%08x, rbbm_status 0x%08x\n", clock, sel0, eco,
        gpu_read(mdev, A7XX_RBBM_STATUS));
    if ((error = a7xx_sip_c1b()) != 0)
        return (error);

    // the ring, its read pointer and the bv read pointer start at 0 (spec 7.8). the fences hold
    // the last seqno, so completed() is right before the first submit
    for (int i = 0; i < RING_DWORDS; i++)
        bo_words(g->ring)[i] = 0;
    bo_words(st->shadow)[0] = 0;
    bo_words(g->memptrs)[MEMPTRS_BV_RPTR / 4] = 0;
    bo_words(g->memptrs)[MEMPTRS_FENCE / 4] = g->seqno;
    bo_words(g->memptrs)[MEMPTRS_BV_FENCE / 4] = g->seqno;
    g->wptr = 0;
    wmb();
    gpu_write64(mdev, A7XX_CP_SQE_INSTR_BASE, st->sqe->iova);
    gpu_write64(mdev, A7XX_CP_RB_BASE, g->ring->iova);
    gpu_write(mdev, A7XX_CP_RB_CNTL, RB_CNTL_32K);
    gpu_write64(mdev, A7XX_CP_RB_RPTR_ADDR, st->shadow->iova);
    gpu_write64(mdev, A7XX_CP_BV_RB_RPTR_ADDR, g->memptrs->iova + MEMPTRS_BV_RPTR);
    gpu_write(mdev, A7XX_CP_SQE_CNTL, 1);
    return (0);
}

// spec 7.8's ring start up to CP_RB_WPTR = 0xa
static int
a7xx_cp_start(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    struct pd_msm_gpu *g = &mdev->gpu;
    u64 me = st->reglist->iova;
    const u32 me_init[7] = { 0x0000014b, 0x00000003, 0x20000000, 0x00000002, (u32)me,
        (u32)(me >> 32), 0x80000000 };
    int error;

    ring_emit(g, pkt7(CP_THREAD_CONTROL, 1));
    ring_emit(g, THREAD_CONCURRENT_BIN_DISABLE);
    ring_emit(g, pkt7(CP_ME_INIT, nitems(me_init)));
    for (int i = 0; i < nitems(me_init); i++)
        ring_emit(g, me_init[i]);
    if ((error = ring_kick(mdev)) != 0) {
        cp_dump(mdev, "me_init");
        return (error);
    }
    return (ring_idle(mdev, "me_init"));
}

#define SCM_PAS_INIT_IMAGE      0x42000201      // spec 8.2
#define SCM_PAS_MEM_SETUP       0x42000202
#define SCM_PAS_AUTH_AND_RESET  0x42000205
#define PAS_ID_GPU              0xd
#define ZAP_ALIGN               0x1000
#define MDT_TYPE_MASK           (7u << 24)      // OpenBSD qcpas.c: segment kind in p_flags
#define MDT_TYPE_HASH           (2u << 24)
#define ELF_PT_LOAD             1

struct zap_ehdr {
    u8 ident[16];
    u16 type, machine;
    u32 version, entry, phoff, shoff, flags;
    u16 ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};
struct zap_phdr {
    u32 type, offset, vaddr, paddr, filesz, memsz, flags, align;
};

// spec 8.2: x0 1 means interrupted, so resume with x0 1 and the x6 it returned
static s64
scm_call(u64 in[7], int *resumes)
{
    u64 out[4], out6;

    *resumes = 0;
    a7xx_smc(in, out, &out6);
    while (out[0] == 1 && *resumes < 1000) {
        in[0] = 1;
        in[6] = out6;
        a7xx_smc(in, out, &out6);
        (*resumes)++;
    }
    return ((s64)out[0]);
}

// the metadata is normal memory: cleaned so the secure world reads it
static void
dcache_clean(const void *va, size_t size)
{
#ifndef PD_MSM_HOST_TEST
    uintptr_t p = (uintptr_t)va & ~63ul, end = (uintptr_t)va + size;

    for (; p < end; p += 64)
        __asm__ volatile("dc cvac, %0" : : "r"(p) : "memory");
    __asm__ volatile("dsb sy" : : : "memory");
#endif
}

// program header i, copied out of the file: its bytes have no alignment
static struct zap_phdr
zap_ph(const u8 *fw, const struct zap_ehdr *eh, int i)
{
    struct zap_phdr ph;

    memcpy(&ph, fw + eh->phoff + (size_t)i * sizeof(ph), sizeof(ph));
    return (ph);
}

static bool
zap_loads(const struct zap_phdr *ph)
{
    return ((ph->flags & MDT_TYPE_MASK) != MDT_TYPE_HASH && ph->type == ELF_PT_LOAD &&
        ph->memsz != 0);
}

// spec 8.2 with OpenBSD qcpas.c's layout: metadata = segment 0 (elf and program headers) then the
// hash segment. load segments go into the carve-out at paddr - lowest paddr
static int
a7xx_zap(struct pd_msm_dev *mdev, const struct firmware *zap)
{
    struct a7xx_state *st = mdev->gpu.gen;
    const u8 *fw = zap->data;
    struct zap_ehdr eh;
    struct zap_phdr ph, ph0, phh;
    u64 minpa = ~0ull, maxpa = 0, md_phys, in[7];
    size_t md_size;
    u8 *md, *region;
    int hash = 0, n;
    s64 r;

    if (st->zap_phys == 0) {
        printf("pd msm: a7xx: zap: no carve-out (does the loader keep /reserved-memory?)\n");
        return (-ENODEV);
    }
    if (zap->size < sizeof(eh)) {
        printf("pd msm: a7xx: zap: not an elf32 image\n");
        return (-EINVAL);
    }
    memcpy(&eh, fw, sizeof(eh));
    if (memcmp(eh.ident, "\177ELF", 4) != 0 || eh.ident[4] != 1 || eh.phentsize != sizeof(ph) ||
        eh.phnum < 2 || eh.phoff + (size_t)eh.phnum * sizeof(ph) > zap->size) {
        printf("pd msm: a7xx: zap: not an elf32 image\n");
        return (-EINVAL);
    }
    for (int i = 0; i < eh.phnum; i++) {
        ph = zap_ph(fw, &eh, i);
        if ((u64)ph.offset + ph.filesz > zap->size) {
            printf("pd msm: a7xx: zap: segment %d runs past the end\n", i);
            return (-EINVAL);
        }
        if ((ph.flags & MDT_TYPE_MASK) == MDT_TYPE_HASH) {
            if (hash == 0 && i > 0)
                hash = i;
            continue;
        }
        if (!zap_loads(&ph))
            continue;
        if (ph.paddr < minpa)
            minpa = ph.paddr;
        if (round_up((u64)ph.paddr + ph.memsz, ZAP_ALIGN) > maxpa)
            maxpa = round_up((u64)ph.paddr + ph.memsz, ZAP_ALIGN);
    }
    if (hash == 0 || maxpa == 0 || maxpa - minpa > st->zap_size) {
        printf("pd msm: a7xx: zap: hash segment %d, extent 0x%llx, carve-out 0x%x\n", hash,
            (unsigned long long)(maxpa - minpa), st->zap_size);
        return (-EINVAL);
    }
    // the carve-out is Device memory: each segment starts on a word
    for (int i = 0; i < eh.phnum; i++) {
        ph = zap_ph(fw, &eh, i);
        if (zap_loads(&ph) && ((ph.paddr - minpa) & 3) != 0) {
            printf("pd msm: a7xx: zap: segment %d at 0x%x is not 4-byte aligned\n", i, ph.paddr);
            return (-EINVAL);
        }
    }

    ph0 = zap_ph(fw, &eh, 0);
    phh = zap_ph(fw, &eh, hash);
    md_size = round_up(ph0.filesz + phh.filesz, PAGE_SIZE);
    md = pdos_malloc_contig(md_size, PAGE_SIZE, pd_msm_dma_max, &md_phys);
    if (md == NULL)
        return (-ENOMEM);
    memcpy(md, fw + ph0.offset, ph0.filesz);
    memcpy(md + ph0.filesz, fw + phh.offset, phh.filesz);
    dcache_clean(md, ph0.filesz + phh.filesz);

    memset(in, 0, sizeof(in));
    in[0] = SCM_PAS_INIT_IMAGE; in[1] = 0x82; in[2] = PAS_ID_GPU; in[3] = md_phys;
    r = scm_call(in, &n);
    printf("pd msm: a7xx: zap: PAS_INIT_IMAGE metadata 0x%llx: %lld after %d resumes\n",
        (unsigned long long)md_phys, (long long)r, n);
    if (r != 0)
        goto out;

    memset(in, 0, sizeof(in));
    in[0] = SCM_PAS_MEM_SETUP; in[1] = 0x3; in[2] = PAS_ID_GPU; in[3] = st->zap_phys;
    in[4] = maxpa - minpa;
    r = scm_call(in, &n);
    printf("pd msm: a7xx: zap: PAS_MEM_SETUP 0x%llx +0x%llx: %lld\n",
        (unsigned long long)st->zap_phys, (unsigned long long)(maxpa - minpa), (long long)r);
    if (r != 0)
        goto out;

    region = pdos_map_phys(st->zap_phys, st->zap_size, 1);
    if (region == NULL) {
        r = -ENOMEM;
        goto out;
    }
    for (int i = 0; i < eh.phnum; i++) {
        ph = zap_ph(fw, &eh, i);
        if (zap_loads(&ph))
            dev_mem_fill((volatile u32 *)(region + (ph.paddr - minpa)), fw + ph.offset,
                ph.filesz, ph.memsz);
    }
    wmb();
    pdos_unmap_phys(region, st->zap_size);

    memset(in, 0, sizeof(in));
    in[0] = SCM_PAS_AUTH_AND_RESET; in[1] = 0x1; in[2] = PAS_ID_GPU;
    r = scm_call(in, &n);
    printf("pd msm: a7xx: zap: PAS_AUTH_AND_RESET: %lld after %d resumes\n", (long long)r, n);
out:
    pdos_free_contig(md, md_size);
    return (r == 0 ? 0 : -EIO);
}

// spec 7.8: CP_SET_SECURE_MODE 0 at every start, after the zap on the first one
static int
a7xx_secure_exit(struct pd_msm_dev *mdev)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    int error;

    ring_emit(g, pkt7(CP_SET_SECURE_MODE, 1));
    ring_emit(g, 0);
    if ((error = ring_kick(mdev)) != 0) {
        cp_dump(mdev, "secure mode");
        return (error);
    }
    return (ring_idle(mdev, "secure mode"));
}

// flags 0 or PD_MSM_BO_GPU_RO. on failure *bo is NULL again
static int
kernel_bo(struct pd_msm_dev *mdev, struct pd_msm_bo **bo, size_t size, u32 flags)
{
    struct pd_msm_bo *b;
    int error;

    if (*bo != NULL)
        return (0);
    b = pd_msm_bo_new(&mdev->drm, size, PD_MSM_BO_KERNEL | flags);
    if (IS_ERR(b))
        return (PTR_ERR(b));
    if ((error = pd_msm_bo_iova(mdev, b)) != 0) {
        drm_gem_object_put(&b->base);
        return (error);
    }
    *bo = b;
    return (0);
}

// spec 7.8's kernel buffers, in its order, and the sqe from file byte 4 (spec 7.1). the gpu only
// reads the ring and the sqe (spec 7.2, 7.8), and fetches the sqe as privileged code (spec 7.1)
static int
cp_buffers(struct pd_msm_dev *mdev, const struct firmware *sqe)
{
    struct a7xx_state *st = mdev->gpu.gen;
    struct pd_msm_gpu *g = &mdev->gpu;
    int error;

    if (sqe->size <= 4) {
        printf("pd msm: a7xx: %s: %zu bytes\n", SQE_FIRMWARE, sqe->size);
        return (-EINVAL);
    }
    if (st->sqe != NULL && st->sqe->base.size < sqe->size - 4) {
        drm_gem_object_put(&st->sqe->base);
        st->sqe = NULL;
    }
    if ((error = kernel_bo(mdev, &g->memptrs, PAGE_SIZE, 0)) != 0 ||
        (error = kernel_bo(mdev, &g->ring, RING_BYTES, PD_MSM_BO_GPU_RO)) != 0 ||
        (error = kernel_bo(mdev, &st->sqe, sqe->size - 4, PD_MSM_BO_GPU_RO)) != 0 ||
        (error = kernel_bo(mdev, &st->shadow, SHADOW_BYTES, 0)) != 0 ||
        (error = kernel_bo(mdev, &st->reglist, REGLIST_BYTES, 0)) != 0) {
        printf("pd msm: a7xx: cp buffers: %d\n", error);
        return (error);
    }
    dev_mem_fill(bo_words(st->sqe), sqe->data + 4, sqe->size - 4, sqe->size - 4);
    reglist_fill(st);
    wmb();
    printf("pd msm: a7xx: memptrs 0x%llx, ring 0x%llx, sqe 0x%llx +0x%zx, rptr shadow 0x%llx, "
        "reglist 0x%llx\n", (unsigned long long)g->memptrs->iova,
        (unsigned long long)g->ring->iova, (unsigned long long)st->sqe->iova, sqe->size - 4,
        (unsigned long long)st->shadow->iova, (unsigned long long)st->reglist->iova);
    return (0);
}

static int
firmware_get(struct pd_msm_dev *mdev, const char *name, const struct firmware **fw)
{
    int error = request_firmware(fw, name, &mdev->pdev->dev);

    if (error != 0) {
        printf("pd msm: a7xx: %s: %d\n", name, error);
        *fw = NULL;
    }
    return (error);
}


static u32
pkt4(u32 reg, u32 count)
{
    return (0x40000000 | count | odd_parity(count) << 7 | (reg & 0x3ffff) << 8 |
        odd_parity(reg) << 27);
}

static void
ring_emit64(struct pd_msm_gpu *g, u64 v)
{
    ring_emit(g, (u32)v);
    ring_emit(g, (u32)(v >> 32));
}

static void
ring_thread(struct pd_msm_gpu *g, u32 v)
{
    ring_emit(g, pkt7(CP_THREAD_CONTROL, 1));
    ring_emit(g, v);
}

static void
ring_event(struct pd_msm_gpu *g, u32 ev)
{
    ring_emit(g, pkt7(CP_EVENT_WRITE7, 1));
    ring_emit(g, ev);
}

// one dword stays free, so a full ring is not read as an empty one
static u32
ring_space(struct pd_msm_dev *mdev)
{
    return ((ring_rptr(mdev->gpu.gen) + RING_DWORDS - mdev->gpu.wptr - 1) % RING_DWORDS);
}

// spec 7.8: the 39 words a submit from a new context has after its first CP_THREAD_CONTROL. wait
// for the last submit, TTBR0 to vm's table (pd_msm_vm_empty: the empty one), the copy of it in
// the memptrs, then a cache clean
static void
switch_vm(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, u32 seqno)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    void *pt = vm == &pd_msm_vm_empty ? NULL : vm->pt;
    u64 ttbr = g->iommu->pt_ttbr(g->iommu_priv, pt);

    ring_emit(g, pkt7(CP_WAIT_TIMESTAMP, 4));
    ring_emit(g, 0);
    ring_emit64(g, g->memptrs->iova + MEMPTRS_FENCE);
    ring_emit(g, seqno - 1);
    ring_thread(g, THREAD_SYNC | THREAD_BOTH);
    ring_emit(g, pkt7(CP_RESET_CONTEXT_STATE, 1));
    ring_emit(g, 0x0000000f);
    ring_thread(g, THREAD_SYNC | THREAD_BOTH);
    ring_event(g, EV_LRZ_CACHE_FLUSH);
    ring_thread(g, THREAD_SYNC | THREAD_BR);
    ring_emit(g, pkt4(A7XX_RBBM_PERFCTR_SRAM_INIT_CMD, 1));
    ring_emit(g, 1);
    ring_emit(g, pkt7(CP_SMMU_TABLE_UPDATE, 4));
    ring_emit(g, (u32)ttbr);
    ring_emit(g, (u32)(ttbr >> 32) & 0xffff);   // ASID 0 in bits 31:16
    ring_emit(g, 0);                            // CONTEXTIDR
    ring_emit(g, 0);                            // CONTEXTBANK
    ring_emit(g, pkt7(CP_MEM_WRITE, 5));
    ring_emit64(g, g->memptrs->iova + MEMPTRS_TTBR);
    ring_emit64(g, ttbr);
    ring_emit(g, pt != NULL ? vm->id : 0);
    ring_thread(g, THREAD_SYNC | THREAD_BR);
    ring_event(g, EV_CACHE_CLEAN);
    // until RBBM_PERFCTR_SRAM_INIT_STATUS reads 1
    ring_emit(g, pkt7(CP_WAIT_REG_MEM, 6));
    ring_emit(g, 3);
    ring_emit64(g, A7XX_RBBM_PERFCTR_SRAM_INIT_STATUS);
    ring_emit(g, 1);
    ring_emit(g, 1);
    ring_emit(g, 0);
    g->last_vm = pt != NULL ? vm : NULL;
}

// gpu.lock held. spec 7.8's one-ring submit without the counter samples. vm NULL is the kernel's
// space (the TTBR1 half), so no switch
static int
a7xx_submit(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, const u64 *ib_iova,
    const u32 *ib_dwords, int nib, u32 seqno)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    u64 fence = g->memptrs->iova + MEMPTRS_FENCE, bv = g->memptrs->iova + MEMPTRS_BV_FENCE;
    struct pd_msm_vm *want = vm == &pd_msm_vm_empty ? NULL : vm;
    bool sw = vm != NULL && want != g->last_vm && g->iommu->pt_ttbr != NULL;
    u32 n = SUBMIT_DWORDS + nib * 4 + (sw ? SWITCH_DWORDS : 0), start = g->wptr;
    struct pd_msm_vm *last = g->last_vm;
    int error;

    if (n >= RING_DWORDS)
        return (-E2BIG);
    if (ring_space(mdev) < n)
        return (-EAGAIN);
    ring_thread(g, THREAD_SYNC | THREAD_BR);
    if (sw)
        switch_vm(mdev, vm, seqno);
    ring_thread(g, THREAD_BOTH);
    ring_emit(g, pkt7(CP_SET_MARKER, 1));
    ring_emit(g, 0x101);
    for (int i = 0; i < nib; i++) {
        ring_emit(g, pkt7(CP_INDIRECT_BUFFER, 3));
        ring_emit64(g, ib_iova[i]);
        ring_emit(g, ib_dwords[i]);
    }
    ring_emit(g, pkt4(A7XX_CP_SCRATCH_2, 1));
    ring_emit(g, seqno);
    ring_thread(g, THREAD_BR);
    ring_event(g, EV_CCU_INVALIDATE_DEPTH);
    ring_event(g, EV_CCU_INVALIDATE_COLOR);
    // bv writes its fence, br waits for it, then writes the ring's fence with the interrupt
    ring_thread(g, THREAD_BV);
    ring_emit(g, pkt7(CP_EVENT_WRITE7, 4));
    ring_emit(g, EV_WRITE_ENABLED | EV_CACHE_CLEAN);
    ring_emit64(g, bv);
    ring_emit(g, seqno);
    ring_thread(g, THREAD_BR);
    ring_emit(g, pkt7(CP_WAIT_TIMESTAMP, 4));
    ring_emit(g, 0);
    ring_emit64(g, bv);
    ring_emit(g, seqno);
    ring_emit(g, pkt7(CP_EVENT_WRITE7, 4));
    ring_emit(g, EV_IRQ | EV_WRITE_ENABLED | EV_CACHE_CLEAN);
    ring_emit64(g, fence);
    ring_emit(g, seqno);
    ring_thread(g, THREAD_BOTH);
    ring_emit(g, pkt7(CP_SET_MARKER, 1));
    ring_emit(g, 0x100);
    // the fence did not take the write pointer, so the cp does not have these words or the switch
    if ((error = ring_kick(mdev)) != 0) {
        g->wptr = start;
        g->last_vm = last;
    }
    return (error);
}

static u32
a7xx_completed(struct pd_msm_dev *mdev)
{
    u32 v;

    if (mdev->gpu.memptrs == NULL)
        return (0);
    v = bo_words(mdev->gpu.memptrs)[MEMPTRS_FENCE / 4];
    rmb();
    return (v);
}

// spec 7.7 and 7.8: the keepalive holds gx on while the status is read and cleared
static u32
int0_take(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    u32 s;

    gmu_write(st, A7XX_GMU_GMU_PWR_COL_KEEPALIVE, 1);
    (void)gmu_read(st, A7XX_GMU_AO_AHB_FENCE_CTRL);
    s = gpu_read(mdev, A7XX_RBBM_INT_0_STATUS);
    if (s != 0)
        (void)gx_write_fenced(mdev, A7XX_RBBM_INT_CLEAR_CMD, s);
    gmu_write(st, A7XX_GMU_GMU_PWR_COL_KEEPALIVE, 0);
    return (s);
}

static void
int0_log(u32 s)
{
    static int logged;

    if ((s & ~INT0_CACHE_FLUSH_TS) != 0 && logged < 8) {
        logged++;
        printf("pd msm: a7xx: interrupt status 0x%08x\n", s);
    }
}

// the polled wait's ack: the same steps as the interrupt
static void
a7xx_fence_ack(struct pd_msm_dev *mdev)
{
    int0_log(int0_take(mdev));
}

static irqreturn_t
a7xx_irq(int irq, void *arg)
{
    struct pd_msm_dev *mdev = arg;
    struct pd_msm_gpu *g = &mdev->gpu;
    u32 s = int0_take(mdev);
    int state;

    if (s == 0)
        return (IRQ_NONE);
    int0_log(s);
    if ((s & INT0_CACHE_FLUSH_TS) != 0) {
        state = pdos_wait_lock();
        pdos_wakeup(&g->fence_event, 1);
        pdos_wait_unlock(state);
        pd_msm_fence_retire(mdev);
    }
    return (IRQ_HANDLED);
}

// spec 10.1's registers. gx can be collapsed, so the oob holds it on for the gx reads
static void
a7xx_dump(struct pd_msm_dev *mdev)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    struct a7xx_state *st = g->gen;
    bool held, gx;

    mutex_lock(&st->oob_lock);
    held = st->oob_held;
    gx = held || a7xx_gmu_oob_set(mdev, A7XX_OOB_GPU) == 0;
    printf("pd msm: a7xx: dump: fence %u of %u, gx status 0x%08x, cx busy 0x%08x, fence status "
        "0x%08x\n", a7xx_completed(mdev), g->seqno, gmu_read(st, A7XX_GMU_SPTPRAC_PWR_CLK_STATUS),
        gmu_read(st, A7XX_GPU_GMU_AO_GPU_CX_BUSY_STATUS), gmu_read(st, A7XX_GMU_AHB_FENCE_STATUS));
    if (gx) {
        printf("pd msm: a7xx: dump: rb rptr %u wptr %u, ib1 0x%08x%08x rem %u, ib2 0x%08x%08x "
            "rem %u\n", gpu_read(mdev, A7XX_CP_RB_RPTR), gpu_read(mdev, A7XX_CP_RB_WPTR),
            gpu_read(mdev, A7XX_CP_IB1_BASE + 1), gpu_read(mdev, A7XX_CP_IB1_BASE),
            gpu_read(mdev, A7XX_CP_IB1_REM_SIZE), gpu_read(mdev, A7XX_CP_IB2_BASE + 1),
            gpu_read(mdev, A7XX_CP_IB2_BASE), gpu_read(mdev, A7XX_CP_IB2_REM_SIZE));
        cp_dump(mdev, "dump");
        if (!held)
            a7xx_gmu_oob_clear(mdev, A7XX_OOB_GPU);
    } else {
        // the request timed out: release it, and ack a grant that came late (spec 5.5)
        a7xx_gmu_oob_cancel(mdev, A7XX_OOB_GPU);
        if (g->iommu->dump_fault != NULL)
            g->iommu->dump_fault(g->iommu_priv);
    }
    mutex_unlock(&st->oob_lock);
}

// ib is a kernel bo's cpu view: Device memory, one aligned word at a time
static u32
a7xx_selftest_ib(u32 *ib, u64 dst, u32 value)
{
    volatile u32 *w = ib;

    w[0] = pkt7(CP_MEM_WRITE, 3);
    w[1] = (u32)dst;
    w[2] = (u32)(dst >> 32);
    w[3] = value;
    return (4);
}

static u32
a7xx_fill_ib(u32 *ib, u64 dst, u32 value, u32 count)
{
    volatile u32 *w = ib;

    w[0] = pkt7(CP_MEM_WRITE, 2 + count);
    w[1] = (u32)dst;
    w[2] = (u32)(dst >> 32);
    for (u32 i = 0; i < count; i++)
        w[3 + i] = value;
    return (3 + count);
}

// spec 7.7: SPI 300 is the gpu node's first interrupt. the oob is held, and the 7.6 list has
// set RBBM_INT_0_MASK
static int
irq_start(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    int irq, error;

    gpu_write(mdev, A7XX_RBBM_INT_CLEAR_CMD, gpu_read(mdev, A7XX_RBBM_INT_0_STATUS));
    if (st->irq_on)
        return (0);
    if ((irq = platform_get_irq(mdev->pdev, 0)) < 0) {
        printf("pd msm: a7xx: no gpu interrupt: %d\n", irq);
        return (irq);
    }
    if ((error = request_irq(irq, a7xx_irq, 0, "pd-msm", mdev)) != 0) {
        printf("pd msm: a7xx: gpu interrupt %d: %d\n", irq, error);
        return (error);
    }
    st->irq = irq;
    st->irq_on = true;
    return (0);
}

// shutdown, with submits refused: the interrupt masked and its line freed under the oob. the gpu
// stays on, as on the a6xx. if the line cannot be freed, the oob stays held for its handler
static int
a7xx_irq_stop(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    int error = 0;

    if (st == NULL)
        return (0);
    mutex_lock(&st->oob_lock);
    if (!st->irq_on && !st->oob_held)
        goto out;
    if (!st->oob_held) {
        if ((error = a7xx_gmu_oob_set(mdev, A7XX_OOB_GPU)) != 0) {
            a7xx_gmu_oob_cancel(mdev, A7XX_OOB_GPU);
            goto out;
        }
        st->oob_held = true;
    }
    if (st->irq_on) {
        gpu_write(mdev, A7XX_RBBM_INT_0_MASK, 0);
        (void)gpu_read(mdev, A7XX_RBBM_INT_0_MASK);
        if ((error = pd_platform_free_irq_checked(st->irq, mdev)) != 0)
            goto out;
        st->irq_on = false;
        gpu_write(mdev, A7XX_RBBM_INT_CLEAR_CMD, gpu_read(mdev, A7XX_RBBM_INT_0_STATUS));
    }
    a7xx_gmu_oob_clear(mdev, A7XX_OOB_GPU);
    st->oob_held = false;
out:
    mutex_unlock(&st->oob_lock);
    return (error);
}

// the first open: firmware from /Library/Firmware, then power, gmu boot, hfi, gx up, the cp, the
// zap and the interrupt. the gpu then stays on with the oob released (spec 5.5, 5.9). a failed
// start, pdmsmstage 1 and 2 power off again and fail the open, so mesa stays on llvmpipe
static int
a7xx_start(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    struct pd_msm_gpu *g = &mdev->gpu;
    const struct firmware *gmu = NULL, *sqe = NULL, *zap = NULL;
    bool oob = false;
    int error;

    if (st->tried)
        return (st->start_error);
    st->tried = true;
    if (!a7xx_bin_known(mdev)) {
        printf("pd msm: a7xx: not the 83ED, the gpu speed bin is not known: no gpu start\n");
        error = -ENODEV;
        goto out;
    }
    if ((error = firmware_get(mdev, GMU_FIRMWARE, &gmu)) != 0)
        goto out;
    if ((error = a7xx_gmu_power(mdev)) != 0 || (error = a7xx_gmu_load(mdev, gmu)) != 0 ||
        (error = a7xx_gmu_start(mdev)) != 0)
        goto out;
    if ((error = a7xx_gmu_oob_set(mdev, A7XX_OOB_GPU)) != 0)
        goto out;
    oob = true;
    if ((error = a7xx_gx_check(mdev)) != 0)
        goto out;
    if (pd_msm_stage() == 1) {
        printf("pd msm: a7xx: stage 1 reached, stopping (pdmsmstage)\n");
        error = -ENODEV;
        goto out;
    }
    if ((error = firmware_get(mdev, SQE_FIRMWARE, &sqe)) != 0 ||
        (!st->zap_done && (error = firmware_get(mdev, ZAP_83ED, &zap)) != 0) ||
        (error = cp_buffers(mdev, sqe)) != 0)
        goto out;
    if ((error = a7xx_hw_init(mdev)) != 0 || (error = a7xx_cp_start(mdev)) != 0)
        goto out;
    if (!st->zap_done) {
        if ((error = a7xx_zap(mdev, zap)) != 0)
            goto out;
        st->zap_done = true;
    }
    if ((error = a7xx_secure_exit(mdev)) != 0)
        goto out;
    if (pd_msm_stage() == 2) {
        printf("pd msm: a7xx: stage 2 reached, stopping (pdmsmstage): rptr %u wptr %u\n",
            ring_rptr(st), g->wptr);
        error = -ENODEV;
        goto out;
    }
    if ((error = irq_start(mdev)) != 0)
        goto out;
    g->irq_fences = true;
    printf("pd msm: a7xx: gpu running, rptr %u wptr %u, fence %u, interrupt %d\n", ring_rptr(st),
        g->wptr, a7xx_completed(mdev), st->irq);
out:
    if (oob)
        a7xx_gmu_oob_clear(mdev, A7XX_OOB_GPU);
    if (error != 0)
        a7xx_gmu_stop(mdev);
    if (gmu != NULL)
        release_firmware(gmu);
    if (sqe != NULL)
        release_firmware(sqe);
    if (zap != NULL)
        release_firmware(zap);
    st->start_error = error;
    return (error);
}

const struct pd_msm_gpu_funcs pd_msm_a7xx_funcs = {
    .init = a7xx_init,
    .start = a7xx_start,
    .submit = a7xx_submit,
    .completed = a7xx_completed,
    .fence_ack = a7xx_fence_ack,
    .dump = a7xx_dump,
    .selftest_ib = a7xx_selftest_ib,
    .fill_ib = a7xx_fill_ib,
    .irq_stop = a7xx_irq_stop,
};
