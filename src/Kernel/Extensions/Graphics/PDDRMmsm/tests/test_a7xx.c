// test_a7xx.c - the x1e80100 gpucc, gmu boot, hfi, cp start, zap, submits, fences, the interrupt
// and power off against a fake gmu, cp and gpucc
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include "test.h"

// pd_fbsd_os.h's wait channel as test_a6xx.c stubs it: pdos_wakeup counts the waiter wakeups
static long sWakeups;
static int pdos_wait_lock(void) { return (0); }
static void pdos_wait_unlock(int state) { }
static void pdos_wakeup(const void *event, int all) { sWakeups++; }

#include "../pd_msm_gpucc_x1e.c"
#include "../pd_msm_a7xx.c"
#include "../pd_msm_a7xx_gmu.c"

int pd_clk_provider_add(const char *compatible, const struct pd_clk_ops *ops, void *priv) { return (0); }
int pd_power_provider_add(const char *compatible, const struct pd_power_ops *ops, void *priv) { return (0); }

static int sStage;
int pd_msm_stage(void) { return (sStage); }

// pd_msm_sync.c: the interrupt retires the submits' dma_fences after the waiters wake
static long sRetires;
void pd_msm_fence_retire(struct pd_msm_dev *mdev) { sRetires++; }

// pd_msm_gpu.c's empty space
struct pd_msm_vm pd_msm_vm_empty;

extern long fake_bos;
extern int fake_iova_error;

static int sGmuMaps;
int
pd_msm_smmu500_gmu_map(void *priv, u32 gmu_va, u64 phys, size_t size)
{
    sGmuMaps++;
    return (0);
}

static int sFaultDumps;
static void dump_fault(void *priv) { sFaultDumps++; }
// a file's table is its pt pointer, the empty one (NULL) answers 0x3_0000_0000
static u64 pt_ttbr(void *priv, void *pt) { return (pt != NULL ? (u64)(uintptr_t)pt : 0x300000000ull); }
static const struct pd_msm_iommu sIommu = { .compatible = "fake", .dump_fault = dump_fault,
    .pt_ttbr = pt_ttbr };

// the reads are in the log only with F.log_reads set
enum { WIN_GPU, WIN_GMU, WIN_RSCC, WIN_PDC, WIN_CXMEM, WIN_GPUCC, WIN_GCC, WIN_GPU_R, WIN_GMU_R };

struct wr { int win; u32 off, v; };

#define ZAP_PHYS        0x8d9fe000ull       // spec 2: gpu-microcode@8d9fe000
#define ZAP_SIZE        0x2000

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
    struct device_node *zap, *zapmem;
    u8 zapbuf[ZAP_SIZE];
    bool cp_dead;           // the cp never moves its read pointer
    int fence_drops;        // CP_RB_WPTR writes the ahb fence drops
    u32 fence_status;
    int smc_at[64];         // the log length at each secure call
    struct wr log[8192];
    int nlog;
    bool log_reads;
    // the gmu owns the gx power once the oob went back: only then may the fence drop CP_RB_WPTR
    bool gmu_owns_gx;
    // the gmu grants a request only once the host has released it
    bool late_grant;
    // fenced writes, and status reads after them, made without ahb_fence_lock (spec 5.9)
    int fence_unlocked;
    u32 last_gpu_write;
    // kernel bos the fake cp reaches by gpu address: an ib's CP_MEM_WRITE lands in them
    struct pd_msm_bo *bos[4];
    int nbos;
    int mem_writes;
    // the power-up register list as the cp sees it at the first CP_RB_WPTR, the CP_ME_INIT kick
    u32 reglist_at_kick[160];
    bool reglist_seen;
} F;

// the secure monitor: every call recorded, answers from fake_smc_handler or plain success
void
pd_msm_test_smc(const u64 in[7], u64 out[4], u64 *out6)
{
    if (fake_nsmc < (int)nitems(fake_smcs)) {
        F.smc_at[fake_nsmc] = F.nlog;
        memcpy(fake_smcs[fake_nsmc++].in, in, sizeof(fake_smcs[0].in));
    }
    memset(out, 0, 4 * sizeof(u64));
    if (out6 != NULL)
        *out6 = 0;
    if (fake_smc_handler != NULL)
        fake_smc_handler(in, out, out6);
    else if (in[0] == 0x42000601)
        out[1] = 1;     // the sip service query: available
}

static int
smc_index(u64 fn, int from)
{
    for (int i = from; i < fake_nsmc; i++)
        if (fake_smcs[i].in[0] == fn)
            return (i);
    return (-1);
}

static int
smc_count(u64 fn)
{
    int n = 0;

    for (int i = 0; i < fake_nsmc; i++)
        n += fake_smcs[i].in[0] == fn;
    return (n);
}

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
    if ((v & OOB_GPU_RELEASE) != 0)
        F.gmu_owns_gx = true;
    if ((v & OOB_GPU_RELEASE) != 0 && F.late_grant)
        set_bits(w, MW(A7XX_GMU_GMU2HOST_INTR_INFO), OOB_GPU_GRANTED);
    if ((v & OOB_GPU_RELEASE) != 0 && F.gx_collapses)
        gx_set(false);
}

// a word the fake cp writes at a gpu address: the memptrs or a test's bo
static void
cp_mem_write(u64 iova, u32 v)
{
    struct pd_msm_bo *m = F.mdev.gpu.memptrs;

    F.mem_writes++;
    if (m != NULL && iova >= m->iova && iova < m->iova + m->base.size) {
        bo_words(m)[(iova - m->iova) / 4] = v;
        return;
    }
    for (int i = 0; i < F.nbos; i++)
        if (iova >= F.bos[i]->iova && iova < F.bos[i]->iova + F.bos[i]->base.size)
            bo_words(F.bos[i])[(iova - F.bos[i]->iova) / 4] = v;
}

static struct pd_msm_bo *
cp_bo(u64 iova)
{
    for (int i = 0; i < F.nbos; i++)
        if (iova >= F.bos[i]->iova && iova < F.bos[i]->iova + F.bos[i]->base.size)
            return (F.bos[i]);
    return (NULL);
}

// the ib packets the fake cp knows: CP_MEM_WRITE
static void
cp_run_ib(u64 iova, u32 dwords)
{
    struct pd_msm_bo *bo = cp_bo(iova);
    volatile u32 *w;

    if (bo == NULL)
        return;
    w = bo_words(bo) + (iova - bo->iova) / 4;
    for (u32 i = 0; i < dwords;) {
        u32 h = w[i], n = h & 0x3fff;

        if ((h >> 28) == 7 && ((h >> 16) & 0x7f) == CP_MEM_WRITE)
            for (u32 k = 2; k < n; k++)
                cp_mem_write(((u64)w[i + 2] << 32 | w[i + 1]) + (k - 2) * 4, w[i + 1 + k]);
        i += 1 + n;
    }
}

// the ring packets from rptr up to wptr the fake cp acts on: CP_EVENT_WRITE7 with a write, which
// raises CP_CACHE_FLUSH_TS when it has the irq bit, and CP_INDIRECT_BUFFER
static void
cp_run(u32 rptr, u32 wptr)
{
    volatile u32 *r = bo_words(F.mdev.gpu.ring);

    while (rptr != wptr) {
        u32 h = r[rptr], n = (h >> 28) == 7 ? h & 0x3fff : (h >> 28) == 4 ? h & 0x7f : 0;
        u32 op = (h >> 16) & 0x7f, p[8] = { 0 };

        for (u32 k = 0; k < n && k < 8; k++)
            p[k] = r[(rptr + 1 + k) % RING_DWORDS];
        if ((h >> 28) == 7 && op == CP_EVENT_WRITE7 && n == 4 && (p[0] & EV_WRITE_ENABLED) != 0) {
            cp_mem_write((u64)p[2] << 32 | p[1], p[3]);
            if ((p[0] & EV_IRQ) != 0)
                set_bits(F.gpuw, GW(A7XX_RBBM_INT_0_STATUS), INT0_CACHE_FLUSH_TS);
        }
        if ((h >> 28) == 7 && op == CP_INDIRECT_BUFFER && n == 3)
            cp_run_ib((u64)p[1] << 32 | p[0], p[2]);
        rptr = (rptr + 1 + n) % RING_DWORDS;
    }
}

static void
gpu_write_hook(struct fake_win *w, u32 off, u32 v)
{
    note(WIN_GPU, off, v);
    F.last_gpu_write = off;
    // the cp: a write the fence lets through moves the read pointer shadow up to it
    if (off == GW(A7XX_CP_RB_WPTR)) {
        if (st() != NULL && st()->reglist != NULL && !F.reglist_seen) {
            for (int i = 0; i < (int)nitems(F.reglist_at_kick); i++)
                F.reglist_at_kick[i] = bo_words(st()->reglist)[i];
            F.reglist_seen = true;
        }
        if (st() != NULL && !st()->ahb_fence_lock.held)
            F.fence_unlocked++;
        // a write with gx off before the gmu owns the power is a driver fault
        if (!F.gx_on && !F.gmu_owns_gx)
            F.gx_off_access++;
        // spec 5.9: with gx collapsed the fence drops the write and the gmu powers gx up
        if (!F.gx_on) {
            gx_set(true);
            F.fence_status = (F.fence_status + 0x100) | 1;
            return;
        }
        if (F.fence_drops > 0) {
            F.fence_drops--;
            F.fence_status += 0x100;
            F.fence_status |= 2;
            return;
        }
        F.fence_status = 0x10;
        if (!F.cp_dead) {
            volatile u32 *shadow = bo_words(st()->shadow);

            cp_run(*shadow, v);
            *shadow = v;
        }
        return;
    }
    if (off < GW(A7XX_GBIF_SCACHE_CNTL0) && !F.gx_on)
        F.gx_off_access++;
    if (off == GW(A7XX_GBIF_HALT))
        fake_reg_set(w, GW(A7XX_GBIF_HALT_ACK), v != 0 ? 7 : 0);
    if (off == GW(A7XX_RBBM_GBIF_HALT))
        fake_reg_set(w, GW(A7XX_RBBM_GBIF_HALT_ACK), v);
    if (off == GW(A7XX_RBBM_INT_CLEAR_CMD))
        fake_reg_set(w, GW(A7XX_RBBM_INT_0_STATUS), fake_reg(w, GW(A7XX_RBBM_INT_0_STATUS)) & ~v);
}

static bool
gmu_read_hook(struct fake_win *w, u32 off, u32 *v)
{
    if (F.log_reads)
        note(WIN_GMU_R, off, 0);
    if (off != MW(A7XX_GMU_AHB_FENCE_STATUS))
        return (false);
    if ((F.last_gpu_write == GW(A7XX_CP_RB_WPTR) || F.last_gpu_write == GW(A7XX_RBBM_INT_CLEAR_CMD)) &&
        st() != NULL && !st()->ahb_fence_lock.held)
        F.fence_unlocked++;
    F.last_gpu_write = 0;
    *v = F.fence_status;
    return (true);
}

static bool
gpu_read_hook(struct fake_win *w, u32 off, u32 *v)
{
    if (F.log_reads)
        note(WIN_GPU_R, off, 0);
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
    // a test can build the soc more than once: drop the windows, nodes, firmware and interrupt of
    // the last one
    if (fake_irq_line >= 0)
        pd_platform_free_irq_checked(fake_irq_line, &F.mdev);
    fake_reset();
    memset(&F, 0, sizeof(F));
    sGmuMaps = 0;
    sWakeups = sRetires = sFaultDumps = 0;
    // stage 2 is the power off after the cp start, stage 0 keeps the gpu running
    sStage = 2;
    fake_iova_error = 0;
    sGcc = sGpucc = NULL;
    memset(sGccCount, 0, sizeof(sGccCount));
    memset(sGpuccCount, 0, sizeof(sGpuccCount));
    sProbed = sPll1On = sGmuRcgMoved = sAuxVoteSet = false;

    F.gpu = fake_node("gpu@3d00000", "qcom,adreno-43050c01");
    F.gmu = fake_node("gmu@3d6a000", "qcom,adreno-gmu-x185.1");
    fake_phandle(F.gpu, "qcom,gmu", F.gmu, 0);
    F.zap = fake_node("zap-shader", NULL);
    F.zap->firmware_name = ZAP_83ED;
    F.zapmem = fake_node("gpu-microcode@8d9fe000", NULL);
    F.zapmem->has_reg = true;
    F.zapmem->reg.start = ZAP_PHYS;
    F.zapmem->reg.end = ZAP_PHYS + ZAP_SIZE - 1;
    fake_phys_region(ZAP_PHYS, F.zapbuf, ZAP_SIZE);
    fake_phandle(F.zap, "memory-region", F.zapmem, 0);
    fake_node_child(F.gpu, F.zap);
    F.gpuw = fake_node_win(F.gpu, 0x40000);
    F.gpuw->on_write = gpu_write_hook;
    F.gpuw->on_read = gpu_read_hook;
    F.cxw = fake_node_win(F.gpu, 0x1000);
    F.cxw->on_write = cxmem_hook;
    F.gmuw = fake_node_win(F.gmu, 0x35000);
    F.gmuw->on_write = gmu_write_hook;
    F.gmuw->on_read = gmu_read_hook;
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

// fake bytes: the first word is a header the gpu never sees (spec 7.1), the tail is not a whole word
static u8 sSqe[4 + 22];

static size_t
build_sqe(void)
{
    for (int i = 0; i < (int)sizeof(sSqe); i++)
        sSqe[i] = i < 4 ? 0xee : (u8)i;
    return (sizeof(sSqe));
}

// fake zap image with spec 8.2's three headers: null (elf headers), load at paddr 0x1000, hash
static u8 sZap[0x200];
#define ZAP_LOAD_FILESZ 0x30
#define ZAP_LOAD_MEMSZ  0x40

static size_t
build_zap(void)
{
    struct zap_ehdr *eh = (void *)sZap;
    struct zap_phdr *ph = (void *)(sZap + sizeof(*eh));
    u32 hdrs = sizeof(*eh) + 3 * sizeof(*ph);

    memset(sZap, 0, sizeof(sZap));
    memcpy(eh->ident, "\177ELF", 4);
    eh->ident[4] = 1;
    eh->phoff = sizeof(*eh);
    eh->phentsize = sizeof(*ph);
    eh->phnum = 3;
    ph[0].filesz = hdrs;
    ph[0].flags = 0x07000000;
    ph[1].type = ELF_PT_LOAD;
    ph[1].offset = 0x100;
    ph[1].paddr = 0x1000;
    ph[1].filesz = ZAP_LOAD_FILESZ;
    ph[1].memsz = ZAP_LOAD_MEMSZ;
    ph[1].flags = 0x08000007;
    ph[2].offset = 0x180;
    ph[2].filesz = 0x20;
    ph[2].flags = MDT_TYPE_HASH;
    memset(sZap + 0x100, 0x5a, ZAP_LOAD_FILESZ);
    memset(sZap + 0x180, 0x77, 0x20);
    return (0x1a0);
}

static void
soc(void)
{
    soc_bare();
    fake_firmware(GMU_FIRMWARE, sGmuImage, build_gmu_image());
    fake_firmware(SQE_FIRMWARE, sSqe, build_sqe());
    fake_firmware(ZAP_83ED, sZap, build_zap());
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

// spec 5.2 and 5.6 in order, gx up, the cp, then 5.8 and 4.5 at stage 2: the open fails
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
    // the cp starts while the oob is held
    int sqe = find_v(WIN_GPU, GW(A7XX_CP_SQE_CNTL), 1);
    int secure = find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc);
    CHECK(oob < sqe && sqe < secure && secure < release);

    // gx was read only while the oob held it on
    CHECK(F.rbbm_status_reads >= 1);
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
    fake_firmware(SQE_FIRMWARE, sSqe, build_sqe());
    fake_firmware(ZAP_83ED, sZap, build_zap());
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
    // no gpu init, no cp and no secure call
    CHECK_EQ(find_any(WIN_GPU, GW(A7XX_RBBM_SECVID_TSB_CNTL)), -1);
    CHECK_EQ(find_any(WIN_GPU, GW(A7XX_CP_SQE_CNTL)), -1);
    CHECK_EQ(fake_nsmc, 0);
    CHECK(F.mdev.gpu.ring == NULL && st()->sqe == NULL && st()->shadow == NULL &&
        st()->reglist == NULL);

    // stage 1 needs only the gmu file
    soc_bare();
    fake_firmware(GMU_FIRMWARE, sGmuImage, build_gmu_image());
    sStage = 1;
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(F.rbbm_status_reads, 1);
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

// spec 7.6 as written there, by word: the gpu init from GBIF_HALT = 0, then the cp registers of 7.8
static const struct wr sHwInit[] = {
    { WIN_GPU, 0x3c45, 0 }, { WIN_GPU, 0x0016, 0 },
    { WIN_GPU, 0xf803, 0 }, { WIN_GPU, 0xf800, 0 }, { WIN_GPU, 0xf801, 0 }, { WIN_GPU, 0xf802, 0 },
    { WIN_GMU, 0x23b09, 0x20202 }, { WIN_GMU, 0x23b0a, 0x10111 }, { WIN_GMU, 0x23b0b, 0x5555 },
    { WIN_GPU, 0x0b0, 0x02222222 }, { WIN_GPU, 0x0b4, 0x22022222 }, { WIN_GPU, 0x0bc, 0x003cf3cf },
    { WIN_GPU, 0x0b8, 0x00000080 }, { WIN_GPU, 0x0c0, 0x22222220 }, { WIN_GPU, 0x0c4, 0x22222222 },
    { WIN_GPU, 0x0c8, 0x22222222 }, { WIN_GPU, 0x0cc, 0x00222222 }, { WIN_GPU, 0x0e0, 0x77777777 },
    { WIN_GPU, 0x0e4, 0x77777777 }, { WIN_GPU, 0x0e8, 0x77777777 }, { WIN_GPU, 0x0ec, 0x00077777 },
    { WIN_GPU, 0x0d0, 0x11111111 }, { WIN_GPU, 0x0d4, 0x11111111 }, { WIN_GPU, 0x0d8, 0x11111111 },
    { WIN_GPU, 0x0dc, 0x00011111 }, { WIN_GPU, 0x10b, 0x22222222 }, { WIN_GPU, 0x10c, 0x00222222 },
    { WIN_GPU, 0x110, 0x00000444 }, { WIN_GPU, 0x10f, 0x00000222 }, { WIN_GPU, 0x0f0, 0x22222222 },
    { WIN_GPU, 0x0f4, 0x01002222 }, { WIN_GPU, 0x0f8, 0x00002220 }, { WIN_GPU, 0x100, 0x44000f00 },
    { WIN_GPU, 0x104, 0x25222022 }, { WIN_GPU, 0x105, 0x00555555 }, { WIN_GPU, 0x106, 0x00000011 },
    { WIN_GPU, 0x107, 0x00440044 }, { WIN_GPU, 0x108, 0x04222222 }, { WIN_GPU, 0x286, 0x00000222 },
    { WIN_GPU, 0x285, 0x00222222 }, { WIN_GPU, 0x114, 0x02222223 }, { WIN_GPU, 0x111, 0x00222222 },
    { WIN_GPU, 0x288, 0x00222222 }, { WIN_GPU, 0x287, 0x00002222 }, { WIN_GPU, 0x10a, 0 },
    { WIN_GPU, 0x116, 0x04104004 }, { WIN_GPU, 0x113, 0 }, { WIN_GPU, 0x109, 0 },
    { WIN_GPU, 0x115, 0x00000200 }, { WIN_GPU, 0x112, 0 }, { WIN_GPU, 0x11b, 0x00002222 },
    { WIN_GPU, 0x11c, 0 }, { WIN_GPU, 0x11d, 0 }, { WIN_GPU, 0x284, 0x55555552 },
    { WIN_GPU, 0x12f, 0 }, { WIN_GPU, 0x260, 0x00000222 },
    { WIN_GPU, 0x0ae, 0x8aa8aa82 }, { WIN_GPU, 0x533, 0x182 }, { WIN_GPU, 0x044, 0 },
    { WIN_GPU, 0x042, 0 }, { WIN_GPU, 0x118, 0x222 }, { WIN_GPU, 0x119, 0x111 },
    { WIN_GPU, 0x11a, 0x555 }, { WIN_GPU, 0x0ae, 0x8aa8aa82 }, { WIN_GPU, 0x011, 0x02120212 },
    { WIN_GPU, 0xe3a, 0x010240e0 }, { WIN_GPU, 0x50b, 0xffffffff },
    { WIN_GPU, 0xe09, 0xfffff000 }, { WIN_GPU, 0xe0a, 0x0001ffff },
    { WIN_GPU, 0xe07, 0xfffff000 }, { WIN_GPU, 0xe08, 0x0001ffff },
    { WIN_GPU, 0xe0b, 0x01000000 }, { WIN_GPU, 0xe0c, 0 }, { WIN_GPU, 0xe0d, 0x012fffff },
    { WIN_GPU, 0xe0e, 0 }, { WIN_GPU, 0xe17, 0x00800000 }, { WIN_GPU, 0x98d, 1 },
    { WIN_GPU, 0x500, 1 }, { WIN_GMU, 0x1f842, 4 }, { WIN_GPU, 0x8d0, 0 },
    { WIN_GPU, 0x8e08, 0xc10 }, { WIN_GPU, 0xb604, 0x10 }, { WIN_GPU, 0xae02, 0x420 },
    { WIN_GPU, 0xa00, 0x1000 }, { WIN_GPU, 0x8602, 0 }, { WIN_GPU, 0xa00, 0x2000 },
    { WIN_GPU, 0x8602, 0 }, { WIN_GPU, 0xa00, 0 }, { WIN_GPU, 0xe01, 0 }, { WIN_GPU, 0x534, 1 },
    { WIN_GPU, 0x01f, 0x40cfffff }, { WIN_GPU, 0xe19, 0x81 },
    { WIN_GPU, 0xb608, 0 }, { WIN_GPU, 0xb609, 0x3fe05ff4 }, { WIN_GPU, 0xb60a, 0x3fa0ebee },
    { WIN_GPU, 0xb60b, 0x3f5193ed }, { WIN_GPU, 0xb60c, 0x3f0243f0 },
    { WIN_GMU, 0x23b0e, 0xff000000 }, { WIN_GMU, 0x1f841, 0x20 }, { WIN_GMU, 0x1f840, 1 },
    { WIN_GPU, 0x84f, 0xb },
    { WIN_GPU, 0x850, 0x13fc0000 }, { WIN_GPU, 0x851, 0x0160050b }, { WIN_GPU, 0x852, 0x8000050e },
    { WIN_GPU, 0x853, 0x80000510 }, { WIN_GPU, 0x854, 0x80000534 }, { WIN_GPU, 0x855, 0x027405fb },
    { WIN_GPU, 0x856, 0x87a40699 }, { WIN_GPU, 0x857, 0x802008a0 }, { WIN_GPU, 0x858, 0x809008ab },
    { WIN_GPU, 0x859, 0x800408de }, { WIN_GPU, 0x85a, 0x052c08e7 }, { WIN_GPU, 0x85b, 0x81340900 },
    { WIN_GPU, 0x85c, 0x82c8098d }, { WIN_GPU, 0x85d, 0x86f80a41 }, { WIN_GPU, 0x85e, 0x80040df0 },
    { WIN_GPU, 0x85f, 0x80000e01 }, { WIN_GPU, 0x860, 0x80200e07 }, { WIN_GPU, 0x861, 0x830c3c00 },
    { WIN_GPU, 0x862, 0x7ffc3cc4 }, { WIN_GPU, 0x863, 0x873c8630 }, { WIN_GPU, 0x864, 0x80008e00 },
    { WIN_GPU, 0x865, 0x80008e08 }, { WIN_GPU, 0x866, 0x807c8e50 }, { WIN_GPU, 0x867, 0x8a008e80 },
    { WIN_GPU, 0x868, 0x876c9624 }, { WIN_GPU, 0x869, 0x80009e40 }, { WIN_GPU, 0x86a, 0x80349e64 },
    { WIN_GPU, 0x86b, 0x861c9e78 }, { WIN_GPU, 0x86c, 0x873ca630 }, { WIN_GPU, 0x86d, 0x8000ae02 },
    { WIN_GPU, 0x86e, 0x803cae50 }, { WIN_GPU, 0x86f, 0x800cae66 },
    { WIN_GPU, 0x870, 0x800cae6f }, { WIN_GPU, 0x871, 0x800cb604 }, { WIN_GPU, 0x872, 0xbffcec00 },
    { WIN_GPU, 0x873, 0x7ffcfc00 }, { WIN_GPU, 0x874, 0x814d8400 }, { WIN_GPU, 0x875, 0x00118454 },
    { WIN_GPU, 0x876, 0xfffd8459 }, { WIN_GPU, 0x877, 0xfffda459 }, { WIN_GPU, 0x878, 0xfffdc459 },
    { WIN_GPU, 0x879, 0x910df400 }, { WIN_GPU, 0x87a, 0x01edf844 }, { WIN_GPU, 0x87b, 0x8001f860 },
    { WIN_GPU, 0x87c, 0x80a9f878 }, { WIN_GPU, 0x87f, 0x8001f8c0 },
    { WIN_GPU, 0xe3c, 0x6690e }, { WIN_GPU, 0x844, 0x6f }, { WIN_GPU, 0xad0, 0xf },
    { WIN_GPU, 0xb31, 0xf }, { WIN_GPU, 0x8e28, 0x4800 }, { WIN_GPU, 0x038, 0x33d283c2 },
};

static u32
log_word(int i)
{
    return (F.log[i].win == WIN_GMU ? F.log[i].off / 4 + A7XX_GMU_WINDOW_WORD : F.log[i].off / 4);
}

TEST(hw_init_follows_spec_list)
{
    soc();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);

    int at = find_v(WIN_GPU, GW(A7XX_GBIF_HALT), 0);
    CHECK(at > find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_REQUEST));
    for (int i = 0; i < (int)nitems(sHwInit) && at >= 0; i++, at++) {
        if (at >= F.nlog || F.log[at].win != sHwInit[i].win || log_word(at) != sHwInit[i].off ||
            F.log[at].v != sHwInit[i].v) {
            fprintf(stdout, "  hw init entry %d: want word 0x%05x = 0x%08x, got 0x%05x = 0x%08x\n",
                i, sHwInit[i].off, sHwInit[i].v, at < F.nlog ? log_word(at) : 0,
                at < F.nlog ? F.log[at].v : 0);
            CHECK(false);
            break;
        }
    }
    // spec 8.3 after RBBM_INT_0_MASK, then the cp registers of 7.8
    int sip = smc_index(0x42000601, 0), c1b = smc_index(0x42000c1b, 0);
    CHECK(sip >= 0 && F.smc_at[sip] == at);
    CHECK_EQ(fake_smcs[sip].in[2], 0x02000c1b);
    CHECK(c1b == sip + 1 && F.smc_at[c1b] == at);
    CHECK_EQ(fake_smcs[c1b].in[2], 0xffff0000);
    CHECK_EQ(fake_smcs[c1b].in[5], 0xffffffff);
    u64 sqe = st()->sqe->iova, ring = F.mdev.gpu.ring->iova, shadow = st()->shadow->iova;
    u64 bv = F.mdev.gpu.memptrs->iova + 8;
    const struct wr cp[] = {
        { WIN_GPU, 0x830, (u32)sqe }, { WIN_GPU, 0x831, (u32)(sqe >> 32) },
        { WIN_GPU, 0x800, (u32)ring }, { WIN_GPU, 0x801, (u32)(ring >> 32) },
        { WIN_GPU, 0x802, 0x20c },
        { WIN_GPU, 0x804, (u32)shadow }, { WIN_GPU, 0x805, (u32)(shadow >> 32) },
        { WIN_GPU, 0xa98, (u32)bv }, { WIN_GPU, 0xa99, (u32)(bv >> 32) },
        { WIN_GPU, 0x808, 1 },
    };
    for (int i = 0; i < (int)nitems(cp) && at >= 0; i++, at++) {
        CHECK(at < F.nlog && F.log[at].win == cp[i].win);
        CHECK_EQ(log_word(at), cp[i].off);
        CHECK_EQ(F.log[at].v, cp[i].v);
    }
    // no preemption (spec 7.8): no CP_CONTEXT_SWITCH_SMMU_INFO or gmem save restore write
    CHECK_EQ(find_any(WIN_GPU, GW(0x8a1)), -1);
    CHECK_EQ(F.gx_off_access, 0);
}

// spec 7.1: the gpu copy is the file from byte 4, whole words, the tail zero padded
TEST(sqe_copy_skips_first_word)
{
    soc();
    a7xx_init(&F.mdev);
    a7xx_start(&F.mdev);
    volatile u32 *w = (volatile u32 *)st()->sqe->cpu;
    CHECK_EQ(w[0], 0x07060504);
    CHECK_EQ(w[4], 0x17161514);
    CHECK_EQ(w[5], 0x00001918);
    CHECK_EQ(w[6], 0);
}

// spec 7.8's twelve words, CP_RB_WPTR = 0xa then 0xc, the zap calls between the two (spec 8.2)
TEST(ring_start_packets_in_order)
{
    soc();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);

    u64 me = st()->reglist->iova;
    const u32 want[12] = { 0x70970001, 0x08000000, 0x70c80007, 0x0000014b, 0x00000003,
        0x20000000, 0x00000002, (u32)me, (u32)(me >> 32), 0x80000000, 0x70e60001, 0 };
    volatile u32 *ring = (volatile u32 *)F.mdev.gpu.ring->cpu;
    for (int i = 0; i < 12; i++)
        CHECK_EQ(ring[i], want[i]);
    CHECK_EQ(ring[12], 0);
    CHECK_EQ(F.mdev.gpu.wptr, 12);

    int a = find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xa), c = find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc);
    CHECK(a > find_v(WIN_GPU, GW(A7XX_CP_SQE_CNTL), 1) && c > a);
    CHECK_EQ(count_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xa) + count_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc),
        2);
    int init = smc_index(SCM_PAS_INIT_IMAGE, 0), mem = smc_index(SCM_PAS_MEM_SETUP, 0);
    int auth = smc_index(SCM_PAS_AUTH_AND_RESET, 0);
    CHECK(init >= 0 && init < mem && mem < auth);
    CHECK(F.smc_at[init] > a && F.smc_at[auth] <= c);
    CHECK_EQ(fake_smcs[init].in[2], 0xd);
    CHECK_EQ(fake_smcs[mem].in[2], 0xd);
    CHECK_EQ(fake_smcs[mem].in[3], ZAP_PHYS);
    CHECK_EQ(fake_smcs[mem].in[4], 0x1000);
    CHECK_EQ(fake_smcs[auth].in[2], 0xd);
    // the oob goes back after the cp is idle
    CHECK(find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE) > c);
}

// spec 8.2: the metadata is ph0 then the hash segment, the load segment lands at the carve-out
// start, zero up to memsz, and nothing past it is written
static u8 sMd[0x100];

static void
metadata_smc(const u64 in[7], u64 out[4], u64 *out6)
{
    // the host address stands in for the physical one
    if (in[0] == SCM_PAS_INIT_IMAGE)
        memcpy(sMd, (const void *)(uintptr_t)in[3], sizeof(sMd));
    if (in[0] == 0x42000601)
        out[1] = 1;
}

TEST(zap_places_segments)
{
    u32 hdrs = sizeof(struct zap_ehdr) + 3 * sizeof(struct zap_phdr);

    soc();
    memset(F.zapbuf, 0xcc, sizeof(F.zapbuf));
    memset(sMd, 0, sizeof(sMd));
    a7xx_init(&F.mdev);
    fake_smc_handler = metadata_smc;
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(memcmp(sMd, sZap, hdrs), 0);
    for (u32 i = hdrs; i < hdrs + 0x20; i++)
        CHECK_EQ(sMd[i], 0x77);
    CHECK_EQ(sMd[hdrs + 0x20], 0);
    for (int i = 0; i < ZAP_LOAD_FILESZ; i++)
        CHECK_EQ(F.zapbuf[i], 0x5a);
    for (int i = ZAP_LOAD_FILESZ; i < ZAP_LOAD_MEMSZ; i++)
        CHECK_EQ(F.zapbuf[i], 0);
    CHECK_EQ(F.zapbuf[ZAP_LOAD_MEMSZ], 0xcc);
    CHECK(st()->zap_done);
}

// spec 8.2: later starts do not load the zap again, but leave secure mode and make the 8.3 calls
TEST(zap_only_on_cold_start)
{
    soc();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(smc_count(SCM_PAS_INIT_IMAGE), 1);
    CHECK_EQ(smc_count(SCM_PAS_AUTH_AND_RESET), 1);

    st()->tried = false;
    F.nlog = 0;
    fake_nsmc = 0;
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(smc_count(SCM_PAS_INIT_IMAGE), 0);
    CHECK_EQ(smc_count(SCM_PAS_MEM_SETUP), 0);
    CHECK_EQ(smc_count(SCM_PAS_AUTH_AND_RESET), 0);
    CHECK_EQ(smc_count(0x42000601), 1);
    CHECK_EQ(smc_count(0x42000c1b), 1);
    CHECK(find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc) > find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xa));
    CHECK_EQ(((volatile u32 *)F.mdev.gpu.ring->cpu)[10], 0x70e60001);
    CHECK_EQ(clocks_on(), 0);
}

TEST(stage_2_stops_after_secure_mode)
{
    soc();
    sStage = 2;
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    int c = find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc);
    CHECK(c >= 0);
    CHECK_EQ(smc_count(SCM_PAS_AUTH_AND_RESET), 1);
    CHECK(find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE) > c);
    CHECK(hfi_index(33) >= 0);
    CHECK_EQ(clocks_on(), 0);
    CHECK_EQ(F.gx_off_access, 0);
}

// spec 7.3: a cp that never reads the ring times out, then the stop path powers off
TEST(cp_timeout_powers_off)
{
    soc();
    a7xx_init(&F.mdev);
    F.cp_dead = true;
    CHECK_EQ(a7xx_start(&F.mdev), -ETIMEDOUT);
    CHECK(find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xa) >= 0);
    CHECK_EQ(find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc), -1);
    CHECK_EQ(smc_count(SCM_PAS_INIT_IMAGE), 0);
    CHECK_EQ(count_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE), 1);
    CHECK(find_last(WIN_GMU, MW(A7XX_GMU_CM3_SYSRESET), 1) >
        find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE));
    CHECK_EQ(clocks_on(), 0);
    CHECK(!st()->zap_done);
}

// spec 5.9: a CP_RB_WPTR write the fence drops is written again until it is accepted
TEST(wptr_write_retries_through_fence)
{
    soc();
    a7xx_init(&F.mdev);
    F.fence_drops = 3;
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(count_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xa), 4);
    CHECK_EQ(count_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc), 1);
    CHECK_EQ(smc_count(SCM_PAS_AUTH_AND_RESET), 1);
}

TEST(wptr_fence_that_never_accepts_powers_off)
{
    soc();
    a7xx_init(&F.mdev);
    F.fence_drops = 1000000;
    CHECK_EQ(a7xx_start(&F.mdev), -ETIMEDOUT);
    CHECK_EQ(smc_count(SCM_PAS_INIT_IMAGE), 0);
    CHECK_EQ(clocks_on(), 0);
}

static long sDmaAtAuth;

static void
failing_auth(const u64 in[7], u64 out[4], u64 *out6)
{
    out[0] = in[0] == SCM_PAS_AUTH_AND_RESET ? (u64)-22 : 0;
    if (in[0] == SCM_PAS_AUTH_AND_RESET)
        sDmaAtAuth = fake_live.dma;
    if (in[0] == 0x42000601)
        out[1] = 1;
}

TEST(zap_failure_powers_off)
{
    soc();
    a7xx_init(&F.mdev);
    fake_smc_handler = failing_auth;
    CHECK_EQ(a7xx_start(&F.mdev), -EIO);
    CHECK_EQ(find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc), -1);
    CHECK(!st()->zap_done);
    CHECK_EQ(clocks_on(), 0);
    CHECK_EQ(count_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE), 1);
    // the metadata buffer went back
    CHECK_EQ(fake_live.dma, sDmaAtAuth - 1);
}

static int sInterrupts;
static void
interrupting_smc(const u64 in[7], u64 out[4], u64 *out6)
{
    if (in[0] == 1)
        CHECK_EQ(in[6], 0xabc0 + sInterrupts);
    if ((in[0] == SCM_PAS_INIT_IMAGE || in[0] == 1) && sInterrupts < 5) {
        sInterrupts++;
        out[0] = 1;
        *out6 = 0xabc0 + sInterrupts;
        return;
    }
    if (in[0] == 0x42000601)
        out[1] = 1;
}

// spec 8.2: INIT_IMAGE was resumed five times
TEST(zap_resumes_interrupted_calls)
{
    soc();
    a7xx_init(&F.mdev);
    sInterrupts = 0;
    fake_smc_handler = interrupting_smc;
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(sInterrupts, 5);
    CHECK_EQ(smc_count(1), 5);
    CHECK(find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc) >= 0);
}

static void
sip_unavailable(const u64 in[7], u64 out[4], u64 *out6)
{
}

// spec 8.3: a call that is not available is skipped and the start goes on
TEST(sip_call_unavailable_is_skipped)
{
    soc();
    a7xx_init(&F.mdev);
    fake_smc_handler = sip_unavailable;
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(smc_count(0x42000601), 1);
    CHECK_EQ(smc_count(0x42000c1b), 0);
    CHECK(find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc) >= 0);
}

// no carve-out in the dt: the zap fails before any secure call, and the gpu powers off
TEST(zap_without_carveout_fails)
{
    soc();
    F.zap->nphandles = 0;
    a7xx_init(&F.mdev);
    CHECK_EQ(st()->zap_phys, 0);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(smc_count(SCM_PAS_INIT_IMAGE), 0);
    CHECK_EQ(find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc), -1);
    CHECK_EQ(clocks_on(), 0);
}

// the sqe file is asked for after gx is up: a missing one powers off before any gpu init
TEST(missing_sqe_powers_off)
{
    soc_bare();
    fake_firmware(GMU_FIRMWARE, sGmuImage, build_gmu_image());
    fake_firmware(ZAP_83ED, sZap, build_zap());
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENOENT);
    CHECK_EQ(find_any(WIN_GPU, GW(A7XX_RBBM_SECVID_TSB_CNTL)), -1);
    CHECK_EQ(fake_nsmc, 0);
    CHECK(F.mdev.gpu.ring == NULL && st()->sqe == NULL);
    CHECK_EQ(count_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE), 1);
    CHECK_EQ(clocks_on(), 0);
}

// spec 7.3.1, word for word
static const u32 sReglist[158] = {
    0, 0, 1, 0x0002103a,
    // part A
    0xb608, 0, 0xb609, 0x3fe05ff4, 0xb60a, 0x3fa0ebee, 0xb60b, 0x3f5193ed, 0xb60c, 0x3f0243f0,
    0x0500, 0x00000001, 0xb604, 0x00000010, 0xae02, 0x00000420, 0x0843, 0, 0x084f, 0x0000000b,
    0x850, 0x13fc0000, 0x851, 0x0160050b, 0x852, 0x8000050e, 0x853, 0x80000510,
    0x854, 0x80000534, 0x855, 0x027405fb, 0x856, 0x87a40699, 0x857, 0x802008a0,
    0x858, 0x809008ab, 0x859, 0x800408de, 0x85a, 0x052c08e7, 0x85b, 0x81340900,
    0x85c, 0x82c8098d, 0x85d, 0x86f80a41, 0x85e, 0x80040df0, 0x85f, 0x80000e01,
    0x860, 0x80200e07, 0x861, 0x830c3c00, 0x862, 0x7ffc3cc4, 0x863, 0x873c8630,
    0x864, 0x80008e00, 0x865, 0x80008e08, 0x866, 0x807c8e50, 0x867, 0x8a008e80,
    0x868, 0x876c9624, 0x869, 0x80009e40, 0x86a, 0x80349e64, 0x86b, 0x861c9e78,
    0x86c, 0x873ca630, 0x86d, 0x8000ae02, 0x86e, 0x803cae50, 0x86f, 0x800cae66,
    0x870, 0x800cae6f, 0x871, 0x800cb604, 0x872, 0xbffcec00, 0x873, 0x7ffcfc00,
    0x874, 0x814d8400, 0x875, 0x00118454, 0x876, 0xfffd8459, 0x877, 0xfffda459,
    0x878, 0xfffdc459, 0x879, 0x910df400, 0x87a, 0x01edf844, 0x87b, 0x8001f860,
    0x87c, 0x80a9f878, 0x87d, 0, 0x87e, 0, 0x87f, 0x8001f8c0,
    // part B
    0x0e09, 0xfffff000, 0x0e0a, 0x0001ffff, 0x0e07, 0xfffff000, 0x0e08, 0x0001ffff,
    0x0e0b, 0x01000000, 0x0e0c, 0, 0x0e0d, 0x012ff000, 0x0e0e, 0,
    0x0e17, 0x00800000, 0x0e01, 0, 0x8e08, 0x00000c10, 0x8e28, 0x00004800,
    0x8e50, 0x00000001, 0x0e3a, 0x010240e0, 0x0e19, 0x00000081, 0xb602, 0,
    // part C
    0x1000, 0x8602, 0, 0x2000, 0x8602, 0,
};

TEST(reglist_matches_spec)
{
    soc();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    volatile u32 *w = bo_words(st()->reglist);

    CHECK_EQ(w[0], 0);
    CHECK_EQ(w[1], 0);
    CHECK_EQ(w[2], 1);
    CHECK_EQ(w[3], 0x0002103a);
    // the first and last pair of part A, part B, then the two GRAS_NC_MODE_CNTL triplets
    CHECK(w[4] == 0xb608 && w[5] == 0);
    CHECK(w[118] == 0x87f && w[119] == 0x8001f8c0);
    CHECK(w[120] == 0x0e09 && w[121] == 0xfffff000);
    CHECK(w[132] == 0x0e0d && w[133] == 0x012ff000);
    CHECK(w[150] == 0xb602 && w[151] == 0);
    CHECK(w[152] == 0x1000 && w[153] == 0x8602 && w[154] == 0);
    CHECK(w[155] == 0x2000 && w[156] == 0x8602 && w[157] == 0);
    for (int i = 0; i < (int)nitems(sReglist); i++)
        CHECK_EQ(w[i], sReglist[i]);
    for (int i = nitems(sReglist); i < 0x2000 / 4; i++)
        CHECK_EQ(w[i], 0);
    // the 7.6 write and the list value of UCHE_GMEM_RANGE_MAX differ by the bits that read 0
    CHECK(find_v(WIN_GPU, GW(A7XX_UCHE_GMEM_RANGE_MAX), 0x012fffff) >= 0);
}

// spec 7.3: CP_ME_INIT bit 6 names the list, and the list is in place when the cp reads it
TEST(reglist_is_filled_before_me_init)
{
    soc();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    u64 list = st()->reglist->iova;
    volatile u32 *ring = bo_words(F.mdev.gpu.ring);

    CHECK_EQ(ring[2], 0x70c80007);
    CHECK_EQ(ring[3] & (1u << 6), 1u << 6);
    CHECK_EQ(ring[7], (u32)list);
    CHECK_EQ(ring[8], (u32)(list >> 32));
    CHECK(list != st()->shadow->iova);
    CHECK(F.reglist_seen);
    for (int i = 0; i < (int)nitems(sReglist); i++)
        CHECK_EQ(F.reglist_at_kick[i], sReglist[i]);

    // a second start writes the list again
    for (int i = 0; i < 0x2000 / 4; i++)
        bo_words(st()->reglist)[i] = 0xdeadbeef;
    F.reglist_seen = false;
    st()->tried = false;
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK(F.reglist_seen);
    CHECK_EQ(F.reglist_at_kick[3], 0x0002103a);
    CHECK_EQ(bo_words(st()->reglist)[158], 0);
}

// spec 7.1, 7.2 and 7.8: the gpu reads the sqe and the ring only, and writes memptrs and the shadow
TEST(sqe_and_ring_are_gpu_read_only)
{
    soc();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK(st()->sqe->flags & PD_MSM_BO_GPU_RO);
    CHECK(F.mdev.gpu.ring->flags & PD_MSM_BO_GPU_RO);
    CHECK_EQ(F.mdev.gpu.memptrs->flags & PD_MSM_BO_GPU_RO, 0);
    CHECK_EQ(st()->shadow->flags & PD_MSM_BO_GPU_RO, 0);
    CHECK_EQ(st()->reglist->flags & PD_MSM_BO_GPU_RO, 0);
    // the buffers are whole pages, so at least the spec 7.2 sizes
    CHECK(st()->shadow->base.size >= 0x1000 && st()->reglist->base.size >= 0x2000);
}

// an address that cannot be had: the bo goes back, nothing is kept, and the gpu powers off
TEST(cp_buffer_iova_failure_puts_bo)
{
    soc();
    a7xx_init(&F.mdev);
    long bos = fake_bos;
    fake_iova_error = -ENOSPC;
    CHECK_EQ(a7xx_start(&F.mdev), -ENOSPC);
    CHECK_EQ(fake_bos, bos);
    CHECK(F.mdev.gpu.memptrs == NULL && F.mdev.gpu.ring == NULL);
    CHECK(st()->sqe == NULL && st()->shadow == NULL && st()->reglist == NULL);
    CHECK_EQ(find_any(WIN_GPU, GW(A7XX_RBBM_SECVID_TSB_CNTL)), -1);
    CHECK_EQ(clocks_on(), 0);
}

// the headers are read with memcpy: program headers at an odd file offset still load
TEST(zap_headers_at_odd_offset)
{
    struct zap_ehdr eh;
    u32 hdrs = sizeof(struct zap_ehdr) + 3 * sizeof(struct zap_phdr);

    soc();
    build_zap();
    memcpy(&eh, sZap, sizeof(eh));
    memmove(sZap + eh.phoff + 1, sZap + eh.phoff, 3 * sizeof(struct zap_phdr));
    eh.phoff += 1;
    memcpy(sZap, &eh, sizeof(eh));
    struct zap_phdr ph0;
    memcpy(&ph0, sZap + eh.phoff, sizeof(ph0));
    ph0.filesz = hdrs + 1;
    memcpy(sZap + eh.phoff, &ph0, sizeof(ph0));
    memset(F.zapbuf, 0xcc, sizeof(F.zapbuf));
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(smc_count(SCM_PAS_AUTH_AND_RESET), 1);
    CHECK_EQ(F.zapbuf[0], 0x5a);
    CHECK_EQ(F.zapbuf[ZAP_LOAD_FILESZ], 0);
    CHECK(st()->zap_done);
}

// the running gpu: submits, fences and the interrupt

static void
running(void)
{
    soc();
    sStage = 0;
    CHECK_EQ(a7xx_init(&F.mdev), 0);
    CHECK_EQ(a7xx_start(&F.mdev), 0);
}

static volatile u32 *
ring_at(u32 i)
{
    return (bo_words(F.mdev.gpu.ring) + i);
}

// spec 5.5 and 5.9: after the cp start the gpu stays on, the oob goes back, and the interrupt is
// on before that
TEST(start_without_stage_keeps_gpu_running)
{
    running();
    int c = find_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), 0xc);
    int release = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE);
    int clear = find_any(WIN_GPU, GW(A7XX_RBBM_INT_CLEAR_CMD));
    CHECK(c >= 0 && clear > c && release > clear);
    CHECK_EQ(count_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE), 1);
    CHECK_EQ(fake_irq_line, 300);
    CHECK(st()->irq_on && F.mdev.gpu.irq_fences);
    // no power off: no slumber, no rscc handover, the clocks stay on
    CHECK_EQ(hfi_index(HFI_PREPARE_SLUMBER), -1);
    CHECK_EQ(find_v(WIN_GMU, MW(A7XX_GMU_RSCC_CONTROL_REQ), 1), -1);
    CHECK(clocks_on() > 0);
    CHECK(st()->hfi_up);
    CHECK_EQ(F.gx_off_access, 0);
    CHECK_EQ(a7xx_completed(&F.mdev), 0);
    CHECK_EQ(a7xx_start(&F.mdev), 0);
}

TEST(stage_2_takes_no_interrupt)
{
    soc();
    a7xx_init(&F.mdev);
    CHECK_EQ(a7xx_start(&F.mdev), -ENODEV);
    CHECK_EQ(fake_irq_line, -1);
    CHECK(!F.mdev.gpu.irq_fences);
}

static irqreturn_t
irq_holder(int irq, void *arg)
{
    return (IRQ_NONE);
}

TEST(interrupt_request_failure_powers_off)
{
    soc();
    sStage = 0;
    a7xx_init(&F.mdev);
    CHECK_EQ(request_irq(5, irq_holder, 0, "other", &F.mdev), 0);
    CHECK_EQ(a7xx_start(&F.mdev), -EBUSY);
    CHECK_EQ(clocks_on(), 0);
    CHECK(!st()->irq_on && !F.mdev.gpu.irq_fences);
    CHECK_EQ(fake_irq_line, 5);
}

// spec 7.8's one-ring submit in the kernel's space: no page table switch, no counter samples
TEST(submit_matches_spec_without_switch)
{
    running();
    u64 m = F.mdev.gpu.memptrs->iova, ib = 0x000000010040a000ull;
    u32 dw = 0x499, w0 = F.mdev.gpu.wptr;
    CHECK_EQ(w0, 12);
    CHECK_EQ(a7xx_submit(&F.mdev, NULL, &ib, &dw, 1, 7), 0);
    const u32 want[] = {
        0x70970001, 0x80000001,
        0x70970001, 0x00000003,
        0x70e50001, 0x00000101,
        0x70bf8003, 0x0040a000, 0x00000001, 0x00000499,
        0x48088501, 7,
        0x70970001, 0x00000001,
        0x70460001, 0x00000018,
        0x70460001, 0x00000019,
        0x70970001, 0x00000002,
        0x70460004, 0x08000031, (u32)(m + 0xc), (u32)((m + 0xc) >> 32), 7,
        0x70970001, 0x00000001,
        0x70940004, 0, (u32)(m + 0xc), (u32)((m + 0xc) >> 32), 7,
        0x70460004, 0x88000031, (u32)(m + 4), (u32)((m + 4) >> 32), 7,
        0x70970001, 0x00000003,
        0x70e50001, 0x00000100,
    };
    CHECK_EQ(nitems(want), SUBMIT_DWORDS + 4);
    for (u32 i = 0; i < nitems(want); i++)
        CHECK_EQ(*ring_at(w0 + i), want[i]);
    CHECK_EQ(F.mdev.gpu.wptr, w0 + nitems(want));
    CHECK_EQ(find_last(WIN_GPU, GW(A7XX_CP_RB_WPTR), w0 + nitems(want)) >= 0, 1);
    CHECK(F.mdev.gpu.last_vm == NULL);
}

// the 39 words after the first CP_THREAD_CONTROL of a submit from a new context (spec 7.8)
static void
check_switch(u32 at, u32 seqno, u64 ttbr, u32 id)
{
    u64 m = F.mdev.gpu.memptrs->iova;
    const u32 want[SWITCH_DWORDS] = {
        0x70940004, 0, (u32)(m + 4), (u32)((m + 4) >> 32), seqno - 1,
        0x70970001, 0x80000003,
        0x701f0001, 0x0000000f,
        0x70970001, 0x80000003,
        0x70460001, 0x00000026,
        0x70970001, 0x80000001,
        0x40050e01, 1,
        0x70d30004, (u32)ttbr, (u32)(ttbr >> 32), 0, 0,
        0x703d8005, (u32)(m + 0x810), (u32)((m + 0x810) >> 32), (u32)ttbr, (u32)(ttbr >> 32), id,
        0x70970001, 0x80000001,
        0x70460001, 0x00000031,
        0x70bc8006, 3, 0x50f, 0, 1, 1, 0,
    };
    CHECK_EQ(*ring_at(at), 0x70970001);
    CHECK_EQ(*ring_at(at + 1), 0x80000001);
    for (u32 i = 0; i < SWITCH_DWORDS; i++)
        CHECK_EQ(*ring_at(at + 2 + i), want[i]);
    CHECK_EQ(*ring_at(at + 2 + SWITCH_DWORDS + 1), 0x00000003);
}

TEST(submit_switches_tables_when_the_space_changes)
{
    // spec 7.8's run3 table and its copy: 0x5f96b000, 0x9, 0x5
    struct pd_msm_vm a = { .pt = (void *)(uintptr_t)0x95f96b000ull, .id = 5 };
    struct pd_msm_vm b = { .pt = (void *)(uintptr_t)0x1b0000000ull, .id = 6 };
    struct pd_msm_gpu *g = &F.mdev.gpu;
    u64 ib = 0x100000000ull;
    u32 dw = 4, w;

    running();
    w = g->wptr;
    CHECK_EQ(a7xx_submit(&F.mdev, &a, &ib, &dw, 1, 1), 0);
    check_switch(w, 1, 0x95f96b000ull, 5);
    CHECK_EQ(g->wptr - w, SUBMIT_DWORDS + 4 + SWITCH_DWORDS);
    CHECK(g->last_vm == &a);
    // the same context, then the kernel's space: no switch
    w = g->wptr;
    CHECK_EQ(a7xx_submit(&F.mdev, &a, &ib, &dw, 1, 2), 0);
    CHECK_EQ(g->wptr - w, SUBMIT_DWORDS + 4);
    w = g->wptr;
    CHECK_EQ(a7xx_submit(&F.mdev, NULL, &ib, &dw, 1, 3), 0);
    CHECK_EQ(g->wptr - w, SUBMIT_DWORDS + 4);
    CHECK(g->last_vm == &a);
    w = g->wptr;
    CHECK_EQ(a7xx_submit(&F.mdev, &b, &ib, &dw, 1, 4), 0);
    check_switch(w, 4, 0x1b0000000ull, 6);
    // a closing file's table goes: the empty one, id 0, and no ib
    w = g->wptr;
    CHECK_EQ(a7xx_submit(&F.mdev, &pd_msm_vm_empty, NULL, NULL, 0, 5), 0);
    check_switch(w, 5, 0x300000000ull, 0);
    CHECK_EQ(g->wptr - w, SUBMIT_DWORDS + SWITCH_DWORDS);
    CHECK(g->last_vm == NULL);
    w = g->wptr;
    CHECK_EQ(a7xx_submit(&F.mdev, &pd_msm_vm_empty, NULL, NULL, 0, 6), 0);
    CHECK_EQ(g->wptr - w, SUBMIT_DWORDS);
    CHECK_EQ(a7xx_completed(&F.mdev), 6);
}

// the cp writes the bv fence, then the ring fence, which raises CP_CACHE_FLUSH_TS
TEST(submit_signals_the_fence_word)
{
    running();
    u64 ib = 0x100000000ull;
    u32 dw = 4;
    CHECK_EQ(a7xx_submit(&F.mdev, NULL, &ib, &dw, 1, 1), 0);
    CHECK_EQ(bo_words(F.mdev.gpu.memptrs)[MEMPTRS_BV_FENCE / 4], 1);
    CHECK_EQ(a7xx_completed(&F.mdev), 1);
    CHECK_EQ(fake_reg(F.gpuw, GW(A7XX_RBBM_INT_0_STATUS)), INT0_CACHE_FLUSH_TS);
}

TEST(completed_reads_the_fence_word)
{
    running();
    bo_words(F.mdev.gpu.memptrs)[0] = 0x11111111;
    bo_words(F.mdev.gpu.memptrs)[MEMPTRS_FENCE / 4] = 0xffffff04;
    CHECK_EQ(a7xx_completed(&F.mdev), 0xffffff04);
}

// spec 5.9: gx is collapsed after the start, so the fence drops the first CP_RB_WPTR write
TEST(submit_wptr_retries_while_gx_powers_up)
{
    running();
    CHECK(!F.gx_on);
    u64 ib = 0x100000000ull;
    u32 dw = 4;
    CHECK_EQ(a7xx_submit(&F.mdev, NULL, &ib, &dw, 1, 1), 0);
    CHECK_EQ(count_v(WIN_GPU, GW(A7XX_CP_RB_WPTR), F.mdev.gpu.wptr), 2);
    CHECK_EQ(F.gx_off_access, 0);
    CHECK_EQ(F.fence_unlocked, 0);
    CHECK_EQ(a7xx_completed(&F.mdev), 1);
}

TEST(submit_fence_that_never_accepts_takes_words_back)
{
    running();
    u64 ib = 0x100000000ull;
    u32 dw = 4, w = F.mdev.gpu.wptr;
    F.gx_on = true;
    F.fence_drops = 1000000;
    CHECK_EQ(a7xx_submit(&F.mdev, NULL, &ib, &dw, 1, 1), -ETIMEDOUT);
    CHECK_EQ(F.mdev.gpu.wptr, w);
    CHECK_EQ(a7xx_completed(&F.mdev), 0);
}

TEST(full_ring_is_refused)
{
    running();
    F.cp_dead = true;
    u64 ib = 0x100000000ull;
    u32 dw = 4, w = 0;
    int err = 0, n;
    for (n = 0; n < RING_DWORDS && err == 0; n++) {
        w = F.mdev.gpu.wptr;
        err = a7xx_submit(&F.mdev, NULL, &ib, &dw, 1, n + 1);
    }
    CHECK_EQ(err, -EAGAIN);
    CHECK(n > 1);
    CHECK_EQ(F.mdev.gpu.wptr, w);
    CHECK(ring_space(&F.mdev) < SUBMIT_DWORDS + 4);
}

// spec 7.7 and 7.8: keepalive on, R GMU_AO_AHB_FENCE_CTRL, R RBBM_INT_0_STATUS, its bits written to
// RBBM_INT_CLEAR_CMD, keepalive off. the fence bit wakes the waiters and retires the fences
TEST(interrupt_follows_spec_order_and_wakes_waiters)
{
    running();
    u64 ib = 0x100000000ull;
    u32 dw = 4;
    CHECK_EQ(a7xx_submit(&F.mdev, NULL, &ib, &dw, 1, 1), 0);
    F.nlog = 0;
    F.log_reads = true;
    CHECK_EQ(fake_irq_fire(), IRQ_HANDLED);
    F.log_reads = false;
    int on = find_v(WIN_GMU, MW(A7XX_GMU_GMU_PWR_COL_KEEPALIVE), 1);
    int ctrl = find_any(WIN_GMU_R, MW(A7XX_GMU_AO_AHB_FENCE_CTRL));
    int int0 = find_any(WIN_GPU_R, GW(A7XX_RBBM_INT_0_STATUS));
    int clear = find_v(WIN_GPU, GW(A7XX_RBBM_INT_CLEAR_CMD), INT0_CACHE_FLUSH_TS);
    int off = find_v(WIN_GMU, MW(A7XX_GMU_GMU_PWR_COL_KEEPALIVE), 0);
    CHECK(on == 0 && on < ctrl && ctrl < int0 && int0 < clear && clear < off);
    CHECK_EQ(off, F.nlog - 1);
    CHECK_EQ(fake_reg(F.gpuw, GW(A7XX_RBBM_INT_0_STATUS)), 0);
    CHECK_EQ(sWakeups, 1);
    CHECK_EQ(sRetires, 1);
    CHECK_EQ(F.gx_off_access, 0);
    CHECK_EQ(F.fence_unlocked, 0);

    // nothing pending: not this gpu's interrupt
    CHECK_EQ(fake_irq_fire(), IRQ_NONE);
    CHECK_EQ(sWakeups, 1);
    // an error bit is cleared, but wakes nobody
    fake_reg_set(F.gpuw, GW(A7XX_RBBM_INT_0_STATUS), 1u << 23);
    CHECK_EQ(fake_irq_fire(), IRQ_HANDLED);
    CHECK_EQ(fake_reg(F.gpuw, GW(A7XX_RBBM_INT_0_STATUS)), 0);
    CHECK_EQ(sWakeups, 1);
    CHECK_EQ(sRetires, 1);
}

TEST(fence_ack_clears_the_interrupt_bits)
{
    running();
    F.gx_on = true;
    fake_reg_set(F.gpuw, GW(A7XX_RBBM_INT_0_STATUS), INT0_CACHE_FLUSH_TS);
    F.nlog = 0;
    a7xx_fence_ack(&F.mdev);
    int on = find_v(WIN_GMU, MW(A7XX_GMU_GMU_PWR_COL_KEEPALIVE), 1);
    int clear = find_v(WIN_GPU, GW(A7XX_RBBM_INT_CLEAR_CMD), INT0_CACHE_FLUSH_TS);
    int off = find_v(WIN_GMU, MW(A7XX_GMU_GMU_PWR_COL_KEEPALIVE), 0);
    CHECK(on >= 0 && on < clear && clear < off);
    CHECK_EQ(fake_reg(F.gpuw, GW(A7XX_RBBM_INT_0_STATUS)), 0);
    CHECK_EQ(sWakeups, 0);
}

// the shared self-test's ibs, as pd_msm_gpu.c submits them in the kernel's space
TEST(selftest_ibs_write_their_markers)
{
    running();
    struct pd_msm_bo *ib = pd_msm_bo_new(&F.mdev.drm, PAGE_SIZE, PD_MSM_BO_KERNEL);
    struct pd_msm_bo *dst = pd_msm_bo_new(&F.mdev.drm, PAGE_SIZE, PD_MSM_BO_KERNEL);
    volatile u32 *w = bo_words(ib), *d = bo_words(dst);
    u32 n, seqno = 0;

    CHECK_EQ(pd_msm_bo_iova(&F.mdev, ib), 0);
    CHECK_EQ(pd_msm_bo_iova(&F.mdev, dst), 0);
    F.bos[F.nbos++] = ib;
    F.bos[F.nbos++] = dst;

    n = a7xx_selftest_ib(ib->cpu, dst->iova, 0xc0ffee01);
    CHECK_EQ(n, 4);
    CHECK_EQ(w[0], 0x703d8003);
    CHECK_EQ(w[1], (u32)dst->iova);
    CHECK_EQ(w[2], (u32)(dst->iova >> 32));
    CHECK_EQ(w[3], 0xc0ffee01);
    CHECK_EQ(a7xx_submit(&F.mdev, NULL, &ib->iova, &n, 1, ++seqno), 0);
    CHECK_EQ(fake_irq_fire(), IRQ_HANDLED);
    CHECK_EQ(sWakeups, 1);
    CHECK_EQ(a7xx_completed(&F.mdev), seqno);
    CHECK_EQ(d[0], 0xc0ffee01);

    n = a7xx_fill_ib(ib->cpu, dst->iova + 8, 0x00ff8000, 3);
    CHECK_EQ(n, 6);
    CHECK_EQ(w[0], 0x703d8005);
    CHECK_EQ(w[1], (u32)(dst->iova + 8));
    CHECK_EQ(w[3], 0x00ff8000);
    CHECK_EQ(w[5], 0x00ff8000);
    CHECK_EQ(a7xx_submit(&F.mdev, NULL, &ib->iova, &n, 1, ++seqno), 0);
    CHECK_EQ(fake_irq_fire(), IRQ_HANDLED);
    CHECK_EQ(sWakeups, 2);
    CHECK_EQ(a7xx_completed(&F.mdev), seqno);
    CHECK(d[2] == 0x00ff8000 && d[3] == 0x00ff8000 && d[4] == 0x00ff8000);
    CHECK_EQ(d[1], 0);
    CHECK_EQ(d[5], 0);
}

// gx can be collapsed at a dump: the oob holds it on for the gx reads, then the smmu fault
TEST(dump_holds_oob_for_gx_reads)
{
    running();
    CHECK(!F.gx_on);
    F.nlog = 0;
    a7xx_dump(&F.mdev);
    int req = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_REQUEST);
    int rel = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE);
    CHECK(req >= 0 && rel > req);
    CHECK_EQ(F.gx_off_access, 0);
    CHECK(F.rbbm_status_reads > 0);
    CHECK_EQ(sFaultDumps, 1);

    // no grant: only the gmu words and the smmu
    F.oob_grants = false;
    gx_set(false);
    int reads = F.rbbm_status_reads;
    a7xx_dump(&F.mdev);
    CHECK_EQ(F.gx_off_access, 0);
    CHECK_EQ(F.rbbm_status_reads, reads);
    CHECK_EQ(sFaultDumps, 2);
}

// shutdown: under the oob the interrupt is masked, the line freed, the status cleared
TEST(irq_stop_frees_the_line_under_oob)
{
    running();
    F.nlog = 0;
    CHECK_EQ(a7xx_irq_stop(&F.mdev), 0);
    int req = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_REQUEST);
    int mask = find_v(WIN_GPU, GW(A7XX_RBBM_INT_0_MASK), 0);
    int clear = find_any(WIN_GPU, GW(A7XX_RBBM_INT_CLEAR_CMD));
    int rel = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE);
    CHECK(req >= 0 && req < mask && mask < clear && clear < rel);
    CHECK_EQ(fake_irq_line, -1);
    CHECK(!st()->irq_on && !st()->oob_held);
    CHECK_EQ(F.gx_off_access, 0);
    // the gpu stays on, as on the a6xx
    CHECK(clocks_on() > 0);
    int n = F.nlog;
    CHECK_EQ(a7xx_irq_stop(&F.mdev), 0);
    CHECK_EQ(F.nlog, n);
}

TEST(irq_stop_without_oob_keeps_the_line)
{
    running();
    F.oob_grants = false;
    F.nlog = 0;
    CHECK_EQ(a7xx_irq_stop(&F.mdev), -ETIMEDOUT);
    CHECK_EQ(fake_irq_line, 300);
    CHECK(st()->irq_on);
    CHECK_EQ(find_any(WIN_GPU, GW(A7XX_RBBM_INT_0_MASK)), -1);
    CHECK_EQ(F.gx_off_access, 0);
}

// spec 5.9: the fenced write and its status read are one step under ahb_fence_lock, from the cp start,
// the submit and the interrupt
TEST(fenced_writes_hold_the_ahb_fence_lock)
{
    running();
    CHECK_EQ(F.fence_unlocked, 0);
    u64 ib = 0x100000000ull;
    u32 dw = 4;
    F.fence_drops = 2;
    F.gx_on = true;
    CHECK_EQ(a7xx_submit(&F.mdev, NULL, &ib, &dw, 1, 1), 0);
    CHECK_EQ(fake_irq_fire(), IRQ_HANDLED);
    a7xx_fence_ack(&F.mdev);
    CHECK_EQ(F.fence_unlocked, 0);
    CHECK(!st()->ahb_fence_lock.held);
}

// a submit the fence never takes gives back its table switch too: the next submit from the same
// space switches again
TEST(submit_rollback_restores_the_loaded_table)
{
    struct pd_msm_vm a = { .pt = (void *)(uintptr_t)0x95f96b000ull, .id = 5 };
    struct pd_msm_gpu *g = &F.mdev.gpu;
    u64 ib = 0x100000000ull;
    u32 dw = 4, w;

    running();
    F.gx_on = true;
    F.fence_drops = 1000000;
    w = g->wptr;
    CHECK_EQ(a7xx_submit(&F.mdev, &a, &ib, &dw, 1, 1), -ETIMEDOUT);
    CHECK_EQ(g->wptr, w);
    CHECK(g->last_vm == NULL);
    F.fence_drops = 0;
    CHECK_EQ(a7xx_submit(&F.mdev, &a, &ib, &dw, 1, 1), 0);
    check_switch(w, 1, 0x95f96b000ull, 5);
    CHECK(g->last_vm == &a);
    CHECK_EQ(a7xx_completed(&F.mdev), 1);

    // a loaded, then a dropped submit from b: a stays the loaded table
    struct pd_msm_vm b = { .pt = (void *)(uintptr_t)0x1b0000000ull, .id = 6 };
    F.fence_drops = 1000000;
    w = g->wptr;
    CHECK_EQ(a7xx_submit(&F.mdev, &b, &ib, &dw, 1, 2), -ETIMEDOUT);
    CHECK_EQ(g->wptr, w);
    CHECK(g->last_vm == &a);
    F.fence_drops = 0;
    CHECK_EQ(a7xx_submit(&F.mdev, &a, &ib, &dw, 1, 2), 0);
    CHECK_EQ(g->wptr - w, SUBMIT_DWORDS + 4);
    CHECK(g->last_vm == &a);
}

// a CP_RB_WPTR write with gx off while the driver still owns the power (the cp start) is a fault
TEST(wptr_before_the_grant_is_caught)
{
    soc();
    a7xx_init(&F.mdev);
    st()->tried = true;
    cp_buffers(&F.mdev, &(struct firmware){ .data = sSqe, .size = build_sqe() });
    F.mdev.gpu.wptr = 2;
    ring_kick(&F.mdev);
    CHECK(F.gx_off_access > 0);
}

// spec 5.5: a request with no grant is taken back with the release write
TEST(oob_request_without_grant_is_released)
{
    running();
    F.oob_grants = false;
    F.nlog = 0;
    a7xx_dump(&F.mdev);
    int req = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_REQUEST);
    int rel = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE);
    CHECK(req >= 0 && rel > req);
    F.nlog = 0;
    CHECK_EQ(a7xx_irq_stop(&F.mdev), -ETIMEDOUT);
    req = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_REQUEST);
    rel = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE);
    CHECK(req >= 0 && rel > req);
    CHECK(!st()->oob_held);

    // a grant that comes after the timeout is acked with the release, so the next request does
    // not take it as its own
    F.late_grant = true;
    F.nlog = 0;
    a7xx_dump(&F.mdev);
    rel = find_v(WIN_GMU, MW(A7XX_GMU_HOST2GMU_INTR_SET), OOB_GPU_RELEASE);
    int ack = find_v(WIN_GMU, MW(A7XX_GMU_GMU2HOST_INTR_CLR), OOB_GPU_GRANTED);
    CHECK(rel >= 0 && ack > rel);
    CHECK_EQ(fake_reg(F.gmuw, MW(A7XX_GMU_GMU2HOST_INTR_INFO)) & OOB_GPU_GRANTED, 0);
    F.late_grant = false;
    CHECK_EQ(a7xx_gmu_oob_set(&F.mdev, A7XX_OOB_GPU), -ETIMEDOUT);
    CHECK_EQ(F.gx_off_access, 0);
}

TEST_MAIN("a7xx",
    T(missing_sqe_powers_off),
    T(sqe_and_ring_are_gpu_read_only),
    T(cp_buffer_iova_failure_puts_bo),
    T(zap_headers_at_odd_offset),
    T(hw_init_follows_spec_list),
    T(sqe_copy_skips_first_word),
    T(ring_start_packets_in_order),
    T(reglist_matches_spec),
    T(reglist_is_filled_before_me_init),
    T(zap_places_segments),
    T(zap_only_on_cold_start),
    T(stage_2_stops_after_secure_mode),
    T(cp_timeout_powers_off),
    T(wptr_write_retries_through_fence),
    T(wptr_fence_that_never_accepts_powers_off),
    T(zap_failure_powers_off),
    T(zap_resumes_interrupted_calls),
    T(sip_call_unavailable_is_skipped),
    T(zap_without_carveout_fails),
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
    T(gpucc_gmu_rate_failure_undoes),
    T(start_without_stage_keeps_gpu_running),
    T(stage_2_takes_no_interrupt),
    T(interrupt_request_failure_powers_off),
    T(submit_matches_spec_without_switch),
    T(submit_switches_tables_when_the_space_changes),
    T(submit_signals_the_fence_word),
    T(completed_reads_the_fence_word),
    T(submit_wptr_retries_while_gx_powers_up),
    T(submit_fence_that_never_accepts_takes_words_back),
    T(full_ring_is_refused),
    T(interrupt_follows_spec_order_and_wakes_waiters),
    T(fence_ack_clears_the_interrupt_bits),
    T(selftest_ibs_write_their_markers),
    T(dump_holds_oob_for_gx_reads),
    T(irq_stop_frees_the_line_under_oob),
    T(irq_stop_without_oob_keeps_the_line),
    T(fenced_writes_hold_the_ahb_fence_lock),
    T(submit_rollback_restores_the_loaded_table),
    T(wptr_before_the_grant_is_caught),
    T(oob_request_without_grant_is_released))
