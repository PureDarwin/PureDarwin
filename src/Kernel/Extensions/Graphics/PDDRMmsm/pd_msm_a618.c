// the a618 on sc7180 (lenovo duet 3, acer chromebook 513): its gmu, rscc and pdc, its gpu oob and
// its gpu register init, as observed on the duet 3 [a618 spec]. The rest is the a6xx code's
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/pd_providers.h>

#include "pd_msm_a6xx.h"

// a6xx_gmu.xml's names; the windows' words are the gpu word space's (spec 3)
#define GMU_GX_SPTPRAC_POWER_CONTROL    0x1a881
#define GMU_BOOT_SLUMBER_OPTION         0x1cbf8
#define GMU_GX_VOTE_IDX                 0x1cbf9
#define GMU_MX_VOTE_IDX                 0x1cbfa
#define GMU_DCVS_ACK_OPTION             0x1cbfc
#define GMU_DCVS_PERF_SETTING           0x1cbfd
#define GMU_DCVS_BW_SETTING             0x1cbfe
#define GMU_DCVS_RETURN                 0x1cbff
#define GMU_CORE_FW_VERSION             0x1d3f8
#define GMU_ICACHE_CONFIG               0x1f400
#define GMU_DCACHE_CONFIG               0x1f401
#define GMU_SYS_BUS_CONFIG              0x1f40f
#define GMU_CM3_SYSRESET                0x1f800
#define GMU_CM3_BOOT_CONFIG             0x1f801
#define GMU_CM3_FW_INIT_RESULT          0x1f81c
#define GMU_CM3_CFG                     0x1f82d
#define GMU_PWR_COL_INTER_FRAME_CTRL    0x1f8c0
#define GMU_SPTPRAC_PWR_CLK_STATUS      0x1f8d0
#define GMU_RPMH_CTRL                   0x1f8e8
#define GMU_PWR_COL_CP_MSG              0x1f900
#define GMU_PWR_COL_CP_RESP             0x1f901
#define GMU_HFI_CTRL_STATUS             0x1f980
#define GMU_HFI_SFR_ADDR                0x1f982
#define GMU_HFI_QTBL_INFO               0x1f984
#define GMU_HFI_QTBL_ADDR               0x1f985
#define GMU_HFI_CTRL_INIT               0x1f986
#define GMU_GMU2HOST_INTR_CLR           0x1f991
#define GMU_GMU2HOST_INTR_INFO          0x1f992
#define GMU_GMU2HOST_INTR_MASK          0x1f993
#define GMU_HOST2GMU_INTR_SET           0x1f994
#define GMU_GENERAL_7                   0x1f9cc
#define GMU_AO_HOST_INTERRUPT_CLR       0x23b04
#define GMU_AO_HOST_INTERRUPT_MASK      0x23b06
#define GMU_AHB_FENCE_RANGE_0           0x23b11
// a6xx.xml's cx_mem domain, from the gpu node's second window
#define SYSTEM_CACHE_CNTL_0             0x0001
#define SYSTEM_CACHE_CNTL_1             0x0002

#define GMU_CM3_ITCM_START              0x1b400
#define RSCC_IN_GMU                     0x23000     // spec 3: the rscc block, inside the gmu window
#define FW_INIT_DONE                    0xbabeface  // spec 8.1 step 7
#define HFI_QTBL                        0x60009000  // spec 8.1 step 4
#define PWR_COL_CP_MSG                  0x60005003
#define HFI_SFR                         0x06018000

// the host-to-gmu and gmu-to-host bits these steps used (spec 8.1, 8.3)
#define OOB_BOOT_SET                    (1u << 22)
#define OOB_BOOT_CHECK                  (1u << 30)
#define OOB_BOOT_CLEAR                  (1u << 30)
#define OOB_DCVS_SET                    (1u << 23)
#define OOB_DCVS_CHECK                  (1u << 31)
#define OOB_DCVS_CLEAR                  (1u << 31)
#define OOB_GPU_SET                     (1u << 16)
#define OOB_GPU_CHECK                   (1u << 24)
#define OOB_GPU_CLEAR                   (1u << 24)
#define INTR_MSGQ                       (1u << 0)

static struct clk *
a618_clk(struct device_node *np, const char *name)
{
    int i = of_property_match_string(np, "clock-names", name);

    return (i < 0 ? ERR_PTR(-ENOENT) : of_clk_get(np, i));
}

// spec 2: gmu windows "gmu", "gmu_pdc", "gmu_pdc_seq", no "rscc"; the gpu's second is "cx_mem"
static int
a618_gmu_find(struct pd_msm_dev *mdev, struct a6xx_state *st)
{
    struct device *dev = &mdev->pdev->dev;

    st->gmu_np = of_parse_phandle(dev->of_node, "qcom,gmu", 0);
    if (st->gmu_np == NULL) {
        dev_err(dev, "a618: no qcom,gmu\n");
        return (-ENODEV);
    }
    st->gmu = of_iomap(st->gmu_np, 0);
    st->pdc = of_iomap(st->gmu_np, 1);
    st->pdc_seq = of_iomap(st->gmu_np, 2);
    st->cx_mem = of_iomap(dev->of_node, 1);
    if (st->gmu == NULL || st->pdc == NULL || st->pdc_seq == NULL || st->cx_mem == NULL) {
        dev_err(dev, "a618: cannot map the gmu, pdc, pdc sequencer or cx_mem windows\n");
        return (-ENOMEM);
    }
    st->rscc = (u8 __iomem *)st->gmu + RSCC_IN_GMU;
    st->gmu_clk = a618_clk(st->gmu_np, "gmu");
    st->axi_clk = a618_clk(st->gmu_np, "axi");
    if (IS_ERR(st->gmu_clk) || IS_ERR(st->axi_clk)) {
        dev_err(dev, "a618: gmu clocks missing\n");
        return (-ENODEV);
    }
    return (0);
}

// spec 9: cx, then memnoc, the gmu root at 200 MHz and its branch, cxo and axi
static int
a618_gmu_power(struct pd_msm_dev *mdev, struct a6xx_state *st)
{
    struct clk *memnoc, *cxo;
    int error;

    if (st->gmu_powered)
        return (0);
    if ((error = pd_power_domains_on(st->gmu_np)) != 0) {
        printf("pd msm: a618: cx did not come on: %d\n", error);
        return (error);
    }
    memnoc = a618_clk(st->gmu_np, "memnoc");
    cxo = a618_clk(st->gmu_np, "cxo");
    if (IS_ERR(memnoc) || IS_ERR(cxo))
        return (-ENODEV);
    if ((error = clk_prepare_enable(memnoc)) != 0 ||
        (error = clk_set_rate(st->gmu_clk, 200000000)) != 0 ||
        (error = clk_prepare_enable(st->gmu_clk)) != 0 ||
        (error = clk_prepare_enable(cxo)) != 0 ||
        (error = clk_prepare_enable(st->axi_clk)) != 0) {
        printf("pd msm: a618: gmu clocks: %d\n", error);
        return (error);
    }
    printf("pd msm: a618: gmu powered, gmu %lu Hz\n", clk_get_rate(st->gmu_clk));
    st->gmu_powered = true;
    return (0);
}

// spec 7, in the order written: rscc, its sequencer, the pdc sequencer, two tcs, the pdc on
static const struct { u16 off; u32 v; } sA618Rscc[] = {
    { 0x010, 0x01000000 }, { 0x02c, 1 }, { 0x038, 0 }, { 0x034, 0 }, { 0x040, 0 },
    { 0x03c, 0 }, { 0x048, 0x80000000 }, { 0x044, 0 }, { 0x400, 0 },
    { 0x020, 0x4520 }, { 0x024, 0x4510 }, { 0x028, 0x4514 },
    { 0x600, 0xa7a506a0 }, { 0x604, 0xa1e6a6e7 }, { 0x608, 0xa2e081e1 },
    { 0x60c, 0xe9a982e2 }, { 0x610, 0x0020e8a8 },
};
static const u32 sA618PdcSeq[] = { 0xfebea1e1, 0xa5a4a3a2, 0x8382a6e0, 0xbce3e284, 0x002081fc };

#define PDC_TCS1            0x55c8
#define PDC_TCS3            0x5758
#define PDC_SEQ_START_ADDR  0x4520
#define PDC_ENABLE          0x4500

// a tcs: control at +0, enable bank +4, wait bank +8, then commands of four words from +0xc
static void
pdc_tcs(struct a6xx_state *st, u32 tcs, const u32 data[3])
{
    static const u32 addr[3] = { 0x30010, 0x30000, 0x30090 };
    u8 __iomem *p = (u8 __iomem *)st->pdc + tcs;

    writel(7, p + 0x4);
    writel(0, p + 0x8);
    writel(0, p + 0x0);
    for (int i = 0; i < 3; i++) {
        writel(0x00010108, p + 0xc + 0x10 * i);
        writel(addr[i], p + 0x10 + 0x10 * i);
        writel(data[i], p + 0x14 + 0x10 * i);
    }
}

static void
a618_rscc_init(struct a6xx_state *st)
{
    static const u32 sleep[3] = { 1, 0, 0 }, active[3] = { 2, 2, 3 };

    for (int i = 0; i < nitems(sA618Rscc); i++)
        writel(sA618Rscc[i].v, (u8 __iomem *)st->rscc + sA618Rscc[i].off);
    for (int i = 0; i < nitems(sA618PdcSeq); i++)
        writel(sA618PdcSeq[i], (u8 __iomem *)st->pdc_seq + 4 * i);
    pdc_tcs(st, PDC_TCS1, sleep);
    pdc_tcs(st, PDC_TCS3, active);
    writel(0, (u8 __iomem *)st->pdc + PDC_SEQ_START_ADDR);
    writel(0x80000001, (u8 __iomem *)st->pdc + PDC_ENABLE);
    wmb();
    st->rscc_done = true;
    printf("pd msm: a618: rscc and pdc programmed\n");
}

// the gmu's memory [a618 spec 8.4]: one page, the debug and log buffers and the hfi queues, mapped
// through the gmu's smmu bank before the first boot
static const struct { u32 va, size; } sA618GmuRanges[] = {
    { 0x60000000, 0x1000 }, { 0x60001000, 0x4000 }, { 0x60005000, 0x4000 }, { 0x60009000, 0x4000 },
};

#define GMU_IMAGE_MAX       0x8000      // spec 8.1 step 3: the image fills the tcm windows

// a630_gmu.bin is one image, not the a690's blocks; start places it (spec 8.1 step 3)
static int
a618_gmu_load(struct pd_msm_dev *mdev, struct a6xx_state *st, const struct firmware *fw)
{
    if (fw->size == 0 || (fw->size & 3) != 0 || fw->size > GMU_IMAGE_MAX) {
        printf("pd msm: a618: gmu image of %zu bytes\n", fw->size);
        return (-EINVAL);
    }
    // a start that failed part way keeps what it mapped: only the missing ranges are added
    for (int i = 0; i < nitems(sA618GmuRanges); i++) {
        struct a6xx_gmu_mem *m = NULL;

        for (int k = 0; k < st->nmem && m == NULL; k++) {
            if (st->mem[k].gmu_va == sA618GmuRanges[i].va)
                m = &st->mem[k];
        }
        if (m == NULL && (m = a6xx_gmu_alloc(mdev, st, sA618GmuRanges[i].va,
                                             sA618GmuRanges[i].size)) == NULL)
            return (-ENOMEM);
        if (m->gmu_va == (HFI_QTBL & ~0xfffu))
            st->hfi = m;
    }
    st->gmu_image = fw;
    return (0);
}

// spec 8.1 step 3: the whole file, from GMU_CM3_ITCM_START up, in 32-bit writes
static void
a618_gmu_place(struct a6xx_state *st)
{
    const u8 *p = st->gmu_image->data;

    for (u32 i = 0; i < st->gmu_image->size; i += 4) {
        u32 w;

        memcpy(&w, p + i, 4);
        gmu_write(st, GMU_CM3_ITCM_START + i / 4, le32_to_cpu(w));
    }
    wmb();
}

// set a host-to-gmu bit and wait for its gmu-to-host answer, which is then cleared
static int
gmu_handshake(struct a6xx_state *st, u32 set, u32 check, int us, const char *what)
{
    int i;

    gmu_write(st, GMU_HOST2GMU_INTR_SET, set);
    for (i = 0; (gmu_read(st, GMU_GMU2HOST_INTR_INFO) & check) == 0; i++) {
        if (i * 10 >= us) {
            printf("pd msm: a618: %s not answered, info 0x%08x\n", what,
                   gmu_read(st, GMU_GMU2HOST_INTR_INFO));
            return (-ETIMEDOUT);
        }
        udelay(10);
    }
    gmu_write(st, GMU_GMU2HOST_INTR_CLR, check);
    return (0);
}

// spec 8.4: the queue table at 0x60009000, three queues of 1024 words behind it
#define A618_HFI_Q0              0x6000a000      // host to gmu
#define A618_HFI_Q1              0x6000b000      // gmu to host: the acknowledgements
#define A618_HFI_Q2              0x6000c000
#define A618_HFI_QWORDS          1024
#define QH_READ             10
#define QH_WRITE            11
#define HFI_ACK             0x7e

static u32 *
a618_hfi_at(struct a6xx_state *st, u32 va)
{
    return ((u32 *)((u8 *)st->hfi->cpu + (va - st->hfi->gmu_va)));
}

static u32 *
a618_hfi_qhdr(struct a6xx_state *st, int q)
{
    return (a618_hfi_at(st, HFI_QTBL) + 6 + 12 * q);
}

// written fresh before every boot, so the queues start empty
static void
a618_hfi_table_init(struct a6xx_state *st)
{
    static const u32 addr[3] = { A618_HFI_Q0, A618_HFI_Q1, A618_HFI_Q2 }, type[3] = { 0xa00, 0xa04, 0xa05 };
    u32 *t = a618_hfi_at(st, HFI_QTBL);

    memset(t, 0, (6 + 3 * 12) * 4);
    t[0] = 0; t[1] = (6 + 3 * 12) * 4; t[2] = 6; t[3] = 12; t[4] = 3; t[5] = 3;
    for (int q = 0; q < 3; q++) {
        u32 *h = a618_hfi_qhdr(st, q);

        h[0] = 1;
        h[1] = addr[q];
        h[2] = type[q];
        h[3] = A618_HFI_QWORDS;
        h[6] = h[7] = h[8] = 1;
    }
    st->hfi_seq = 1;
    wmb();
}

// one message: header id, size in words with the header, type 0, sequence from 1; packed, no
// padding. The gmu answers with id 0x7e: the request's header without its size, then an error
static int
a618_hfi_send(struct a6xx_state *st, u32 id, const u32 *payload, u32 n)
{
    u32 *qh = a618_hfi_qhdr(st, 0), *q = a618_hfi_at(st, A618_HFI_Q0);
    u32 *ah = a618_hfi_qhdr(st, 1), *aq = a618_hfi_at(st, A618_HFI_Q1);
    u32 w = qh[QH_WRITE], hdr = id | (n + 1) << 8 | (st->hfi_seq++ & 0xfff) << 20;
    int error;

    q[w] = hdr;
    for (u32 i = 0; i < n; i++)
        q[(w + 1 + i) % A618_HFI_QWORDS] = payload[i];
    wmb();
    qh[QH_WRITE] = (w + n + 1) % A618_HFI_QWORDS;
    wmb();
    if ((error = gmu_handshake(st, INTR_MSGQ, INTR_MSGQ, 10000, "hfi message")) != 0)
        return (error);
    u32 r = ah[QH_READ];
    if (r == ah[QH_WRITE]) {
        printf("pd msm: a618: hfi %u: doorbell but no acknowledgement\n", id);
        return (-EIO);
    }
    rmb();
    u32 a0 = aq[r], a1 = aq[(r + 1) % A618_HFI_QWORDS], err = aq[(r + 2) % A618_HFI_QWORDS];
    ah[QH_READ] = (r + ((a0 >> 8) & 0xff)) % A618_HFI_QWORDS;
    wmb();
    if ((a0 & 0xff) != HFI_ACK || a1 != (hdr & ~0xff00u) || err != 0) {
        printf("pd msm: a618: hfi %u: acknowledgement 0x%08x 0x%08x error %u\n", id, a0, a1, err);
        return (-EIO);
    }
    return (0);
}

// spec 8.4's five messages, as sent: the debug buffer, the host's version, the gx and gmu levels
// (index, vote, kHz), the bus table, then the start
static const u32 sA618HfiInit[4] = { 0, 0x60001000, 0x4000, 1 };
static const u32 sA618Version[1] = { 0x100a0000 };
static const u32 sA618Perf[42] = {
    9, 2,
    0x00000000, 0,       0x00400202, 180000,  0x00400202, 267000,  0x00800203, 355000,
    0x00c00204, 430000,  0x01000205, 565000,  0x01400306, 650000,  0x01800307, 800000,
    0x01a00308, 825000,
    [36] = 0x00400202, 200000,
};
static const u32 sA618Bw[159] = {
    1, 1, 3, 1, 1,
    [5] = 0x0005007c,
    [11] = 0x40000000,
    [17] = 0x60000001,
    [23] = 0x00050000, 0x0005003c, 0x0005000c,
    [31] = 0x40000000, 0x40000000, 0x40000000,
};

static int
a618_hfi_start(struct pd_msm_dev *mdev, struct a6xx_state *st)
{
    int error, i;

    gmu_write(st, GMU_HFI_CTRL_INIT, 1);
    for (i = 0; gmu_read(st, GMU_HFI_CTRL_STATUS) != 1; i++) {
        if (i == 1000) {
            printf("pd msm: a618: hfi never ready\n");
            return (-ETIMEDOUT);
        }
        udelay(10);
    }
    if ((error = a618_hfi_send(st, 0, sA618HfiInit, nitems(sA618HfiInit))) != 0 ||
        (error = a618_hfi_send(st, 1, sA618Version, nitems(sA618Version))) != 0 ||
        (error = a618_hfi_send(st, 4, sA618Perf, nitems(sA618Perf))) != 0 ||
        (error = a618_hfi_send(st, 3, sA618Bw, nitems(sA618Bw))) != 0 ||
        (error = a618_hfi_send(st, 5, NULL, 0)) != 0)
        return (error);
    printf("pd msm: a618: hfi started\n");
    return (0);
}

// spec 8.3 step 1: the gpu's level through the gmu's dcvs registers, not hfi
static int
a618_dcvs_vote(struct a6xx_state *st, u32 perf)
{
    int error;

    gmu_write(st, GMU_DCVS_ACK_OPTION, 0);
    gmu_write(st, GMU_DCVS_PERF_SETTING, perf);
    gmu_write(st, GMU_DCVS_BW_SETTING, 0xff);
    if ((error = gmu_handshake(st, OOB_DCVS_SET, OOB_DCVS_CHECK, 10000, "dcvs vote")) != 0)
        return (error);
    gmu_write(st, GMU_HOST2GMU_INTR_SET, OOB_DCVS_CLEAR);
    return (gmu_read(st, GMU_DCVS_RETURN) == 0 ? 0 : -EIO);
}

static int
a618_gmu_start(struct pd_msm_dev *mdev, struct a6xx_state *st)
{
    int error, i;

    if (!st->rscc_done)
        a618_rscc_init(st);
    a618_hfi_table_init(st);
    // spec 8.1
    gmu_write(st, GMU_AO_HOST_INTERRUPT_CLR, 0xffffffff);
    gmu_write(st, GMU_AO_HOST_INTERRUPT_MASK, 0xffffffd6);
    gmu_write(st, GMU_GENERAL_7, 1);
    a618_gmu_place(st);
    gmu_write(st, GMU_CM3_FW_INIT_RESULT, 0);
    gmu_write(st, GMU_CM3_BOOT_CONFIG, 2);
    gmu_write(st, GMU_HFI_QTBL_ADDR, HFI_QTBL);
    gmu_write(st, GMU_HFI_QTBL_INFO, 1);
    gmu_write(st, GMU_AHB_FENCE_RANGE_0, 0x802800a0);
    gmu_write(st, GMU_CM3_CFG, 0x00004052);
    gmu_write(st, GMU_HFI_SFR_ADDR, HFI_SFR);
    gmu_write(st, GMU_PWR_COL_CP_MSG, PWR_COL_CP_MSG);
    gmu_write(st, GMU_SYS_BUS_CONFIG, 1);
    gmu_write(st, GMU_ICACHE_CONFIG, 1);
    gmu_write(st, GMU_DCACHE_CONFIG, 1);
    gmu_write(st, GMU_PWR_COL_INTER_FRAME_CTRL, 0x09c40400);
    gmu_write(st, GMU_RPMH_CTRL, 0x00000f11);
    gmu_write(st, GMU_CM3_SYSRESET, 1);
    gmu_write(st, GMU_PWR_COL_CP_RESP, 0);
    gmu_write(st, GMU_CM3_SYSRESET, 0);
    for (i = 0; gmu_read(st, GMU_CM3_FW_INIT_RESULT) != FW_INIT_DONE; i++) {
        if (i == 1000) {
            printf("pd msm: a618: gmu never initialised, result 0x%08x\n",
                   gmu_read(st, GMU_CM3_FW_INIT_RESULT));
            mdev->gpu.iommu->dump_fault(mdev->gpu.iommu_priv);
            return (-ETIMEDOUT);
        }
        udelay(10);
    }
    printf("pd msm: a618: gmu up after ~%d us, fw 0x%08x\n", i * 10,
           gmu_read(st, GMU_CORE_FW_VERSION));
    // the boot oob: the gmu takes the gx and mx levels, released once the cp runs (oob_gpu)
    gmu_write(st, GMU_BOOT_SLUMBER_OPTION, 0);
    gmu_write(st, GMU_GX_VOTE_IDX, 8);
    gmu_write(st, GMU_MX_VOTE_IDX, 3);
    if ((error = gmu_handshake(st, OOB_BOOT_SET, OOB_BOOT_CHECK, 10000, "boot oob")) != 0)
        return (error);
    st->boot_oob = true;
    gmu_write(st, GMU_GX_SPTPRAC_POWER_CONTROL, 0x00778000);

    if ((error = a618_hfi_start(mdev, st)) != 0)
        return (error);
    gmu_write(st, GMU_GMU2HOST_INTR_CLR, 0xffffffff);
    gmu_write(st, GMU_GMU2HOST_INTR_MASK, 0xff7fffff);      // only CM3_FAULT
    // spec 8.3 steps 1 and 3: the top level, then the system cache
    if ((error = a618_dcvs_vote(st, 0x30000008)) != 0)
        return (error);
    writel(0x16c6318c, (u8 __iomem *)st->cx_mem + 4 * SYSTEM_CACHE_CNTL_1);
    writel(3, (u8 __iomem *)st->cx_mem + 4 * SYSTEM_CACHE_CNTL_0);
    return (0);
}

// spec 8.3 steps 4 and 10: bit 16 asks for the gpu, 24 grants and releases it. The first
// release also ends the boot oob that start began
static int
a618_oob_gpu(struct a6xx_state *st, bool request)
{
    if (request)
        return (gmu_handshake(st, OOB_GPU_SET, OOB_GPU_CHECK, 10000, "gpu oob"));
    gmu_write(st, GMU_HOST2GMU_INTR_SET, OOB_GPU_CLEAR);
    if (st->boot_oob) {
        gmu_write(st, GMU_HOST2GMU_INTR_SET, OOB_BOOT_CLEAR);
        st->boot_oob = false;
    }
    return (0);
}

// spec appendix A, as written at every power-up: words in the gpu's space, the gmu's from 0x1a800
static const struct { u32 word, v; } sA618Init[] = {
    { 0x03c45, 0x00000000 },    // GBIF_HALT
    { 0x00016, 0x00000000 },    // RBBM_GBIF_HALT (reads 0xdeafbead here, spec 3)
    { 0x0f803, 0x00000000 },    // RBBM_SECVID_TSB_CNTL
    { 0x0f800, 0x00000000 },    // RBBM_SECVID_TSB_TRUSTED_BASE
    { 0x0f801, 0x00000000 },
    { 0x0f802, 0x00000000 },    // RBBM_SECVID_TSB_TRUSTED_SIZE
    { 0x00842, 0x00000001 },    // CP_ADDR_MODE_CNTL
    { 0x00c01, 0x00000001 },    // VSC_ADDR_MODE_CNTL
    { 0x08601, 0x00000001 },    // GRAS_ADDR_MODE_CNTL
    { 0x08e05, 0x00000001 },    // RB_ADDR_MODE_CNTL
    { 0x09e01, 0x00000001 },    // PC_ADDR_MODE_CNTL
    { 0x0be05, 0x00000001 },    // HLSQ_ADDR_MODE_CNTL
    { 0x0a601, 0x00000001 },    // VFD_ADDR_MODE_CNTL
    { 0x09601, 0x00000001 },    // VPC_ADDR_MODE_CNTL
    { 0x00e00, 0x00000001 },    // UCHE_ADDR_MODE_CNTL
    { 0x0ae01, 0x00000001 },    // SP_ADDR_MODE_CNTL
    { 0x0b601, 0x00000001 },    // TPL1_ADDR_MODE_CNTL
    { 0x0f810, 0x00000001 },    // RBBM_SECVID_TSB_ADDR_MODE_CNTL
    { 0x00010, 0x00000003 },    // RBBM_VBIF_CLIENT_QOS_CNTL
    { 0x0050b, 0xffffffff },    // RBBM_PERFCTR_GPU_BUSY_MASKED
    { 0x00e05, 0xffffffc0 },    // UCHE_WRITE_RANGE_MAX
    { 0x00e06, 0x0001ffff },
    { 0x00e09, 0xfffff000 },    // UCHE_TRAP_BASE
    { 0x00e0a, 0x0001ffff },
    { 0x00e07, 0xfffff000 },    // UCHE_WRITE_THRU_BASE
    { 0x00e08, 0x0001ffff },
    { 0x00e0b, 0x00100000 },    // UCHE_GMEM_RANGE_MIN
    { 0x00e0c, 0x00000000 },
    { 0x00e0d, 0x0017ffff },    // UCHE_GMEM_RANGE_MAX
    { 0x00e0e, 0x00000000 },
    { 0x00e18, 0x00000804 },    // UCHE_FILTER_CNTL
    { 0x00e17, 0x00000004 },    // UCHE_CACHE_WAYS
    { 0x008c2, 0x010000c0 },    // CP_ROQ_THRESHOLDS_2
    { 0x008c1, 0x8040362c },    // CP_ROQ_THRESHOLDS_1
    { 0x008c3, 0x00000080 },    // CP_MEM_POOL_SIZE
    { 0x09e00, 0x00180000 },    // PC_DBG_ECO_CNTL
    { 0x0098d, 0x00000001 },    // CP_AHB_CNTL
    { 0x00500, 0x00000001 },    // RBBM_PERFCTR_CNTL
    { 0x008d0, 0x00000000 },    // CP_PERFCTR_CP_SEL[0]
    { 0x08e08, 0x00000002 },    // RB_NC_MODE_CNTL
    { 0x0b604, 0x00000002 },    // TPL1_NC_MODE_CNTL
    { 0x0ae02, 0x00000002 },    // SP_NC_MODE_CNTL
    { 0x00e01, 0x00200000 },    // UCHE_MODE_CNTL
    { 0x00534, 0x00000000 },    // RBBM_NC_MODE_CNTL
    { 0x0001f, 0x401fffff },    // RBBM_INTERFACE_HANG_INT_CNTL
    { 0x00e19, 0x00000081 },    // UCHE_CLIENT_PF
    { 0x23b0e, 0xff000000 },    // GPU_GMU_AO_GPU_CX_BUSY_MASK
    { 0x1f841, 0x00000020 },    // GMU_CX_GMU_POWER_COUNTER_SELECT_0
    { 0x1f840, 0x00000001 },    // GMU_CX_GMU_POWER_COUNTER_ENABLE
    { 0x0084f, 0x0000000b },    // CP_PROTECT_CNTL
    { 0x00850, 0x13fc0000 },    // CP_PROTECT[0]
    { 0x00851, 0x00140501 },
    { 0x00852, 0x0bd0050b },
    { 0x00853, 0x8000050e },
    { 0x00854, 0x80000510 },
    { 0x00855, 0x80000534 },
    { 0x00856, 0x82080800 },
    { 0x00857, 0x802008a0 },
    { 0x00858, 0x809008ab },
    { 0x00859, 0x02b808de },
    { 0x0085a, 0x81340900 },
    { 0x0085b, 0x89c8098d },
    { 0x0085c, 0x80040e00 },
    { 0x0085d, 0x80300e03 },
    { 0x0085e, 0x830c3c00 },
    { 0x0085f, 0x7ffc3cc4 },
    { 0x00860, 0x873c8630 },
    { 0x00861, 0x80008e00 },
    { 0x00862, 0x80008e08 },
    { 0x00863, 0x807c8e50 },
    { 0x00864, 0x876c9624 },
    { 0x00865, 0x80049e70 },
    { 0x00866, 0x861c9e78 },
    { 0x00867, 0x873ca630 },
    { 0x00868, 0x8000ae02 },
    { 0x00869, 0x8cbcae50 },
    { 0x0086a, 0x8000b604 },
    { 0x0086b, 0x8004be02 },
    { 0x0086c, 0xdf7cbe20 },
    { 0x0086d, 0xaffcf000 },
    { 0x0086e, 0x7ffcfc00 },
    { 0x0086f, 0x80011c00 },    // CP_PROTECT[31]
};

// then the a6xx code's RBBM_INT_0_MASK, and the secure query, which this part answers with "absent"
static int
a618_hw_init(struct pd_msm_dev *mdev, struct a6xx_state *st)
{
    for (int i = 0; i < nitems(sA618Init); i++) {
        if (sA618Init[i].word >= GMU_WINDOW_WORD)
            gmu_write(st, sA618Init[i].word, sA618Init[i].v);
        else
            gpu_write(mdev, sA618Init[i].word, sA618Init[i].v);
    }
    printf("pd msm: a618: gpu registers set, rbbm_status 0x%08x\n", gpu_read(mdev, 0x0210));
    return (a6xx_sip_c1b());
}

const struct a6xx_chip a6xx_chip_a618 = {
    .sqe_fw = "qcom/a630_sqe.fw",
    .gmu_fw = "qcom/a630_gmu.bin",
    .zap_fw = NULL,
    // spec 8.3 step 7 saw 0x0800020c, with the host reporting the read pointer by packet (8.5);
    // this driver waits on the cp's own write-back, as on the a690
    .rb_cntl = 0x0000020c,
    .gmu_find = a618_gmu_find,
    .gmu_power = a618_gmu_power,
    .gmu_load = a618_gmu_load,
    .gmu_start = a618_gmu_start,
    .oob_gpu = a618_oob_gpu,
    .hw_init = a618_hw_init,
};
