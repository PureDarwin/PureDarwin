// accessibility.h - the accessibility settings the compositor follows, its zoom keys and the help with typing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT

#ifndef SWC_ACCESSIBILITY_H
#define SWC_ACCESSIBILITY_H

#include <stdbool.h>
#include <stdint.h>

// the notification's state, Settings and the menu bar write it: flags in the low byte, then 0 for the usual value of
// the pointer size in tenths (8 bits), the slow keys delay in 10 ms (8 bits), the key repeat in keys per second with
// 255 for none (8 bits) and the ms before it starts (16 bits)
#define ACCESSIBILITY_NOTIFICATION "org.puredarwin.WindowServer.accessibility"
#define ACCESSIBILITY_ZOOM_KEYS 0x1
#define ACCESSIBILITY_REDUCE_MOTION 0x2
#define ACCESSIBILITY_REDUCE_TRANSPARENCY 0x4
#define ACCESSIBILITY_INCREASE_CONTRAST 0x8
#define ACCESSIBILITY_STICKY_KEYS 0x10
#define ACCESSIBILITY_SLOW_KEYS 0x20
#define ACCESSIBILITY_KEYBOARD_NAVIGATION 0x40
// two bits each for control, option, shift and command: 1 waits for the next key, 2 stays down
#define ACCESSIBILITY_STICKY_NOTIFICATION "org.puredarwin.WindowServer.stickykeys"

bool
accessibility_has(uint32_t flag);
// a key of the real keyboard, which slow and sticky keys may hold back or keep down
void
accessibility_handle_key(uint32_t time, uint32_t key, uint32_t key_state);
// a click uses up a modifier that waits for the next key
void
accessibility_button_released(uint32_t time);
// lets go of every key held back or kept down
void
accessibility_reset_keys(void);
// after the seat exists, its keyboard gets the zoom keys
void
accessibility_initialize(void);

#endif
