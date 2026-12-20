// pd_msm_vm.c - a gpu address space per open file: its own table, the
// buffers mapped in it, and MSM_INFO_SET_IOVA and GET_IOVA as Linux answers them [msm-uapi.md, OBS v3]
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/list.h>
#include <linux/mutex.h>

#include "pd_msm.h"

#define VMA_ALIGN		0x1000ull	// SET_IOVA's alignment, and the size unit [OBS v3]
#define VM_FINI_WAIT_NS		5000000000ll

bool
pd_msm_has_vms(struct pd_msm_dev *mdev)
{
	return (mdev->gpu.iommu->pt_new != NULL && mdev->info->kva_start != 0);
}

static u64
vma_size(struct pd_msm_bo *bo)
{
	return ((bo->base.size + VMA_ALIGN - 1) & ~(VMA_ALIGN - 1));
}

// bo's mapping in vm, vm_lock held
static struct pd_msm_vma *
vma_find(struct pd_msm_vm *vm, struct pd_msm_bo *bo)
{
	struct pd_msm_vma *v, *n;

	list_for_each_entry_safe(v, n, &bo->vmas, bo_link)
		if (v->vm == vm)
			return (v);
	return (NULL);
}

// the vma after which [iova, iova + size) would go in vm's sorted list (NULL: at the head), or
// ERR_PTR(-ENOSPC) when it overlaps one, vm_lock held
static struct pd_msm_vma *
vma_slot(struct pd_msm_vm *vm, u64 iova, u64 size)
{
	struct pd_msm_vma *v, *n, *prev = NULL;

	list_for_each_entry_safe(v, n, &vm->vmas, vm_link) {
		if (v->iova >= iova + size)
			break;
		if (v->iova + v->size > iova)
			return (ERR_PTR(-ENOSPC));
		prev = v;
	}
	return (prev);
}

// maps bo's pieces at iova in vm's table and links it in after prev, vm_lock held
static int
vma_add(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, struct pd_msm_bo *bo, u64 iova, u64 size,
    struct pd_msm_vma *prev)
{
	struct pd_msm_vma *v = kzalloc(sizeof(*v), GFP_KERNEL);
	u64 off = 0;
	int error = 0;

	if (v == NULL)
		return (-ENOMEM);
	for (u32 i = 0; i < bo->nchunks && error == 0; i++) {
		error = pd_msm_iommu_map(mdev, vm->pt, iova + off, bo->chunks[i].phys, bo->chunks[i].size);
		off += bo->chunks[i].size;
	}
	if (error != 0) {
		pd_msm_iommu_unmap(mdev, vm->pt, iova, size);
		kfree(v);
		return (error);
	}
	v->vm = vm;
	v->bo = bo;
	v->iova = iova;
	v->size = size;
	list_add(&v->vm_link, prev != NULL ? &prev->vm_link : &vm->vmas);
	list_add_tail(&v->bo_link, &bo->vmas);
	return (0);
}

// vm_lock held
static void
vma_remove(struct pd_msm_dev *mdev, struct pd_msm_vma *v)
{
	pd_msm_iommu_unmap(mdev, v->vm->pt, v->iova, v->size);
	list_del(&v->vm_link);
	list_del(&v->bo_link);
	kfree(v);
}

int
pd_msm_vm_init(struct pd_msm_dev *mdev, struct pd_msm_vm *vm)
{
	struct pd_msm_gpu *g = &mdev->gpu;

	memset(vm, 0, sizeof(*vm));
	INIT_LIST_HEAD(&vm->vmas);
	vm->start = mdev->info->va_start;
	vm->end = mdev->info->va_end;
	if ((vm->pt = g->iommu->pt_new(g->iommu_priv)) == NULL)
		return (-ENOMEM);
	mutex_lock(&g->vm_lock);
	vm->id = ++g->vm_ids;
	mutex_unlock(&g->vm_lock);
	return (0);
}

// GET_IOVA: the address the bo has in vm, or the lowest free one that fits it [OBS v3: the kernel's
// picks start at VA_START and follow each other, and they step around chosen addresses]
int
pd_msm_vm_iova(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, struct pd_msm_bo *bo, u64 *iova)
{
	struct pd_msm_vma *v, *n, *prev = NULL;
	u64 size = vma_size(bo), at = vm->start;
	int error;

	mutex_lock(&mdev->gpu.vm_lock);
	if ((v = vma_find(vm, bo)) != NULL) {
		*iova = v->iova;
		mutex_unlock(&mdev->gpu.vm_lock);
		return (0);
	}
	list_for_each_entry_safe(v, n, &vm->vmas, vm_link) {
		if (v->iova >= at + size)
			break;
		at = v->iova + v->size;
		prev = v;
	}
	if (at + size > vm->end || at + size < at)
		error = -ENOSPC;
	else if ((error = vma_add(mdev, vm, bo, at, size, prev)) == 0)
		*iova = at;
	mutex_unlock(&mdev->gpu.vm_lock);
	return (error);
}

// SET_IOVA [msm-uapi.md, OBS v3]: 4 KiB aligned, the buffer inside VA_START .. VA_START + VA_SIZE
// and over no other buffer of the space, else ENOSPC. The same address again is 0, another one
// EBUSY (Linux also drops the old mapping there, with a kernel warning: a bug, not followed). 0
// clears, once the gpu is done with the buffer
int
pd_msm_vm_set_iova(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, struct pd_msm_bo *bo, u64 iova)
{
	struct pd_msm_gpu *g = &mdev->gpu;
	struct pd_msm_vma *v, *prev;
	u64 size = vma_size(bo);
	int error;

	if (iova == 0) {
		u32 fence;

		mutex_lock(&g->lock);
		fence = bo->last_fence;
		mutex_unlock(&g->lock);
		if (fence != 0 && g->running && (error = pd_msm_gpu_wait(mdev, fence, VM_FINI_WAIT_NS)) != 0)
			return (error);
		mutex_lock(&g->vm_lock);
		if ((v = vma_find(vm, bo)) != NULL)
			vma_remove(mdev, v);
		mutex_unlock(&g->vm_lock);
		return (0);
	}
	mutex_lock(&g->vm_lock);
	if ((v = vma_find(vm, bo)) != NULL)
		error = v->iova == iova ? 0 : -EBUSY;
	else if ((iova & (VMA_ALIGN - 1)) != 0 || iova < vm->start || iova + size > vm->end || iova + size < iova)
		error = -ENOSPC;
	else if (IS_ERR(prev = vma_slot(vm, iova, size)))
		error = PTR_ERR(prev);
	else
		error = vma_add(mdev, vm, bo, iova, size, prev);
	mutex_unlock(&g->vm_lock);
	return (error);
}

// bo_free, after the gpu's last use of the buffer
void
pd_msm_vm_bo_free(struct pd_msm_dev *mdev, struct pd_msm_bo *bo)
{
	struct pd_msm_vma *v, *n;

	mutex_lock(&mdev->gpu.vm_lock);
	list_for_each_entry_safe(v, n, &bo->vmas, bo_link)
		vma_remove(mdev, v);
	mutex_unlock(&mdev->gpu.vm_lock);
}

// the file is closed: once its submits are done and the ring has switched TTBR0 away from its
// table, the mappings go and the table is freed. A gpu that never finishes keeps it all
void
pd_msm_vm_fini(struct pd_msm_dev *mdev, struct pd_msm_vm *vm)
{
	struct pd_msm_gpu *g = &mdev->gpu;
	struct pd_msm_vma *v, *n;
	u32 fence;

	if (vm->pt == NULL)
		return;
	mutex_lock(&g->lock);
	fence = vm->last_fence;
	mutex_unlock(&g->lock);
	if ((fence != 0 && g->running && pd_msm_gpu_wait(mdev, fence, VM_FINI_WAIT_NS) != 0) ||
	    pd_msm_gpu_leave_vm(mdev, vm) != 0) {
		printf("pd msm: vm %u: the gpu is still on it, its table is kept\n", vm->id);
		return;
	}
	mutex_lock(&g->vm_lock);
	list_for_each_entry_safe(v, n, &vm->vmas, vm_link)
		vma_remove(mdev, v);
	mutex_unlock(&g->vm_lock);
	g->iommu->pt_free(g->iommu_priv, vm->pt);
	vm->pt = NULL;
}
