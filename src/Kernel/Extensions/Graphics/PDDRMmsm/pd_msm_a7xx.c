// the a7xx generation (adreno x1-85 on x1e80100): gmu boot and gx power. no cp start yet
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/of.h>

#include "pd_msm_a7xx.h"

#define GMU_FIRMWARE    "qcom/gen70500_gmu.bin"
// the 83ED's zap-shader firmware-name (spec 2): the board whose bin the gmu tables are for
#define ZAP_83ED        "qcom/x1e80100/LENOVO/83ED/qcdxkmsuc8380.mbn"

static void
a7xx_release(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    void __iomem *maps[] = { st->gmu, st->rscc, st->pdc, st->cx_mem };

    for (int i = 0; i < nitems(maps); i++)
        if (maps[i] != NULL)
            iounmap(maps[i]);
    for (int i = 0; i < A7XX_NCLKS; i++)
        if (!IS_ERR_OR_NULL(st->clks[i]))
            clk_put(st->clks[i]);
    kfree(st);
    mdev->gpu.gen = NULL;
}

// probe: the generation's state and the gmu node. the gpu is still off, so no register reads
static int
a7xx_init(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st;
    int error;

    st = kzalloc(sizeof(*st), GFP_KERNEL);
    if (st == NULL)
        return (-ENOMEM);
    mdev->gpu.gen = st;
    if ((error = a7xx_gmu_find(mdev, st)) != 0) {
        a7xx_release(mdev);
        return (error);
    }
    printf("pd msm: a7xx: gmu node found, the gmu starts on first open\n");
    return (0);
}

// the speed bin fuse is not read (spec 2), so only the 83ED gets its tables
static bool
a7xx_bin_known(struct pd_msm_dev *mdev)
{
    struct device_node *zap = of_get_child_by_name(mdev->pdev->dev.of_node, "zap-shader");

    return (zap != NULL && of_property_match_string(zap, "firmware-name", ZAP_83ED) >= 0);
}

// with the oob held the gmu has gx on: the two checks of spec 11 before any gx read
static int
a7xx_gx_check(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    u8 __iomem *cc = pd_msm_gpucc_x1e_window(1);
    u32 status = 0, gdsc = 0;

    for (int t = 0; t <= 10000; t += 10) {
        status = gmu_read(st, A7XX_GMU_SPTPRAC_PWR_CLK_STATUS);
        gdsc = cc != NULL ? readl(cc + X1E_GPUCC_GX_GDSCR) : 0;
        if ((status & 3) == 0 && (gdsc & X1E_GDSC_PWR_ON) != 0)
            break;
        udelay(10);
    }
    if ((status & 3) != 0 || (gdsc & X1E_GDSC_PWR_ON) == 0) {
        printf("pd msm: a7xx: gx did not come up: gx status 0x%08x, gx gdsc 0x%08x\n", status, gdsc);
        return (-EIO);
    }
    printf("pd msm: a7xx: gx up: gx status 0x%08x, gx gdsc 0x%08x, rbbm_status 0x%08x\n", status,
        gdsc, gpu_read(mdev, A7XX_RBBM_STATUS));
    return (0);
}

// the first open: the gmu image from /Library/Firmware, then power, gmu boot, hfi and gx up.
// every path powers off again and fails the open, so mesa stays on llvmpipe
static int
a7xx_start(struct pd_msm_dev *mdev)
{
    struct a7xx_state *st = mdev->gpu.gen;
    const struct firmware *gmu = NULL;
    bool oob = false;
    int error;

    if (st->tried)
        return (st->start_error);
    st->tried = true;
    if (!a7xx_bin_known(mdev)) {
        printf("pd msm: a7xx: not the 83ED, the gpu speed bin is not known: no gpu start\n");
        error = -ENODEV;
        goto out;
    }
    if ((error = request_firmware(&gmu, GMU_FIRMWARE, &mdev->pdev->dev)) != 0) {
        printf("pd msm: a7xx: %s: %d\n", GMU_FIRMWARE, error);
        goto out;
    }
    if ((error = a7xx_gmu_power(mdev)) != 0 || (error = a7xx_gmu_load(mdev, gmu)) != 0 ||
        (error = a7xx_gmu_start(mdev)) != 0)
        goto out;
    if ((error = a7xx_gmu_oob_set(mdev, A7XX_OOB_GPU)) != 0)
        goto out;
    oob = true;
    if ((error = a7xx_gx_check(mdev)) != 0)
        goto out;
    if (pd_msm_stage() == 1)
        printf("pd msm: a7xx: stage 1 reached, stopping (pdmsmstage)\n");
    else
        printf("pd msm: a7xx: gx is up, the cp does not start yet\n");
    error = -ENODEV;
out:
    if (oob)
        a7xx_gmu_oob_clear(mdev, A7XX_OOB_GPU);
    a7xx_gmu_stop(mdev);
    if (gmu != NULL)
        release_firmware(gmu);
    st->start_error = error;
    return (error);
}

static int
a7xx_submit(struct pd_msm_dev *mdev, struct pd_msm_vm *vm, const u64 *ib_iova,
    const u32 *ib_dwords, int nib, u32 seqno)
{
    return (-ENODEV);
}

static u32
a7xx_completed(struct pd_msm_dev *mdev)
{
    return (0);
}

const struct pd_msm_gpu_funcs pd_msm_a7xx_funcs = {
    .init = a7xx_init,
    .start = a7xx_start,
    .submit = a7xx_submit,
    .completed = a7xx_completed,
};
