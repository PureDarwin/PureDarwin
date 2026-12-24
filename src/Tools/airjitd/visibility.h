// visibility.h - visibility results: how many samples a pass's draws let through the depth and stencil tests
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef AIRJITD_VISIBILITY_H
#define AIRJITD_VISIBILITY_H

#include <stdint.h>

// one result is 8 bytes at bridge offset off. It adds up any number of draws, on the GPU and on the CPU, and is
// ready to be written once none of its queries is outstanding. Results may be read from any thread

// starts a result at zero, one started before at the same place no longer counts. samples: per pixel, for targets
// the executor keeps with a single sample
uint32_t pd_vis_begin(uint32_t off, unsigned samples);
// no later draw adds to it
void pd_vis_end(uint32_t id);

// the draws this thread runs next add to id, 0 for none. exact: a count is wanted and not just whether any passed
void pd_vis_use(uint32_t id, int exact);
uint32_t pd_vis_current(int *exact);

// a query was recorded for id, and later its samples came back
void pd_vis_queued(uint32_t id);
void pd_vis_done(uint32_t id, uint64_t samples);
// samples counted right away
void pd_vis_add(uint32_t id, uint64_t samples);

// nonzero when results inside the range are not written yet
int pd_vis_pending(uint32_t off, uint32_t len);
// the next result to write, 0 when there is none
int pd_vis_take(uint32_t *off, uint64_t *samples);

#endif
