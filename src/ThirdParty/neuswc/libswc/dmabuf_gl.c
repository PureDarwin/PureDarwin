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
#include "xserver.h"

#include "linux-dmabuf-unstable-v1-server-protocol.h"
#ifdef __APPLE__
#include <libproc.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <wld/wld.h>

#define FORMAT_XRGB8888 0x34325258u
#define FORMAT_ARGB8888 0x34325241u
#define MOD_LINEAR 0ull
#define MOD_INVALID 0x00ffffffffffffffull

static const uint32_t formats[] = { FORMAT_XRGB8888, FORMAT_ARGB8888 };
#define MAX_MODIFIERS 32
static struct {
	uint32_t format, pad;
	uint64_t modifier;
} format_table[ARRAY_LENGTH(formats) * MAX_MODIFIERS];
static uint16_t format_count;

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
		close(fd);
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_ALREADY_USED, "buffer already created");
		return;
	}
	if (i > 3) {
		close(fd);
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_PLANE_IDX, "plane index too large");
		return;
	}
	if (i != 0 || params->have_plane) {
		close(fd);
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
	if (params->stride < (uint64_t)width * 4 || params->stride > INT32_MAX || params->offset > INT32_MAX) {
		wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_OUT_OF_BOUNDS, "invalid plane layout");
		return;
	}
	buffer = renderer ? wld_gl_import_dmabuf(renderer, params->fd, width, height, format, params->stride, params->offset,
	                                         params->modifier)
	                  : NULL;
	close(params->fd);
	params->fd = -1;
	if (!buffer) {
		if (id != 0)
			wl_resource_post_error(resource, ZWP_LINUX_BUFFER_PARAMS_V1_ERROR_INVALID_WL_BUFFER, "dma-buf import failed");
		else
			zwp_linux_buffer_params_v1_send_failed(resource);
		return;
	}
	buffer_resource = wayland_buffer_create_resource(client, 1, id, buffer);
	if (!buffer_resource) {
		wld_buffer_unreference(buffer);
		wl_resource_post_no_memory(resource);
		return;
	}
	if (id == 0)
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

/* version 4: the formats go out as a table in a file and the feedback names the compositor's render node (main_device), which
 * is how a client picks the GPU to draw on (Mesa's Wayland EGL and Vulkan WSI read it). A buffer from another GPU, imported
 * and drawn from here, made an RX 7800 XT reject the compositor's submissions (amdgpu EBUSY), so the device has to match */
static struct {
	int fd;
	uint32_t size;
	bool have_device;
	dev_t device;
} feedback = { .fd = -1 };

static void
feedback_destroy(struct wl_client *client, struct wl_resource *resource)
{
	wl_resource_destroy(resource);
}

static const struct zwp_linux_dmabuf_feedback_v1_interface feedback_impl = {
	.destroy = feedback_destroy,
};

#ifdef __APPLE__
// a Linux program under elftrans has an 8 byte dev_t, takes drm as major 226 and gives up on any other size
static bool
is_linux_client(struct wl_client *client)
{
	char path[PROC_PIDPATHINFO_MAXSIZE];
	const char *name;
	pid_t pid;

	wl_client_get_credentials(client, &pid, NULL, NULL);
#ifdef ENABLE_XWAYLAND
	// the X server got a socket made here, whose other end counts as ours
	if (client == swc_xserver.client)
		pid = swc_xserver.pid;
#endif
	if (proc_pidpath(pid, path, sizeof(path)) <= 0)
		return false;
	name = strrchr(path, '/');
	return name && strcmp(name + 1, "elftrans") == 0;
}
#endif

static void
add_device(struct wl_client *client, struct wl_array *array)
{
	const void *device = &feedback.device;
	size_t size = sizeof(feedback.device);
	void *data;

#ifdef __APPLE__
	uint64_t linux_device = 226 << 8 | (minor(feedback.device) & 0xff);

	if (is_linux_client(client)) {
		device = &linux_device;
		size = sizeof(linux_device);
	}
#endif
	data = wl_array_add(array, size);
	if (data)
		memcpy(data, device, size);
}

static void
send_feedback(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	struct wl_resource *fb = wl_resource_create(client, &zwp_linux_dmabuf_feedback_v1_interface, wl_resource_get_version(resource), id);
	struct wl_array device, indices;

	if (!fb) {
		wl_resource_post_no_memory(resource);
		return;
	}
	wl_resource_set_implementation(fb, &feedback_impl, NULL, NULL);
	wl_array_init(&device);
	wl_array_init(&indices);
	add_device(client, &device);
	for (uint16_t i = 0; i < format_count; i++) {
		uint16_t *index = wl_array_add(&indices, sizeof(*index));

		if (index)
			*index = i;
	}
	zwp_linux_dmabuf_feedback_v1_send_format_table(fb, feedback.fd, feedback.size);
	zwp_linux_dmabuf_feedback_v1_send_main_device(fb, &device);
	zwp_linux_dmabuf_feedback_v1_send_tranche_target_device(fb, &device);
	zwp_linux_dmabuf_feedback_v1_send_tranche_flags(fb, 0);
	zwp_linux_dmabuf_feedback_v1_send_tranche_formats(fb, &indices);
	zwp_linux_dmabuf_feedback_v1_send_tranche_done(fb);
	zwp_linux_dmabuf_feedback_v1_send_done(fb);
	wl_array_release(&device);
	wl_array_release(&indices);
	dmabuf_trace("neuswc: linux-dmabuf feedback sent, main device %#llx\n", (unsigned long long)feedback.device);
}

static void
get_default_feedback(struct wl_client *client, struct wl_resource *resource, uint32_t id)
{
	send_feedback(client, resource, id);
}

// one surface's feedback is the default one: the compositor draws every surface on its one GPU
static void
get_surface_feedback(struct wl_client *client, struct wl_resource *resource, uint32_t id, struct wl_resource *surface)
{
	send_feedback(client, resource, id);
}

static const struct zwp_linux_dmabuf_v1_interface dmabuf_impl = {
    .destroy = dmabuf_destroy_resource,
    .create_params = create_params,
    .get_default_feedback = get_default_feedback,
    .get_surface_feedback = get_surface_feedback,
};

// the format table, an unlinked file a client maps: 16 bytes an entry, format, padding, modifier
static bool
make_format_table(void)
{
	const char *dir = getenv("XDG_RUNTIME_DIR");
	char path[256];
	size_t size = format_count * sizeof(format_table[0]);
	int fd;

	if (feedback.fd >= 0)
		return true;
	snprintf(path, sizeof(path), "%s/neuswc-dmabuf-XXXXXX", dir && *dir ? dir : "/tmp");
	fd = mkstemp(path);
	if (fd < 0)
		return false;
	unlink(path);
	if (write(fd, format_table, size) != (ssize_t)size) {
		close(fd);
		return false;
	}
	feedback.fd = fd;
	feedback.size = size;
	return true;
}

static void
bind_dmabuf(struct wl_client *client, void *data, uint32_t version, uint32_t id)
{
	struct wl_resource *resource = wl_resource_create(client, &zwp_linux_dmabuf_v1_interface, version, id);

	dmabuf_trace("neuswc: a client binds linux-dmabuf version %u\n", version);
	if (!resource) {
		wl_client_post_no_memory(client);
		return;
	}
	wl_resource_set_implementation(resource, &dmabuf_impl, NULL, NULL);
	// from version 4 the formats come only from the feedback's table
	if (version >= 4)
		return;
	for (uint16_t i = 0; i < format_count; ++i) {
		uint64_t modifier = format_table[i].modifier;
		if (version >= 3)
			zwp_linux_dmabuf_v1_send_modifier(resource, format_table[i].format, modifier >> 32, modifier & 0xffffffff);
		else if (modifier == MOD_INVALID)
			zwp_linux_dmabuf_v1_send_format(resource, format_table[i].format);
	}
}

struct wl_global *
swc_dmabuf_create_gl(struct wl_display *display, struct wld_renderer *gl_renderer, const char *render_node)
{
	struct stat st;
	uint32_t version = 3;

	renderer = gl_renderer;
	format_count = 0;
	for (size_t i = 0; i < ARRAY_LENGTH(formats); i++) {
		uint64_t modifiers[MAX_MODIFIERS];
		int count = wld_gl_query_dmabuf_modifiers(renderer, formats[i], MAX_MODIFIERS, modifiers);
		if (count < 0) {
			modifiers[0] = MOD_INVALID;
			modifiers[1] = MOD_LINEAR;
			count = 2;
		} else if (count == 0) {
			modifiers[0] = MOD_LINEAR;
			count = 1;
		}
		for (int m = 0; m < count; m++) {
			format_table[format_count].format = formats[i];
			format_table[format_count++].modifier = modifiers[m];
		}
	}
	// version 4 only with a render node to name, a client then knows which GPU its buffers must come from. ARGON_DMABUF_V3=1 stays on 3
	if (render_node && !getenv("ARGON_DMABUF_V3") && stat(render_node, &st) == 0 && S_ISCHR(st.st_mode) && make_format_table()) {
		feedback.device = st.st_rdev;
		feedback.have_device = true;
		version = 4;
	}
	fprintf(stderr, "neuswc: linux-dmabuf version %u%s%s\n", version, version >= 4 ? ", main device " : "",
	        version >= 4 ? render_node : "");
#ifdef ENABLE_XWAYLAND
	swc_xserver.gpu = version >= 4;
#endif
	return wl_global_create(display, &zwp_linux_dmabuf_v1_interface, version, NULL, &bind_dmabuf);
}
