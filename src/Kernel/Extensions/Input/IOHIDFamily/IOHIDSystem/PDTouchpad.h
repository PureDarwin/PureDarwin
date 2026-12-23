// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// Turns the frames of a multitouch touchpad into what a mouse would send: one finger moves, two scroll,
// a press or a short tap clicks (with two fingers the secondary button)
#ifndef _PD_TOUCHPAD_H
#define _PD_TOUCHPAD_H

#include <stdint.h>

enum {
	kPDTouchpadLeft = 1,
	kPDTouchpadRight = 2,
	kPDTouchpadWidth = 1400,        // pointer pixels for a slow swipe across the whole pad
	kPDTouchpadNotch = 40,          // such pixels to a wheel step
	kPDTouchpadTapTravel = 24,      // such pixels a tap may slide
	kPDTouchpadTapTime = 180,       // ms
	kPDTouchpadJump = 5,            // a finger that moves over 1/5 of the width in one frame is another one
};

struct PDTouchpadFrame {
	uint32_t fingers;
	int32_t x, y;                   // the fingers' mean position in the pad's units
	int32_t width;                  // the pad's width in the same units
	bool pressed;
	uint64_t ms;
};

struct PDTouchpadMotion {
	int32_t dx, dy, wheel;
	uint32_t buttons;
	uint32_t tap;                   // a button to press and release after the motion
};

// all zero is the state of an untouched pad
struct PDTouchpad {
	uint32_t fingers, most, buttons;
	int32_t x, y, restX, restY, restWheel, travel;
	uint64_t since;
	bool clicked;

	// whole steps of pixels/per out of a movement in pad units, the rest is kept for the next frame
	static int32_t step(int32_t *rest, int64_t moved, int32_t width, int32_t per)
	{
		int64_t total = *rest + moved * kPDTouchpadWidth, unit = (int64_t)width * per;
		int32_t out = (int32_t)(total / unit);

		*rest = (int32_t)(total - out * unit);
		return out;
	}

	static int32_t distance(int32_t a, int32_t b) { return a > b ? a - b : b - a; }

	PDTouchpadMotion frame(const PDTouchpadFrame &f)
	{
		PDTouchpadMotion m = {};
		uint32_t before = fingers;

		if (f.width <= 0) return m;
		if (f.fingers && !before) {
			since = f.ms;
			most = 0;
			travel = 0;
			clicked = false;
		}
		if (f.fingers != before || distance(f.x, x) > f.width / kPDTouchpadJump ||
		    distance(f.y, y) > f.width / kPDTouchpadJump) {
			restX = restY = restWheel = 0;
		} else if (f.fingers) {
			travel += distance(f.x, x) + distance(f.y, y);
			if (f.fingers == 1 || f.pressed) {      // a second finger may hold the button
				m.dx = step(&restX, (int64_t)f.x - x, f.width, 1);
				m.dy = step(&restY, (int64_t)f.y - y, f.width, 1);
			} else if (f.fingers == 2) {
				m.wheel = step(&restWheel, (int64_t)f.y - y, f.width, kPDTouchpadNotch);
			}
		}
		fingers = f.fingers;
		if (f.fingers) {
			x = f.x;
			y = f.y;
			if (f.fingers > most) most = f.fingers;
		}
		if (f.pressed) {
			clicked = true;
			// the button stays the one that was pressed until it is let go
			if (!buttons) buttons = f.fingers >= 2 ? kPDTouchpadRight : kPDTouchpadLeft;
		} else {
			buttons = 0;
		}
		m.buttons = buttons;
		if (!f.fingers && before && !clicked && f.ms - since <= kPDTouchpadTapTime &&
		    (int64_t)travel * kPDTouchpadWidth <= (int64_t)f.width * kPDTouchpadTapTravel)
			m.tap = most >= 2 ? kPDTouchpadRight : kPDTouchpadLeft;
		return m;
	}
};

#endif
