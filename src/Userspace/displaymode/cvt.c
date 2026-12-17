// cvt.c - VESA Coordinated Video Timings, written from the formula in the VESA CVT standard
// (version 1.2): the standard CRT timing and reduced blanking v1 and v2, progressive scan only
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <math.h>

#include "cvt.h"

// common to every variant
#define CELL_GRAN	8.0	// character cell, horizontal sizes of v1 and the standard round to it
#define MIN_V_BPORCH	6.0	// lines of vertical back porch at least
#define MIN_V_PORCH	3.0	// vertical front porch of the standard and of v1

// the standard (CRT) blanking
#define MIN_VSYNC_BP	550.0	// us of vertical sync plus back porch at least
#define H_SYNC_PER	0.08	// horizontal sync as part of the line
#define C_PRIME		30.0	// the blanking formula's offset, ((C - J) * K / 256) + J with C 40, J 20, K 128
#define M_PRIME		300.0	// and gradient, M * K / 256 with M 600
#define CLOCK_STEP	0.25	// MHz

// reduced blanking v1
#define RB_MIN_V_BLANK	460.0	// us of vertical blanking at least
#define RB_H_BLANK	160.0
#define RB_H_SYNC	32.0
#define RB_H_FPORCH	48.0

// reduced blanking v2
#define RB2_H_BLANK	80.0
#define RB2_H_SYNC	32.0
#define RB2_H_FPORCH	8.0
#define RB2_V_SYNC	8.0
#define RB2_MIN_V_FPORCH 1.0
#define RB2_CLOCK_STEP	0.001	// MHz

// the vertical sync width tells the aspect ratio in the standard and in v1
static double
vsync_lines(uint32_t width, uint32_t height)
{
	if (height * 4 == width * 3)
		return 4;
	if (height * 16 == width * 9)
		return 5;
	if (height * 16 == width * 10)
		return 6;
	if (height * 5 == width * 4 || height * 15 == width * 9)
		return 7;
	return 10;
}

int
cvt_compute(uint32_t width, uint32_t height, double refresh, enum cvt_blanking blanking, struct cvt_timing *t)
{
	double h_pixels, v_lines = height, h_period, total_pixels, total_lines, clock_mhz;
	double h_sync, h_fporch, v_sync, v_fporch;

	if (width < 64 || height < 64 || width > 16384 || height > 16384 || !(refresh >= 10 && refresh <= 1000))
		return -1;
	// v2 keeps the width as asked, the others round it down to a whole cell
	h_pixels = blanking == CVT_RB2 ? width : floor(width / CELL_GRAN) * CELL_GRAN;

	if (blanking == CVT_STANDARD) {
		double v_sync_bp, duty, h_blank;

		v_sync = vsync_lines(width, height);
		// line period estimate in us, from the frame period less the minimum sync and back porch
		h_period = (1000000.0 / refresh - MIN_VSYNC_BP) / (v_lines + MIN_V_PORCH);
		v_sync_bp = floor(MIN_VSYNC_BP / h_period) + 1;
		if (v_sync_bp < v_sync + MIN_V_BPORCH)
			v_sync_bp = v_sync + MIN_V_BPORCH;
		v_fporch = MIN_V_PORCH;
		total_lines = v_lines + v_sync_bp + v_fporch;
		// the ideal blanking duty cycle in percent, 20 at least
		duty = C_PRIME - M_PRIME * h_period / 1000.0;
		if (duty < 20)
			duty = 20;
		h_blank = floor(h_pixels * duty / (100.0 - duty) / (2 * CELL_GRAN)) * (2 * CELL_GRAN);
		total_pixels = h_pixels + h_blank;
		clock_mhz = CLOCK_STEP * floor(total_pixels / h_period / CLOCK_STEP);
		h_sync = floor(H_SYNC_PER * total_pixels / CELL_GRAN) * CELL_GRAN;
		// the back porch is half the blanking, the front porch what is left
		h_fporch = h_blank - h_blank / 2 - h_sync;
		t->hsync_positive = 0;
		t->vsync_positive = 1;
	} else {
		double vbi, min_vbi, h_blank, step;

		h_period = (1000000.0 / refresh - RB_MIN_V_BLANK) / v_lines;
		vbi = floor(RB_MIN_V_BLANK / h_period) + 1;
		if (blanking == CVT_RB) {
			v_sync = vsync_lines(width, height);
			min_vbi = MIN_V_PORCH + v_sync + MIN_V_BPORCH;
			if (vbi < min_vbi)
				vbi = min_vbi;
			v_fporch = MIN_V_PORCH;
			h_blank = RB_H_BLANK;
			h_sync = RB_H_SYNC;
			h_fporch = RB_H_FPORCH;
			step = CLOCK_STEP;
		} else {
			// v2 fixes the sync at 8 lines and the back porch at 6, the front porch takes the rest
			v_sync = RB2_V_SYNC;
			min_vbi = RB2_MIN_V_FPORCH + v_sync + MIN_V_BPORCH;
			if (vbi < min_vbi)
				vbi = min_vbi;
			v_fporch = vbi - v_sync - MIN_V_BPORCH;
			h_blank = RB2_H_BLANK;
			h_sync = RB2_H_SYNC;
			h_fporch = RB2_H_FPORCH;
			step = RB2_CLOCK_STEP;
		}
		total_lines = v_lines + vbi;
		total_pixels = h_pixels + h_blank;
		// a small epsilon so an exact product does not round down a whole step
		clock_mhz = step * floor(refresh * total_lines * total_pixels / 1000000.0 / step + 1e-9);
		t->hsync_positive = 1;
		t->vsync_positive = 0;
	}

	t->width = (uint32_t)h_pixels;
	t->height = height;
	t->clock_khz = (uint32_t)llround(clock_mhz * 1000.0);
	t->htotal = (uint32_t)total_pixels;
	t->hsync_start = (uint32_t)(h_pixels + h_fporch);
	t->hsync_end = (uint32_t)(h_pixels + h_fporch + h_sync);
	t->vtotal = (uint32_t)total_lines;
	t->vsync_start = (uint32_t)(v_lines + v_fporch);
	t->vsync_end = (uint32_t)(v_lines + v_fporch + v_sync);
	t->hfreq_khz = (double)t->clock_khz / t->htotal;
	t->refresh_hz = t->hfreq_khz * 1000.0 / t->vtotal;
	return 0;
}
