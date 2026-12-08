// test_pgtable.c - pd_msm_vm.c: a gpu address space per file and MSM_INFO_SET_IOVA's rules, as
// Linux 7.0.14 answered them on the X13s [msm-uapi.md, observations/a690-v3-pgtable.txt]
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include "test.h"
#include <linux/list.h>

#include "../pd_msm_vm.c"

extern long fake_bos;

// MARK: - a fake iommu: every 4 KiB page each table maps, kept in a list

#define MAXPAGES 8192
static struct { void *pt; u64 iova, phys; } sPages[MAXPAGES];
static int sNpages, sTables, sFails;

static int
fake_map(void *priv, void *pt, u64 iova, u64 phys, size_t size)
{
    if (sFails > 0 && --sFails == 0)
        return (-ENOMEM);
    for (u64 off = 0; off < size; off += 0x1000) {
        if (sNpages == MAXPAGES)
            return (-ENOMEM);
        sPages[sNpages].pt = pt;
        sPages[sNpages].iova = iova + off;
        sPages[sNpages++].phys = phys + off;
    }
    return (0);
}

static void
fake_unmap(void *priv, void *pt, u64 iova, size_t size)
{
    for (int i = 0; i < sNpages; i++)
        if (sPages[i].pt == pt && sPages[i].iova >= iova && sPages[i].iova < iova + size)
            sPages[i--] = sPages[--sNpages];
}

// what pt translates iova to, 0 for nothing
static u64
lookup(void *pt, u64 iova)
{
    for (int i = 0; i < sNpages; i++)
        if (sPages[i].pt == pt && sPages[i].iova == iova)
            return (sPages[i].phys);
    return (0);
}

static void *fake_pt_new(void *priv) { sTables++; return (kzalloc(8, 0)); }
static void fake_pt_free(void *priv, void *pt) { sTables--; kfree(pt); }
static const struct pd_msm_iommu sIommu = {
    .compatible = "fake", .map = fake_map, .unmap = fake_unmap, .pt_new = fake_pt_new, .pt_free = fake_pt_free,
};

int
pd_msm_iommu_map(struct pd_msm_dev *mdev, void *pt, u64 iova, u64 phys, size_t size)
{
    return (fake_map(NULL, pt, iova, phys, size));
}

void
pd_msm_iommu_unmap(struct pd_msm_dev *mdev, void *pt, u64 iova, size_t size)
{
    fake_unmap(NULL, pt, iova, size);
}

// MARK: - the rest of the driver as far as pd_msm_vm.c reaches

static u32 sCompleted, sWaits, sLeaves;
static int sLeaveError;

int
pd_msm_gpu_wait(struct pd_msm_dev *mdev, u32 seqno, s64 timeout_ns)
{
    sWaits++;
    return ((s32)(sCompleted - seqno) >= 0 ? 0 : -ETIMEDOUT);
}

int
pd_msm_gpu_leave_vm(struct pd_msm_dev *mdev, struct pd_msm_vm *vm)
{
    sLeaves++;
    return (sLeaveError);
}

static const struct pd_msm_info sInfo = {
    .name = "a690", .va_start = 0x100000000ull, .va_end = 0x0001000000000000ull,
    .kva_start = 0x0001000000000000ull, .kva_end = 0x0001fffffffff000ull,
};
static struct pd_msm_dev sDev;

#define START   0x100000000ull
#define BASE    (START + 0x10000000ull)    // VA_START + 256 MiB, as v3-capture's rules
#define END     0x0001000000000000ull
#define SZ      0x10000ull                 // 64 KiB buffers, as the capture's

static struct pd_msm_dev *
dev(void)
{
    memset(&sDev, 0, sizeof(sDev));
    sDev.info = &sInfo;
    sDev.gpu.iommu = &sIommu;
    sDev.gpu.running = true;
    mutex_init(&sDev.gpu.lock);
    mutex_init(&sDev.gpu.vm_lock);
    sNpages = sTables = sFails = 0;
    sCompleted = sWaits = sLeaves = 0;
    sLeaveError = 0;
    return (&sDev);
}

static struct pd_msm_bo *
bo(u64 size)
{
    return (pd_msm_bo_new(NULL, size, 0));
}

static void
put(struct pd_msm_bo *b)
{
    pd_msm_vm_bo_free(&sDev, b);
    drm_gem_object_put(&b->base);
}

// SET_IOVA on a fresh 64 KiB buffer, which is freed again: the answer
static int
fresh(struct pd_msm_vm *vm, u64 iova)
{
    struct pd_msm_bo *b = bo(SZ);
    int error = pd_msm_vm_set_iova(&sDev, vm, b, iova);

    put(b);
    return (error);
}

// MARK: - the rules

TEST(has_vms_needs_tables_and_a_kernel_half)
{
    dev();
    CHECK(pd_msm_has_vms(&sDev));
    struct pd_msm_info shared = sInfo;
    shared.kva_start = 0;
    sDev.info = &shared;
    CHECK(!pd_msm_has_vms(&sDev));
    struct pd_msm_iommu one = sIommu;
    one.pt_new = NULL;
    sDev.info = &sInfo;
    sDev.gpu.iommu = &one;
    CHECK(!pd_msm_has_vms(&sDev));
}

// a buffer at base, and what may sit around it: nothing over it, anything next to it [OBS v3 1]
TEST(set_iova_places_and_refuses_overlaps)
{
    struct pd_msm_vm vm;
    u64 got = 0;

    dev();
    CHECK_EQ(pd_msm_vm_init(&sDev, &vm), 0);
    struct pd_msm_bo *a = bo(SZ);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, a, BASE), 0);
    CHECK_EQ(pd_msm_vm_iova(&sDev, &vm, a, &got), 0);
    CHECK_EQ(got, BASE);
    CHECK_EQ(lookup(vm.pt, BASE + 0x1000), a->chunks[0].phys + 0x1000);
    CHECK_EQ(fresh(&vm, BASE), -ENOSPC);
    CHECK_EQ(fresh(&vm, BASE - SZ + 0x1000), -ENOSPC);
    CHECK_EQ(fresh(&vm, BASE + SZ - 0x1000), -ENOSPC);
    CHECK_EQ(fresh(&vm, BASE + SZ), 0);
    CHECK_EQ(fresh(&vm, BASE - SZ), 0);
    CHECK_EQ(pd_msm_vm_iova(&sDev, &vm, a, &got), 0);
    CHECK_EQ(got, BASE);
    put(a);
    pd_msm_vm_fini(&sDev, &vm);
}

TEST(set_iova_alignment_and_range)
{
    struct pd_msm_vm vm;

    dev();
    pd_msm_vm_init(&sDev, &vm);
    CHECK_EQ(fresh(&vm, BASE + 0x200001), -ENOSPC);
    CHECK_EQ(fresh(&vm, BASE + 0x200800), -ENOSPC);
    CHECK_EQ(fresh(&vm, BASE + 0x201000), 0);
    CHECK_EQ(fresh(&vm, START - 0x1000), -ENOSPC);
    CHECK_EQ(fresh(&vm, END - SZ), 0);
    CHECK_EQ(fresh(&vm, END - 0x1000), -ENOSPC);
    CHECK_EQ(fresh(&vm, END), -ENOSPC);
    CHECK_EQ(fresh(&vm, 1ull << 48), -ENOSPC);
    CHECK_EQ(fresh(&vm, ~0ull & ~0xfffull), -ENOSPC);   // wraps
    CHECK_EQ(sNpages, 0);
    pd_msm_vm_fini(&sDev, &vm);
}

// a buffer's whole size counts, rounded to 4 KiB [OBS v3: a 5000-byte buffer holds 8 KiB]
TEST(set_iova_covers_the_whole_buffer)
{
    struct pd_msm_vm vm;

    dev();
    pd_msm_vm_init(&sDev, &vm);
    struct pd_msm_bo *b = bo(5000);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, b, BASE), 0);
    CHECK_EQ(fresh(&vm, BASE + 0x1000), -ENOSPC);
    CHECK_EQ(fresh(&vm, BASE + b->base.size), 0);
    put(b);
    pd_msm_vm_fini(&sDev, &vm);
}

// the same address again is 0, another one EBUSY; unlike Linux, the old mapping stays
TEST(set_iova_once_per_buffer)
{
    struct pd_msm_vm vm;
    u64 got = 0;

    dev();
    pd_msm_vm_init(&sDev, &vm);
    struct pd_msm_bo *a = bo(SZ);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, a, BASE), 0);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, a, BASE), 0);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, a, BASE + 0x400000), -EBUSY);
    CHECK_EQ(pd_msm_vm_iova(&sDev, &vm, a, &got), 0);
    CHECK_EQ(got, BASE);
    CHECK_EQ(fresh(&vm, BASE), -ENOSPC);
    CHECK_EQ(fresh(&vm, BASE + 0x400000), 0);
    put(a);
    pd_msm_vm_fini(&sDev, &vm);
}

// 0 clears, once the gpu has finished with the buffer, and the buffer may take a new address
TEST(set_iova_zero_clears_after_the_gpu)
{
    struct pd_msm_vm vm;
    u64 got = 0;

    dev();
    pd_msm_vm_init(&sDev, &vm);
    struct pd_msm_bo *c = bo(SZ);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, c, BASE + 0x800000), 0);
    c->last_fence = 9;
    sCompleted = 8;
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, c, 0), -ETIMEDOUT);
    CHECK_EQ(fresh(&vm, BASE + 0x800000), -ENOSPC);
    sCompleted = 9;
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, c, 0), 0);
    CHECK_EQ(lookup(vm.pt, BASE + 0x800000), 0);
    CHECK_EQ(fresh(&vm, BASE + 0x800000), 0);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, c, BASE + 0xc00000), 0);
    CHECK_EQ(pd_msm_vm_iova(&sDev, &vm, c, &got), 0);
    CHECK_EQ(got, BASE + 0xc00000);
    // 0 on a buffer without an address does nothing
    CHECK_EQ(fresh(&vm, 0), 0);
    put(c);
    pd_msm_vm_fini(&sDev, &vm);
}

// GET_IOVA picks the lowest free address from VA_START, around chosen ones; a picked buffer can
// be set only to its own address [OBS v3]
TEST(get_iova_picks_the_lowest_free)
{
    struct pd_msm_vm vm;
    u64 got = 0;

    dev();
    pd_msm_vm_init(&sDev, &vm);
    struct pd_msm_bo *a = bo(SZ), *b = bo(SZ), *c = bo(SZ), *d = bo(SZ);
    CHECK_EQ(pd_msm_vm_iova(&sDev, &vm, a, &got), 0);
    CHECK_EQ(got, START);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, b, START + SZ), 0);
    CHECK_EQ(pd_msm_vm_iova(&sDev, &vm, c, &got), 0);
    CHECK_EQ(got, START + 2 * SZ);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, c, BASE), -EBUSY);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, c, START + 2 * SZ), 0);
    // a hole left by a freed buffer is reused
    put(b);
    CHECK_EQ(pd_msm_vm_iova(&sDev, &vm, d, &got), 0);
    CHECK_EQ(got, START + SZ);
    put(a);
    put(c);
    put(d);
    pd_msm_vm_fini(&sDev, &vm);
}

// two files, the same address, their own buffers; one buffer in two files at two addresses; a
// freed buffer leaves both [OBS v3 2: two processes at 0x100200000 each read their own data]
TEST(spaces_are_separate)
{
    struct pd_msm_vm v1, v2;
    u64 got = 0;

    dev();
    pd_msm_vm_init(&sDev, &v1);
    pd_msm_vm_init(&sDev, &v2);
    CHECK(v1.id != v2.id);
    struct pd_msm_bo *x = bo(SZ), *y = bo(SZ), *shared = bo(SZ);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &v1, x, 0x100200000ull), 0);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &v2, y, 0x100200000ull), 0);
    CHECK_EQ(lookup(v1.pt, 0x100200000ull), x->chunks[0].phys);
    CHECK_EQ(lookup(v2.pt, 0x100200000ull), y->chunks[0].phys);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &v1, shared, BASE + 0x2800000), 0);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &v2, shared, BASE + 0x3000000), 0);
    CHECK_EQ(pd_msm_vm_iova(&sDev, &v1, shared, &got), 0);
    CHECK_EQ(got, BASE + 0x2800000);
    put(shared);
    CHECK_EQ(lookup(v1.pt, BASE + 0x2800000), 0);
    CHECK_EQ(lookup(v2.pt, BASE + 0x3000000), 0);
    CHECK_EQ(fresh(&v2, BASE + 0x2800000), 0);
    put(x);
    put(y);
    pd_msm_vm_fini(&sDev, &v1);
    pd_msm_vm_fini(&sDev, &v2);
    CHECK_EQ(sTables, 0);
    CHECK_EQ(sNpages, 0);
}

// closing: waits for the file's last submit and for the ring to leave its table, then unmaps what
// is left (buffers still alive elsewhere) and frees the table
TEST(fini_waits_leaves_and_frees)
{
    struct pd_msm_vm vm;

    dev();
    long kmem = fake_live.kmem;
    pd_msm_vm_init(&sDev, &vm);
    struct pd_msm_bo *alive = bo(SZ);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, alive, BASE), 0);
    vm.last_fence = 4;
    sCompleted = 4;
    pd_msm_vm_fini(&sDev, &vm);
    CHECK(sWaits >= 1);
    CHECK_EQ(sLeaves, 1);
    CHECK_EQ(sTables, 0);
    CHECK_EQ(sNpages, 0);
    CHECK(list_empty(&alive->vmas));
    put(alive);
    CHECK_EQ(fake_live.kmem, kmem);
}

// a gpu that never finishes the file's work, or never leaves its table, keeps the table mapped
TEST(fini_keeps_a_table_the_gpu_is_on)
{
    struct pd_msm_vm vm;

    dev();
    pd_msm_vm_init(&sDev, &vm);
    struct pd_msm_bo *b = bo(SZ);
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, b, BASE), 0);
    vm.last_fence = 5;
    sCompleted = 4;
    pd_msm_vm_fini(&sDev, &vm);
    CHECK_EQ(sTables, 1);
    CHECK(lookup(vm.pt, BASE) != 0);
    sCompleted = 5;
    sLeaveError = -ETIMEDOUT;
    pd_msm_vm_fini(&sDev, &vm);
    CHECK_EQ(sTables, 1);
    sLeaveError = 0;
    pd_msm_vm_fini(&sDev, &vm);
    CHECK_EQ(sTables, 0);
    put(b);
}

// a mapping that fails part way leaves nothing behind
TEST(failed_map_leaves_nothing)
{
    struct pd_msm_vm vm;
    u64 got = 0;

    dev();
    pd_msm_vm_init(&sDev, &vm);
    struct pd_msm_bo *b = bo(SZ);
    sFails = 1;
    CHECK_EQ(pd_msm_vm_set_iova(&sDev, &vm, b, BASE), -ENOMEM);
    CHECK_EQ(sNpages, 0);
    CHECK(list_empty(&vm.vmas));
    CHECK(list_empty(&b->vmas));
    CHECK_EQ(pd_msm_vm_iova(&sDev, &vm, b, &got), 0);
    CHECK_EQ(got, START);
    put(b);
    pd_msm_vm_fini(&sDev, &vm);
}

TEST_MAIN("pgtable",
    T(has_vms_needs_tables_and_a_kernel_half),
    T(set_iova_places_and_refuses_overlaps),
    T(set_iova_alignment_and_range),
    T(set_iova_covers_the_whole_buffer),
    T(set_iova_once_per_buffer),
    T(set_iova_zero_clears_after_the_gpu),
    T(get_iova_picks_the_lowest_free),
    T(spaces_are_separate),
    T(fini_waits_leaves_and_frees),
    T(fini_keeps_a_table_the_gpu_is_on),
    T(failed_map_leaves_nothing),
)
