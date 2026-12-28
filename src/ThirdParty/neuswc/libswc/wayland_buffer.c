/* swc: libswc/wayland_buffer.c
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

#include "wayland_buffer.h"
#include "backend.h"
#include "internal.h"
#include "util.h"

#include <errno.h>
#include <poll.h>
#include <stdlib.h>
#include <unistd.h>
#include <wld/wld.h>

struct wayland_buffer {
	struct wld_buffer *buffer;
	struct wl_event_source *release;
	unsigned users;
};

static const struct wl_buffer_interface buffer_impl = {
    .destroy = destroy_resource,
};

struct wld_buffer *
wayland_buffer_get(struct wl_resource *resource)
{
	if (wl_resource_instance_of(resource, &wl_buffer_interface, &buffer_impl)) {
		struct wayland_buffer *buffer = wl_resource_get_user_data(resource);
		return buffer->buffer;
	}

	return NULL;
}

static void
cancel_release(struct wayland_buffer *buffer)
{
	if (buffer->release) {
		wl_event_source_remove(buffer->release);
		buffer->release = NULL;
	}
}

void
wayland_buffer_attach(struct wl_resource *resource)
{
	struct wayland_buffer *buffer = wl_resource_get_user_data(resource);

	cancel_release(buffer);
	buffer->users++;
}

#ifdef ENABLE_DARWIN_FB
static int
release_ready(int fd, uint32_t mask, void *data)
{
	struct wl_resource *resource = data;
	struct wayland_buffer *buffer = wl_resource_get_user_data(resource);
	bool ready = (mask & WL_EVENT_READABLE) && !(mask & (WL_EVENT_ERROR | WL_EVENT_HANGUP));

	cancel_release(buffer);
	if (ready || wld_gl_buffer_release_fence(swc.backend->renderer, buffer->buffer, NULL))
		wl_buffer_send_release(resource);
	return 0;
}
#endif

void
wayland_buffer_detach(struct wl_resource *resource)
{
	struct wayland_buffer *buffer = wl_resource_get_user_data(resource);

	if (--buffer->users)
		return;

#ifdef ENABLE_DARWIN_FB
	int fd;
	if (!wld_gl_buffer_release_fence(swc.backend->renderer, buffer->buffer, &fd))
		return;
	if (fd >= 0) {
		// The event loop takes its own fd. The client can write again after it fires.
		buffer->release = wl_event_loop_add_fd(swc.event_loop, fd, WL_EVENT_READABLE, release_ready, resource);
		if (!buffer->release) {
			struct pollfd fence = { .fd = fd, .events = POLLIN };
			int result;
			do {
				result = poll(&fence, 1, -1);
			} while (result < 0 && errno == EINTR);
			bool ready = result > 0 && (fence.revents & POLLIN) &&
			             !(fence.revents & (POLLERR | POLLHUP | POLLNVAL));
			if (!ready && !wld_gl_buffer_release_fence(swc.backend->renderer, buffer->buffer, NULL)) {
				close(fd);
				return;
			}
		}
		close(fd);
		if (buffer->release)
			return;
	}
#endif
	wl_buffer_send_release(resource);
}

static void
destroy_buffer(struct wl_resource *resource)
{
	struct wayland_buffer *buffer = wl_resource_get_user_data(resource);

	cancel_release(buffer);
	wld_buffer_unreference(buffer->buffer);
	free(buffer);
}

struct wl_resource *
wayland_buffer_create_resource(struct wl_client *client, uint32_t version,
                               uint32_t id, struct wld_buffer *buffer)
{
	struct wl_resource *resource;
	struct wayland_buffer *state = calloc(1, sizeof(*state));

	if (!state)
		return NULL;

	resource = wl_resource_create(client, &wl_buffer_interface, version, id);
	if (resource) {
		state->buffer = buffer;
		wl_resource_set_implementation(resource, &buffer_impl, state,
		                               &destroy_buffer);
	} else
		free(state);
	return resource;
}
