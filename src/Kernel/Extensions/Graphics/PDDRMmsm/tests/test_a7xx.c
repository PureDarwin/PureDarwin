// test_a7xx.c - the x1e80100 gpucc, gmu boot, hfi and power off against a fake gmu and gpucc
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include "test.h"

#include "../pd_msm_gpucc_x1e.c"
#include "../pd_msm_a7xx.c"
#include "../pd_msm_a7xx_gmu.c"

int pd_clk_provider_add(const char *compatible, const struct pd_clk_ops *ops, void *priv) { return (0); }
int pd_power_provider_add(const char *compatible, const struct pd_power_ops *ops, void *priv) { return (0); }

static int sStage;
int pd_msm_stage(void) { return (sStage); }

static int sGmuMaps;
int
pd_msm_smmu500_gmu_map(void *priv, u32 gmu_va, u64 phys, size_t size)
{
    sGmuMaps++;
    return (0);
}

static void dump_fault(void *priv) { }
static const struct pd_msm_iommu sIommu = { .compatible = "fake", .dump_fault = dump_fault };

enum { WIN_GPU, WIN_GMU, WIN_RSCC, WIN_PDC, WIN_CXMEM, WIN_GPUCC, WIN_GCC };

struct wr { int win; u32 off, v; };

// the fake soc around one x1-85
static struct {
    struct pd_msm_dev mdev;
    struct platform_device pdev;
    struct device_node *gpu, *gmu;
    struct fake_win *gpuw, *gmuw, *rsccw, *pdcw, *cxw, *gpuccw, *gccw;
    struct clk *clk[A7XX_NCLKS];
    bool gmu_boots, hfi_alive, hfi_bad_ack, hfi_extra_msg, oob_grants, gx_collapses, gx_on;
    u32 hfi_error;
    u32 hfi_id[32], hfi_size[32], hfi_seq[32], hfi_p0[32], hfi_p1[32];
    int nhfi;
    u32 ack_seq;
    int gx_off_access;      // gx registers touched while gx is off
    int rbbm_status_reads;
    u32 cbcr_stuck;         // a gpucc branch that does not report on
    bool gmu_rcg_stuck;     // gmu_clk_src does not take the 220 MHz update
    struct device_node *zap;
    struct wr log[8192];
    int nlog;
} F;

#define MW(word)        (((word) - A7XX_GMU_WINDOW_WORD) * 4)
#define GW(word)        ((word) * 4)

static struct a7xx_state *
st(void)
{
    return (F.mdev.gpu.gen);
}

static void
note(int win, u32 off, u32 v)
{
    if (F.nlog < (int)nitems(F.log))
        F.log[F.nlog++] = (struct wr){ win, off, v };
}

// the index of the first write of v (or any value with any) to off at or after from, else -1
static int
find_from(int from, int win, u32 off, bool any, u32 v)
{
    for (int i = from < 0 ? 0 : from; i < F.nlog; i++)
        if (F.log[i].win == win && F.log[i].off == off && (any || F.log[i].v == v))
            return (i);
    return (-1);
}

static int find_v(int win, u32 off, u32 v) { return (find_from(0, win, off, false, v)); }
static int find_any(int win, u32 off) { return (find_from(0, win, off, true, 0)); }

static int
find_last(int win, u32 off, u32 v)
{
    for (int i = F.nlog - 1; i >= 0; i--)
        if (F.log[i].win == win && F.log[i].off == off && F.log[i].v == v)
            return (i);
    return (-1);
}

static int
count_v(int win, u32 off, u32 v)
{
    int n = 0;

    for (int i = 0; i < F.nlog; i++)
        n += F.log[i].win == win && F.log[i].off == off && F.log[i].v == v;
    return (n);
}

static void
gx_set(bool on)
{
    F.gx_on = on;
    fake_reg_set(F.gmuw, MW(A7XX_GMU_SPTPRAC_PWR_CLK_STATUS), on ? 0 : 3);
    fake_reg_set(F.gmuw, MW(A7XX_GPU_GMU_CX_GMU_RPMH_POWER_STATE), on ? 0 : 3);
    fake_reg_set(F.gpuccw, X1E_GPUCC_GX_GDSCR, on ? 0x80222800 : 0x00222801);
}

static void
set_bits(struct fake_win *w, u32 off, u32 bits)
{
    fake_reg_set(w, off, fake_reg(w, off) | bits);
}

// the gmu's side of hfi: one message off queue 0, its acknowledgement on queue 1
static void
hfi_answer(void)
{
    volatile u32 *qh = hfi_qhdr(st(), 0), *q = hfi_queue(st(), 0);
    volatile u32 *ah = hfi_qhdr(st(), 1), *aq = hfi_queue(st(), 1);
    u32 r = qh[QH_READ], hdr = q[r], w = ah[QH_WRITE];
    u32 size = (hdr >> 8) & 0xff;

    if (F.nhfi < (int)nitems(F.hfi_id)) {
        F.hfi_id[F.nhfi] = hdr & 0xff;
        F.hfi_size[F.nhfi] = size;
        F.hfi_seq[F.nhfi] = hdr >> 20;
        F.hfi_p0[F.nhfi] = q[(r + 1) % HFI_QWORDS];
        F.hfi_p1[F.nhfi] = q[(r + 2) % HFI_QWORDS];
        F.nhfi++;
    }
    qh[QH_READ] = (r + round_up(size, 4)) % HFI_QWORDS;
    if (F.hfi_extra_msg) {
        // an error report from the gmu before the acknowledgement
        aq[w] = 100 | 4 << 8 | (F.ack_seq++ & 0xfff) << 20;
        aq[(w + 1) % HFI_QWORDS] = 0x1234;
        w = (w + 4) % HFI_QWORDS;
    }
    aq[w] = (hdr & 0xff) | 3 << 8 | HFI_ACK << 16 | (F.ack_seq++ & 0xfff) << 20;
    aq[(w + 1) % HFI_QWORDS] = F.hfi_bad_ack ? hdr ^ 0x100000 : hdr;
    aq[(w + 2) % HFI_QWORDS] = F.hfi_error;
    aq[(w + 3) % HFI_QWORDS] = 0;
    ah[QH_WRITE] = (w + 4) % HFI_QWORDS;
    set_bits(F.gmuw, MW(A7XX_GMU_GMU2HOST_INTR_INFO), 1);
}

static void
gmu_write_hook(struct fake_win *w, u32 off, u32 v)
{
    note(WIN_GMU, off, v);
    if (off == MW(A7XX_GMU_CM3_SYSRESET) && v == 0 && F.gmu_boots)
        fake_reg_set(w, MW(A7XX_GMU_CM3_FW_INIT_RESULT), 0x100);
    if (off == MW(A7XX_GMU_HFI_CTRL_INIT) && v == 1 && F.gmu_boots)
        fake_reg_set(w, MW(A7XX_GMU_HFI_CTRL_STATUS), 1);
    if (off == MW(A7XX_GMU_GMU2HOST_INTR_CLR))
        fake_reg_set(w, MW(A7XX_GMU_GMU2HOST_INTR_INFO),
            fake_reg(w, MW(A7XX_GMU_GMU2HOST_INTR_INFO)) & ~v);
    if (off == MW(A7XX_GMU_RSCC_CONTROL_REQ))
        fake_reg_set(F.rsccw, A7XX_RSCC_RSC_STATUS0_DRV0, v != 0 ? 0x01010006 : 0x01000006);
    if (off != MW(A7XX_GMU_HOST2GMU_INTR_SET))
        return;
    if ((v & 1) != 0 && F.hfi_alive)
        hfi_answer();
    if ((v & OOB_GPU_REQUEST) != 0 && F.oob_grants) {
        gx_set(true);
        set_bits(w, MW(A7XX_GMU_GMU2HOST_INTR_INFO), OOB_GPU_GRANTED);
    }
    if ((v & OOB_GPU_RELEASE) != 0 && F.gx_collapses)
        gx_set(false);
}

static void
gpu_write_hook(struct fake_win *w, u32 off, u32 v)
{
    note(WIN_GPU, off, v);
    if (off < GW(A7XX_GBIF_SCACHE_CNTL0) && !F.gx_on)
        F.gx_off_access++;
    if (off == GW(A7XX_GBIF_HALT))
        fake_reg_set(w, GW(A7XX_GBIF_HALT_ACK), v != 0 ? 7 : 0);
    if (off == GW(A7XX_RBBM_GBIF_HALT))
        fake_reg_set(w, GW(A7XX_RBBM_GBIF_HALT_ACK), v);
}

static bool
gpu_read_hook(struct fake_win *w, u32 off, u32 *v)
{
    if (off < GW(A7XX_GBIF_SCACHE_CNTL0) && !F.gx_on)
        F.gx_off_access++;
    if (off == GW(A7XX_RBBM_STATUS))
        F.rbbm_status_reads++;
    return (false);
}

static bool
is_cbcr(const struct cc_clk *tab, int n, u32 off)
{
    for (int i = 0; i < n; i++)
        if (tab[i].cbcr == off)
            return (true);
    return (false);
}

// branches report on once enabled, gdscs follow their collapse bit, pll1 locks, rcgs update
static void
gpucc_write_hook(struct fake_win *w, u32 off, u32 v)
{
    note(WIN_GPUCC, off, v);
    if (is_cbcr(sGpuccClocks, nitems(sGpuccClocks), off))
        fake_reg_set(w, off, (v & ~CBCR_OFF) |
            ((v & CBCR_EN) != 0 && off != F.cbcr_stuck ? 0 : CBCR_OFF));
    if (off == CX_GDSCR && (v & GDSC_COLLAPSE) == 0) {
        fake_reg_set(w, CX_GDSCR, v | GDSC_PWR_ON);
        set_bits(w, CX_GDSC_STATUS, GDSC_PWR_ON);
    }
    if (off == X1E_GPUCC_GX_GDSCR && (v & X1E_GDSC_COLLAPSE) != 0)
        fake_reg_set(w, off, v & ~X1E_GDSC_PWR_ON);
    if (off == PLL1 && (v & (1u << 14)) != 0)
        fake_reg_set(w, off, v | 1u << 13);
    if (off == PLL1 + 0x04 && v == 1)
        set_bits(w, PLL1, 0xc0000004);
    if ((off == GMU_RCG_CMD && !(F.gmu_rcg_stuck && fake_reg(w, GMU_RCG_CFG) == 0x303)) ||
        off == HUB_RCG_CMD)
        fake_reg_set(w, off, v & ~RCG_UPDATE);
}

static void
gcc_write_hook(struct fake_win *w, u32 off, u32 v)
{
    note(WIN_GCC, off, v);
    if (is_cbcr(sGccClocks, nitems(sGccClocks), off))
        fake_reg_set(w, off, (v & ~CBCR_OFF) | ((v & CBCR_EN) != 0 ? 0 : CBCR_OFF));
}

static void rscc_hook(struct fake_win *w, u32 off, u32 v) { note(WIN_RSCC, off, v); }
static void pdc_hook(struct fake_win *w, u32 off, u32 v) { note(WIN_PDC, off, v); }
static void cxmem_hook(struct fake_win *w, u32 off, u32 v) { note(WIN_CXMEM, off, v); }

// a gmu image in the spec 5.1 format: block headers are va, size, type and value
static u8 sGmuImage[512];

static size_t
gmu_block(u8 *p, u32 va, u32 size, u32 type, u32 value, const void *data)
{
    u32 h[4] = { va, size, type, value };

    memcpy(p, h, sizeof(h));
    if (size != 0)
        memcpy(p + 16, data, size);
    return (16 + round_up(size, 4));
}

static size_t
build_gmu_image(void)
{
    u8 itcm[16], mem[32];
    u32 dtcm[6] = { 0 };
    size_t n = 0;

    memset(itcm, 0x11, sizeof(itcm));
    memset(mem, 0x33, sizeof(mem));
    dtcm[1] = 0x40030011;       // GMU_CORE_FW_VERSION at gmu 0x10007fe0
    n += gmu_block(sGmuImage + n, 0x00000000, 0, 1, 0x1dc, NULL);
    n += gmu_block(sGmuImage + n, 0x60000000, 0, 7, 0x1000, NULL);
    n += gmu_block(sGmuImage + n, 0x00000000, sizeof(itcm), 0, 0, itcm);
    n += gmu_block(sGmuImage + n, 0x00004000, sizeof(mem), 0, 0, mem);
    n += gmu_block(sGmuImage + n, 0x10007fdc, sizeof(dtcm), 0, 0, dtcm);
    return (n);
}

static void
soc_bare(void)
{
    memset(&F, 0, sizeof(F));
    sGmuMaps = 0;
    sStage = 0;
    sGcc = sGpucc = NULL;
    memset(sGccCount, 0, sizeof(sGccCount));
    memset(sGpuccCount, 0, sizeof(sGpuccCount));
    sProbed = sPll1On = sGmuRcgMoved = sAuxVoteSet = false;

    F.gpu = fake_node("gpu@3d00000", "qcom,adreno-43050c01");
    F.gmu = fake_node("gmu@3d6a000", "qcom,adreno-gmu-x185.1");
    fake_phandle(F.gpu, "qcom,gmu", F.gmu, 0);
    F.zap = fake_node("zap-shader", NULL);
    F.zap->firmware_name = ZAP_83ED;
    fake_node_child(F.gpu, F.zap);
    F.gpuw = fake_node_win(F.gpu, 0x40000);
    F.gpuw->on_write = gpu_write_hook;
    F.gpuw->on_read = gpu_read_hook;
    F.cxw = fake_node_win(F.gpu, 0x1000);
    F.cxw->on_write = cxmem_hook;
    F.gmuw = fake_node_win(F.gmu, 0x35000);
    F.gmuw->on_write = gmu_write_hook;
    F.rsccw = fake_node_win(F.gmu, 0x10000);
    F.rsccw->on_write = rscc_hook;
    F.pdcw = fake_node_win(F.gmu, 0x10000);
    F.pdcw->on_write = pdc_hook;
    // the clock-names order of the gmu node (spec 2)
    static const int dt[] = { A7XX_CLK_AHB, A7XX_CLK_GMU, A7XX_CLK_CXO, A7XX_CLK_AXI,
        A7XX_CLK_MEMNOC, A7XX_CLK_HUB, A7XX_CLK_DEMET };
    for (int i = 0; i < (int)nitems(dt); i++)
        F.clk[dt[i]] = fake_node_clock(F.gmu, sClockNames[dt[i]]);
    F.gpuccw = fake_win_new("gpucc", 0xa000);
    F.gpuccw->on_write = gpucc_write_hook;
    F.gccw = fake_win_new("gcc", 0x200000);
    F.gccw->on_write = gcc_write_hook;
    sGpucc = F.gpuccw->mem;
    fake_reg_set(F.gpuccw, CX_GDSCR, 0xf822f800);         // the smmu attach turned cx on
    sGcc = F.gccw->mem;

    F.pdev.dev.of_node = F.gpu;
    F.mdev.pdev = &F.pdev;
    F.mdev.gpu.mmio = F.gpuw->mem;
    F.mdev.gpu.iommu = &sIommu;
    F.gmu_boots = F.hfi_alive = F.oob_grants = F.gx_collapses = true;
    gx_set(false);
}

static void
soc(void)
{
    soc_bare();
    fake_firmware(GMU_FIRMWARE, sGmuImage, build_gmu_image());
}

static int
clocks_on(void)
{
    int n = 0;

    for (int i = 0; i < A7XX_NCLKS; i++)
        n += F.clk[i]->enables;
    return (n);
}

static int
hfi_index(u32 id)
{
    for (int i = 0; i < F.nhfi; i++)
        if (F.hfi_id[i] == id)
            return (i);
    return (-1);
}

// spec 5.2 and 5.6 in order, gx up, then 5.8 and 4.5: the open fails, as no cp starts yet
TEST(start_boots_gmu_in_spec_order)
{
    soc();
    CHECK_EQ(a7xx_init(&F.mdev), 0);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);

    // rscc and pdc before the gmu boot
    CHECK_EQ(fake_reg(F.rsccw, 0x048), 0x80000021);
    CHECK_EQ(fake_reg(F.rsccw, A7XX_RSCC_SEQ_MEM_0_DRV0 + 0x10), 0x0020edad);
    CHECK_EQ(fake_reg(F.pdcw, A7XX_PDC_GPU_ENABLE_PDC), 0x80000001);
    int rscc = find_v(WIN_PDC, A7XX_PDC_GPU_ENABLE_PDC, 0x80000001);
    int boot = find_v(WIN_GMU, MW(A7XX_GMU_AO_HOST_INTERRUPT_MASK), 0xffffffd6);
    CHECK(rscc >= 0 && boot > rscc);

    int cxmem = find_v(WIN_CXMEM, A7XX_CX_MEM_0E4, 1);
    int qtbl = find_v(WIN_GMU, MW(A7XX_GMU_HFI_QTBL_ADDR), 0x60008000);
    int fence = find_v(WIN_GMU, MW(A7XX_GMU_AHB_FENCE_RANGE_0), 0x80c808a0);
    int gen10 = find_v(WIN_GMU, MW(A7XX_GMU_GENERAL_10), 0x07050001);
    int gen8 = find_v(WIN_GMU, MW(A7XX_GMU_GENERAL_8), 0x60004003);
    int qsb = find_v(WIN_GPU, GW(A7XX_GBIF_QSB_SIDE0 + 3), 0x00071620);
    int reset1 = find_v(WIN_GMU, MW(A7XX_GMU_CM3_SYSRESET), 1);
    int gen9 = find_v(WIN_GMU, MW(A7XX_GMU_GENERAL_9), 0);
    int reset0 = find_v(WIN_GMU, MW(A7XX_GMU_CM3_SYSRESET), 0);
    int hfiinit = find_v(WIN_GMU, MW(A7XX_GMU_HFI_CTRL_INIT), 1);
    int mask = find_v(WIN_GMU, MW(A7XX_GMU_GMU2HOST_INTR_MASK), 0xff7fffff);
    int scache = find_v(WIN_GPU, GW(A7XX_GBIF_SCACHE_CNTL0), 0x2500);
    int oob = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_REQUEST);
    int release = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE);
    int halt = find_v(WIN_GPU, GW(A7XX_GBIF_HALT), 1);
    int rsccreq = find_v(WIN_GMU, MW(A7XX_GMU_RSCC_CONTROL_REQ), 1);
    int lastreset = find_last(WIN_GMU, MW(A7XX_GMU_CM3_SYSRESET), 1);
    CHECK(boot < cxmem && cxmem < qtbl && qtbl < fence && fence < gen10 && gen10 < gen8);
    CHECK(gen8 < qsb && qsb < reset1 && reset1 < gen9 && gen9 < reset0 && reset0 < hfiinit);
    CHECK(hfiinit < mask && mask < scache && scache < oob && oob < release);
    CHECK(release < halt && halt < lastreset && lastreset < rsccreq);
    CHECK_EQ(fake_reg(F.gmuw, MW(A7XX_GMU_CM3_CFG)), 0x4052);
    CHECK_EQ(fake_reg(F.gpuw, GW(A7XX_GBIF_SCACHE_CNTL1)), 0x1294a529);

    // gx was read only while the oob held it on
    CHECK_EQ(F.rbbm_status_reads, 1);
    CHECK_EQ(F.gx_off_access, 0);
    // every gmu clock is off again, and the gx gdsc was left to the gmu
    CHECK_EQ(clocks_on(), 0);
    CHECK_EQ(find_any(WIN_GPUCC, X1E_GPUCC_GX_GDSCR), -1);
    CHECK(!st()->hfi_up);
}

// the tcm windows are written only after the interrupt and cx_mem setup (spec 5.2 steps 1, 2, 2a)
TEST(tcm_copy_follows_interrupt_and_cx_mem_setup)
{
    soc();
    a7xx_init(&F.mdev);
    a7xx_start(&F.mdev);

    int tcm = -1;
    for (int i = 0; i < F.nlog && tcm < 0; i++)
        if (F.log[i].win == WIN_GMU && F.log[i].off >= MW(A7XX_GMU_CM3_ITCM_START) &&
            F.log[i].off < MW(A7XX_GMU_CM3_DTCM_START) + 0x4000)
            tcm = i;
    int clr = find_v(WIN_GMU, MW(A7XX_GMU_AO_HOST_INTERRUPT_CLR), 0xffffffff);
    int mask = find_v(WIN_GMU, MW(A7XX_GMU_AO_HOST_INTERRUPT_MASK), 0xffffffd6);
    int next = find_v(WIN_GMU, MW(A7XX_GPU_GMU_CX_GMU_CX_FALNEXT_INTF), 1);
    int fal = find_v(WIN_GMU, MW(A7XX_GPU_GMU_CX_GMU_CX_FAL_INTF), 1);
    int cxmem = find_v(WIN_CXMEM, A7XX_CX_MEM_0E4, 1);
    int fwres = find_v(WIN_GMU, MW(A7XX_GMU_CM3_FW_INIT_RESULT), 0);

    CHECK(tcm >= 0);
    CHECK(clr >= 0 && clr < mask && mask < next && next < fal);
    CHECK(fal < cxmem && cxmem < tcm);
    CHECK(tcm < fwres);
    CHECK_EQ(count_v(WIN_GMU, MW(A7XX_GMU_AO_HOST_INTERRUPT_CLR), 0xffffffff), 1);
    CHECK_EQ(count_v(WIN_CXMEM, A7XX_CX_MEM_0E4, 1), 1);
}

// the real clock ops under the gmu power-up and power off. gcc+0x52000 starts as given
static void
vote_run(u32 start, int *first_set, int *first_gmu, int *tcm, int *last_branch, int *clear)
{
    soc();
    fake_reg_set(F.gccw, 0x71010, 0x80000002);
    fake_reg_set(F.gccw, 0x71018, 0x82000000);
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, start);
    static const struct { int clk; const struct cc_clk *c; } map[] = {
        { A7XX_CLK_AHB, &sGpuccClocks[0] }, { A7XX_CLK_GMU, &sGpuccClocks[1] },
        { A7XX_CLK_CXO, &sGpuccClocks[2] }, { A7XX_CLK_DEMET, &sGpuccClocks[3] },
        { A7XX_CLK_HUB, &sGpuccClocks[5] }, { A7XX_CLK_MEMNOC, &sGccClocks[0] },
        { A7XX_CLK_AXI, &sGccClocks[2] },
    };
    for (int i = 0; i < (int)nitems(map); i++) {
        F.clk[map[i].clk]->hw = (void *)map[i].c;
        F.clk[map[i].clk]->hw_on = cc_enable;
        F.clk[map[i].clk]->hw_off = cc_disable;
        F.clk[map[i].clk]->hw_rate = cc_set_rate;
    }
    a7xx_init(&F.mdev);
    a7xx_start(&F.mdev);

    *first_set = *first_gmu = *tcm = *clear = -1;
    for (int i = 0; i < F.nlog; i++) {
        if (F.log[i].win == WIN_GCC && F.log[i].off == GCC_GPLL0_VOTE) {
            if ((F.log[i].v & GPLL0_VOTE_GPU_AUX) != 0 && *first_set < 0 && i > *last_branch)
                *first_set = i;
            if ((F.log[i].v & GPLL0_VOTE_GPU_AUX) == 0 && *clear < 0 && *first_set < 0 && start & GPLL0_VOTE_GPU_AUX)
                *clear = i;
        }
        if (F.log[i].win == WIN_GMU && *first_gmu < 0)
            *first_gmu = i;
        if (F.log[i].win == WIN_GMU && *tcm < 0 && F.log[i].off >= MW(A7XX_GMU_CM3_ITCM_START) &&
            F.log[i].off < MW(A7XX_GMU_CM3_DTCM_START) + 0x4000)
            *tcm = i;
    }
}

// spec 4.4: all gmu branches on, then bit 20 set only if it was clear, then the first gmu window write
TEST(gpll0_bit20_follows_gmu_clocks_and_precedes_gmu_access)
{
    for (int pass = 0; pass < 2; pass++) {
        u32 start = pass == 0 ? 0x00e0657b : 0x00f0657b;
        int set, gmu, tcm, clear, last = 0;

        // the last gmu branch write needs the log, so run once to find it
        int dummy = -1;
        vote_run(start, &dummy, &gmu, &tcm, &last, &clear);
        static const struct { int win; u32 off; } br[] = {
            { WIN_GPUCC, 0x913c }, { WIN_GPUCC, 0x9144 }, { WIN_GPUCC, 0x900c },
            { WIN_GPUCC, 0x9148 }, { WIN_GCC, 0x7115c },
        };
        for (int i = 0; i < (int)nitems(br); i++) {
            int n = find_any(br[i].win, br[i].off);
            CHECK(n >= 0);
            if (n > last)
                last = n;
        }
        vote_run(start, &set, &gmu, &tcm, &last, &clear);
        if (pass == 1) {
            // bit 20 was set before: no write to the register changes it
            for (int i = 0; i < F.nlog; i++)
                if (F.log[i].win == WIN_GCC && F.log[i].off == GCC_GPLL0_VOTE)
                    CHECK(F.log[i].v & GPLL0_VOTE_GPU_AUX);
        } else {
            CHECK(set > last);
            CHECK(set < gmu);
            CHECK(set < tcm);
        }
        // power off: the register goes back to the start state
        CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE) & GPLL0_VOTE_GPU_AUX, start & GPLL0_VOTE_GPU_AUX);
    }
}

// bit 20 already set: no write changes it, and power off leaves it
TEST(gpll0_bit20_set_stays_set)
{
    soc();
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00f0e57b);
    pd_msm_gpucc_x1e_gmu_vote(true);
    for (int i = 0; i < F.nlog; i++)
        if (F.log[i].win == WIN_GCC && F.log[i].off == GCC_GPLL0_VOTE)
            CHECK(F.log[i].v & GPLL0_VOTE_GPU_AUX);
    pd_msm_gpucc_x1e_gmu_vote(false);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0e57b);
    for (int i = 0; i < F.nlog; i++)
        if (F.log[i].win == WIN_GCC && F.log[i].off == GCC_GPLL0_VOTE)
            CHECK(F.log[i].v & GPLL0_VOTE_GPU_AUX);
}

// bit 20 clear: power up sets it once, power off clears it
TEST(gpll0_bit20_clear_is_set_then_cleared)
{
    soc();
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00e0e57b);
    pd_msm_gpucc_x1e_gmu_vote(true);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0e57b);
    CHECK_EQ(count_v(WIN_GCC, GCC_GPLL0_VOTE, 0x00f0e57b), 1);
    pd_msm_gpucc_x1e_gmu_vote(false);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00e0e57b);
}

// a block whose size is not a multiple of 4 lands as whole words, the tail zero padded
TEST(gmu_image_pads_short_block)
{
    u8 full[8], part[6];
    size_t n = 0;

    memset(full, 0xff, sizeof(full));
    memset(part, 0x55, sizeof(part));
    soc();
    n += gmu_block(sGmuImage + n, 0x00004000, sizeof(full), 0, 0, full);
    n += gmu_block(sGmuImage + n, 0x00004000, sizeof(part), 0, 0, part);
    a7xx_init(&F.mdev);
    struct firmware fw = { n, sGmuImage };

    CHECK_EQ(a7xx_gmu_load(&F.mdev, &fw), 0);
    volatile u32 *w = (volatile u32 *)gmu_mem_at(st(), 0x4000, 8)->cpu;
    CHECK_EQ(w[0], 0x55555555);
    CHECK_EQ(w[1], 0x00005555);
}

// a block at a gmu address that is not 4-byte aligned is refused before any store
TEST(gmu_image_rejects_unaligned_block)
{
    u8 data[8] = { 1, 2, 3, 4, 5, 6, 7, 8 };
    size_t n;

    soc();
    n = gmu_block(sGmuImage, 0x00004002, sizeof(data), 0, 0, data);
    a7xx_init(&F.mdev);
    struct firmware fw = { n, sGmuImage };

    CHECK_EQ(a7xx_gmu_load(&F.mdev, &fw), -EINVAL);
    CHECK_EQ(*(volatile u32 *)gmu_mem_at(st(), 0x4000, 8)->cpu, 0);
}

// a failure after the setup and before the copy completes still powers off
TEST(image_failure_after_setup_powers_off)
{
    soc_bare();
    static u8 img[32];
    u32 h[4] = { 0, 0x1000, 0, 0 };
    memcpy(img, h, sizeof(h));
    fake_firmware(GMU_FIRMWARE, img, sizeof(img));
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -EINVAL);
    CHECK(find_v(WIN_CXMEM, A7XX_CX_MEM_0E4, 1) >= 0);
    CHECK_EQ(clocks_on(), 0);
}

TEST(hfi_messages_match_spec)
{
    static const u32 ids[] = { 4, 3, 11, 7, 11, 14, 10, 30, 33 };
    static const u32 sizes[] = { 59, 160, 4, 37, 4, 2, 1, 4, 3 };

    soc();
    a7xx_init(&F.mdev);
    a7xx_start(&F.mdev);
    CHECK_EQ(F.nhfi, (int)nitems(ids));
    for (int i = 0; i < (int)nitems(ids) && i < F.nhfi; i++) {
        CHECK_EQ(F.hfi_id[i], ids[i]);
        CHECK_EQ(F.hfi_size[i], sizes[i]);
        CHECK_EQ(F.hfi_seq[i], i);
    }
    CHECK_EQ(F.hfi_p0[0], 12);              // num_gpu_levels
    CHECK_EQ(F.hfi_p1[0], 3);               // num_gmu_levels
    CHECK_EQ(F.hfi_p0[1], 9);               // bw_level_num
    CHECK_EQ(F.hfi_p0[2], 0xc);
    CHECK_EQ(F.hfi_p1[3], 0xffe);
    CHECK_EQ(F.hfi_p0[4], 0x9);
    CHECK_EQ(F.hfi_p0[7], 1);               // ack_type
    CHECK_EQ(F.hfi_p1[7], 1);               // freq level 1
    CHECK_EQ(F.hfi_p0[8], 0);               // slumber bw and freq
    CHECK_EQ(F.hfi_p1[8], 0);
    // the queue table (spec 5.4)
    volatile u32 *t = hfi_at(st(), HFI_TABLE);
    CHECK_EQ(t[1], 168);
    CHECK_EQ(t[4], 3);
    CHECK_EQ(t[5], 3);
    CHECK_EQ(hfi_qhdr(st(), 2)[1], 0x6000b000);
    CHECK_EQ(hfi_qhdr(st(), 2)[2], 0xa02);
    // the slumber goes after the oob is handed back
    CHECK(hfi_index(33) > hfi_index(30));
}

// the acknowledgement is found past another message from the gmu
TEST(hfi_ack_after_other_message_is_accepted)
{
    soc();
    a7xx_init(&F.mdev);
    F.hfi_extra_msg = true;
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(F.nhfi, 9);
}

static void
check_forced_off(void)
{
    CHECK_EQ(clocks_on(), 0);
    CHECK(find_v(WIN_GMU, MW(A7XX_GMU_AHB_FENCE_STATUS_CLR), 7) >= 0);
    CHECK(find_last(WIN_GMU, MW(A7XX_GMU_CM3_SYSRESET), 1) >
        find_v(WIN_GMU, MW(A7XX_GMU_AHB_FENCE_STATUS_CLR), 7));
    CHECK_EQ(hfi_index(33), -1);
}

TEST(hfi_wrong_ack_fails_and_forces_off)
{
    soc();
    a7xx_init(&F.mdev);
    F.hfi_bad_ack = true;
    CHECK_EQ(a7xx_start(&F.mdev), -EIO);
    CHECK_EQ(F.nhfi, 1);
    check_forced_off();
    CHECK_EQ(find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_REQUEST), -1);
}

TEST(hfi_error_word_fails)
{
    soc();
    a7xx_init(&F.mdev);
    F.hfi_error = 5;
    CHECK_EQ(a7xx_start(&F.mdev), -EIO);
    check_forced_off();
}

TEST(hfi_silent_gmu_times_out)
{
    soc();
    a7xx_init(&F.mdev);
    F.hfi_alive = false;
    CHECK_EQ(a7xx_start(&F.mdev), -ETIMEDOUT);
    check_forced_off();
}

TEST(gmu_that_never_boots_forces_off)
{
    soc();
    a7xx_init(&F.mdev);
    F.gmu_boots = false;
    CHECK_EQ(a7xx_start(&F.mdev), -ETIMEDOUT);
    CHECK_EQ(find_any(WIN_GMU, MW(A7XX_GMU_HFI_CTRL_INIT)), -1);
    CHECK_EQ(find_any(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET)), -1);
    CHECK_EQ(F.gx_off_access, 0);
    check_forced_off();
}

// hfi is up, so the gmu is told to slumber, and gx was never touched
TEST(oob_not_granted_slumbers)
{
    soc();
    a7xx_init(&F.mdev);
    F.oob_grants = false;
    CHECK_EQ(a7xx_start(&F.mdev), -ETIMEDOUT);
    CHECK(hfi_index(33) >= 0);
    CHECK_EQ(F.gx_off_access, 0);
    CHECK_EQ(F.rbbm_status_reads, 0);
    CHECK_EQ(clocks_on(), 0);
}

// gx stays on after the oob is handed back: spec 5.8 step 1 gives up, then the forced path
TEST(gx_that_stays_on_is_forced_off)
{
    soc();
    a7xx_init(&F.mdev);
    F.gx_collapses = false;
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    check_forced_off();
    CHECK(find_v(WIN_GPU, GW(A7XX_RBBM_SW_RESET_CMD), 1) >= 0);
    CHECK(find_any(WIN_GPUCC, X1E_GPUCC_GX_GDSCR) >= 0);
    CHECK_EQ(fake_reg(F.gpuccw, X1E_GPUCC_GX_GDSCR) & X1E_GDSC_PWR_ON, 0);
    CHECK_EQ(F.gx_off_access, 0);
}

TEST(stage_1_stops_after_gx_up)
{
    soc();
    sStage = 1;
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(F.rbbm_status_reads, 1);
    CHECK_EQ(count_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE), 1);
    CHECK_EQ(clocks_on(), 0);
}

// a second open does not run the gmu again
TEST(start_runs_once)
{
    soc();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    int n = F.nlog;
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(F.nlog, n);
}

TEST(missing_firmware_touches_nothing)
{
    soc_bare();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENOENT);
    CHECK_EQ(F.nlog, 0);
    CHECK_EQ(clocks_on(), 0);
}

static int
writes_to(int win)
{
    int n = 0;

    for (int i = 0; i < F.nlog; i++)
        n += F.log[i].win == win;
    return (n);
}

// a failure in a7xx_gmu_power: what came on goes off, and the gmu and gbif are not touched
static void
check_unclocked_off(void)
{
    CHECK_EQ(clocks_on(), 0);
    CHECK_EQ(writes_to(WIN_GMU), 0);
    CHECK_EQ(writes_to(WIN_GPU), 0);
    CHECK(!st()->gmu_rate && !st()->gmu_clocked);
}

// the gmu rate was set, the cx_gmu and cxo branches came on, axi did not
TEST(clock_failure_powers_off)
{
    soc();
    a7xx_init(&F.mdev);
    F.clk[A7XX_CLK_AXI]->fail = -ETIMEDOUT;
    CHECK_EQ(a7xx_start(&F.mdev), -ETIMEDOUT);
    check_unclocked_off();
    CHECK_EQ(F.clk[A7XX_CLK_GMU]->rate, 19200000);
}

// memnoc fails before the rscc and the gmu rate, the hub rate fails before the gmu rate
TEST(clock_failure_before_gmu_branches)
{
    soc();
    a7xx_init(&F.mdev);
    F.clk[A7XX_CLK_MEMNOC]->fail = -ETIMEDOUT;
    CHECK_EQ(a7xx_start(&F.mdev), -ETIMEDOUT);
    check_unclocked_off();
    CHECK_EQ(writes_to(WIN_RSCC), 0);
    CHECK_EQ(F.clk[A7XX_CLK_GMU]->rate, 0);

    soc();
    a7xx_init(&F.mdev);
    F.clk[A7XX_CLK_HUB]->fail = -ETIMEDOUT;
    CHECK_EQ(a7xx_start(&F.mdev), -ETIMEDOUT);
    check_unclocked_off();
    CHECK_EQ(F.clk[A7XX_CLK_GMU]->rate, 0);
}

TEST(cx_gdsc_off_fails_start)
{
    soc();
    a7xx_init(&F.mdev);
    fake_reg_set(F.gpuccw, CX_GDSCR, 0x0022f801);
    CHECK_EQ(a7xx_start(&F.mdev), -EIO);
    CHECK_EQ(F.nlog, 0);
    CHECK_EQ(clocks_on(), 0);
}

// spec 2: the tables are for the 83ED's bin. another board, or no zap-shader name, does not start
TEST(board_gate)
{
    soc();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(F.nhfi, 9);
    CHECK_EQ(F.hfi_p0[0], 12);

    soc();
    F.zap->firmware_name = "qcom/x1e80100/OTHER/0000/qcdxkmsuc8380.mbn";
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(F.nlog, 0);
    CHECK_EQ(F.nhfi, 0);
    CHECK_EQ(clocks_on(), 0);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);

    soc();
    F.zap->firmware_name = NULL;
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(F.nlog, 0);
}

TEST(init_failure_frees_state)
{
    soc();
    F.gmu->nclocks = 3;
    CHECK_EQ(a7xx_init(&F.mdev), -ENODEV);
    CHECK(F.mdev.gpu.gen == NULL);
}

TEST(gmu_image_places_blocks)
{
    soc();
    a7xx_init(&F.mdev);
    struct firmware fw = { build_gmu_image(), sGmuImage };

    CHECK_EQ(a7xx_gmu_load(&F.mdev, &fw), 0);
    CHECK_EQ(fake_reg(F.gmuw, MW(A7XX_GMU_CM3_ITCM_START)), 0x11111111);
    CHECK_EQ(fake_reg(F.gmuw, MW(A7XX_GMU_CORE_FW_VERSION)), 0x40030011);
    CHECK_EQ(*(u8 *)gmu_mem_at(st(), 0x4000, 32)->cpu, 0x33);
    CHECK(st()->hfi != NULL && st()->hfi->gmu_va <= HFI_TABLE);
    CHECK(gmu_mem_at(st(), 0x00004000, 0xffc000) != NULL || st()->nmem > 4);
    CHECK(gmu_mem_at(st(), 0x60400000, 0x7000) != NULL);
    CHECK_EQ(sGmuMaps, st()->nmem);
}

TEST(gmu_image_rejects_truncated_block)
{
    soc();
    a7xx_init(&F.mdev);
    u8 img[32] = { 0 };
    u32 h[4] = { 0, 0x1000, 0, 0 };
    memcpy(img, h, sizeof(h));
    struct firmware fw = { sizeof(img), img };

    CHECK_EQ(a7xx_gmu_load(&F.mdev, &fw), -EINVAL);
}

// gpucc: cx on and the smmu's clocks in their dt order (spec 4.2, 4.3)
TEST(gpucc_cx_power_on_matches_spec)
{
    soc();
    fake_reg_set(F.gpuccw, CX_GDSCR, 0x0022f801);
    fake_reg_set(F.gccw, 0x71010, 0x80000002);
    fake_reg_set(F.gccw, 0x71018, 0x82000000);
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00e0657b);
    CHECK_EQ(gdsc_on(&sGpucc), 0);
    CHECK_EQ(fake_reg(F.gpuccw, CX_GDSCR) & 1, 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1), 0x104);
    CHECK_EQ(fake_reg(F.gpuccw, 0x04), 0x29);
    CHECK(find_any(WIN_GPUCC, PLL1) < find_any(WIN_GPUCC, CX_GDSCR));
    CHECK_EQ(cc_enable((void *)&sGpuccClocks[4]), 0);      // hlos1 vote
    CHECK_EQ(cc_enable((void *)&sGccClocks[0]), 0);        // memnoc
    CHECK_EQ(cc_enable((void *)&sGccClocks[1]), 0);        // snoc dvm
    CHECK_EQ(cc_enable((void *)&sGpuccClocks[0]), 0);      // ahb
    CHECK_EQ(fake_reg(F.gpuccw, 0x7000), 0x1);
    CHECK_EQ(find_v(WIN_GCC, 0x71010, 0x80000003), find_any(WIN_GCC, 0x71010));
    CHECK_EQ(find_v(WIN_GCC, 0x71018, 0x82000001), find_any(WIN_GCC, 0x71018));
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00e0e57b);
    CHECK(find_any(WIN_GCC, GCC_GPLL0_VOTE) < find_any(WIN_GPUCC, 0x911c));
    CHECK_EQ(fake_reg(F.gpuccw, 0x911c), 0x1);
    // a second gdsc_on leaves pll and gdsc alone
    int n = F.nlog;
    CHECK_EQ(gdsc_on(&sGpucc), 0);
    CHECK_EQ(F.nlog, n);
}

// spec 4.4 and 4.5 steps 4 and 5
TEST(gpucc_gmu_clocks_match_spec)
{
    const struct cc_clk *gmu = &sGpuccClocks[1], *hub = &sGpuccClocks[5];

    soc();
    fake_reg_set(F.gpuccw, PLL1, 0x4);
    CHECK_EQ(cc_set_rate((void *)hub, 200000000), 0);
    CHECK_EQ(fake_reg(F.gpuccw, HUB_RCG_CFG), 0x505);
    CHECK(find_v(WIN_GPUCC, HUB_RCG_CMD, 0x11) > find_v(WIN_GPUCC, HUB_RCG_CFG, 0x505));
    CHECK_EQ(cc_get_rate((void *)hub), 200000000);
    CHECK_EQ(cc_set_rate((void *)gmu, 220000000), 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1 + 0x14), 0xeaab);
    CHECK(find_v(WIN_GPUCC, PLL1, 0x4004) >= 0);
    CHECK(find_v(WIN_GPUCC, PLL1, 0x2004) > find_v(WIN_GPUCC, PLL1, 0x4004));
    CHECK_EQ(fake_reg(F.gpuccw, PLL1 + 0x04), 1);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1 + 0x18), 7);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1) & 1, 1);
    CHECK_EQ(fake_reg(F.gpuccw, GMU_RCG_CFG), 0x303);
    CHECK_EQ(cc_get_rate((void *)gmu), 220000000);
    CHECK_EQ(cc_enable((void *)gmu), 0);
    CHECK_EQ(fake_reg(F.gpuccw, 0x913c) & 1, 1);
    cc_disable((void *)gmu);
    CHECK_EQ(fake_reg(F.gpuccw, GMU_RCG_CFG), 0);
    CHECK_EQ(fake_reg(F.gpuccw, GMU_RCG_CMD), 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1) & 1, 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1 + 0x18), 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1 + 0x04), 0);
    CHECK_EQ(cc_set_rate((void *)gmu, 300000000), -EINVAL);
}

// the smmu and the gmu both hold memnoc: the branch stays on until both let go
TEST(gpucc_shared_branch_counts)
{
    const struct cc_clk *memnoc = &sGccClocks[0];

    soc();
    CHECK_EQ(cc_enable((void *)memnoc), 0);
    CHECK_EQ(cc_enable((void *)memnoc), 0);
    cc_disable((void *)memnoc);
    CHECK_EQ(fake_reg(F.gccw, 0x71010) & 1, 1);
    cc_disable((void *)memnoc);
    CHECK_EQ(fake_reg(F.gccw, 0x71010) & 1, 0);
    cc_disable((void *)memnoc);
    CHECK_EQ(sGccCount[0], 0);
}

// spec 4.2: gmu_clk_src is parked at probe, after pll1 and before cx comes on
TEST(gpucc_probe_parks_gmu_rcg)
{
    soc();
    fake_reg_set(F.gpuccw, CX_GDSCR, 0x0022f801);
    fake_reg_set(F.gpuccw, GMU_RCG_CMD, 0x80000000);
    fake_reg_set(F.gpuccw, GMU_RCG_CFG, 0x303);
    CHECK_EQ(gdsc_on(&sGpucc), 0);
    int pll = find_v(WIN_GPUCC, PLL1, 0x104);
    int root = find_v(WIN_GPUCC, GMU_RCG_CMD, 0x80000002);
    int cfg = find_v(WIN_GPUCC, GMU_RCG_CFG, 0);
    int upd = find_v(WIN_GPUCC, GMU_RCG_CMD, 0x13);
    int zero = find_last(WIN_GPUCC, GMU_RCG_CMD, 0);
    CHECK(pll >= 0 && pll < root && root < cfg && cfg < upd && upd < zero);
    CHECK(zero < find_any(WIN_GPUCC, CX_GDSCR));
}

// a branch that does not report on: its enable bit and the gpll0 vote go back
TEST(gpucc_enable_timeout_undoes)
{
    const struct cc_clk *ahb = &sGpuccClocks[0];

    soc();
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00e0657b);
    F.cbcr_stuck = ahb->cbcr;
    CHECK_EQ(cc_enable((void *)ahb), -ETIMEDOUT);
    CHECK_EQ(fake_reg(F.gpuccw, ahb->cbcr) & CBCR_EN, 0);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00e0657b);
    CHECK_EQ(sGpuccCount[0], 0);
    // a vote that was already set stays set
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00f0e57b);
    CHECK_EQ(cc_enable((void *)ahb), -ETIMEDOUT);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0e57b);
    // bit 20 set before and bit 15 clear: only bit 15 is set and cleared
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00f0657b);
    CHECK_EQ(cc_enable((void *)ahb), -ETIMEDOUT);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0657b);
}

// the ahb branch votes bit 15 only, and a second user keeps the vote until the last disable
TEST(gpucc_ahb_vote_is_bit_15_only)
{
    const struct cc_clk *ahb = &sGpuccClocks[0];

    soc();
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00f0657b);
    CHECK_EQ(cc_enable((void *)ahb), 0);
    CHECK_EQ(cc_enable((void *)ahb), 0);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0e57b);
    cc_disable((void *)ahb);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0e57b);
    cc_disable((void *)ahb);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0657b);

    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00e0657b);
    CHECK_EQ(cc_enable((void *)ahb), 0);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00e0e57b);
    cc_disable((void *)ahb);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00e0657b);
}

// bit 20 is set only if it was clear, and power off clears only a bit that the power up set
TEST(gmu_vote_undo_follows_start_state)
{
    soc();
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00e0e57b);
    pd_msm_gpucc_x1e_gmu_vote(true);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0e57b);
    CHECK_EQ(count_v(WIN_GCC, GCC_GPLL0_VOTE, 0x00e0e57b), 0);
    pd_msm_gpucc_x1e_gmu_vote(false);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00e0e57b);

    soc();
    fake_reg_set(F.gccw, GCC_GPLL0_VOTE, 0x00f0e57b);
    pd_msm_gpucc_x1e_gmu_vote(true);
    CHECK_EQ(count_v(WIN_GCC, GCC_GPLL0_VOTE, 0x00e0e57b), 0);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0e57b);
    pd_msm_gpucc_x1e_gmu_vote(false);
    CHECK_EQ(fake_reg(F.gccw, GCC_GPLL0_VOTE), 0x00f0e57b);
}

// gmu_clk_src does not update: pll1 goes off again. a rate with no branch on is undone at 19.2 MHz
TEST(gpucc_gmu_rate_failure_undoes)
{
    const struct cc_clk *gmu = &sGpuccClocks[1];

    soc();
    fake_reg_set(F.gpuccw, PLL1, 0x4);
    F.gmu_rcg_stuck = true;
    CHECK_EQ(cc_set_rate((void *)gmu, 220000000), -ETIMEDOUT);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1) & 1, 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1 + 0x04), 0);
    CHECK_EQ(fake_reg(F.gpuccw, GMU_RCG_CFG), 0);

    F.gmu_rcg_stuck = false;
    CHECK_EQ(cc_set_rate((void *)gmu, 220000000), 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1) & 1, 1);
    CHECK_EQ(cc_set_rate((void *)gmu, 19200000), 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1) & 1, 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1 + 0x18), 0);
    CHECK_EQ(fake_reg(F.gpuccw, GMU_RCG_CFG), 0);
    CHECK_EQ(cc_get_rate((void *)gmu), 19200000);
    // nothing is left to undo
    int n = F.nlog;
    CHECK_EQ(cc_set_rate((void *)gmu, 19200000), 0);
    CHECK_EQ(F.nlog, n);

    // pll1 that was on before stays on
    soc();
    fake_reg_set(F.gpuccw, PLL1, 0xc0000005);
    CHECK_EQ(cc_set_rate((void *)gmu, 220000000), 0);
    CHECK_EQ(cc_set_rate((void *)gmu, 19200000), 0);
    CHECK_EQ(fake_reg(F.gpuccw, PLL1) & 1, 1);
    CHECK_EQ(fake_reg(F.gpuccw, GMU_RCG_CFG), 0);
}

TEST_MAIN("a7xx",
    T(start_boots_gmu_in_spec_order),
    T(tcm_copy_follows_interrupt_and_cx_mem_setup),
    T(image_failure_after_setup_powers_off),
    T(hfi_messages_match_spec),
    T(hfi_ack_after_other_message_is_accepted),
    T(hfi_wrong_ack_fails_and_forces_off),
    T(hfi_error_word_fails),
    T(hfi_silent_gmu_times_out),
    T(gmu_that_never_boots_forces_off),
    T(oob_not_granted_slumbers),
    T(gx_that_stays_on_is_forced_off),
    T(stage_1_stops_after_gx_up),
    T(start_runs_once),
    T(missing_firmware_touches_nothing),
    T(clock_failure_powers_off),
    T(clock_failure_before_gmu_branches),
    T(cx_gdsc_off_fails_start),
    T(board_gate),
    T(init_failure_frees_state),
    T(gmu_image_places_blocks),
    T(gmu_image_rejects_truncated_block),
    T(gpucc_cx_power_on_matches_spec),
    T(gpucc_gmu_clocks_match_spec),
    T(gpucc_shared_branch_counts),
    T(gpucc_probe_parks_gmu_rcg),
    T(gpucc_enable_timeout_undoes),
    T(gpucc_ahb_vote_is_bit_15_only),
    T(gmu_vote_undo_follows_start_state),
    T(gpll0_bit20_set_stays_set),
    T(gpll0_bit20_clear_is_set_then_cleared),
    T(gmu_image_pads_short_block),
    T(gmu_image_rejects_unaligned_block),
    T(gpll0_bit20_follows_gmu_clocks_and_precedes_gmu_access),
    T(gpucc_gmu_rate_failure_undoes))
