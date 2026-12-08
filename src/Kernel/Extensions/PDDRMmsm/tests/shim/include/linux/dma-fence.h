// linux/dma-fence.h for the host tests: the part of the dma-fence core pd_msm_sync.c uses,
// implemented by fake_sync.c with the same refcounting and signalling rules
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_SHIM_DMA_FENCE_H
#define PD_MSM_SHIM_DMA_FENCE_H

struct dma_fence;
struct dma_fence_ops {
    const char *(*get_driver_name)(struct dma_fence *f);
    const char *(*get_timeline_name)(struct dma_fence *f);
    bool (*signaled)(struct dma_fence *f);
    void (*release)(struct dma_fence *f);
};

struct dma_fence {
    const struct dma_fence_ops *ops;
    spinlock_t *lock;
    u64 context, seqno;
    int refcount;
    int error;
    bool signaled;
};

u64 dma_fence_context_alloc(unsigned num);
void dma_fence_init(struct dma_fence *f, const struct dma_fence_ops *ops, spinlock_t *lock, u64 context,
    u64 seqno);
struct dma_fence *dma_fence_get(struct dma_fence *f);
void dma_fence_put(struct dma_fence *f);
void dma_fence_set_error(struct dma_fence *f, int error);
int dma_fence_signal_locked(struct dma_fence *f);
bool dma_fence_is_signaled(struct dma_fence *f);
long dma_fence_wait(struct dma_fence *f, bool intr);

#endif
