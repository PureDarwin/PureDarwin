// cvt_test.c - checks cvt.c against timings VESA's CVT spreadsheet and the DMT list publish
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <stdio.h>

#include "cvt.h"

struct expect {
	uint32_t w, h;
	double hz;
	enum cvt_blanking b;
	uint32_t clock_khz, hss, hse, ht, vss, vse, vt;
	const char *source;
};

static const struct expect cases[] = {
	// DMT 1080p (0x52 CVT 2.07M9-R): 138.5 MHz, 2080 x 1111
	{ 1920, 1080, 60, CVT_RB, 138500, 1968, 2000, 2080, 1083, 1088, 1111, "DMT 1920x1080R" },
	// CVT 2.07M9: 173.0 MHz, 2576 x 1120
	{ 1920, 1080, 60, CVT_STANDARD, 173000, 2048, 2248, 2576, 1083, 1088, 1120, "CVT 1920x1080" },
	// DMT 1920x1200R (CVT 2.30MA-R): 154.0 MHz, 2080 x 1235
	{ 1920, 1200, 60, CVT_RB, 154000, 1968, 2000, 2080, 1203, 1209, 1235, "DMT 1920x1200R" },
	// DMT 1920x1200 (CVT 2.30MA): 193.25 MHz, 2592 x 1245
	{ 1920, 1200, 60, CVT_STANDARD, 193250, 2056, 2256, 2592, 1203, 1209, 1245, "DMT 1920x1200" },
	// DMT 1280x800R (CVT 1.02MA-R): 71.0 MHz, 1440 x 823
	{ 1280, 800, 60, CVT_RB, 71000, 1328, 1360, 1440, 803, 809, 823, "DMT 1280x800R" },
	// DMT 1024x768 is GTF era, CVT 0.79M3 gives 63.5 MHz, 1328 x 798
	{ 1024, 768, 60, CVT_STANDARD, 63500, 1072, 1176, 1328, 771, 775, 798, "CVT 1024x768" },
	// CVT-RB v2 1920x1080 at 60: 80 pixels of blanking, 1111 lines, 133.32 MHz
	{ 1920, 1080, 60, CVT_RB2, 133320, 1928, 1960, 2000, 1097, 1105, 1111, "CVT-RB2 1920x1080" },
	// DMT 3840x2160R at 60 (CVT 8.29M9-R): 533.25 MHz, 4000 x 2222
	{ 3840, 2160, 60, CVT_RB, 533250, 3888, 3920, 4000, 2163, 2168, 2222, "DMT 3840x2160R" },
};

int
main(void)
{
	int failed = 0;

	for (unsigned i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct expect *e = &cases[i];
		struct cvt_timing t;
		int ok = cvt_compute(e->w, e->h, e->hz, e->b, &t) == 0 && t.clock_khz == e->clock_khz &&
		    t.hsync_start == e->hss && t.hsync_end == e->hse && t.htotal == e->ht &&
		    t.vsync_start == e->vss && t.vsync_end == e->vse && t.vtotal == e->vt;

		printf("%s %-20s %u kHz  %u %u %u  %u %u %u  %.3f Hz\n", ok ? "ok  " : "FAIL", e->source,
		    t.clock_khz, t.hsync_start, t.hsync_end, t.htotal, t.vsync_start, t.vsync_end, t.vtotal,
		    t.refresh_hz);
		failed |= !ok;
	}
	return failed;
}
