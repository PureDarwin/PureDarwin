// SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause OR MIT
#ifndef SC8280XP_DPU_H
#define SC8280XP_DPU_H
#include "pd_msm_display.h"

// The MDSS window the driver maps: MDSS (0x1000) and the DPU through the end of
// LM1, the highest block it writes (sc8280xp-display.md sections 2 and 22).
#define SC8280XP_MDSS_BYTES 0x47000

struct sc8280xp_scanout {
    uint64_t mdss, smmu, console_phys;
    uint32_t irq, width, height, pitch;
    uint32_t lines_per_frame, line_period_ns;
};

int sc8280xp_dpu_probe(const struct sc8280xp_scanout *config);
int sc8280xp_dpu_start(struct pd_msm_bo *const pair[2]);
int sc8280xp_dpu_stop(void);
int sc8280xp_dpu_flip(unsigned slot, uint64_t *sequence, uint64_t *ns);
void sc8280xp_dpu_interrupt(void);
void sc8280xp_dpu_panic(void);
int sc8280xp_dpu_cursor_image(const uint32_t *pixels, uint32_t width, uint32_t height);
int sc8280xp_dpu_cursor_move(int32_t x, int32_t y);
#endif
