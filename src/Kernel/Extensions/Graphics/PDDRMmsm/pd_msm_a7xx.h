// the a7xx generation's private state, shared by pd_msm_a7xx.c and pd_msm_a7xx_gmu.c
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_A7XX_H
#define PD_MSM_A7XX_H

#include <linux/io.h>
#include <linux/firmware.h>
#include <linux/clk.h>

#include "pd_msm.h"
#include "pd_msm_a7xx_regs.h"

// one piece of memory the gmu reaches through its smmu bank
struct a7xx_gmu_mem {
    u32         gmu_va;
    size_t      size;       // multiple of 4 KB
    u64         phys;
    void        *cpu;       // uncached
    void        *alloc;
};

// the gmu node's clocks, by clock-names, in the order spec 4.4 step 6 turns them on
enum { A7XX_CLK_AHB, A7XX_CLK_MEMNOC, A7XX_CLK_GMU, A7XX_CLK_CXO, A7XX_CLK_AXI, A7XX_CLK_HUB,
    A7XX_CLK_DEMET, A7XX_NCLKS };

enum { A7XX_OOB_GPU };

struct a7xx_state {
    struct device_node      *gmu_np;
    void __iomem            *gmu;           // gmu reg 0: 0x03d6a000, gpu words 0x1a800 up
    void __iomem            *rscc;          // gmu reg 1: 0x03d50000
    void __iomem            *pdc;           // gmu reg 2: 0x0b280000
    void __iomem            *cx_mem;        // gpu reg 1: 0x03d9e000
    struct clk              *clks[A7XX_NCLKS];
    bool                    clk_on[A7XX_NCLKS];
    // the firmware's memory: the image's blocks, the log, hfi and debug areas
    struct a7xx_gmu_mem     mem[32];
    int                     nmem;
    struct a7xx_gmu_mem     *hfi;           // the hfi queues at gmu 0x60008000
    u32                     hfi_seq;        // keeps counting across gmu starts (spec 5.6)
    bool                    rscc_done;      // once per boot (spec 5.2)
    bool                    gmu_rate;       // gmu_clk_src was asked for 220 MHz
    bool                    gmu_clocked;    // all spec 4.4 step 6 branches are on
    bool                    gmu_booted;     // the gmu reported init done
    bool                    hfi_up;         // the hfi start message was acknowledged
    bool                    gx_granted;     // the gpu oob was granted on this power-up
    bool                    tried;          // start runs once per boot
    int                     start_error;
    // the cp (spec 7.8): the sqe copy, the rptr shadow, and the power-up register list (7.3.1)
    struct pd_msm_bo        *sqe;
    struct pd_msm_bo        *shadow;
    struct pd_msm_bo        *reglist;
    u64                     zap_phys;       // the zap-shader memory-region (gpu-microcode@8d9fe000)
    u32                     zap_size;
    bool                    zap_done;       // the first start only (spec 8.2)
    // the running gpu: the fence interrupt (spec 7.7), and the oob that dump and irq_stop hold
    int                     irq;
    bool                    irq_on;
    bool                    oob_held;
    struct mutex            oob_lock;
    struct mutex            ahb_fence_lock; // a fenced gx write and its status read (spec 5.9)
};

static inline u32
gpu_read(struct pd_msm_dev *mdev, u32 word)
{
    return (readl((u8 __iomem *)mdev->gpu.mmio + word * 4));
}

static inline void
gpu_write(struct pd_msm_dev *mdev, u32 word, u32 v)
{
    writel(v, (u8 __iomem *)mdev->gpu.mmio + word * 4);
}

static inline u32
gmu_read(struct a7xx_state *st, u32 word)
{
    return (readl((u8 __iomem *)st->gmu + (word - A7XX_GMU_WINDOW_WORD) * 4));
}

static inline void
gmu_write(struct a7xx_state *st, u32 word, u32 v)
{
    writel(v, (u8 __iomem *)st->gmu + (word - A7XX_GMU_WINDOW_WORD) * 4);
}

// pd_msm_a7xx_gmu.c
int a7xx_gmu_find(struct pd_msm_dev *mdev, struct a7xx_state *st);
int a7xx_gmu_power(struct pd_msm_dev *mdev);
int a7xx_gmu_load(struct pd_msm_dev *mdev, const struct firmware *fw);
int a7xx_gmu_start(struct pd_msm_dev *mdev);
// the gmu, then its clocks: slumber if hfi is up, else the forced path (spec 5.8, 4.5, 4.6)
void a7xx_gmu_stop(struct pd_msm_dev *mdev);
int a7xx_gmu_oob_set(struct pd_msm_dev *mdev, int which);
void a7xx_gmu_oob_clear(struct pd_msm_dev *mdev, int which);
// after a request with no grant: the release, then the ack of a late grant (spec 5.5)
void a7xx_gmu_oob_cancel(struct pd_msm_dev *mdev, int which);

#endif
