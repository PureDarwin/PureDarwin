// test_a618.c - the a618's gmu, rscc and pdc, gpu oob and register init against a fake sc7180,
// checked against what the duet 3 wrote [a618 spec]
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include "test.h"

static int pdos_wait_lock(void) { return (0); }
static void pdos_wait_unlock(int state) { }
static int pdos_wait_sleep(const void *event, s64 us, int intr, int *state) { return (0); }
static void pdos_wakeup(const void *event, int all) { }

#include "../pd_msm_a6xx.c"
#include "../pd_msm_a6xx_gmu.c"
#include "../pd_msm_a618.c"
#include "../pd_msm_chips.c"

// the a3xx generation the older chips' entries point at, not run here
const struct pd_msm_gpu_funcs pd_msm_a3xx_funcs;

int pd_msm_stage(void) { return (0); }
void pd_msm_fence_retire(struct pd_msm_dev *mdev) { }
int pd_msm_smmu500_gmu_map(void *priv, u32 gmu_va, u64 phys, size_t size) { return (0); }
void __iomem *pd_msm_smmu500_window(void *priv, int which) { return (NULL); }
void __iomem *pd_msm_gpucc8280_window(int which) { return (NULL); }
struct pd_msm_vm pd_msm_vm_empty;

static void dump_fault(void *priv) { }
static const struct pd_msm_iommu sIommu = { .compatible = "fake", .dump_fault = dump_fault };

// the secure monitor as the duet 3 answered the query: x0 0, x1 0 [a618 spec 10]
void
pd_msm_test_smc(const u64 in[7], u64 out[4], u64 *out6)
{
    if (fake_nsmc < (int)nitems(fake_smcs))
        memcpy(fake_smcs[fake_nsmc++].in, in, sizeof(fake_smcs[0].in));
    memset(out, 0, 4 * sizeof(u64));
    if (in[0] == 0x42000601)
        out[2] = in[2];
}

enum { W_GPU_, W_GMU_, W_PDC_, W_PDCSEQ_, W_CXMEM_, NWIN };
static const char *const sWinName[NWIN] = { "gpu", "gmu", "pdc", "pdc_seq", "cx_mem" };

// every write in order, and the fake gmu's answers
static struct {
    struct pd_msm_dev mdev;
    struct platform_device pdev;
    struct device_node *gpu, *gmu;
    struct fake_win *win[NWIN];
    struct clk *memnoc, *gmu_clk, *cxo, *axi;
    struct { int w; u32 off, v; } log[32768];   // a start writes the 8192-word image too
    int nlog;
    bool gmu_answers, bad_ack;
    u8 image[0x8000];
    struct { u32 hdr, payload[160]; } hfi[8];  // what the fake gmu took off queue 0
    int nhfi;
    u32 acks;
} F;

// the gmu's side of hfi: one message off queue 0, its acknowledgement on queue 1 [a618 spec 8.4]
static void
hfi_answer(struct fake_win *w)
{
    struct a6xx_state *s = F.mdev.gpu.gen;
    u32 *qh = a618_hfi_qhdr(s, 0), *q = a618_hfi_at(s, A618_HFI_Q0);
    u32 *ah = a618_hfi_qhdr(s, 1), *aq = a618_hfi_at(s, A618_HFI_Q1);
    u32 r = qh[QH_READ], hdr = q[r], n = (hdr >> 8) & 0xff, a = ah[QH_WRITE];

    if (F.nhfi < (int)nitems(F.hfi)) {
        F.hfi[F.nhfi].hdr = hdr;
        for (u32 i = 1; i < n && i <= 160; i++)
            F.hfi[F.nhfi].payload[i - 1] = q[(r + i) % A618_HFI_QWORDS];
        F.nhfi++;
    }
    qh[QH_READ] = (r + n) % A618_HFI_QWORDS;
    aq[a] = HFI_ACK | 4 << 8 | 2 << 16 | (F.acks++ & 0xfff) << 20;
    aq[(a + 1) % A618_HFI_QWORDS] = (hdr & ~0xff00u) + (F.bad_ack ? 1 : 0);
    aq[(a + 2) % A618_HFI_QWORDS] = 0;
    aq[(a + 3) % A618_HFI_QWORDS] = 0x0e550e55;
    ah[QH_WRITE] = (a + 4) % A618_HFI_QWORDS;
    fake_reg_set(w, MW(GMU_GMU2HOST_INTR_INFO), fake_reg(w, MW(GMU_GMU2HOST_INTR_INFO)) | INTR_MSGQ);
}

static void
record(struct fake_win *w, u32 off, u32 v)
{
    int which = (int)(intptr_t)w->ctx;

    if (F.nlog < (int)nitems(F.log)) {
        F.log[F.nlog].w = which;
        F.log[F.nlog].off = off;
        F.log[F.nlog].v = v;
        F.nlog++;
    }
    // the cp runs whatever it is given at once and writes its read pointer back
    if (which == W_GPU_ && off == CP_RB_WPTR * 4 && F.mdev.gpu.memptrs != NULL)
        *(volatile u32 *)((u8 *)F.mdev.gpu.memptrs->cpu + MEMPTRS_RPTR) = v;
    if (which != W_GMU_ || !F.gmu_answers)
        return;
    if (off == MW(GMU_HOST2GMU_INTR_SET) && v == INTR_MSGQ) {
        hfi_answer(w);
        return;
    }
    u32 info = fake_reg(w, MW(GMU_GMU2HOST_INTR_INFO));
    if (off == MW(GMU_CM3_SYSRESET) && v == 0)
        fake_reg_set(w, MW(GMU_CM3_FW_INIT_RESULT), FW_INIT_DONE);
    if (off == MW(GMU_HFI_CTRL_INIT) && v == 1)
        fake_reg_set(w, MW(GMU_HFI_CTRL_STATUS), 1);
    if (off == MW(GMU_GMU2HOST_INTR_CLR))
        fake_reg_set(w, MW(GMU_GMU2HOST_INTR_INFO), info & ~v);
    if (off == MW(GMU_HOST2GMU_INTR_SET)) {
        // spec 8.1 and 8.3: each set bit and the bit that answers it
        if (v == OOB_BOOT_SET)
            info |= OOB_BOOT_CHECK;
        // the dcvs registers sit in the gmu's dtcm, which the image also fills: the gmu answers
        if (v == OOB_DCVS_SET) {
            info |= OOB_DCVS_CHECK;
            fake_reg_set(w, MW(GMU_DCVS_RETURN), 0);
        }
        if (v == OOB_GPU_SET)
            info |= OOB_GPU_CHECK;
        fake_reg_set(w, MW(GMU_GMU2HOST_INTR_INFO), info);
    }
}

static struct fake_win *
win(struct device_node *np, int which, size_t size)
{
    struct fake_win *w = fake_node_win(np, size);

    w->ctx = (void *)(intptr_t)which;
    w->on_write = record;
    F.win[which] = w;
    return (w);
}

// the duet 3's gpu and gmu nodes [a618 spec 2]
static void
soc(void)
{
    memset(&F, 0, sizeof(F));
    F.gpu = fake_node("gpu@5000000", "qcom,adreno-618.0");
    F.gmu = fake_node("gmu@506a000", "qcom,adreno-gmu-618.0");
    fake_phandle(F.gpu, "qcom,gmu", F.gmu, 0);
    F.mdev.gpu.mmio = win(F.gpu, W_GPU_, 0x40000)->mem;
    win(F.gpu, W_CXMEM_, 0x1000);
    win(F.gmu, W_GMU_, 0x31000);
    win(F.gmu, W_PDC_, 0x10000);
    win(F.gmu, W_PDCSEQ_, 0x10000);
    F.gmu_clk = fake_node_clock(F.gmu, "gmu");
    F.cxo = fake_node_clock(F.gmu, "cxo");
    F.axi = fake_node_clock(F.gmu, "axi");
    F.memnoc = fake_node_clock(F.gmu, "memnoc");
    F.pdev.dev.of_node = F.gpu;
    F.mdev.pdev = &F.pdev;
    F.mdev.gpu.iommu = &sIommu;
    mutex_init(&F.mdev.gpu.lock);
    F.gmu_answers = true;
    fake_firmware("qcom/a630_sqe.fw", F.image, 64);
    fake_firmware("qcom/a630_gmu.bin", F.image, sizeof(F.image));
    for (u32 i = 0; i < sizeof(F.image); i++)
        F.image[i] = (u8)(i * 7 + 1);
    fake_irq_line = -1;
}

static struct a6xx_state *
st(void)
{
    return (F.mdev.gpu.gen);
}

static struct a6xx_state *
init(void)
{
    static struct a6xx_state s;

    memset(&s, 0, sizeof(s));
    s.chip = &a6xx_chip_a618;
    F.mdev.gpu.gen = &s;
    CHECK_EQ(a618_gmu_find(&F.mdev, &s), 0);
    return (&s);
}

// the writes from index from on, in one window, against a list of offset and value
static int
expect(int from, int which, const struct { u32 off, v; } *want, int n)
{
    int i = from, k = 0;

    for (; i < F.nlog && k < n; i++) {
        if (F.log[i].w != which)
            continue;
        if (F.log[i].off != want[k].off || F.log[i].v != want[k].v) {
            fprintf(stdout, "  %s write %d: +0x%05x 0x%08x, wanted +0x%05x 0x%08x\n", sWinName[which],
                    k, F.log[i].off, F.log[i].v, want[k].off, want[k].v);
            test_failures++;
            return (i);
        }
        k++;
    }
    CHECK_EQ(k, n);
    return (i);
}

static int
writes_to(int which, u32 off)
{
    int n = 0;

    for (int i = 0; i < F.nlog; i++)
        n += F.log[i].w == which && F.log[i].off == off;
    return (n);
}

// spec 1: what the reference driver reported, so userspace finds the chip
TEST(compatible_picks_the_a618)
{
    const struct pd_msm_info *i = NULL;

    for (const struct of_device_id *m = pd_msm_match; m->compatible[0] != '\0'; m++) {
        if (strcmp(m->compatible, "qcom,adreno-618.0") == 0)
            i = m->data;
    }
    CHECK(i != NULL);
    if (i == NULL)
        return;
    CHECK_EQ(i->chip_id, 0x06010800);
    CHECK_EQ(i->gpu_id, 618);
    CHECK_EQ(i->gmem_size, 512 * 1024);
    CHECK_EQ(i->gmem_base, 0x100000);
    CHECK_EQ(i->max_freq, 825000000);
    CHECK_EQ(i->va_start, 0x100000000ull);
    CHECK_EQ(i->va_end - i->va_start, 0x100000000ull);
    CHECK_EQ(i->highest_bank_bit, 14);
    CHECK_EQ(i->ubwc_swizzle, 6);
    CHECK_EQ(i->macrotile_mode, 0);
    CHECK_EQ(i->uche_trap_base, 0x0001fffffffff000ull);
    CHECK(i->funcs == &pd_msm_a6xx_funcs);
    CHECK(i->gen == &a6xx_chip_a618);
}

TEST(chip_is_the_a618s)
{
    CHECK(a6xx_chip_a618.zap_fw == NULL);
    CHECK(strcmp(a6xx_chip_a618.sqe_fw, "qcom/a630_sqe.fw") == 0);
    CHECK(strcmp(a6xx_chip_a618.gmu_fw, "qcom/a630_gmu.bin") == 0);
    CHECK_EQ(a6xx_chip_a618.rb_cntl, 0x0000020c);
}

// spec 3: the rscc is 0x23000 into the gmu window, the device tree has no window for it
TEST(rscc_is_inside_the_gmu_window)
{
    soc();
    init();
    CHECK(st()->rscc == F.win[W_GMU_]->mem + 0x23000);
    CHECK(st()->pdc == F.win[W_PDC_]->mem);
    CHECK(st()->pdc_seq == F.win[W_PDCSEQ_]->mem);
    CHECK(st()->cx_mem == F.win[W_CXMEM_]->mem);
}

TEST(missing_pdc_sequencer_window_fails)
{
    soc();
    F.gmu->nwins = 2;
    struct a6xx_state s = { .chip = &a6xx_chip_a618 };
    CHECK_EQ(a618_gmu_find(&F.mdev, &s), -ENOMEM);
}

// spec 7, every write and its order, as the duet 3 made them
TEST(rscc_and_pdc_match_the_capture)
{
    static const struct { u32 off, v; } rscc[] = {
        { 0x23010, 0x01000000 }, { 0x2302c, 1 }, { 0x23038, 0 }, { 0x23034, 0 }, { 0x23040, 0 },
        { 0x2303c, 0 }, { 0x23048, 0x80000000 }, { 0x23044, 0 }, { 0x23400, 0 },
        { 0x23020, 0x4520 }, { 0x23024, 0x4510 }, { 0x23028, 0x4514 },
        { 0x23600, 0xa7a506a0 }, { 0x23604, 0xa1e6a6e7 }, { 0x23608, 0xa2e081e1 },
        { 0x2360c, 0xe9a982e2 }, { 0x23610, 0x0020e8a8 },
    };
    static const struct { u32 off, v; } seq[] = {
        { 0x0, 0xfebea1e1 }, { 0x4, 0xa5a4a3a2 }, { 0x8, 0x8382a6e0 }, { 0xc, 0xbce3e284 },
        { 0x10, 0x002081fc },
    };
    static const struct { u32 off, v; } pdc[] = {
        { 0x55cc, 7 }, { 0x55d0, 0 }, { 0x55c8, 0 },
        { 0x55d4, 0x10108 }, { 0x55d8, 0x30010 }, { 0x55dc, 1 },
        { 0x55e4, 0x10108 }, { 0x55e8, 0x30000 }, { 0x55ec, 0 },
        { 0x55f4, 0x10108 }, { 0x55f8, 0x30090 }, { 0x55fc, 0 },
        { 0x575c, 7 }, { 0x5760, 0 }, { 0x5758, 0 },
        { 0x5764, 0x10108 }, { 0x5768, 0x30010 }, { 0x576c, 2 },
        { 0x5774, 0x10108 }, { 0x5778, 0x30000 }, { 0x577c, 2 },
        { 0x5784, 0x10108 }, { 0x5788, 0x30090 }, { 0x578c, 3 },
        { 0x4520, 0 }, { 0x4500, 0x80000001 },
    };

    soc();
    init();
    a618_rscc_init(st());
    expect(0, W_GMU_, (const void *)rscc, nitems(rscc));
    expect(0, W_PDCSEQ_, (const void *)seq, nitems(seq));
    expect(0, W_PDC_, (const void *)pdc, nitems(pdc));
    CHECK(st()->rscc_done);
}

// spec 9: cx on, memnoc, the gmu root at 200 MHz before its branch, cxo, axi; once per boot
TEST(power_sets_the_gmu_rate_and_enables_once)
{
    soc();
    init();
    CHECK_EQ(a618_gmu_power(&F.mdev, st()), 0);
    CHECK_EQ(F.gmu_clk->rate, 200000000);
    CHECK_EQ(F.memnoc->enables, 1);
    CHECK_EQ(F.gmu_clk->enables, 1);
    CHECK_EQ(F.cxo->enables, 1);
    CHECK_EQ(F.axi->enables, 1);
    CHECK_EQ(a618_gmu_power(&F.mdev, st()), 0);
    CHECK_EQ(F.gmu_clk->enables, 1);
}

TEST(power_fails_when_cx_does_not_come_on)
{
    soc();
    init();
    F.gmu->power_fail = -ETIMEDOUT;
    CHECK_EQ(a618_gmu_power(&F.mdev, st()), -ETIMEDOUT);
    CHECK_EQ(F.memnoc->enables, 0);
    CHECK(!st()->gmu_powered);
}

// appendix A: the gpu init list, word for word, then the secure query answered "absent", so no
// second call
TEST(hw_init_matches_the_capture)
{
    soc();
    init();
    CHECK_EQ(a618_hw_init(&F.mdev, st()), 0);
    int k = 0;
    for (int i = 0; i < F.nlog; i++) {
        u32 word = F.log[i].w == W_GMU_ ? F.log[i].off / 4 + GMU_WINDOW_WORD : F.log[i].off / 4;

        if (k >= (int)nitems(sA618Init))
            break;
        CHECK_EQ(word, sA618Init[k].word);
        CHECK_EQ(F.log[i].v, sA618Init[k].v);
        k++;
    }
    CHECK_EQ(k, nitems(sA618Init));
    CHECK_EQ(k, 82);
    CHECK_EQ(fake_nsmc, 1);
    CHECK_EQ(fake_smcs[0].in[0], 0x42000601);
    CHECK_EQ(fake_smcs[0].in[1], 1);
    CHECK_EQ(fake_smcs[0].in[2], 0x02000c1b);
    // the windows: the protect list in the gpu's, the power counter in the gmu's
    CHECK_EQ(fake_reg(F.win[W_GPU_], 0x0086f * 4), 0x80011c00);
    CHECK_EQ(fake_reg(F.win[W_GMU_], MW(0x1f840)), 1);
}

// spec 8.3: bit 16 asks, bit 24 answers and releases; the first release ends the boot oob too
TEST(gpu_oob_uses_bits_16_and_24)
{
    soc();
    init();
    st()->boot_oob = true;
    CHECK_EQ(a618_oob_gpu(st(), true), 0);
    CHECK_EQ(writes_to(W_GMU_, MW(GMU_HOST2GMU_INTR_SET)), 1);
    CHECK_EQ(F.log[0].v, 1u << 16);
    CHECK_EQ(F.log[1].off, MW(GMU_GMU2HOST_INTR_CLR));
    CHECK_EQ(F.log[1].v, 1u << 24);
    F.nlog = 0;
    CHECK_EQ(a618_oob_gpu(st(), false), 0);
    CHECK_EQ(F.nlog, 2);
    CHECK_EQ(F.log[0].v, 1u << 24);
    CHECK_EQ(F.log[1].v, 1u << 30);
    F.nlog = 0;
    CHECK_EQ(a618_oob_gpu(st(), false), 0);
    CHECK_EQ(F.nlog, 1);
}

TEST(gpu_oob_not_granted_times_out)
{
    soc();
    init();
    F.gmu_answers = false;
    CHECK_EQ(a618_oob_gpu(st(), true), -ETIMEDOUT);
}

// spec 8.3 step 1: level 8 through the dcvs registers, and its own set, check and clear bits
TEST(dcvs_vote_matches_the_capture)
{
    static const struct { u32 off, v; } want[] = {
        { MW(GMU_DCVS_ACK_OPTION), 0 }, { MW(GMU_DCVS_PERF_SETTING), 0x30000008 },
        { MW(GMU_DCVS_BW_SETTING), 0xff }, { MW(GMU_HOST2GMU_INTR_SET), 0x00800000 },
        { MW(GMU_GMU2HOST_INTR_CLR), 0x80000000 }, { MW(GMU_HOST2GMU_INTR_SET), 0x80000000 },
    };

    soc();
    init();
    CHECK_EQ(a618_dcvs_vote(st(), 0x30000008), 0);
    expect(0, W_GMU_, (const void *)want, nitems(want));
}

static const struct pd_msm_info *
a618(void)
{
    for (const struct of_device_id *m = pd_msm_match; m->compatible[0] != '\0'; m++) {
        if (strcmp(m->compatible, "qcom,adreno-618.0") == 0)
            return (m->data);
    }
    return (NULL);
}

static int
smc_calls(u64 fn)
{
    int n = 0;

    for (int i = 0; i < fake_nsmc; i++)
        n += fake_smcs[i].in[0] == fn;
    return (n);
}

// a first open on the fake a618: image in the itcm, the five messages as the duet 3 sent them,
// the cp started, secure mode left by register, and both oobs handed back
TEST(start_boots_the_gmu_and_cp)
{
    soc();
    F.mdev.info = a618();
    CHECK_EQ(a6xx_init(&F.mdev), 0);
    CHECK(st()->chip == &a6xx_chip_a618);
    CHECK_EQ(a6xx_start(&F.mdev), 0);

    // spec 8.1 step 3: the image word for word from GMU_CM3_ITCM_START
    u32 w0, wl;
    memcpy(&w0, F.image, 4);
    memcpy(&wl, F.image + sizeof(F.image) - 4, 4);
    CHECK_EQ(fake_reg(F.win[W_GMU_], MW(GMU_CM3_ITCM_START)), w0);
    CHECK_EQ(fake_reg(F.win[W_GMU_], MW(GMU_CM3_ITCM_START) + sizeof(F.image) - 4), wl);

    // spec 8.4: ids 0, 1, 4, 3, 5, sequence 1 to 5, the captured payloads
    static const u32 ids[] = { 0, 1, 4, 3, 5 }, sizes[] = { 5, 2, 43, 160, 1 };
    CHECK_EQ(F.nhfi, 5);
    for (int i = 0; i < F.nhfi && i < 5; i++) {
        CHECK_EQ(F.hfi[i].hdr & 0xff, ids[i]);
        CHECK_EQ((F.hfi[i].hdr >> 8) & 0xff, sizes[i]);
        CHECK_EQ(F.hfi[i].hdr >> 20, i + 1);
    }
    CHECK_EQ(F.hfi[0].hdr, 0x00100500);
    CHECK_EQ(F.hfi[0].payload[1], 0x60001000);
    CHECK_EQ(F.hfi[1].payload[0], 0x100a0000);
    CHECK_EQ(F.hfi[2].payload[0], 9);
    CHECK_EQ(F.hfi[2].payload[19], 0x000c96a8);         // 825 MHz, the top level
    CHECK_EQ(F.hfi[2].payload[37], 200000);             // the gmu's 200 MHz
    CHECK_EQ(F.hfi[3].payload[5], 0x0005007c);
    CHECK_EQ(F.hfi[3].payload[33], 0x40000000);
    // the queue table as the gmu read it
    u32 *t = a618_hfi_at(st(), HFI_QTBL);
    CHECK_EQ(t[1], 0xa8);
    CHECK_EQ(t[4], 3);
    CHECK_EQ(a618_hfi_qhdr(st(), 2)[1], A618_HFI_Q2);
    CHECK_EQ(a618_hfi_qhdr(st(), 2)[2], 0xa05);

    // spec 8.3: the cp, no zap and no pas call, the secure query once
    CHECK_EQ(fake_reg(F.win[W_GPU_], CP_RB_CNTL * 4), 0x20c);
    CHECK_EQ(fake_reg(F.win[W_GPU_], CP_RB_WPTR * 4), 9);
    CHECK_EQ(writes_to(W_GPU_, RBBM_SECVID_TRUST_CNTL * 4), 1);
    CHECK_EQ(smc_calls(0x42000601), 1);
    CHECK_EQ(smc_calls(SCM_PAS_INIT_IMAGE), 0);
    CHECK_EQ(fake_reg(F.win[W_CXMEM_], 4 * SYSTEM_CACHE_CNTL_1), 0x16c6318c);
    // spec 8.3 step 10: the gpu oob, then the boot oob, released last
    CHECK_EQ(F.log[F.nlog - 2].v, OOB_GPU_CLEAR);
    CHECK_EQ(F.log[F.nlog - 1].v, OOB_BOOT_CLEAR);
    CHECK(!st()->boot_oob);
}

// a second open: the rscc is left alone, the queues start over, the image goes in again
TEST(warm_start_reprograms_all_but_the_rscc)
{
    soc();
    F.mdev.info = a618();
    a6xx_init(&F.mdev);
    CHECK_EQ(a6xx_start(&F.mdev), 0);
    int before = writes_to(W_PDC_, PDC_ENABLE);
    F.nhfi = 0;
    F.acks = 0;
    CHECK_EQ(a6xx_start(&F.mdev), 0);
    CHECK_EQ(writes_to(W_PDC_, PDC_ENABLE), before);
    CHECK_EQ(F.nhfi, 5);
    CHECK_EQ(F.hfi[0].hdr, 0x00100500);
    CHECK_EQ(st()->nmem, 4);
}

TEST(wrong_hfi_acknowledgement_fails_the_start)
{
    soc();
    F.mdev.info = a618();
    a6xx_init(&F.mdev);
    F.bad_ack = true;
    CHECK_EQ(a6xx_start(&F.mdev), -EIO);
    CHECK_EQ(F.nhfi, 1);
}

TEST(gmu_that_never_initialises_fails)
{
    soc();
    F.mdev.info = a618();
    a6xx_init(&F.mdev);
    F.gmu_answers = false;
    CHECK_EQ(a6xx_start(&F.mdev), -ETIMEDOUT);
    CHECK_EQ(F.nhfi, 0);
}

TEST(odd_sized_gmu_image_is_refused)
{
    soc();
    init();
    CHECK_EQ(a618_gmu_load(&F.mdev, st(), &(struct firmware){ 3, F.image }), -EINVAL);
    CHECK_EQ(a618_gmu_load(&F.mdev, st(), &(struct firmware){ 0, F.image }), -EINVAL);
    CHECK_EQ(a618_gmu_load(&F.mdev, st(), &(struct firmware){ GMU_IMAGE_MAX + 4, F.image }), -EINVAL);
}

TEST_MAIN("a618",
    T(compatible_picks_the_a618),
    T(chip_is_the_a618s),
    T(rscc_is_inside_the_gmu_window),
    T(missing_pdc_sequencer_window_fails),
    T(rscc_and_pdc_match_the_capture),
    T(power_sets_the_gmu_rate_and_enables_once),
    T(power_fails_when_cx_does_not_come_on),
    T(hw_init_matches_the_capture),
    T(gpu_oob_uses_bits_16_and_24),
    T(gpu_oob_not_granted_times_out),
    T(dcvs_vote_matches_the_capture),
    T(start_boots_the_gmu_and_cp),
    T(warm_start_reprograms_all_but_the_rscc),
    T(wrong_hfi_acknowledgement_fails_the_start),
    T(gmu_that_never_initialises_fails),
    T(odd_sized_gmu_image_is_refused))
