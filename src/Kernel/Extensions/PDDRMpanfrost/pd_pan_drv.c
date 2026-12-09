// pd_pan_drv.c - the panfrost drm uapi (include/uapi/drm/panfrost_drm.h, MIT, from mesa): device, buffers, parameters
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/platform_device.h>
#include <linux/of.h>

#include <drm/drm_drv.h>
#include <drm/drm_device.h>
#include <drm/drm_file.h>
#include <drm/drm_gem.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_vma_manager.h>
#include <drm/drm_syncobj.h>
#include <linux/dma-fence.h>
#include <drm/panfrost_drm.h>

#include "pd_pan.h"

static int
get_param(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_panfrost_get_param *req = data;
	struct pd_pan_dev *p = to_pd_pan(drm);
	u32 r = req->param;

	if (req->pad != 0)
		return (-EINVAL);
	if (r >= DRM_PANFROST_PARAM_JS_FEATURES0 && r <= DRM_PANFROST_PARAM_JS_FEATURES15) {
		req->value = pd_pan_rd(p, GPU_JS_FEATURES(r - DRM_PANFROST_PARAM_JS_FEATURES0));
		return (0);
	}
	if (r >= DRM_PANFROST_PARAM_TEXTURE_FEATURES0 && r <= DRM_PANFROST_PARAM_TEXTURE_FEATURES3) {
		req->value = pd_pan_rd(p, GPU_TEXTURE_FEATURES(r - DRM_PANFROST_PARAM_TEXTURE_FEATURES0));
		return (0);
	}
	switch (r) {
	case DRM_PANFROST_PARAM_GPU_PROD_ID:	req->value = p->id >> 16; break;
	case DRM_PANFROST_PARAM_GPU_REVISION:	req->value = p->id & 0xffff; break;
	case DRM_PANFROST_PARAM_SHADER_PRESENT:	req->value = pd_pan_rd(p, GPU_SHADER_PRESENT); break;
	case DRM_PANFROST_PARAM_TILER_PRESENT:	req->value = pd_pan_rd(p, GPU_TILER_PRESENT); break;
	case DRM_PANFROST_PARAM_L2_PRESENT:	req->value = pd_pan_rd(p, GPU_L2_PRESENT); break;
	case DRM_PANFROST_PARAM_STACK_PRESENT:	req->value = 0; break;
	case DRM_PANFROST_PARAM_AS_PRESENT:	req->value = pd_pan_rd(p, GPU_AS_PRESENT); break;
	case DRM_PANFROST_PARAM_JS_PRESENT:	req->value = pd_pan_rd(p, GPU_JS_PRESENT); break;
	case DRM_PANFROST_PARAM_L2_FEATURES:	req->value = pd_pan_rd(p, GPU_L2_FEATURES); break;
	case DRM_PANFROST_PARAM_CORE_FEATURES:	req->value = pd_pan_rd(p, GPU_CORE_FEATURES); break;
	case DRM_PANFROST_PARAM_TILER_FEATURES:	req->value = pd_pan_rd(p, GPU_TILER_FEATURES); break;
	case DRM_PANFROST_PARAM_MEM_FEATURES:	req->value = pd_pan_rd(p, GPU_MEM_FEATURES); break;
	case DRM_PANFROST_PARAM_MMU_FEATURES:	req->value = pd_pan_rd(p, GPU_MMU_FEATURES); break;
	case DRM_PANFROST_PARAM_THREAD_FEATURES: req->value = pd_pan_rd(p, GPU_THREAD_FEATURES); break;
	case DRM_PANFROST_PARAM_MAX_THREADS:	req->value = pd_pan_rd(p, GPU_THREAD_MAX_THREADS); break;
	case DRM_PANFROST_PARAM_THREAD_MAX_WORKGROUP_SZ: req->value = pd_pan_rd(p, GPU_THREAD_MAX_WG); break;
	case DRM_PANFROST_PARAM_THREAD_MAX_BARRIER_SZ: req->value = pd_pan_rd(p, GPU_THREAD_MAX_BARRIER); break;
	case DRM_PANFROST_PARAM_COHERENCY_FEATURES: req->value = pd_pan_rd(p, GPU_COHERENCY_FEATURES); break;
	case DRM_PANFROST_PARAM_NR_CORE_GROUPS:	req->value = 1; break;
	case DRM_PANFROST_PARAM_THREAD_TLS_ALLOC: req->value = 0; break;
	// gpu register 0x4c, read once at power-up in the board trace and 0x10001 on the h618. mesa
	// (pan_props.c) takes any nonzero value as no afbc, and with afbc the g31 fails fragment jobs
	case DRM_PANFROST_PARAM_AFBC_FEATURES:	req->value = pd_pan_rd(p, 0x4c); break;
	default:
		return (-EINVAL);
	}
	return (0);
}

static int
create_bo(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_panfrost_create_bo *req = data;
	struct pd_pan_bo *bo;
	int error;

	if (req->size == 0 || req->pad != 0 ||
	    (req->flags & ~(PANFROST_BO_NOEXEC | PANFROST_BO_HEAP)) != 0)
		return (-EINVAL);
	bo = pd_pan_bo_new(to_pd_pan(drm), req->size, req->flags);
	if (IS_ERR(bo))
		return (PTR_ERR(bo));
	error = drm_gem_handle_create(file, &bo->base, &req->handle);
	if (error == 0)
		req->offset = bo->va;
	drm_gem_object_put(&bo->base);
	return (error);
}

static int
mmap_bo(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_panfrost_mmap_bo *req = data;
	struct drm_gem_object *obj;

	if (req->flags != 0)
		return (-EINVAL);
	obj = drm_gem_object_lookup(file, req->handle);
	if (obj == NULL)
		return (-ENOENT);
	req->offset = drm_vma_node_offset_addr(&obj->vma_node);
	drm_gem_object_put(obj);
	return (0);
}

static int
get_bo_offset(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_panfrost_get_bo_offset *req = data;
	struct drm_gem_object *obj = drm_gem_object_lookup(file, req->handle);

	if (obj == NULL)
		return (-ENOENT);
	req->offset = to_pd_pan_bo(obj)->va;
	drm_gem_object_put(obj);
	return (0);
}

// no job runs yet, so no buffer is ever busy
static int
wait_bo(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_panfrost_wait_bo *req = data;
	struct drm_gem_object *obj = drm_gem_object_lookup(file, req->handle);

	if (obj == NULL)
		return (-ENOENT);
	drm_gem_object_put(obj);
	return (0);
}

static int
madvise(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_panfrost_madvise *req = data;
	struct drm_gem_object *obj = drm_gem_object_lookup(file, req->handle);

	if (obj == NULL)
		return (-ENOENT);
	// buffers are never purged
	req->retained = 1;
	drm_gem_object_put(obj);
	return (0);
}

// runs the chain to completion before returning, so out_sync gets an already signalled fence
// and every buffer is idle again by the time anyone waits on it
static int
submit(struct drm_device *drm, void *data, struct drm_file *file)
{
	struct drm_panfrost_submit *req = data;
	struct pd_pan_dev *p = to_pd_pan(drm);
	struct drm_syncobj *out = NULL;
	int error;

	if (req->jc == 0 || (req->requirements & ~(PANFROST_JD_REQ_FS | PANFROST_JD_REQ_CYCLE_COUNT)) != 0)
		return (-EINVAL);
	if (req->out_sync != 0 && (out = drm_syncobj_find(file, req->out_sync)) == NULL)
		return (-ENOENT);
	mutex_lock(&p->job_lock);
	// fragment jobs go to slot 0, vertex, tiler and compute to slot 1, as in the trace
	error = pd_pan_job_run(p, (req->requirements & PANFROST_JD_REQ_FS) ? 0 : 1, req->jc, 2000);
	mutex_unlock(&p->job_lock);
	if (out != NULL) {
		struct dma_fence *f = dma_fence_get_stub();
		drm_syncobj_replace_fence(out, f);
		dma_fence_put(f);
		drm_syncobj_put(out);
	}
	return (error);
}

static const struct drm_ioctl_desc pd_pan_ioctls[] = {
	DRM_IOCTL_DEF_DRV(PANFROST_SUBMIT, submit, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(PANFROST_WAIT_BO, wait_bo, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(PANFROST_CREATE_BO, create_bo, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(PANFROST_MMAP_BO, mmap_bo, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(PANFROST_GET_PARAM, get_param, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(PANFROST_GET_BO_OFFSET, get_bo_offset, DRM_RENDER_ALLOW),
	DRM_IOCTL_DEF_DRV(PANFROST_MADVISE, madvise, DRM_RENDER_ALLOW),
};

DEFINE_DRM_GEM_FOPS(pd_pan_fops);

static const struct drm_driver pd_pan_driver = {
	.driver_features = DRIVER_GEM | DRIVER_RENDER | DRIVER_SYNCOBJ,
	.ioctls = pd_pan_ioctls,
	.num_ioctls = ARRAY_SIZE(pd_pan_ioctls),
	.fops = &pd_pan_fops,
	// mesa picks its panfrost backend by this name
	.name = "panfrost",
	.desc = "Mali Bifrost for PureDarwin",
	.major = 1,
	.minor = 1,
};

static int
pd_pan_probe(struct platform_device *pdev)
{
	struct pd_pan_dev *p;
	int error;

	if ((error = pd_pan_soc_h616_on(&pdev->dev)) != 0)
		return (error);
	p = devm_drm_dev_alloc(&pdev->dev, &pd_pan_driver, struct pd_pan_dev, drm);
	if (IS_ERR(p))
		return (PTR_ERR(p));
	p->pdev = pdev;
	mutex_init(&p->lock);
	mutex_init(&p->mmu_lock);
	mutex_init(&p->job_lock);
	p->va_next = 0x01000000ull;
	platform_set_drvdata(pdev, p);
	p->mmio = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(p->mmio)) {
		dev_err(&pdev->dev, "cannot map the gpu registers: %ld\n", PTR_ERR(p->mmio));
		return (PTR_ERR(p->mmio));
	}
	if ((error = pd_pan_gpu_init(p)) != 0 || (error = pd_pan_mmu_init(p)) != 0)
		return (error);
	pd_pan_mmap_register();
	if ((error = drm_dev_register(&p->drm, 0)) != 0) {
		dev_err(&pdev->dev, "drm_dev_register: %d\n", error);
		return (error);
	}
	dev_info(&pdev->dev, "registered, jobs run polled one at a time\n");
	return (0);
}

static const struct of_device_id pd_pan_match[] = {
	{ .compatible = "allwinner,sun50i-h616-mali" },
	{ }
};

static struct platform_driver pd_pan_platform_driver = {
	.probe = pd_pan_probe,
	.driver = { .name = "pd-panfrost", .of_match_table = pd_pan_match },
};

static int __init
pd_pan_init(void)
{
	return (platform_driver_register(&pd_pan_platform_driver));
}
module_init(pd_pan_init);
