// pd_msm.h - clean-room adreno drm driver (msm uapi): shared state, generations and chips, from the adreno-cleanroom spec
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_H
#define PD_MSM_H

#include <linux/types.h>
#include <linux/mutex.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/clk.h>
#include <linux/platform_device.h>

#include <drm/drm_device.h>
#include <drm/drm_gem.h>
#include <drm/drm_file.h>

#include "pd_msm_display.h"

struct pd_msm_bo {
	struct drm_gem_object	base;
	void			*cpu;		// kernel bos only (ring, memptrs): an uncached view
	struct pd_msm_chunk	*chunks;
	u32			nchunks;
	u64			iova;		// in the kernel's address space, 0 until the kernel needs it
	struct list_head	vmas;		// its addresses in files' spaces (pd_msm_vm.c), gpu.vm_lock
	u32			flags;
    // seqno of the last submit that used it. gpu.lock while live, stable at final release
	u32			last_fence;
	char			name[32];
	// MSM_INFO_SET_METADATA's blob, what an importer of the bo reads back (turnip: the image layout); vm_lock
	void			*metadata;
	u32			metadata_len;
};

#define to_pd_msm_bo(obj)	container_of((obj), struct pd_msm_bo, base)

struct pd_msm_dev;
struct drm_file;
struct dma_fence;
struct drm_syncobj;
struct drm_msm_gem_submit;

// an iommu kind the gpu can sit behind, picked by the compatible of the node its iommus names
struct pd_msm_iommu {
	const char		*compatible;
	void			*(*attach)(struct device *dev);
	// pt NULL is the kernel's table, otherwise one from pt_new
	int			(*map)(void *priv, void *pt, u64 iova, u64 phys, size_t size);
	void			(*unmap)(void *priv, void *pt, u64 iova, size_t size);
	// a table per file, NULL where the iommu has one shared table:
	// pt_ttbr is what the cp switches TTBR0 to, pt NULL the empty table
	void			*(*pt_new)(void *priv);
	void			(*pt_free)(void *priv, void *pt);
	u64			(*pt_ttbr)(void *priv, void *pt);
	void			(*dump_fault)(void *priv);
};

// one gpu address space: a file's, with its own table, or NULL for the kernel's (pd_msm_vm.c)
struct pd_msm_vm {
	void			*pt;		// the iommu's table for it
	u64			start, end;	// VA_START and VA_START + VA_SIZE
	struct list_head	vmas;		// its mappings, by address
	u32			id;		// a number per open, in the ring's switch record [V3 capture]
	u32			last_fence;	// the last submit that ran in it, gpu.lock
};

// one buffer at one address in one file's space
struct pd_msm_vma {
	struct pd_msm_vm	*vm;
	struct pd_msm_bo	*bo;
	u64			iova, size;
	struct list_head	vm_link;	// on vm->vmas, sorted by iova
	struct list_head	bo_link;	// on bo->vmas
};

// one gpu generation: what differs between a3xx, a5xx, a6xx and on
struct pd_msm_gpu_funcs {
	// probe time, after registers, iommu and clocks: version check and the kernel's own buffers
	int			(*init)(struct pd_msm_dev *mdev);
	// first open: microcode, register init and cp start
	int			(*start)(struct pd_msm_dev *mdev);
	// one submit's indirect buffers and its fence, run in vm's space (NULL: the kernel's, no switch)
	int			(*submit)(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, const u64 *ib_iova,
				    const u32 *ib_dwords, int nib, u32 seqno);
	// the last seqno the gpu finished
	u32			(*completed)(struct pd_msm_dev *mdev);
	// after a wait: clears what the fence raised, interrupts are not wired yet
	void			(*fence_ack)(struct pd_msm_dev *mdev);
	void			(*dump)(struct pd_msm_dev *mdev);
    // the self-test's ib: a marker write of value to dst, returns its length in dwords
    u32             (*selftest_ib)(u32 *ib, u64 dst, u32 value);
    // count copies of value written from dst on: one packet, returns its length in dwords
    u32         (*fill_ib)(u32 *ib, u64 dst, u32 value, u32 count);
    int         (*irq_stop)(struct pd_msm_dev *mdev);
    // MSM_PARAM_TIMESTAMP: the always-on counter the cp's own timestamps count, read with gpu.lock
    // held while the gpu runs. NULL when the generation has none
    int         (*timestamp)(struct pd_msm_dev *mdev, u64 *value);
};

// one chip, from the compatible's match data: what userspace is told and how it is driven
struct pd_msm_info {
	const char		*name;
	const char      *model;
	u32			gpu_id;
	u64			chip_id;
	u32			gmem_size;
	u64			gmem_base;
	u32			max_freq;
	const char		*core_clk;	// the clock run at max_freq
	u64			va_start, va_end;
    u64         dma_max;        // highest physical address the gpu's memory may use, 0 for 4 GB
    // where the kernel's own buffers go when files have tables of their own (pt_new): the TTBR1
    // half, 0 when kernel and files share va_start..va_end
    u64         kva_start, kva_end;
    // a6xx parameters (msm-uapi.md, identity a690)
    u64         uche_trap_base; // 0 means none
    u32         highest_bank_bit;
    u32         ubwc_swizzle;
    u32         macrotile_mode;
	const struct pd_msm_gpu_funcs *funcs;
    const void  *gen;           // the generation's own per-chip description, NULL for its default
};

struct pd_msm_gpu {
	void __iomem		        *mmio;
	const struct pd_msm_iommu   *iommu;
	void			            *iommu_priv;
	struct pd_msm_bo	        *ring;
	struct pd_msm_bo	        *memptrs;	// fence word at offset 0
	u32			                wptr;		// in dwords
	u32			                seqno;		// last one handed out
	struct mutex		        lock;		// ring, seqno and the gpu va allocator
	struct mutex		        start_lock;	// the first open's microcode load and cp start
	u64			va_next;	// the kernel's buffers: a rising allocator
	struct pd_msm_vm	*last_vm;	// whose table TTBR0 holds, NULL the empty one; gpu.lock
	struct mutex		vm_lock;	// every vm's and bo's vmas
	u32			vm_ids;
	bool			            running;
    void                        *gen;           // the generation's state
    char                        fence_event;
    int                         fence_error;
    bool                        irq_fences;
    bool                        stopping;       // protected by gpu.lock. terminal for this device
    // protected by pdos_wait_lock()
    unsigned int                active_ops;
    char                        drain_event;
    // pd_msm_sync.c: the armed fences the gpu has not passed yet, in ring order, under fence_lock
    spinlock_t                  fence_lock;
    struct list_head            fences;
    u64                         fence_context;
};

struct pd_msm_dev {
	struct drm_device	drm;
	struct platform_device	*pdev;
	const struct pd_msm_info *info;
	struct clk_bulk_data	*clks;
	int			nclks;
	struct clk		*core_clk;
	struct pd_msm_gpu	gpu;
};

int pd_msm_op_enter(struct pd_msm_dev *mdev);
void pd_msm_op_leave(struct pd_msm_dev *mdev);
int pd_msm_gpu_shutdown(struct pd_msm_dev *mdev);

#define to_pd_msm(d)	container_of((d), struct pd_msm_dev, drm)

// pd_msm_bo.c: physically contiguous memory below 4 GB, returned as an uncached kernel mapping
void *pd_msm_dma_alloc(size_t size, u64 *phys, void **alloc);
void pd_msm_dma_free(void *cpu, void *alloc, size_t size);

// pd_msm_bo.c
// a kernel bo is one contiguous piece with a cpu view, a user one any pieces and none
#define PD_MSM_BO_KERNEL	0x80000000u
struct pd_msm_bo *pd_msm_bo_new(struct drm_device *drm, size_t size, u32 flags);
struct pd_msm_bo *pd_msm_bo_wrap(struct drm_device *drm, u64 phys, size_t size);
int pd_msm_bo_iova(struct pd_msm_dev *mdev, struct pd_msm_bo *bo);
void pd_msm_mmap_register(void);
extern const struct drm_gem_object_funcs pd_msm_bo_funcs;
extern u64 pd_msm_dma_max;

// pd_msm_fb.c: the boot framebuffer as PDDRMFramebuffer's display client (pdmsmfb=1)
void pd_msm_fb_shutdown(void);
void pd_msm_fb_register(struct pd_msm_dev *mdev);
// its gem object, NULL when there is no client
struct pd_msm_bo *pd_msm_fb_bo(u32 *width, u32 *height, u32 *pitch);

// pd_msm_gpu.c: what every generation shares
int pd_msm_gpu_init(struct pd_msm_dev *mdev);
int pd_msm_gpu_start(struct pd_msm_dev *mdev);
// fence, from pd_msm_fence_new or NULL, is armed as the submit's seqno once it is on the ring. vm
// NULL runs in the kernel's space only
int pd_msm_gpu_submit(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, const u64 *ib_iova,
    const u32 *ib_dwords, int nib, struct pd_msm_bo *const *bos, u32 nr_bos, struct dma_fence *fence,
    u32 *seqno);
u32 pd_msm_gpu_completed(struct pd_msm_dev *mdev);
// MSM_PARAM_TIMESTAMP: -EINVAL when the generation has no counter, -ENODEV when the gpu is not running
int pd_msm_gpu_timestamp(struct pd_msm_dev *mdev, u64 *value);
// waits for seqno up to timeout_ns, 0 or -ETIMEDOUT
int pd_msm_gpu_wait(struct pd_msm_dev *mdev, u32 seqno, s64 timeout_ns);
int pd_msm_iommu_map(struct pd_msm_dev *mdev, void *pt, u64 iova, u64 phys, size_t size);
void pd_msm_iommu_unmap(struct pd_msm_dev *mdev, void *pt, u64 iova, size_t size);
// files have tables of their own: the iommu offers them and the chip has a kernel half
bool pd_msm_has_vms(struct pd_msm_dev *mdev);
// the empty table, as a vm a submit can switch to: what a closing file's table is swapped for
extern struct pd_msm_vm pd_msm_vm_empty;
// switches TTBR0 to the empty table through the ring if vm's is the one loaded, and waits for it
int pd_msm_gpu_leave_vm(struct pd_msm_dev *mdev, struct pd_msm_vm *vm);

// pd_msm_vm.c: a file's gpu address space and MSM_INFO_SET_IOVA's rules [msm-uapi.md, OBS v3]
int pd_msm_vm_init(struct pd_msm_dev *mdev, struct pd_msm_vm *vm);
// once the file is closed: waits for its submits, switches the ring away, unmaps and frees
void pd_msm_vm_fini(struct pd_msm_dev *mdev, struct pd_msm_vm *vm);
// bo's address in vm, mapping it at the lowest free one first if it has none (GET_IOVA)
int pd_msm_vm_iova(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, struct pd_msm_bo *bo, u64 *iova);
// SET_IOVA: iova 0 clears
int pd_msm_vm_set_iova(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, struct pd_msm_bo *bo, u64 iova);
// the bo is being freed: out of every space
void pd_msm_vm_bo_free(struct pd_msm_dev *mdev, struct pd_msm_bo *bo);

// pd_msm_sync.c: a dma_fence per submit, signalled as the gpu passes it or with fence_error once
// the gpu is stopped, and the submit ioctl's binary syncobjs
#define PD_MSM_MAX_SYNCOBJS	1024
struct pd_msm_submit_sync {
	struct dma_fence	*fence;		// this submit's, from pd_msm_fence_new
	struct drm_syncobj	**out, **reset;
	u32			nout, nreset;
};
void pd_msm_fence_init(struct pd_msm_dev *mdev);
struct dma_fence *pd_msm_fence_new(struct pd_msm_dev *mdev);
void pd_msm_fence_arm(struct pd_msm_dev *mdev, struct dma_fence *f, u32 seqno);
void pd_msm_fence_put(struct dma_fence *f);
void pd_msm_fence_retire(struct pd_msm_dev *mdev);
int pd_msm_sync_prepare(struct pd_msm_dev *mdev, struct drm_file *file, const struct drm_msm_gem_submit *req,
    struct pd_msm_submit_sync *s);
void pd_msm_sync_commit(struct pd_msm_submit_sync *s);
void pd_msm_sync_release(struct pd_msm_submit_sync *s);

// the generations
extern const struct pd_msm_gpu_funcs pd_msm_a3xx_funcs;
extern const struct pd_msm_gpu_funcs pd_msm_a6xx_funcs;
// pd_msm_a618.c: the a618's part of the a6xx code, pd_msm_info.gen for it
struct a6xx_chip;
extern const struct a6xx_chip a6xx_chip_a618;

// pd_msm_chips.c: each chip's pd_msm_info, by the gpu node's compatible
extern const struct of_device_id pd_msm_match[];

// the iommus: pd_msm_smmu.c drives msm8916's qcom msm-iommu-v1
extern const struct pd_msm_iommu pd_msm_iommu_v1;
// pd_msm_smmu500.c: sc8280xp's adreno smmu-500
extern const struct pd_msm_iommu pd_msm_iommu_smmu500;
int pd_msm_smmu500_gmu_map(void *priv, u32 gmu_va, u64 phys, size_t size);
void __iomem *pd_msm_smmu500_window(void *priv, int which);

// the soc clock and power providers: pd_msm_gcc8916.c
void pd_msm_gcc8916_register(void);
// pd_msm_gpucc8280.c: sc8280xp's gcc gpu clocks, gpucc and the cx gdsc
void pd_msm_gpucc8280_register(void);
void __iomem *pd_msm_gpucc8280_window(int which);
// pd_msm_gpucc7180.c: sc7180's gcc gpu clocks, gpucc and the cx gdsc
void pd_msm_gpucc7180_register(void);
void __iomem *pd_msm_gpucc7180_window(int which);
// pd_msm_disp7180.c: lights sc7180's internal panel, under pddisp7180=1
void pd_msm_disp7180_start(void);
// the panel as a display to flip on, NULL without it
const struct pd_msm_display_device *pd_msm_disp7180_display(void);

// pd_msm_gpu.c: flight staging from the pdmsmstage boot-arg, 0 runs everything
int pd_msm_stage(void);

// linuxkpi's dev_* go through device_printf, which drops them here: send them to the log
#undef dev_err
#undef dev_warn
#undef dev_info
#define dev_err(dev, fmt, ...)        printf("pd msm: " fmt, ##__VA_ARGS__)
#define dev_warn(dev, fmt, ...)       printf("pd msm: " fmt, ##__VA_ARGS__)
#define dev_info(dev, fmt, ...)       printf("pd msm: " fmt, ##__VA_ARGS__)

#endif
