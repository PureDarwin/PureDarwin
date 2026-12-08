#include "viewporter.h"
#include "surface.h"
#include "util.h"

#include "viewporter-server-protocol.h"
#include <wayland-server.h>
#include <stdlib.h>

/* wp_viewporter, enough for clients that use it to size surfaces 1:1. The source
 * rectangle and destination size are checked and kept, the compositor draws
 * surfaces at their buffer size and does not scale them. */
struct viewport {
	struct wl_resource *resource;
	struct surface *surface;
	struct wl_listener surface_destroy;
};

static void
destroy_viewport(struct wl_client *client, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void
set_destination(struct wl_client *client, struct wl_resource *resource, int32_t width, int32_t height)
{
	struct viewport *viewport = wl_resource_get_user_data(resource);

	if (!viewport->surface) {
		wl_resource_post_error(resource, WP_VIEWPORT_ERROR_NO_SURFACE, "the surface is gone");
		return;
	}
	if ((width == -1 && height == -1) || (width > 0 && height > 0))
		return;
	wl_resource_post_error(resource, WP_VIEWPORT_ERROR_BAD_VALUE, "bad destination size");
}

static void
set_source(struct wl_client *client, struct wl_resource *resource, wl_fixed_t x, wl_fixed_t y,
           wl_fixed_t width, wl_fixed_t height)
{
	struct viewport *viewport = wl_resource_get_user_data(resource);
	wl_fixed_t unset = wl_fixed_from_int(-1);

	if (!viewport->surface) {
		wl_resource_post_error(resource, WP_VIEWPORT_ERROR_NO_SURFACE, "the surface is gone");
		return;
	}
	if (x == unset && y == unset && width == unset && height == unset)
		return;
	if (x >= 0 && y >= 0 && width > 0 && height > 0)
		return;
	wl_resource_post_error(resource, WP_VIEWPORT_ERROR_BAD_VALUE, "bad source rectangle");
}

static const struct wp_viewport_interface viewport_impl = {
	.destroy = destroy_viewport,
	.set_destination = set_destination,
	.set_source = set_source,
};

static void
viewport_resource_destroyed(struct wl_resource *resource)
{
	struct viewport *viewport = wl_resource_get_user_data(resource);

	if (viewport->surface)
		wl_list_remove(&viewport->surface_destroy.link);
	free(viewport);
}

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct viewport *viewport = wl_container_of(listener, viewport, surface_destroy);

	viewport->surface = NULL;
}

static void
get_viewport(struct wl_client *client, struct wl_resource *resource, uint32_t id,
             struct wl_resource *surface_resource)
{
	struct surface *surface = wl_resource_get_user_data(surface_resource);
	struct viewport *viewport;
	struct wl_listener *listener;

	/* one viewport per surface */
	listener = wl_resource_get_destroy_listener(surface_resource, handle_surface_destroy);
	if (listener) {
		wl_resource_post_error(resource, WP_VIEWPORTER_ERROR_VIEWPORT_EXISTS,
		                       "the surface already has a viewport");
		return;
	}
	viewport = calloc(1, sizeof(*viewport));
	if (!viewport) {
		wl_resource_post_no_memory(resource);
		return;
	}
	viewport->resource = wl_resource_create(client, &wp_viewport_interface,
	                                        wl_resource_get_version(resource), id);
	if (!viewport->resource) {
		free(viewport);
		wl_resource_post_no_memory(resource);
		return;
	}
	viewport->surface = surface;
	viewport->surface_destroy.notify = handle_surface_destroy;
	wl_resource_add_destroy_listener(surface_resource, &viewport->surface_destroy);
	wl_resource_set_implementation(viewport->resource, &viewport_impl, viewport, viewport_resource_destroyed);
}

static void
destroy_manager(struct wl_client *client, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static const struct wp_viewporter_interface manager_impl = {
	.destroy = destroy_manager,
	.get_viewport = get_viewport,
};

static void
bind_manager(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &wp_viewporter_interface, version, id);

	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &manager_impl, NULL, NULL);
}

struct wl_global *
viewporter_create(struct wl_display *display)
{
	return wl_global_create(display, &wp_viewporter_interface, 1, NULL, bind_manager);
}
