/* swc: libswc/window.h
 *
 * Copyright (c) 2013 Michael Forney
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

#ifndef SWC_WINDOW_H
#define SWC_WINDOW_H

#include "pointer.h"
#include "swc.h"

#include <stdint.h>
#include <sys/types.h>
#include <wayland-server.h>

struct window_pointer_interaction {
	bool active;
	uint32_t serial;
	struct pointer_handler handler, *original_handler;
};

enum window_mode {
	WINDOW_MODE_STACKED,
	WINDOW_MODE_TILED,
	WINDOW_MODE_FULLSCREEN,
};

struct window {
	struct swc_window base;
	const struct window_impl *impl;
	const struct swc_window_handler *handler;
	void *handler_data;

	struct compositor_view *view;
	struct view_handler view_handler;
	bool managed;
	// whether the surface had a buffer at the last attach, a hidden window drops it
	bool has_buffer;
	unsigned mode;

	struct {
		struct swc_rectangle geom;
		unsigned mode;
	} prev;

	struct {
		struct window_pointer_interaction interaction;
		struct {
			int32_t x, y;
		} offset;

		bool pending;
		int32_t x, y;
		uint32_t last_time;
	} move;

	struct {
		struct window_pointer_interaction interaction;
		struct {
			int32_t x, y;
		} offset;
		// the right and bottom edges, fixed while a left or top edge is dragged
		int32_t anchor_right, anchor_bottom;
		uint32_t edges;
		uint32_t last_time;
		// a configure sent by the drag is not acknowledged yet, its buffer keeps the anchors after the release
		bool settling;
		uint32_t settle_width, settle_height;
	} resize;

	struct {
		bool pending, acknowledged;
		uint32_t width, height;
	} configure;

	// a client that asked for server side decorations gets a title strip from the decorator
	struct {
		bool wanted;
		// known to the decorator, which puts the window's program in the Dock, with a strip or without
		bool listed;
		uint32_t id;
		// when the decorator last heard of its state, and whether that has changed since
		uint32_t told;
		bool changed;
		struct wl_list link;
		uint32_t height, button_y, button_size, close_x, mini_x, zoom_x;
		bool zoomed;
		struct swc_rectangle unzoomed;
	} frame;

	// hidden by its button, the Dock opens it again
	bool minimized;
	// a dialog its parent waits for
	bool modal;
	// the program when that is not the Wayland client, as with X11 windows
	pid_t pid;
	// a terminal changes size by whole characters, counted from the base size
	struct {
		uint32_t width, height, base_width, base_height;
	} step;
	// not premultiplied ARGB
	struct {
		uint32_t *data, width, height;
	} icon;
};

struct window_impl {
	void (*move)(struct window *window, int32_t x, int32_t y);
	void (*configure)(struct window *window, uint32_t width, uint32_t height);
	void (*focus)(struct window *window);
	void (*unfocus)(struct window *window);
	void (*close)(struct window *window);
	void (*set_mode)(struct window *window, enum window_mode mode);
	void (*minimized)(struct window *window, bool minimized);
};

extern struct wl_listener window_enter_listener;
void window_clicked(struct window *window);

bool
window_initialize(struct window *window, const struct window_impl *impl,
                  struct surface *surface);
void
window_finalize(struct window *window);
void
window_manage(struct window *window);
void
window_unmanage(struct window *window);
void
window_set_title(struct window *window, const char *title, size_t length);
void
window_set_app_id(struct window *window, const char *app_id);
void
window_set_parent(struct window *window, struct window *parent);
void
window_set_minimized(struct window *window, bool minimized);
// opens it if it is minimised, and brings it to the front
void
window_activate(struct window *window);
void
window_set_icon(struct window *window, const uint32_t *argb, uint32_t width, uint32_t height);
void
window_begin_move(struct window *window, struct button *button);
void
window_begin_resize(struct window *window, uint32_t edges,
                    struct button *button);

#endif
