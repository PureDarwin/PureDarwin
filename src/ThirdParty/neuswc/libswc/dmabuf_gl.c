/* swc: dmabuf_gl.c
 *
 * Copyright (c) 2019 Michael Forney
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

#include "dmabuf.h"
#include "internal.h"
#include "util.h"
#include "wayland_buffer.h"

#include "linux-dmabuf-unstable-v1-server-protocol.h"
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <unistd.h>
#include <wld/wld.h>

#define FORMAT_XRGB8888 0x34325258u
#define FORMAT_ARGB8888 0x34325241u
#define MOD_LINEAR 0ull
#define MOD_INVALID 0x00ffffffffffffffull

/* linux-dmabuf for a compositor that draws with GL: a client's buffer is imported as a texture of the compositor's own
 * context and drawn from in place, so a GPU client reaches the screen with no copy through memory */

static void dmabuf_trace(const char *fmt, ...)
{
	va_list ap;

	if (!getenv("NEUWLD_TRACE"))
		return;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

static struct wld_renderer *renderer;

struct params {
	struct wl_resource *resource;
	int fd;
	uint32_t offset, stride;
	uint64_t modifier;
	bool have_plane, created;
};

static void
dmabuf_destroy_resource(struct wl_client *client, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static void
add(struct wl_client *client, struct wl_resource *resource, int32_t fd, uint32_t i, uint32_t offset, uint32_t stride,
    uint32_t modifier_hi, uint32_t modifier_lo)
{
	struct params *params = wl_resource_get_user_data(resource);

	if (params->created) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED, "buffer already created");
		return;
	}
	if (i > 3) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX, "plane index too large");
		return;
	}
	if (i != 0 || params->have_plane) {
		wl_resource_post_error(resource, i ? ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE : ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_SET,
		                       "only one plane is taken");
		return;
	}
	params->fd = fd;
	params->offset = offset;
	params->stride = stride;
	params->modifier = (uint64_t)modifier_hi << 32 | modifier_lo;
	params->have_plane = true;
}

static void
create_immed(struct wl_client *client, struct wl_resource *resource, uint32_t id, int32_t width, int32_t height, uint32_t format,
             uint32_t flags)
{
	struct params *params = wl_resource_get_user_data(resource);
	struct wld_buffer *buffer;
	struct wl_resource *buffer_resource;

	if (1)
		dmabuf_trace("neuswc: dma-buf create %dx%d format %x plane %d fd %d stride %u modifier %llx renderer %p\n", width, height, format,
		        params->have_plane, params->fd, params->stride, (unsigned long long)params->modifier, (void *)renderer);
	if (params->created) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED, "buffer already created");
		return;
	}
	params->created = true;
	if (format != FORMAT_XRGB8888 && format != FORMAT_ARGB8888) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_FORMAT, "unsupported format %#x", format);
		return;
	}
	if (!params->have_plane) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INCOMPLETE, "missing plane 0");
		return;
	}
	if (width <= 0 || height <= 0) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_DIMENSIONS, "bad size");
		return;
	}
	buffer = renderer ? wld_gl_import_dmabuf(renderer, params->fd, width, height, format, params->stride, params->offset,
	                                         params->modifier)
	                  : NULL;
	close(params->fd);
	params->fd = -1;
	if (!buffer)
		zwp_linux_buffer_params_v1_send_failed(resource);
	buffer_resource = wayland_buffer_create_resource(client, 1, id, buffer);
	if (!buffer_resource) {
		if (buffer)
			wld_buffer_unreference(buffer);
		wl_resource_post_no_memory(resource);
		return;
	}
	if (id == 0 && buffer)
		zwp_linux_buffer_params_v1_send_created(resource, buffer_resource);
}

static void
create(struct wl_client *client, struct wl_resource *resource, int32_t width, int32_t height, uint32_t format, uint32_t flags)
{
	create_immed(client, resource, 0, width, height, format, flags);
}

static const struct zwp_linux_buffer_params_v1_interface params_impl = {
    .destroy = dmabuf_destroy_resource,
    .add = add,
    .create = create,
    .create_immed = create_immed,
};

static void
params_destroy(struct wl_resource *resource)
{
	struct params *params = wl_resource_get_user_data(resource);

	if (params->have_plane && params->fd >= 0)
		close(params->fd);
	free(params);
}

static void
create_params(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct params *params = calloc(1, sizeof(*params));

	if (1)
		dmabuf_trace("neuswc: linux-dmabuf create_params\n");
	if (!params) {
		wl_resource_post_no_memory(resource);
		return;
	}
	params->fd = -1;
	params->resource = wl_resource_create(client, &zwp_linux_buffer_params_v1_interface, wl_resource_get_version(resource), id);
	if (!params->resource) {
		free(params);
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_resource_set_implementation(params->resource, &params_impl, params, params_destroy);
}

static const struct zwp_linux_dmabuf_v1_interface dmabuf_impl = {
    .destroy = dmabuf_destroy_resource,
    .create_params = create_params,
};

static void
bind_dmabuf(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	static const uint32_t formats[] = { FORMAT_XRGB8888, FORMAT_ARGB8888 };
	// the layout the client's driver picked, and linear which any driver can sample
	static const uint64_t modifiers[] = { MOD_INVALID, MOD_LINEAR };
	struct wl_resource *resource = wl_resource_create(client, &zwp_linux_dmabuf_v1_interface, version, id);

	if (1)
		dmabuf_trace("neuswc: a client binds linux-dmabuf version %u\n", version);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &dmabuf_impl, NULL, NULL);
	for (size_t i = 0; i < ARRAY_LENGTH(formats); ++i) {
		if (version >= 3) {
			for (size_t m = 0; m < ARRAY_LENGTH(modifiers); ++m)
				zwp_linux_dmabuf_v1_send_modifier(resource, formats[i], modifiers[m] >> 32, modifiers[m] & 0xffffffff);
		} else
			zwp_linux_dmabuf_v1_send_format(resource, formats[i]);
	}
}

struct wl_global *
swc_dmabuf_create_gl(struct wl_display *display, struct wld_renderer *gl_renderer)
{
	renderer = gl_renderer;
	return wl_global_create(display, &zwp_linux_dmabuf_v1_interface, 3, NULL, &bind_dmabuf);
}
