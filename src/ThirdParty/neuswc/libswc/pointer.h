/* swc: libswc/pointer.h
 *
 * Copyright (c) 2013, 2014 Michael Forney
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#ifndef SWC_POINTER_H
#define SWC_POINTER_H

#include "input.h"
#include "view.h"

#include <pixman.h>
#include <wayland-server.h>

struct button {
	struct press press;
	struct pointer_handler *handler;
	// a move, a resize or a drag has it, only the first one gets it
	bool taken;
};

struct pointer_handler {
	bool (*motion)(struct pointer_handler *handler, uint32_t time, wl_fixed_t x,
	               wl_fixed_t y);
	bool (*button)(struct pointer_handler *handler, uint32_t time,
	               struct button *button, uint32_t state);
	bool (*axis)(struct pointer_handler *handler, uint32_t time,
	             enum wl_pointer_axis axis, enum wl_pointer_axis_source source,
	             wl_fixed_t value, int value120);
	void (*frame)(struct pointer_handler *handler);

	int pending;
	struct wl_list link;
};

struct pointer {
	struct input_focus focus;
	struct input_focus_handler focus_handler;

	struct {
		struct view view;
		struct surface *surface;
		struct wl_listener destroy_listener;
		// what is shown, the image itself or its enlarged copy
		struct wld_buffer *buffer;
		struct wld_buffer *image, *enlarged;
		float scale;
		// where the owner of the image put it, before enlarging
		struct {
			int32_t x, y;
		} image_hotspot;

		/* Used for cursors set with pointer_set_cursor */
		struct wld_buffer *internal_buffer;

		struct {
			int32_t x, y;
		} hotspot;
	} cursor;

	struct wl_array buttons;
	struct wl_list handlers;
	struct pointer_handler client_handler;
	enum wl_pointer_axis_source client_axis_source;

	wl_fixed_t x, y;
	pixman_region32_t region;

	// where an absolute device last pointed, its deltas stay real while the cursor is locked
	wl_fixed_t device_x, device_y;
	bool device_valid;

	// the newest motion for a focused client that is not reading, only the last position matters to it
	struct {
		bool held;
		uint32_t time;
		wl_fixed_t x, y;
		struct wl_event_source *timer;
	} motion;
};

bool
pointer_initialize(struct pointer *pointer);
void
pointer_finalize(struct pointer *pointer);
void
pointer_set_focus(struct pointer *pointer, struct compositor_view *view);
void
pointer_set_region(struct pointer *pointer, pixman_region32_t *region);
void
pointer_set_cursor(struct pointer *pointer, uint32_t id);
// 1 is the size of the images, up to 4
void
pointer_set_scale(struct pointer *pointer, float scale);
// gives the hardware cursor its image again
void
pointer_refresh_cursor(struct pointer *pointer);
// the arrow's pixels, 32 bit ARGB with the alpha multiplied in
const uint32_t *
pointer_arrow(uint32_t *width, uint32_t *height, int32_t *hotspot_x, int32_t *hotspot_y);
// the resize cursor for these window edges, the arrow for none
void
pointer_set_edge_cursor(struct pointer *pointer, uint32_t edges);

struct button *
pointer_get_button(struct pointer *pointer, uint32_t serial);

struct wl_resource *
pointer_bind(struct pointer *pointer, struct wl_client *client,
             uint32_t version, uint32_t id);
void
pointer_handle_button(struct pointer *pointer, uint32_t time, uint32_t button,
                      uint32_t state);
void
pointer_handle_axis(struct pointer *pointer, uint32_t time,
                    enum wl_pointer_axis axis,
                    enum wl_pointer_axis_source source, wl_fixed_t value,
                    int value120);
void
pointer_handle_relative_motion(struct pointer *pointer, uint32_t time,
                               wl_fixed_t dx, wl_fixed_t dy);
void
pointer_handle_absolute_motion(struct pointer *pointer, uint32_t time,
                               wl_fixed_t x, wl_fixed_t y);
void
pointer_handle_frame(struct pointer *pointer);

// holds motion back while the focused client leaves its socket full, so that motion cannot use up its buffer
bool
pointer_hold_motion(struct pointer *pointer);
// what was held, sent before any event that must come after it
void
pointer_send_held_motion(struct pointer *pointer);
void
pointer_warp(struct pointer *pointer, wl_fixed_t x, wl_fixed_t y);

#endif
