// test_gpucc7180.c - the sc7180 gcc and gpucc provider against fake clock controllers: the registers
// each of the a618's clocks drives, the gmu root's 200 MHz sequence and the cx gdsc
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include "test.h"

#include "../pd_msm_gpucc7180.c"

// what pd_msm_gpucc7180_register handed the provider tables, by compatible
static const struct pd_clk_ops *sGccP, *sGpuccP;
static const struct pd_power_ops *sPower;
static const char *sPowerCompat;

int
pd_clk_provider_add(const char *compatible, const struct pd_clk_ops *ops, void *priv)
{
    if (strcmp(compatible, "qcom,gcc-sc7180") == 0)
        sGccP = ops;
    else if (strcmp(compatible, "qcom,sc7180-gpucc") == 0)
        sGpuccP = ops;
    return (0);
}

int
pd_power_provider_add(const char *compatible, const struct pd_power_ops *ops, void *priv)
{
    sPowerCompat = compatible;
    sPower = ops;
    return (0);
}

// fake gcc and gpucc as the duet 3 answered [a618 spec 9]: branches stop reading as off once
// enabled, an rcg update completes at once, the cx gdsc's status sets once its collapse bit clears.
// stuck_reg never answers
static struct {
    struct device_node *gcc_np, *gpucc_np;
    struct fake_win *gcc, *gpucc;
    u32 stuck_reg;
    u32 cfg_at_update;          // gmu root cfg when the update bit was written
    bool dirty_at_cfg;          // the dirty bit was set before cfg was written
} G;

static void
gcc_hook(struct fake_win *w, u32 off, u32 v)
{
    if (off == G.stuck_reg)
        return;
    if (off == 0x7100c || off == 0x4452c)
        fake_reg_set(w, off, (v & CBCR_EN) != 0 ? v & ~CBCR_OFF : v | CBCR_OFF);
}

static void
gpucc_hook(struct fake_win *w, u32 off, u32 v)
{
    if (off == G.stuck_reg)
        return;
    if (off == 0x1098 || off == 0x109c)
        fake_reg_set(w, off, (v & CBCR_EN) != 0 ? v & ~CBCR_OFF : v | CBCR_OFF);
    if (off == 0x1124)
        G.dirty_at_cfg = (fake_reg(w, 0x1120) & RCG_DIRTY_CFG) != 0;
    if (off == 0x1120 && (v & RCG_UPDATE) != 0) {
        G.cfg_at_update = fake_reg(w, 0x1124);
        fake_reg_set(w, off, v & ~(RCG_UPDATE | RCG_DIRTY_CFG | RCG_ROOT_EN));
    }
    if (off == CX_GDSCR) {
        u32 s = fake_reg(w, CX_GDSC_STATUS);

        fake_reg_set(w, CX_GDSC_STATUS, (v & GDSC_COLLAPSE) == 0 ? s | GDSC_PWR_ON : s & ~GDSC_PWR_ON);
    }
}

static void
setup(void)
{
    memset(&G, 0, sizeof(G));
    sGcc = sGpucc = NULL;       // the last test's windows are gone
    sGccP = sGpuccP = NULL;
    sPower = NULL;
    G.gcc_np = fake_node("clock-controller@100000", "qcom,gcc-sc7180");
    G.gcc = fake_node_win(G.gcc_np, 0x1f0000);
    G.gcc->on_write = gcc_hook;
    G.gpucc_np = fake_node("clock-controller@5090000", "qcom,sc7180-gpucc");
    G.gpucc = fake_node_win(G.gpucc_np, 0x9000);
    G.gpucc->on_write = gpucc_hook;
    // as the duet 3 read them before the first power-up [a618 spec 9]
    fake_reg_set(G.gcc, 0x7100c, 0x80000220);
    fake_reg_set(G.gcc, 0x4452c, 0x00000001);
    fake_reg_set(G.gcc, GCC_GPLL0_VOTE, 0x01242d7b);
    fake_reg_set(G.gpucc, 0x1098, 0x80004ff0);
    fake_reg_set(G.gpucc, 0x109c, 0x00000001);
    fake_reg_set(G.gpucc, 0x1120, 0x80000000);
    fake_reg_set(G.gpucc, CX_GDSCR, 0x00288001);
    fake_reg_set(G.gpucc, CX_GDSC_STATUS, 0x00001ff6);
    pd_msm_gpucc7180_register();
}

static void *
gcc(u32 id)
{
    struct of_phandle_args a = { .np = G.gcc_np, .args_count = 1, .args = { id } };

    return (sGccP->xlate(NULL, &a));
}

static void *
gpucc(u32 id)
{
    struct of_phandle_args a = { .np = G.gpucc_np, .args_count = 1, .args = { id } };

    return (sGpuccP->xlate(NULL, &a));
}

static void *
domain(u32 id)
{
    struct of_phandle_args a = { .np = G.gpucc_np, .args_count = 1, .args = { id } };

    return (sPower->xlate(NULL, &a));
}

TEST(registers_for_both_sc7180_controllers)
{
    setup();
    CHECK(sGccP != NULL && sGpuccP != NULL && sPower != NULL);
    CHECK(sPowerCompat != NULL && strcmp(sPowerCompat, "qcom,sc7180-gpucc") == 0);
}

// every clock the gmu and smmu nodes list is described; the root and other ids are refused
TEST(describes_the_gmu_and_smmu_clocks)
{
    setup();
    CHECK(gcc(GCC_DDRSS_GPU_AXI) != NULL);
    CHECK(gcc(GCC_GPU_MEMNOC_GFX) != NULL);
    CHECK(gcc(GCC_GPU_CFG_AHB) != NULL);
    CHECK(gpucc(GPUCC_CX_GMU) != NULL);
    CHECK(gpucc(GPUCC_CXO) != NULL);
    CHECK(gpucc(GPUCC_GMU_CLK_SRC) == NULL);
    CHECK(gcc(0) == NULL);
    CHECK(gpucc(0x13) == NULL);
}

TEST(memnoc_enables_through_its_branch)
{
    setup();
    CHECK_EQ(sGccP->enable(gcc(GCC_GPU_MEMNOC_GFX)), 0);
    CHECK_EQ(fake_reg(G.gcc, 0x7100c), 0x00000221);
}

// cxo and axi were already running at every power-up: nothing is written
TEST(running_branches_are_left_alone)
{
    setup();
    CHECK_EQ(sGpuccP->enable(gpucc(GPUCC_CXO)), 0);
    CHECK_EQ(sGccP->enable(gcc(GCC_DDRSS_GPU_AXI)), 0);
    CHECK_EQ(sGccP->enable(gcc(GCC_GPU_CFG_AHB)), 0);
    CHECK_EQ(fake_reg(G.gpucc, 0x109c), 1);
    CHECK_EQ(fake_reg(G.gcc, 0x4452c), 1);
}

TEST(a_branch_that_stays_off_times_out)
{
    setup();
    G.stuck_reg = 0x1098;
    CHECK_EQ(sGpuccP->enable(gpucc(GPUCC_CX_GMU)), -ETIMEDOUT);
}

// spec 9.2: gpll0's divider voted, cfg 0x602 under the dirty bit, an update, cmd cleared
TEST(gmu_root_runs_at_200mhz)
{
    void *c;

    setup();
    c = gpucc(GPUCC_CX_GMU);
    // the vote is in the gcc, which a gcc clock maps: the smmu's come first on the hardware
    CHECK_EQ(sGpuccP->set_rate(c, 200000000), -ENODEV);
    gcc(GCC_GPU_MEMNOC_GFX);
    CHECK_EQ(sGpuccP->round_rate(c, 1), 200000000);
    CHECK_EQ(sGpuccP->set_rate(c, 200000000), 0);
    CHECK_EQ(fake_reg(G.gcc, GCC_GPLL0_VOTE), 0x01252d7b);
    CHECK(G.dirty_at_cfg);
    CHECK_EQ(G.cfg_at_update, GMU_CFG_200MHZ);
    CHECK_EQ(fake_reg(G.gpucc, 0x1120), 0);
    CHECK_EQ(sGpuccP->get_rate(c), 200000000);
    CHECK_EQ(sGpuccP->enable(c), 0);
    CHECK_EQ(fake_reg(G.gpucc, 0x1098), 0x00004ff1);
    // other rates, and branches without a root, are refused
    CHECK_EQ(sGpuccP->set_rate(c, 100000000), -EINVAL);
    CHECK_EQ(sGccP->set_rate(gcc(GCC_GPU_MEMNOC_GFX), 200000000), -EINVAL);
}

TEST(a_root_that_never_updates_times_out)
{
    setup();
    G.stuck_reg = 0x1120;
    gcc(GCC_GPU_MEMNOC_GFX);
    CHECK_EQ(sGpuccP->set_rate(gpucc(GPUCC_CX_GMU), 200000000), -ETIMEDOUT);
}

// spec 9.1: collapse bit cleared, then the status register's bit 31
TEST(cx_gdsc_powers_on)
{
    setup();
    CHECK(domain(GPUCC_GX_GDSC) == NULL);
    CHECK_EQ(sPower->power_on(domain(GPUCC_CX_GDSC)), 0);
    CHECK_EQ(fake_reg(G.gpucc, CX_GDSCR), 0x00288000);
    CHECK_EQ(fake_reg(G.gpucc, CX_GDSC_STATUS) & GDSC_PWR_ON, GDSC_PWR_ON);
    // a second power-on finds it running
    CHECK_EQ(sPower->power_on(domain(GPUCC_CX_GDSC)), 0);
}

TEST(a_gdsc_that_never_powers_on_times_out)
{
    setup();
    G.stuck_reg = CX_GDSCR;
    CHECK_EQ(sPower->power_on(domain(GPUCC_CX_GDSC)), -ETIMEDOUT);
}

TEST_MAIN("gpucc7180",
    T(registers_for_both_sc7180_controllers),
    T(describes_the_gmu_and_smmu_clocks),
    T(memnoc_enables_through_its_branch),
    T(running_branches_are_left_alone),
    T(a_branch_that_stays_off_times_out),
    T(gmu_root_runs_at_200mhz),
    T(a_root_that_never_updates_times_out),
    T(cx_gdsc_powers_on),
    T(a_gdsc_that_never_powers_on_times_out))
