/* swc: libswc/xwm.c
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

// The window manager half of the X11 support. Everything after xwm_initialize is asynchronous: replies are
// picked up from the event loop, so an X server that hangs cannot take the desktop with it.

#include "xwm.h"
#include "compositor.h"
#include "event.h"
#include "internal.h"
#include "keyboard.h"
#include "pd_decoration.h"
#include "pointer.h"
#include "screen.h"
#include "seat.h"
#include "surface.h"
#include "swc.h"
#include "util.h"
#include "view.h"
#include "window.h"
#include "xserver.h"
#include "xwm_private.h"

#include <stdio.h>
#include <xcb/composite.h>
#include <xcb/render.h>
#include <xcb/xcb.h>
#include <xcb/xcbext.h>
#include <xcb/xfixes.h>

// ICCCM and EWMH constants
enum { WM_STATE_WITHDRAWN = 0, WM_STATE_NORMAL = 1, WM_STATE_ICONIC = 3 };
enum { HINT_INPUT = 1 << 0, HINT_STATE = 1 << 1 };
enum {
	SIZE_US_POSITION = 1 << 0,
	SIZE_US_SIZE = 1 << 1,
	SIZE_P_POSITION = 1 << 2,
	SIZE_P_MIN = 1 << 4,
	SIZE_P_MAX = 1 << 5,
	SIZE_P_INC = 1 << 6,
	SIZE_P_BASE = 1 << 8,
	SIZE_P_GRAVITY = 1 << 9,
};
#define MANAGED_EVENTS (XCB_EVENT_MASK_PROPERTY_CHANGE | XCB_EVENT_MASK_FOCUS_CHANGE)
#define ROOT_EVENTS                                                                                                    \
	(XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_PROPERTY_CHANGE)
// events and replies handled before the other clients get their turn
#define EVENTS_PER_ROUND 256
enum { MOVERESIZE_MOVE = 8, MOVERESIZE_CANCEL = 11 };

struct xwl_window {
	struct wl_list link;
	xcb_window_t id;
	// tells this window from an earlier one with the same id
	uint32_t generation;
	// where the X server has it, in the desktop's own coordinates
	int32_t x, y;
	uint32_t width, height;
	bool override_redirect, mapped;
	// a map request waits for the properties
	bool map_wanted;
	unsigned waiting;

	uint64_t surface_serial;
	struct surface *surface;
	struct wl_listener surface_destroy_listener;

	// a normal window
	bool managed;
	struct window window;
	struct view_handler view_handler;
	bool minimized, start_maximized, start_fullscreen;
	// a menu, tooltip or another window that manages itself
	struct compositor_view *popup;

	char *title, *name, *class;
	bool has_utf8_title;
	xcb_window_t transient_for;
	bool supports_delete, take_focus, no_input, iconic_start, undecorated, menu, modal;
	xcb_atom_t type;
	uint32_t size_flags, gravity;
	uint32_t min_width, min_height, max_width, max_height, inc_width, inc_height, base_width, base_height;
	pid_t pid;
	// the screens as this client sees them after it changed their mode, only the X server's picture is scaled
	struct swc_rectangle emulated[4];
	unsigned emulated_count;
};

// a surface that got its serial before the X side told which window has it
struct unmatched {
	struct wl_list link;
	struct surface *surface;
	uint64_t serial;
	struct wl_listener destroy;
};

typedef void (*reply_handler)(struct xwl_window *window, void *reply, uintptr_t arg);

struct request {
	struct wl_list link;
	unsigned sequence;
	xcb_window_t id;
	uint32_t generation;
	reply_handler handler;
	xwm_reply_handler other;
	void *data;
	uintptr_t arg;
	// the property changed after this was asked
	bool outdated;
};

struct xwm xwm;

static struct {
	xcb_window_t check, no_focus;
	struct xwl_window *focus;
	// the full screen window that is over everything
	struct xwl_window *covering;
	struct wl_event_source *source, *flush_source, *resume_timer;
	int events_left;
	struct wl_list windows, unmatched, requests;
	uint32_t generation;
	bool lost, restack_scheduled;
	xcb_window_t *stack;
	size_t stack_length;
	struct swc_rectangle workarea;
} wm;

static const char *const atom_names[ATOM_COUNT] = {
#define X(name) #name,
    XWM_ATOMS(X)
#undef X
};

#define ATOM(name) xwm.atoms[ATOM_##name]

static void
fetch(struct xwl_window *window, xcb_atom_t atom, reply_handler handler);
static void
handle_property(struct xwl_window *window, void *data, uintptr_t atom);

static struct xwl_window *
find_window(xcb_window_t id)
{
	struct xwl_window *window;

	wl_list_for_each(window, &wm.windows, link) {
		if (window->id == id)
			return window;
	}
	return NULL;
}

uint32_t
xwm_event_mask(xcb_window_t id)
{
	struct xwl_window *window = find_window(id);

	if (id == xwm.screen->root)
		return ROOT_EVENTS;
	return window && window->mapped && !window->override_redirect ? MANAGED_EVENTS : 0;
}

/* replies */

static struct request *
expect(unsigned sequence)
{
	struct request *request = calloc(1, sizeof(*request));

	if (!request) {
		xcb_discard_reply(xwm.connection, sequence);
		return NULL;
	}
	request->sequence = sequence;
	wl_list_insert(wm.requests.prev, &request->link);
	return request;
}

static bool
expect_for_window(unsigned sequence, struct xwl_window *window, reply_handler handler, uintptr_t arg)
{
	struct request *request = expect(sequence);

	if (!request)
		return false;
	request->id = window->id;
	request->generation = window->generation;
	request->handler = handler;
	request->arg = arg;
	return true;
}

void
xwm_expect(unsigned sequence, xwm_reply_handler handler, void *data)
{
	struct request *request = expect(sequence);

	if (!request) {
		handler(data, NULL);
		return;
	}
	request->other = handler;
	request->data = data;
}

// the replies for data have nobody left to go to
void
xwm_forget(void *data)
{
	struct request *request, *tmp;

	wl_list_for_each_safe(request, tmp, &wm.requests, link) {
		if (!request->other || request->data != data)
			continue;
		xcb_discard_reply(xwm.connection, request->sequence);
		wl_list_remove(&request->link);
		free(request);
	}
}

// answers come in the order of the requests, so only the first can be next
static bool
handle_replies(void)
{
	bool any = false;

	while (wm.events_left > 0 && !wl_list_empty(&wm.requests)) {
		struct request *request = wl_container_of(wm.requests.next, request, link);
		struct xwl_window *window;
		xcb_generic_error_t *error = NULL;
		void *reply = NULL;

		if (!xcb_poll_for_reply(xwm.connection, request->sequence, &reply, &error))
			break;
		any = true;
		wm.events_left--;
		wl_list_remove(&request->link);
		if (request->other) {
			request->other(request->data, reply);
		} else {
			window = find_window(request->id);
			if (window && window->generation == request->generation) {
				if (request->outdated)
					fetch(window, request->arg, handle_property);
				request->handler(window, reply, request->arg);
			}
		}
		free(request);
		free(reply);
		free(error);
	}
	return any;
}

/* what the window manager tells X clients */

static void
set_property(xcb_window_t id, xcb_atom_t property, xcb_atom_t type, uint32_t count, const uint32_t *values)
{
	xcb_change_property(xwm.connection, XCB_PROP_MODE_REPLACE, id, property, type, 32, count, values);
}

static void
send_message(struct xwl_window *window, xcb_atom_t protocol)
{
	xcb_client_message_event_t event = {
	    .response_type = XCB_CLIENT_MESSAGE,
	    .format = 32,
	    .window = window->id,
	    .type = ATOM(WM_PROTOCOLS),
	    .data.data32 = {protocol, XCB_CURRENT_TIME},
	};

	xcb_send_event(xwm.connection, false, window->id, XCB_EVENT_MASK_NO_EVENT, (const char *)&event);
}

static void
write_wm_state(struct xwl_window *window, uint32_t state)
{
	uint32_t values[] = {state, XCB_WINDOW_NONE};

	set_property(window->id, ATOM(WM_STATE), ATOM(WM_STATE), 2, values);
}

static bool
is_maximized(struct xwl_window *window)
{
	struct window *base = &window->window;

	return base->mode == WINDOW_MODE_TILED ||
	       (base->mode == WINDOW_MODE_FULLSCREEN && base->prev.mode == WINDOW_MODE_TILED);
}

static void
write_net_state(struct xwl_window *window)
{
	uint32_t atoms[6], count = 0;

	if (window->modal)
		atoms[count++] = ATOM(_NET_WM_STATE_MODAL);
	if (window->managed) {
		if (is_maximized(window)) {
			atoms[count++] = ATOM(_NET_WM_STATE_MAXIMIZED_VERT);
			atoms[count++] = ATOM(_NET_WM_STATE_MAXIMIZED_HORZ);
		}
		if (window->window.mode == WINDOW_MODE_FULLSCREEN)
			atoms[count++] = ATOM(_NET_WM_STATE_FULLSCREEN);
	}
	if (window->minimized)
		atoms[count++] = ATOM(_NET_WM_STATE_HIDDEN);
	if (wm.focus == window)
		atoms[count++] = ATOM(_NET_WM_STATE_FOCUSED);
	set_property(window->id, ATOM(_NET_WM_STATE), XCB_ATOM_ATOM, count, atoms);
}

static bool
has_frame(struct xwl_window *window)
{
	return !window->override_redirect && !window->undecorated;
}

static int32_t
strip_height(struct xwl_window *window)
{
	return has_frame(window) ? (int32_t)pd_decoration_strip_height() : 0;
}

static void
write_frame_extents(struct xwl_window *window)
{
	// left, right, top, bottom
	uint32_t extents[4] = {0, 0, strip_height(window), 0};

	set_property(window->id, ATOM(_NET_FRAME_EXTENTS), XCB_ATOM_CARDINAL, 4, extents);
}

static void
write_client_list(void)
{
	xcb_window_t ids[256];
	struct xwl_window *window;
	uint32_t count = 0;

	wl_list_for_each_reverse(window, &wm.windows, link) {
		if (window->managed && count < ARRAY_LENGTH(ids))
			ids[count++] = window->id;
	}
	set_property(xwm.screen->root, ATOM(_NET_CLIENT_LIST), XCB_ATOM_WINDOW, count, ids);
}

static void
write_active_window(void)
{
	xcb_window_t id = wm.focus ? wm.focus->id : XCB_WINDOW_NONE;

	set_property(xwm.screen->root, ATOM(_NET_ACTIVE_WINDOW), XCB_ATOM_WINDOW, 1, &id);
}

// toolkits keep their menus inside the work area, off the menu bar and the Dock
static void
write_workarea(void)
{
	struct screen *screen;
	struct swc_rectangle *area;

	if (wl_list_empty(&swc.screens))
		return;
	screen = wl_container_of(swc.screens.next, screen, link);
	area = &screen->base.usable_geometry;
	if (memcmp(area, &wm.workarea, sizeof(*area)) == 0)
		return;
	wm.workarea = *area;
	uint32_t values[4] = {area->x, area->y, area->width, area->height};
	set_property(xwm.screen->root, ATOM(_NET_WORKAREA), XCB_ATOM_CARDINAL, 4, values);
}

// ICCCM: a configure request that changes nothing is still answered
static void
send_configure_notify(struct xwl_window *window)
{
	xcb_configure_notify_event_t event = {
	    .response_type = XCB_CONFIGURE_NOTIFY,
	    .event = window->id,
	    .window = window->id,
	    .x = (int16_t)window->x,
	    .y = (int16_t)window->y,
	    .width = (uint16_t)window->width,
	    .height = (uint16_t)window->height,
	};

	xcb_send_event(xwm.connection, false, window->id, XCB_EVENT_MASK_STRUCTURE_NOTIFY, (const char *)&event);
}

static void
move_resize(struct xwl_window *window, int32_t x, int32_t y, uint32_t width, uint32_t height)
{
	uint32_t values[] = {(uint32_t)x, (uint32_t)y, width, height, 0};

	window->x = x;
	window->y = y;
	window->width = width;
	window->height = height;
	xcb_configure_window(xwm.connection, window->id,
	                     XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y | XCB_CONFIG_WINDOW_WIDTH |
	                         XCB_CONFIG_WINDOW_HEIGHT | XCB_CONFIG_WINDOW_BORDER_WIDTH,
	                     values);
	xwm_flush();
}

/* stacking */

static struct xwl_window *
window_for_view(struct compositor_view *view)
{
	struct xwl_window *window;

	wl_list_for_each(window, &wm.windows, link) {
		if (window->popup == view || (window->managed && window->window.view == view))
			return window;
	}
	return NULL;
}

// Xwayland looks the window under the pointer up in its own stacking order, so it has to be the desktop's
static void
restack(void *data)
{
	struct compositor_view *view;
	struct xwl_window *window;
	size_t count = 0, capacity = wl_list_length(&wm.windows);
	xcb_window_t *ids;

	(void)data;
	wm.restack_scheduled = false;
	if (!xwm.connection || wm.lost || capacity == 0 || !(ids = calloc(capacity, sizeof(*ids))))
		return;
	// hidden windows are still mapped in X, below everything they get no clicks
	for (int visible = 1; visible >= 0; visible--) {
		wl_list_for_each(view, compositor_views(), link) {
			if (view->visible == (visible != 0) && count < capacity && (window = window_for_view(view)))
				ids[count++] = window->id;
		}
	}
	if (count == wm.stack_length && memcmp(ids, wm.stack, count * sizeof(*ids)) == 0) {
		free(ids);
		return;
	}
	for (size_t i = 0; i < count; i++) {
		uint32_t values[] = {i ? ids[i - 1] : 0, XCB_STACK_MODE_BELOW};

		if (i == 0) {
			values[0] = XCB_STACK_MODE_ABOVE;
			xcb_configure_window(xwm.connection, ids[i], XCB_CONFIG_WINDOW_STACK_MODE, values);
		} else {
			xcb_configure_window(xwm.connection, ids[i],
			                     XCB_CONFIG_WINDOW_SIBLING | XCB_CONFIG_WINDOW_STACK_MODE, values);
		}
	}
	free(wm.stack);
	wm.stack = ids;
	wm.stack_length = count;

	// bottom to top, normal windows only
	xcb_window_t list[256];
	uint32_t length = 0;
	for (size_t i = count; i-- > 0 && length < ARRAY_LENGTH(list);) {
		if ((window = find_window(ids[i])) && window->managed)
			list[length++] = ids[i];
	}
	set_property(xwm.screen->root, ATOM(_NET_CLIENT_LIST_STACKING), XCB_ATOM_WINDOW, length, list);
	xwm_flush();
}

void
xwm_stacking_changed(void)
{
	if (!xwm.connection || wm.restack_scheduled)
		return;
	wm.restack_scheduled = true;
	wl_event_loop_add_idle(swc.event_loop, restack, NULL);
}

/* window_impl */

// a full screen window is as big as its client thinks the screen is, the X server scales it up to the real one
static void
emulated_size(struct xwl_window *window, uint32_t *width, uint32_t *height)
{
	struct screen *screen;

	wl_list_for_each(screen, &swc.screens, link) {
		const struct swc_rectangle *geometry = &screen->base.geometry;

		if (geometry->width != *width || geometry->height != *height)
			continue;
		for (unsigned i = 0; i < window->emulated_count; i++) {
			const struct swc_rectangle *rect = &window->emulated[i];

			if (rect->x == geometry->x && rect->y == geometry->y && rect->width && rect->height) {
				*width = rect->width;
				*height = rect->height;
				// it only does that in the screen's corner, and the size may stay, so there is nothing to wait for
				window->window.move.pending = false;
				view_move(&window->window.view->base, geometry->x, geometry->y);
				window->x = geometry->x;
				window->y = geometry->y;
				return;
			}
		}
	}
}

static void
configure(struct window *base, uint32_t width, uint32_t height)
{
	struct xwl_window *window = wl_container_of(base, window, window);

	base->configure.acknowledged = true;
	emulated_size(window, &width, &height);
	move_resize(window, window->x, window->y, MAX(width, 1), MAX(height, 1));
}

static bool
belongs_to(struct xwl_window *window, struct xwl_window *owner)
{
	for (int depth = 0; window && depth < 32; depth++) {
		if (window == owner)
			return true;
		window = window->transient_for ? find_window(window->transient_for) : NULL;
	}
	return false;
}

// a full screen window covers the bars, and has its dialogs above it, while it or one of them has the focus
static void
layer_fullscreen(void)
{
	struct xwl_window *window, *covering = NULL;
	bool changed = false;

	wl_list_for_each(window, &wm.windows, link) {
		if (window->managed && window->window.mode == WINDOW_MODE_FULLSCREEN && belongs_to(wm.focus, window))
			covering = window;
	}
	wm.covering = covering;
	wl_list_for_each(window, &wm.windows, link) {
		uint32_t layer = covering && belongs_to(window, covering) ? STACK_LAYER_OVERLAY : STACK_LAYER_NORMAL;

		if (window->managed && window->window.view->stack_layer != layer) {
			compositor_view_set_stack_layer(window->window.view, layer, true);
			changed = true;
		}
	}
	// the one with the focus is in front again, whichever moved last
	if (changed && wm.focus && wm.focus->managed)
		raise_window(covering ? covering->window.view : wm.focus->window.view);
	if (changed && covering && wm.focus != covering && wm.focus->managed)
		raise_window(wm.focus->window.view);
}

static void
give_input_focus(struct xwl_window *window)
{
	// a window that says it takes no input is not given any, WM_TAKE_FOCUS may make it ask for it. The window
	// before it must not go on getting the keys
	xcb_set_input_focus(xwm.connection, XCB_INPUT_FOCUS_POINTER_ROOT, window->no_input ? wm.no_focus : window->id,
	                    XCB_CURRENT_TIME);
	if (window->take_focus)
		send_message(window, ATOM(WM_TAKE_FOCUS));
}

static void
focus(struct window *base)
{
	struct xwl_window *window = wl_container_of(base, window, window), *old = wm.focus;

	wm.focus = window;
	give_input_focus(window);
	write_net_state(window);
	if (old && old != window)
		write_net_state(old);
	write_active_window();
	layer_fullscreen();
	xwm_flush();
}

static void
unfocus(struct window *base)
{
	struct xwl_window *window = wl_container_of(base, window, window);

	/* If the window we are unfocusing is the latest xwl_window to be focused,
	 * we know we have transitioned to some other window type. Otherwise, we have
	 * transitioned to another X11 window, and the X11 focus has already been
	 * updated. */
	if (window != wm.focus)
		return;
	wm.focus = NULL;
	xcb_set_input_focus(xwm.connection, XCB_INPUT_FOCUS_POINTER_ROOT, wm.no_focus, XCB_CURRENT_TIME);
	write_net_state(window);
	write_active_window();
	layer_fullscreen();
	xwm_flush();
}

static void
close_(struct window *base)
{
	struct xwl_window *window = wl_container_of(base, window, window);

	if (window->supports_delete)
		send_message(window, ATOM(WM_DELETE_WINDOW));
	else
		xcb_kill_client(xwm.connection, window->id);
	xwm_flush();
}

static void
set_mode(struct window *base, enum window_mode mode)
{
	struct xwl_window *window = wl_container_of(base, window, window);
	enum window_mode old = base->mode;

	// called before the mode changes
	base->mode = mode;
	write_net_state(window);
	layer_fullscreen();
	base->mode = old;
	xwm_flush();
}

static void
minimized(struct window *base, bool hidden)
{
	struct xwl_window *window = wl_container_of(base, window, window);

	if (window->minimized == hidden)
		return;
	window->minimized = hidden;
	write_wm_state(window, hidden ? WM_STATE_ICONIC : WM_STATE_NORMAL);
	write_net_state(window);
	xwm_stacking_changed();
	xwm_flush();
}

static const struct window_impl xwl_window_handler = {
    .configure = configure,
    .focus = focus,
    .unfocus = unfocus,
    .close = close_,
    .set_mode = set_mode,
    .minimized = minimized,
};

// menus and tooltips are placed from the window's X position, so it follows every move at once
static void
handle_view_move(struct view_handler *handler)
{
	struct xwl_window *window = wl_container_of(handler, window, view_handler);
	const struct swc_rectangle *geometry = &window->window.view->base.geometry;

	if (geometry->x == window->x && geometry->y == window->y)
		return;
	move_resize(window, geometry->x, geometry->y, window->width, window->height);
}

static void
set_fullscreen(struct xwl_window *window, bool on)
{
	const struct swc_rectangle *geometry = &window->window.view->base.geometry;
	int32_t x = geometry->x + (int32_t)geometry->width / 2, y = geometry->y + (int32_t)geometry->height / 2;
	struct screen *screen, *target;

	if (!on) {
		swc_window_unset_fullscreen(&window->window.base);
		return;
	}
	if (wl_list_empty(&swc.screens))
		return;
	target = wl_container_of(swc.screens.next, target, link);
	wl_list_for_each(screen, &swc.screens, link) {
		if (rectangle_contains_point(&screen->base.geometry, x, y))
			target = screen;
	}
	swc_window_set_fullscreen(&window->window.base, &target->base);
}

// the client changed the mode of its screen
static void
fit_screen(struct xwl_window *window)
{
	const struct swc_rectangle *geometry = &window->window.view->base.geometry;
	struct screen *screen;

	wl_list_for_each(screen, &swc.screens, link) {
		if (rectangle_contains_point(&screen->base.geometry, geometry->x, geometry->y))
			configure(&window->window, screen->base.geometry.width, screen->base.geometry.height);
	}
}

// a window that starts maximized or full screen gets there once it has a size to go back to
static void
handle_view_attach(struct view_handler *handler)
{
	struct xwl_window *window = wl_container_of(handler, window, view_handler);

	if (!window->window.view->base.buffer)
		return;
	if (window->start_maximized) {
		window->start_maximized = false;
		pd_decoration_set_zoomed(&window->window, true);
	}
	if (window->start_fullscreen) {
		window->start_fullscreen = false;
		set_fullscreen(window, true);
	}
}

static const struct view_handler_impl view_handler_impl = {
    .move = handle_view_move,
    .attach = handle_view_attach,
};

/* showing and hiding */

static bool
takes_focus(struct xwl_window *window)
{
	if (window->type == ATOM(_NET_WM_WINDOW_TYPE_NOTIFICATION) || window->type == ATOM(_NET_WM_WINDOW_TYPE_TOOLTIP) ||
	    window->type == ATOM(_NET_WM_WINDOW_TYPE_DOCK) || window->type == ATOM(_NET_WM_WINDOW_TYPE_SPLASH) ||
	    window->type == ATOM(_NET_WM_WINDOW_TYPE_DND))
		return false;
	return true;
}

static void
apply_title(struct xwl_window *window)
{
	const char *title = window->title ? window->title : window->class ? window->class : "";

	if (window->managed)
		window_set_title(&window->window, title, strlen(title));
}

static void
apply_app_id(struct xwl_window *window)
{
	const char *name = window->class && *window->class ? window->class : window->name;

	if (!window->managed || !name || !*name)
		return;
	window->window.pid = window->pid;
	window_set_app_id(&window->window, name);
}

static void
apply_sizes(struct xwl_window *window)
{
	struct window *base = &window->window;

	if (!window->managed)
		return;
	base->base.min_width = window->min_width;
	base->base.min_height = window->min_height;
	base->base.max_width = window->max_width;
	base->base.max_height = window->max_height;
	base->step.width = window->inc_width;
	base->step.height = window->inc_height;
	base->step.base_width = window->base_width;
	base->step.base_height = window->base_height;
	pd_decoration_window_changed(base);
}

// a dialog that names the root window, or itself, as its parent has none
static struct xwl_window *
parent_of(struct xwl_window *window)
{
	struct xwl_window *parent = window->transient_for ? find_window(window->transient_for) : NULL, *up;
	int depth = 0;

	if (!parent || !parent->managed)
		return NULL;
	for (up = parent; up && depth < 32; up = up->transient_for ? find_window(up->transient_for) : NULL, depth++) {
		if (up == window)
			return NULL;
	}
	return depth < 32 ? parent : NULL;
}

static void
apply_parent(struct xwl_window *window)
{
	struct xwl_window *parent = parent_of(window), *other;

	if (!window->managed)
		return;
	window->window.modal = window->modal && parent;
	window_set_parent(&window->window, parent ? &parent->window : NULL);
	// a dialog can be mapped before the window it belongs to
	wl_list_for_each(other, &wm.windows, link) {
		if (other != window && other->managed && other->transient_for == window->id && !other->window.base.parent &&
		    parent_of(other) == window)
			window_set_parent(&other->window, &window->window);
	}
}

static void
apply_frame(struct xwl_window *window)
{
	if (!window->managed)
		return;
	if (has_frame(window))
		pd_decoration_window_wanted(&window->window);
	else
		pd_decoration_window_listed(&window->window);
	write_frame_extents(window);
}

static void
hide_window(struct xwl_window *window)
{
	if (window->popup) {
		struct compositor_view *view = window->popup;

		window->popup = NULL;
		compositor_view_destroy(view);
	}
	if (window->managed) {
		if (wm.focus == window)
			unfocus(&window->window);
		wl_list_remove(&window->view_handler.link);
		window_finalize(&window->window);
		window->managed = false;
		window->minimized = false;
		write_client_list();
		layer_fullscreen();
	}
	xwm_stacking_changed();
}

static void
drop_surface(struct xwl_window *window)
{
	hide_window(window);
	if (window->surface) {
		wl_list_remove(&window->surface_destroy_listener.link);
		window->surface = NULL;
	}
}

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct xwl_window *window = wl_container_of(listener, window, surface_destroy_listener);

	(void)data;
	drop_surface(window);
}

static void
show_popup(struct xwl_window *window)
{
	struct compositor_view *view = compositor_create_view(window->surface);

	if (!view)
		return;
	window->popup = view;
	view_move(&view->base, window->x, window->y);
	// a menu of the active program is above the Dock too, the lowest entries could not be reached otherwise
	compositor_view_set_stack_layer(view, wm.covering ? STACK_LAYER_OVERLAY
	                                      : wm.focus  ? STACK_LAYER_TOP
	                                                  : STACK_LAYER_NORMAL, true);
	compositor_view_show(view);
	xwm_stacking_changed();
}

static void
show_window(struct xwl_window *window)
{
	struct window *base = &window->window;
	int32_t x = window->x, y = window->y;

	if (!window->mapped || !window->surface || window->managed || window->popup)
		return;
	if (window->override_redirect) {
		show_popup(window);
		return;
	}
	if (!window_initialize(base, &xwl_window_handler, window->surface))
		return;
	window->managed = true;
	base->base.no_focus = !takes_focus(window);
	window->view_handler.impl = &view_handler_impl;
	apply_title(window);
	apply_app_id(window);
	apply_sizes(window);
	apply_parent(window);
	if (!base->base.parent && !(window->size_flags & SIZE_US_POSITION))
		cascade_position(base->view, &x, &y);
	// shown and focused by the manager, at a place of its choice that X does not need to hear about
	window_manage(base);
	// after window.c's own handler, which finishes a pending move first
	wl_list_insert(base->view->base.handlers.prev, &window->view_handler.link);
	if (base->view->base.buffer)
		base->view_handler.impl->attach(&base->view_handler);
	swc_window_set_position(&base->base, x, y);
	handle_view_move(&window->view_handler);
	apply_frame(window);
	fetch(window, ATOM(_NET_WM_ICON), handle_property);
	write_client_list();
	if (window->iconic_start) {
		window->iconic_start = false;
		window_set_minimized(base, true);
	}
	if (base->view->base.buffer)
		handle_view_attach(&window->view_handler);
	xwm_stacking_changed();
}

static void
handle_unmatched_destroy(struct wl_listener *listener, void *data)
{
	struct unmatched *unmatched = wl_container_of(listener, unmatched, destroy);

	(void)data;
	wl_list_remove(&unmatched->destroy.link);
	wl_list_remove(&unmatched->link);
	free(unmatched);
}

static void
associate(struct xwl_window *window, struct surface *surface)
{
	drop_surface(window);
	window->surface = surface;
	window->surface_destroy_listener.notify = handle_surface_destroy;
	wl_resource_add_destroy_listener(surface->resource, &window->surface_destroy_listener);
	show_window(window);
}

void
xwm_surface_ready(struct surface *surface, uint64_t serial)
{
	struct unmatched *unmatched;
	struct xwl_window *window;

	if (!xwm.connection)
		return;
	wl_list_for_each(window, &wm.windows, link) {
		if (window->surface_serial == serial) {
			associate(window, surface);
			return;
		}
	}
	if (!(unmatched = calloc(1, sizeof(*unmatched))))
		return;
	unmatched->surface = surface;
	unmatched->serial = serial;
	unmatched->destroy.notify = handle_unmatched_destroy;
	wl_resource_add_destroy_listener(surface->resource, &unmatched->destroy);
	wl_list_insert(&wm.unmatched, &unmatched->link);
}

static void
handle_surface_serial(struct xwl_window *window, uint64_t serial)
{
	struct unmatched *unmatched;

	window->surface_serial = serial;
	wl_list_for_each(unmatched, &wm.unmatched, link) {
		if (unmatched->serial == serial) {
			struct surface *surface = unmatched->surface;

			handle_unmatched_destroy(&unmatched->destroy, NULL);
			associate(window, surface);
			return;
		}
	}
}

// where a new window goes: its own choice, over its parent, or the middle of the screen
static void
place(struct xwl_window *window)
{
	struct xwl_window *parent = parent_of(window), *other;
	struct screen *screen;
	struct swc_rectangle area;
	int32_t shown = 0;
	int32_t strip = strip_height(window), x = window->x, y = window->y, right, bottom;
	bool chosen = window->size_flags & SIZE_US_POSITION ||
	              (window->size_flags & SIZE_P_POSITION && (x != 0 || y != 0));

	if (wl_list_empty(&swc.screens))
		return;
	screen = wl_container_of(swc.screens.next, screen, link);
	if (chosen) {
		struct screen *other;

		if (window->gravity != XCB_GRAVITY_STATIC)
			y += strip;
		wl_list_for_each(other, &swc.screens, link) {
			if (rectangle_contains_point(&other->base.geometry, x + (int32_t)window->width / 2, y + 1))
				screen = other;
		}
	}
	area = screen->base.usable_geometry;
	// one that asks for more than there is room for would hide its lower buttons
	if (!(window->size_flags & SIZE_US_SIZE)) {
		window->width = MIN(window->width, MAX(area.width, window->min_width));
		window->height = MIN(window->height, MAX(area.height - (uint32_t)strip, window->min_height));
	}
	if (!chosen && parent) {
		x = parent->x + ((int32_t)parent->width - (int32_t)window->width) / 2;
		y = parent->y + ((int32_t)parent->height - (int32_t)window->height) / 2;
	} else if (!chosen) {
		// each further down and to the right than the last, so none hides the one before it
		wl_list_for_each(other, &wm.windows, link)
			shown += other != window && other->managed && !other->minimized;
		x = area.x + ((int32_t)area.width - (int32_t)window->width) / 2 + 30 * (shown % 6 - 1);
		y = area.y + ((int32_t)area.height - (int32_t)window->height) / 3 + 30 * (shown % 6 - 1);
	}
	right = area.x + (int32_t)area.width;
	bottom = area.y + (int32_t)area.height;
	if (!chosen) {
		x = MAX(MIN(x, right - (int32_t)window->width), area.x);
		y = MIN(y, bottom - (int32_t)window->height);
	} else {
		// some of it stays in reach
		x = MAX(MIN(x, right - 40), area.x - (int32_t)window->width + 40);
		y = MIN(y, bottom - 40);
	}
	y = MAX(y, area.y + strip);
	move_resize(window, x, y, window->width, window->height);
}

static void
map_when_known(struct xwl_window *window)
{
	uint32_t mask = MANAGED_EVENTS;

	if (!window->map_wanted || window->waiting > 0)
		return;
	window->map_wanted = false;
	window->mapped = true;
	xcb_change_window_attributes(xwm.connection, window->id, XCB_CW_EVENT_MASK, &mask);
	place(window);
	write_wm_state(window, window->iconic_start ? WM_STATE_ICONIC : WM_STATE_NORMAL);
	write_net_state(window);
	write_frame_extents(window);
	xcb_map_window(xwm.connection, window->id);
	xwm_flush();
	show_window(window);
}

/* properties */

// Latin-1, which STRING is, as UTF-8. Control characters have no place in a title
static char *
utf8_from_latin1(const unsigned char *text, size_t length)
{
	char *result = malloc(length * 2 + 1), *out = result;

	if (!result)
		return NULL;
	for (size_t i = 0; i < length; i++) {
		if (text[i] < 0x20 || text[i] == 0x7f)
			continue;
		if (text[i] < 0x80) {
			*out++ = (char)text[i];
		} else {
			*out++ = (char)(0xc0 | text[i] >> 6);
			*out++ = (char)(0x80 | (text[i] & 0x3f));
		}
	}
	*out = '\0';
	return result;
}

// at most limit bytes of a string the decorator can take, bytes that are no UTF-8 are read as Latin-1
static char *
clean_utf8(const char *text, size_t length, size_t limit)
{
	size_t i = 0;

	length = strnlen(text, length);
	if (length > limit) {
		// not in the middle of a character
		for (length = limit; length > limit - 3 && ((unsigned char)text[length] & 0xc0) == 0x80;)
			length--;
	}
	while (i < length) {
		unsigned char c = (unsigned char)text[i];
		size_t more = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : 9;

		if (more == 9 || i + more >= length + (more == 0))
			return utf8_from_latin1((const unsigned char *)text, length);
		for (size_t k = 1; k <= more; k++) {
			if (((unsigned char)text[i + k] & 0xc0) != 0x80)
				return utf8_from_latin1((const unsigned char *)text, length);
		}
		i += more + 1;
	}
	return strndup(text, length);
}

static void
read_title(struct xwl_window *window, const char *value, size_t length, bool utf8)
{
	if (window->has_utf8_title && !utf8)
		return;
	free(window->title);
	window->title = NULL;
	window->has_utf8_title = utf8 && length > 0;
	if (length > 0)
		window->title = clean_utf8(value, length, 1024);
	apply_title(window);
}

static void
read_class(struct xwl_window *window, const char *value, size_t length)
{
	size_t first = strnlen(value, length);

	free(window->name);
	free(window->class);
	window->name = clean_utf8(value, first, 256);
	window->class = first < length ? clean_utf8(value + first + 1, length - first - 1, 256) : NULL;
	apply_app_id(window);
}

static void
read_size_hints(struct xwl_window *window, const uint32_t *v, size_t count)
{
	uint32_t flags = count >= 15 ? v[0] : 0;
	// a size no screen has is a client's mistake, and would overflow later on
	#define SANE(value) ((value) > 32767 ? 0 : (value))

	window->size_flags = flags;
	window->gravity = flags & SIZE_P_GRAVITY && count >= 18 ? v[17] : XCB_GRAVITY_NORTH_WEST;
	window->base_width = flags & SIZE_P_BASE && count >= 17 ? SANE(v[15]) : 0;
	window->base_height = flags & SIZE_P_BASE && count >= 17 ? SANE(v[16]) : 0;
	window->min_width = flags & SIZE_P_MIN ? SANE(v[5]) : window->base_width;
	window->min_height = flags & SIZE_P_MIN ? SANE(v[6]) : window->base_height;
	window->max_width = flags & SIZE_P_MAX ? SANE(v[7]) : 0;
	window->max_height = flags & SIZE_P_MAX ? SANE(v[8]) : 0;
	window->inc_width = flags & SIZE_P_INC ? SANE(v[9]) : 0;
	window->inc_height = flags & SIZE_P_INC ? SANE(v[10]) : 0;
	if (!(flags & SIZE_P_BASE)) {
		window->base_width = window->min_width;
		window->base_height = window->min_height;
	}
	#undef SANE
	apply_sizes(window);
}

static void
read_type(struct xwl_window *window, const uint32_t *v, size_t count)
{
	window->type = XCB_ATOM_NONE;
	// the first type we know counts
	for (size_t i = 0; i < count && window->type == XCB_ATOM_NONE; i++) {
		for (int k = ATOM__NET_WM_WINDOW_TYPE_NORMAL; k <= ATOM__NET_WM_WINDOW_TYPE_DND; k++) {
			if (v[i] == xwm.atoms[k])
				window->type = v[i];
		}
	}
	window->menu = window->type == ATOM(_NET_WM_WINDOW_TYPE_MENU) ||
	               window->type == ATOM(_NET_WM_WINDOW_TYPE_POPUP_MENU) ||
	               window->type == ATOM(_NET_WM_WINDOW_TYPE_DROPDOWN_MENU) ||
	               window->type == ATOM(_NET_WM_WINDOW_TYPE_COMBO);
}

static bool
type_without_frame(struct xwl_window *window)
{
	return window->menu || window->type == ATOM(_NET_WM_WINDOW_TYPE_SPLASH) ||
	       window->type == ATOM(_NET_WM_WINDOW_TYPE_DOCK) || window->type == ATOM(_NET_WM_WINDOW_TYPE_DESKTOP) ||
	       window->type == ATOM(_NET_WM_WINDOW_TYPE_TOOLTIP) ||
	       window->type == ATOM(_NET_WM_WINDOW_TYPE_NOTIFICATION) || window->type == ATOM(_NET_WM_WINDOW_TYPE_DND);
}

// the size nearest to a Dock tile, the property has any number of them one after the other
static void
read_icon(struct xwl_window *window, const uint32_t *v, size_t count)
{
	const uint32_t *best = NULL;
	uint32_t best_width = 0, best_height = 0;

	for (size_t i = 0; i + 2 < count;) {
		uint32_t width = v[i], height = v[i + 1];

		if (width == 0 || height == 0 || width > 1024 || height > 1024 || (size_t)width * height > count - i - 2)
			break;
		if (!best || (best_width < 96 && width > best_width) || (width >= 96 && width < best_width)) {
			best = &v[i + 2];
			best_width = width;
			best_height = height;
		}
		i += 2 + (size_t)width * height;
	}
	if (best && window->managed)
		window_set_icon(&window->window, best, best_width, best_height);
}

static void
handle_property(struct xwl_window *window, void *data, uintptr_t atom)
{
	xcb_get_property_reply_t *reply = data;
	const void *value = reply ? xcb_get_property_value(reply) : NULL;
	size_t length = reply && reply->type != XCB_ATOM_NONE ? (size_t)xcb_get_property_value_length(reply) : 0;
	const uint32_t *v = value;
	size_t count = reply && reply->format == 32 ? length / 4 : 0;
	bool frame = has_frame(window);

	if (atom == ATOM(_NET_WM_NAME)) {
		// without the UTF-8 name the old one counts again
		if (length == 0 && window->has_utf8_title)
			window->has_utf8_title = false;
		else if (length > 0)
			read_title(window, value, length, true);
	} else if (atom == XCB_ATOM_WM_NAME) {
		read_title(window, value, length, false);
	} else if (atom == XCB_ATOM_WM_CLASS && length > 0) {
		read_class(window, value, length);
	} else if (atom == XCB_ATOM_WM_NORMAL_HINTS) {
		read_size_hints(window, v, count);
	} else if (atom == XCB_ATOM_WM_HINTS) {
		window->no_input = count >= 2 && v[0] & HINT_INPUT && !v[1];
		if (!window->managed)
			window->iconic_start = count >= 3 && v[0] & HINT_STATE && v[2] == WM_STATE_ICONIC;
	} else if (atom == XCB_ATOM_WM_TRANSIENT_FOR) {
		window->transient_for = count >= 1 && v[0] != window->id ? v[0] : XCB_WINDOW_NONE;
		apply_parent(window);
	} else if (atom == ATOM(WM_PROTOCOLS)) {
		window->supports_delete = window->take_focus = false;
		for (size_t i = 0; i < count; i++) {
			window->supports_delete |= v[i] == ATOM(WM_DELETE_WINDOW);
			window->take_focus |= v[i] == ATOM(WM_TAKE_FOCUS);
		}
	} else if (atom == ATOM(_MOTIF_WM_HINTS)) {
		// the second flag says the decorations field, the third number, is valid
		window->undecorated = (count >= 3 && v[0] & 2 && v[2] == 0) || type_without_frame(window);
	} else if (atom == ATOM(_NET_WM_WINDOW_TYPE)) {
		read_type(window, v, count);
		window->undecorated |= type_without_frame(window);
	} else if (atom == ATOM(_NET_WM_STATE)) {
		// only a window that is not up yet sets its state itself
		if (!window->managed) {
			bool vertical = false, horizontal = false;

			window->modal = window->start_fullscreen = false;
			for (size_t i = 0; i < count; i++) {
				window->modal |= v[i] == ATOM(_NET_WM_STATE_MODAL);
				window->start_fullscreen |= v[i] == ATOM(_NET_WM_STATE_FULLSCREEN);
				vertical |= v[i] == ATOM(_NET_WM_STATE_MAXIMIZED_VERT);
				horizontal |= v[i] == ATOM(_NET_WM_STATE_MAXIMIZED_HORZ);
			}
			window->start_maximized = vertical && horizontal;
		}
	} else if (atom == ATOM(_NET_WM_PID)) {
		window->pid = count >= 1 && v[0] <= INT32_MAX ? (pid_t)v[0] : 0;
		if (window->managed)
			window->window.pid = window->pid;
	} else if (atom == ATOM(_NET_WM_ICON)) {
		read_icon(window, v, count);
	} else if (atom == ATOM(_XWAYLAND_RANDR_EMU_MONITOR_RECTS)) {
		window->emulated_count = MIN(count / 4, ARRAY_LENGTH(window->emulated));
		for (unsigned i = 0; i < window->emulated_count; i++, v += 4)
			window->emulated[i] = (struct swc_rectangle){(int32_t)v[0], (int32_t)v[1], v[2], v[3]};
		if (window->managed && window->window.mode == WINDOW_MODE_FULLSCREEN)
			fit_screen(window);
	}

	if (window->managed) {
		window->window.base.no_focus = !takes_focus(window);
		if (has_frame(window) != frame)
			apply_frame(window);
	}
}

static void
handle_first_property(struct xwl_window *window, void *data, uintptr_t atom)
{
	handle_property(window, data, atom);
	window->waiting--;
	map_when_known(window);
}

static void
fetch(struct xwl_window *window, xcb_atom_t atom, reply_handler handler)
{
	// an icon set can be big, everything else is small
	uint32_t words = atom == ATOM(_NET_WM_ICON) ? 1 << 19 : 2048;
	xcb_get_property_cookie_t cookie =
	    xcb_get_property(xwm.connection, 0, window->id, atom, XCB_GET_PROPERTY_TYPE_ANY, 0, words);

	if (expect_for_window(cookie.sequence, window, handler, atom) && handler == handle_first_property)
		window->waiting++;
}

static bool
is_watched(xcb_atom_t atom)
{
	return atom == XCB_ATOM_WM_NAME || atom == XCB_ATOM_WM_CLASS || atom == XCB_ATOM_WM_NORMAL_HINTS ||
	       atom == XCB_ATOM_WM_HINTS || atom == XCB_ATOM_WM_TRANSIENT_FOR || atom == ATOM(_NET_WM_NAME) ||
	       atom == ATOM(WM_PROTOCOLS) || atom == ATOM(_MOTIF_WM_HINTS) || atom == ATOM(_NET_WM_WINDOW_TYPE) ||
	       atom == ATOM(_NET_WM_PID) || atom == ATOM(_NET_WM_ICON) || atom == ATOM(_XWAYLAND_RANDR_EMU_MONITOR_RECTS);
}

static void
fetch_all(struct xwl_window *window)
{
	// the type and the hints come before what depends on them
	const xcb_atom_t atoms[] = {
	    ATOM(_NET_WM_WINDOW_TYPE), ATOM(_MOTIF_WM_HINTS), XCB_ATOM_WM_CLASS, XCB_ATOM_WM_NAME, ATOM(_NET_WM_NAME),
	    XCB_ATOM_WM_NORMAL_HINTS, XCB_ATOM_WM_HINTS, XCB_ATOM_WM_TRANSIENT_FOR, ATOM(WM_PROTOCOLS),
	    ATOM(_XWAYLAND_RANDR_EMU_MONITOR_RECTS),
	    ATOM(_NET_WM_STATE), ATOM(_NET_WM_PID),
	};

	for (size_t i = 0; i < ARRAY_LENGTH(atoms); i++)
		fetch(window, atoms[i], handle_first_property);
}

/* X events */

static void
add_window(xcb_window_t id, int32_t x, int32_t y, uint32_t width, uint32_t height, bool override_redirect)
{
	struct xwl_window *window;

	if (id == wm.check || id == wm.no_focus || id == xwm.selection_window || find_window(id) ||
	    !(window = calloc(1, sizeof(*window))))
		return;
	window->id = id;
	window->generation = ++wm.generation;
	window->x = x;
	window->y = y;
	window->width = width;
	window->height = height;
	window->override_redirect = override_redirect;
	window->gravity = XCB_GRAVITY_NORTH_WEST;
	wl_list_insert(&wm.windows, &window->link);
}

static void
remove_window(xcb_window_t id)
{
	struct xwl_window *window = find_window(id);

	if (!window)
		return;
	drop_surface(window);
	if (wm.focus == window)
		wm.focus = NULL;
	wl_list_remove(&window->link);
	free(window->title);
	free(window->name);
	free(window->class);
	free(window);
}

static void
map_request(xcb_map_request_event_t *event)
{
	struct xwl_window *window = find_window(event->window);

	if (!window) {
		xcb_map_window(xwm.connection, event->window);
		return;
	}
	if (window->mapped) {
		// ICCCM: mapping an iconic window opens it again
		if (window->managed && window->minimized)
			window_activate(&window->window);
		return;
	}
	if (window->map_wanted)
		return;
	window->map_wanted = true;
	fetch_all(window);
	map_when_known(window);
}

static void
map_notify(xcb_map_notify_event_t *event)
{
	struct xwl_window *window = find_window(event->window);

	if (!window || !event->override_redirect)
		return;
	window->override_redirect = true;
	window->mapped = true;
	fetch(window, ATOM(_NET_WM_WINDOW_TYPE), handle_property);
	show_window(window);
}

static void
unmap_notify(xcb_unmap_notify_event_t *event)
{
	struct xwl_window *window = find_window(event->window);

	if (window)
		window->map_wanted = false;
	if (!window || !window->mapped)
		return;
	window->mapped = false;
	window->surface_serial = 0;
	drop_surface(window);
	if (!window->override_redirect) {
		write_wm_state(window, WM_STATE_WITHDRAWN);
		xcb_delete_property(xwm.connection, window->id, ATOM(_NET_WM_STATE));
	}
}

static void
configure_notify(xcb_configure_notify_event_t *event)
{
	struct xwl_window *window = find_window(event->window);

	if (!window)
		return;
	window->override_redirect = event->override_redirect;
	// a window we manage is where we put it, an older answer may still be on its way
	if (window->mapped && !event->override_redirect)
		return;
	window->x = event->x;
	window->y = event->y;
	window->width = event->width;
	window->height = event->height;
	if (window->popup)
		view_move(&window->popup->base, event->x, event->y);
}

static void
configure_request(xcb_configure_request_event_t *event)
{
	struct xwl_window *window = find_window(event->window);
	uint32_t values[7], mask = 0, count = 0;
	int32_t x, y;
	uint32_t width, height;

	if (!window || !window->mapped || !window->managed) {
		// not up yet, the client has it as it likes
#define TAKE(bit, value)                                                                                               \
	if (event->value_mask & (bit)) {                                                                                   \
		mask |= (bit);                                                                                                 \
		values[count++] = (uint32_t)(value);                                                                           \
	}
		TAKE(XCB_CONFIG_WINDOW_X, event->x)
		TAKE(XCB_CONFIG_WINDOW_Y, event->y)
		TAKE(XCB_CONFIG_WINDOW_WIDTH, event->width)
		TAKE(XCB_CONFIG_WINDOW_HEIGHT, event->height)
		TAKE(XCB_CONFIG_WINDOW_BORDER_WIDTH, event->border_width)
#undef TAKE
		xcb_configure_window(xwm.connection, event->window, mask, values);
		if (window) {
			window->x = mask & XCB_CONFIG_WINDOW_X ? event->x : window->x;
			window->y = mask & XCB_CONFIG_WINDOW_Y ? event->y : window->y;
			window->width = mask & XCB_CONFIG_WINDOW_WIDTH ? event->width : window->width;
			window->height = mask & XCB_CONFIG_WINDOW_HEIGHT ? event->height : window->height;
		}
		return;
	}

	if (event->value_mask & XCB_CONFIG_WINDOW_STACK_MODE && event->stack_mode == XCB_STACK_MODE_ABOVE)
		raise_window(window->window.view);
	// maximized and full screen windows keep their place and size
	if (window->window.mode != WINDOW_MODE_STACKED || window->window.resize.interaction.active) {
		send_configure_notify(window);
		return;
	}
	x = event->value_mask & XCB_CONFIG_WINDOW_X ? event->x : window->x;
	y = event->value_mask & XCB_CONFIG_WINDOW_Y ? event->y : window->y;
	width = event->value_mask & XCB_CONFIG_WINDOW_WIDTH ? event->width : window->width;
	height = event->value_mask & XCB_CONFIG_WINDOW_HEIGHT ? event->height : window->height;
	// the position is the frame's unless the client asked for static gravity
	if (event->value_mask & XCB_CONFIG_WINDOW_Y && window->gravity != XCB_GRAVITY_STATIC)
		y += strip_height(window);
	if (event->value_mask & XCB_CONFIG_WINDOW_Y && wm.workarea.height)
		y = MAX(y, wm.workarea.y + strip_height(window));
	if (x == window->x && y == window->y && width == window->width && height == window->height) {
		send_configure_notify(window);
		return;
	}
	move_resize(window, x, y, width, height);
	window->window.resize.settling = false;
	view_move(&window->window.view->base, x, y);
}

// one question per property is on its way at most, a client that changes it all the time gets no more
static void
fetch_again(struct xwl_window *window, xcb_atom_t atom)
{
	struct request *request;

	wl_list_for_each(request, &wm.requests, link) {
		if (!request->other && request->id == window->id && request->generation == window->generation &&
		    request->arg == atom) {
			request->outdated = true;
			return;
		}
	}
	fetch(window, atom, handle_property);
}

static void
property_notify(xcb_property_notify_event_t *event)
{
	struct xwl_window *window;

	if (xwm_selection_property(event) || !(window = find_window(event->window)) || !is_watched(event->atom))
		return;
	fetch_again(window, event->atom);
	// the reply only says the new name is gone, the old one has to be read again
	if (event->atom == ATOM(_NET_WM_NAME) && event->state == XCB_PROPERTY_DELETE)
		fetch_again(window, XCB_ATOM_WM_NAME);
}

static void
change_state(struct xwl_window *window, const uint32_t *data)
{
	enum { REMOVE, ADD, TOGGLE };
	bool maximize = false;

	for (int i = 1; i <= 2; i++) {
		xcb_atom_t atom = data[i];

		if (atom == ATOM(_NET_WM_STATE_FULLSCREEN)) {
			bool on = window->window.mode == WINDOW_MODE_FULLSCREEN;

			set_fullscreen(window, data[0] == TOGGLE ? !on : data[0] == ADD);
		} else if (atom == ATOM(_NET_WM_STATE_MODAL)) {
			window->modal = data[0] == TOGGLE ? !window->modal : data[0] == ADD;
			apply_parent(window);
			write_net_state(window);
		} else if (atom == ATOM(_NET_WM_STATE_MAXIMIZED_VERT) || atom == ATOM(_NET_WM_STATE_MAXIMIZED_HORZ)) {
			maximize = true;
		}
	}
	// there is no half maximized here, either direction means both
	if (maximize && window->window.mode != WINDOW_MODE_FULLSCREEN)
		pd_decoration_set_zoomed(&window->window, data[0] == TOGGLE ? !is_maximized(window) : data[0] == ADD);
}

static void
start_move_resize(struct xwl_window *window, uint32_t direction)
{
	// top left, top, top right, right, bottom right, bottom, bottom left, left
	static const uint32_t edges[] = {
	    SWC_WINDOW_EDGE_TOP | SWC_WINDOW_EDGE_LEFT,     SWC_WINDOW_EDGE_TOP,
	    SWC_WINDOW_EDGE_TOP | SWC_WINDOW_EDGE_RIGHT,    SWC_WINDOW_EDGE_RIGHT,
	    SWC_WINDOW_EDGE_BOTTOM | SWC_WINDOW_EDGE_RIGHT, SWC_WINDOW_EDGE_BOTTOM,
	    SWC_WINDOW_EDGE_BOTTOM | SWC_WINDOW_EDGE_LEFT,  SWC_WINDOW_EDGE_LEFT,
	};
	struct wl_array *buttons = &swc.seat->pointer->buttons;
	struct button *button;

	if (direction == MOVERESIZE_CANCEL) {
		swc_window_end_move(&window->window.base);
		swc_window_end_resize(&window->window.base);
		return;
	}
	// it lasts as long as the button that started it, without one there is nothing to end it
	if (buttons->size < sizeof(*button) || swc.seat->pointer->focus.client != swc_xserver.client)
		return;
	button = (struct button *)((char *)buttons->data + buttons->size) - 1;
	if (direction == MOVERESIZE_MOVE)
		window_begin_move(&window->window, button);
	else if (direction < ARRAY_LENGTH(edges))
		window_begin_resize(&window->window, edges[direction], button);
}

static void
client_message(xcb_client_message_event_t *event)
{
	struct xwl_window *window = find_window(event->window);
	const uint32_t *data = event->data.data32;

	if (!window || event->format != 32)
		return;
	if (event->type == ATOM(WL_SURFACE_SERIAL)) {
		handle_surface_serial(window, (uint64_t)data[1] << 32 | data[0]);
	} else if (event->type == ATOM(_NET_REQUEST_FRAME_EXTENTS)) {
		write_frame_extents(window);
	} else if (!window->managed) {
		return;
	} else if (event->type == ATOM(_NET_WM_STATE)) {
		change_state(window, data);
	} else if (event->type == ATOM(_NET_ACTIVE_WINDOW)) {
		window_activate(&window->window);
	} else if (event->type == ATOM(_NET_CLOSE_WINDOW)) {
		close_(&window->window);
	} else if (event->type == ATOM(WM_CHANGE_STATE)) {
		if (data[0] == WM_STATE_ICONIC)
			window_set_minimized(&window->window, true);
	} else if (event->type == ATOM(_NET_WM_MOVERESIZE)) {
		start_move_resize(window, data[2]);
	}
}

// a client that takes the focus for another of its windows gets it back where the desktop has it
static void
focus_in(xcb_focus_in_event_t *event)
{
	if (event->mode == XCB_NOTIFY_MODE_GRAB || event->mode == XCB_NOTIFY_MODE_UNGRAB ||
	    event->detail == XCB_NOTIFY_DETAIL_POINTER || event->detail == XCB_NOTIFY_DETAIL_INFERIOR)
		return;
	if (!wm.focus || event->event == wm.focus->id || wm.focus->take_focus || !find_window(event->event))
		return;
	xcb_set_input_focus(xwm.connection, XCB_INPUT_FOCUS_POINTER_ROOT, wm.focus->id, XCB_CURRENT_TIME);
}

static void
handle_event(xcb_generic_event_t *event)
{
	uint8_t type = event->response_type & ~0x80;

	// ICCCM and EWMH have clients send these three, any other that a client sent is made up
	if (event->response_type & 0x80 && type != XCB_CLIENT_MESSAGE && type != XCB_SELECTION_NOTIFY &&
	    type != XCB_UNMAP_NOTIFY)
		return;
	switch (type) {
	case XCB_CREATE_NOTIFY: {
		xcb_create_notify_event_t *create = (void *)event;

		add_window(create->window, create->x, create->y, create->width, create->height, create->override_redirect);
		break;
	}
	case XCB_DESTROY_NOTIFY:
		remove_window(((xcb_destroy_notify_event_t *)event)->window);
		break;
	case XCB_REPARENT_NOTIFY: {
		xcb_reparent_notify_event_t *reparent = (void *)event;

		// embedded in another window it is no window of the desktop any more
		if (reparent->parent == xwm.screen->root)
			add_window(reparent->window, reparent->x, reparent->y, 1, 1, reparent->override_redirect);
		else
			remove_window(reparent->window);
		break;
	}
	case XCB_MAP_REQUEST:
		map_request((void *)event);
		break;
	case XCB_MAP_NOTIFY:
		map_notify((void *)event);
		break;
	case XCB_UNMAP_NOTIFY:
		unmap_notify((void *)event);
		break;
	case XCB_CONFIGURE_NOTIFY:
		configure_notify((void *)event);
		break;
	case XCB_CONFIGURE_REQUEST:
		configure_request((void *)event);
		break;
	case XCB_PROPERTY_NOTIFY:
		property_notify((void *)event);
		break;
	case XCB_CLIENT_MESSAGE:
		client_message((void *)event);
		break;
	case XCB_FOCUS_IN:
		focus_in((void *)event);
		break;
	default:
		xwm_selection_event(event);
		break;
	}
}

static int
connection_data(int fd, uint32_t mask, void *data)
{
	xcb_generic_event_t *event;
	int count = 0;
	bool more;

	(void)fd;
	(void)data;
	if (wm.lost)
		return 0;
	if (mask)
		wm.events_left = EVENTS_PER_ROUND;
	// also called without anything to read, for events a write has already taken off the socket
	do {
		more = handle_replies();
		while (wm.events_left > 0 &&
		       (event = mask ? xcb_poll_for_event(xwm.connection) : xcb_poll_for_queued_event(xwm.connection))) {
			wm.events_left--;
			handle_event(event);
			free(event);
			more = true;
		}
		count += more;
	} while (more && wm.events_left > 0);

	if (xcb_connection_has_error(xwm.connection)) {
		wm.lost = true;
		xserver_wm_lost();
		return 0;
	}
	if (count) {
		write_workarea();
		xcb_flush(xwm.connection);
	}
	// what is left may be off the socket already, so a timer goes on with it
	if (wm.events_left <= 0) {
		wl_event_source_timer_update(wm.resume_timer, 1);
		return 0;
	}
	return count;
}

static int
handle_resume(void *data)
{
	(void)data;
	wm.events_left = EVENTS_PER_ROUND;
	while (connection_data(0, 0, NULL))
		;
	return 0;
}

/* for the compositor */

// X menus hold a pointer grab, but a press on another client's window never gets to the X server
void
xwm_press_outside(uint32_t time)
{
	struct pointer *pointer = swc.seat->pointer;
	struct xwl_window *window, *menu = NULL;
	wl_fixed_t x = pointer->x, y = pointer->y;

	if (!xwm.connection || pointer->focus.client == swc_xserver.client)
		return;
	// old programs give their menus no type, only what is surely none is left out
	wl_list_for_each(window, &wm.windows, link) {
		if (window->popup && window->type != ATOM(_NET_WM_WINDOW_TYPE_TOOLTIP) &&
		    window->type != ATOM(_NET_WM_WINDOW_TYPE_NOTIFICATION) && window->type != ATOM(_NET_WM_WINDOW_TYPE_DND))
			menu = window;
	}
	if (!menu)
		return;
	// told as a press in the screen's corner under the menu bar, where no X window is that it could hit
	pointer->x = pointer->y = 0;
	pointer_set_focus(pointer, menu->popup);
	swc_pointer_send_button(time, 0x110, WL_POINTER_BUTTON_STATE_PRESSED);
	swc_pointer_send_button(time, 0x110, WL_POINTER_BUTTON_STATE_RELEASED);
	pointer->x = x;
	pointer->y = y;
	pointer_set_focus(pointer, NULL);
}

// windows without a cursor of their own show the root's, which is a black cross until someone sets it
static void
set_root_cursor(void)
{
	uint32_t width, height, value;
	int32_t hotspot_x, hotspot_y;
	const uint32_t *arrow = pointer_arrow(&width, &height, &hotspot_x, &hotspot_y);
	xcb_connection_t *c = xwm.connection;
	xcb_render_query_pict_formats_reply_t *formats;
	xcb_render_pictformat_t format = 0;
	xcb_pixmap_t pixmap;
	xcb_gcontext_t gc;
	xcb_render_picture_t picture;
	xcb_cursor_t cursor;

	formats = xcb_render_query_pict_formats_reply(c, xcb_render_query_pict_formats(c), NULL);
	if (!formats)
		return;
	for (xcb_render_pictforminfo_iterator_t i = xcb_render_query_pict_formats_formats_iterator(formats); i.rem;
	     xcb_render_pictforminfo_next(&i)) {
		if (i.data->type == XCB_RENDER_PICT_TYPE_DIRECT && i.data->depth == 32 && i.data->direct.alpha_mask == 0xff &&
		    i.data->direct.alpha_shift == 24 && i.data->direct.red_shift == 16 && i.data->direct.blue_shift == 0)
			format = i.data->id;
	}
	free(formats);
	if (!format)
		return;

	pixmap = xcb_generate_id(c);
	gc = xcb_generate_id(c);
	picture = xcb_generate_id(c);
	cursor = xcb_generate_id(c);
	xcb_create_pixmap(c, 32, pixmap, xwm.screen->root, width, height);
	xcb_create_gc(c, gc, pixmap, 0, NULL);
	xcb_put_image(c, XCB_IMAGE_FORMAT_Z_PIXMAP, pixmap, gc, width, height, 0, 0, 0, 32, width * height * 4,
	              (const uint8_t *)arrow);
	xcb_render_create_picture(c, picture, pixmap, format, 0, NULL);
	xcb_render_create_cursor(c, cursor, picture, hotspot_x, hotspot_y);
	value = cursor;
	xcb_change_window_attributes(c, xwm.screen->root, XCB_CW_CURSOR, &value);
	xcb_free_cursor(c, cursor);
	xcb_render_free_picture(c, picture);
	xcb_free_gc(c, gc);
	xcb_free_pixmap(c, pixmap);
}

static void
flush_idle(void *data)
{
	(void)data;
	wm.flush_source = NULL;
	if (wm.lost)
		return;
	xcb_flush(xwm.connection);
	while (connection_data(0, 0, NULL))
		;
}

// a write takes events off the socket as well, and nothing would wake us for those. So the write waits for
// the end of this round of the event loop and is followed by a look at what came with it
void
xwm_flush(void)
{
	if (xwm.connection && !wm.flush_source)
		wm.flush_source = wl_event_loop_add_idle(swc.event_loop, flush_idle, NULL);
}

bool
xwm_initialize(int fd)
{
	xcb_intern_atom_cookie_t atom_cookies[ATOM_COUNT];
	xcb_void_cookie_t redirect_cookie, composite_cookie;
	xcb_xfixes_query_version_cookie_t xfixes_cookie;
	xcb_xfixes_query_version_reply_t *xfixes_version;
	xcb_generic_error_t *error;
	uint32_t mask, values[2];

	memset(&xwm, 0, sizeof(xwm));
	memset(&wm, 0, sizeof(wm));
	wl_list_init(&wm.windows);
	wl_list_init(&wm.unmatched);
	wl_list_init(&wm.requests);

	// the server has just said it is ready, so these few answers come at once
	xwm.connection = xcb_connect_to_fd(fd, NULL);
	if (xcb_connection_has_error(xwm.connection)) {
		ERROR("xwm: Could not connect to X server\n");
		goto error;
	}
	xwm.screen = xcb_setup_roots_iterator(xcb_get_setup(xwm.connection)).data;
	xcb_prefetch_extension_data(xwm.connection, &xcb_composite_id);
	xcb_prefetch_extension_data(xwm.connection, &xcb_xfixes_id);
	for (int i = 0; i < ATOM_COUNT; i++)
		atom_cookies[i] = xcb_intern_atom(xwm.connection, 0, strlen(atom_names[i]), atom_names[i]);
	for (int i = 0; i < ATOM_COUNT; i++) {
		xcb_intern_atom_reply_t *reply = xcb_intern_atom_reply(xwm.connection, atom_cookies[i], NULL);

		if (!reply) {
			ERROR("xwm: Failed to get atom %s\n", atom_names[i]);
			goto error;
		}
		xwm.atoms[i] = reply->atom;
		free(reply);
	}

	xwm.composite = xcb_get_extension_data(xwm.connection, &xcb_composite_id);
	xwm.xfixes = xcb_get_extension_data(xwm.connection, &xcb_xfixes_id);
	if (!xwm.composite || !xwm.composite->present || !xwm.xfixes || !xwm.xfixes->present) {
		ERROR("xwm: X server does not have the composite and xfixes extensions\n");
		goto error;
	}
	xfixes_cookie = xcb_xfixes_query_version(xwm.connection, 6, 0);
	xfixes_version = xcb_xfixes_query_version_reply(xwm.connection, xfixes_cookie, NULL);
	// the server exits after its last client, the window manager does not count as one
	if (xfixes_version && xfixes_version->major_version >= 6)
		xcb_xfixes_set_client_disconnect_mode(xwm.connection, XCB_XFIXES_CLIENT_DISCONNECT_FLAGS_TERMINATE);
	free(xfixes_version);

	mask = ROOT_EVENTS;
	redirect_cookie = xcb_change_window_attributes_checked(xwm.connection, xwm.screen->root, XCB_CW_EVENT_MASK, &mask);
	composite_cookie = xcb_composite_redirect_subwindows_checked(xwm.connection, xwm.screen->root,
	                                                             XCB_COMPOSITE_REDIRECT_MANUAL);
	if ((error = xcb_request_check(xwm.connection, redirect_cookie)) ||
	    (error = xcb_request_check(xwm.connection, composite_cookie))) {
		ERROR("xwm: Could not take over the root window: %u\n", error->error_code);
		free(error);
		goto error;
	}

	// root may use the session's display too, as with sudo in a terminal
	xcb_change_hosts(xwm.connection, XCB_HOST_MODE_INSERT, XCB_FAMILY_SERVER_INTERPRETED, 14,
	                 (const uint8_t *)"localuser\0root");

	set_root_cursor();

	wm.check = xcb_generate_id(xwm.connection);
	xcb_create_window(xwm.connection, 0, wm.check, xwm.screen->root, -10, -10, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_ONLY,
	                  XCB_COPY_FROM_PARENT, 0, NULL);
	set_property(wm.check, ATOM(_NET_SUPPORTING_WM_CHECK), XCB_ATOM_WINDOW, 1, &wm.check);
	set_property(xwm.screen->root, ATOM(_NET_SUPPORTING_WM_CHECK), XCB_ATOM_WINDOW, 1, &wm.check);
	xcb_change_property(xwm.connection, XCB_PROP_MODE_REPLACE, wm.check, ATOM(_NET_WM_NAME), ATOM(UTF8_STRING), 8, 5,
	                    "Argon");
	// keyboard input goes here while no X window has the focus
	wm.no_focus = xcb_generate_id(xwm.connection);
	values[0] = 1;
	xcb_create_window(xwm.connection, 0, wm.no_focus, xwm.screen->root, -10, -10, 1, 1, 0,
	                  XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, XCB_CW_OVERRIDE_REDIRECT, values);
	xcb_map_window(xwm.connection, wm.no_focus);
	xcb_set_input_focus(xwm.connection, XCB_INPUT_FOCUS_POINTER_ROOT, wm.no_focus, XCB_CURRENT_TIME);

	set_property(xwm.screen->root, ATOM(_NET_SUPPORTED), XCB_ATOM_ATOM, ATOM_LAST_SUPPORTED - ATOM_FIRST_SUPPORTED + 1,
	             &xwm.atoms[ATOM_FIRST_SUPPORTED]);
	values[0] = 1;
	set_property(xwm.screen->root, ATOM(_NET_NUMBER_OF_DESKTOPS), XCB_ATOM_CARDINAL, 1, values);
	values[0] = 0;
	set_property(xwm.screen->root, ATOM(_NET_CURRENT_DESKTOP), XCB_ATOM_CARDINAL, 1, values);
	write_workarea();
	write_active_window();
	write_client_list();

	xwm_selection_initialize();

	wm.events_left = EVENTS_PER_ROUND;
	wm.resume_timer = wl_event_loop_add_timer(swc.event_loop, handle_resume, NULL);
	wm.source = wl_event_loop_add_fd(swc.event_loop, fd, WL_EVENT_READABLE, &connection_data, NULL);
	if (!wm.source || !wm.resume_timer) {
		ERROR("xwm: Failed to create X connection event source\n");
		xwm_selection_finalize();
		goto error;
	}
	wl_event_source_check(wm.source);

	// a compositing manager lets clients use windows with an alpha channel
	xcb_set_selection_owner(xwm.connection, wm.check, ATOM(_NET_WM_CM_S0), XCB_CURRENT_TIME);
	// Xwayland accepts X clients from here on
	xcb_set_selection_owner(xwm.connection, wm.check, ATOM(WM_S0), XCB_CURRENT_TIME);
	xwm_flush();
	return true;

error:
	if (wm.source)
		wl_event_source_remove(wm.source);
	if (wm.resume_timer)
		wl_event_source_remove(wm.resume_timer);
	if (wm.flush_source)
		wl_event_source_remove(wm.flush_source);
	wm.flush_source = NULL;
	xcb_disconnect(xwm.connection);
	xwm.connection = NULL;
	return false;
}

void
xwm_finalize(void)
{
	struct xwl_window *window, *tmp;
	struct unmatched *unmatched, *next;
	struct request *request, *after;

	if (!xwm.connection)
		return;
	xwm_selection_finalize();
	wl_list_for_each_safe(window, tmp, &wm.windows, link)
		remove_window(window->id);
	wl_list_for_each_safe(unmatched, next, &wm.unmatched, link)
		handle_unmatched_destroy(&unmatched->destroy, NULL);
	wl_list_for_each_safe(request, after, &wm.requests, link) {
		wl_list_remove(&request->link);
		if (request->other)
			request->other(request->data, NULL);
		free(request);
	}
	wl_event_source_remove(wm.source);
	wl_event_source_remove(wm.resume_timer);
	if (wm.flush_source)
		wl_event_source_remove(wm.flush_source);
	wm.flush_source = NULL;
	free(wm.stack);
	wm.stack = NULL;
	xcb_disconnect(xwm.connection);
	xwm.connection = NULL;
}
