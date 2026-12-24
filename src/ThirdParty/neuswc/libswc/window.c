/* swc: libswc/window.c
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

#include "pd_decoration.h"
#include "window.h"
#include "compositor.h"
#include "event.h"
#include "internal.h"
#include "keyboard.h"
#include "screen.h"
#include "seat.h"
#include "surface.h"
#include "swc.h"
#include "util.h"
#include "view.h"

#include <stdlib.h>
#include <string.h>
#include <sys/types.h>

#define INTERNAL(w) ((struct window *)(w))

static const uint32_t def_motion_throttle_ms = 16;

static const struct swc_window_handler null_handler;

static bool
should_throttle_motion(uint32_t throttle_ms, uint32_t *last_time, uint32_t time)
{
	if (!throttle_ms) {
		return false;
	}

	if (*last_time && time - *last_time < throttle_ms) {
		return true;
	}

	*last_time = time;
	return false;
}

static uint32_t
clamp_dimension(int32_t value, uint32_t min, uint32_t max)
{
	if (value < 0) {
		value = 0;
	}

	if (min && value < min) {
		value = min;
	}

	if (max) {
		if (min && max < min) {
			max = min;
		}

		if (value > max) {
			value = max;
		}
	}

	if (value > UINT32_MAX) {
		value = UINT32_MAX;
	}

	return value;
}

static void
clamp_window_size(const struct window *window, uint32_t *width,
                  uint32_t *height)
{
	*width =
	    clamp_dimension(*width, window->base.min_width, window->base.max_width);
	*height = clamp_dimension(*height, window->base.min_height,
	                          window->base.max_height);
	if (window->mode != WINDOW_MODE_STACKED)
		return;
	if (window->step.width > 1 && *width > window->step.base_width)
		*width -= (*width - window->step.base_width) % window->step.width;
	if (window->step.height > 1 && *height > window->step.base_height)
		*height -= (*height - window->step.base_height) % window->step.height;
}

static void
handle_window_enter(struct wl_listener *listener, void *data)
{
	struct event *event = data;
	struct input_focus_event_data *event_data = event->data;
	struct window *window;

	if (event->type != INPUT_FOCUS_EVENT_CHANGED) {
		return;
	}

	if (!event_data->new || !(window = event_data->new->window)) {
		return;
	}

	if (window->handler->entered) {
		window->handler->entered(window->handler_data);
	}
}

struct wl_listener window_enter_listener = {
    .notify = handle_window_enter,
};

// click to focus, as on macOS: a press on a window hands it to the manager to focus
void
window_clicked(struct window *window)
{
	if (window && window->handler->entered)
		window->handler->entered(window->handler_data);
	if (window)
		pd_decoration_window_pressed(window);
}

void
window_set_minimized(struct window *window, bool minimized)
{
	if (window->minimized == minimized)
		return;
	window->minimized = minimized;
	if (minimized)
		compositor_view_hide(window->view);
	else
		compositor_view_show(window->view);
	if (window->impl->minimized)
		window->impl->minimized(window, minimized);
	if (window->handler->minimized)
		window->handler->minimized(window->handler_data, minimized);
	pd_decoration_window_changed(window);
}

void
window_activate(struct window *window)
{
	window_set_minimized(window, false);
	window_clicked(window);
	raise_window(window->view);
}

void
window_set_icon(struct window *window, const uint32_t *argb, uint32_t width, uint32_t height)
{
	size_t size = (size_t)width * height * sizeof(*argb);
	uint32_t *data = malloc(size);

	if (!data)
		return;
	memcpy(data, argb, size);
	free(window->icon.data);
	window->icon.data = data;
	window->icon.width = width;
	window->icon.height = height;
	pd_decoration_window_icon(window);
}

static bool
begin_interaction(struct window_pointer_interaction *interaction,
                  struct button *button)
{
	if (button) {
		// a second one would keep the handler of the first, which can go away before the release
		if (button->taken || !button->handler)
			return false;
		button->taken = true;
		/* Store the serial of the button press so we are able to cancel the
		 * interaction if the window changes from stacked mode. */
		interaction->serial = button->press.serial;
		interaction->original_handler = button->handler;
		button->handler = &interaction->handler;
	} else {
		interaction->original_handler = NULL;
	}

	interaction->active = true;
	wl_list_insert(&swc.seat->pointer->handlers, &interaction->handler.link);
	return true;
}

static void
end_interaction(struct window_pointer_interaction *interaction,
                struct button *button)
{
	if (!interaction->active) {
		return;
	}

	if (interaction->original_handler) {
		bool held = !button;

		if (!button) {
			button = pointer_get_button(swc.seat->pointer, interaction->serial);

			if (!button) {
				WARNING("No button with serial %u\n", interaction->serial);
				goto remove;
			}
		}

		interaction->original_handler->button(interaction->original_handler,
		                                      get_time(), button,
		                                      WL_POINTER_BUTTON_STATE_RELEASED);
		// ended while the button is still down, its later release must not reach this handler
		if (held && button->handler == &interaction->handler)
			button->handler = NULL;
	}

remove:
	interaction->active = false;
	wl_list_remove(&interaction->handler.link);
}

static void
flush(struct window *window)
{
	if (window->move.pending) {
		if (window->impl->move) {
			window->impl->move(window, window->move.x, window->move.y);
		}

		view_move(&window->view->base, window->move.x, window->move.y);
		window->move.pending = false;
	}
}

EXPORT void
swc_window_set_handler(struct swc_window *base,
                       const struct swc_window_handler *handler, void *data)
{
	struct window *window = INTERNAL(base);

	window->handler = handler;
	window->handler_data = data;
}

EXPORT void
swc_window_close(struct swc_window *base)
{
	struct window *window = INTERNAL(base);

	if (window->impl->close) {
		window->impl->close(window);
	}
}

EXPORT void
swc_window_show(struct swc_window *window)
{
	compositor_view_show(INTERNAL(window)->view);
}

EXPORT void
swc_window_hide(struct swc_window *window)
{
	compositor_view_hide(INTERNAL(window)->view);
}

EXPORT void
swc_window_focus(struct swc_window *base)
{
	struct window *window = INTERNAL(base);
	struct compositor_view *new = window ? window->view : NULL,
	                       *old = swc.seat->keyboard->focus.view;

	if (new == old) {
		return;
	}

	/* Focus the new window before unfocusing the old one in case both are X11
	 * windows so the xwl_window implementation can handle this transition
	 * correctly. */
	if (window && window->impl->focus) {
		window->impl->focus(window);
	}
	if (old && old->window && old->window->impl->unfocus) {
		old->window->impl->unfocus(old->window);
	}

	keyboard_set_focus(swc.seat->keyboard, new);
}

EXPORT void
swc_window_raise(struct swc_window *base)
{
	struct compositor_view *view = INTERNAL(base)->view;

	compositor_view_set_stack_layer(view, view->stack_layer, true);
}

EXPORT void
swc_window_set_stacked(struct swc_window *base)
{
	struct window *window = INTERNAL(base);

	flush(window);
	window->configure.pending = false;
	window->configure.width = 0;
	window->configure.height = 0;
	if (window->impl->set_mode) {
		window->impl->set_mode(window, WINDOW_MODE_STACKED);
	}
	window->mode = WINDOW_MODE_STACKED;
}

EXPORT void
swc_window_set_tiled(struct swc_window *base)
{
	struct window *window = INTERNAL(base);

	end_interaction(&window->move.interaction, NULL);
	end_interaction(&window->resize.interaction, NULL);
	if (window->impl->set_mode) {
		window->impl->set_mode(window, WINDOW_MODE_TILED);
	}
	window->mode = WINDOW_MODE_TILED;
}

// set_mode's configure quotes configure.width and height, so the size goes in first and both
// configures carry the same fullscreen size, a repeated request changes nothing
EXPORT void
swc_window_set_fullscreen(struct swc_window *base, struct swc_screen *screen)
{
	struct window *window = INTERNAL(base);
	struct swc_rectangle geom;

	if (window->mode == WINDOW_MODE_FULLSCREEN)
		return;
	swc_window_get_geometry(base, &geom);
	window->prev.geom = geom;
	window->prev.mode = window->mode;
	window->configure.width = screen->geometry.width;
	window->configure.height = screen->geometry.height;
	if (window->impl->set_mode) {
		window->impl->set_mode(window, WINDOW_MODE_FULLSCREEN);
	}
	window->mode = WINDOW_MODE_FULLSCREEN;
	compositor_apply_window_style(window->view);
	pd_decoration_window_fullscreen(window);
	swc_window_set_geometry(base, &screen->geometry);
}

EXPORT void
swc_window_unset_fullscreen(struct swc_window *base)
{
	struct window *window = INTERNAL(base);

	if (window->mode != WINDOW_MODE_FULLSCREEN)
		return;
	window->configure.width = window->prev.geom.width;
	window->configure.height = window->prev.geom.height;
	if (window->impl->set_mode) {
		window->impl->set_mode(window, window->prev.mode);
	}
	window->mode = window->prev.mode;
	compositor_apply_window_style(window->view);
	pd_decoration_window_fullscreen(window);
	swc_window_set_geometry(base, &window->prev.geom);
}

EXPORT void
swc_window_set_position(struct swc_window *base, int32_t x, int32_t y)
{
	struct window *window = INTERNAL(base);
	struct swc_rectangle *geometry = &window->view->base.geometry;

	if (x == geometry->x && y == geometry->y) {
		window->move.pending = false;
		return;
	}

	window->move.x = x;
	window->move.y = y;
	window->move.pending = true;
	// a placement from the client or the window manager ends what is left of a resize
	window->resize.settling = false;

	/* If we don't have a configure pending, perform the move now. */
	if (!window->configure.pending) {
		flush(window);
	}
}

EXPORT void
swc_window_set_size(struct swc_window *base, uint32_t width, uint32_t height)
{
	struct window *window = INTERNAL(base);
	struct swc_rectangle *geom = &window->view->base.geometry;

	clamp_window_size(window, &width, &height);

	if ((window->configure.pending && width == window->configure.width &&
	     height == window->configure.height) ||
	    (!window->configure.pending && width == geom->width &&
	     height == geom->height)) {
		return;
	}

	window->impl->configure(window, width, height);

	if (window->mode == WINDOW_MODE_TILED || window->mode == WINDOW_MODE_FULLSCREEN) {
		window->configure.width = width;
		window->configure.height = height;
		window->configure.pending = true;
	}
}

EXPORT void
swc_window_set_geometry(struct swc_window *window,
                        const struct swc_rectangle *geometry)
{
	swc_window_set_size(window, geometry->width, geometry->height);
	swc_window_set_position(window, geometry->x, geometry->y);
}

EXPORT bool
swc_window_get_geometry(const struct swc_window *base,
                        struct swc_rectangle *geometry)
{
	struct window *window = INTERNAL((struct swc_window *)base);

	if (!window || !geometry) {
		return false;
	}

	*geometry = window->view->base.geometry;
	return true;
}

EXPORT void
swc_window_set_border(struct swc_window *window, uint32_t inner_border_color,
                      uint32_t inner_border_width, uint32_t outer_border_color,
                      uint32_t outer_border_width)
{
	struct compositor_view *view = INTERNAL(window)->view;

	compositor_view_set_border_color(view, outer_border_color,
	                                 inner_border_color);
	compositor_view_set_border_width(view, outer_border_width,
	                                 inner_border_width);
}

EXPORT void
swc_window_set_decor(struct swc_window *window, const struct swc_decor *decor)
{
	struct compositor_view *view = INTERNAL(window)->view;

	compositor_view_set_decor(view, decor);
}

EXPORT void
swc_window_begin_move(struct swc_window *window)
{
	window_begin_move(INTERNAL(window), NULL);
}

EXPORT void
swc_window_end_move(struct swc_window *window)
{
	end_interaction(&INTERNAL(window)->move.interaction, NULL);
}

EXPORT void
swc_window_begin_resize(struct swc_window *window, uint32_t edges)
{
	window_begin_resize(INTERNAL(window), edges, NULL);
}

EXPORT void
swc_window_end_resize(struct swc_window *window)
{
	end_interaction(&INTERNAL(window)->resize.interaction, NULL);
}

static bool
move_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t fx,
            wl_fixed_t fy)
{
	struct window *window =
	    wl_container_of(handler, window, move.interaction.handler);

	if (should_throttle_motion(window->base.motion_throttle_ms,
	                           &window->move.last_time, time)) {
		return true;
	}

	int32_t x = wl_fixed_to_int(fx) + window->move.offset.x,
	        y = wl_fixed_to_int(fy) + window->move.offset.y;
	struct screen *screen;

	// the title bar stays below the menu bar, where it can still be grabbed
	wl_list_for_each(screen, &swc.screens, link) {
		if (rectangle_contains_point(&screen->base.geometry, wl_fixed_to_int(fx), wl_fixed_to_int(fy))) {
			if (y < screen->base.usable_geometry.y)
				y = screen->base.usable_geometry.y;
			break;
		}
	}
	view_move(&window->view->base, x, y);
	return true;
}

static bool
resize_motion(struct pointer_handler *handler, uint32_t time, wl_fixed_t fx,
              wl_fixed_t fy)
{
	struct window *window =
	    wl_container_of(handler, window, resize.interaction.handler);
	const struct swc_rectangle *geometry = &window->view->base.geometry;
	uint32_t width = geometry->width, height = geometry->height;

	if (should_throttle_motion(window->base.motion_throttle_ms,
	                           &window->resize.last_time, time)) {
		return true;
	}

	// a dragged left or top edge is measured from the fixed opposite edge, not the moving origin,
	// which fed each step's growth back into the next and ran the window off the screen
	if (window->resize.edges & SWC_WINDOW_EDGE_LEFT) {
		int32_t w = window->resize.anchor_right -
		            (wl_fixed_to_int(fx) + window->resize.offset.x);
		width = w > 1 ? w : 1;
	} else if (window->resize.edges & SWC_WINDOW_EDGE_RIGHT) {
		width = wl_fixed_to_int(fx) + window->resize.offset.x - geometry->x;
	}

	if (window->resize.edges & SWC_WINDOW_EDGE_TOP) {
		int32_t h = window->resize.anchor_bottom -
		            (wl_fixed_to_int(fy) + window->resize.offset.y);
		height = h > 1 ? h : 1;
	} else if (window->resize.edges & SWC_WINDOW_EDGE_BOTTOM) {
		height = wl_fixed_to_int(fy) + window->resize.offset.y - geometry->y;
	}

	clamp_window_size(window, &width, &height);
	window->impl->configure(window, width, height);
	window->resize.settling = true;
	window->resize.settle_width = width;
	window->resize.settle_height = height;

	return true;
}

static bool
handle_button(struct pointer_handler *handler, uint32_t time,
              struct button *button, uint32_t state)
{
	struct window_pointer_interaction *interaction =
	    wl_container_of(handler, interaction, handler);

	if (state != WL_POINTER_BUTTON_STATE_RELEASED ||
	    !interaction->original_handler) {
		return false;
	}

	end_interaction(interaction, button);
	return true;
}

static void
handle_attach(struct view_handler *handler)
{
	struct window *window = wl_container_of(handler, window, view_handler);
	bool has_buffer = window->view->base.buffer != NULL;

	if (window->configure.acknowledged) {
		flush(window);
		// the drag's last size has landed and handle_resize placed it, an older answer can still follow the ack
		if (window->view->base.geometry.width == window->resize.settle_width &&
		    window->view->base.geometry.height == window->resize.settle_height)
			window->resize.settling = false;
	}
	window->configure.pending = false;
	if (has_buffer == window->has_buffer)
		return;
	window->has_buffer = has_buffer;
	if (!has_buffer && window->handler->unmapped)
		window->handler->unmapped(window->handler_data);
	else if (has_buffer && window->handler->mapped)
		window->handler->mapped(window->handler_data);
	if (has_buffer)
		pd_decoration_window_mapped(window);
	else
		pd_decoration_window_unmapped(window);
}

static void
handle_resize(struct view_handler *handler, uint32_t old_width,
              uint32_t old_height)
{
	struct window *window = wl_container_of(handler, window, view_handler);

	// the strip is redrawn at the new width
	if (window->view->base.geometry.width != old_width)
		pd_decoration_window_changed(window);
	// the client can answer the drag's last configures after the button is up, those sizes keep the anchors too
	if ((window->resize.interaction.active || window->resize.settling) &&
	    window->mode == WINDOW_MODE_STACKED &&
	    window->resize.edges & (SWC_WINDOW_EDGE_TOP | SWC_WINDOW_EDGE_LEFT)) {
		const struct swc_rectangle *geometry = &window->view->base.geometry;
		int32_t x = geometry->x, y = geometry->y;

		// keep the opposite edges where the drag started, whatever size the client chose
		if (window->resize.edges & SWC_WINDOW_EDGE_LEFT) {
			x = window->resize.anchor_right - (int32_t)geometry->width;
		}
		if (window->resize.edges & SWC_WINDOW_EDGE_TOP) {
			y = window->resize.anchor_bottom - (int32_t)geometry->height;
		}

		view_move(&window->view->base, x, y);
	}
}

static const struct view_handler_impl view_handler_impl = {
    .attach = handle_attach,
    .resize = handle_resize,
};

bool
window_initialize(struct window *window, const struct window_impl *impl,
                  struct surface *surface)
{
	DEBUG("Initializing window, %p\n", window);

	window->base.title = NULL;
	window->base.app_id = NULL;
	window->base.parent = NULL;

	if (surface->view) {
		window->view = compositor_view(surface->view);
		if (!window->view || window->view->window) {
			return false;
		}
	} else {
		if (!(window->view = compositor_create_view(surface))) {
			return false;
		}
	}

	window->impl = impl;
	window->handler = &null_handler;
	window->has_buffer = false;
	window->view_handler.impl = &view_handler_impl;
	window->view->window = window;
	compositor_apply_window_style(window->view);
	window->base.motion_throttle_ms = def_motion_throttle_ms;
	window->base.min_width = 0;
	window->base.min_height = 0;
	window->base.max_width = 0;
	window->base.max_height = 0;
	window->managed = false;
	window->frame.wanted = false;
	window->frame.listed = false;
	window->base.no_focus = false;
	window->minimized = false;
	window->modal = false;
	window->pid = 0;
	memset(&window->step, 0, sizeof(window->step));
	memset(&window->icon, 0, sizeof(window->icon));
	window->frame.height = 0;
	window->frame.zoomed = false;
	window->mode = WINDOW_MODE_STACKED;
	window->move.pending = false;
	window->move.last_time = 0;
	window->move.interaction.active = false;
	window->move.interaction.handler = (struct pointer_handler){
	    .motion = move_motion,
	    .button = handle_button,
	};
	window->configure.pending = false;
	window->configure.width = 0;
	window->configure.height = 0;
	window->resize.interaction.active = false;
	window->resize.settling = false;
	window->resize.interaction.handler = (struct pointer_handler){
	    .motion = resize_motion,
		.button = handle_button,
	};
	window->resize.last_time = 0;

	wl_list_insert(&window->view->base.handlers, &window->view_handler.link);

	return true;
}

void
window_finalize(struct window *window)
{
	DEBUG("Finalizing window, %p\n", window);

	// a window closed mid move or resize would leave its handler on the pointer's list
	end_interaction(&window->move.interaction, NULL);
	end_interaction(&window->resize.interaction, NULL);
	pd_decoration_window_destroyed(window);
	window_unmanage(window);
	compositor_view_destroy(window->view);
	free(window->base.title);
	free(window->base.app_id);
	free(window->icon.data);
}

void
window_manage(struct window *window)
{
	if (window->managed) {
		return;
	}

	swc.manager->new_window(&window->base);
	window->managed = true;
}

void
window_unmanage(struct window *window)
{
	if (!window->managed) {
		return;
	}

	if (window->handler->destroy) {
		window->handler->destroy(window->handler_data);
	}
	window->handler = &null_handler;
	window->managed = false;
}

void
window_set_title(struct window *window, const char *title, size_t length)
{
	free(window->base.title);
	window->base.title = strndup(title, length);

	if (window->handler->title_changed) {
		window->handler->title_changed(window->handler_data);
	}
	pd_decoration_window_changed(window);
}

void
window_set_app_id(struct window *window, const char *app_id)
{
	free(window->base.app_id);
	window->base.app_id = strdup(app_id);

	if (window->handler->app_id_changed) {
		window->handler->app_id_changed(window->handler_data);
	}
	pd_decoration_window_changed(window);
}

void
window_set_parent(struct window *window, struct window *parent)
{
	struct swc_window *base = parent ? &parent->base : NULL;

	if (window->base.parent == base) {
		return;
	}

	// a null parent clears the transient link
	compositor_view_set_parent(window->view, parent ? parent->view : NULL);
	window->base.parent = base;

	if (window->handler->parent_changed) {
		window->handler->parent_changed(window->handler_data);
	}
}

void
window_begin_move(struct window *window, struct button *button)
{
	if (window->mode != WINDOW_MODE_STACKED && window->handler->move) {
		window->handler->move(window->handler_data);
	}

	if (window->mode != WINDOW_MODE_STACKED ||
	    window->move.interaction.active) {
		return;
	}

	struct swc_rectangle *geometry = &window->view->base.geometry;
	int32_t px = wl_fixed_to_int(swc.seat->pointer->x),
	        py = wl_fixed_to_int(swc.seat->pointer->y);

	if (!begin_interaction(&window->move.interaction, button))
		return;
	window->move.last_time = 0;
	window->resize.settling = false;
	window->move.offset.x = geometry->x - px;
	window->move.offset.y = geometry->y - py;
}

void
window_begin_resize(struct window *window, uint32_t edges,
                    struct button *button)
{
	if (window->mode != WINDOW_MODE_STACKED && window->handler->resize) {
		window->handler->resize(window->handler_data);
	}

	if (window->mode != WINDOW_MODE_STACKED ||
	    window->resize.interaction.active) {
		return;
	}

	struct swc_rectangle *geometry = &window->view->base.geometry;
	int32_t px = wl_fixed_to_int(swc.seat->pointer->x),
	        py = wl_fixed_to_int(swc.seat->pointer->y);

	if (!begin_interaction(&window->resize.interaction, button))
		return;
	window->resize.last_time = 0;
	window->resize.settling = false;

	if (!edges) {
		edges |= (px < geometry->x + geometry->width / 2)
		             ? SWC_WINDOW_EDGE_LEFT
		             : SWC_WINDOW_EDGE_RIGHT;
		edges |= (py < geometry->y + geometry->height / 2)
		             ? SWC_WINDOW_EDGE_TOP
		             : SWC_WINDOW_EDGE_BOTTOM;
	}

	window->resize.offset.x =
	    geometry->x - px +
	    ((edges & SWC_WINDOW_EDGE_RIGHT) ? geometry->width : 0);
	window->resize.offset.y =
	    geometry->y - py +
	    ((edges & SWC_WINDOW_EDGE_BOTTOM) ? geometry->height : 0);
	window->resize.anchor_right = geometry->x + (int32_t)geometry->width;
	window->resize.anchor_bottom = geometry->y + (int32_t)geometry->height;
	window->resize.edges = edges;
}

EXPORT pid_t
swc_window_get_pid(struct swc_window *base)
{
	struct window *window = INTERNAL(base);
	struct surface *surface;
	struct wl_client *client;
	pid_t pid;
	uid_t uid;
	gid_t gid;

	if (!window || !window->view || !window->view->surface) {
		return 0;
	}

	surface = window->view->surface;
	if (!surface->resource) {
		return 0;
	}

	client = wl_resource_get_client(surface->resource);
	wl_client_get_credentials(client, &pid, &uid, &gid);

	return pid;
}
