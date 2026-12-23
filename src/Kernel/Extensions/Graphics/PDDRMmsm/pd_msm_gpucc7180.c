// sc7180's gcc gpu clocks, the gpu clock controller and its cx gdsc (a618 spec 9)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/pd_providers.h>

// the ids the sc7180 device trees use [a618 spec 2]: the gmu's "axi" and "memnoc", the smmu's "bus"
// (memnoc again) and "iface"; the gmu's "gmu" and "cxo"
enum { GCC_DDRSS_GPU_AXI = 0x16, GCC_GPU_CFG_AHB = 0x23, GCC_GPU_MEMNOC_GFX = 0x26 };
enum { GPUCC_CX_GMU = 3, GPUCC_CXO = 6 };
// the gmu root, reached through CX_GMU; no node names it
enum { GPUCC_GMU_CLK_SRC = 0x100 };
enum { GPUCC_CX_GDSC = 0, GPUCC_GX_GDSC = 1 };

// K_ON: a clock the reference driver never switched and found running (spec 9.2), nothing to do
enum { K_BRANCH, K_RCG, K_ON };

struct cc_clk {
    u32                 id;
    void __iomem        **base;     // &sGcc or &sGpucc
    int                 kind;
    u32                 reg;
    u32                 root;
    const char          *name;
};

static void __iomem *sGcc, *sGpucc;

static const struct cc_clk sGccClocks[] = {
    { GCC_GPU_MEMNOC_GFX, &sGcc, K_BRANCH, 0x7100c, 0, "gcc_gpu_memnoc_gfx_clk" },
    { GCC_DDRSS_GPU_AXI,  &sGcc, K_BRANCH, 0x4452c, 0, "gcc_ddrss_gpu_axi_clk" },
    { GCC_GPU_CFG_AHB,    &sGcc, K_ON,     0,       0, "smmu iface" },
};
static const struct cc_clk sGpuccClocks[] = {
    { GPUCC_CX_GMU,      &sGpucc, K_BRANCH, 0x1098, GPUCC_GMU_CLK_SRC, "gpu_cc_cx_gmu_clk" },
    { GPUCC_CXO,         &sGpucc, K_BRANCH, 0x109c, 0, "gpu_cc_cxo_clk" },
    // the root: xlate never returns it, cc_set_rate finds it by id
    { GPUCC_GMU_CLK_SRC, &sGpucc, K_RCG,    0x1120, 0, "gpu_cc_gmu_clk_src" },  // cfg 0x1124
};

#define GCC_GPLL0_VOTE      0x52000
#define GPLL0_VOTE_DIV      (1u << 16)      // gcc_gpu_gpll0_div_clk_src: the gmu root's source 6
#define GMU_CFG_200MHZ      0x602           // source 6, divider field 2
#define CBCR_EN             (1u << 0)       // write 1: enable the branch
#define CBCR_OFF            (1u << 31)      // reads 1 while the clock is off
#define RCG_UPDATE          (1u << 0)
#define RCG_DIRTY_CFG       (1u << 1)
#define RCG_ROOT_EN         (1u << 4)

static void *
xlate(void __iomem **base, const struct cc_clk *tab, int n, const struct of_phandle_args *spec)
{
    if (spec->args_count < 1)
        return (NULL);
    if (*base == NULL)
        *base = of_iomap(spec->np, 0);
    if (*base == NULL)
        return (NULL);
    for (int i = 0; i < n; i++) {
        if (tab[i].id == spec->args[0] && tab[i].kind != K_RCG)
            return ((void *)&tab[i]);
    }
    printf("pd gpucc7180: %s clock %u is not described\n", spec->np->full_name, spec->args[0]);
    return (NULL);
}

static void *
gcc_xlate(void *priv, const struct of_phandle_args *spec)
{
    return (xlate(&sGcc, sGccClocks, nitems(sGccClocks), spec));
}

static void *
gpucc_xlate(void *priv, const struct of_phandle_args *spec)
{
    return (xlate(&sGpucc, sGpuccClocks, nitems(sGpuccClocks), spec));
}

// wait until (reg & mask) == want, up to us microseconds
static bool
poll(void __iomem *base, u32 reg, u32 mask, u32 want, int us)
{
    for (int i = 0; i < us; i += 10) {
        if ((readl(base + reg) & mask) == want)
            return (true);
        udelay(10);
    }
    printf("pd gpucc7180: 0x%05x stuck at 0x%08x\n", reg, readl(base + reg));
    return (false);
}

static int
cc_enable(void *hw)
{
    const struct cc_clk *c = hw;
    void __iomem *base = *c->base;
    u32 v;

    if (c->kind != K_BRANCH)
        return (0);
    v = readl(base + c->reg);
    if ((v & CBCR_OFF) == 0)            // already running: cxo and axi were, every power-up
        return (0);
    writel(v | CBCR_EN, base + c->reg);
    return (poll(base, c->reg, CBCR_OFF, 0, 2000) ? 0 : -ETIMEDOUT);
}

// spec 9.4 switches them off at power-off; the a6xx code has no power-off path yet
static void cc_disable(void *hw) { }

static const struct cc_clk *
find(const struct cc_clk *tab, int n, u32 id)
{
    for (int i = 0; i < n; i++) {
        if (tab[i].id == id)
            return (&tab[i]);
    }
    return (NULL);
}

// spec 9.2: the gpll0 divider voted on, then cfg under the dirty bit, then an update
static int
cc_set_rate(void *hw, unsigned long rate)
{
    const struct cc_clk *c = hw, *r;
    void __iomem *base;

    if (c->root == 0 || rate != 200000000)
        return (-EINVAL);
    r = find(sGpuccClocks, nitems(sGpuccClocks), c->root);
    if (r == NULL || sGcc == NULL || *r->base == NULL)
        return (-ENODEV);
    base = *r->base;
    writel(readl(sGcc + GCC_GPLL0_VOTE) | GPLL0_VOTE_DIV, sGcc + GCC_GPLL0_VOTE);
    writel(readl(base + r->reg) | RCG_DIRTY_CFG, base + r->reg);
    writel(GMU_CFG_200MHZ, base + r->reg + 4);
    writel(readl(base + r->reg) | RCG_ROOT_EN | RCG_UPDATE, base + r->reg);
    if (!poll(base, r->reg, RCG_UPDATE, 0, 2000))
        return (-ETIMEDOUT);
    writel(0, base + r->reg);
    return (0);
}

static unsigned long
cc_get_rate(void *hw)
{
    const struct cc_clk *c = hw, *r;
    u32 cfg;

    if (c->root == 0)
        return (c->id == GPUCC_CXO && c->base == &sGpucc ? 19200000 : 0);
    r = find(sGpuccClocks, nitems(sGpuccClocks), c->root);
    if (r == NULL || *r->base == NULL)
        return (0);
    cfg = readl(*r->base + r->reg + 4);
    if (cfg == GMU_CFG_200MHZ)
        return (200000000);
    if (cfg == 0)
        return (19200000);              // off, or at the crystal as power-off leaves it
    printf("pd gpucc7180: %s cfg 0x%03x\n", r->name, cfg);
    return (0);
}

static long
cc_round_rate(void *hw, unsigned long rate)
{
    const struct cc_clk *c = hw;

    return (c->root != 0 ? 200000000 : 0);
}

static const struct pd_clk_ops sGccOps = {
    .xlate = gcc_xlate, .enable = cc_enable, .disable = cc_disable,
    .set_rate = cc_set_rate, .get_rate = cc_get_rate, .round_rate = cc_round_rate,
};
static const struct pd_clk_ops sGpuccOps = {
    .xlate = gpucc_xlate, .enable = cc_enable, .disable = cc_disable,
    .set_rate = cc_set_rate, .get_rate = cc_get_rate, .round_rate = cc_round_rate,
};

#define GDSC_COLLAPSE       (1u << 0)       // gdscr bit 0: set = powered down
#define GDSC_PWR_ON         (1u << 31)      // the status register: reads 1 once on
#define CX_GDSCR            0x106c          // spec 9.1
#define CX_GDSC_STATUS      0x1540

static void *
gdsc_xlate(void *priv, const struct of_phandle_args *spec)
{
    // cx only. The gmu node lists gx too, and gx is the gmu's to switch (spec 8.3)
    if (spec->args_count < 1 || spec->args[0] != GPUCC_CX_GDSC)
        return (NULL);
    if (sGpucc == NULL)
        sGpucc = of_iomap(spec->np, 0);
    return (sGpucc != NULL ? (void *)&sGpucc : NULL);
}

static int
gdsc_on(void *hw)
{
    void __iomem *base = *(void __iomem **)hw;
    u32 v = readl(base + CX_GDSCR);

    if ((v & GDSC_COLLAPSE) == 0 && (readl(base + CX_GDSC_STATUS) & GDSC_PWR_ON) != 0)
        return (0);
    writel(v & ~GDSC_COLLAPSE, base + CX_GDSCR);
    if (!poll(base, CX_GDSC_STATUS, GDSC_PWR_ON, GDSC_PWR_ON, 10000))
        return (-ETIMEDOUT);
    printf("pd gpucc7180: cx gdsc 0x%08x, status 0x%08x\n", readl(base + CX_GDSCR),
           readl(base + CX_GDSC_STATUS));
    return (0);
}

static int gdsc_off(void *hw) { return (0); }

static const struct pd_power_ops sPowerOps = {
    .xlate = gdsc_xlate, .power_on = gdsc_on, .power_off = gdsc_off,
};

// the gcc (0) and gpucc (1) windows for the pdmsmregs dump, NULL until a clock maps them
void __iomem *
pd_msm_gpucc7180_window(int which)
{
    return (which == 0 ? sGcc : sGpucc);
}

void
pd_msm_gpucc7180_register(void)
{
    pd_clk_provider_add("qcom,gcc-sc7180", &sGccOps, NULL);
    pd_clk_provider_add("qcom,sc7180-gpucc", &sGpuccOps, NULL);
    pd_power_provider_add("qcom,sc7180-gpucc", &sPowerOps, NULL);
}
