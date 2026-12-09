// pd_pan.h - clean-room mali bifrost drm driver (panfrost uapi): shared state
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
#ifndef PD_PAN_H
#define PD_PAN_H

#include <linux/types.h>
#include <linux/mutex.h>
#include <linux/platform_device.h>

#include <drm/drm_device.h>
#include <drm/drm_gem.h>
#include <drm/drm_file.h>

// gpu control registers, offsets match the board dump (spec/observations/h618-gpu.txt)
#define GPU_ID			0x000
#define GPU_L2_FEATURES		0x004
#define GPU_CORE_FEATURES	0x008
#define GPU_TILER_FEATURES	0x00c
#define GPU_MEM_FEATURES	0x010
#define GPU_MMU_FEATURES	0x014
#define GPU_AS_PRESENT		0x018
#define GPU_JS_PRESENT		0x01c
#define GPU_IRQ_RAWSTAT		0x020
#define GPU_IRQ_CLEAR		0x024
#define GPU_IRQ_MASK		0x028
#define GPU_COMMAND		0x030
#define GPU_STATUS		0x034
#define GPU_THREAD_MAX_THREADS	0x0a0
#define GPU_THREAD_MAX_WG	0x0a4
#define GPU_THREAD_MAX_BARRIER	0x0a8
#define GPU_THREAD_FEATURES	0x0ac
#define GPU_TEXTURE_FEATURES(n)	(0x0b0 + 4 * (n))
#define GPU_JS_FEATURES(n)	(0x0c0 + 4 * (n))
#define GPU_SHADER_PRESENT	0x100
#define GPU_TILER_PRESENT	0x110
#define GPU_L2_PRESENT		0x120
#define GPU_SHADER_READY	0x140
#define GPU_TILER_READY		0x150
#define GPU_L2_READY		0x160
#define GPU_SHADER_PWRON	0x180
#define GPU_TILER_PWRON		0x190
#define GPU_L2_PWRON		0x1a0
#define GPU_COHERENCY_FEATURES	0x300

#define GPU_CMD_SOFT_RESET	0x01
#define GPU_IRQ_RESET_DONE	(1u << 8)

struct pd_pan_bo {
	struct drm_gem_object	base;
	void			**alloc;	// one contiguous page run per entry
	u64			*phys;
	size_t			*len;
	u32			nruns;
	u64			va;		// gpu address, fixed at creation
	u32			flags;
	bool			mapped;
};

#define to_pd_pan_bo(obj)	container_of((obj), struct pd_pan_bo, base)

struct pd_pan_dev {
	struct drm_device	drm;
	struct platform_device	*pdev;
	void __iomem		*mmio;
	struct mutex		lock;		// the gpu va allocator
	u64			va_next;
	u32			id;		// GPU_ID
	struct mutex		mmu_lock;	// the page tables
	u64			*l0, *l1, l0pa;
	u64			*l2[4];		// below 4 GB: four level 2 tables
	u64			**l3;		// 4 * 512 level 3 tables, kept apart from the device
	struct mutex		job_lock;	// one job chain at a time
};

#define to_pd_pan(d)	container_of((d), struct pd_pan_dev, drm)

static inline u32
pd_pan_rd(struct pd_pan_dev *p, u32 reg)
{
	return (readl((u8 __iomem *)p->mmio + reg));
}

static inline void
pd_pan_wr(struct pd_pan_dev *p, u32 reg, u32 v)
{
	writel(v, (u8 __iomem *)p->mmio + reg);
}

// pd_pan_soc_h616.c: power domain, clocks and reset of the h616/h618 gpu
int pd_pan_soc_h616_on(struct device *dev);

// pd_pan_gpu.c
int pd_pan_gpu_init(struct pd_pan_dev *p);

// pd_pan_job.c
int pd_pan_as_enable(struct pd_pan_dev *p, u64 transtab);
int pd_pan_as_flush(struct pd_pan_dev *p, u64 va, u64 size);
int pd_pan_job_run(struct pd_pan_dev *p, u32 slot, u64 chain, unsigned int timeout_ms);

// pd_pan_mmu.c
int pd_pan_mmu_init(struct pd_pan_dev *p);
int pd_pan_mmu_map(struct pd_pan_dev *p, u64 va, u64 pa, size_t size, bool noexec);
void pd_pan_mmu_unmap(struct pd_pan_dev *p, u64 va, size_t size);

// pd_pan_bo.c
struct pd_pan_bo *pd_pan_bo_new(struct pd_pan_dev *p, size_t size, u32 flags);
void pd_pan_mmap_register(void);

#endif
