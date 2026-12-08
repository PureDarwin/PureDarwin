// fake_sync.c - the dma-fence core and binary drm syncobjs as test_syncobj needs them: refcounted,
// signalled under the fence's lock, a syncobj table per test standing in for the drm file's
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#include "fake_sync.h"

int fake_copy_fail = -1;
long fake_fences;               // dma_fences initialised and not yet released
long fake_syncobj_finds;        // drm_syncobj_find and _find_fence calls
long (*fake_fence_wait_hook)(struct dma_fence *f);
struct drm_syncobj *fake_syncobjs[FAKE_SYNCOBJS];

static u64 next_context = 1;

void
fake_spin_lock(spinlock_t *l)
{
    if (l->held) {
        fprintf(stdout, "  spinlock taken twice\n");
        abort();
    }
    l->held = 1;
}

void
fake_spin_unlock(spinlock_t *l)
{
    if (!l->held) {
        fprintf(stdout, "  spinlock released while not held\n");
        abort();
    }
    l->held = 0;
}

u64
dma_fence_context_alloc(unsigned num)
{
    u64 c = next_context;

    next_context += num;
    return (c);
}

void
dma_fence_init(struct dma_fence *f, const struct dma_fence_ops *ops, spinlock_t *lock, u64 context, u64 seqno)
{
    f->ops = ops;
    f->lock = lock;
    f->context = context;
    f->seqno = seqno;
    f->refcount = 1;
    f->error = 0;
    f->signaled = false;
    fake_fences++;
}

struct dma_fence *
dma_fence_get(struct dma_fence *f)
{
    if (f != NULL)
        f->refcount++;
    return (f);
}

void
dma_fence_put(struct dma_fence *f)
{
    if (f == NULL || --f->refcount > 0)
        return;
    if (f->refcount < 0) {
        fprintf(stdout, "  dma_fence put once too often\n");
        abort();
    }
    fake_fences--;
    if (f->ops->release != NULL)
        f->ops->release(f);
    else
        kfree(f);
}

// as the core has it: only before the fence signals, and only an error
void
dma_fence_set_error(struct dma_fence *f, int error)
{
    if (f->signaled || error >= 0) {
        fprintf(stdout, "  dma_fence_set_error(%d) on a %s fence\n", error,
            f->signaled ? "signalled" : "pending");
        abort();
    }
    f->error = error;
}

int
dma_fence_signal_locked(struct dma_fence *f)
{
    if (!f->lock->held) {
        fprintf(stdout, "  dma_fence_signal_locked without the fence's lock\n");
        abort();
    }
    if (f->signaled)
        return (-EINVAL);
    f->signaled = true;
    return (0);
}

bool
dma_fence_is_signaled(struct dma_fence *f)
{
    if (f->signaled)
        return (true);
    if (f->ops->signaled != NULL && f->ops->signaled(f)) {
        fake_spin_lock(f->lock);
        dma_fence_signal_locked(f);
        fake_spin_unlock(f->lock);
        return (true);
    }
    return (false);
}

// one thread: a wait on a pending fence asks the test's hook, which plays the gpu (or a signal)
long
dma_fence_wait(struct dma_fence *f, bool intr)
{
    long r;

    if (dma_fence_is_signaled(f))
        return (0);
    if (fake_fence_wait_hook == NULL || (r = fake_fence_wait_hook(f)) < 0)
        return (fake_fence_wait_hook == NULL ? -ETIMEDOUT : r);
    return (dma_fence_is_signaled(f) ? 0 : -ETIMEDOUT);
}

// MARK: - syncobjs

struct drm_syncobj *
fake_syncobj_new(u32 handle, struct dma_fence *f)
{
    struct drm_syncobj *so = kzalloc(sizeof(*so), 0);

    so->refcount = 1;
    so->fence = dma_fence_get(f);
    fake_syncobjs[handle] = so;
    return (so);
}

void
fake_syncobjs_free(void)
{
    for (int i = 0; i < FAKE_SYNCOBJS; i++) {
        if (fake_syncobjs[i] != NULL)
            drm_syncobj_put(fake_syncobjs[i]);
        fake_syncobjs[i] = NULL;
    }
}

struct drm_syncobj *
drm_syncobj_find(struct drm_file *file, u32 handle)
{
    fake_syncobj_finds++;
    if (handle >= FAKE_SYNCOBJS || fake_syncobjs[handle] == NULL)
        return (NULL);
    fake_syncobjs[handle]->refcount++;
    return (fake_syncobjs[handle]);
}

void
drm_syncobj_put(struct drm_syncobj *so)
{
    if (--so->refcount > 0)
        return;
    dma_fence_put(so->fence);
    kfree(so);
}

void
drm_syncobj_replace_fence(struct drm_syncobj *so, struct dma_fence *f)
{
    struct dma_fence *old = so->fence;

    so->fence = dma_fence_get(f);
    dma_fence_put(old);
}

// the core's answer for a binary syncobj: ENOENT for no handle, EINVAL for no fence in it
int
drm_syncobj_find_fence(struct drm_file *file, u32 handle, u64 point, u64 flags, struct dma_fence **f)
{
    struct drm_syncobj *so = drm_syncobj_find(file, handle);
    int error = 0;

    if (so == NULL)
        return (-ENOENT);
    *f = dma_fence_get(so->fence);
    if (*f == NULL)
        error = -EINVAL;
    drm_syncobj_put(so);
    return (error);
}
