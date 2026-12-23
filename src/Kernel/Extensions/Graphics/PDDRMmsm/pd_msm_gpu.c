// pd_msm_gpu.c - what every adreno generation shares: registers, the iommu, clocks, the first-open start, fences
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/delay.h>
#include <linux/clk.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/string.h>
#include <linux/ktime.h>

#include "pd_fbsd_os.h"
#include "pd_msm.h"

// MARK: - DEV: DELETEME
int pd_msm_stage(void)
{
    return (pdos_bootarg_int("pdmsmstage", 0));
}

int
pd_msm_op_enter(struct pd_msm_dev *mdev)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    int state = pdos_wait_lock();
    int error = g->fence_error;
    
    if (error == 0)
        g->active_ops++;
    
    pdos_wait_unlock(state);
    return error;
}

void
pd_msm_op_leave(struct pd_msm_dev *mdev)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    int state = pdos_wait_lock();
    
    if (--g->active_ops == 0)
        pdos_wakeup(&g->drain_event, 1);
    
    pdos_wait_unlock(state);
}

// pdmsmtest = 2: a box the gpu writes straight into the boot framebuffer, 32px in from the top right
static void
selftest_box(struct pd_msm_dev *mdev)
{
    const struct pd_msm_gpu_funcs *f = mdev->info->funcs;
    const u32 w = 256, h = 64, color = 0x00ff8000; // orange
    struct pd_msm_bo *fb, *ib;
    u32 width, height, pitch, n = 0, seqno;
    u64 iova;
    int error;
    
    if (f->fill_ib == NULL || pdos_bootarg_int("pdmsmtest", 0) != 2)
        return;
    if ((fb = pd_msm_fb_bo(&width, &height, &pitch)) == NULL) {
        printf("pd msm: selftest: no boot framebuffer to draw in (pdmsmfb=1?)\n");
        return;
    }
    ib = pd_msm_bo_new(&mdev->drm, h * (3 + w) * 4, PD_MSM_BO_KERNEL);
    if (IS_ERR(ib) || pd_msm_bo_iova(mdev, ib) != 0 || pd_msm_bo_iova(mdev, fb) != 0) {
        printf("pd msm: selftest: box: no buffers\n");
        return;
    }
    for (u32 y = 0; y < h; y++) {
        u64 dst = fb->iova + (u64)(32 + y) * pitch + (u64)(width - w - 32) * 4;
        
        n += f->fill_ib((u32 *)ib->cpu + n, dst, color, w);
    }
    iova = ib->iova;
    struct pd_msm_bo *submit_bos[] = { fb, ib };
    wmb();
    if ((error = pd_msm_gpu_submit(mdev, NULL, &iova, &n, 1, submit_bos, nitems(submit_bos), NULL, &seqno)) != 0) {
        printf("pd msm: selftest: box: submit %d\n", error);
        return;
    }
    error = pd_msm_gpu_wait(mdev, seqno, 1000000000);
    printf("pd msm: selftest: box %ux%u into fb iova 0x%llx (phys 0x%llx), %u dwords, seqno %u %s\n",
           w, h, (unsigned long long)fb->iova, (unsigned long long)fb->chunks[0].phys, n, seqno,
           error == 0 ? "signalled" : "timed out");
}

static void
selftest(struct pd_msm_dev *mdev)
{
    const struct pd_msm_gpu_funcs *f = mdev->info->funcs;
    struct pd_msm_bo *ib, *dst;
    u32 seqno, n, got;
    u64 iova;
    int error;
    
    if (f->selftest_ib == NULL || pdos_bootarg_int("pdmsmtest", 0) == 0)
        return;
    
    ib = pd_msm_bo_new(&mdev->drm, PAGE_SIZE, PD_MSM_BO_KERNEL);
    dst = pd_msm_bo_new(&mdev->drm, PAGE_SIZE, PD_MSM_BO_KERNEL);
    if (IS_ERR(ib) || IS_ERR(dst) || pd_msm_bo_iova(mdev, ib) != 0 || pd_msm_bo_iova(mdev, dst) != 0) {
        printf("pd msm: selftest: no buffers\n");
        return;
    }
    n = f->selftest_ib(ib->cpu, dst->iova, 0xc0ffee01);
    iova = ib->iova;
    struct pd_msm_bo *submit_bos[] = { ib, dst };
    wmb();
    error = pd_msm_gpu_submit(mdev, NULL, &iova, &n, 1, submit_bos, nitems(submit_bos), NULL, &seqno);
    if (error != 0) {
        printf("pd msm: selftest: submit %d\n", error);
        return;
    }
    error = pd_msm_gpu_wait(mdev, seqno, 1000000000);
    rmb();
    got = READ_ONCE(*(volatile u32 *)dst->cpu);
    printf("pd msm: selftest: ib 0x%llx %u dwords, seqno %u %s, marker 0x%08x (%s)\n",
           (unsigned long long)iova, n, seqno, error == 0 ? "signalled" : "timed out", got,
           got == 0xc0ffee01 ? "written" : "not written");
    selftest_box(mdev);
}


// the iommu kinds this driver knows, matched against the node the gpu's iommus property names
static const struct pd_msm_iommu *const iommus[] = {
	&pd_msm_iommu_v1,
    &pd_msm_iommu_smmu500,
};

static int
iommu_attach(struct pd_msm_dev *mdev)
{
	struct device *dev = &mdev->pdev->dev;
	struct of_phandle_args args;

	if (of_parse_phandle_with_args(dev->of_node, "iommus", "#iommu-cells", 0, &args) != 0) {
		// which way it failed: no property, a phandle no node has (yet), or no #iommu-cells
		int len = 0;
		const __be32 *v = of_get_property(dev->of_node, "iommus", &len);
		u32 ph = v != NULL && len >= 4 ? be32_to_cpu(v[0]) : 0;
		struct device_node *target = ph != 0 ? of_find_node_by_phandle(ph) : NULL;
		u32 cells = 0;

		if (v == NULL)
			dev_err(dev, "no iommus property\n");
		else if (target == NULL)
			dev_err(dev, "iommus (%d bytes) names phandle 0x%x, which no node has\n", len, ph);
		else if (of_property_read_u32(target, "#iommu-cells", &cells) != 0)
			dev_err(dev, "iommus names %s, which has no #iommu-cells\n", target->full_name);
		else
			dev_err(dev, "iommus (%d bytes) does not fit %s's %u cells\n", len, target->full_name, cells);
		return (-ENODEV);
	}
	for (int i = 0; i < ARRAY_SIZE(iommus); i++) {
		if (!of_device_is_compatible(args.np, iommus[i]->compatible))
			continue;
		mdev->gpu.iommu = iommus[i];
		mdev->gpu.iommu_priv = iommus[i]->attach(dev);
		return (mdev->gpu.iommu_priv != NULL ? 0 : -ENODEV);
	}
	dev_err(dev, "no driver for the gpu's iommu\n");
	return (-ENODEV);
}

int
pd_msm_iommu_map(struct pd_msm_dev *mdev, void *pt, u64 iova, u64 phys, size_t size)
{
	return (mdev->gpu.iommu->map(mdev->gpu.iommu_priv, pt, iova, phys, size));
}

void
pd_msm_iommu_unmap(struct pd_msm_dev *mdev, void *pt, u64 iova, size_t size)
{
	mdev->gpu.iommu->unmap(mdev->gpu.iommu_priv, pt, iova, size);
}

// spec 2: the core clock at the chip's top rate, then every clock the node lists. The power
// domain came on before probe, the iommu's clocks with the iommu
static int
power_on(struct pd_msm_dev *mdev)
{
	struct device *dev = &mdev->pdev->dev;
	int error;

	mdev->nclks = devm_clk_bulk_get_all(dev, &mdev->clks);
	if (mdev->nclks < 0)
		return (mdev->nclks);
	for (int i = 0; i < mdev->nclks; i++) {
		if (mdev->info->core_clk != NULL && mdev->clks[i].id != NULL &&
            strcmp(mdev->clks[i].id, mdev->info->core_clk) == 0)
			mdev->core_clk = mdev->clks[i].clk;
	}
	if (mdev->core_clk != NULL && (error = clk_set_rate(mdev->core_clk, mdev->info->max_freq)) != 0)
		dev_err(dev, "core clock rate: %d\n", error);
	return (clk_bulk_prepare_enable(mdev->nclks, mdev->clks));
}

// probe time, nothing from disk: the root filesystem may not be there yet
int
pd_msm_gpu_init(struct pd_msm_dev *mdev)
{
	struct pd_msm_gpu *g = &mdev->gpu;
	struct device *dev = &mdev->pdev->dev;
	int error;

	mutex_init(&g->lock);
	mutex_init(&g->start_lock);
	mutex_init(&g->vm_lock);
	pd_msm_fence_init(mdev);
	// the kernel's buffers: the TTBR1 half when files have their own tables, else the shared range
	g->va_next = mdev->info->kva_start != 0 ? mdev->info->kva_start : mdev->info->va_start;
	g->mmio = devm_platform_ioremap_resource(mdev->pdev, 0);
	if (IS_ERR(g->mmio)) {
		dev_err(dev, "cannot map the gpu registers: %ld\n", PTR_ERR(g->mmio));
		return (PTR_ERR(g->mmio));
	}
	if ((error = iommu_attach(mdev)) != 0)
		return (error);
	if ((error = power_on(mdev)) != 0) {
		dev_err(dev, "clocks did not start: %d\n", error);
		return (error);
	}
	return (mdev->info->funcs->init(mdev));
}

// runs once, from the first open, when microcode on the root filesystem can be read
int
pd_msm_gpu_start(struct pd_msm_dev *mdev)
{
	struct pd_msm_gpu *g = &mdev->gpu;
    bool first = false;
	int error = 0;

	mutex_lock(&g->start_lock);
    mutex_lock(&g->lock);
    if (g->stopping) {
        error = -ENODEV;
    } else if (!g->running) {
        mutex_unlock(&g->lock); // start can acquire this
		error = mdev->info->funcs->start(mdev);
        mutex_lock(&g->lock);
		g->running = error == 0;
        first = g->running;
	}
    mutex_unlock(&g->lock);
	mutex_unlock(&g->start_lock);
    if (first)
        selftest(mdev);
	return (error);
}

// called without gpu.lock
// wake on completion or shutdown. a bounded timer lets us recheck
// ring progress that occurs without a new fence interrupt
static int
ring_wait_progress(struct pd_msm_dev *mdev, u32 observed, u64 remaining_ns)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    // cap at 1ms -- probably should be lower than this
    u64 slice_ns = min_t(u64, remaining_ns, 1000000ull);
    s64 usec = (s64)(slice_ns / 1000 + (slice_ns % 1000 != 0));
    int state = pdos_wait_lock();
    int error = g->fence_error;
    
    // recheck after acquiring the wait lock. if a completion happened between dropping
    // gpu.lock and getting here, retry immediately.
    if (error == 0 && pd_msm_gpu_completed(mdev) == observed) {
        (void)pdos_wait_sleep(&g->fence_event, usec, 0, &state);
        error = g->fence_error;
    }
    
    pdos_wait_unlock(state);
    return error;
}

int
pd_msm_gpu_submit(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, const u64 *ib_iova,
    const u32 *ib_dwords, int nib, struct pd_msm_bo *const *bos, u32 nr_bos, struct dma_fence *fence,
    u32 *seqno)
{
	struct pd_msm_gpu *g = &mdev->gpu;
    const u64 budget_ns = 1000000000ull;
    u64 start = ktime_get_ns();
    
    for (;;) {
        u32 observed, candidate;
        u64 elapsed;
        int error;
        
        mutex_lock(&g->lock);
        
        if (g->stopping || !g->running) {
            mutex_unlock(&g->lock);
            return (-ENODEV);
        }
        
        int state = pdos_wait_lock();
        error = g->fence_error;
        pdos_wait_unlock(state);
        if (error != 0) {
            mutex_unlock(&g->lock);
            return error;
        }
        
        // snapshot before testing space: a completion during the failed attempt must prevent an
        // unnecessary sleep
        observed = pd_msm_gpu_completed(mdev);
        candidate = g->seqno + 1;
        
        error = mdev->info->funcs->submit(
            mdev, vm, ib_iova, ib_dwords, nib, candidate);
        
        if (error == 0) {
            // gpu.lock still held. publish all BO fences before another submission can acquire
            // a newer sequence number
            for (u32 i = 0; i < nr_bos; i++)
                bos[i]->last_fence = candidate;
            
            g->seqno = candidate;
            if (vm != NULL && vm != &pd_msm_vm_empty)
                vm->last_fence = candidate;
            *seqno = candidate;
            // still under gpu.lock, so the fences go on the list in ring order
            if (fence != NULL)
                pd_msm_fence_arm(mdev, fence, candidate);
        }
        
        mutex_unlock(&g->lock);
        
        // the interrupt for this seqno may have come before the fence was on the list
        if (error == 0 && fence != NULL)
            pd_msm_fence_retire(mdev);
        if (error != -EAGAIN)
            return error;
        
        elapsed = ktime_get_ns() - start;
        if (elapsed >= budget_ns)
            return -EBUSY; // preserve the existing ring-full error
        
        error = ring_wait_progress(mdev, observed, budget_ns - elapsed);
        if (error != 0)
            return error;
    }
}

struct pd_msm_vm pd_msm_vm_empty;

int
pd_msm_gpu_leave_vm(struct pd_msm_dev *mdev, struct pd_msm_vm *vm)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    bool loaded;
    u32 seqno;
    int error;

    mutex_lock(&g->lock);
    loaded = g->last_vm == vm;
    mutex_unlock(&g->lock);
    if (!loaded)
        return (0);
    error = pd_msm_gpu_submit(mdev, &pd_msm_vm_empty, NULL, NULL, 0, NULL, 0, NULL, &seqno);
    return (error != 0 ? error : pd_msm_gpu_wait(mdev, seqno, 5000000000ll));
}

u32
pd_msm_gpu_completed(struct pd_msm_dev *mdev)
{
	return (mdev->info->funcs->completed(mdev));
}

int
pd_msm_gpu_timestamp(struct pd_msm_dev *mdev, u64 *value)
{
	struct pd_msm_gpu *g = &mdev->gpu;
	int error;

	if (mdev->info->funcs->timestamp == NULL)
		return (-EINVAL);
	if ((error = pd_msm_op_enter(mdev)) != 0)
		return (error);
	// the first open starts the gpu, and the counter is in its powered part
	mutex_lock(&g->lock);
	if (g->stopping || !g->running)
		error = -ENODEV;
	else
		error = mdev->info->funcs->timestamp(mdev, value);
	mutex_unlock(&g->lock);
	pd_msm_op_leave(mdev);
	return (error);
}

static int
pd_msm_gpu_wait_irq(struct pd_msm_dev *mdev, u32 target, s64 timeout_ns)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    u64 start = ktime_get_ns();
    u64 budget = timeout_ns > 0 ? (u64)timeout_ns : 0;
    int state = pdos_wait_lock();
    int error;
    
    for (;;) {
        if (g->fence_error != 0) {
            // make terminal shutdown return an error even if an unobserved fence happened to complete
            // More elaborate recovery can preserve individual fence results later
            error = g->fence_error; // protected by pdos_wait_lock
            break;
        }
        
        u32 completed = pd_msm_gpu_completed(mdev);
        
        if ((s32)(completed - target) >= 0) {
            rmb();
            error = 0;
            break;
        }
        
        u64 elapsed = ktime_get_ns() - start;
        if (elapsed >= budget) {
            error = -ETIMEDOUT;
            break;
        }
        
        u64 remaining = budget - elapsed;
        
        s64 usec = (s64)(remaining / 1000 + (remaining % 1000 != 0));
        
        (void)pdos_wait_sleep(&g->fence_event, usec, 0, &state);
    }
    
    pdos_wait_unlock(state);
    // the first few timeouts dump the cp and the smmu, as the polled path does
    if (error == -ETIMEDOUT && mdev->info->funcs->dump != NULL) {
        static int dumps;

        if (dumps++ < 3) {
            printf("pd msm: wait for %u timed out, completed %u\n", target, pd_msm_gpu_completed(mdev));
            mdev->info->funcs->dump(mdev);
        }
    }
    return error;
}


// IRQ waits where supported or polling
static int
gpu_wait(struct pd_msm_dev *mdev, u32 seqno, s64 timeout_ns)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    
    if (g->irq_fences)
        return pd_msm_gpu_wait_irq(mdev, seqno, timeout_ns);
    
    u64 start = ktime_get_ns();
    u64 budget = timeout_ns > 0 ? (u64)timeout_ns : 0;
    bool dumped = false;

	for (;;) {
        // fence_error is always under the wait lock
        int state = pdos_wait_lock();
        int error = g->fence_error;
        pdos_wait_unlock(state);
        
        if (error != 0)
            return error;
        
        if ((s32)(pd_msm_gpu_completed(mdev) - seqno) >= 0) {
            rmb();
            break;
        }
        
        u64 elapsed = ktime_get_ns() - start;
        if (elapsed >= budget)
            return -ETIMEDOUT;
        
        if (!dumped && elapsed > 1000000000ull && mdev->info->funcs->dump != NULL) {
            mdev->info->funcs->dump(mdev);
            dumped = true;
        }
        
        usleep_range(50, 100);
	}
	if (mdev->info->funcs->fence_ack != NULL)
		mdev->info->funcs->fence_ack(mdev);
	return (0);
}

// a generation without the fence interrupt (a3xx) retires its submits' fences here too
int
pd_msm_gpu_wait(struct pd_msm_dev *mdev, u32 seqno, s64 timeout_ns)
{
    int error = gpu_wait(mdev, seqno, timeout_ns);

    if (error == 0)
        pd_msm_fence_retire(mdev);
    return (error);
}

int
pd_msm_gpu_shutdown(struct pd_msm_dev *mdev)
{
    struct pd_msm_gpu *g = &mdev->gpu;
    int error = 0;
    mutex_lock(&g->start_lock);
    mutex_lock(&g->lock);
    
    g->stopping = true;
    
    int state = pdos_wait_lock();
    g->fence_error = -ENODEV;
    pdos_wakeup(&g->fence_event, 1);
    pdos_wait_unlock(state);
    
    mutex_unlock(&g->lock);
    // submits are refused from here on: every fence still armed signals now, with the error
    pd_msm_fence_retire(mdev);
    
    // detach IRQ here while startup remains excluded
    // Don't hold gpu.lock or pdos_wait_lock() across IRQ removal
    if (mdev->info->funcs->irq_stop != NULL)
        error = mdev->info->funcs->irq_stop(mdev);
    
    mutex_unlock(&g->start_lock);
    
    // allow admitted operations up to five seconds to return
    const u64 budget_ns = 5000000000ull;
    u64 start = ktime_get_ns();
    int drain_error = 0;
    
    state = pdos_wait_lock();
    
    while (g->active_ops != 0) {
        u64 elapsed = ktime_get_ns() - start;
        
        if (elapsed >= budget_ns) {
            drain_error = -ETIMEDOUT;
            break;
        }
        
        u64 remaining = budget_ns - elapsed;
        s64 usec = (s64)(remaining / 1000 + (remaining % 1000 != 0));
        // registers the wait, releases the wait lock while asleep and acquires it before returning
        (void)pdos_wait_sleep(&g->drain_event, usec, 0, &state);
    }
    
    pdos_wait_unlock(state);
    
    return error != 0 ? error : drain_error;
}
