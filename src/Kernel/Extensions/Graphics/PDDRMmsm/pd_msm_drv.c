// pd_msm_drv.c - the msm drm uapi (spec msm-uapi.md): device, buffers, submits and fences, the chips it drives
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/uaccess.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/of_device.h>

#include <drm/drm_drv.h>
#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_syncobj.h>
#include <drm/drm_vma_manager.h>
#include <drm/msm_drm.h>

#include "pd_fbsd_os.h"
#include "pd_msm.h"

// the chips, what each reports to userspace as the reference driver does and its generation
// (observations/msm-uapi-params.txt). adding one is an entry here and a compatible below
static const struct pd_msm_info a306_info = {
	.name = "adreno 306",
	.model = "Qualcomm Adreno 306",
	.gpu_id = 307,
	.chip_id = 0x03000600ull,
	.gmem_size = 0x20000,
	.gmem_base = 0x100000,
	.max_freq = 400000000,
	.core_clk = "gfx3d",
	// a3xx addresses are 32 bits, the kernel's own buffers sit at the top
	.va_start = 0x01000000ull,
	.va_end = 0xfff00000ull,
	.funcs = &pd_msm_a3xx_funcs,
};

// the a690 on sc8280xp (thinkpad x13s). observed no gpu id, mesa matches the chip id instead
static const struct pd_msm_info a690_info = {
    .name = "adreno 690",
    .model = "Qualcomm Adreno 690",
    .gpu_id = 0,
    .chip_id = 0xffff06090000ull,
    .gmem_size = 0x400000,
    .gmem_base = 0,
    .max_freq = 690000000,
    .core_clk = NULL,               // the gmu sets the gpu clock through hfi votes
    // Linux's layout [A690 spec 6.3, msm-uapi.md]: each file's buffers in its own TTBR0 table, from
    // VA_START to 2^48 (VA_SIZE 0xffff00000000), the kernel's in the TTBR1 half, bit 48 set
    // with UCHE_TRAP_BASE at its top as Linux reports it
    .va_start = 0x100000000ull,
    .va_end = 0x0001000000000000ull,
    .kva_start = 0x0001000000000000ull,
    .kva_end = 0x0001fffffffff000ull,
    .dma_max = ~0ull,
    .uche_trap_base = 0x0001fffffffff000ull,
    .highest_bank_bit = 16,
    .ubwc_swizzle = 6,
    .macrotile_mode = 1,
    .funcs = &pd_msm_a6xx_funcs,
};

// the adreno x1-85 on x1e80100 (yoga slim 7x), the values linux reports [x1e80100-a7xx spec 9]
static const struct pd_msm_info x1e80100_info = {
    .name = "adreno x1-85",
    .model = "Qualcomm Adreno X1-85",
    .gpu_id = 0,
    .chip_id = 0x0000000743050c01ull,
    .gmem_size = 0x300000,
    .gmem_base = 0,
    .max_freq = 1250000000,
    .core_clk = NULL,               // the gmu sets the gpu clock through hfi votes
    .va_start = 0x100000000ull,
    .va_end = 0x0001000000000000ull,
    .kva_start = 0x0001000000000000ull,
    .kva_end = 0x0001fffffffff000ull,
    // the smmu banks are set up for a 36-bit output address (TCR2 PASIZE)
    .dma_max = 0x0000000fffffffffull,
    .uche_trap_base = 0x0001fffffffff000ull,
    .highest_bank_bit = 17,
    .ubwc_swizzle = 6,
    .macrotile_mode = 1,
    .funcs = &pd_msm_a7xx_funcs,
};

// MSM_INFO_SET_METADATA's largest blob: turnip's image metadata is a few dozen bytes
#define PD_MSM_METADATA_MAX	(64 * 1024)

struct pd_msm_file {
	u32	next_queue;
	bool	has_vm;		// its own gpu address space (pd_msm_has_vms), else the shared one
	struct pd_msm_vm vm;
};

// bo's address for this file: in its own space, mapping it first if need be, or the shared one
static int
file_iova(struct pd_msm_dev *mdev, struct pd_msm_file *f, struct pd_msm_bo *bo, u64 *iova)
{
	int error;

	if (f->has_vm)
		return (pd_msm_vm_iova(mdev, &f->vm, bo, iova));
	if ((error = pd_msm_bo_iova(mdev, bo)) == 0)
		*iova = bo->iova;
	return (error);
}

// params only a6xx and later answer (msm-uapi.md, identity a690)
static int
get_param_a6xx(const struct pd_msm_info *info, struct drm_msm_param *p)
{
    if (info->uche_trap_base == 0)
        return -EINVAL;
    switch (p->param) {
    case MSM_PARAM_VA_START:                p->value = info->va_start; break;
    case MSM_PARAM_VA_SIZE:                 p->value = info->va_end - info->va_start; break;
    case MSM_PARAM_UCHE_TRAP_BASE:          p->value = info->uche_trap_base; break;
    case MSM_PARAM_HIGHEST_BANK_BIT:        p->value = info->highest_bank_bit; break;
    case MSM_PARAM_UBWC_SWIZZLE:            p->value = info->ubwc_swizzle; break;
    case MSM_PARAM_MACROTILE_MODE:          p->value = info->macrotile_mode; break;
    default:
            return -EINVAL;
    }
    return 0;
}

static int
get_param(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_param *p = data;
	const struct pd_msm_info *info = to_pd_msm(drm)->info;

	if (p->pipe != MSM_PIPE_3D0 || p->pad != 0)
		return (-EINVAL);
	switch (p->param) {
	case MSM_PARAM_GPU_ID:		p->value = info->gpu_id; break;
	case MSM_PARAM_GMEM_SIZE:	p->value = info->gmem_size; break;
	case MSM_PARAM_CHIP_ID:		p->value = info->chip_id; break;
	case MSM_PARAM_MAX_FREQ:	p->value = info->max_freq; break;
	case MSM_PARAM_GMEM_BASE:	p->value = info->gmem_base; break;
	case MSM_PARAM_PRIORITIES:	p->value = 1; break;
	case MSM_PARAM_PP_PGTABLE:	p->value = 0; break;
	case MSM_PARAM_FAULTS:		p->value = 0; break;
	case MSM_PARAM_SUSPENDS:	p->value = 0; break;
	default:
		return (get_param_a6xx(info, p));
	}
	return (0);
}

static int
set_param(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_param *p = data;

	if (p->pipe != MSM_PIPE_3D0)
		return (-EINVAL);
	// accepted and ignored: profiling and the task name only matter to debugging tools
	switch (p->param) {
	case MSM_PARAM_SYSPROF:
	case MSM_PARAM_COMM:
	case MSM_PARAM_CMDLINE:
		return (0);
	default:
		return (-EINVAL);
	}
}

static int
gem_new(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_gem_new *req = data;
	struct pd_msm_bo *bo;
	int error;

	if ((req->flags & ~MSM_BO_FLAGS) != 0)
		return (-EINVAL);
	bo = pd_msm_bo_new(drm, req->size, req->flags);
	if (IS_ERR(bo))
		return (PTR_ERR(bo));
	error = drm_gem_handle_create(file, &bo->base, &req->handle);
	drm_gem_object_put(&bo->base);
	return (error);
}

static int
gem_info(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_gem_info *req = data;
	struct drm_gem_object *obj;
	struct pd_msm_bo *bo;
	int error = 0;

	if (req->pad != 0)
		return (-EINVAL);
	obj = drm_gem_object_lookup(file, req->handle);
	if (obj == NULL)
		return (-ENOENT);
	bo = to_pd_msm_bo(obj);
	switch (req->info) {
	case MSM_INFO_GET_OFFSET:
		req->value = drm_vma_node_offset_addr(&obj->vma_node);
		break;
	case MSM_INFO_GET_IOVA:
		error = file_iova(to_pd_msm(drm), file->driver_priv, bo, &req->value);
		break;
	case MSM_INFO_SET_IOVA: {
		struct pd_msm_file *f = file->driver_priv;

		// files without a space of their own share one, where a chosen address could collide
		error = f->has_vm ? pd_msm_vm_set_iova(to_pd_msm(drm), &f->vm, bo, req->value) : -EINVAL;
		break;
	}
	case MSM_INFO_GET_FLAGS:
		req->value = bo->flags;
		break;
	case MSM_INFO_SET_NAME: {
		char name[sizeof(bo->name)] = { 0 };
		size_t n = min_t(size_t, req->len, sizeof(name) - 1);
		if (copy_from_user(name, u64_to_user_ptr(req->value), n) != 0)
			error = -EFAULT;
		else
			memcpy(bo->name, name, sizeof(name));
		break;
	}
	case MSM_INFO_GET_NAME: {
		size_t n = strlen(bo->name);
		if (req->value != 0 && req->len >= n &&
		    copy_to_user(u64_to_user_ptr(req->value), bo->name, n) != 0)
			error = -EFAULT;
		req->len = n;
		break;
	}
	case MSM_INFO_SET_METADATA: {
		// an opaque blob for whoever imports the bo (turnip: the image's layout), replaced whole
		struct pd_msm_dev *mdev = to_pd_msm(drm);
		void *blob = NULL;

		if (req->len > PD_MSM_METADATA_MAX) {
			error = -EINVAL;
			break;
		}
		if (req->len != 0 && (blob = kvmalloc(req->len, GFP_KERNEL)) == NULL) {
			error = -ENOMEM;
			break;
		}
		if (req->len != 0 && copy_from_user(blob, u64_to_user_ptr(req->value), req->len) != 0) {
			kvfree(blob);
			error = -EFAULT;
			break;
		}
		mutex_lock(&mdev->gpu.vm_lock);
		kvfree(bo->metadata);
		bo->metadata = blob;
		bo->metadata_len = req->len;
		mutex_unlock(&mdev->gpu.vm_lock);
		break;
	}
	case MSM_INFO_GET_METADATA: {
		// none set is an error, so an importer never reads a buffer nothing filled
		struct pd_msm_dev *mdev = to_pd_msm(drm);

		mutex_lock(&mdev->gpu.vm_lock);
		if (bo->metadata == NULL)
			error = -EINVAL;
		else if (req->value != 0 && req->len >= bo->metadata_len &&
		    copy_to_user(u64_to_user_ptr(req->value), bo->metadata, bo->metadata_len) != 0)
			error = -EFAULT;
		else if (req->value != 0 && req->len < bo->metadata_len)
			error = -EINVAL;
		if (bo->metadata != NULL)
			req->len = bo->metadata_len;
		mutex_unlock(&mdev->gpu.vm_lock);
		break;
	}
	default:
		error = -EINVAL;
	}
	drm_gem_object_put(obj);
	return (error);
}

// the absolute CLOCK_MONOTONIC deadline userspace passes, as a relative wait. Measured against
// Darwin's CLOCK_MONOTONIC, not the kernel's uptime: on the X13s the two are 26.6 s apart, and every
// finite deadline was already past
static s64
deadline_ns(const struct drm_msm_timespec *ts)
{
	s64 abs = ts->tv_sec * 1000000000ll + ts->tv_nsec;

	return (abs - pdos_user_monotonic_ns());
}

static int
gem_cpu_prep(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_gem_cpu_prep *req = data;
	struct drm_gem_object *obj;
	struct pd_msm_dev *mdev = to_pd_msm(drm);
	int error = 0;
	u32 fence;

	if ((req->op & ~(MSM_PREP_READ | MSM_PREP_WRITE | MSM_PREP_NOSYNC | MSM_PREP_BOOST)) != 0)
		return (-EINVAL);
	obj = drm_gem_object_lookup(file, req->handle);
	if (obj == NULL)
		return (-ENOENT);
    mutex_lock(&mdev->gpu.lock);
	fence = to_pd_msm_bo(obj)->last_fence;
    mutex_unlock(&mdev->gpu.lock);
	if (fence != 0 && (s32)(pd_msm_gpu_completed(mdev) - fence) < 0) {
		if ((req->op & MSM_PREP_NOSYNC) != 0)
			error = -EBUSY;
		else
			error = pd_msm_gpu_wait(mdev, fence, deadline_ns(&req->timeout));
	}
	drm_gem_object_put(obj);
	return (error);
}

static int
gem_cpu_fini(struct drm_device *drm, void *data, struct drm_file *file)
{
	// the cpu view is uncached, there is nothing to write back
	return (0);
}

#define MAX_SUBMIT_BOS	4096
// Mesa's msm backend sets no limit: freedreno's GL driver grows its command stream
// in chunks, one cmd each, and a frame of blur passes made 66 (64 refused them and
// the frame never drew). 1024 indirect buffers take 4096 of the 8192 ring dwords.
#define MAX_SUBMIT_CMDS	1024

static int
gem_submit(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_gem_submit *req = data;
	struct pd_msm_dev *mdev = to_pd_msm(drm);
	struct drm_msm_gem_submit_bo *ubos = NULL;
	struct drm_msm_gem_submit_cmd *ucmds = NULL;
	struct pd_msm_bo **bos = NULL;
	struct pd_msm_submit_sync sync = { 0 };
	u64 *ib_iova = NULL;	// off the stack: 12 KB at the limit
	u32 *ib_dwords = NULL;
	struct pd_msm_file *f = file->driver_priv;
	int nib = 0, error = 0;
	u64 iova;
	u32 seqno;

	if ((req->flags & MSM_PIPE_ID_MASK) != MSM_PIPE_3D0)
		return (-EINVAL);
	// binary syncobjs only: fence fds, timeline points and userspace seqnos are not offered yet
	if ((req->flags & ~(MSM_PIPE_ID_MASK | MSM_SUBMIT_NO_IMPLICIT | MSM_SUBMIT_SYNCOBJ_IN |
	    MSM_SUBMIT_SYNCOBJ_OUT)) != 0)
		return (-EINVAL);
	if (req->nr_bos > MAX_SUBMIT_BOS || req->nr_cmds > MAX_SUBMIT_CMDS)
		return (-EINVAL);

	ubos = kvmalloc_array(req->nr_bos, sizeof(*ubos), GFP_KERNEL);
	ucmds = kvmalloc_array(req->nr_cmds, sizeof(*ucmds), GFP_KERNEL);
	bos = kvzalloc(req->nr_bos * sizeof(*bos), GFP_KERNEL);
	ib_iova = kvmalloc_array(req->nr_cmds, sizeof(*ib_iova), GFP_KERNEL);
	ib_dwords = kvmalloc_array(req->nr_cmds, sizeof(*ib_dwords), GFP_KERNEL);
	if ((req->nr_bos != 0 && (ubos == NULL || bos == NULL)) ||
	    (req->nr_cmds != 0 && (ucmds == NULL || ib_iova == NULL || ib_dwords == NULL))) {
		error = -ENOMEM;
		goto out;
	}
	if (copy_from_user(ubos, u64_to_user_ptr(req->bos), req->nr_bos * sizeof(*ubos)) != 0 ||
	    copy_from_user(ucmds, u64_to_user_ptr(req->cmds), req->nr_cmds * sizeof(*ucmds)) != 0) {
		error = -EFAULT;
		goto out;
	}
	for (u32 i = 0; i < req->nr_bos; i++) {
		struct drm_gem_object *obj;

		if ((ubos[i].flags & ~MSM_SUBMIT_BO_FLAGS) != 0) {
			error = -EINVAL;
			goto out;
		}
		obj = drm_gem_object_lookup(file, ubos[i].handle);
		if (obj == NULL) {
			error = -ENOENT;
			goto out;
		}
		bos[i] = to_pd_msm_bo(obj);
		// every buffer the submit names has an address in the file's space, as Linux pins them
		if ((error = file_iova(mdev, file->driver_priv, bos[i], &iova)) != 0)
			goto out;
	}
	for (u32 i = 0; i < req->nr_cmds; i++) {
		struct drm_msm_gem_submit_cmd *c = &ucmds[i];
		struct pd_msm_bo *bo;

		// softpin: buffers are addressed by their iovas, never patched
		if (c->nr_relocs != 0 || c->submit_idx >= req->nr_bos || (c->size & 3) != 0) {
			error = -EINVAL;
			goto out;
		}
		bo = bos[c->submit_idx];
		if ((u64)c->submit_offset + c->size > bo->base.size ||
		    (error = file_iova(mdev, file->driver_priv, bo, &iova)) != 0) {
			error = error != 0 ? error : -EINVAL;
			goto out;
		}
		switch (c->type) {
		case MSM_SUBMIT_CMD_BUF:
			break;
		case MSM_SUBMIT_CMD_CTX_RESTORE_BUF:
			// another context may run while this submission waits
			break;
		case MSM_SUBMIT_CMD_IB_TARGET_BUF:
			continue;
		default:
			error = -EINVAL;
			goto out;
		}
		ib_iova[nib] = iova + c->submit_offset;
		ib_dwords[nib] = c->size / 4;
		nib++;
	}
	// after the submit itself checked out: the in syncobjs are waited on here
	if ((error = pd_msm_sync_prepare(mdev, file, req, &sync)) != 0)
		goto out;
	error = pd_msm_gpu_submit(mdev, f->has_vm ? &f->vm : NULL, ib_iova, ib_dwords, nib, bos, req->nr_bos,
	    sync.fence, &seqno);
	if (error == 0) {
		req->fence = seqno;
		pd_msm_sync_commit(&sync);
	}
out:
	pd_msm_sync_release(&sync);
	for (u32 i = 0; bos != NULL && i < req->nr_bos; i++) {
		if (bos[i] != NULL)
			drm_gem_object_put(&bos[i]->base);
	}
	kvfree(bos);
	kvfree(ib_dwords);
	kvfree(ib_iova);
	kvfree(ucmds);
	kvfree(ubos);
	return (error);
}

static int
wait_fence(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_wait_fence *req = data;

	// boost is only a frequency hint, there is one ring, so the queue id does not matter
	if ((req->flags & ~MSM_WAIT_FENCE_BOOST) != 0)
		return (-EINVAL);
	return (pd_msm_gpu_wait(to_pd_msm(drm), req->fence, deadline_ns(&req->timeout)));
}

static int
gem_madvise(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_gem_madvise *req = data;
	struct drm_gem_object *obj = drm_gem_object_lookup(file, req->handle);

	if (obj == NULL)
		return (-ENOENT);
	// buffers are never purged, so the contents are always still there
	req->retained = 1;
	drm_gem_object_put(obj);
	return (0);
}

static int
submitqueue_new(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_submitqueue *req = data;
	struct pd_msm_file *f = file->driver_priv;

	if (req->prio != 0)
		return (-EINVAL);
	// one ring: every queue runs on it in submission order
	req->id = ++f->next_queue;
	return (0);
}

static int
submitqueue_close(struct drm_device *drm, void *data, struct drm_file *file)
{
	return (0);
}

static int
submitqueue_query(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_msm_submitqueue_query *req = data;
	u32 faults = 0;

	if (req->param != MSM_SUBMITQUEUE_PARAM_FAULTS)
		return (-EINVAL);
	if (req->data != 0 && req->len >= sizeof(faults) &&
	    copy_to_user(u64_to_user_ptr(req->data), &faults, sizeof(faults)) != 0)
		return (-EFAULT);
	req->len = sizeof(faults);
	return (0);
}

#define PD_MSM_GUARD_IOCTL(fn)                                      \
static int                                                         \
fn##_guarded(struct drm_device *drm, void *data,                     \
    struct drm_file *file)                                         \
{                                                                  \
    struct pd_msm_dev *mdev = to_pd_msm(drm);                        \
    int error = pd_msm_op_enter(mdev);                              \
                                                                   \
    if (error != 0)                                                \
        return error;                                              \
                                                                   \
    error = fn(drm, data, file);                                    \
    pd_msm_op_leave(mdev);                                          \
    return error;                                                  \
}

PD_MSM_GUARD_IOCTL(get_param)
PD_MSM_GUARD_IOCTL(set_param)
PD_MSM_GUARD_IOCTL(gem_new)
PD_MSM_GUARD_IOCTL(gem_info)
PD_MSM_GUARD_IOCTL(gem_cpu_prep)
PD_MSM_GUARD_IOCTL(gem_cpu_fini)
PD_MSM_GUARD_IOCTL(gem_submit)
PD_MSM_GUARD_IOCTL(wait_fence)
PD_MSM_GUARD_IOCTL(gem_madvise)
PD_MSM_GUARD_IOCTL(submitqueue_new)
PD_MSM_GUARD_IOCTL(submitqueue_close)
PD_MSM_GUARD_IOCTL(submitqueue_query)

#undef PD_MSM_GUARD_IOCTL

static const struct drm_ioctl_desc pd_msm_ioctls[] = {
    DRM_IOCTL_DEF_DRV(MSM_GET_PARAM, get_param_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_SET_PARAM, set_param_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_GEM_NEW, gem_new_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_GEM_INFO, gem_info_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_GEM_CPU_PREP, gem_cpu_prep_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_GEM_CPU_FINI, gem_cpu_fini_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_GEM_SUBMIT, gem_submit_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_WAIT_FENCE, wait_fence_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_GEM_MADVISE, gem_madvise_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_SUBMITQUEUE_NEW, submitqueue_new_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_SUBMITQUEUE_CLOSE, submitqueue_close_guarded, DRM_RENDER_ALLOW),
    DRM_IOCTL_DEF_DRV(MSM_SUBMITQUEUE_QUERY, submitqueue_query_guarded, DRM_RENDER_ALLOW),
};

// the gpu starts on its first user, when /Library/Firmware is surely mounted
static int
pd_msm_open_impl(struct drm_device *drm, struct drm_file *file)
{
	int error = pd_msm_gpu_start(to_pd_msm(drm));

	if (error != 0)
		return (error);
	struct pd_msm_dev *mdev = to_pd_msm(drm);
	struct pd_msm_file *f = kzalloc(sizeof(*f), GFP_KERNEL);

	if (f == NULL)
		return (-ENOMEM);
	// each open is its own gpu address space, as on Linux [OBS v3]
	if (pd_msm_has_vms(mdev)) {
		if ((error = pd_msm_vm_init(mdev, &f->vm)) != 0) {
			kfree(f);
			return (error);
		}
		f->has_vm = true;
	}
	file->driver_priv = f;
	return (0);
}

static int
pd_msm_open(struct drm_device *drm, struct drm_file *file)
{
    struct pd_msm_dev *mdev = to_pd_msm(drm);
    int error = pd_msm_op_enter(mdev);
    
    if (error != 0)
        return error;
    
    error = pd_msm_open_impl(drm, file);
    pd_msm_op_leave(mdev);
    return error;
}

static void
pd_msm_postclose(struct drm_device *drm, struct drm_file *file)
{
	struct pd_msm_dev *mdev = to_pd_msm(drm);
	struct pd_msm_file *f = file->driver_priv;

	// the file's buffers are released already: what is left in its space is unmapped with it
	if (f->has_vm)
		pd_msm_vm_fini(mdev, &f->vm);
	kfree(f);
}

DEFINE_DRM_GEM_FOPS(pd_msm_fops);

static const struct drm_driver pd_msm_driver = {
	// the generic syncobj ioctls come from the drm core. binary ones only, timelines wait for VM_BIND
	.driver_features = DRIVER_GEM | DRIVER_RENDER | DRIVER_SYNCOBJ,
	.open = pd_msm_open,
	.postclose = pd_msm_postclose,
	.ioctls = pd_msm_ioctls,
	.num_ioctls = ARRAY_SIZE(pd_msm_ioctls),
	.fops = &pd_msm_fops,
	.name = "msm",
	.desc = "Adreno for PureDarwin",
	// msm uapi 1.6: softpin and robustness (1.4, 1.5) plus binary syncobjs (1.6), which Turnip requires.
	// Not 1.8: that promises cached-coherent buffers (MSM_BO_CACHED_COHERENT), which this driver lacks
	// [msm-uapi.md, Mesa's FD_VERSION_* and tu_knl_drm_msm.cc]
	.major = 1,
	.minor = 6,
};

static int
pd_msm_probe(struct platform_device *pdev)
{
	struct pd_msm_dev *mdev;
	int error;

	mdev = devm_drm_dev_alloc(&pdev->dev, &pd_msm_driver, struct pd_msm_dev, drm);
	if (IS_ERR(mdev))
		return (PTR_ERR(mdev));
	mdev->pdev = pdev;
	mdev->info = of_device_get_match_data(&pdev->dev);
	if (mdev->info != NULL && mdev->info->model != NULL)
	    (void)pdos_nub_set_string(pdev->pd_nub, "model", mdev->info->model);
	if (mdev->info == NULL)
		return (-ENODEV);
    if (mdev->info->dma_max != 0)
        pd_msm_dma_max = mdev->info->dma_max;
	platform_set_drvdata(pdev, mdev);
	if ((error = pd_msm_gpu_init(mdev)) != 0) {
		dev_err(&pdev->dev, "gpu init failed: %d\n", error);
		return (error);
	}
	pd_msm_mmap_register();
	if ((error = drm_dev_register(&mdev->drm, 0)) != 0) {
		dev_err(&pdev->dev, "drm_dev_register: %d\n", error);
		return (error);
	}
	pd_msm_fb_register(mdev);
	dev_info(&pdev->dev, "%s registered, the cp starts on first open\n", mdev->info->name);
	return (0);
}

static const struct of_device_id pd_msm_match[] = {
	{ .compatible = "qcom,adreno-306.0", .data = &a306_info },
    { .compatible = "qcom,adreno-690.0", .data = &a690_info },
    { .compatible = "qcom,adreno-43050c01", .data = &x1e80100_info },
	{ }
};

static void
pd_msm_shutdown(struct platform_device *pdev)
{
    struct pd_msm_dev *mdev = platform_get_drvdata(pdev);
    
    if (mdev == NULL)
        return;
    
    pd_msm_fb_shutdown();
    int error = pd_msm_gpu_shutdown(mdev);
    if (error != 0)
        dev_err(&pdev->dev, "shutdown failed: %d\n", error);
}

static struct platform_driver pd_msm_platform_driver = {
	.probe = pd_msm_probe,
	.driver = { .name = "pd-msm", .of_match_table = pd_msm_match },
    .shutdown = pd_msm_shutdown,
};

// each soc's clock and power provider goes in before the gpu can probe, they match by
// compatible so the others stay idle (sc8280xp's would sit next to msm8916's)
static int __init
pd_msm_init(void)
{
	pd_msm_gcc8916_register();
    pd_msm_gpucc8280_register();
    pd_msm_gpucc_x1e_register();
	return (platform_driver_register(&pd_msm_platform_driver));
}
module_init(pd_msm_init);
