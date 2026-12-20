// pd_pan_bo.c - buffer objects: contiguous page runs, a gpu address each, /dev/dri mmap
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/fs.h>
#include <linux/err.h>

#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_vma_manager.h>
#include <drm/panfrost_drm.h>

#include "pd_fbsd_os.h"
#include "../../../fbsdkpi/pd_dri_cdev.h"
#include "pd_pan.h"

extern int (*pd_drm_mmap_pages)(struct linux_file *filp, off_t offset, size_t size, int prot,
    uint64_t *pages, unsigned int *wimg, void (**release)(void *), void **release_arg);

// gpu addresses start past the first 16 MB, so 0 never names a buffer, and stay below 4 GB
#define VA_START	0x01000000ull
#define VA_END		0x100000000ull
#define RUN_MAX		(64 * 1024)

// cleans and invalidates the cacheable view, so no dirty line lands on what the gpu wrote
static void
dcache_civac(void *va, size_t size)
{
	uintptr_t a = (uintptr_t)va & ~(uintptr_t)63, end = (uintptr_t)va + size;

	for (; a < end; a += 64)
		__asm__ volatile("dc civac, %0" : : "r"(a) : "memory");
	__asm__ volatile("dsb sy" : : : "memory");
}

static void
bo_free(struct drm_gem_object *obj)
{
	struct pd_pan_bo *bo = to_pd_pan_bo(obj);

	if (bo->mapped)
		pd_pan_mmu_unmap(to_pd_pan(obj->dev), bo->va, obj->size);
	drm_gem_free_mmap_offset(obj);
	drm_gem_object_release(obj);
	for (u32 i = 0; i < bo->nruns; i++)
		pdos_free_contig(bo->alloc[i], bo->len[i]);
	kvfree(bo->alloc);
	kvfree(bo->phys);
	kvfree(bo->len);
	kfree(bo);
}

static const struct drm_gem_object_funcs pd_pan_bo_funcs = {
	.free = bo_free,
};

static int
bo_alloc_runs(struct pd_pan_bo *bo, size_t size)
{
	size_t left = size, want = RUN_MAX;

	while (left > 0) {
		u32 n = bo->nruns;

		if (want > left)
			want = left;
		bo->alloc[n] = pdos_malloc_contig(want, PAGE_SIZE, 0xffffffffull, &bo->phys[n]);
		if (bo->alloc[n] == NULL) {
			if (want == PAGE_SIZE)
				return (-ENOMEM);
			want = max_t(size_t, (want / 2) & ~(size_t)(PAGE_SIZE - 1), PAGE_SIZE);
			continue;
		}
		memset(bo->alloc[n], 0, want);
		dcache_civac(bo->alloc[n], want);
		bo->len[n] = want;
		bo->nruns++;
		left -= want;
	}
	return (0);
}

// a rising allocator, freed space is not reused yet
static int
bo_va(struct pd_pan_dev *p, struct pd_pan_bo *bo)
{
	size_t size = bo->base.size;
	int error = 0;

	mutex_lock(&p->lock);
	if (p->va_next + size > VA_END)
		error = -ENOSPC;
	else {
		bo->va = p->va_next;
		p->va_next += size;
	}
	mutex_unlock(&p->lock);
	return (error);
}

struct pd_pan_bo *
pd_pan_bo_new(struct pd_pan_dev *p, size_t size, u32 flags)
{
	struct pd_pan_bo *bo;
	size_t pages;

	size = round_up(size, PAGE_SIZE);
	if (size == 0)
		return (ERR_PTR(-EINVAL));
	pages = size / PAGE_SIZE;
	bo = kzalloc(sizeof(*bo), GFP_KERNEL);
	if (bo == NULL)
		return (ERR_PTR(-ENOMEM));
	bo->alloc = kvmalloc_array(pages, sizeof(*bo->alloc), GFP_KERNEL);
	bo->phys = kvmalloc_array(pages, sizeof(*bo->phys), GFP_KERNEL);
	bo->len = kvmalloc_array(pages, sizeof(*bo->len), GFP_KERNEL);
	if (bo->alloc == NULL || bo->phys == NULL || bo->len == NULL ||
	    bo_alloc_runs(bo, size) != 0) {
		for (u32 i = 0; i < bo->nruns; i++)
			pdos_free_contig(bo->alloc[i], bo->len[i]);
		kvfree(bo->alloc);
		kvfree(bo->phys);
		kvfree(bo->len);
		kfree(bo);
		return (ERR_PTR(-ENOMEM));
	}
	bo->flags = flags;
	bo->base.funcs = &pd_pan_bo_funcs;
	drm_gem_private_object_init(&p->drm, &bo->base, size);
	if (drm_gem_create_mmap_offset(&bo->base) != 0 || bo_va(p, bo) != 0) {
		drm_gem_object_put(&bo->base);
		return (ERR_PTR(-ENOMEM));
	}
	// a heap is mapped whole up front, so the gpu never faults on it
	for (u64 va = bo->va, i = 0; i < bo->nruns; va += bo->len[i], i++) {
		if (pd_pan_mmu_map(p, va, bo->phys[i], bo->len[i], (flags & PANFROST_BO_NOEXEC) != 0) != 0) {
			bo->mapped = true;
			drm_gem_object_put(&bo->base);
			return (ERR_PTR(-ENOMEM));
		}
	}
	bo->mapped = true;
	return (bo);
}

static void
mmap_release(void *arg)
{
	drm_gem_object_put(arg);
}

// the pages behind an mmap offset of /dev/dri: the bo's own, write-combined
static int
pd_pan_mmap_pages(struct linux_file *filp, off_t offset, size_t size, int prot,
    uint64_t *pages, unsigned int *wimg, void (**release)(void *), void **release_arg)
{
	struct drm_file *priv = filp->private_data;
	struct drm_device *dev = priv->minor->dev;
	struct drm_vma_offset_node *node;
	struct drm_gem_object *obj = NULL;
	unsigned long npages = size >> PAGE_SHIFT;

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
	if (!drm_vma_node_is_allowed(node, priv) || size > obj->size) {
		drm_gem_object_put(obj);
		return (-EACCES);
	}
	struct pd_pan_bo *bo = to_pd_pan_bo(obj);
	for (unsigned long i = 0, r = 0, in = 0; i < npages; i++, in++) {
		if (in == bo->len[r] >> PAGE_SHIFT) {
			r++;
			in = 0;
		}
		pages[i] = (uint64_t)((bo->phys[r] >> PAGE_SHIFT) + in);
	}
	*wimg = PD_DRI_WIMG_WCOMB;
	*release = mmap_release;
	*release_arg = obj;
	return (0);
}

void
pd_pan_mmap_register(void)
{
	pd_drm_mmap_pages = pd_pan_mmap_pages;
}
