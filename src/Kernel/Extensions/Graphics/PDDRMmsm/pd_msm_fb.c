// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT

#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/of.h>
#include <linux/file.h>
#include <linux/dma-buf.h>
#include <linux/ktime.h>
#include <linux/mutex.h>
#include <drm/drm_gem.h>
#include <drm/drm_prime.h>

#include "pd_fbsd_os.h"
#include "pd_drm_fb.h"
#include "pd_msm.h"

// ready by PDDRMFramebuffer. NULL leaves the display to IOGOPFramebuffer
struct pd_drm_fb_ops *pd_drm_fb;

int pd_msm_bootfb(uint64_t *phys, uint32_t *width, uint32_t *height, uint32_t *pitch,
                  uint32_t *depth);

static struct {
    struct pd_msm_dev       *mdev;
    struct pd_drm_fb_info   info;
    struct mutex            lock;
    struct pd_msm_bo        *bo;        // the framebuffer as a gem object, made on first use
    struct dma_buf          *dmabuf;    // its one dma-buf
    struct pd_msm_bo *pair[2];
    struct dma_buf *exports[2];
    const struct pd_msm_display_device *display;
    bool active;
    bool shutting_down;
    bool frames;                        // the pair is all there is: no framebuffer behind it
    u64 flips;
} sfb;

// The selected descriptor has static lifetime and is published before setup
// can install either callback.
void pd_msm_display_interrupt(void)
{
    if (sfb.display && sfb.display->interrupt)
        sfb.display->interrupt();
}

void pd_msm_display_panic(void)
{
    if (sfb.display && sfb.display->panic)
        sfb.display->panic();
}

static int
fb_setup(struct pd_drm_fb_info *info)
{
    mutex_lock(&sfb.lock);
    if (sfb.shutting_down) {
        mutex_unlock(&sfb.lock);
        return -ENODEV;
    }
    int err = 0;
    if (sfb.display && !sfb.active) {
        for (unsigned i = 0; i < 2; i++) {
            struct pd_msm_bo *bo = pd_msm_bo_new(&sfb.mdev->drm,
                (size_t)sfb.info.pitch * sfb.info.height, sfb.frames ? PD_MSM_BO_KERNEL : 0);
            if (IS_ERR(bo)) {
                err = PTR_ERR(bo);
                break;
            }
            sfb.pair[i] = bo;
        }
        if (!err)
            err = sfb.display->start(sfb.pair);
        if (err) {
            for (unsigned i = 0; i < 2; i++) {
                if (sfb.pair[i])
                    drm_gem_object_put(&sfb.pair[i]->base);
                sfb.pair[i] = NULL;
            }
        } else
            sfb.active = true;
    }
    // the aperture is the first of the pair, which the kernel's console must not take for the screen
    struct pd_drm_fb_info shown = sfb.info;
    if (!err && sfb.frames)
        shown.phys = sfb.pair[0]->chunks[0].phys;
    mutex_unlock(&sfb.lock);
    if (err)
        return err;
    *info = shown;
    return 0;
}

static int
fb_display_count(void)
{
    return 1;
}

static int
fb_on_screen(int display, struct pd_drm_fb_info *info)
{
    if (display != 0)
        return -ENODEV;
    *info = sfb.info;
    return 0;
}

static int
fb_mode_count(int display)
{
    return (display == 0 ? 1 : 0);
}

static int
fb_get_mode(int display, int index, struct pd_drm_fb_mode *mode)
{
    if (display != 0 || index != 0)
        return -EINVAL;
    mode->width = sfb.info.width;
    mode->height = sfb.info.height;
    mode->refresh = sfb.info.refresh;
    mode->preferred = 1;
    return 0;
}

static int
fb_set_mode(int display, int index, struct pd_drm_fb_info *info)
{
    if (display != 0 || index != 0)
        return -EINVAL;
    *info = sfb.info;
    return 0;
}

static void
fb_release(void)
{
    mutex_lock(&sfb.lock);
    if (sfb.active && sfb.display->stop() == 0) {
        sfb.active = false;
        for (unsigned i = 0; i < 2; i++) {
            if (sfb.exports[i])
                dma_buf_put(sfb.exports[i]);
            sfb.exports[i] = NULL;
            drm_gem_object_put(&sfb.pair[i]->base);
            sfb.pair[i] = NULL;
        }
    } else if (sfb.active)
        printf("pd msm: display teardown incomplete, scanout remains pinned\n");
    mutex_unlock(&sfb.lock);
}

static int
fb_console(int display)
{
    u64 seq, ns;
    if (display)
        return -EINVAL;
    mutex_lock(&sfb.lock);
    int err = sfb.active ? sfb.display->flip(2, &seq, &ns) : 0;
    mutex_unlock(&sfb.lock);
    return err;
}

static int
fb_buffer(int display, int index, uint64_t *phys)
{
    if (display != 0 || index < 0 || index > 1)
        return -EINVAL;
    mutex_lock(&sfb.lock);
    if (sfb.display) {
        mutex_unlock(&sfb.lock);
        return -ENODEV;
    }
    *phys = sfb.info.phys;
    mutex_unlock(&sfb.lock);
    return 0;
}

static int
fb_flip(int display, int index, uint64_t *sequence, uint64_t *ns)
{
    if (display != 0 || index < 0 || index > 1)
        return -EINVAL;
    mutex_lock(&sfb.lock);
    if (sfb.display) {
        int err = -ENODEV;
        if (sfb.active) {
            mutex_lock(&sfb.mdev->gpu.lock);
            u32 fence = sfb.pair[index]->last_fence;
            mutex_unlock(&sfb.mdev->gpu.lock);
            err = fence ? pd_msm_gpu_wait(sfb.mdev, fence, 1000000000ll) : 0;
            if (!err)
                err = sfb.display->flip(index, sequence, ns);
        }
        mutex_unlock(&sfb.lock);
        return err;
    }
    *sequence = ++sfb.flips;
    mutex_unlock(&sfb.lock);
    *ns = ktime_get_ns();
    return 0;
}

// fb's gem obj, wrapped on first use (export and self-test share it)
struct pd_msm_bo *
pd_msm_fb_bo(u32 *width, u32 *height, u32 *pitch)
{
    struct pd_msm_bo *bo;
    
    if (pd_drm_fb == NULL || sfb.frames)
        return NULL;
    mutex_lock(&sfb.lock);
    if (sfb.bo == NULL) {
        bo = pd_msm_bo_wrap(&sfb.mdev->drm, sfb.info.phys,
                            round_up((size_t)sfb.info.pitch * sfb.info.height, 0x1000));
        if (IS_ERR(bo))
            printf("pd msm: fb: wrapping the framebuffer: %ld\n", PTR_ERR(bo));
        else
            sfb.bo = bo;
    }
    bo = sfb.bo;
    mutex_unlock(&sfb.lock);
    *width = sfb.info.width;
    *height = sfb.info.height;
    *pitch = sfb.info.pitch;
    return (bo);
}

static int
fb_export_fd(int display, int index, int *fd)
{
    struct pd_msm_bo *bo;
    struct dma_buf *db;
    u32 width, height, pitch;
    int ret;
    
    if (display != 0 || index < 0 || index > 1)
        return -EINVAL;
    if (!sfb.display && (bo = pd_msm_fb_bo(&width, &height, &pitch)) == NULL)
        return -ENOMEM;
    mutex_lock(&sfb.lock);
    struct dma_buf **cached = &sfb.dmabuf;
    if (sfb.display) {
        if (!sfb.active) {
            mutex_unlock(&sfb.lock);
            return -ENODEV;
        }
        bo = sfb.pair[index];
        cached = &sfb.exports[index];
    }
    if (*cached == NULL) {
        db = drm_gem_prime_export(&bo->base, O_RDWR);
        if (IS_ERR(db)) {
            mutex_unlock(&sfb.lock);
            return PTR_ERR(db);
        }
        *cached = db;
    }
    db = *cached;
    get_dma_buf(db);
    mutex_unlock(&sfb.lock);
    // descriptor takes over the reference just taken
    ret = dma_buf_fd(db, O_CLOEXEC);
    if (ret < 0) {
        dma_buf_put(db);
        return ret;
    }
    *fd = ret;
    return 0;
}

void
pd_msm_display_put(struct pd_msm_bo *owner)
{
    drm_gem_object_put(&owner->base);
}

static void *
fb_memory(int display, int index)
{
    if (display || index < 0 || index > 1)
        return NULL;
    void *memory = NULL;
    mutex_lock(&sfb.lock);
    if (sfb.active) {
        struct pd_msm_bo *bo = sfb.pair[index];
        drm_gem_object_get(&bo->base);
        memory = pd_msm_display_memory(bo->chunks, bo->nchunks,
            (size_t)sfb.info.pitch * sfb.info.height, bo);
        if (!memory)
            pd_msm_display_put(bo);
    }
    mutex_unlock(&sfb.lock);
    return memory;
}

static int
fb_cursor_image(int display, const uint32_t *pixels, uint32_t width, uint32_t height)
{
    if (display != 0)
        return -EINVAL;
    mutex_lock(&sfb.lock);
    int err = sfb.active ? sfb.display->cursor_image(pixels, width, height) : -ENODEV;
    mutex_unlock(&sfb.lock);
    return err;
}

static int
fb_cursor_move(int display, int32_t x, int32_t y)
{
    if (display != 0)
        return -EINVAL;
    mutex_lock(&sfb.lock);
    int err = sfb.active ? sfb.display->cursor_move(x, y) : -ENODEV;
    mutex_unlock(&sfb.lock);
    return err;
}

static struct pd_drm_fb_ops pd_msm_fb_ops = {
    .setup = fb_setup,
    .display_count = fb_display_count,
    .on_screen = fb_on_screen,
    .mode_count = fb_mode_count,
    .get_mode = fb_get_mode,
    .set_mode = fb_set_mode,
    .release = fb_release,
    .buffer = fb_buffer,
    .flip = fb_flip,
    .export_fd = fb_export_fd,
    .restore_console = fb_console,
};

// Probe finishes before PDDRMFramebufferMsm matches the platform service.
void
pd_msm_fb_register(struct pd_msm_dev *mdev)
{
    uint64_t phys;
    uint32_t width, height, pitch, depth;
    
    if (pdos_bootarg_int("pdmsmfb", 0) == 0)
        return;
    const struct pd_msm_display_device *panel = pd_msm_disp7180_display();
    if (panel != NULL) {
        phys = 0;
        width = panel->width;
        height = panel->height;
        pitch = width * 4;
        depth = 32;
    } else if (pd_msm_bootfb(&phys, &width, &height, &pitch, &depth) != 0) {
        printf("pd msm: fb: no boot framebuffer\n");
        return;
    } else
        printf("pd msm: fb: boot framebuffer %ux%u, %u bpp, pitch %u, at phys 0x%llx\n", width, height,
           depth, pitch, (unsigned long long)phys);
    // smmu maps 4 KB pages and freedreno imports a linear 32 bpp buffer only at a 64-byte
    // pitch (fd6_layout.c: pitchalign 6)
    if (depth != 32 || (phys & 0xfff) != 0 || (pitch & 63) != 0) {
        printf("pd msm: fb: not drawable by the gpu, left to the cpu\n");
        return;
    }
    struct device_node *gpu = mdev->pdev->dev.of_node;
    sfb.display = panel != NULL ? panel : pd_msm_display_match(gpu, phys, width, height, pitch);
    sfb.frames = panel != NULL;
    // Preserve the existing A306 single-buffer provider.
    if (!sfb.display && !of_device_is_compatible(gpu, "qcom,adreno-306.0")) {
        printf("pd msm: fb: no matching native scanout; keeping firmware framebuffer\n");
        return;
    }
    mutex_init(&sfb.lock);
    sfb.mdev = mdev;
    sfb.info.phys = phys;
    sfb.info.width = width;
    sfb.info.height = height;
    sfb.info.pitch = pitch;
    sfb.info.refresh = sfb.display ? sfb.display->refresh : 60;
    pd_msm_fb_ops.buffer_memory = sfb.display ? fb_memory : NULL;
    if (sfb.display && sfb.display->cursor_image && sfb.display->cursor_move) {
        pd_msm_fb_ops.cursor_image = fb_cursor_image;
        pd_msm_fb_ops.cursor_move = fb_cursor_move;
    }
    pd_drm_fb = &pd_msm_fb_ops;
}

void pd_msm_fb_shutdown(void)
{
    if (pd_drm_fb) {
        mutex_lock(&sfb.lock);
        sfb.shutting_down = true;
        mutex_unlock(&sfb.lock);
        fb_release();
    }
}
