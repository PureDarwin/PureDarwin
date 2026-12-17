// cvt.h - VESA Coordinated Video Timings: the standard (CRT) blanking and reduced blanking v1 and v2
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef DISPLAYMODE_CVT_H
#define DISPLAYMODE_CVT_H

#include <stdint.h>

enum cvt_blanking {
	CVT_STANDARD = 0,	// CRT blanking, 8 percent sync and a duty cycle from the line rate
	CVT_RB = 1,		// reduced blanking v1: 160 pixels of horizontal blanking
	CVT_RB2 = 2,		// reduced blanking v2: 80 pixels, a 1 kHz clock step, any width
};

struct cvt_timing {
	uint32_t width, height;
	uint32_t clock_khz;			// pixel clock
	uint32_t hsync_start, hsync_end, htotal;
	uint32_t vsync_start, vsync_end, vtotal;
	int hsync_positive, vsync_positive;
	double hfreq_khz;			// line rate
	double refresh_hz;			// the refresh the rounded clock gives
};

// fills t for width x height at refresh Hz (progressive, no margins), 0 on success, -1 for a size or
// rate out of range
int cvt_compute(uint32_t width, uint32_t height, double refresh, enum cvt_blanking blanking,
    struct cvt_timing *t);

#endif
