// xwayland_shell.c - xwayland-shell-v1, which wl_surface belongs to which X11 window
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "xwayland_shell.h"
#include "internal.h"
#include "surface.h"
#include "util.h"
#include "xserver.h"
#include "xwm.h"

#include "xwayland-shell-v1-server-protocol.h"
#include <stdlib.h>
#include <wayland-server.h>

struct xwayland_surface {
	struct wl_resource *resource;
	struct surface *surface;
	struct wl_listener surface_destroy, commit;
	uint64_t serial;
	bool pending, set;
};

static void
detach(struct xwayland_surface *xsurface)
{
	if (!xsurface->surface)
		return;
	wl_list_remove(&xsurface->surface_destroy.link);
	wl_list_remove(&xsurface->commit.link);
	xsurface->surface = NULL;
}

static void
handle_surface_destroy(struct wl_listener *listener, void *data)
{
	struct xwayland_surface *xsurface = wl_container_of(listener, xsurface, surface_destroy);

	(void)data;
	detach(xsurface);
}

// the serial counts from the surface's next commit on
static void
handle_commit(struct wl_listener *listener, void *data)
{
	struct xwayland_surface *xsurface = wl_container_of(listener, xsurface, commit);

	(void)data;
	if (!xsurface->pending)
		return;
	xsurface->pending = false;
	xwm_surface_ready(xsurface->surface, xsurface->serial);
}

static void
set_serial(struct wl_client *client, struct wl_resource *resource, uint32_t lo, uint32_t hi)
{
	struct xwayland_surface *xsurface = wl_resource_get_user_data(resource);

	(void)client;
	if (xsurface->set) {
		wl_resource_post_error(resource, XWAYLAND_SURFACE_V1_ERROR_ALREADY_ASSOCIATED,
		                       "the surface already has a serial");
		return;
	}
	xsurface->serial = (uint64_t)hi << 32 | lo;
	xsurface->set = xsurface->pending = true;
}

static const struct xwayland_surface_v1_interface surface_impl = {
	.set_serial = set_serial,
	.destroy = destroy_resource,
};

static void
surface_resource_destroyed(struct wl_resource *resource)
{
	struct xwayland_surface *xsurface = wl_resource_get_user_data(resource);

	detach(xsurface);
	free(xsurface);
}

static void
get_xwayland_surface(struct wl_client *client, struct wl_resource *resource, uint32_t id,
                     struct wl_resource *surface_resource)
{
	struct surface *surface = wl_resource_get_user_data(surface_resource);
	struct xwayland_surface *xsurface = calloc(1, sizeof(*xsurface));

	if (!xsurface) {
		wl_resource_post_no_memory(resource);
		return;
	}
	xsurface->resource = wl_resource_create(client, &xwayland_surface_v1_interface,
	                                        wl_resource_get_version(resource), id);
	if (!xsurface->resource) {
		free(xsurface);
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_resource_set_implementation(xsurface->resource, &surface_impl, xsurface, surface_resource_destroyed);
	if (!surface_set_role(surface, xsurface->resource)) {
		wl_resource_post_error(resource, XWAYLAND_SHELL_V1_ERROR_ROLE, "the surface already has a role");
		return;
	}
	xsurface->surface = surface;
	xsurface->surface_destroy.notify = handle_surface_destroy;
	wl_resource_add_destroy_listener(surface->resource, &xsurface->surface_destroy);
	xsurface->commit.notify = handle_commit;
	wl_signal_add(&surface->signal.commit, &xsurface->commit);
}

static const struct xwayland_shell_v1_interface shell_impl = {
	.destroy = destroy_resource,
	.get_xwayland_surface = get_xwayland_surface,
};

static void
bind_shell(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &xwayland_shell_v1_interface, version, id);

	(void)data;
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &shell_impl, NULL, NULL);
}

// the global is only for our own Xwayland, no other client gets to see it
static bool
filter(const struct wl_client *client, const struct wl_global *global, void *data)
{
	return global != data || client == swc_xserver.client;
}

struct wl_global *
xwayland_shell_create(struct wl_display *display)
{
	struct wl_global *global = wl_global_create(display, &xwayland_shell_v1_interface, 1, NULL, bind_shell);

	if (global)
		wl_display_set_global_filter(display, filter, global);
	return global;
}
