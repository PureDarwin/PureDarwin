// test_smmu500.c - the adreno smmu-500 driver against a fake smmu: streams, tables, flushes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include "test.h"

#include "../pd_msm_smmu500.c"

#undef printf

#define PG 0x1000
// idr1: 4 KB pages, two global pages (npages field 0), ncb banks
#define IDR1(ncb)       (u32)(ncb)
#define CB_BASE         (2 * PG)

struct rig {
    struct device_node *gpu, *gmu, *smmu;
    struct fake_win *win;
    struct device dev;
    bool tlb_stuck;
};

static struct rig R;

static bool
smmu_read(struct fake_win *w, u32 off, u32 *v)
{
    // every bank's tlb sync stays busy when the test asks for it
    if (off >= CB_BASE && (off - CB_BASE) % PG == CB_TLBSTATUS) {
        *v = R.tlb_stuck ? 1 : 0;
        return (true);
    }
    return (false);
}

// a gpu with ngpu iommus entries and a gmu, on a smmu reporting nsmr smrs and ncb banks
static void
rig(int ngpu, int nsmr, int ncb)
{
    memset(&R, 0, sizeof(R));
    R.smmu = fake_node("iommu@3da0000", "qcom,adreno-smmu");
    R.win = fake_node_win(R.smmu, CB_BASE + 8 * PG);
    R.win->on_read = smmu_read;
    fake_reg_set(R.win, SMMU_IDR0, (u32)nsmr);
    fake_reg_set(R.win, SMMU_IDR1, IDR1(ncb));
    R.gmu = fake_node("gmu@3d6a000", "qcom,adreno-gmu-690.0");
    fake_phandle(R.gmu, "iommus", R.smmu, 2, 5, 0x400);
    R.gpu = fake_node("gpu@3d00000", "qcom,adreno-690.0");
    if (ngpu > 0)
        fake_phandle(R.gpu, "iommus", R.smmu, 2, 0, 0xc00);
    if (ngpu > 1)
        fake_phandle(R.gpu, "iommus", R.smmu, 2, 1, 0xc00);
    fake_phandle(R.gpu, "qcom,gmu", R.gmu, 0);
    R.dev.of_node = R.gpu;
}

// the level 3 entry the smmu would use for iova under a table, walked through the physical addresses
static u64
walk_pt(struct pt *root, u64 iova)
{
    u64 *t = (u64 *)(uintptr_t)root->phys;

    for (int level = 0; level < 3; level++) {
        u64 d = t[pt_index(iova, level)];

        if ((d & 3) != 3)
            return (0);
        t = (u64 *)(uintptr_t)(d & DESC_ADDR);
    }
    return (t[pt_index(iova, 3)]);
}

static u64
walk(struct smmu500 *s, int bank, u64 iova)
{
    return (walk_pt(s->root[bank], iova));
}

TEST(streams_from_both_cells)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);

    CHECK(s != NULL);
    CHECK_EQ(fake_reg(R.win, SMMU_SMR(0)), SMR_VALID | 0xc00u << 16 | 0);
    CHECK_EQ(fake_reg(R.win, SMMU_SMR(1)), SMR_VALID | 0xc00u << 16 | 1);
    // the gmu's mask is its own second cell, not the gpu's
    CHECK_EQ(fake_reg(R.win, SMMU_SMR(2)), SMR_VALID | 0x400u << 16 | 5);
    CHECK_EQ(fake_reg(R.win, SMMU_S2CR(0)), 0);
    CHECK_EQ(fake_reg(R.win, SMMU_S2CR(1)), 0);
    CHECK_EQ(fake_reg(R.win, SMMU_S2CR(2)), 1);
    CHECK_EQ(fake_reg(R.win, SMMU_SMR(3)), 0);
}

// one gpu entry must not leave a second smr matching stream 0
TEST(one_gpu_stream_no_duplicate_smr)
{
    rig(1, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);

    CHECK(s != NULL);
    CHECK_EQ(s->nstreams, 2);
    CHECK_EQ(fake_reg(R.win, SMMU_SMR(0)), SMR_VALID | 0xc00u << 16 | 0);
    CHECK_EQ(fake_reg(R.win, SMMU_SMR(1)), SMR_VALID | 0x400u << 16 | 5);
    CHECK_EQ(fake_reg(R.win, SMMU_SMR(2)) & SMR_VALID, 0);
}

TEST(no_gpu_stream_fails_clean)
{
    rig(0, 8, 4);
    CHECK(smmu_attach(&R.dev) == NULL);
    CHECK_EQ(fake_live.kmem, 0);
    CHECK_EQ(fake_live.dma, 0);
}

// a smaller smmu than the streams need is refused, and nothing is left allocated
TEST(too_few_smrs_or_banks_fail_clean)
{
    rig(2, 2, 4);
    CHECK(smmu_attach(&R.dev) == NULL);
    CHECK_EQ(fake_live.kmem, 0);
    CHECK_EQ(fake_live.dma, 0);
    fake_reset();
    rig(2, 8, 1);
    CHECK(smmu_attach(&R.dev) == NULL);
    CHECK_EQ(fake_live.kmem, 0);
    CHECK_EQ(fake_live.dma, 0);
}

TEST(map_writes_page_descriptors)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);
    struct pt *pt = smmu_pt_new(s);
    u64 phys = 0x812340000ull;

    CHECK_EQ(smmu_map(s, pt, 0x100000000ull, phys, 3 * PG), 0);
    for (int i = 0; i < 3; i++)
        CHECK_EQ(walk_pt(pt, 0x100000000ull + i * PG), (phys + i * PG) | DESC_PAGE);
    CHECK_EQ(walk_pt(pt, 0x100000000ull + 3 * PG), 0);
    // the gmu bank's pages are privileged: no el0 access bit
    CHECK_EQ(pd_msm_smmu500_gmu_map(s, 0x60000000, phys, PG), 0);
    CHECK_EQ(walk(s, 1, 0x60000000), phys | DESC_PAGE_PRIV);
    CHECK_EQ(walk(s, 1, 0x60000000) & DESC_AP_RW, 0);
    // bank 0 and bank 1 have separate tables
    CHECK_EQ(walk_pt(pt, 0x60000000), 0);
}

TEST(map_rejects_bad_ranges)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);
    struct pt *pt = smmu_pt_new(s);

    CHECK_EQ(smmu_map(s, pt, 0x100000800ull, 0x80000000, PG), -EINVAL);
    CHECK_EQ(smmu_map(s, pt, 0x100000000ull, 0x80000800, PG), -EINVAL);
    CHECK_EQ(smmu_map(s, pt, 0x100000000ull, 0x80000000, 0x800), -EINVAL);
    CHECK_EQ(smmu_map(s, pt, 1ull << 48, 0x80000000, PG), -EINVAL);
    // the last page below 2^48 is fine, one more page crosses it
    CHECK_EQ(smmu_map(s, pt, (1ull << 48) - PG, 0x80000000, PG), 0);
    CHECK_EQ(smmu_map(s, pt, (1ull << 48) - PG, 0x80000000, 2 * PG), -EINVAL);
}

// a desktop's worth of allocate and free: the table count stays flat
TEST(churn_does_not_exhaust_tables)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);
    struct pt *pt = smmu_pt_new(s);
    long base = fake_live.dma;
    u64 va = 0x100000000ull;
    int failed = 0;

    // 20000 x 2 MB = 40 GB of address space handed out over time, never reused
    for (int i = 0; i < 20000; i++, va += 0x200000) {
        if (smmu_map(s, pt, va, 0x80000000, 0x200000) != 0) {
            failed++;
            break;
        }
        smmu_unmap(s, pt, va, 0x200000);
    }
    CHECK_EQ(failed, 0);
    // what remains is the level 1 and 2 tables on the path, not one level 3 per map
    CHECK(fake_live.dma - base < 64);
    CHECK_EQ(walk_pt(pt, va - 0x200000), 0);
}

// a partly unmapped table stays, the remaining page still translates
TEST(partial_unmap_keeps_table)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);
    struct pt *pt = smmu_pt_new(s);

    CHECK_EQ(smmu_map(s, pt, 0x100000000ull, 0x80000000, 2 * PG), 0);
    smmu_unmap(s, pt, 0x100000000ull, PG);
    CHECK_EQ(walk_pt(pt, 0x100000000ull), 0);
    CHECK_EQ(walk_pt(pt, 0x100000000ull + PG), (0x80000000 + PG) | DESC_PAGE);
}

TEST(stuck_tlb_sync_is_an_error)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);
    struct pt *pt = smmu_pt_new(s);

    R.tlb_stuck = true;
    CHECK_EQ(smmu_map(s, pt, 0x100000000ull, 0x80000000, PG), -ETIMEDOUT);
}


// bank 0 as Linux has it [A690 spec 6.3, V3 capture]: the kernel's table in TTBR1, an empty one in
// TTBR0 until the ring switches a file's in, both halves walking with non-cacheable walks (V1)
TEST(bank0_has_kernel_half_and_empty_ttbr0)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);
    u32 cb0 = CB_BASE;

    CHECK(s != NULL);
    CHECK_EQ(fake_reg(R.win, cb0 + CB_TCR), 0x80100010);
    CHECK_EQ(fake_reg(R.win, cb0 + CB_TCR2), 0x00038011);
    CHECK_EQ(readq(R.win->mem + cb0 + CB_TTBR1), s->root[0]->phys);
    CHECK_EQ(readq(R.win->mem + cb0 + CB_TTBR0), s->empty->phys);
    CHECK_EQ(smmu_pt_ttbr(s, NULL), s->empty->phys);
}

// pt NULL is the kernel's half, bit 48 set; a file's table takes addresses below 2^48 only
TEST(kernel_half_and_file_half)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);
    struct pt *pt = smmu_pt_new(s);
    u64 k = 1ull << 48;

    CHECK_EQ(smmu_map(s, NULL, k, 0x80000000, PG), 0);
    CHECK_EQ(walk(s, 0, k), 0x80000000 | DESC_PAGE);
    CHECK_EQ(smmu_map(s, NULL, 0x100000000ull, 0x80000000, PG), -EINVAL);
    CHECK_EQ(smmu_map(s, NULL, 2 * k - PG, 0x80000000, 2 * PG), -EINVAL);
    CHECK_EQ(smmu_map(s, pt, k, 0x80000000, PG), -EINVAL);
    // the same low bits in the two halves are different tables
    CHECK_EQ(smmu_map(s, pt, 0x100000000ull, 0x90000000, PG), 0);
    CHECK_EQ(walk_pt(pt, 0x100000000ull), 0x90000000 | DESC_PAGE);
    CHECK_EQ(walk(s, 0, k + 0x100000000ull), 0);
    CHECK_EQ(smmu_pt_ttbr(s, pt), pt->phys);
}

// two files' tables at the same address hold their own pages, and freeing one frees all of it
TEST(file_tables_are_separate_and_free_whole)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);
    long base = fake_live.dma;
    struct pt *a = smmu_pt_new(s), *b = smmu_pt_new(s);

    CHECK_EQ(smmu_map(s, a, 0x100000000ull, 0x80000000, 4 * PG), 0);
    CHECK_EQ(smmu_map(s, b, 0x100000000ull, 0x90000000, 4 * PG), 0);
    CHECK_EQ(walk_pt(a, 0x100000000ull + PG), (0x80000000 + PG) | DESC_PAGE);
    CHECK_EQ(walk_pt(b, 0x100000000ull + PG), (0x90000000 + PG) | DESC_PAGE);
    smmu_pt_free(s, a);
    smmu_pt_free(s, b);
    CHECK_EQ(fake_live.dma, base);
}

// the kernel half's read-only pages: AP 0b11, no XN or PXN, the other bits as DESC_PAGE (x1e80100
// spec 7.1 attrs 0xec0). the default map stays read-write
TEST(map_ro_writes_read_only_descriptors)
{
    rig(2, 8, 4);
    struct smmu500 *s = smmu_attach(&R.dev);
    u64 k = 1ull << 48, phys = 0x812340000ull;

    CHECK_EQ(pd_msm_iommu_smmu500.map_ro(s, k, phys, 2 * PG), 0);
    CHECK_EQ(walk(s, 0, k), phys | 0xec3);
    CHECK_EQ(walk(s, 0, k + PG), (phys + PG) | 0xec3);
    CHECK_EQ(walk(s, 0, k) & (3ull << 53), 0);
    CHECK_EQ(DESC_PAGE_RO, DESC_PAGE | (2ull << 6));
    CHECK_EQ(smmu_map(s, NULL, k + 2 * PG, phys, PG), 0);
    CHECK_EQ(walk(s, 0, k + 2 * PG), phys | 0xe43);
    // the kernel half only
    CHECK_EQ(pd_msm_iommu_smmu500.map_ro(s, 0x100000000ull, phys, PG), -EINVAL);
    CHECK_EQ(pd_msm_iommu_smmu500.map_ro(s, k, phys + 0x800, PG), -EINVAL);
    smmu_unmap(s, NULL, k, 2 * PG);
    CHECK_EQ(walk(s, 0, k), 0);
}

TEST_MAIN("smmu500",
    T(bank0_has_kernel_half_and_empty_ttbr0),
    T(kernel_half_and_file_half),
    T(file_tables_are_separate_and_free_whole),
    T(streams_from_both_cells),
    T(one_gpu_stream_no_duplicate_smr),
    T(no_gpu_stream_fails_clean),
    T(too_few_smrs_or_banks_fail_clean),
    T(map_writes_page_descriptors),
    T(map_ro_writes_read_only_descriptors),
    T(map_rejects_bad_ranges),
    T(churn_does_not_exhaust_tables),
    T(partial_unmap_keeps_table),
    T(stuck_tlb_sync_is_an_error))
