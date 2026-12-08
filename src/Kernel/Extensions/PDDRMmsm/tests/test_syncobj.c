// test_syncobj.c - pd_msm_sync.c: the submits' dma_fences and the submit ioctl's binary syncobjs
// (x13s-vulkan-runbook.md V2) against a fake dma-fence core and syncobj table
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include "test.h"
#include "fake_sync.h"

// pd_fbsd_os.h's wait channel: one thread, the lock only guards fence_error
static int pdos_wait_lock(void) { return (0); }
static void pdos_wait_unlock(int state) { }

#include "../pd_msm_sync.c"

// the gpu's fence word, which pd_msm_gpu_completed reads
static u32 sCompleted;
u32 pd_msm_gpu_completed(struct pd_msm_dev *mdev) { return (sCompleted); }

static struct pd_msm_dev sDev;
static struct drm_file sFile;
static long sKmem;

static struct pd_msm_dev *
dev(void)
{
    memset(&sDev, 0, sizeof(sDev));
    pd_msm_fence_init(&sDev);
    sCompleted = 0;
    fake_copy_fail = -1;
    fake_fence_wait_hook = NULL;
    fake_syncobj_finds = 0;
    sKmem = fake_live.kmem;
    return (&sDev);
}

// what the test made and freed balances, fences and syncobjs both
static void
check_nothing_left(void)
{
    fake_syncobjs_free();
    CHECK(list_empty(&sDev.gpu.fences));
    CHECK_EQ(fake_fences, 0);
    CHECK_EQ(fake_live.kmem, sKmem);
}

// a submit's fence as pd_msm_gpu_submit hands it out: armed under gpu.lock, the submit's reference
static struct dma_fence *
armed(u32 seqno)
{
    struct dma_fence *f = pd_msm_fence_new(&sDev);

    pd_msm_fence_arm(&sDev, f, seqno);
    return (f);
}

static int
nfences(void)
{
    struct pd_msm_fence *mf, *n;
    int count = 0;

    list_for_each_entry_safe(mf, n, &sDev.gpu.fences, link)
        count++;
    return (count);
}

// the submit ioctl's syncobj half, with arrays the test lays out
static struct drm_msm_syncobj sIn[4], sOut[4];

static struct drm_msm_gem_submit
submit(u32 flags, u32 nin, u32 nout)
{
    struct drm_msm_gem_submit r = {
        .flags = MSM_PIPE_3D0 | MSM_SUBMIT_NO_IMPLICIT | flags,
        .in_syncobjs = (u64)(uintptr_t)sIn,
        .out_syncobjs = (u64)(uintptr_t)sOut,
        .nr_in_syncobjs = nin,
        .nr_out_syncobjs = nout,
        .syncobj_stride = sizeof(struct drm_msm_syncobj),
    };
    return (r);
}

// the whole of a submit as gem_submit runs it, the gpu taking it as seqno
static int
run_submit(const struct drm_msm_gem_submit *req, u32 seqno, struct dma_fence **fence)
{
    struct pd_msm_submit_sync s;
    int error = pd_msm_sync_prepare(&sDev, &sFile, req, &s);

    if (error == 0) {
        pd_msm_fence_arm(&sDev, s.fence, seqno);
        pd_msm_sync_commit(&s);
        if (fence != NULL)
            *fence = dma_fence_get(s.fence);
    }
    pd_msm_sync_release(&s);
    return (error);
}

// MARK: - fences

// spec: one fence per submit on the ring's context, signalled in ring order as the gpu's
// fence word passes each seqno, the list's reference dropped as it goes
TEST(fences_retire_in_ring_order)
{
    dev();
    struct dma_fence *f[3] = { armed(1), armed(2), armed(3) };

    CHECK_EQ(f[0]->context, sDev.gpu.fence_context);
    CHECK_EQ(f[2]->seqno, 3);
    CHECK_EQ(f[0]->refcount, 2);
    sCompleted = 2;
    pd_msm_fence_retire(&sDev);
    CHECK(f[0]->signaled && f[1]->signaled && !f[2]->signaled);
    CHECK_EQ(f[0]->refcount, 1);
    CHECK_EQ(f[2]->refcount, 2);
    CHECK_EQ(nfences(), 1);
    CHECK_EQ(f[0]->error, 0);
    sCompleted = 3;
    pd_msm_fence_retire(&sDev);
    CHECK(f[2]->signaled);
    CHECK_EQ(nfences(), 0);
    for (int i = 0; i < 3; i++)
        pd_msm_fence_put(f[i]);
    check_nothing_left();
}

// the ring's seqno wraps at 32 bits, its fences compare the way the gpu's word does
TEST(fences_retire_across_seqno_wrap)
{
    dev();
    struct dma_fence *a = armed(0xffffffffu), *b = armed(1);

    sCompleted = 0;
    pd_msm_fence_retire(&sDev);
    CHECK(a->signaled && !b->signaled);
    sCompleted = 1;
    pd_msm_fence_retire(&sDev);
    CHECK(b->signaled);
    pd_msm_fence_put(a);
    pd_msm_fence_put(b);
    check_nothing_left();
}

// the gate's last case: a submit queued when the gpu stops signals with the stop's error
// instead of hanging; the ones the gpu had already passed keep their success
TEST(stopped_gpu_signals_pending_fences_with_error)
{
    dev();
    struct dma_fence *done = armed(1), *queued = armed(2);

    sCompleted = 1;
    sDev.gpu.fence_error = -ENODEV;
    pd_msm_fence_retire(&sDev);
    CHECK(done->signaled);
    CHECK_EQ(done->error, 0);
    CHECK(queued->signaled);
    CHECK_EQ(queued->error, -ENODEV);
    CHECK_EQ(nfences(), 0);
    pd_msm_fence_put(done);
    pd_msm_fence_put(queued);
    check_nothing_left();
}

// before the interrupt retires it, asking the fence reads the gpu's fence word
TEST(fence_reads_the_gpu_before_the_interrupt)
{
    dev();
    struct dma_fence *f = armed(5);

    sCompleted = 4;
    CHECK(!dma_fence_is_signaled(f));
    sCompleted = 5;
    CHECK(dma_fence_is_signaled(f));
    // already signalled: retiring it again only drops the list's reference
    pd_msm_fence_retire(&sDev);
    CHECK_EQ(nfences(), 0);
    CHECK_EQ(f->refcount, 1);
    pd_msm_fence_put(f);
    check_nothing_left();
}

// a submit that fails before the ring never armed its fence: freed, never signalled
TEST(unarmed_fence_is_freed)
{
    dev();
    struct dma_fence *f = pd_msm_fence_new(&sDev);

    CHECK(f != NULL);
    CHECK_EQ(fake_fences, 0);
    pd_msm_fence_put(f);
    pd_msm_fence_put(NULL);
    check_nothing_left();
}

// MARK: - out syncobjs

// spec 2: after the submit, its fence is installed in each out syncobj (Turnip: one, stride 16,
// point 0), and signals when the gpu passes it
TEST(out_syncobj_gets_the_submits_fence)
{
    dev();
    struct drm_syncobj *so = fake_syncobj_new(3, NULL);
    struct drm_msm_gem_submit req = submit(MSM_SUBMIT_SYNCOBJ_OUT, 0, 1);
    struct dma_fence *f = NULL;

    sOut[0] = (struct drm_msm_syncobj){ .handle = 3 };
    CHECK_EQ(run_submit(&req, 7, &f), 0);
    CHECK(so->fence == f);
    CHECK_EQ(f->seqno, 7);
    CHECK_EQ(so->refcount, 1);
    CHECK(!f->signaled);
    sCompleted = 7;
    pd_msm_fence_retire(&sDev);
    CHECK(so->fence->signaled);
    dma_fence_put(f);
    check_nothing_left();
}

// an out syncobj that already held a fence has it replaced, the old one released
TEST(out_syncobj_replaces_its_old_fence)
{
    dev();
    struct dma_fence *old = armed(1);
    struct drm_syncobj *so = fake_syncobj_new(2, old);
    struct drm_msm_gem_submit req = submit(MSM_SUBMIT_SYNCOBJ_OUT, 0, 1);

    sOut[0] = (struct drm_msm_syncobj){ .handle = 2 };
    CHECK_EQ(run_submit(&req, 2, NULL), 0);
    CHECK(so->fence != old);
    CHECK_EQ(old->refcount, 2);         // the test's and the list's
    sCompleted = 2;
    pd_msm_fence_retire(&sDev);
    pd_msm_fence_put(old);
    check_nothing_left();
}

// spec 2: timelines are not offered, so a point is EINVAL; out syncobjs take no flags; an
// unknown handle is ENOENT. All before the submit, which must then not run
TEST(out_syncobj_errors_fail_before_the_submit)
{
    struct { struct drm_msm_syncobj d; int error; } cases[] = {
        { { .handle = 1, .point = 1 }, -EINVAL },
        { { .handle = 1, .flags = MSM_SYNCOBJ_RESET }, -EINVAL },
        { { .handle = 9 }, -ENOENT },
    };

    for (int i = 0; i < (int)nitems(cases); i++) {
        dev();
        fake_syncobj_new(1, NULL);
        struct drm_msm_gem_submit req = submit(MSM_SUBMIT_SYNCOBJ_OUT, 0, 1);
        struct pd_msm_submit_sync s;

        sOut[0] = cases[i].d;
        CHECK_EQ(pd_msm_sync_prepare(&sDev, &sFile, &req, &s), cases[i].error);
        pd_msm_sync_release(&s);
        CHECK(fake_syncobjs[1]->fence == NULL);
        check_nothing_left();
    }
}

// MARK: - in syncobjs

// wait hooks: the gpu reaching the fence, or a signal interrupting the wait
static int sWaits;
static long
gpu_runs(struct dma_fence *f)
{
    sWaits++;
    sCompleted = (u32)f->seqno;
    return (0);
}

static long interrupted(struct dma_fence *f) { return (-EINTR); }

// spec 3: an in syncobj is waited on, on the cpu, before the submit reaches the ring. With
// MSM_SYNCOBJ_RESET it is emptied once the submit is on the ring, without it it keeps its fence
TEST(in_syncobj_is_waited_on_then_reset)
{
    dev();
    struct dma_fence *first = armed(1);
    struct drm_syncobj *reset = fake_syncobj_new(4, first), *kept = fake_syncobj_new(5, first);
    struct drm_msm_gem_submit req = submit(MSM_SUBMIT_SYNCOBJ_IN, 0, 0);

    sWaits = 0;
    fake_fence_wait_hook = gpu_runs;
    sIn[0] = (struct drm_msm_syncobj){ .handle = 4, .flags = MSM_SYNCOBJ_RESET };
    sIn[1] = (struct drm_msm_syncobj){ .handle = 5 };
    req.nr_in_syncobjs = 2;
    CHECK_EQ(run_submit(&req, 2, NULL), 0);
    CHECK_EQ(sWaits, 1);                // the second found it signalled
    CHECK(first->signaled);
    CHECK(reset->fence == NULL);
    CHECK(kept->fence == first);
    sCompleted = 2;
    pd_msm_fence_retire(&sDev);
    pd_msm_fence_put(first);
    check_nothing_left();
}

// a wait a signal interrupts fails the submit with the wait's error, nothing reset or installed
TEST(interrupted_in_wait_fails_the_submit)
{
    dev();
    struct dma_fence *pending = armed(1);
    struct drm_syncobj *in = fake_syncobj_new(1, pending), *out = fake_syncobj_new(2, NULL);
    struct drm_msm_gem_submit req = submit(MSM_SUBMIT_SYNCOBJ_IN | MSM_SUBMIT_SYNCOBJ_OUT, 1, 1);

    fake_fence_wait_hook = interrupted;
    sIn[0] = (struct drm_msm_syncobj){ .handle = 1, .flags = MSM_SYNCOBJ_RESET };
    sOut[0] = (struct drm_msm_syncobj){ .handle = 2 };
    CHECK_EQ(run_submit(&req, 2, NULL), -EINTR);
    CHECK(in->fence == pending);
    CHECK(out->fence == NULL);
    sCompleted = 1;
    pd_msm_fence_retire(&sDev);
    pd_msm_fence_put(pending);
    check_nothing_left();
}

// what drm_syncobj_find_fence answers for a binary syncobj: EINVAL when it holds no fence,
// ENOENT for no such handle; a point, or a flag other than RESET, is EINVAL
TEST(in_syncobj_errors)
{
    struct { struct drm_msm_syncobj d; int error; } cases[] = {
        { { .handle = 1 }, -EINVAL },               // empty
        { { .handle = 9 }, -ENOENT },
        { { .handle = 2, .point = 3 }, -EINVAL },
        { { .handle = 2, .flags = 2 }, -EINVAL },
    };

    for (int i = 0; i < (int)nitems(cases); i++) {
        dev();
        struct dma_fence *f = armed(1);
        fake_syncobj_new(1, NULL);
        fake_syncobj_new(2, f);
        struct drm_msm_gem_submit req = submit(MSM_SUBMIT_SYNCOBJ_IN, 1, 0);
        struct pd_msm_submit_sync s;

        sIn[0] = cases[i].d;
        CHECK_EQ(pd_msm_sync_prepare(&sDev, &sFile, &req, &s), cases[i].error);
        pd_msm_sync_release(&s);
        sCompleted = 1;
        pd_msm_fence_retire(&sDev);
        pd_msm_fence_put(f);
        check_nothing_left();
    }
}

// one syncobj both reset as an in and given the submit's fence as an out ends with the new
// fence: reset first, as the reference driver does
TEST(syncobj_both_in_and_out_ends_with_the_new_fence)
{
    dev();
    struct dma_fence *prev = armed(1), *f = NULL;
    struct drm_syncobj *so = fake_syncobj_new(6, prev);
    struct drm_msm_gem_submit req = submit(MSM_SUBMIT_SYNCOBJ_IN | MSM_SUBMIT_SYNCOBJ_OUT, 1, 1);

    sCompleted = 1;
    sIn[0] = (struct drm_msm_syncobj){ .handle = 6, .flags = MSM_SYNCOBJ_RESET };
    sOut[0] = (struct drm_msm_syncobj){ .handle = 6 };
    CHECK_EQ(run_submit(&req, 2, &f), 0);
    CHECK(so->fence == f);
    sCompleted = 2;
    pd_msm_fence_retire(&sDev);
    dma_fence_put(f);
    pd_msm_fence_put(prev);
    check_nothing_left();
}

// MARK: - the arrays

// the stride is the caller's element size: smaller than the structure is EINVAL, larger skips
// the tail of each element
TEST(syncobj_stride)
{
    dev();
    fake_syncobj_new(1, NULL);
    fake_syncobj_new(2, NULL);
    struct drm_msm_gem_submit req = submit(MSM_SUBMIT_SYNCOBJ_OUT, 0, 2);
    struct pd_msm_submit_sync s;
    u32 wide[2][6] = { { 1 }, { 2 } };  // 24-byte elements, handle first

    req.syncobj_stride = 8;
    CHECK_EQ(pd_msm_sync_prepare(&sDev, &sFile, &req, &s), -EINVAL);
    pd_msm_sync_release(&s);
    req.syncobj_stride = sizeof(wide[0]);
    req.out_syncobjs = (u64)(uintptr_t)wide;
    CHECK_EQ(pd_msm_sync_prepare(&sDev, &sFile, &req, &s), 0);
    CHECK_EQ(s.nout, 2);
    CHECK(s.out[1] == fake_syncobjs[2]);
    pd_msm_sync_release(&s);
    check_nothing_left();
}

// without its flag an array is not read, whatever its count says (the reference driver's rule)
TEST(syncobj_arrays_need_their_flags)
{
    dev();
    struct drm_msm_gem_submit req = submit(0, 3, 3);
    struct pd_msm_submit_sync s;

    req.syncobj_stride = 0;
    CHECK_EQ(pd_msm_sync_prepare(&sDev, &sFile, &req, &s), 0);
    CHECK_EQ(fake_syncobj_finds, 0);
    CHECK(s.fence != NULL);
    pd_msm_sync_release(&s);
    check_nothing_left();
}

// a fault reading either array, or more entries than the driver takes, fails cleanly
TEST(syncobj_array_faults_and_limits)
{
    dev();
    fake_syncobj_new(1, NULL);
    struct drm_msm_gem_submit req = submit(MSM_SUBMIT_SYNCOBJ_OUT, 0, 2);
    struct pd_msm_submit_sync s;

    sOut[0] = (struct drm_msm_syncobj){ .handle = 1 };
    sOut[1] = (struct drm_msm_syncobj){ .handle = 1 };
    fake_copy_fail = 1;                 // the second element faults
    CHECK_EQ(pd_msm_sync_prepare(&sDev, &sFile, &req, &s), -EFAULT);
    pd_msm_sync_release(&s);
    CHECK_EQ(fake_syncobjs[1]->refcount, 1);
    fake_copy_fail = -1;
    req.nr_out_syncobjs = PD_MSM_MAX_SYNCOBJS + 1;
    CHECK_EQ(pd_msm_sync_prepare(&sDev, &sFile, &req, &s), -EINVAL);
    pd_msm_sync_release(&s);
    check_nothing_left();
}

TEST_MAIN("syncobj",
    T(fences_retire_in_ring_order),
    T(fences_retire_across_seqno_wrap),
    T(stopped_gpu_signals_pending_fences_with_error),
    T(fence_reads_the_gpu_before_the_interrupt),
    T(unarmed_fence_is_freed),
    T(out_syncobj_gets_the_submits_fence),
    T(out_syncobj_replaces_its_old_fence),
    T(out_syncobj_errors_fail_before_the_submit),
    T(in_syncobj_is_waited_on_then_reset),
    T(interrupted_in_wait_fails_the_submit),
    T(in_syncobj_errors),
    T(syncobj_both_in_and_out_ends_with_the_new_fence),
    T(syncobj_stride),
    T(syncobj_arrays_need_their_flags),
    T(syncobj_array_faults_and_limits),
)
