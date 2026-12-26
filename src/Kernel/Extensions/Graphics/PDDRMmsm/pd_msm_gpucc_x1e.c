// x1e80100's gcc gpu clocks, the gpu clock controller and its cx gdsc (x1e80100-a7xx spec 4)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/pd_providers.h>

#include "pd_msm.h"

// the binding header ids the dt uses (spec 2)
enum { GCC_DDRSS_GPU_AXI = 36, GCC_GPU_MEMNOC_GFX = 55, GCC_GPU_SNOC_DVM_GFX = 56 };
enum { GPUCC_AHB = 0, GPUCC_CX_GMU = 4, GPUCC_CXO = 6, GPUCC_DEMET = 7, GPUCC_HLOS1_VOTE_SMMU = 14,
    GPUCC_HUB_CX_INT = 17 };
enum { GPUCC_CX_GDSC = 0 };

struct cc_clk {
    u32                 id;
    void __iomem        **base;     // &sGcc or &sGpucc
    u32                 cbcr;
    const char          *name;
};

static void __iomem *sGcc, *sGpucc;

static const struct cc_clk sGccClocks[] = {
    { GCC_GPU_MEMNOC_GFX,   &sGcc, 0x71010, "gcc_gpu_memnoc_gfx_clk" },
    { GCC_GPU_SNOC_DVM_GFX, &sGcc, 0x71018, "gcc_gpu_snoc_dvm_gfx_clk" },
    { GCC_DDRSS_GPU_AXI,    &sGcc, 0x7115c, "gcc_ddrss_gpu_axi_clk" },
};
static const struct cc_clk sGpuccClocks[] = {
    { GPUCC_AHB,             &sGpucc, 0x911c, "gpu_cc_ahb_clk" },
    { GPUCC_CX_GMU,          &sGpucc, 0x913c, "gpu_cc_cx_gmu_clk" },
    { GPUCC_CXO,             &sGpucc, 0x9144, "gpu_cc_cxo_clk" },
    { GPUCC_DEMET,           &sGpucc, 0x900c, "gpu_cc_demet_clk" },
    { GPUCC_HLOS1_VOTE_SMMU, &sGpucc, 0x7000, "gpu_cc_hlos1_vote_gpu_smmu_clk" },
    { GPUCC_HUB_CX_INT,      &sGpucc, 0x9148, "gpu_cc_hub_cx_int_clk" },
};
// the smmu and the gmu share some branches: a count per branch, the hardware only sees 0 and 1
static int sGccCount[nitems(sGccClocks)], sGpuccCount[nitems(sGpuccClocks)];
static bool sProbed;
// what gmu_rate_220 changed, so gmu_off undoes only that
static bool sPll1On, sGmuRcgMoved;
// bit 20 of the gpll0 vote was clear before gmu_vote raised it
static bool sAuxVoteSet;

#define GCC_GPLL0_VOTE      0x52000
#define GPLL0_VOTE_MAIN     (1u << 15)      // spec 4.3 step 7
#define GPLL0_VOTE_GPU_AUX  (1u << 20)      // spec 4.4 step 6a
#define CBCR_EN             (1u << 0)
#define CBCR_OFF            (1u << 31)
#define RCG_UPDATE          (1u << 0)
#define RCG_ROOT_EN         (1u << 1)
#define PLL1                0x1000
#define GMU_RCG_CMD         0x9318
#define GMU_RCG_CFG         0x931c
#define GMU_CFG_220MHZ      0x303           // pll1 440 MHz, divider 2 (spec 4.4 step 5)
#define HUB_RCG_CMD         0x93ec
#define HUB_RCG_CFG         0x93f0
#define HUB_CFG_200MHZ      0x505           // spec 4.4 step 3
#define CX_GDSCR            0x9108
#define CX_GDSC_STATUS      0x953c
#define GDSC_COLLAPSE       (1u << 0)
#define GDSC_PWR_ON         (1u << 31)

static bool
poll(void __iomem *base, u32 reg, u32 mask, u32 want, int us)
{
    for (int i = 0; i <= us; i += 10) {
        if ((readl((u8 __iomem *)base + reg) & mask) == want)
            return (true);
        udelay(10);
    }
    printf("pd gpucc x1e: 0x%05x stuck at 0x%08x\n", reg, readl((u8 __iomem *)base + reg));
    return (false);
}

static void
rmw(void __iomem *base, u32 reg, u32 clear, u32 set)
{
    writel((readl((u8 __iomem *)base + reg) & ~clear) | set, (u8 __iomem *)base + reg);
}

// gmu_clk_src back on the crystal (spec 4.2, 4.5 step 4)
static void
gmu_rcg_park(void)
{
    rmw(sGpucc, GMU_RCG_CMD, 0, RCG_ROOT_EN);
    writel(0, (u8 __iomem *)sGpucc + GMU_RCG_CFG);
    writel(0x13, (u8 __iomem *)sGpucc + GMU_RCG_CMD);
    poll(sGpucc, GMU_RCG_CMD, RCG_UPDATE, 0, 2000);
    writel(0, (u8 __iomem *)sGpucc + GMU_RCG_CMD);
}

// spec 4.2, once per boot before cx comes on: pll0 and pll1 settings, gmu_clk_src parked
static void
gpucc_probe(void)
{
    if (sProbed)
        return;
    sProbed = true;
    writel(0x00000029, (u8 __iomem *)sGpucc + 0x04);
    writel(0x0000a000, (u8 __iomem *)sGpucc + 0x08);
    writel(0x08240800, (u8 __iomem *)sGpucc + 0x14);
    writel(0x05008001, (u8 __iomem *)sGpucc + 0x18);
    writel(0x02000000, (u8 __iomem *)sGpucc + 0x10);
    (void)readl(sGpucc);
    writel(0, (u8 __iomem *)sGpucc + 0x30);
    writel(0x00000004, sGpucc);

    writel(0x00440016, (u8 __iomem *)sGpucc + PLL1 + 0x10);
    writel(0x0000eaaa, (u8 __iomem *)sGpucc + PLL1 + 0x14);
    writel(0x20485699, (u8 __iomem *)sGpucc + PLL1 + 0x20);
    writel(0x00182261, (u8 __iomem *)sGpucc + PLL1 + 0x24);
    writel(0x82aa299c, (u8 __iomem *)sGpucc + PLL1 + 0x28);
    writel(0x00000005, (u8 __iomem *)sGpucc + PLL1 + 0x1c);
    writel(0x00000003, (u8 __iomem *)sGpucc + PLL1 + 0x30);
    writel(0x00009000, (u8 __iomem *)sGpucc + PLL1 + 0x34);
    writel(0x00000034, (u8 __iomem *)sGpucc + PLL1 + 0x38);
    writel(0, (u8 __iomem *)sGpucc + PLL1 + 0x04);
    writel(0x00000104, (u8 __iomem *)sGpucc + PLL1);
    gmu_rcg_park();
    printf("pd gpucc x1e: pll0 and pll1 set up, gmu_clk_src parked\n");
}

// cmd is the value written to start the update: 0 sets the update bit in what is there
static int
rcg_set(u32 cmdreg, u32 cfgreg, u32 cfg, u32 cmd)
{
    writel(cfg, (u8 __iomem *)sGpucc + cfgreg);
    if (cmd != 0)
        writel(cmd, (u8 __iomem *)sGpucc + cmdreg);
    else
        rmw(sGpucc, cmdreg, 0, RCG_UPDATE);
    return (poll(sGpucc, cmdreg, RCG_UPDATE, 0, 2000) ? 0 : -ETIMEDOUT);
}

// spec 4.5 steps 4 and 5, for what gmu_rate_220 did. the cx_gmu branch itself is not written
static void
gmu_off(void)
{
    u8 __iomem *pll = (u8 __iomem *)sGpucc + PLL1;

    if (sGmuRcgMoved)
        gmu_rcg_park();
    sGmuRcgMoved = false;
    if (sPll1On) {
        rmw(sGpucc, PLL1, 1, 0);
        writel(0, pll + 0x18);
        writel(0, pll + 0x04);
    }
    sPll1On = false;
}

// spec 4.4 steps 1, 4 and 5: pll1 to 440 MHz and on, then gmu_clk_src from it at 220 MHz.
// a failure undoes what came before it
static int
gmu_rate_220(void)
{
    u8 __iomem *pll = (u8 __iomem *)sGpucc + PLL1;
    bool locked;

    writel(0x0000eaab, pll + 0x14);
    rmw(sGpucc, PLL1, 0, 1u << 14);
    locked = poll(sGpucc, PLL1, 1u << 13, 1u << 13, 2000);
    rmw(sGpucc, PLL1, 1u << 14, 0);
    if (!locked)
        return (-ETIMEDOUT);
    if ((readl(pll) & 1) == 0) {
        writel(1, pll + 0x04);
        if (!poll(sGpucc, PLL1, 0xc0000004, 0xc0000004, 2000)) {
            writel(0, pll + 0x04);
            return (-ETIMEDOUT);
        }
        writel(7, pll + 0x18);
        rmw(sGpucc, PLL1, 0, 1);
        sPll1On = true;
    }
    sGmuRcgMoved = true;
    if (rcg_set(GMU_RCG_CMD, GMU_RCG_CFG, GMU_CFG_220MHZ, 0) != 0) {
        gmu_off();
        return (-ETIMEDOUT);
    }
    return (0);
}

static int *
count_of(const struct cc_clk *c)
{
    if (c->base == &sGcc)
        return (&sGccCount[c - sGccClocks]);
    return (&sGpuccCount[c - sGpuccClocks]);
}

static int
cc_enable(void *hw)
{
    const struct cc_clk *c = hw;
    void __iomem *base = *c->base;
    int *n = count_of(c);
    bool ahb = c->id == GPUCC_AHB && c->base == &sGpucc && sGcc != NULL;
    u32 vote = 0, cbcr;

    if ((*n)++ > 0)
        return (0);
    // the ahb branch runs from gpll0 (spec 4.3 steps 7 and 8)
    if (ahb) {
        vote = readl((u8 __iomem *)sGcc + GCC_GPLL0_VOTE);
        writel(vote | GPLL0_VOTE_MAIN, (u8 __iomem *)sGcc + GCC_GPLL0_VOTE);
    }
    cbcr = readl((u8 __iomem *)base + c->cbcr);
    writel(cbcr | CBCR_EN, (u8 __iomem *)base + c->cbcr);
    if (!poll(base, c->cbcr, CBCR_OFF, 0, 2000)) {
        rmw(base, c->cbcr, CBCR_EN, cbcr & CBCR_EN);
        if (ahb)
            rmw(sGcc, GCC_GPLL0_VOTE, GPLL0_VOTE_MAIN, vote & GPLL0_VOTE_MAIN);
        (*n)--;
        return (-ETIMEDOUT);
    }
    return (0);
}

static void
cc_disable(void *hw)
{
    const struct cc_clk *c = hw;
    int *n = count_of(c);

    if (*n == 0 || --(*n) > 0)
        return;
    if (c->base == &sGpucc && c->id == GPUCC_CX_GMU) {
        gmu_off();
        return;
    }
    rmw(*c->base, c->cbcr, CBCR_EN, 0);
    if (c->base == &sGpucc && c->id == GPUCC_AHB && sGcc != NULL)
        rmw(sGcc, GCC_GPLL0_VOTE, GPLL0_VOTE_MAIN, 0);
}

static int
cc_set_rate(void *hw, unsigned long rate)
{
    const struct cc_clk *c = hw;

    if (c->base != &sGpucc)
        return (-EINVAL);
    if (c->id == GPUCC_CX_GMU && rate == 220000000)
        return (gmu_rate_220());
    if (c->id == GPUCC_CX_GMU && rate == 19200000) {
        gmu_off();
        return (0);
    }
    if (c->id == GPUCC_HUB_CX_INT && rate == 200000000)
        return (rcg_set(HUB_RCG_CMD, HUB_RCG_CFG, HUB_CFG_200MHZ, 0x11));
    return (-EINVAL);
}

static unsigned long
cc_get_rate(void *hw)
{
    const struct cc_clk *c = hw;
    u32 cfg;

    if (c->base != &sGpucc || (c->id != GPUCC_CX_GMU && c->id != GPUCC_HUB_CX_INT))
        return (0);
    cfg = readl((u8 __iomem *)sGpucc + (c->id == GPUCC_CX_GMU ? GMU_RCG_CFG : HUB_RCG_CFG));
    if (c->id == GPUCC_CX_GMU && cfg == GMU_CFG_220MHZ)
        return (220000000);
    if (c->id == GPUCC_HUB_CX_INT && cfg == HUB_CFG_200MHZ)
        return (200000000);
    return (cfg == 0 ? 19200000 : 0);
}

static long
cc_round_rate(void *hw, unsigned long rate)
{
    const struct cc_clk *c = hw;

    if (c->base == &sGpucc && c->id == GPUCC_CX_GMU)
        return (rate <= 19200000 ? 19200000 : 220000000);
    if (c->base == &sGpucc && c->id == GPUCC_HUB_CX_INT)
        return (200000000);
    return (0);
}

static void *
xlate(void __iomem **base, const struct cc_clk *tab, int n, const struct of_phandle_args *spec)
{
    if (spec->args_count < 1)
        return (NULL);
    if (*base == NULL)
        *base = of_iomap(spec->np, 0);
    if (*base == NULL)
        return (NULL);
    for (int i = 0; i < n; i++)
        if (tab[i].id == spec->args[0])
            return ((void *)&tab[i]);
    printf("pd gpucc x1e: %s clock %u is not described\n", spec->np->full_name, spec->args[0]);
    return (NULL);
}

static void *
gcc_xlate(void *priv, const struct of_phandle_args *spec)
{
    return (xlate(&sGcc, sGccClocks, nitems(sGccClocks), spec));
}

// gpucc's parent clock 1 is in gcc (spec 2), so the gpll0 vote reaches gcc before any gcc clock
static void
gcc_from_gpucc(struct device_node *np)
{
    struct of_phandle_args args;

    if (sGcc == NULL && of_parse_phandle_with_args(np, "clocks", "#clock-cells", 1, &args) == 0)
        sGcc = of_iomap(args.np, 0);
}

static void *
gpucc_xlate(void *priv, const struct of_phandle_args *spec)
{
    gcc_from_gpucc(spec->np);
    return (xlate(&sGpucc, sGpuccClocks, nitems(sGpuccClocks), spec));
}

static const struct pd_clk_ops sGccOps = {
    .xlate = gcc_xlate, .enable = cc_enable, .disable = cc_disable,
    .set_rate = cc_set_rate, .get_rate = cc_get_rate, .round_rate = cc_round_rate,
};
static const struct pd_clk_ops sGpuccOps = {
    .xlate = gpucc_xlate, .enable = cc_enable, .disable = cc_disable,
    .set_rate = cc_set_rate, .get_rate = cc_get_rate, .round_rate = cc_round_rate,
};

// cx only: gx is the gmu's (spec 4.1)
static void *
gdsc_xlate(void *priv, const struct of_phandle_args *spec)
{
    if (spec->args_count < 1 || spec->args[0] != GPUCC_CX_GDSC)
        return (NULL);
    gcc_from_gpucc(spec->np);
    if (sGpucc == NULL)
        sGpucc = of_iomap(spec->np, 0);
    return (sGpucc != NULL ? (void *)&sGpucc : NULL);
}

// spec 4.3 steps 1 to 3
static int
gdsc_on(void *hw)
{
    u32 v;

    gpucc_probe();
    v = readl((u8 __iomem *)sGpucc + CX_GDSCR);
    if ((v & GDSC_PWR_ON) != 0 && (v & GDSC_COLLAPSE) == 0)
        return (0);
    writel(v & ~GDSC_COLLAPSE, (u8 __iomem *)sGpucc + CX_GDSCR);
    if (!poll(sGpucc, CX_GDSC_STATUS, GDSC_PWR_ON, GDSC_PWR_ON, 10000))
        return (-ETIMEDOUT);
    printf("pd gpucc x1e: cx gdsc 0x%08x, status 0x%08x\n", readl((u8 __iomem *)sGpucc + CX_GDSCR),
        readl((u8 __iomem *)sGpucc + CX_GDSC_STATUS));
    return (0);
}

// cx stays on: the smmu is set up once at probe and has no off path
static int gdsc_off(void *hw) { return (0); }

static const struct pd_power_ops sPowerOps = {
    .xlate = gdsc_xlate,
    .power_on = gdsc_on,
    .power_off = gdsc_off,
};

// the gcc (0) and gpucc (1) windows, NULL until a clock or the gdsc maps them
void __iomem *
pd_msm_gpucc_x1e_window(int which)
{
    return (which == 0 ? sGcc : sGpucc);
}

void
pd_msm_gpucc_x1e_register(void)
{
    pd_clk_provider_add("qcom,x1e80100-gcc", &sGccOps, NULL);
    pd_clk_provider_add("qcom,x1e80100-gpucc", &sGpuccOps, NULL);
    pd_power_provider_add("qcom,x1e80100-gpucc", &sPowerOps, NULL);
}

// spec 4.4 step 6a: a gmu access needs bit 20. Linux sets it from boot, so this writes only when it is clear.
// gmu_vote(false) clears only a bit this raised
void
pd_msm_gpucc_x1e_gmu_vote(bool on)
{
    u32 vote;

    if (sGcc == NULL)
        return;
    if (!on) {
        if (sAuxVoteSet)
            rmw(sGcc, GCC_GPLL0_VOTE, GPLL0_VOTE_GPU_AUX, 0);
        sAuxVoteSet = false;
        return;
    }
    vote = readl((u8 __iomem *)sGcc + GCC_GPLL0_VOTE);
    if ((vote & GPLL0_VOTE_GPU_AUX) != 0)
        return;
    sAuxVoteSet = true;
    writel(vote | GPLL0_VOTE_GPU_AUX, (u8 __iomem *)sGcc + GCC_GPLL0_VOTE);
    (void)readl((u8 __iomem *)sGcc + GCC_GPLL0_VOTE);
}
