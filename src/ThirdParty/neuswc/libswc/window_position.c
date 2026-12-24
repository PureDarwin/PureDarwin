#include "window_position.h"
#include "surface.h"
#include "util.h"
#include "view.h"
#include "compositor.h"
#include "window.h"
#include "swc.h"
#include "internal.h"
#include "screen.h"
#include "output_management.h"
#include "seat.h"
#include "keyboard.h"

#include "pd-window-position-v1-server-protocol.h"
#include <stdlib.h>
#include <wayland-server.h>

#define SHIELDING_LEVEL 2147483630

// one per window a client asked about, it follows the surface's view and reports each move
struct window_position {
	struct wl_resource *resource;
	struct view *view;
	struct view_handler handler;
	struct wl_listener surface_destroy;
	// a window's view goes away with its role, which can be long before the surface does
	struct wl_listener view_destroy;
	// the first placement is the new window's, later ones are the app moving it
	bool placed;
};

static void
send_position(struct window_position *position)
{
	if (position->view)
		pd_window_position_v1_send_position(position->resource, position->view->geometry.x, position->view->geometry.y);
}

static void
handle_move(struct view_handler *handler)
{
	struct window_position *position = wl_container_of(handler, position, handler);

	send_position(position);
}

static const struct view_handler_impl handler_impl = {
	.move = handle_move,
};

static void
detach(struct window_position *position)
{
	if (!position->view)
		return;
	wl_list_remove(&position->handler.link);
	wl_list_remove(&position->surface_destroy.link);
	wl_list_remove(&position->view_destroy.link);
	position->view = NULL;
}

static void
handle_view_destroy(struct wl_listener *listener, void *data)
{
	struct window_position *position = wl_container_of(listener, position, view_destroy);

	detach(position);
}

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct window_position *position = wl_container_of(listener, position, surface_destroy);

	detach(position);
}

// the client's own placement, only windows take it, a layer surface is anchored instead
static void
set_position(struct wl_client *client, struct wl_resource *resource, int32_t x, int32_t y)
{
	struct window_position *position = wl_resource_get_user_data(resource);
	struct compositor_view *view = position->view ? compositor_view(position->view) : NULL;

	if (view && view->window) {
		if (!position->placed)
			cascade_position(view, &x, &y);
		position->placed = true;
		swc_window_set_position(&view->window->base, x, y);
	}
}

// a window at the shielding level covers the bars. One that drops from there goes behind the window with the focus
static bool
layer_window(struct compositor_view *view, bool covers)
{
	struct compositor_view *focus = swc.seat->keyboard->focus.view;
	uint32_t layer = covers ? STACK_LAYER_OVERLAY : STACK_LAYER_NORMAL;

	if (view->stack_layer == layer)
		return false;
	compositor_view_set_stack_layer(view, layer, true);
	if (!covers && focus && focus != view && focus->window)
		raise_window(focus);
	return true;
}

// a modal or floating panel is raised over its app at once and kept there by raise_window
static void
set_level(struct wl_client *client, struct wl_resource *resource, int32_t level)
{
	struct window_position *position = wl_resource_get_user_data(resource);
	struct compositor_view *view = position->view ? compositor_view(position->view) : NULL;

	if (!view)
		return;
	view->pd_level = level;
	if (view->window && wl_resource_get_version(resource) >= 3 && layer_window(view, level >= SHIELDING_LEVEL))
		return;
	if (view->window && view->visible)
		raise_window(view);
}

// handled as a click on the window, so the window manager raises and focuses it
static void
activate(struct wl_client *client, struct wl_resource *resource)
{
	struct window_position *position = wl_resource_get_user_data(resource);
	struct compositor_view *view = position->view ? compositor_view(position->view) : NULL;

	if (view && view->window)
		window_clicked(view->window);
}

static const struct pd_window_position_v1_interface position_impl = {
	.destroy = destroy_resource,
	.set_position = set_position,
	.set_level = set_level,
	.activate = activate,
};

static void
position_destroyed(struct wl_resource *resource)
{
	struct window_position *position = wl_resource_get_user_data(resource);

	detach(position);
	free(position);
}

static void
get_window_position(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface_resource)
{
	struct surface *surface = wl_resource_get_user_data(surface_resource);
	struct window_position *position = calloc(1, sizeof(*position));

	if (!position) {
		wl_resource_post_no_memory(resource);
		return;
	}
	position->resource = wl_resource_create(client, &pd_window_position_v1_interface, wl_resource_get_version(resource), id);
	if (!position->resource) {
		free(position);
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_resource_set_implementation(position->resource, &position_impl, position, position_destroyed);
	// a surface gets its view when its window role is made, asked for later than that it has one
	if (surface->view && compositor_view(surface->view)) {
		position->view = surface->view;
		position->view_destroy.notify = handle_view_destroy;
		wl_signal_add(&compositor_view(surface->view)->destroy_signal, &position->view_destroy);
		position->handler.impl = &handler_impl;
		wl_list_insert(&position->view->handlers, &position->handler.link);
		position->surface_destroy.notify = handle_surface_destroy;
		wl_resource_add_destroy_listener(surface->resource, &position->surface_destroy);
		send_position(position);
	}
}

static void
keep_display_mode(struct wl_client *client, struct wl_resource *resource)
{
	output_management_keep_mode(client);
}

static const struct pd_window_position_manager_v1_interface manager_impl = {
	.destroy = destroy_resource,
	.get_window_position = get_window_position,
	.keep_display_mode = keep_display_mode,
};

// managers bound at version 2 or later, told about the usable area
static struct wl_list managers = { &managers, &managers };

static void
send_usable_area(struct wl_resource *resource)
{
	struct screen *screen;
	struct swc_rectangle *area;

	if (wl_list_empty(&swc.screens))
		return;
	screen = wl_container_of(swc.screens.next, screen, link);
	area = &screen->base.usable_geometry;
	pd_window_position_manager_v1_send_usable_area(resource, area->x, area->y, area->width, area->height);
}

static void
unlink_manager(struct wl_resource *resource)
{
	wl_list_remove(wl_resource_get_link(resource));
}

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &pd_window_position_manager_v1_interface, version, id);

	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	if (version < 2) {
		wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, unlink_manager);
	wl_list_insert(&managers, wl_resource_get_link(resource));
	send_usable_area(resource);
}

void
window_position_usable_area_changed(void)
{
	struct wl_resource *resource;

	wl_resource_for_each(resource, &managers)
	    send_usable_area(resource);
}

struct wl_global *
window_position_create(struct wl_display *display)
{
	return wl_global_create(display, &pd_window_position_manager_v1_interface, 4, NULL, bind_manager);
}

bool
window_position_modes_are_temporary(struct wl_client *client)
{
	struct wl_resource *resource = wl_resource_find_for_client(&managers, client);

	return resource && wl_resource_get_version(resource) >= 4;
}
