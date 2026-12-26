// sc8280xp's adreno smmu-500: the gpu/gmu's context bank. Bank 0 walks two tables, as Linux has it
// [A690 spec 6.3, 4.5a]: TTBR1 (bit 48 set) the kernel's buffers, TTBR0 the submitting file's, which
// the cp switches in the ring with CP_SMMU_TABLE_UPDATE. Every table uses ASID 0
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/io.h>
#include <linux/delay.h>
#include <linux/mutex.h>
#include <linux/device.h>
#include <linux/clk.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/pd_providers.h>

#include "pd_msm.h"

// global register space 0 (ARM-SMMU)
#define SMMU_SCR0        0x000
#define SMMU_SACR        0x010
#define SMMU_IDR0        0x020
#define SMMU_IDR1        0x024
#define SMMU_IDR2        0x028
#define SMMU_IDR7        0x03c
#define SMMU_SGFSR       0x048
#define SMMU_TLBIALLNSNH 0x068
#define SMMU_TLBIALLH    0x06c
#define SMMU_STLBGSYNC   0x070
#define SMMU_STLBGSTATUS 0x074
#define SMMU_SMR(n)      (0x800 + 4 * (n))
#define SMMU_S2CR(n)     (0xc00 + 4 * (n))
// inside a context bank
#define CB_SCTLR         0x000
#define CB_ACTLR         0x004
#define CB_FSR           0x058
// global register space 1, one page after space 0 (ARM-SMMU)
#define SMMU_CBAR(n)     (0x000 + 4 * (n))
#define SMMU_CBA2R(n)    (0x800 + 4 * (n))
// inside a context bank (CB_SCTLR, CB_ACTLR, CB_FSR as in smmu_reset)
#define CB_TCR2          0x010
#define CB_TTBR0         0x020 // 64-bit
#define CB_TTBR1         0x028 // 64-bit
#define CB_TCR           0x030
#define CB_MAIR0         0x038
#define CB_MAIR1         0x03c
#define SMR_VALID        (1u << 31)
#define SMR(id, mask)    (SMR_VALID | ((u32)(mask) << 16) | (id))
#define S2CR_CB(n)       (n) // type translate (0), context bank n
// stage 1 descriptors, 4 KB granule (ARM-SMMU; the same bits as pd_msm_smmu.c)
#define DESC_VALID       0x3ull // table at levels 0-2, page at level 3
#define DESC_AP_RW       (1ull << 6) // AP 0b01: read-write
#define DESC_SH_OUTER    (2ull << 8)
#define DESC_AF          (1ull << 10)
#define DESC_NG          (1ull << 11)
#define DESC_ADDR        0x0000fffffffff000ull
// attribute index 0 (mair0 byte 0, 0x44, normal non-cacheable) is bits 4:2 = 0, and XN is
// left clear: spec 5.2b's gmu mappings are executable
#define DESC_PAGE        (DESC_VALID | DESC_AP_RW | DESC_SH_OUTER | DESC_AF | DESC_NG)
// AP 0b11: read-only. a page that EL0 can write is never executable at a privileged level, so
// the a7xx cp fetches its sqe from this kind (x1e80100 spec 7.1, attrs 0xec0)
#define DESC_AP_RO       (3ull << 6)
#define DESC_PAGE_RO     (DESC_VALID | DESC_AP_RO | DESC_SH_OUTER | DESC_AF | DESC_NG)
#define DESC_PAGE_PRIV   (DESC_VALID | DESC_SH_OUTER | DESC_AF | DESC_NG)

#define CB_TLBIASID       0x610
#define CB_TLBSYNC        0x7f0
#define CB_TLBSTATUS      0x7f4
// global space 0
#define SMMU_SGFAR        0x040 // 64-bit
#define SMMU_SGFSYNR0     0x050
// SMMU_SGFSR 0x048 as in smmu_reset
// global space 1
#define SMMU_CBFRSYNRA(n) (0x400 + 4 * (n)) // bits 15:0 the faulting stream id
// inside a context bank (CB_FSR 0x058 as in smmu_reset)
#define CB_FAR            0x060 // 64-bit
#define CB_FSYNR0         0x068

#define PT_ENTRIES       512

// one translation table: the smmu walks it by phys, the driver through child[]
struct pt {
    u64 *va; // uncached view
    u64 phys;
    void *alloc;
    struct pt *child[PT_ENTRIES]; // next level, NULL at level 3
    u32 used; // valid entries
};

// a stream from an iommus entry: id and mask are its two cells
struct smmu_stream {
    u32 id;
    u32 mask;
    int bank;
};

#define MAX_STREAMS      3 // two gpu entries and the gmu's

struct smmu500 {
    void __iomem *base; // global space 0, 1, then the banks
    struct mutex lock;
    struct smmu_stream streams[MAX_STREAMS];
    int nstreams;
    int nsmr, ncb; // from idr0 and idr1
    struct pt *root[2]; // level 0 tables: bank 0's kernel half (TTBR1), the gmu's (bank 1 TTBR0)
    struct pt *empty; // bank 0's TTBR0 until a file's table is switched in, and after it closes
    void __iomem *cb; // the first context bank, from IDR1
    u32 cb_size; // one bank, and one global space
};

static int
smmu_reset(struct smmu500 *s)
{
    u32 idr0 = readl(s->base + 0x020);
    u32 idr1 = readl(s->base + 0x024);
    u32 idr2 = readl(s->base + 0x028);
    u32 pagesize = (idr1 & (1u << 31)) ? 0x10000 : 0x1000;
    u32 npages = 1u << (((idr1 >> 28) & 7) + 1);
    int nsmr = idr0 & 0xff, ncb = idr1 & 0xff;

    printf("pd msm: smmu500: idr0 0x%08x idr1 0x%08x idr2 0x%08x, %d smrs, %d banks\n",
        idr0, idr1, idr2, nsmr, ncb);
    s->nsmr = nsmr;
    s->ncb = ncb;
    if (nsmr < s->nstreams || ncb < 2) {
        printf("pd msm: smmu500: %d streams and 2 banks needed\n", s->nstreams);
        return (-ENODEV);
    }
    s->cb = s->base + npages * pagesize;
    s->cb_size = pagesize;

    writel(0x00200407, s->base + SMMU_SCR0); // bypass
    writel(readl(s->base + SMMU_SGFSR), s->base + SMMU_SGFSR); // clear faults
    for (int n = 0; n < nsmr; n++) { // every SMR invalid, every S2CR bypass
        writel(0x00010000, s->base + SMMU_S2CR(n));
        writel(0, s->base + SMMU_SMR(n));
    }
    for (int n = 0; n < ncb; n++) { // SCTLR_0 and FSR cleared
        writel(0, s->cb + n * pagesize + CB_SCTLR);
        writel(0xc00001fe, s->cb + n * pagesize + CB_FSR);
    }
    // tlbs invalidated
    writel(0xffffffff, s->base + SMMU_TLBIALLH);
    writel(0xffffffff, s->base + SMMU_TLBIALLNSNH);

    (void)readl(s->base + SMMU_IDR7);
    writel(0x51c, s->base + SMMU_SACR); // was 0x1c
    for (int n = 0; n < ncb; n++)
        writel(0x9, s->cb + n * pagesize + CB_ACTLR);
    writel(0, s->base + SMMU_STLBGSYNC);

    for (int i = 0; readl(s->base + SMMU_STLBGSTATUS) != 0; i++) {
        if (i == 1000) {
            printf("pd msm: smmu500: sTLBGSYNC never completed\n");
            return (-ETIMEDOUT);
        }
        udelay(1);
    }
    writel(0x00201836, s->base + SMMU_SCR0);
    u32 scr0 = readl(s->base + SMMU_SCR0);
    printf("pd msm: smmu500: scr0 0x%08x (wrote 0x00201836)%s\n", scr0,
        scr0 == 0x00201836 ? "" : ", differs");
    return (0);
}

static struct pt *
pt_new(void)
{
    struct pt *t = kzalloc(sizeof(*t), GFP_KERNEL);

    if (t == NULL)
        return (NULL);
    t->va = pd_msm_dma_alloc(0x1000, &t->phys, &t->alloc);
    if (t->va == NULL) {
        kfree(t);
        return (NULL);
    }
    return (t);
}

static void
pt_free(struct pt *t)
{
    pd_msm_dma_free(t->va, t->alloc, 0x1000);
    kfree(t);
}

static u32
pt_index(u64 iova, int level)
{
    return ((iova >> (39 - 9 * level)) & (PT_ENTRIES - 1));
}

// the level 3 table for an iova's low 48 bits under root, its parents made on the way if create
static struct pt *
leaf_table(struct pt *root, u64 iova, bool create)
{
    struct pt *t = root;

    for (int level = 0; level < 3; level++) {
        u32 i = pt_index(iova, level);

        if (t->child[i] == NULL) {
            struct pt *n;

            if (!create || (n = pt_new()) == NULL)
                return (NULL);
            t->va[i] = (n->phys & DESC_ADDR) | DESC_VALID;
            t->child[i] = n;
            t->used++;
        }
        t = t->child[i];
    }
    return (t);
}

// invalidate the bank's asid, then wait for the sync (spec 6.5, as pd_msm_smmu.c's flush). Bank 0's
// tables all use ASID 0, so this drops every gpu translation, kernel and file alike
static int
bank_flush(struct smmu500 *s, int bank)
{
    void __iomem *cb = s->cb + bank * s->cb_size;

    writel(bank, cb + CB_TLBIASID); // asid = bank number (0 gpu, 1 gmu)
    writel(0, cb + CB_TLBSYNC);
    for (int us = 0; us < 10000; us++) {
        if ((readl(cb + CB_TLBSTATUS) & 1) == 0)
            return (0);
        udelay(1);
    }
    printf("pd msm: smmu500: bank %d: tlb sync never completed\n", bank);
    return (-ETIMEDOUT);
}

#define VA_HALF          (1ull << 48) // bit 48 picks TTBR1 (TCR2 SEP 7, spec 6.3)

// is [iova, iova + size) inside one half: the kernel's (bit 48 set) or a file's (below 2^48)
static bool
range_ok(u64 iova, size_t size, bool kernel_half)
{
    u64 lo = kernel_half ? VA_HALF : 0, hi = kernel_half ? 2 * VA_HALF : VA_HALF;

    return (size != 0 && iova + size > iova && iova >= lo && iova + size <= hi);
}

// called with s->lock held (smmu_map, smmu_map_ro, pd_msm_smmu500_gmu_map). 4 KB leaves: the
// kernel's pages are 16 KB, the smmu's granule is not. root is the table to fill, bank the one to
// flush, attr the leaf bits
static int
table_map(struct smmu500 *s, struct pt *root, int bank, u64 iova, u64 phys, size_t size, u64 attr)
{
    if (((iova | phys | size) & 0xfff) != 0)
        return (-EINVAL);
    for (size_t off = 0; off < size; off += 0x1000) {
        struct pt *l3 = leaf_table(root, iova + off, true);
        u32 i = pt_index(iova + off, 3);

        if (l3 == NULL) {
            printf("pd msm: smmu500: bank %d: no table for 0x%llx\n", bank,
                (unsigned long long)(iova + off));
            return (-ENOMEM);
        }
        if (l3->va[i] == 0)
            l3->used++;
        l3->va[i] = ((phys + off) & DESC_ADDR) | attr;
    }
    wmb();
    return (bank_flush(s, bank));
}

// clears the leaves, then frees the level 3 tables left empty once the tlb no longer holds them
static void
table_unmap(struct smmu500 *s, struct pt *root, int bank, u64 iova, size_t size)
{
    for (size_t off = 0; off < size; off += 0x1000) {
        struct pt *l3 = leaf_table(root, iova + off, false);
        u32 i = pt_index(iova + off, 3);

        if (l3 != NULL && l3->va[i] != 0) {
            l3->va[i] = 0;
            l3->used--;
        }
    }
    wmb();
    bank_flush(s, bank);
    for (u64 va = iova & ~0x1fffffull; va < iova + size; va += 0x200000) {
        struct pt *l1 = root->child[pt_index(va, 0)];
        struct pt *l2 = l1 != NULL ? l1->child[pt_index(va, 1)] : NULL;
        u32 i = pt_index(va, 2);

        if (l2 == NULL || l2->child[i] == NULL || l2->child[i]->used != 0)
            continue;
        l2->va[i] = 0;
        wmb();
        bank_flush(s, bank);
        pt_free(l2->child[i]);
        l2->child[i] = NULL;
        l2->used--;
    }
}

// a whole table and everything under it; the caller made sure no walk can reach it any more
static void
pt_free_tree(struct pt *t, int level)
{
    for (int i = 0; level < 3 && i < PT_ENTRIES; i++)
        if (t->child[i] != NULL)
            pt_free_tree(t->child[i], level + 1);
    pt_free(t);
}

static int
bank_table(struct smmu500 *s, int bank)
{
    if ((s->root[bank] = pt_new()) == NULL)
        return (-ENOMEM);
    return (0);
}

static int
smmu_bank_gpu(struct smmu500 *s)
{
    void __iomem *gr1 = s->base + s->cb_size;
    void __iomem *cb = s->cb + 0 * s->cb_size;
    int error;

    if ((error = bank_table(s, 0)) != 0)
        return (error);
    if ((s->empty = pt_new()) == NULL)
        return (-ENOMEM);
    writel(0x00000303, cb + CB_ACTLR);
    writel(0x00000001, gr1 + SMMU_CBA2R(0)); // va64
    writel(0x0001f300, gr1 + SMMU_CBAR(0)); // type 1: stage 1, stage 2 bypass
    writel(0x00038011, cb + CB_TCR2); // pasize 36-bit, 16-bit asid, sep 7
    // T0SZ 16 and T1SZ 16 with TG1 4 KB: both halves walk, as Linux's 0xb5103510 [V3 capture], but
    // with table walks non-cacheable and non-shareable. The tables are written through an uncached
    // view, but 0x3510 asks for coherent write-back walks, which snoop the cpu caches: a fresh
    // table page can still hold clean lines from its last use, the walk reads those stale
    // entries, and the gpu faults on a buffer mapped moments before (FSR 0x80000402, V1).
    // Non-cacheable walks read memory as written
    writel(0x80100010, cb + CB_TCR);
    writeq(s->empty->phys | (0ull << 48), cb + CB_TTBR0); // asid 0: no file's table yet
    writeq(s->root[0]->phys | (0ull << 48), cb + CB_TTBR1); // asid 0: the kernel's buffers
    writel(0xf404ff44, cb + CB_MAIR0);
    writel(0xffffffff, cb + CB_MAIR1);
    writel(0x00001167, cb + CB_SCTLR);
    printf("pd msm: smmu500: bank 0 ttbr0 0x%016llx ttbr1 0x%016llx tcr 0x%08x sctlr 0x%08x\n",
        (unsigned long long)readq(cb + CB_TTBR0), (unsigned long long)readq(cb + CB_TTBR1),
        readl(cb + CB_TCR), readl(cb + CB_SCTLR));
    return (0);
}

static int
smmu_bank_gmu(struct smmu500 *s)
{
    void __iomem *gr1 = s->base + s->cb_size;
    void __iomem *cb = s->cb + 1 * s->cb_size;
    int error;

    if ((error = bank_table(s, 1)) != 0)
        return (error);
    writel(0x00000303, cb + CB_ACTLR);
    writel(0x00000001, gr1 + SMMU_CBA2R(1)); // va64
    writel(0x0001f300, gr1 + SMMU_CBAR(1)); // type 1: stage 1, stage 2 bypass
    writel(0x00038011, cb + CB_TCR2); // pasize 36-bit, 16-bit asid, sep 7
    writel(0x00800010, cb + CB_TCR); // non-cacheable walks, see smmu_bank_gpu
    writeq(s->root[1]->phys | (1ull << 48), cb + CB_TTBR0); // asid 1
    writeq(1ull << 48, cb + CB_TTBR1);
    writel(0xf404ff44, cb + CB_MAIR0);
    writel(0xffffffff, cb + CB_MAIR1);
    writel(0x00001167, cb + CB_SCTLR);
    printf("pd msm: smmu500: bank 1 ttbr0 0x%016llx tcr 0x%08x sctlr 0x%08x\n",
        (unsigned long long)readq(cb + CB_TTBR0), readl(cb + CB_TCR), readl(cb + CB_SCTLR));
    return (0);
}
static int
smmu_streams(struct smmu500 *s)
{
    for (int i = 0; i < s->nstreams; i++)
        writel(SMR(s->streams[i].id, s->streams[i].mask), s->base + SMMU_SMR(i));
    for (int i = 0; i < s->nstreams; i++)
        writel(S2CR_CB(s->streams[i].bank), s->base + SMMU_S2CR(i));
    for (int i = 0; i < s->nstreams; i++)
        printf("pd msm: smmu500: smr%d 0x%08x s2cr%d 0x%08x\n", i,
            readl(s->base + SMMU_SMR(i)), i, readl(s->base + SMMU_S2CR(i)));
    return (0);
}

// one iommus entry: its stream id and, with a second cell, its mask
static void
stream_add(struct smmu500 *s, const struct of_phandle_args *args, int bank)
{
    struct smmu_stream *st = &s->streams[s->nstreams++];

    st->id = args->args[0];
    st->mask = args->args_count > 1 ? args->args[1] : 0;
    st->bank = bank;
}

// both banks and the global fault state; call it whenever a later step times out. Faults are
// write-1-to-clear, so each is cleared after it's printed and the next one is recorded fresh
static void
smmu_dump_fault(void *priv)
{
    struct smmu500 *s = priv;
    void __iomem *gr1 = s->base + s->cb_size;
    u32 gfsr = readl(s->base + SMMU_SGFSR);

    printf("pd msm: smmu500: sgfsr 0x%08x sgfsynr0 0x%08x sgfar 0x%016llx\n", gfsr,
        readl(s->base + SMMU_SGFSYNR0), (unsigned long long)readq(s->base + SMMU_SGFAR));
    if (gfsr != 0)
        writel(gfsr, s->base + SMMU_SGFSR);
    for (int bank = 0; bank < 2; bank++) {
        void __iomem *cb = s->cb + bank * s->cb_size;
        u32 fsr = readl(cb + CB_FSR);

        printf("pd msm: smmu500: bank %d (%s) fsr 0x%08x far 0x%016llx fsynr0 0x%08x "
               "stream 0x%x\n",
            bank, bank == 0 ? "gpu" : "gmu", fsr,
            (unsigned long long)readq(cb + CB_FAR), readl(cb + CB_FSYNR0),
            readl(gr1 + SMMU_CBFRSYNRA(bank)) & 0xffff);
        if (bank == 0)
            printf("pd msm: smmu500: bank 0 ttbr0 0x%016llx ttbr1 0x%016llx tcr 0x%08x sctlr 0x%08x "
                   "(empty table 0x%llx, kernel 0x%llx)\n", (unsigned long long)readq(cb + CB_TTBR0),
                   (unsigned long long)readq(cb + CB_TTBR1), readl(cb + CB_TCR), readl(cb + CB_SCTLR),
                   (unsigned long long)s->empty->phys, (unsigned long long)s->root[0]->phys);
        if (fsr != 0)
            writel(fsr, cb + CB_FSR);
    }
}

static void *
smmu_attach(struct device *dev)
{
    struct smmu500 *s;
    struct of_phandle_args args;
    struct device_node *np = NULL, *gmu;

    s = kzalloc(sizeof(*s), GFP_KERNEL);
    if (s == NULL)
        return (NULL);
    mutex_init(&s->lock);
    // the gpu's entries go to bank 0, at most two of them
    for (int i = 0; i < 2; i++) {
        if (of_parse_phandle_with_args(dev->of_node, "iommus", "#iommu-cells", i, &args) != 0)
            break;
        if (np == NULL)
            np = args.np;
        else if (args.np != np) {
            dev_err(dev, "smmu500: gpu streams on two iommus\n");
            goto fail;
        }
        stream_add(s, &args, 0);
    }
    if (np == NULL) {
        dev_err(dev, "smmu500: no gpu stream\n");
        goto fail;
    }
    gmu = of_parse_phandle(dev->of_node, "qcom,gmu", 0);
    if (gmu == NULL || of_parse_phandle_with_args(gmu, "iommus", "#iommu-cells", 0, &args) != 0) {
        dev_err(dev, "smmu500: no gmu stream\n");
        goto fail;
    }
    if (args.np != np) {
        dev_err(dev, "smmu500: gmu stream on another iommu\n");
        goto fail;
    }
    stream_add(s, &args, 1);
    if (pd_power_domains_on(np) != 0) {
        dev_err(dev, "smmu500: power domain did not come on\n");
        goto fail;
    }
    for (int i = 0;; i++) {
        struct clk *c = of_clk_get(np, i);
        if (IS_ERR(c))
            break;
        if (clk_prepare_enable(c) != 0)
            dev_err(dev, "smmu500: clock %d did not start\n", i);
    }
    s->base = of_iomap(np, 0);
    if (s->base == NULL) {
        dev_err(dev, "smmu500: cannot map %s\n", np->full_name);
        goto fail;
    }
    for (int i = 0; i < s->nstreams; i++)
        dev_info(dev, "smmu500: %s stream %u mask 0x%x, bank %d\n", np->full_name,
            s->streams[i].id, s->streams[i].mask, s->streams[i].bank);
    if (smmu_reset(s) != 0 || smmu_bank_gpu(s) != 0 || smmu_bank_gmu(s) != 0 || smmu_streams(s) != 0) {
        dev_err(dev, "smmu500: setup failed\n");
        goto fail;
    }
    return (s);
fail:
    // power and clocks stay on: the smmu has no off path yet
    for (int b = 0; b < 2; b++)
        if (s->root[b] != NULL)
            pt_free(s->root[b]);
    if (s->empty != NULL)
        pt_free(s->empty);
    if (s->base != NULL)
        iounmap(s->base);
    kfree(s);
    return (NULL);
}

// pt NULL is the kernel's half (addresses with bit 48 set), otherwise a file's table from
// smmu_pt_new (addresses below 2^48)
static int
smmu_map(void *priv, void *pt, u64 iova, u64 phys, size_t size)
{
    struct smmu500 *s = priv;
    int error;

    if (!range_ok(iova, size, pt == NULL))
        return (-EINVAL);
    mutex_lock(&s->lock);
    error = table_map(s, pt != NULL ? pt : s->root[0], 0, iova, phys, size, DESC_PAGE);
    mutex_unlock(&s->lock);
    return (error);
}

static int
smmu_map_ro(void *priv, u64 iova, u64 phys, size_t size)
{
    struct smmu500 *s = priv;
    int error;

    if (!range_ok(iova, size, true))
        return (-EINVAL);
    mutex_lock(&s->lock);
    error = table_map(s, s->root[0], 0, iova, phys, size, DESC_PAGE_RO);
    mutex_unlock(&s->lock);
    return (error);
}

static void
smmu_unmap(void *priv, void *pt, u64 iova, size_t size)
{
    struct smmu500 *s = priv;

    if (!range_ok(iova, size, pt == NULL))
        return;
    mutex_lock(&s->lock);
    table_unmap(s, pt != NULL ? pt : s->root[0], 0, iova, size);
    mutex_unlock(&s->lock);
}

// a file's table: an empty level 0 the cp switches TTBR0 to
static void *
smmu_pt_new(void *priv)
{
    return (pt_new());
}

// after the ring switched away from it (pd_msm_vm_fini): no walk reaches it, and the flush drops
// what the tlb kept of it before the pages are reused
static void
smmu_pt_free(void *priv, void *pt)
{
    struct smmu500 *s = priv;

    mutex_lock(&s->lock);
    bank_flush(s, 0);
    pt_free_tree(pt, 0);
    mutex_unlock(&s->lock);
}

// CP_SMMU_TABLE_UPDATE's TTBR0 for a table (NULL: the empty one), ASID 0 as Linux's [V3 capture]
static u64
smmu_pt_ttbr(void *priv, void *pt)
{
    struct smmu500 *s = priv;

    return ((pt != NULL ? ((struct pt *)pt)->phys : s->empty->phys) & DESC_ADDR);
}

int pd_msm_smmu500_gmu_map(void *priv, u32 gmu_va, u64 phys, size_t size)
{
    struct smmu500 *s = priv;
    int error;

    mutex_lock(&s->lock);
    error = range_ok(gmu_va, size, false) ? table_map(s, s->root[1], 1, gmu_va, phys, size,
        DESC_PAGE_PRIV) : -EINVAL;
    mutex_unlock(&s->lock);
    return (error);
}

// a register window for the pdmsmregs dump: 0 global space 0, 1 global space 1, 2 and 3 banks 0, 1
void __iomem *
pd_msm_smmu500_window(void *priv, int which)
{
    struct smmu500 *s = priv;

    if (s == NULL || s->base == NULL)
        return (NULL);
    switch (which) {
    case 0: return (s->base);
    case 1: return (s->base + s->cb_size);
    case 2: return (s->cb);
    case 3: return (s->cb + s->cb_size);
    default: return (NULL);
    }
}

const struct pd_msm_iommu pd_msm_iommu_smmu500 = {
    .compatible = "qcom,adreno-smmu",
    .attach = smmu_attach,
    .map = smmu_map,
    .map_ro = smmu_map_ro,
    .unmap = smmu_unmap,
    .pt_new = smmu_pt_new,
    .pt_free = smmu_pt_free,
    .pt_ttbr = smmu_pt_ttbr,
    .dump_fault = smmu_dump_fault,
};
