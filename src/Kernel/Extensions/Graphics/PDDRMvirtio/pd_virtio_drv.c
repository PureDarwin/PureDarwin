// pd_virtio_drv.c - the virtgpu drm uapi over IOVirtIOGPU: contexts, resources, blobs, submits and fences
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/pci.h>
#include <linux/workqueue.h>
#include <linux/delay.h>
#include <linux/file.h>
#include <linux/fs.h>
#include <linux/dma-fence.h>
#include <linux/dma-fence-chain.h>
#include <linux/sync_file.h>

#include <drm/drm_drv.h>
#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_prime.h>
#include <drm/drm_syncobj.h>
#include <drm/drm_vma_manager.h>
#include <drm/virtgpu_drm.h>

#include "pd_fbsd_os.h"
#include "../../../fbsdkpi/pd_dri_cdev.h"
#include "pd_vgpu_bridge.h"

extern int (*pd_drm_mmap_pages)(struct linux_file *filp, off_t offset, size_t size, int prot,
    uint64_t *pages, unsigned int *wimg, void (**release)(void *), void **release_arg);

// feature bits of the virtio-gpu spec
#define F_VIRGL		(1u << 0)
#define F_BLOB		(1u << 3)
#define F_CONTEXT_INIT	(1u << 4)

#define MAX_CMD_BYTES	(8u << 20)
#define MAX_BO_HANDLES	4096

#include "pd_virtio.h"

static DEFINE_SPINLOCK(bo_fence_lock);

// fences

static const char *
fence_driver_name(struct dma_fence *f)
{
	return "virtio_gpu";
}

static const char *
fence_timeline_name(struct dma_fence *f)
{
	return "ring";
}

static bool
fence_signaled(struct dma_fence *f)
{
	struct pd_vgpu_fence *vf = container_of(f, struct pd_vgpu_fence, base);

	return pd_vgpu_fence_done(vf->vg->hw, vf->id) != 0;
}

static const struct dma_fence_ops pd_vgpu_fence_ops = {
	.get_driver_name = fence_driver_name,
	.get_timeline_name = fence_timeline_name,
	.signaled = fence_signaled,
};

static struct pd_vgpu_fence *
fence_new(struct pd_vgpu *vg, u32 ring)
{
	struct pd_vgpu_fence *vf = kzalloc(sizeof(*vf), GFP_KERNEL);

	if (vf == NULL)
		return (NULL);
	vf->vg = vg;
	vf->id = pd_vgpu_fence_id(vg->hw);
	dma_fence_init(&vf->base, &pd_vgpu_fence_ops, &vg->fence_lock, vg->fence_context + ring, vf->id);
	return (vf);
}

// after the submit queued it: the poller signals it and drops this reference
static void
fence_queue(struct pd_vgpu *vg, struct pd_vgpu_fence *vf)
{
	unsigned long flags;

	dma_fence_get(&vf->base);
	spin_lock_irqsave(&vg->fence_lock, flags);
	list_add_tail(&vf->link, &vg->pending);
	spin_unlock_irqrestore(&vg->fence_lock, flags);
}

static void
fence_reap(struct pd_vgpu *vg)
{
	struct pd_vgpu_fence *vf, *n;
	LIST_HEAD(done);
	unsigned long flags;

	spin_lock_irqsave(&vg->fence_lock, flags);
	list_for_each_entry_safe(vf, n, &vg->pending, link) {
		if (pd_vgpu_fence_done(vg->hw, vf->id)) {
			dma_fence_signal_locked(&vf->base);
			list_move_tail(&vf->link, &done);
		}
	}
	spin_unlock_irqrestore(&vg->fence_lock, flags);
	list_for_each_entry_safe(vf, n, &done, link) {
		list_del(&vf->link);
		dma_fence_put(&vf->base);
	}
}

// wakes on every completion the device sees, on a worker of its own for the driver's life
static void
fence_poller(struct work_struct *work)
{
	struct pd_vgpu *vg = container_of(work, struct pd_vgpu, poll_work);
	u64 gen = 0;

	while (!READ_ONCE(vg->stopping)) {
		gen = pd_vgpu_wait_progress(vg->hw, gen, 100000);
		fence_reap(vg);
	}
}

static void
bo_set_fence(struct pd_vgpu_bo *bo, struct dma_fence *f)
{
	struct dma_fence *old;

	dma_fence_get(f);
	spin_lock(&bo_fence_lock);
	old = bo->fence;
	bo->fence = f;
	spin_unlock(&bo_fence_lock);
	if (old != NULL)
		dma_fence_put(old);
}

static struct dma_fence *
bo_get_fence(struct pd_vgpu_bo *bo)
{
	struct dma_fence *f;

	spin_lock(&bo_fence_lock);
	f = bo->fence != NULL ? dma_fence_get(bo->fence) : NULL;
	spin_unlock(&bo_fence_lock);
	return (f);
}

// contexts

struct res_list {
	u32	*ids;
	u32	n, max;
};

static int
ctx_collect_one(int id, void *ptr, void *data)
{
	struct res_list *l = data;

	if (l->n < l->max)
		l->ids[l->n++] = to_bo((struct drm_gem_object *)ptr)->res;
	return (0);
}

static int
ctx_create_locked(struct pd_vgpu *vg, struct drm_file *file, u32 capset)
{
	struct pd_vgpu_file *vf = file->driver_priv;
	struct res_list l = { NULL, 0, 0 };
	char name[32];

	snprintf(name, sizeof(name), "drm-%d", current != NULL ? current->pid : 0);
	vf->ctx = pd_vgpu_ctx_create(vg->hw, capset, name);
	if (vf->ctx == 0)
		return (-EIO);
	vf->capset = capset;
	// handles opened before there was a context, attached outside the table lock
	l.max = MAX_BO_HANDLES;
	l.ids = kvmalloc_array(l.max, sizeof(*l.ids), GFP_KERNEL);
	if (l.ids == NULL)
		return (0);
	spin_lock(&file->table_lock);
	idr_for_each(&file->object_idr, ctx_collect_one, &l);
	spin_unlock(&file->table_lock);
	for (u32 i = 0; i < l.n; i++)
		pd_vgpu_ctx_attach(vg->hw, vf->ctx, l.ids[i]);
	kvfree(l.ids);
	return (0);
}

// virgl never asks for a context: the first use makes a plain one
static int
ctx_get(struct pd_vgpu *vg, struct drm_file *file, u32 *ctx)
{
	struct pd_vgpu_file *vf = file->driver_priv;
	int error = 0;

	mutex_lock(&vf->lock);
	if (vf->ctx == 0)
		error = ctx_create_locked(vg, file, 0);
	*ctx = vf->ctx;
	mutex_unlock(&vf->lock);
	return (error);
}

// buffer objects

static void
bo_free(struct drm_gem_object *obj)
{
	struct pd_vgpu_bo *bo = to_bo(obj);
	struct pd_vgpu *vg = to_vg(obj->dev);

	if (bo->fence != NULL) {
		dma_fence_wait(bo->fence, false);
		dma_fence_put(bo->fence);
	}
	if (bo->blob)
		pd_vgpu_blob_release(vg->hw, bo->res);
	else if (bo->res != 0)
		pd_vgpu_res_unref(vg->hw, bo->res);
	// after the unref, the host has let go of the pages
	pd_vgpu_mem_free(bo->mem);
	drm_gem_free_mmap_offset(obj);
	drm_gem_object_release(obj);
	kfree(bo);
}

// another file's handle on the resource: its context sees it too
static int
bo_open(struct drm_gem_object *obj, struct drm_file *file)
{
	struct pd_vgpu_bo *bo = to_bo(obj);
	struct pd_vgpu_file *vf = file->driver_priv;

	if (file != bo->owner && vf->ctx != 0)
		pd_vgpu_ctx_attach(to_vg(obj->dev)->hw, vf->ctx, bo->res);
	return (0);
}

static void
bo_close(struct drm_gem_object *obj, struct drm_file *file)
{
	struct pd_vgpu_bo *bo = to_bo(obj);
	struct pd_vgpu_file *vf = file->driver_priv;

	if (vf->ctx != 0)
		pd_vgpu_ctx_detach(to_vg(obj->dev)->hw, vf->ctx, bo->res);
	if (bo->owner == file)
		bo->owner = NULL;
}

static const struct drm_gem_object_funcs pd_vgpu_bo_funcs = {
	.free = bo_free,
	.open = bo_open,
	.close = bo_close,
};

struct pd_vgpu_bo *
pd_vgpu_bo_new(struct drm_device *drm, struct drm_file *file, size_t size)
{
	struct pd_vgpu_bo *bo = kzalloc(sizeof(*bo), GFP_KERNEL);

	if (bo == NULL)
		return (NULL);
	bo->owner = file;
	bo->base.funcs = &pd_vgpu_bo_funcs;
	drm_gem_private_object_init(drm, &bo->base, round_up(size, PAGE_SIZE));
	if (drm_gem_create_mmap_offset(&bo->base) != 0) {
		drm_gem_object_put(&bo->base);
		return (NULL);
	}
	return (bo);
}

static int
getparam(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_getparam *p = data;
	struct pd_vgpu_info *info = &to_vg(drm)->info;
	int v;

	switch (p->param) {
	case VIRTGPU_PARAM_3D_FEATURES:		v = (info->features & (F_VIRGL | F_CONTEXT_INIT)) != 0; break;
	case VIRTGPU_PARAM_CAPSET_QUERY_FIX:	v = 1; break;
	case VIRTGPU_PARAM_RESOURCE_BLOB:	v = (info->features & F_BLOB) != 0; break;
	case VIRTGPU_PARAM_HOST_VISIBLE:	v = info->hostmem_size != 0; break;
	case VIRTGPU_PARAM_CROSS_DEVICE:	v = 0; break;
	case VIRTGPU_PARAM_CONTEXT_INIT:	v = (info->features & F_CONTEXT_INIT) != 0; break;
	case VIRTGPU_PARAM_SUPPORTED_CAPSET_IDs: v = info->capset_mask; break;
	case VIRTGPU_PARAM_EXPLICIT_DEBUG_NAME:	v = 0; break;
	default:
		return (-EINVAL);
	}
	// value is where the int goes
	if (copy_to_user(u64_to_user_ptr(p->value), &v, sizeof(v)) != 0)
		return (-EFAULT);
	return (0);
}

static int
get_caps(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_get_caps *c = data;
	u32 size = c->size;
	void *buf;
	int error = 0;

	if (size == 0 || size > 65536)
		return (-EINVAL);
	buf = kzalloc(size, GFP_KERNEL);
	if (buf == NULL)
		return (-ENOMEM);
	if (pd_vgpu_get_caps(to_vg(drm)->hw, c->cap_set_id, c->cap_set_ver, buf, &size) != 0)
		error = -EINVAL;
	else if (copy_to_user(u64_to_user_ptr(c->addr), buf, c->size) != 0)
		error = -EFAULT;
	kfree(buf);
	return (error);
}

static int
context_init(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_context_init *ci = data;
	struct pd_vgpu_file *vf = file->driver_priv;
	struct drm_virtgpu_context_set_param *p;
	u32 capset = 0, rings = 0;
	int error = 0;

	if (ci->num_params == 0 || ci->num_params > 16)
		return (-EINVAL);
	p = kcalloc(ci->num_params, sizeof(*p), GFP_KERNEL);
	if (p == NULL)
		return (-ENOMEM);
	if (copy_from_user(p, u64_to_user_ptr(ci->ctx_set_params), ci->num_params * sizeof(*p)) != 0) {
		kfree(p);
		return (-EFAULT);
	}
	for (u32 i = 0; i < ci->num_params && error == 0; i++) {
		switch (p[i].param) {
		case VIRTGPU_CONTEXT_PARAM_CAPSET_ID:
			if (p[i].value >= 32 || (to_vg(drm)->info.capset_mask & (1u << p[i].value)) == 0)
				error = -EINVAL;
			capset = p[i].value;
			break;
		case VIRTGPU_CONTEXT_PARAM_NUM_RINGS:
			if (p[i].value > MAX_RINGS)
				error = -EINVAL;
			rings = p[i].value;
			break;
		case VIRTGPU_CONTEXT_PARAM_POLL_RINGS_MASK:
		case VIRTGPU_CONTEXT_PARAM_DEBUG_NAME:
			// no ring events yet, and the name only shows in host logs
			break;
		default:
			error = -EINVAL;
		}
	}
	kfree(p);
	if (error != 0)
		return (error);
	mutex_lock(&vf->lock);
	if (vf->ctx != 0)
		error = -EEXIST;
	else {
		error = ctx_create_locked(to_vg(drm), file, capset);
		vf->num_rings = rings;
	}
	mutex_unlock(&vf->lock);
	return (error);
}

static int
resource_create(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_resource_create *rc = data;
	struct pd_vgpu *vg = to_vg(drm);
	struct pd_vgpu_bo *bo;
	u32 fields[10] = { rc->target, rc->format, rc->bind, rc->width, rc->height, rc->depth,
	    rc->array_size, rc->last_level, rc->nr_samples, rc->flags };
	size_t size = rc->size != 0 ? rc->size : PAGE_SIZE;
	u32 ctx;
	int error;

	if ((error = ctx_get(vg, file, &ctx)) != 0)
		return (error);
	bo = pd_vgpu_bo_new(drm, file, size);
	if (bo == NULL)
		return (-ENOMEM);
	bo->alloc = pd_vgpu_mem_alloc(bo->base.size, &bo->mem);
	if (bo->alloc == NULL) {
		drm_gem_object_put(&bo->base);
		return (-ENOMEM);
	}
	bo->res = pd_vgpu_res_id(vg->hw);
	if (pd_vgpu_res_create_3d(vg->hw, bo->res, fields) != 0) {
		bo->res = 0;
		drm_gem_object_put(&bo->base);
		return (-EINVAL);
	}
	if (pd_vgpu_res_attach_backing(vg->hw, bo->res, bo->mem, bo->base.size) != 0 ||
	    pd_vgpu_ctx_attach(vg->hw, ctx, bo->res) != 0) {
		drm_gem_object_put(&bo->base);
		return (-EIO);
	}
	error = drm_gem_handle_create(file, &bo->base, &rc->bo_handle);
	if (error == 0)
		rc->res_handle = bo->res;
	drm_gem_object_put(&bo->base);
	return (error);
}

static int
resource_create_blob(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_resource_create_blob *rc = data;
	struct pd_vgpu *vg = to_vg(drm);
	struct pd_vgpu_bo *bo;
	u32 ctx;
	int error;

	// guest memory blobs need a scatter list attach, only host3d is offered yet
	if (rc->blob_mem != VIRTGPU_BLOB_MEM_HOST3D || rc->size == 0 || rc->pad != 0)
		return (-EINVAL);
	if ((rc->blob_flags & ~(VIRTGPU_BLOB_FLAG_USE_MAPPABLE | VIRTGPU_BLOB_FLAG_USE_SHAREABLE)) != 0)
		return (-EINVAL);
	if ((error = ctx_get(vg, file, &ctx)) != 0)
		return (error);
	// the command that makes the host object the blob_id names
	if (rc->cmd_size != 0) {
		void *cmd;

		if (rc->cmd_size > MAX_CMD_BYTES)
			return (-EINVAL);
		cmd = kvmalloc(rc->cmd_size, GFP_KERNEL);
		if (cmd == NULL)
			return (-ENOMEM);
		if (copy_from_user(cmd, u64_to_user_ptr(rc->cmd), rc->cmd_size) != 0)
			error = -EFAULT;
		else if (pd_vgpu_submit(vg->hw, ctx, 0, 0, cmd, rc->cmd_size, 0) != 0)
			error = -EIO;
		kvfree(cmd);
		if (error != 0)
			return (error);
	}
	bo = pd_vgpu_bo_new(drm, file, rc->size);
	if (bo == NULL)
		return (-ENOMEM);
	bo->res = pd_vgpu_res_id(vg->hw);
	if (pd_vgpu_blob_create(vg->hw, ctx, bo->res, rc->blob_mem, rc->blob_flags, rc->blob_id,
	    bo->base.size) != 0) {
		bo->res = 0;
		drm_gem_object_put(&bo->base);
		return (-EINVAL);
	}
	bo->blob = true;
	bo->blob_mem = rc->blob_mem;
	bo->blob_flags = rc->blob_flags;
	error = drm_gem_handle_create(file, &bo->base, &rc->bo_handle);
	if (error == 0)
		rc->res_handle = bo->res;
	drm_gem_object_put(&bo->base);
	return (error);
}

static int
resource_info(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_resource_info *ri = data;
	struct drm_gem_object *obj = drm_gem_object_lookup(file, ri->bo_handle);

	if (obj == NULL)
		return (-ENOENT);
	ri->res_handle = to_bo(obj)->res;
	ri->size = obj->size;
	ri->blob_mem = to_bo(obj)->blob_mem;
	drm_gem_object_put(obj);
	return (0);
}

static int
map(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_map *m = data;
	struct drm_gem_object *obj = drm_gem_object_lookup(file, m->handle);
	struct pd_vgpu_bo *bo;
	int error = 0;

	if (obj == NULL)
		return (-ENOENT);
	bo = to_bo(obj);
	if (bo->blob) {
		if ((bo->blob_flags & VIRTGPU_BLOB_FLAG_USE_MAPPABLE) == 0)
			error = -EINVAL;
		else if (!bo->mapped) {
			if (pd_vgpu_blob_map(to_vg(drm)->hw, bo->res, &bo->map_phys, &bo->map_cache) != 0)
				error = -ENOMEM;
			else
				bo->mapped = true;
		}
	}
	if (error == 0)
		m->offset = drm_vma_node_offset_addr(&obj->vma_node);
	drm_gem_object_put(obj);
	return (error);
}

static int
fence_fd_wait(int fd)
{
	struct dma_fence *f = sync_file_get_fence(fd);
	long ret;

	if (f == NULL)
		return (-EINVAL);
	ret = dma_fence_wait(f, true);
	dma_fence_put(f);
	return (ret < 0 ? (int)ret : 0);
}

static int
syncobj_waits(struct drm_file *file, struct drm_virtgpu_execbuffer *eb)
{
	struct drm_virtgpu_execbuffer_syncobj s;
	int error = 0;

	for (u32 i = 0; i < eb->num_in_syncobjs && error == 0; i++) {
		struct dma_fence *f = NULL;

		if (copy_from_user(&s, u64_to_user_ptr(eb->in_syncobjs + (u64)i * eb->syncobj_stride),
		    sizeof(s)) != 0)
			return (-EFAULT);
		error = drm_syncobj_find_fence(file, s.handle, s.point, 0, &f);
		if (error == 0 && f != NULL) {
			if (dma_fence_wait(f, true) < 0)
				error = -EINTR;
			dma_fence_put(f);
		}
		if (error == 0 && (s.flags & VIRTGPU_EXECBUF_SYNCOBJ_RESET) != 0) {
			struct drm_syncobj *so = drm_syncobj_find(file, s.handle);

			if (so != NULL) {
				drm_syncobj_replace_fence(so, NULL);
				drm_syncobj_put(so);
			}
		}
	}
	return (error);
}

static int
syncobj_signals(struct drm_file *file, struct drm_virtgpu_execbuffer *eb, struct dma_fence *f)
{
	struct drm_virtgpu_execbuffer_syncobj s;

	for (u32 i = 0; i < eb->num_out_syncobjs; i++) {
		struct drm_syncobj *so;

		if (copy_from_user(&s, u64_to_user_ptr(eb->out_syncobjs + (u64)i * eb->syncobj_stride),
		    sizeof(s)) != 0)
			return (-EFAULT);
		so = drm_syncobj_find(file, s.handle);
		if (so == NULL)
			return (-ENOENT);
		if (s.point != 0) {
			struct dma_fence_chain *chain = dma_fence_chain_alloc();

			if (chain == NULL) {
				drm_syncobj_put(so);
				return (-ENOMEM);
			}
			drm_syncobj_add_point(so, chain, f, s.point);
		} else
			drm_syncobj_replace_fence(so, f);
		drm_syncobj_put(so);
	}
	return (0);
}

static int
execbuffer(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_execbuffer *eb = data;
	struct pd_vgpu *vg = to_vg(drm);
	struct pd_vgpu_file *vfile = file->driver_priv;
	struct drm_gem_object **objs = NULL;
	struct pd_vgpu_fence *vf = NULL;
	struct sync_file *sf = NULL;
	u32 *handles = NULL, ctx, ring = 0;
	void *cmd = NULL;
	int error, out_fd = -1;

	if ((eb->flags & ~VIRTGPU_EXECBUF_FLAGS) != 0 || eb->size > MAX_CMD_BYTES ||
	    eb->num_bo_handles > MAX_BO_HANDLES)
		return (-EINVAL);
	if ((eb->num_in_syncobjs != 0 || eb->num_out_syncobjs != 0) &&
	    eb->syncobj_stride < sizeof(struct drm_virtgpu_execbuffer_syncobj))
		return (-EINVAL);
	if ((error = ctx_get(vg, file, &ctx)) != 0)
		return (error);
	if ((eb->flags & VIRTGPU_EXECBUF_RING_IDX) != 0) {
		if (eb->ring_idx >= vfile->num_rings)
			return (-EINVAL);
		ring = eb->ring_idx;
	}
	// waits ahead of the submit stand in for host side waits
	if ((eb->flags & VIRTGPU_EXECBUF_FENCE_FD_IN) != 0 && eb->fence_fd >= 0 &&
	    (error = fence_fd_wait(eb->fence_fd)) != 0)
		return (error);
	if ((error = syncobj_waits(file, eb)) != 0)
		return (error);

	if (eb->num_bo_handles != 0) {
		handles = kvmalloc_array(eb->num_bo_handles, sizeof(*handles), GFP_KERNEL);
		objs = kvzalloc(eb->num_bo_handles * sizeof(*objs), GFP_KERNEL);
		if (handles == NULL || objs == NULL) {
			error = -ENOMEM;
			goto out;
		}
		if (copy_from_user(handles, u64_to_user_ptr(eb->bo_handles),
		    eb->num_bo_handles * sizeof(*handles)) != 0) {
			error = -EFAULT;
			goto out;
		}
		for (u32 i = 0; i < eb->num_bo_handles; i++) {
			objs[i] = drm_gem_object_lookup(file, handles[i]);
			if (objs[i] == NULL) {
				error = -ENOENT;
				goto out;
			}
		}
	}
	if (eb->size != 0) {
		cmd = kvmalloc(eb->size, GFP_KERNEL);
		if (cmd == NULL) {
			error = -ENOMEM;
			goto out;
		}
		if (copy_from_user(cmd, u64_to_user_ptr(eb->command), eb->size) != 0) {
			error = -EFAULT;
			goto out;
		}
	}
	vf = fence_new(vg, ring);
	if (vf == NULL) {
		error = -ENOMEM;
		goto out;
	}
	if ((eb->flags & VIRTGPU_EXECBUF_FENCE_FD_OUT) != 0) {
		out_fd = get_unused_fd_flags(O_CLOEXEC);
		sf = out_fd >= 0 ? sync_file_create(&vf->base) : NULL;
		if (sf == NULL) {
			error = out_fd < 0 ? out_fd : -ENOMEM;
			goto out;
		}
	}
	if (pd_vgpu_submit(vg->hw, ctx, (eb->flags & VIRTGPU_EXECBUF_RING_IDX) != 0, ring, cmd,
	    eb->size, vf->id) != 0) {
		error = -EIO;
		goto out;
	}
	fence_queue(vg, vf);
	for (u32 i = 0; i < eb->num_bo_handles; i++)
		bo_set_fence(to_bo(objs[i]), &vf->base);
	error = syncobj_signals(file, eb, &vf->base);
	if (sf != NULL) {
		fd_install(out_fd, sf->file);
		eb->fence_fd = out_fd;
		sf = NULL;
		out_fd = -1;
	}
out:
	if (sf != NULL)
		fput(sf->file);
	if (out_fd >= 0)
		put_unused_fd(out_fd);
	if (vf != NULL)
		dma_fence_put(&vf->base);
	for (u32 i = 0; objs != NULL && i < eb->num_bo_handles; i++) {
		if (objs[i] != NULL)
			drm_gem_object_put(objs[i]);
	}
	kvfree(cmd);
	kvfree(objs);
	kvfree(handles);
	return (error);
}

static int
transfer(struct drm_device *drm, struct drm_file *file, int to_host, u32 handle,
    const struct drm_virtgpu_3d_box *box, u32 level, u32 offset, u32 stride, u32 layer_stride)
{
	struct pd_vgpu *vg = to_vg(drm);
	struct drm_gem_object *obj;
	struct pd_vgpu_fence *vf;
	u32 b[6] = { box->x, box->y, box->z, box->w, box->h, box->d };
	u32 ctx;
	int error;

	if ((error = ctx_get(vg, file, &ctx)) != 0)
		return (error);
	obj = drm_gem_object_lookup(file, handle);
	if (obj == NULL)
		return (-ENOENT);
	vf = fence_new(vg, 0);
	if (vf == NULL)
		error = -ENOMEM;
	else if (pd_vgpu_transfer(vg->hw, to_host, ctx, to_bo(obj)->res, b, level, stride, layer_stride,
	    offset, vf->id) != 0)
		error = -EIO;
	else {
		fence_queue(vg, vf);
		bo_set_fence(to_bo(obj), &vf->base);
	}
	if (vf != NULL)
		dma_fence_put(&vf->base);
	drm_gem_object_put(obj);
	return (error);
}

static int
transfer_to_host(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_3d_transfer_to_host *t = data;

	return (transfer(drm, file, 1, t->bo_handle, &t->box, t->level, t->offset, t->stride,
	    t->layer_stride));
}

static int
transfer_from_host(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_3d_transfer_from_host *t = data;

	return (transfer(drm, file, 0, t->bo_handle, &t->box, t->level, t->offset, t->stride,
	    t->layer_stride));
}

static int
wait(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_virtgpu_3d_wait *w = data;
	struct drm_gem_object *obj = drm_gem_object_lookup(file, w->handle);
	struct dma_fence *f;
	int error = 0;

	if (obj == NULL)
		return (-ENOENT);
	f = bo_get_fence(to_bo(obj));
	if (f != NULL) {
		if ((w->flags & VIRTGPU_WAIT_NOWAIT) != 0)
			error = dma_fence_is_signaled(f) ? 0 : -EBUSY;
		else {
			long left = dma_fence_wait_timeout(f, true, 15 * HZ);

			error = left < 0 ? (int)left : left == 0 ? -EBUSY : 0;
		}
		dma_fence_put(f);
	}
	drm_gem_object_put(obj);
	return (error);
}

static const struct drm_ioctl_desc pd_vgpu_ioctls[] = {
	DRM_IOCTL_DEF_DRV(VIRTGPU_MAP, map, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_EXECBUFFER, execbuffer, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_GETPARAM, getparam, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_RESOURCE_CREATE, resource_create, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_RESOURCE_INFO, resource_info, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_TRANSFER_FROM_HOST, transfer_from_host, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_TRANSFER_TO_HOST, transfer_to_host, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_WAIT, wait, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_GET_CAPS, get_caps, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_RESOURCE_CREATE_BLOB, resource_create_blob, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(VIRTGPU_CONTEXT_INIT, context_init, DRM_RENDER_ALLOW),
};

static void
mmap_release(void *arg)
{
	drm_gem_object_put(arg);
}

// guest backing is ordinary coherent memory, a blob is the host window in the host's cache mode
static int
pd_vgpu_mmap_pages(struct linux_file *filp, off_t offset, size_t size, int prot,
    uint64_t *pages, unsigned int *wimg, void (**release)(void *), void **release_arg)
{
	struct drm_file *priv = filp->private_data;
	struct drm_device *dev = priv->minor->dev;
	struct drm_vma_offset_node *node;
	struct drm_gem_object *obj = NULL;
	struct pd_vgpu_bo *bo;
	unsigned long npages = size >> PAGE_SHIFT;
	u64 base;

	drm_vma_offset_lock_lookup(dev->vma_offset_manager);
	node = drm_vma_offset_exact_lookup_locked(dev->vma_offset_manager, offset >> PAGE_SHIFT, npages);
	if (node != NULL) {
		obj = container_of(node, struct drm_gem_object, vma_node);
		if (!kref_get_unless_zero(&obj->refcount))
			obj = NULL;
	}
	drm_vma_offset_unlock_lookup(dev->vma_offset_manager);
	if (obj == NULL)
		return (-EINVAL);
	bo = to_bo(obj);
	if (!drm_vma_node_is_allowed(node, priv) || size > obj->size || (bo->blob && !bo->mapped)) {
		drm_gem_object_put(obj);
		return (-EACCES);
	}
	// a blob's window is one range, guest backing is looked up page by page
	base = bo->blob ? bo->map_phys : 0;
	for (unsigned long i = 0; i < npages; i++)
		pages[i] = bo->blob ? (uint64_t)((base >> PAGE_SHIFT) + i) :
		    pd_vgpu_mem_page(bo->mem, (uint64_t)i << PAGE_SHIFT) >> PAGE_SHIFT;
	if (!bo->blob)
		*wimg = PD_DRI_WIMG_DEFAULT;
	else switch (bo->map_cache & PD_VGPU_MAP_CACHE_MASK) {
	case PD_VGPU_MAP_CACHE_CACHED:	*wimg = PD_DRI_WIMG_DEFAULT; break;
	case PD_VGPU_MAP_CACHE_WC:	*wimg = PD_DRI_WIMG_WCOMB; break;
	default:			*wimg = PD_DRI_WIMG_IO; break;
	}
	*release = mmap_release;
	*release_arg = obj;
	return (0);
}

static int
pd_vgpu_open(struct drm_device *drm, struct drm_file *file)
{
	struct pd_vgpu_file *vf = kzalloc(sizeof(*vf), GFP_KERNEL);

	if (vf == NULL)
		return (-ENOMEM);
	mutex_init(&vf->lock);
	file->driver_priv = vf;
	return (0);
}

static void
pd_vgpu_postclose(struct drm_device *drm, struct drm_file *file)
{
	struct pd_vgpu_file *vf = file->driver_priv;

	if (vf->ctx != 0)
		pd_vgpu_ctx_destroy(to_vg(drm)->hw, vf->ctx);
	mutex_destroy(&vf->lock);
	kfree(vf);
}

DEFINE_DRM_GEM_FOPS(pd_vgpu_fops);

static const struct drm_driver pd_vgpu_driver = {
	.driver_features = DRIVER_GEM | DRIVER_RENDER | DRIVER_SYNCOBJ | DRIVER_SYNCOBJ_TIMELINE |
	    DRIVER_MODESET | DRIVER_ATOMIC,
	.open = pd_vgpu_open,
	.postclose = pd_vgpu_postclose,
	.dumb_create = pd_vgpu_dumb_create,
	.ioctls = pd_vgpu_ioctls,
	.num_ioctls = ARRAY_SIZE(pd_vgpu_ioctls),
	.fops = &pd_vgpu_fops,
	// mesa's loader picks virgl and venus by this name
	.name = "virtio_gpu",
	.desc = "virtio GPU",
	.major = 0,
	.minor = 1,
	.patchlevel = 0,
};

static int
pd_vgpu_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct pd_vgpu *vg;
	int error;

	if (pd_vgpu_device() == NULL)
		return (-ENODEV);
	vg = devm_drm_dev_alloc(&pdev->dev, &pd_vgpu_driver, struct pd_vgpu, drm);
	if (IS_ERR(vg))
		return (PTR_ERR(vg));
	vg->hw = pd_vgpu_device();
	pd_vgpu_get_info(vg->hw, &vg->info);
	spin_lock_init(&vg->fence_lock);
	INIT_LIST_HEAD(&vg->pending);
	vg->fence_context = dma_fence_context_alloc(MAX_RINGS);
	pci_set_drvdata(pdev, vg);
	vg->wq = alloc_ordered_workqueue("virtio_gpu", 0);
	if (vg->wq == NULL)
		return (-ENOMEM);
	INIT_WORK(&vg->poll_work, fence_poller);
	queue_work(vg->wq, &vg->poll_work);
	pd_drm_mmap_pages = pd_vgpu_mmap_pages;
	if ((error = pd_vgpu_kms_init(vg)) != 0) {
		dev_err(&pdev->dev, "kms init: %d\n", error);
		return (error);
	}
	if ((error = drm_dev_register(&vg->drm, 0)) != 0) {
		dev_err(&pdev->dev, "drm_dev_register: %d\n", error);
		return (error);
	}
	dev_info(&pdev->dev, "virtio_gpu drm: features 0x%x capsets 0x%x virgl %d venus %d hostmem %llu MB\n",
	    vg->info.features, vg->info.capset_mask, vg->info.virgl, vg->info.venus,
	    (unsigned long long)(vg->info.hostmem_size >> 20));
	return (0);
}

static void
pd_vgpu_remove(struct pci_dev *pdev)
{
	struct pd_vgpu *vg = pci_get_drvdata(pdev);

	drm_dev_unregister(&vg->drm);
	WRITE_ONCE(vg->stopping, true);
	destroy_workqueue(vg->wq);
}

static const struct pci_device_id pd_vgpu_ids[] = {
	{ PCI_DEVICE(0x1af4, 0x1050) },
	{ }
};

static struct pci_driver pd_vgpu_pci_driver = {
	.name = "virtio_gpu",
	.id_table = pd_vgpu_ids,
	.probe = pd_vgpu_probe,
	.remove = pd_vgpu_remove,
};

static int __init
pd_vgpu_init(void)
{
	return (pci_register_driver(&pd_vgpu_pci_driver));
}

static void __exit
pd_vgpu_exit(void)
{
	pci_unregister_driver(&pd_vgpu_pci_driver);
}

module_init(pd_vgpu_init);
module_exit(pd_vgpu_exit);
