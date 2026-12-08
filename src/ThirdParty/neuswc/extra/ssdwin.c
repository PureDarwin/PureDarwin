/*
 * ssdwin - a plain xdg toplevel that asks for server side decorations, for testing
 * how the compositor frames windows that are not AppKit's.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <wayland-client.h>

#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "xdg-shell-client-protocol.h"

static struct wl_compositor *compositor;
static struct wl_shm *shm;
static struct xdg_wm_base *wm_base;
static struct zxdg_decoration_manager_v1 *deco_manager;
static struct wl_surface *surface;
static int width = 480, height = 300, dark;
static int configured;

static void
paint(void)
{
	size_t stride = (size_t)width * 4, size = stride * height;
	char path[] = "/tmp/ssdwin-XXXXXX";
	int fd = mkstemp(path);
	uint32_t *px;
	struct wl_shm_pool *pool;
	struct wl_buffer *buffer;

	if (fd < 0)
		return;
	unlink(path);
	if (ftruncate(fd, size) < 0)
		return;
	px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	if (px == MAP_FAILED)
		return;
	// a flat field with a one pixel border, so the shape of the window shows
	for (int y = 0; y < height; y++) {
		for (int x = 0; x < width; x++) {
			int edge = x == 0 || y == 0 || x == width - 1 || y == height - 1;
			px[y * width + x] = edge ? 0xff3060c0 : (dark ? 0xff202020 : 0xfff4f4f4);
		}
	}
	munmap(px, size);
	pool = wl_shm_create_pool(shm, fd, size);
	buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);
	wl_shm_pool_destroy(pool);
	close(fd);
	wl_surface_attach(surface, buffer, 0, 0);
	wl_surface_damage(surface, 0, 0, width, height);
	wl_surface_commit(surface);
}

static void
surface_configure(void *data, struct xdg_surface *xs, uint32_t serial)
{
	xdg_surface_ack_configure(xs, serial);
	if (!configured) {
		configured = 1;
		paint();
	}
}

static const struct xdg_surface_listener surface_listener = {.configure = surface_configure};

static void
toplevel_configure(void *data, struct xdg_toplevel *t, int32_t w, int32_t h, struct wl_array *states)
{
}

static void
toplevel_close(void *data, struct xdg_toplevel *t)
{
	exit(0);
}

static const struct xdg_toplevel_listener toplevel_listener = {.configure = toplevel_configure, .close = toplevel_close};

static void
ping(void *data, struct xdg_wm_base *b, uint32_t serial)
{
	xdg_wm_base_pong(b, serial);
}

static const struct xdg_wm_base_listener wm_listener = {.ping = ping};

static void
global(void *data, struct wl_registry *r, uint32_t name, const char *iface, uint32_t version)
{
	if (strcmp(iface, wl_compositor_interface.name) == 0)
		compositor = wl_registry_bind(r, name, &wl_compositor_interface, 4);
	else if (strcmp(iface, wl_shm_interface.name) == 0)
		shm = wl_registry_bind(r, name, &wl_shm_interface, 1);
	else if (strcmp(iface, xdg_wm_base_interface.name) == 0)
		wm_base = wl_registry_bind(r, name, &xdg_wm_base_interface, 1);
	else if (strcmp(iface, zxdg_decoration_manager_v1_interface.name) == 0)
		deco_manager = wl_registry_bind(r, name, &zxdg_decoration_manager_v1_interface, 1);
}

static void
global_remove(void *data, struct wl_registry *r, uint32_t name)
{
}

static const struct wl_registry_listener registry_listener = {global, global_remove};

// ssdwin [TITLE [WIDTH HEIGHT [dark]]]
int
main(int argc, char **argv)
{
	struct wl_display *display = wl_display_connect(NULL);
	struct wl_registry *registry;
	struct xdg_surface *xs;
	struct xdg_toplevel *top;

	if (!display) {
		fprintf(stderr, "ssdwin: no wayland display\n");
		return 1;
	}
	if (argc > 3) {
		width = atoi(argv[2]);
		height = atoi(argv[3]);
	}
	dark = argc > 4;
	registry = wl_display_get_registry(display);
	wl_registry_add_listener(registry, &registry_listener, NULL);
	wl_display_roundtrip(display);
	if (!compositor || !shm || !wm_base || !deco_manager) {
		fprintf(stderr, "ssdwin: the compositor lacks a global\n");
		return 1;
	}
	xdg_wm_base_add_listener(wm_base, &wm_listener, NULL);
	surface = wl_compositor_create_surface(compositor);
	xs = xdg_wm_base_get_xdg_surface(wm_base, surface);
	xdg_surface_add_listener(xs, &surface_listener, NULL);
	top = xdg_surface_get_toplevel(xs);
	xdg_toplevel_add_listener(top, &toplevel_listener, NULL);
	xdg_toplevel_set_title(top, argc > 1 ? argv[1] : "ssdwin");
	zxdg_toplevel_decoration_v1_set_mode(zxdg_decoration_manager_v1_get_toplevel_decoration(deco_manager, top),
	                                     ZXDG_TOPLEVEL_DECORATION_V1_MODE_SERVER_SIDE);
	wl_surface_commit(surface);
	while (wl_display_dispatch(display) >= 0)
		;
	return 0;
}
