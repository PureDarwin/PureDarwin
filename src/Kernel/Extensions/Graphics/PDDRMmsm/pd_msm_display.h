// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef PD_MSM_DISPLAY_H
#define PD_MSM_DISPLAY_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

struct pd_msm_chunk {
    void *alloc;
    uint64_t phys;
    size_t size;
};

struct pd_msm_bo;
struct device_node;

// One descriptor per supported board/controller handoff. A zero mode
// dimension matches any firmware mode accepted by the probe.
struct pd_msm_display_device {
    const char *board_compatible;
    // Optional board-specific GPU firmware named by an imported device tree.
    const char *zap_firmware;
    const char *controller_compatible;
    uint32_t width, height, refresh;
    uint32_t lines_per_frame, line_period_ns;
    int (*probe)(const struct pd_msm_display_device *device, struct device_node *controller,
        uint64_t phys, uint32_t width, uint32_t height, uint32_t pitch);
    int (*start)(struct pd_msm_bo *const pair[2]);
    int (*stop)(void);
    int (*flip)(unsigned slot, uint64_t *sequence, uint64_t *ns);
    void (*interrupt)(void);
    void (*panic)(void);
    // Optional hardware cursor: an ARGB8888 premultiplied image with a tight pitch (NULL or a
    // zero size for none), and its top left in panel coordinates. Neither waits for a vblank.
    int (*cursor_image)(const uint32_t *pixels, uint32_t width, uint32_t height);
    int (*cursor_move)(int32_t x, int32_t y);
};
extern const struct pd_msm_display_device pd_msm_x13s_display;
const struct pd_msm_display_device *pd_msm_display_match(struct device_node *gpu,
    uint64_t phys, uint32_t width, uint32_t height, uint32_t pitch);
void pd_msm_display_interrupt(void);
void pd_msm_display_panic(void);
int pd_msm_display_irq_attach(uint32_t intid);
int pd_msm_display_irq_detach(void);
int pd_msm_display_register_panic(void);

void *pd_msm_display_memory(const struct pd_msm_chunk *chunks, unsigned count,
    size_t bytes, struct pd_msm_bo *owner);
void pd_msm_display_put(struct pd_msm_bo *owner);

// A display outside this driver lends its flip pair to the GPU: a dma-buf fd over
// contiguous memory, and a wait for the GPU work that writes a slot.
int pd_msm_scanout_export(unsigned slot, uint64_t phys, size_t bytes, int *fd);
int pd_msm_scanout_wait(unsigned slot);

#ifdef __cplusplus
}
#endif
#endif
