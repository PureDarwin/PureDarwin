// accessibility.c - the accessibility settings the compositor follows, its zoom keys and the help with typing
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT

#include "accessibility.h"

#include "compositor.h"
#include "internal.h"
#include "keyboard.h"
#include "pointer.h"
#include "seat.h"
#include "swc.h"
#include "util.h"

#include <fcntl.h>
#if __has_include(<notify.h>)
#include <notify.h>
#else
// libSystem exports notify(3) but this sdk does not ship its header
#define NOTIFY_STATUS_OK 0
uint32_t notify_register_file_descriptor(const char *name, int *notify_fd, int flags, int *out_token);
uint32_t notify_get_state(int token, uint64_t *state64);
uint32_t notify_set_state(int token, uint64_t state64);
uint32_t notify_register_check(const char *name, int *out_token);
uint32_t notify_post(const char *name);
#endif
#include <unistd.h>
#include <xkbcommon/xkbcommon-keysyms.h>
#include <xkbcommon/xkbcommon.h>

static int state_token = -1;
static uint64_t state;

// the steps of the zoom keys, whole factors keep every pixel the same size
static const float zoom_steps[] = { 1, 1.25f, 1.5f, 2, 2.5f, 3, 4, 5, 6, 8, 10 };
// what the toggle goes back to
static float zoom_last = 2;
static int zoom_direction;
static struct wl_event_source *zoom_repeat;

bool
accessibility_has(uint32_t flag)
{
	return (state & flag) != 0;
}

static void
zoom_step(int direction)
{
	float now = swc_get_zoom(), next = now;

	if (direction > 0) {
		for (unsigned i = 0; i < ARRAY_LENGTH(zoom_steps) && next <= now; i++)
			next = zoom_steps[i];
	} else {
		for (int i = ARRAY_LENGTH(zoom_steps) - 1; i >= 0 && next >= now; i--)
			next = zoom_steps[i];
	}
	if (next != 1)
		zoom_last = next;
	swc_set_zoom(next);
}

// a held key steps again, at a pace the eye can follow
static int
handle_zoom_repeat(void *data)
{
	if (zoom_direction) {
		zoom_step(zoom_direction);
		wl_event_source_timer_update(zoom_repeat, 150);
	}
	return 0;
}

// 1 and -1 zoom in and out, 8 toggles, 0 is another key
static int
zoom_key(struct xkb *xkb, uint32_t key)
{
	xkb_layout_index_t layout = xkb_state_key_get_layout(xkb->state, XKB_KEY(key));

	for (xkb_level_index_t level = 0; level < 2; level++) {
		const xkb_keysym_t *syms;

		if (xkb_keymap_key_get_syms_by_level(xkb->keymap.map, XKB_KEY(key), layout, level, &syms) < 1)
			continue;
		// a french keyboard has its digits on shift
		if (syms[0] == XKB_KEY_8)
			return 8;
		if (level > 0)
			continue;
		if (syms[0] == XKB_KEY_equal || syms[0] == XKB_KEY_plus || syms[0] == XKB_KEY_KP_Add)
			return 1;
		if (syms[0] == XKB_KEY_minus || syms[0] == XKB_KEY_KP_Subtract)
			return -1;
	}
	return 0;
}

// Option-Command-8 toggles the zoom, Option-Command with = and - changes it, only once Settings turned them on
static bool
handle_key(struct keyboard *keyboard, uint32_t time, struct key *key, uint32_t key_state)
{
	int what;

	if (key_state == WL_KEYBOARD_KEY_STATE_RELEASED) {
		zoom_direction = 0;
		return true;
	}
	// Control-F2 and Control-F3 work the menu bar and the Dock, which wait for these
	if (accessibility_has(ACCESSIBILITY_KEYBOARD_NAVIGATION) && keyboard->modifiers == SWC_MOD_CTRL &&
	    (key->press.value == 60 || key->press.value == 61)) {
		notify_post(key->press.value == 60 ? "org.puredarwin.MenuBar.keyboard" : "org.puredarwin.Dock.keyboard");
		return true;
	}
	if (!accessibility_has(ACCESSIBILITY_ZOOM_KEYS) || keyboard->modifiers != (SWC_MOD_LOGO | SWC_MOD_ALT))
		return false;
	what = zoom_key(&keyboard->xkb, key->press.value);
	if (what == 0)
		return false;
	if (what == 8) {
		swc_set_zoom(swc_get_zoom() == 1 ? zoom_last : 1);
		return true;
	}
	zoom_step(what);
	zoom_direction = what;
	if (!zoom_repeat)
		zoom_repeat = wl_event_loop_add_timer(swc.event_loop, &handle_zoom_repeat, NULL);
	if (zoom_repeat)
		wl_event_source_timer_update(zoom_repeat, 400);
	return true;
}

static struct keyboard_handler key_handler = {
	.key = handle_key,
};

// sticky keys: a modifier tapped alone stays down for the next key, tapped twice until it is tapped again
static struct {
	uint32_t code;
	// which of control, option, shift and command it is
	unsigned kind;
	enum { MODIFIER_UP, MODIFIER_HELD, MODIFIER_LATCHED, MODIFIER_LOCKED } mode;
	// under a finger now, and no other key was pressed since
	bool pressed, alone;
} modifiers[] = {
	{ 29, 0 }, { 97, 0 }, { 56, 1 }, { 100, 1 }, { 42, 2 }, { 54, 2 }, { 125, 3 }, { 126, 3 },
};
// a key was pressed with the latched modifiers, so they go up with it
static bool latch_used;
static int sticky_token = -1;

static void
publish_sticky(void)
{
	static uint64_t shown;
	uint64_t now = 0;

	for (unsigned i = 0; i < ARRAY_LENGTH(modifiers); i++) {
		uint64_t mode = modifiers[i].mode == MODIFIER_LOCKED ? 2 : modifiers[i].mode == MODIFIER_LATCHED ? 1 : 0;
		unsigned shift = modifiers[i].kind * 2;

		if (mode > (now >> shift & 3))
			now = (now & ~(3ull << shift)) | mode << shift;
	}
	if (now == shown)
		return;
	if (sticky_token < 0 && notify_register_check(ACCESSIBILITY_STICKY_NOTIFICATION, &sticky_token) != NOTIFY_STATUS_OK) {
		sticky_token = -1;
		return;
	}
	shown = now;
	notify_set_state(sticky_token, now);
	notify_post(ACCESSIBILITY_STICKY_NOTIFICATION);
}

static void
modifier_up(unsigned i, uint32_t time)
{
	modifiers[i].mode = MODIFIER_UP;
	keyboard_handle_key(swc.seat->keyboard, time, modifiers[i].code, WL_KEYBOARD_KEY_STATE_RELEASED);
}

// one under a finger goes up with the finger
static void
release_latched(uint32_t time)
{
	latch_used = false;
	for (unsigned i = 0; i < ARRAY_LENGTH(modifiers); i++) {
		if (modifiers[i].mode != MODIFIER_LATCHED)
			continue;
		if (modifiers[i].pressed)
			modifiers[i].mode = MODIFIER_HELD;
		else
			modifier_up(i, time);
	}
	publish_sticky();
}

static void
sticky_key(uint32_t time, uint32_t key, uint32_t key_state)
{
	bool down = key_state == WL_KEYBOARD_KEY_STATE_PRESSED;
	unsigned i = 0;

	while (i < ARRAY_LENGTH(modifiers) && modifiers[i].code != key)
		i++;
	if (!accessibility_has(ACCESSIBILITY_STICKY_KEYS)) {
		keyboard_handle_key(swc.seat->keyboard, time, key, key_state);
		return;
	}
	if (i == ARRAY_LENGTH(modifiers)) {
		// a second key pressed before the first is up is no longer the next one
		if (down && latch_used)
			release_latched(time);
		keyboard_handle_key(swc.seat->keyboard, time, key, key_state);
		if (!down) {
			if (latch_used)
				release_latched(time);
			return;
		}
		for (i = 0; i < ARRAY_LENGTH(modifiers); i++) {
			modifiers[i].alone = false;
			latch_used |= modifiers[i].mode == MODIFIER_LATCHED;
		}
		return;
	}
	if (down) {
		if (modifiers[i].pressed)
			return;
		modifiers[i].pressed = modifiers[i].alone = true;
		if (modifiers[i].mode == MODIFIER_UP) {
			modifiers[i].mode = MODIFIER_HELD;
			keyboard_handle_key(swc.seat->keyboard, time, key, key_state);
		}
		return;
	}
	modifiers[i].pressed = false;
	if (modifiers[i].mode == MODIFIER_HELD && modifiers[i].alone)
		modifiers[i].mode = MODIFIER_LATCHED;
	else if (modifiers[i].mode == MODIFIER_LATCHED && modifiers[i].alone)
		modifiers[i].mode = MODIFIER_LOCKED;
	else if (modifiers[i].mode != MODIFIER_LOCKED || modifiers[i].alone)
		modifier_up(i, time);
	publish_sticky();
}

// slow keys: a key counts once it was held for a while, a shorter touch never happened
static struct {
	uint32_t key, due;
} waiting[8];
static unsigned waiting_count;
static struct wl_event_source *slow_timer;

// under a finger and counted already, so another press is the keyboard repeating by itself
static bool
already_down(uint32_t key)
{
	struct key *down;

	for (unsigned i = 0; i < ARRAY_LENGTH(modifiers) && accessibility_has(ACCESSIBILITY_STICKY_KEYS); i++) {
		if (modifiers[i].code == key)
			return modifiers[i].pressed;
	}
	wl_array_for_each(down, &swc.seat->keyboard->keys)
	{
		if (down->press.value == key)
			return true;
	}
	return false;
}

static void
wait_for_slow(uint32_t now)
{
	int32_t next = INT32_MAX;

	for (unsigned i = 0; i < waiting_count; i++)
		next = MIN(next, MAX(1, (int32_t)(waiting[i].due - now)));
	if (slow_timer)
		wl_event_source_timer_update(slow_timer, waiting_count ? next : 0);
}

static void
stop_waiting(unsigned i)
{
	waiting_count--;
	for (; i < waiting_count; i++)
		waiting[i] = waiting[i + 1];
}

static int
handle_slow(void *data)
{
	uint32_t now = get_time();

	for (unsigned i = 0; i < waiting_count;) {
		uint32_t key = waiting[i].key;

		if ((int32_t)(waiting[i].due - now) > 0) {
			i++;
			continue;
		}
		stop_waiting(i);
		sticky_key(now, key, WL_KEYBOARD_KEY_STATE_PRESSED);
	}
	wait_for_slow(now);
	return 0;
}

void
accessibility_handle_key(uint32_t time, uint32_t key, uint32_t key_state)
{
	uint32_t delay = (state >> 16 & 0xff) * 10;
	unsigned i = 0;

	while (i < waiting_count && waiting[i].key != key)
		i++;
	if (i < waiting_count) {
		if (key_state == WL_KEYBOARD_KEY_STATE_RELEASED) {
			stop_waiting(i);
			wait_for_slow(time);
		}
		return;
	}
	if (key_state == WL_KEYBOARD_KEY_STATE_RELEASED || !accessibility_has(ACCESSIBILITY_SLOW_KEYS)) {
		sticky_key(time, key, key_state);
		return;
	}
	if (already_down(key))
		return;
	if (!slow_timer)
		slow_timer = wl_event_loop_add_timer(swc.event_loop, &handle_slow, NULL);
	if (!slow_timer || waiting_count == ARRAY_LENGTH(waiting))
		return;
	waiting[waiting_count].key = key;
	waiting[waiting_count++].due = time + (delay ? delay : 250);
	wait_for_slow(time);
}

void
accessibility_button_released(uint32_t time)
{
	for (unsigned i = 0; i < ARRAY_LENGTH(modifiers); i++)
		modifiers[i].alone = false;
	release_latched(time);
}

void
accessibility_reset_keys(void)
{
	uint32_t time = get_time();

	waiting_count = 0;
	wait_for_slow(time);
	latch_used = false;
	for (unsigned i = 0; i < ARRAY_LENGTH(modifiers); i++) {
		if (modifiers[i].mode != MODIFIER_UP)
			modifier_up(i, time);
		modifiers[i].pressed = false;
	}
	publish_sticky();
}

// what is in the state beside the flags
static void
apply_values(void)
{
	uint32_t size = state >> 8 & 0xff, rate = state >> 24 & 0xff, delay = state >> 32 & 0xffff;
	static int32_t usual_rate, usual_delay;

	if (usual_delay == 0) {
		usual_rate = swc_repeat_rate;
		usual_delay = swc_repeat_delay;
	}
	pointer_set_scale(swc.seat->pointer, size ? size / 10.0f : 1);
	keyboard_set_repeat(swc.seat->keyboard, rate == 255 ? 0 : rate ? (int32_t)rate : usual_rate,
	                    delay ? (int32_t)delay : usual_delay);
}

static int
handle_state(int fd, uint32_t mask, void *data)
{
	uint64_t old = state;
	int token;

	while (read(fd, &token, sizeof(token)) == sizeof(token))
		;
	if (notify_get_state(state_token, &state) != NOTIFY_STATUS_OK || state == old)
		return 0;
	// without its keys there would be no way back
	if (!accessibility_has(ACCESSIBILITY_ZOOM_KEYS)) {
		zoom_direction = 0;
		swc_set_zoom(1);
	}
	if ((old ^ state) & (ACCESSIBILITY_STICKY_KEYS | ACCESSIBILITY_SLOW_KEYS))
		accessibility_reset_keys();
	apply_values();
	compositor_damage_all();
	return 0;
}

void
accessibility_initialize(void)
{
	int fd;

	wl_list_insert(&swc.seat->keyboard->handlers, &key_handler.link);
	if (notify_register_file_descriptor(ACCESSIBILITY_NOTIFICATION, &fd, 0, &state_token) != NOTIFY_STATUS_OK)
		return;
	// the handler drains every queued token, so a blocking read would stall the event loop on the last one
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	notify_get_state(state_token, &state);
	apply_values();
	wl_event_loop_add_fd(swc.event_loop, fd, WL_EVENT_READABLE, &handle_state, NULL);
}
