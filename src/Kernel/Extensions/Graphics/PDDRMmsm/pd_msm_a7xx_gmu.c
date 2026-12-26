// the x1e80100 gmu: its node, clocks and memory, its image, boot, hfi, oob and power off
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/pd_providers.h>

#include "pd_msm_a7xx.h"

#define ITCM_END        0x4000
#define DTCM_BASE       0x10004000
#define DTCM_END        0x10008000

#define HFI_TABLE       0x60008000
#define HFI_QUEUES      3
#define HFI_QWORDS      1024
#define QH_READ         10
#define QH_WRITE        11
#define HFI_HDR(id, size, type, seq)    ((id) | (size) << 8 | (type) << 16 | ((seq) & 0xfff) << 20)
#define HFI_ACK         1

#define HFI_PERF_TABLE          4
#define HFI_BW_TABLE            3
#define HFI_ACD_TABLE           7       // no name in the allowed sources (spec 5.6)
#define HFI_MSG_11              11      // the same
#define HFI_START               10
#define HFI_CORE_FW_START       14
#define HFI_GX_BW_PERF_VOTE     30
#define HFI_PREPARE_SLUMBER     33

#define HFI_ACK_US      500000          // the first perf vote took 17 ms (spec 5.2 step 17)
#define GMU_INIT_US     200000          // about 4.5 ms cold (spec 5.2 step 13)
#define OOB_US          100000
#define POWER_STATE_US  650000          // spec 5.8 step 1

#define OOB_GPU_REQUEST (1u << 30)      // spec 5.5: not the A6XX_GMU_OOB bits of the xml
#define OOB_GPU_GRANTED (1u << 31)
#define OOB_GPU_RELEASE (1u << 31)

static const char *const sClockNames[A7XX_NCLKS] = {
    [A7XX_CLK_AHB] = "ahb", [A7XX_CLK_MEMNOC] = "memnoc", [A7XX_CLK_GMU] = "gmu",
    [A7XX_CLK_CXO] = "cxo", [A7XX_CLK_AXI] = "axi", [A7XX_CLK_HUB] = "hub",
    [A7XX_CLK_DEMET] = "demet",
};

// until (readl(base + off) & mask) == want, every 10 us for up to us microseconds
static bool
reg_poll(void __iomem *base, u32 off, u32 mask, u32 want, u32 us)
{
    for (u32 t = 0; t <= us; t += 10) {
        if ((readl((u8 __iomem *)base + off) & mask) == want)
            return (true);
        udelay(10);
    }
    return (false);
}

static bool
gmu_poll(struct a7xx_state *st, u32 word, u32 mask, u32 want, u32 us)
{
    return (reg_poll(st->gmu, (word - A7XX_GMU_WINDOW_WORD) * 4, mask, want, us));
}

static bool
gpu_poll(struct pd_msm_dev *mdev, u32 word, u32 mask, u32 want, u32 us)
{
    return (reg_poll(mdev->gpu.mmio, word * 4, mask, want, us));
}

int
a7xx_gmu_find(struct pd_msm_dev *mdev, struct a7xx_state *st)
{
    struct device_node *np = mdev->pdev->dev.of_node;

    st->gmu_np = of_parse_phandle(np, "qcom,gmu", 0);
    if (st->gmu_np == NULL) {
        printf("pd msm: a7xx: no qcom,gmu\n");
        return (-ENODEV);
    }
    st->gmu = of_iomap(st->gmu_np, 0);
    st->rscc = of_iomap(st->gmu_np, 1);
    st->pdc = of_iomap(st->gmu_np, 2);
    st->cx_mem = of_iomap(np, 1);       // spec 2: reg 1 of the gpu is cx_mem
    if (st->gmu == NULL || st->rscc == NULL || st->pdc == NULL || st->cx_mem == NULL) {
        printf("pd msm: a7xx: cannot map the gmu windows\n");
        return (-ENOMEM);
    }
    for (int i = 0; i < A7XX_NCLKS; i++) {
        int n = of_property_match_string(st->gmu_np, "clock-names", sClockNames[i]);

        st->clks[i] = n < 0 ? ERR_PTR(-ENOENT) : of_clk_get(st->gmu_np, n);
        if (IS_ERR(st->clks[i])) {
            printf("pd msm: a7xx: gmu clock %s: %ld\n", sClockNames[i], PTR_ERR(st->clks[i]));
            return (-ENODEV);
        }
    }
    return (0);
}

static int
clk_on(struct a7xx_state *st, int i)
{
    int error = clk_prepare_enable(st->clks[i]);

    if (error != 0)
        printf("pd msm: a7xx: gmu clock %s did not start: %d\n", sClockNames[i], error);
    else
        st->clk_on[i] = true;
    return (error);
}

static void
clk_off(struct a7xx_state *st, int i)
{
    if (!st->clk_on[i])
        return;
    clk_disable_unprepare(st->clks[i]);
    st->clk_on[i] = false;
}

// spec 5.2: once per boot, before the first gmu start
static const struct { u16 off; u32 v; } sRscc[] = {
    { 0x010, 0x01000000 }, { 0x02c, 1 }, { 0x038, 0 }, { 0x034, 0 }, { 0x040, 0 },
    { 0x03c, 0 }, { 0x048, 0x80000021 }, { 0x044, 0 }, { 0x400, 0 },
    { 0x020, 0x4520 }, { 0x024, 0x4510 }, { 0x028, 0x4514 },
    { A7XX_RSCC_SEQ_MEM_0_DRV0 + 0x0, 0xeaaae5a0 }, { A7XX_RSCC_SEQ_MEM_0_DRV0 + 0x4, 0xe1a1ebab },
    { A7XX_RSCC_SEQ_MEM_0_DRV0 + 0x8, 0xa2e0a581 }, { A7XX_RSCC_SEQ_MEM_0_DRV0 + 0xc, 0xecac82e2 },
    { A7XX_RSCC_SEQ_MEM_0_DRV0 + 0x10, 0x0020edad },
};

static void
rscc_init(struct a7xx_state *st)
{
    for (int i = 0; i < nitems(sRscc); i++)
        writel(sRscc[i].v, (u8 __iomem *)st->rscc + sRscc[i].off);
    writel(0, (u8 __iomem *)st->pdc + A7XX_PDC_GPU_SEQ_START_ADDR);
    writel(0x80000001, (u8 __iomem *)st->pdc + A7XX_PDC_GPU_ENABLE_PDC);
    wmb();
    st->rscc_done = true;
    printf("pd msm: a7xx: rscc and pdc programmed\n");
}

// spec 4.3 and 4.4: cx is on with the smmu already, then the gmu's own clocks.
// on failure a7xx_gmu_stop turns off what came on
int
a7xx_gmu_power(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    static const int order[] = { A7XX_CLK_GMU, A7XX_CLK_CXO, A7XX_CLK_AXI, A7XX_CLK_HUB,
        A7XX_CLK_DEMET };
    u8 __iomem *cc = pd_msm_gpucc_x1e_window(1);
    int error;

    if ((error = pd_power_domains_on(st->gmu_np)) != 0) {
        printf("pd msm: a7xx: cx did not come on: %d\n", error);
        return (error);
    }
    // the cx gdsc check of spec 4.3, before the first gmu access
    if (cc == NULL || (readl(cc + X1E_GPUCC_CX_GDSCR) & X1E_GDSC_PWR_ON) == 0) {
        printf("pd msm: a7xx: cx gdsc is off, 0x%08x\n", cc != NULL ?
            readl(cc + X1E_GPUCC_CX_GDSCR) : 0);
        return (-EIO);
    }
    if ((error = clk_on(st, A7XX_CLK_AHB)) != 0 || (error = clk_on(st, A7XX_CLK_MEMNOC)) != 0)
        return (error);
    if (!st->rscc_done)
        rscc_init(st);
    // hub_clk_src 200 MHz, then pll1 at 440 MHz under gmu_clk_src 220 MHz
    if ((error = clk_set_rate(st->clks[A7XX_CLK_HUB], 200000000)) != 0) {
        printf("pd msm: a7xx: hub clock rate: %d\n", error);
        return (error);
    }
    st->gmu_rate = true;
    if ((error = clk_set_rate(st->clks[A7XX_CLK_GMU], 220000000)) != 0) {
        printf("pd msm: a7xx: gmu clock rate: %d\n", error);
        return (error);
    }
    for (int i = 0; i < nitems(order); i++)
        if ((error = clk_on(st, order[i])) != 0)
            return (error);
    st->gmu_clocked = true;
    pd_msm_gpucc_x1e_gmu_vote(true);
    printf("pd msm: a7xx: gmu powered, gmu %lu Hz, hub %lu Hz\n",
        clk_get_rate(st->clks[A7XX_CLK_GMU]), clk_get_rate(st->clks[A7XX_CLK_HUB]));
    return (0);
}

// zeroed memory the gmu sees at gmu_va. -ENOMEM if there is no memory, -EIO if the map failed
static int
gmu_alloc(struct pd_msm_dev *mdev, struct a7xx_state *st, u32 gmu_va, size_t size)
{
    struct a7xx_gmu_mem *m;

    if (st->nmem == nitems(st->mem))
        return (-ENOMEM);
    m = &st->mem[st->nmem];
    m->gmu_va = gmu_va;
    m->size = round_up(size, 0x1000);
    m->cpu = pd_msm_dma_alloc(m->size, &m->phys, &m->alloc);
    if (m->cpu == NULL)
        return (-ENOMEM);
    if (pd_msm_smmu500_gmu_map(mdev->gpu.iommu_priv, gmu_va, m->phys, m->size) != 0) {
        // part of the range can be in the bank: the memory stays allocated, so no page is reused
        printf("pd msm: a7xx: gmu 0x%08x +0x%zx: smmu map failed\n", gmu_va, m->size);
        return (-EIO);
    }
    st->nmem++;
    return (0);
}

// spec 5.3: what the gmu bank maps after a cold start
static const struct { u32 va, size; } sGmuRanges[] = {
    { 0x00004000, 0xffc000 }, { 0x60000000, 0x4000 }, { 0x60004000, 0x8000 },
    { 0x60400000, 0x7000 },
};

// a range in one piece if there is one, else in 2 MB pieces at consecutive gmu addresses
static int
gmu_map_range(struct pd_msm_dev *mdev, struct a7xx_state *st, u32 va, u32 size)
{
    int error;

    if ((error = gmu_alloc(mdev, st, va, size)) != -ENOMEM)
        return (error);
    for (u32 off = 0; off < size; off += 0x200000) {
        if ((error = gmu_alloc(mdev, st, va + off, min_t(u32, size - off, 0x200000))) != 0) {
            printf("pd msm: a7xx: no memory for gmu 0x%08x +0x%x\n", va + off, size - off);
            return (error);
        }
    }
    printf("pd msm: a7xx: gmu 0x%08x +0x%x in 2 MB pieces\n", va, size);
    return (0);
}

static struct a7xx_gmu_mem *
gmu_mem_at(struct a7xx_state *st, u32 va, u32 len)
{
    for (int i = 0; i < st->nmem; i++) {
        struct a7xx_gmu_mem *m = &st->mem[i];

        if (va >= m->gmu_va && (u64)va + len <= (u64)m->gmu_va + m->size)
            return (m);
    }
    return (NULL);
}

// the cpu view of gmu memory is Device memory: aligned 32-bit stores only, a short tail is zero padded
static void
gmu_mem_write(struct a7xx_gmu_mem *m, u32 va, const u8 *src, u32 len)
{
    volatile u32 *d = (volatile u32 *)((u8 *)m->cpu + (va - m->gmu_va));

    for (u32 i = 0; i < len; i += 4) {
        u32 w = 0;

        memcpy(&w, src + i, min_t(u32, 4, len - i));
        d[i / 4] = w;
    }
}

static void
gmu_tcm_write(struct a7xx_state *st, u32 window, u32 off, const u8 *src, u32 len)
{
    for (u32 i = 0; i < len; i += 4) {
        u32 w = 0;

        memcpy(&w, src + i, min_t(u32, 4, len - i));
        gmu_write(st, window + (off + i) / 4, w);
    }
}

// spec 5.1: 16-byte headers (gmu address, size, type, value), each payload padded to 4 bytes.
// a size 0 header names a region and copies nothing
int
a7xx_gmu_load(struct pd_msm_dev *mdev, const struct firmware *fw)
{
    struct a7xx_state *st = mdev->gpu.gen;
    const u8 *p = fw->data;
    size_t off = 0;
    int error, nblocks = 0;

    if (st->nmem == 0) {
        for (int i = 0; i < nitems(sGmuRanges); i++)
            if ((error = gmu_map_range(mdev, st, sGmuRanges[i].va, sGmuRanges[i].size)) != 0)
                return (error);
        st->hfi = gmu_mem_at(st, HFI_TABLE, 0x4000);
    }
    if (st->hfi == NULL)
        return (-ENOMEM);

    // spec 5.2 steps 1 and 2: the first gmu window access, before any tcm write
    gmu_write(st, A7XX_GMU_AO_HOST_INTERRUPT_CLR, 0xffffffff);
    gmu_write(st, A7XX_GMU_AO_HOST_INTERRUPT_MASK, 0xffffffd6);
    (void)readl((u8 __iomem *)st->cx_mem + A7XX_CX_MEM_0E4);
    gmu_write(st, A7XX_GPU_GMU_CX_GMU_CX_FALNEXT_INTF, 1);
    gmu_write(st, A7XX_GPU_GMU_CX_GMU_CX_FAL_INTF, 1);
    writel(1, (u8 __iomem *)st->cx_mem + A7XX_CX_MEM_0E4);
    printf("pd msm: a7xx: first itcm word 0x%08x\n", gmu_read(st, A7XX_GMU_CM3_ITCM_START));

    while (off + 16 <= fw->size) {
        u32 h[4];

        memcpy(h, p + off, sizeof(h));
        u32 va = le32_to_cpu(h[0]), size = le32_to_cpu(h[1]);
        u64 end = (u64)va + size;
        const u8 *payload = p + off + 16;

        if (size > fw->size - off - 16) {
            printf("pd msm: a7xx: gmu image: block at 0x%zx runs past the end\n", off);
            return (-EINVAL);
        }
        off += 16 + round_up(size, 4);
        if (size == 0)
            continue;
        if (end <= ITCM_END) {
            gmu_tcm_write(st, A7XX_GMU_CM3_ITCM_START, va, payload, size);
        } else if (va >= DTCM_BASE && end <= DTCM_END) {
            gmu_tcm_write(st, A7XX_GMU_CM3_DTCM_START, va - DTCM_BASE, payload, size);
        } else {
            struct a7xx_gmu_mem *m = gmu_mem_at(st, va, size);

            if ((va & 3) != 0) {
                printf("pd msm: a7xx: gmu block 0x%08x is not 4-byte aligned\n", va);
                return (-EINVAL);
            }
            if (m == NULL) {
                printf("pd msm: a7xx: gmu block 0x%08x +0x%x is not mapped\n", va, size);
                return (-EINVAL);
            }
            gmu_mem_write(m, va, payload, size);
        }
        nblocks++;
    }
    wmb();
    printf("pd msm: a7xx: gmu image: %d blocks placed\n", nblocks);
    return (0);
}

static volatile u32 *
hfi_at(struct a7xx_state *st, u32 va)
{
    return ((volatile u32 *)((u8 *)st->hfi->cpu + (va - st->hfi->gmu_va)));
}

static volatile u32 *
hfi_qhdr(struct a7xx_state *st, int q)
{
    return (hfi_at(st, HFI_TABLE) + 6 + 12 * q);
}

static volatile u32 *
hfi_queue(struct a7xx_state *st, int q)
{
    return (hfi_at(st, HFI_TABLE + 0x1000 * (q + 1)));
}

// spec 5.4: written before every gmu start, so the queues start empty
static void
hfi_table_init(struct a7xx_state *st)
{
    volatile u32 *t = hfi_at(st, HFI_TABLE);

    for (int i = 0; i < 6 + HFI_QUEUES * 12; i++)
        t[i] = 0;
    t[0] = 0;
    t[1] = (6 + HFI_QUEUES * 12) * 4;
    t[2] = 6;
    t[3] = 12;
    t[4] = HFI_QUEUES;
    t[5] = HFI_QUEUES;
    for (int q = 0; q < HFI_QUEUES; q++) {
        volatile u32 *h = hfi_qhdr(st, q);

        h[0] = 1;                                   // status
        h[1] = HFI_TABLE + 0x1000 * (q + 1);        // iova
        h[2] = 0xa00 + q;                           // type
        h[3] = HFI_QWORDS;
        h[6] = h[7] = h[8] = 1;                     // rx_watermark, tx_watermark, rx_request
    }
    wmb();
}

// queue 1's next message: true with its first three words, the read index moved past it
static bool
hfi_take(struct a7xx_state *st, u32 m[3])
{
    volatile u32 *ah = hfi_qhdr(st, 1), *aq = hfi_queue(st, 1);
    u32 r = ah[QH_READ], size;

    if (r == ah[QH_WRITE] || r >= HFI_QWORDS)
        return (false);
    rmb();
    for (int i = 0; i < 3; i++)
        m[i] = aq[(r + i) % HFI_QWORDS];
    size = (m[0] >> 8) & 0xff;
    // a size 0 header would never move the index: drop what is left
    ah[QH_READ] = size == 0 ? ah[QH_WRITE] : (r + round_up(size, 4)) % HFI_QWORDS;
    wmb();
    return (true);
}

// spec 5.5 and 5.6: queue 0, the doorbell, then the acknowledgement on queue 1
static int
hfi_send(struct pd_msm_dev *mdev, u32 id, const u32 *payload, u32 n)
{
    struct a7xx_state *st = mdev->gpu.gen;
    volatile u32 *qh = hfi_qhdr(st, 0), *q = hfi_queue(st, 0);
    u32 size = n + 1, slot = round_up(size, 4), w = qh[QH_WRITE];
    u32 hdr = HFI_HDR(id, size, 0, st->hfi_seq++), m[3];
    u32 t;

    q[w] = hdr;
    for (u32 i = 0; i < n; i++)
        q[(w + 1 + i) % HFI_QWORDS] = payload[i];
    for (u32 i = size; i < slot; i++)
        q[(w + i) % HFI_QWORDS] = 0xfafafafa;
    wmb();
    qh[QH_WRITE] = (w + slot) % HFI_QWORDS;
    wmb();
    gmu_write(st, A7XX_GMU_HOST2GMU_INTR_SET, 1);

    for (t = 0; (gmu_read(st, A7XX_GMU_GMU2HOST_INTR_INFO) & 1) == 0; t += 10) {
        if (t >= HFI_ACK_US) {
            printf("pd msm: a7xx: hfi %u: no acknowledgement, info 0x%08x\n", id,
                gmu_read(st, A7XX_GMU_GMU2HOST_INTR_INFO));
            return (-ETIMEDOUT);
        }
        udelay(10);
    }
    gmu_write(st, A7XX_GMU_GMU2HOST_INTR_CLR, 1);
    // a full queue holds HFI_QWORDS / 4 messages at most
    for (int i = 0;; i++) {
        if (i == HFI_QWORDS / 4 || !hfi_take(st, m)) {
            printf("pd msm: a7xx: hfi %u: doorbell but no acknowledgement in queue 1\n", id);
            return (-EIO);
        }
        if (((m[0] >> 16) & 0xf) == HFI_ACK && m[1] == hdr)
            break;
        printf("pd msm: a7xx: hfi: skipped message 0x%08x 0x%08x\n", m[0], m[1]);
    }
    printf("pd msm: a7xx: hfi %u acknowledged after ~%u us, error %u\n", id, t, m[2]);
    return (m[2] == 0 ? 0 : -EIO);
}

// spec 5.6: the tables linux sent on this 83ED, supported-hw bit 2 (spec 2)
static const u32 sPerfTable[58] = {
    12, 3,
    0x00000000, 0xffffffff, 0,          0x00380201, 0xffffffff, 300000,
    0x00400202, 0xffffffff, 390000,     0x00800303, 0xffffffff, 550000,
    0x00c00404, 0xffffffff, 687000,     0x00e00505, 0xffffffff, 744000,
    0x01000606, 0xffffffff, 800000,     0x01400707, 0xffffffff, 925000,
    0x01800808, 0xffffffff, 1000000,    0x01a00909, 0xffffffff, 1100000,
    0x01b00a0a, 0xffffffff, 1175000,    0x01c00b0b, 0xffffffff, 1250000,
    [50] = 0x00000000, 0,  0x00400202, 220000,  0x00800303, 550000,
};

// bw_level_num, cnoc and ddr counts and wait masks, cnoc_cmds_addrs[6] at 5,
// cnoc_cmds_data[2][6] at 11, ddr_cmds_addrs[8] at 23, ddr_cmds_data[16][8] at 31
static const u32 sBwTable[159] = {
    9, 1, 3, 0x1, 0x7,
    [5] = 0x0005002c,
    [11] = 0x40000000,
    [17] = 0x60000001,
    [23] = 0x00050004, 0x00050000, 0x00050068,
    [31 + 8 * 0] = 0x40000000, 0x40000000, 0x40000000,
    [31 + 8 * 1] = 0x61fc87f2, 0x61fc87f2, 0x60000000,
    [31 + 8 * 2] = 0x62ca4b29, 0x62ca4b29, 0x60000000,
    [31 + 8 * 3] = 0x65a61698, 0x65a61698, 0x60000000,
    [31 + 8 * 4] = 0x67999e66, 0x67999e66, 0x60000000,
    [31 + 8 * 5] = 0x69f0a7c2, 0x69f0a7c2, 0x60000000,
    [31 + 8 * 6] = 0x6b942e50, 0x6b942e50, 0x60000000,
    [31 + 8 * 7] = 0x6d643590, 0x6d643590, 0x60000000,
    [31 + 8 * 8] = 0x6f58bd62, 0x6f58bd62, 0x60000008,
};

// the dt qcom,opp-acd-level of the 11 enabled levels
static const u32 sAcdTable[36] = {
    0x00000001, 0x00000ffe, 0x00000001, 0x0000000b,
    0xc02b5ffd, 0xc0285ffd, 0xc0285ffd, 0x882e5ffd, 0x882e5ffd, 0xa82c5ffd,
    0xa82b5ffd, 0xa82b5ffd, 0xa82a5ffd, 0xa82a5ffd, 0xa82a5ffd,
};

static const u32 sMsg11a[3] = { 0x0000000c, 1, 0 };
static const u32 sMsg11b[3] = { 0x00000009, 1, 0x00001680 };

int
a7xx_gmu_start(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    static const u32 core_fw_start[] = { 0 };       // handle 0
    // ack_type 1, gx level 1 (300 MHz), bw level 1: the lowest vote linux made (spec 5.6)
    static const u32 vote[] = { 1, 1, 1 };
    u32 v;
    int error;

    hfi_table_init(st);

    // spec 5.2 steps 3 to 12, after the setup and the image copy in a7xx_gmu_load
    v = gmu_read(st, A7XX_GMU_CORE_FW_VERSION);
    printf("pd msm: a7xx: gmu firmware %u.%u.%u (0x%08x)\n", v >> 28, (v >> 16) & 0xfff,
        v & 0xffff, v);
    gmu_write(st, A7XX_GMU_CM3_FW_INIT_RESULT, 0);
    gmu_write(st, A7XX_GMU_CM3_BOOT_CONFIG, 2);
    gmu_write(st, A7XX_GMU_HFI_QTBL_ADDR, HFI_TABLE);
    gmu_write(st, A7XX_GMU_HFI_QTBL_INFO, 1);
    gmu_write(st, A7XX_GMU_AHB_FENCE_RANGE_0, 0x80c808a0);
    gmu_write(st, A7XX_GMU_CM3_CFG, 0x4052);
    gmu_write(st, A7XX_GMU_GENERAL_10, 0x07050001);
    gmu_write(st, A7XX_GMU_GENERAL_8, 0x60004003);
    for (int i = 0; i < 4; i++)
        gpu_write(mdev, A7XX_GBIF_QSB_SIDE0 + i, 0x00071620);
    gmu_write(st, A7XX_GMU_SYS_BUS_CONFIG, 1);
    gmu_write(st, A7XX_GMU_ICACHE_CONFIG, 1);
    gmu_write(st, A7XX_GMU_DCACHE_CONFIG, 1);
    gmu_write(st, A7XX_GMU_CM3_SYSRESET, 1);
    gmu_write(st, A7XX_GMU_GENERAL_9, 0);
    gmu_write(st, A7XX_GMU_CM3_SYSRESET, 0);

    if (!gmu_poll(st, A7XX_GMU_CM3_FW_INIT_RESULT, 0xffffffff, 0x100, GMU_INIT_US)) {
        printf("pd msm: a7xx: gmu did not start, init result 0x%08x\n",
            gmu_read(st, A7XX_GMU_CM3_FW_INIT_RESULT));
        if (mdev->gpu.iommu->dump_fault != NULL)
            mdev->gpu.iommu->dump_fault(mdev->gpu.iommu_priv);
        return (-ETIMEDOUT);
    }
    st->gmu_booted = true;
    printf("pd msm: a7xx: gmu started, general_9 0x%08x\n", gmu_read(st, A7XX_GMU_GENERAL_9));

    // steps 14 to 19
    gmu_write(st, A7XX_GMU_HFI_CTRL_INIT, 1);
    if (!gmu_poll(st, A7XX_GMU_HFI_CTRL_STATUS, 1, 1, 10000)) {
        printf("pd msm: a7xx: hfi status 0x%08x\n", gmu_read(st, A7XX_GMU_HFI_CTRL_STATUS));
        return (-ETIMEDOUT);
    }
    if ((error = hfi_send(mdev, HFI_PERF_TABLE, sPerfTable, nitems(sPerfTable))) != 0 ||
        (error = hfi_send(mdev, HFI_BW_TABLE, sBwTable, nitems(sBwTable))) != 0 ||
        (error = hfi_send(mdev, HFI_MSG_11, sMsg11a, nitems(sMsg11a))) != 0 ||
        (error = hfi_send(mdev, HFI_ACD_TABLE, sAcdTable, nitems(sAcdTable))) != 0 ||
        (error = hfi_send(mdev, HFI_MSG_11, sMsg11b, nitems(sMsg11b))) != 0 ||
        (error = hfi_send(mdev, HFI_CORE_FW_START, core_fw_start, nitems(core_fw_start))) != 0 ||
        (error = hfi_send(mdev, HFI_START, NULL, 0)) != 0)
        return (error);
    st->hfi_up = true;
    gmu_write(st, A7XX_GMU_GMU2HOST_INTR_CLR, 0xffffffff);
    gmu_write(st, A7XX_GMU_GMU2HOST_INTR_MASK, 0xff7fffff);    // only CM3_FAULT
    if ((error = hfi_send(mdev, HFI_GX_BW_PERF_VOTE, vote, nitems(vote))) != 0)
        return (error);
    gpu_write(mdev, A7XX_GBIF_SCACHE_CNTL1, 0x1294a529);
    gpu_write(mdev, A7XX_GBIF_SCACHE_CNTL0, 0x00002500);
    return (0);
}

int
a7xx_gmu_oob_set(struct pd_msm_dev *mdev, int which)
{
    struct a7xx_state *st = mdev->gpu.gen;
    u32 t;

    if (which != A7XX_OOB_GPU)
        return (-EINVAL);
    gmu_write(st, A7XX_GMU_HOST2GMU_INTR_SET, OOB_GPU_REQUEST);
    for (t = 0; (gmu_read(st, A7XX_GMU_GMU2HOST_INTR_INFO) & OOB_GPU_GRANTED) == 0; t += 10) {
        if (t >= OOB_US) {
            printf("pd msm: a7xx: gpu oob not granted, info 0x%08x\n",
                gmu_read(st, A7XX_GMU_GMU2HOST_INTR_INFO));
            return (-ETIMEDOUT);
        }
        udelay(10);
    }
    gmu_write(st, A7XX_GMU_GMU2HOST_INTR_CLR, OOB_GPU_GRANTED);
    st->gx_granted = true;
    printf("pd msm: a7xx: gpu oob granted after ~%u us\n", t);
    return (0);
}

void
a7xx_gmu_oob_clear(struct pd_msm_dev *mdev, int which)
{
    struct a7xx_state *st = mdev->gpu.gen;

    if (which == A7XX_OOB_GPU)
        gmu_write(st, A7XX_GMU_HOST2GMU_INTR_SET, OOB_GPU_RELEASE);
}

void
a7xx_gmu_oob_cancel(struct pd_msm_dev *mdev, int which)
{
    struct a7xx_state *st = mdev->gpu.gen;

    if (which != A7XX_OOB_GPU)
        return;
    gmu_write(st, A7XX_GMU_HOST2GMU_INTR_SET, OOB_GPU_RELEASE);
    gmu_write(st, A7XX_GMU_GMU2HOST_INTR_CLR, OOB_GPU_GRANTED);
}

// spec 5.8 step 2 and 4.6 step 8
static void
gbif_halt(struct pd_msm_dev *mdev)
{
    gpu_write(mdev, A7XX_GBIF_HALT, 1);
    if (!gpu_poll(mdev, A7XX_GBIF_HALT_ACK, 1, 1, 10000))
        printf("pd msm: a7xx: gbif halt ack 0x%08x\n", gpu_read(mdev, A7XX_GBIF_HALT_ACK));
    gpu_write(mdev, A7XX_GBIF_HALT, 2);
    if (!gpu_poll(mdev, A7XX_GBIF_HALT_ACK, 2, 2, 10000))
        printf("pd msm: a7xx: gbif halt ack 0x%08x\n", gpu_read(mdev, A7XX_GBIF_HALT_ACK));
    gpu_write(mdev, A7XX_GBIF_HALT, 0);
}

// spec 5.8 steps 1 to 8: gx must already be collapsed by the gmu
static int
gmu_slumber(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    static const u32 slumber[] = { 0, 0 };      // bw 0, freq 0
    int error;

    if (!gmu_poll(st, A7XX_GPU_GMU_CX_GMU_RPMH_POWER_STATE, 0xffffffff, 3, POWER_STATE_US)) {
        printf("pd msm: a7xx: rpmh power state 0x%08x, gx status 0x%08x\n",
            gmu_read(st, A7XX_GPU_GMU_CX_GMU_RPMH_POWER_STATE),
            gmu_read(st, A7XX_GMU_SPTPRAC_PWR_CLK_STATUS));
        return (-ETIMEDOUT);
    }
    printf("pd msm: a7xx: gx status 0x%08x before slumber\n",
        gmu_read(st, A7XX_GMU_SPTPRAC_PWR_CLK_STATUS));
    gbif_halt(mdev);
    gmu_write(st, A7XX_GMU_CX_GMU_POWER_COUNTER_ENABLE, 0);
    if ((error = hfi_send(mdev, HFI_PREPARE_SLUMBER, slumber, nitems(slumber))) != 0)
        return (error);
    gmu_write(st, A7XX_GMU_AO_AHB_FENCE_CTRL, 0);
    gmu_write(st, A7XX_GPU_GMU_CX_GMU_CX_FALNEXT_INTF, 1);
    printf("pd msm: a7xx: cx busy 0x%08x after slumber\n",
        gmu_read(st, A7XX_GPU_GMU_AO_GPU_CX_BUSY_STATUS));
    gmu_write(st, A7XX_GMU_AO_HOST_INTERRUPT_MASK, 0xffffffff);
    gmu_write(st, A7XX_GMU_GMU2HOST_INTR_MASK, 0xffffffff);
    gmu_write(st, A7XX_GMU_CM3_SYSRESET, 1);
    return (0);
}

// spec 4.6 steps 1 to 9. the rbbm registers are gx: only touched when gx was granted
static void
gmu_force_off(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;

    gmu_write(st, A7XX_GMU_GMU_PWR_COL_KEEPALIVE, 0);
    gmu_write(st, A7XX_GMU_AO_HOST_INTERRUPT_MASK, 0xffffffff);
    gmu_write(st, A7XX_GMU_GMU2HOST_INTR_MASK, 0xffffffff);
    gmu_write(st, A7XX_GPU_GMU_CX_GMU_CX_FALNEXT_INTF, 1);
    gmu_write(st, A7XX_GMU_AHB_FENCE_STATUS_CLR, 7);
    gmu_write(st, A7XX_GMU_AO_AHB_FENCE_CTRL, 0);
    gmu_write(st, A7XX_GMU_CM3_SYSRESET, 1);
    if (st->gx_granted) {
        gpu_write(mdev, A7XX_RBBM_GBIF_HALT, 1);
        if (!gpu_poll(mdev, A7XX_RBBM_GBIF_HALT_ACK, 1, 1, 10000))
            printf("pd msm: a7xx: rbbm gbif halt ack 0x%08x\n",
                gpu_read(mdev, A7XX_RBBM_GBIF_HALT_ACK));
    }
    gbif_halt(mdev);
    if (st->gx_granted) {
        gpu_write(mdev, A7XX_RBBM_SW_RESET_CMD, 1);
        printf("pd msm: a7xx: rbbm sw reset reads 0x%08x\n", gpu_read(mdev, A7XX_RBBM_SW_RESET_CMD));
    }
}

// spec 4.6 step 11, only if the gx gdsc is still on
static void
gx_gdsc_force_off(void)
{
    u8 __iomem *cc = pd_msm_gpucc_x1e_window(1);
    u32 v;

    if (cc == NULL || ((v = readl(cc + X1E_GPUCC_GX_GDSCR)) & X1E_GDSC_PWR_ON) == 0)
        return;
    writel(v | X1E_GDSC_COLLAPSE, cc + X1E_GPUCC_GX_GDSCR);
    if (!reg_poll(cc, X1E_GPUCC_GX_GDSCR, X1E_GDSC_PWR_ON, 0, 10000))
        printf("pd msm: a7xx: gx gdsc still on, 0x%08x\n", readl(cc + X1E_GPUCC_GX_GDSCR));
    writel(readl(cc + X1E_GPUCC_GX_0X9504) | 1, cc + X1E_GPUCC_GX_0X9504);
    printf("pd msm: a7xx: gx gdsc forced off, 0x%08x 0x%08x\n", readl(cc + X1E_GPUCC_GX_GDSCR),
        readl(cc + X1E_GPUCC_GX_0X9060));
}

void
a7xx_gmu_stop(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    u8 __iomem *cc = pd_msm_gpucc_x1e_window(1);
    bool forced = false, any = st->gmu_rate;

    for (int i = 0; i < A7XX_NCLKS; i++)
        any |= st->clk_on[i];
    if (!any)
        return;
    // the gmu, gbif and rscc steps need the gmu's clocks: skip them if not all came on
    if (st->gmu_clocked) {
        forced = !st->hfi_up || gmu_slumber(mdev) != 0;
        if (forced) {
            printf("pd msm: a7xx: forced gmu power off\n");
            gmu_force_off(mdev);
        }
        // spec 4.5 step 1
        gmu_write(st, A7XX_GMU_RSCC_CONTROL_REQ, 1);
        if (!reg_poll(st->rscc, A7XX_RSCC_RSC_STATUS0_DRV0, 1u << 16, 1u << 16, 10000))
            printf("pd msm: a7xx: rscc status 0x%08x\n",
                readl((u8 __iomem *)st->rscc + A7XX_RSCC_RSC_STATUS0_DRV0));
        gmu_write(st, A7XX_GMU_RSCC_CONTROL_REQ, 0);
    }
    if (forced) {
        gx_gdsc_force_off();
        clk_off(st, A7XX_CLK_AXI);
    }
    if (cc != NULL)
        printf("pd msm: a7xx: gx gdsc 0x%08x after power off\n", readl(cc + X1E_GPUCC_GX_GDSCR));
    // steps 3 to 6 and 9. the smmu keeps its own votes on ahb and memnoc, and cx stays on
    clk_off(st, A7XX_CLK_DEMET);
    clk_off(st, A7XX_CLK_HUB);
    clk_off(st, A7XX_CLK_AXI);
    clk_off(st, A7XX_CLK_CXO);
    clk_off(st, A7XX_CLK_GMU);
    // steps 4 and 5 when the cx_gmu branch did not come on: gmu_clk_src parked, pll1 off
    if (st->gmu_rate)
        (void)clk_set_rate(st->clks[A7XX_CLK_GMU], 19200000);
    clk_off(st, A7XX_CLK_AHB);
    clk_off(st, A7XX_CLK_MEMNOC);
    pd_msm_gpucc_x1e_gmu_vote(false);
    st->gmu_rate = st->gmu_clocked = false;
    st->gmu_booted = st->hfi_up = st->gx_granted = false;
    printf("pd msm: a7xx: gmu powered off\n");
}
