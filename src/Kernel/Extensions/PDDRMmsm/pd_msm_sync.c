// pd_msm_sync.c - one dma_fence per submit and the binary syncobjs of the submit ioctl
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/dma-fence.h>
#include <linux/uaccess.h>

#include <drm/drm_file.h>
#include <drm/drm_syncobj.h>
#include <drm/msm_drm.h>

#include "pd_fbsd_os.h"
#include "pd_msm.h"

// a submit's fence: seqno is the ring's, so the fences of the one context are in ring order
struct pd_msm_fence {
	struct dma_fence	base;		// first: the dma-fence core frees the container through it
	struct pd_msm_dev	*mdev;
	struct list_head	link;		// on gpu.fences while armed and not signalled
	bool			armed;		// dma_fence_init ran, so the fence is refcounted
};

#define to_pd_msm_fence(f)	container_of((f), struct pd_msm_fence, base)

static const char *
fence_driver_name(struct dma_fence *f)
{
	return ("msm");
}

static const char *
fence_timeline_name(struct dma_fence *f)
{
	return ("ring0");
}

// the gpu's fence word, for anyone who asks before the interrupt has retired it
static bool
fence_signaled(struct dma_fence *f)
{
	struct pd_msm_fence *mf = to_pd_msm_fence(f);

	return ((s32)(pd_msm_gpu_completed(mf->mdev) - (u32)f->seqno) >= 0);
}

static void
fence_release(struct dma_fence *f)
{
	kfree(to_pd_msm_fence(f));
}

static const struct dma_fence_ops pd_msm_fence_ops = {
	.get_driver_name = fence_driver_name,
	.get_timeline_name = fence_timeline_name,
	.signaled = fence_signaled,
	.release = fence_release,
};

// probe time: one fence context for the one ring
void
pd_msm_fence_init(struct pd_msm_dev *mdev)
{
	struct pd_msm_gpu *g = &mdev->gpu;

	spin_lock_init(&g->fence_lock);
	INIT_LIST_HEAD(&g->fences);
	g->fence_context = dma_fence_context_alloc(1);
}

// before the submit takes gpu.lock: the fence is not a dma_fence until it is armed
struct dma_fence *
pd_msm_fence_new(struct pd_msm_dev *mdev)
{
	struct pd_msm_fence *mf = kzalloc(sizeof(*mf), GFP_KERNEL);

	if (mf == NULL)
		return (NULL);
	mf->mdev = mdev;
	INIT_LIST_HEAD(&mf->link);
	return (&mf->base);
}

// gpu.lock held, the submit is on the ring as seqno: the list keeps its own reference until retired
void
pd_msm_fence_arm(struct pd_msm_dev *mdev, struct dma_fence *f, u32 seqno)
{
	struct pd_msm_gpu *g = &mdev->gpu;
	struct pd_msm_fence *mf = to_pd_msm_fence(f);
	unsigned long flags;

	dma_fence_init(f, &pd_msm_fence_ops, &g->fence_lock, g->fence_context, seqno);
	mf->armed = true;
	dma_fence_get(f);
	spin_lock_irqsave(&g->fence_lock, flags);
	list_add_tail(&mf->link, &g->fences);
	spin_unlock_irqrestore(&g->fence_lock, flags);
}

// a fence that never reached the ring, or the submit's own reference to one that did
void
pd_msm_fence_put(struct dma_fence *f)
{
	if (f == NULL)
		return;
	if (to_pd_msm_fence(f)->armed)
		dma_fence_put(f);
	else
		kfree(to_pd_msm_fence(f));
}

// signals every armed fence the gpu has passed, in ring order. Once the gpu is stopped
// (fence_error) the ones it has not passed signal too, with that error, so nothing waits forever.
// From the fence interrupt, after each submit, after a wait and on shutdown. any thread
void
pd_msm_fence_retire(struct pd_msm_dev *mdev)
{
	struct pd_msm_gpu *g = &mdev->gpu;
	struct pd_msm_fence *mf, *n;
	LIST_HEAD(done);
	unsigned long flags;
	int state, error;
	u32 completed;

	state = pdos_wait_lock();
	error = g->fence_error;
	pdos_wait_unlock(state);
	completed = pd_msm_gpu_completed(mdev);

	spin_lock_irqsave(&g->fence_lock, flags);
	list_for_each_entry_safe(mf, n, &g->fences, link) {
		if ((s32)(completed - (u32)mf->base.seqno) < 0) {
			if (error == 0)
				break;
			dma_fence_set_error(&mf->base, error);
		}
		dma_fence_signal_locked(&mf->base);
		list_move_tail(&mf->link, &done);
	}
	spin_unlock_irqrestore(&g->fence_lock, flags);

	list_for_each_entry_safe(mf, n, &done, link) {
		list_del_init(&mf->link);
		dma_fence_put(&mf->base);
	}
}

// MARK: - the submit's syncobjs

static int
syncobj_read(const struct drm_msm_gem_submit *req, u64 array, u32 i, struct drm_msm_syncobj *s)
{
	if (copy_from_user(s, u64_to_user_ptr(array + (u64)i * req->syncobj_stride), sizeof(*s)) != 0)
		return (-EFAULT);
	return (0);
}

// the in syncobjs are waited on here, on the cpu, before the submit reaches the ring: one ring
// runs in submission order, so nothing later can overtake. Those flagged MSM_SYNCOBJ_RESET are kept
// and reset by pd_msm_sync_commit, once the submit is on the ring
static int
sync_in(struct drm_file *file, const struct drm_msm_gem_submit *req, struct pd_msm_submit_sync *s)
{
	struct drm_msm_syncobj d;
	int error;

	s->reset = kvmalloc_array(req->nr_in_syncobjs, sizeof(*s->reset), GFP_KERNEL);
	if (s->reset == NULL)
		return (-ENOMEM);
	for (u32 i = 0; i < req->nr_in_syncobjs; i++) {
		struct dma_fence *f = NULL;
		long ret;

		if ((error = syncobj_read(req, req->in_syncobjs, i, &d)) != 0)
			return (error);
		// timeline syncobjs are not offered (no DRIVER_SYNCOBJ_TIMELINE)
		if ((d.flags & ~MSM_SYNCOBJ_FLAGS) != 0 || d.point != 0)
			return (-EINVAL);
		if ((error = drm_syncobj_find_fence(file, d.handle, 0, 0, &f)) != 0)
			return (error);
		ret = dma_fence_wait(f, true);
		dma_fence_put(f);
		if (ret < 0)
			return ((int)ret);
		if ((d.flags & MSM_SYNCOBJ_RESET) != 0) {
			struct drm_syncobj *so = drm_syncobj_find(file, d.handle);

			if (so == NULL)
				return (-EINVAL);
			s->reset[s->nreset++] = so;
		}
	}
	return (0);
}

// the out syncobjs are found before the submit, so a bad handle fails it before it runs
static int
sync_out(struct drm_file *file, const struct drm_msm_gem_submit *req, struct pd_msm_submit_sync *s)
{
	struct drm_msm_syncobj d;
	int error;

	s->out = kvmalloc_array(req->nr_out_syncobjs, sizeof(*s->out), GFP_KERNEL);
	if (s->out == NULL)
		return (-ENOMEM);
	for (u32 i = 0; i < req->nr_out_syncobjs; i++) {
		struct drm_syncobj *so;

		if ((error = syncobj_read(req, req->out_syncobjs, i, &d)) != 0)
			return (error);
		if (d.flags != 0 || d.point != 0)
			return (-EINVAL);
		if ((so = drm_syncobj_find(file, d.handle)) == NULL)
			return (-ENOENT);
		s->out[s->nout++] = so;
	}
	return (0);
}

// everything a submit needs before it takes gpu.lock: its fence, the in waits done, the outs found.
// pd_msm_sync_release undoes it on every path
int
pd_msm_sync_prepare(struct pd_msm_dev *mdev, struct drm_file *file, const struct drm_msm_gem_submit *req,
    struct pd_msm_submit_sync *s)
{
	bool in = (req->flags & MSM_SUBMIT_SYNCOBJ_IN) != 0, out = (req->flags & MSM_SUBMIT_SYNCOBJ_OUT) != 0;
	int error;

	memset(s, 0, sizeof(*s));
	if ((in && req->nr_in_syncobjs > PD_MSM_MAX_SYNCOBJS) || (out && req->nr_out_syncobjs > PD_MSM_MAX_SYNCOBJS))
		return (-EINVAL);
	if ((in || out) && req->syncobj_stride < sizeof(struct drm_msm_syncobj))
		return (-EINVAL);
	if ((s->fence = pd_msm_fence_new(mdev)) == NULL)
		return (-ENOMEM);
	if (out && req->nr_out_syncobjs != 0 && (error = sync_out(file, req, s)) != 0)
		return (error);
	if (in && req->nr_in_syncobjs != 0 && (error = sync_in(file, req, s)) != 0)
		return (error);
	return (0);
}

// the submit is on the ring and its fence armed: reset the in syncobjs asked for, then hand the
// fence to the outs (the same syncobj may be both)
void
pd_msm_sync_commit(struct pd_msm_submit_sync *s)
{
	for (u32 i = 0; i < s->nreset; i++)
		drm_syncobj_replace_fence(s->reset[i], NULL);
	for (u32 i = 0; i < s->nout; i++)
		drm_syncobj_replace_fence(s->out[i], s->fence);
}

void
pd_msm_sync_release(struct pd_msm_submit_sync *s)
{
	for (u32 i = 0; i < s->nreset; i++)
		drm_syncobj_put(s->reset[i]);
	for (u32 i = 0; i < s->nout; i++)
		drm_syncobj_put(s->out[i]);
	kvfree(s->reset);
	kvfree(s->out);
	pd_msm_fence_put(s->fence);
	memset(s, 0, sizeof(*s));
}
