// pd_msm_bo.c - buffer objects: contiguous pieces joined by the smmu, gpu addresses and /dev/dri mmap
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/fs.h>
#include <linux/err.h>

#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_vma_manager.h>

#include "pd_fbsd_os.h"
#include "../../../fbsdkpi/pd_dri_cdev.h"
#include "pd_msm.h"

// set at probe from the chip: below 4 GB for a3xx, anywhere for a6xx
u64 pd_msm_dma_max = 0xffffffffull;

// xnu's page, the unit its mmap lists pages in: 16 KB on the X13s, though the
// linuxkpi headers say 4 KB
extern int PAGE_SHIFT_CONST;
#define XNU_PAGE_SHIFT        ((unsigned int)PAGE_SHIFT_CONST)
#define XNU_PAGE_SIZE ((size_t)1 << XNU_PAGE_SHIFT)

extern int (*pd_drm_mmap_pages)(struct linux_file *filp, off_t offset, size_t size, int prot,
    uint64_t *pages, unsigned int *wimg, void (**release)(void *), void **release_arg);

// cleans and invalidates a range of the cacheable view, so no line of it is ever written back
static void
dcache_civac(void *va, size_t size)
{
	uintptr_t p = (uintptr_t)va & ~(uintptr_t)63, end = (uintptr_t)va + size;

	for (; p < end; p += 64)
		__asm__ volatile("dc civac, %0" : : "r"(p) : "memory");
	__asm__ volatile("dsb sy" : : : "memory");
}

void *
pd_msm_dma_alloc(size_t size, u64 *phys, void **alloc)
{
	void *cpu;

	size = round_up(size, PAGE_SIZE);
	*alloc = pdos_malloc_contig(size, PAGE_SIZE, pd_msm_dma_max, phys);
	if (*alloc == NULL)
		return (NULL);
	// the gpu sees memory uncached, so the cpu works through an uncached view of its own
	dcache_civac(*alloc, size);
	cpu = pdos_map_phys(*phys, size, 1);
	if (cpu == NULL) {
		pdos_free_contig(*alloc, size);
		return (NULL);
	}
	memset(cpu, 0, size);
	return (cpu);
}

void
pd_msm_dma_free(void *cpu, void *alloc, size_t size)
{
	size = round_up(size, PAGE_SIZE);
	pdos_unmap_phys(cpu, size);
	pdos_free_contig(alloc, size);
}

#define BO_FREE_WAIT_NS	5000000000ll

static void
bo_free(struct drm_gem_object *obj)
{
	struct pd_msm_bo *bo = to_pd_msm_bo(obj);
	struct pd_msm_dev *mdev = to_pd_msm(obj->dev);

	// the gpu may still use it: wait for its last submit, or keep the memory if that never ends
	if (bo->last_fence != 0 && mdev->gpu.running &&
	    pd_msm_gpu_wait(mdev, bo->last_fence, BO_FREE_WAIT_NS) != 0) {
		printf("pd msm: bo %s: fence %u never completed, its memory is kept\n", bo->name,
		    bo->last_fence);
		// out of every file's space: the struct goes, and a stuck gpu faults rather than writes on
		pd_msm_vm_bo_free(mdev, bo);
		drm_gem_free_mmap_offset(obj);
		drm_gem_object_release(obj);
		kvfree(bo->metadata);
		kvfree(bo->chunks);
		kfree(bo);
		return;
	}
	pd_msm_vm_bo_free(mdev, bo);
	if (bo->iova != 0)
		pd_msm_iommu_unmap(mdev, NULL, bo->iova, obj->size);
	drm_gem_free_mmap_offset(obj);
	drm_gem_object_release(obj);
	kvfree(bo->metadata);
	if (bo->cpu != NULL)
		pd_msm_dma_free(bo->cpu, bo->chunks[0].alloc, obj->size);
	else
		for (u32 i = 0; i < bo->nchunks; i++)
            if (bo->chunks[i].alloc != NULL)
                pdos_free_contig(bo->chunks[i].alloc, bo->chunks[i].size);
	kvfree(bo->chunks);
	kfree(bo);
}

const struct drm_gem_object_funcs pd_msm_bo_funcs = {
	.free = bo_free,
};

// the largest piece tried, a fragmented memory gets halves down to single pages
#define CHUNK_MAX	(64 * 1024)

static int
bo_alloc_chunks(struct pd_msm_bo *bo, size_t size)
{
	size_t left = size, want = CHUNK_MAX;

	while (left > 0) {
		struct pd_msm_chunk *c = &bo->chunks[bo->nchunks];

		if (want > left)
			want = left;
		c->alloc = pdos_malloc_contig(want, XNU_PAGE_SIZE, pd_msm_dma_max, &c->phys);
		if (c->alloc == NULL) {
			if (want == XNU_PAGE_SIZE)
				return (-ENOMEM);
			want = (want / 2) & ~(size_t)(XNU_PAGE_SIZE - 1);
			if (want < XNU_PAGE_SIZE)
				want = XNU_PAGE_SIZE;
			continue;
		}
		// zeroed through the cacheable view, which then holds no line the gpu could lose
		memset(c->alloc, 0, want);
		dcache_civac(c->alloc, want);
		c->size = want;
		bo->nchunks++;
		left -= want;
	}
	return (0);
}

struct pd_msm_bo *
pd_msm_bo_new(struct drm_device *drm, size_t size, u32 flags)
{
	struct pd_msm_bo *bo;

	size = round_up(size, XNU_PAGE_SIZE);
	if (size == 0)
		return (ERR_PTR(-EINVAL));
	bo = kzalloc(sizeof(*bo), GFP_KERNEL);
	if (bo == NULL)
		return (ERR_PTR(-ENOMEM));
	bo->chunks = kvmalloc_array(size / PAGE_SIZE, sizeof(*bo->chunks), GFP_KERNEL);
	if (bo->chunks == NULL) {
		kfree(bo);
		return (ERR_PTR(-ENOMEM));
	}
	if (flags & PD_MSM_BO_KERNEL) {
		bo->cpu = pd_msm_dma_alloc(size, &bo->chunks[0].phys, &bo->chunks[0].alloc);
		bo->chunks[0].size = size;
		bo->nchunks = bo->cpu != NULL;
	} else if (bo_alloc_chunks(bo, size) != 0) {
		for (u32 i = 0; i < bo->nchunks; i++)
			pdos_free_contig(bo->chunks[i].alloc, bo->chunks[i].size);
		bo->nchunks = 0;
	}
	if (bo->nchunks == 0) {
		kvfree(bo->chunks);
		kfree(bo);
		return (ERR_PTR(-ENOMEM));
	}
	bo->flags = flags & ~PD_MSM_BO_KERNEL;
	INIT_LIST_HEAD(&bo->vmas);
	bo->base.funcs = &pd_msm_bo_funcs;
	drm_gem_private_object_init(drm, &bo->base, size);
	if (drm_gem_create_mmap_offset(&bo->base) != 0) {
		drm_gem_object_put(&bo->base);
		return (ERR_PTR(-ENOMEM));
	}
	return (bo);
}

// a gem object over memory this driver did not allocate (the boot framebuffer)
// alloc is NULL so bo_free leaves it alone
struct pd_msm_bo *
pd_msm_bo_wrap(struct drm_device *drm, u64 phys, size_t size)
{
    struct pd_msm_bo *bo;
    
    if (size == 0 || ((phys | size) & 0xfff) != 0)
        return ERR_PTR(-EINVAL);
    bo = kzalloc(sizeof(*bo), GFP_KERNEL);
    if (bo == NULL)
        return ERR_PTR(-ENOMEM);
    bo->chunks = kvmalloc_array(1, sizeof(*bo->chunks), GFP_KERNEL);
    if (bo->chunks == NULL) {
        kfree(bo);
        return ERR_PTR(-ENOMEM);
    }
    bo->chunks[0].phys = phys;
    bo->chunks[0].size = size;
    bo->chunks[0].alloc = NULL;
    bo->nchunks = 1;
    INIT_LIST_HEAD(&bo->vmas);
    bo->base.funcs = &pd_msm_bo_funcs;
    drm_gem_private_object_init(drm, &bo->base, size);
    if (drm_gem_create_mmap_offset(&bo->base) != 0) {
        drm_gem_object_put(&bo->base);
        return ERR_PTR(-ENOMEM);
    }
    return bo;
}

// an address in the kernel's space on first need (the TTBR1 half when files have their own tables):
// a simple rising allocator, freed space is not reused yet
int
pd_msm_bo_iova(struct pd_msm_dev *mdev, struct pd_msm_bo *bo)
{
	struct pd_msm_gpu *gpu = &mdev->gpu;
	size_t size = bo->base.size;
	int error = 0;

	mutex_lock(&gpu->lock);
	if (bo->iova == 0) {
		u64 end = mdev->info->kva_start != 0 ? mdev->info->kva_end : mdev->info->va_end;

		bool ro = (bo->flags & PD_MSM_BO_GPU_RO) != 0;

		if (gpu->va_next + size > end || gpu->va_next + size < gpu->va_next) {
			error = -ENOSPC;
		} else if (ro && gpu->iommu->map_ro == NULL) {
			error = -EOPNOTSUPP;
		} else {
			u64 off = 0;

			for (u32 i = 0; i < bo->nchunks && error == 0; i++) {
				if (ro)
					error = gpu->iommu->map_ro(gpu->iommu_priv, gpu->va_next + off,
					    bo->chunks[i].phys, bo->chunks[i].size);
				else
					error = pd_msm_iommu_map(mdev, NULL, gpu->va_next + off,
					    bo->chunks[i].phys, bo->chunks[i].size);
				off += bo->chunks[i].size;
			}
			if (error != 0)
				pd_msm_iommu_unmap(mdev, NULL, gpu->va_next, size);
			if (error == 0) {
				bo->iova = gpu->va_next;
				gpu->va_next += size;
			}
		}
	}
	mutex_unlock(&gpu->lock);
	return (error);
}

static void
mmap_release(void *arg)
{
	drm_gem_object_put(arg);
}

// the pages behind an mmap offset of /dev/dri: the bo's own, write-combined
static int
pd_msm_mmap_pages_impl(struct linux_file *filp, off_t offset, size_t size, int prot,
    uint64_t *pages, unsigned int *wimg, void (**release)(void *), void **release_arg)
{
	struct drm_file *priv = filp->private_data;
	struct drm_device *dev = priv->minor->dev;
	struct drm_vma_offset_node *node;
	struct drm_gem_object *obj = NULL;
	unsigned long npages = size >> XNU_PAGE_SHIFT;

	drm_vma_offset_lock_lookup(dev->vma_offset_manager);
	node = drm_vma_offset_exact_lookup_locked(dev->vma_offset_manager, offset >> PAGE_SHIFT, size >> PAGE_SHIFT);
	if (node != NULL) {
		obj = container_of(node, struct drm_gem_object, vma_node);
		if (!kref_get_unless_zero(&obj->refcount))
			obj = NULL;
	}
	drm_vma_offset_unlock_lookup(dev->vma_offset_manager);
	if (obj == NULL)
		return (-EINVAL);
	if (!drm_vma_node_is_allowed(node, priv) || size > obj->size) {
		drm_gem_object_put(obj);
		return (-EACCES);
	}
	struct pd_msm_bo *bo = to_pd_msm_bo(obj);
    // XNU has to list in whole 16 KB pages
    for (u32 k = 0; k < bo->nchunks; k++) {
        if (((bo->chunks[k].phys | bo->chunks[k].size) & (XNU_PAGE_SIZE - 1)) != 0) {
            drm_gem_object_put(obj);
            return -EINVAL;
        }
    }
	for (unsigned long i = 0, c = 0, in = 0; i < npages; i++, in++) {
		if (in == bo->chunks[c].size >> XNU_PAGE_SHIFT) {
			c++;
			in = 0;
		}
		pages[i] = (uint64_t)((bo->chunks[c].phys >> XNU_PAGE_SHIFT) + in);
	}
	*wimg = PD_DRI_WIMG_WCOMB;
	*release = mmap_release;
	*release_arg = obj;
	return (0);
}

static int
pd_msm_mmap_pages(struct linux_file *filp, off_t offset, size_t size, int prot,
    uint64_t *pages, unsigned int *wimg, void (**release)(void *), void **release_arg)
{
    struct drm_file *priv = filp->private_data;
    struct pd_msm_dev *mdev = to_pd_msm(priv->minor->dev);
    int error;
    
    *release = NULL;
    *release_arg = NULL;
    
    error = pd_msm_op_enter(mdev);
    if (error != 0)
        return error;
    
    error = pd_msm_mmap_pages_impl(filp, offset, size, prot, pages, wimg, release, release_arg);
    
    pd_msm_op_leave(mdev);
    return error;
}

void
pd_msm_mmap_register(void)
{
	pd_drm_mmap_pages = pd_msm_mmap_pages;
}
