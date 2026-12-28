/* swc: libswc/pointer.c
 *
 * Copyright (c) 2013-2020 Michael Forney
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

#include "pointer.h"
#include "pointer_constraints.h"
#include "backend.h"
#include "compositor.h"
#include "cursor/cursor_data.h"
#include "event.h"
#if defined(PD_VIRTIO_CURSOR) || defined(ENABLE_DARWIN_FB)
#include "fb.h"
#endif
#include "internal.h"
#ifdef ENABLE_DRM
#include "plane.h"
#endif
#include "screen.h"
#include "seat.h"
#include "shm.h"
#include "surface.h"
#include "util.h"

#include <assert.h>
#include <math.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <wld/wld.h>

static enum swc_cursor_kind cursor_override = SWC_CURSOR_DEFAULT;
static enum swc_cursor_mode cursor_mode = SWC_CURSOR_MODE_CLIENT;

static struct {
	const uint32_t *data;
	uint32_t width, height;
	int32_t hotspot_x, hotspot_y;
	bool active;
} cursor_images[6];

bool
pointer_hold_motion(struct pointer *pointer)
{
	struct pollfd socket = { .events = POLLOUT };

	if (!pointer->focus.client)
		return false;
	socket.fd = wl_client_get_fd(pointer->focus.client);
	if (poll(&socket, 1, 0) != 0)
		return false;
	wl_event_source_timer_update(pointer->motion.timer, 50);
	return true;
}

void
pointer_send_held_motion(struct pointer *pointer)
{
	struct wl_resource *resource;
	bool relative;

	if (!pointer)
		return;
	relative = pointer_constraints_send_held(pointer);
	if (!pointer->motion.held && !relative)
		return;
	wl_resource_for_each(resource, &pointer->focus.active)
	{
		if (pointer->motion.held)
			wl_pointer_send_motion(resource, pointer->motion.time, pointer->motion.x, pointer->motion.y);
		if (wl_resource_get_version(resource) >= WL_POINTER_FRAME_SINCE_VERSION)
			wl_pointer_send_frame(resource);
	}
	pointer->motion.held = false;
}

// the client may start reading again with the mouse at rest
static int
retry_held_motion(void *data)
{
	struct pointer *pointer = data;

	if (!pointer_hold_motion(pointer))
		pointer_send_held_motion(pointer);
	return 0;
}

EXPORT void
swc_pointer_send_button(uint32_t time, uint32_t button, uint32_t state)
{
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;
	struct wl_resource *resource;
	uint32_t serial;

	if (!pointer || wl_list_empty(&pointer->focus.active)) {
		return;
	}

	pointer_send_held_motion(pointer);
	serial = wl_display_next_serial(swc.display);
	wl_resource_for_each(resource, &pointer->focus.active)
	    wl_pointer_send_button(resource, serial, time, button, state);
	wl_resource_for_each(resource, &pointer->focus.active)
	{
		if (wl_resource_get_version(resource) >=
		    WL_POINTER_FRAME_SINCE_VERSION) {
			wl_pointer_send_frame(resource);
		}
	}
	pointer->client_axis_source = -1;
}

EXPORT void
swc_pointer_send_axis(uint32_t time, uint32_t axis, int32_t value120)
{
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;
	struct wl_resource *resource;
	wl_fixed_t value;

	if (!pointer || wl_list_empty(&pointer->focus.active)) {
		return;
	}

	pointer_send_held_motion(pointer);
	value = wl_fixed_from_double((double)value120 / 120.0);

	wl_resource_for_each(resource, &pointer->focus.active)
	{
		int ver = wl_resource_get_version(resource);

		if (ver >= WL_POINTER_AXIS_SOURCE_SINCE_VERSION) {
			wl_pointer_send_axis_source(resource, WL_POINTER_AXIS_SOURCE_WHEEL);
		}
		if (value120) {
			if (ver >= WL_POINTER_AXIS_VALUE120_SINCE_VERSION) {
				wl_pointer_send_axis_value120(resource, axis, value120);
			} else if (ver >= WL_POINTER_AXIS_DISCRETE_SINCE_VERSION) {
				wl_pointer_send_axis_discrete(resource, axis, value120 / 120);
			}
		}

		if (value) {
			wl_pointer_send_axis(resource, time, axis, value);
		} else if (ver >= WL_POINTER_AXIS_STOP_SINCE_VERSION) {
			wl_pointer_send_axis_stop(resource, time, axis);
		}
	}

	wl_resource_for_each(resource, &pointer->focus.active)
	{
		if (wl_resource_get_version(resource) >=
		    WL_POINTER_FRAME_SINCE_VERSION) {
			wl_pointer_send_frame(resource);
		}
	}
	pointer->client_axis_source = -1;
}

static void
enter(struct input_focus_handler *handler, struct wl_list *resources,
      struct compositor_view *view)
{
	struct pointer *pointer = wl_container_of(handler, pointer, focus_handler);
	struct wl_resource *resource;
	uint32_t serial;
	wl_fixed_t surface_x, surface_y;
	int32_t origin_x, origin_y;

	if (wl_list_empty(resources)) {
		pointer_set_cursor(pointer, cursor_left_ptr);
		return;
	}
	serial = wl_display_next_serial(swc.display);
	/* do based on buffer origin, holy fuck */
	origin_x = view->base.geometry.x - view->buffer_offset_x;
	origin_y = view->base.geometry.y - view->buffer_offset_y;
	surface_x = pointer->x - wl_fixed_from_int(origin_x);
	surface_y = pointer->y - wl_fixed_from_int(origin_y);
	wl_resource_for_each(resource, resources) wl_pointer_send_enter(
	    resource, serial, view->surface->resource, surface_x, surface_y);
}

static void
leave(struct input_focus_handler *handler, struct wl_list *resources,
      struct compositor_view *view)
{
	struct pointer *pointer = wl_container_of(handler, pointer, focus_handler);
	struct wl_resource *resource;
	uint32_t serial;

	// a view whose surface is gone has no client left to tell
	if (!view || !view->surface) {
		pointer->motion.held = false;
		return;
	}
	pointer_send_held_motion(pointer);
	serial = wl_display_next_serial(swc.display);
	wl_resource_for_each(resource, resources)
	    wl_pointer_send_leave(resource, serial, view->surface->resource);
}

static void
handle_cursor_surface_destroy(struct wl_listener *listener, void *data)
{
	struct pointer *pointer =
	    wl_container_of(listener, pointer, cursor.destroy_listener);

	view_attach(&pointer->cursor.view, NULL);
	pointer->cursor.surface = NULL;
}

static bool
update(struct view *view)
{
	view_frame(view, get_time());
	return true;
}

static void
place_hotspot(struct pointer *pointer)
{
	// the middle of the pixel the owner named
	pointer->cursor.hotspot.x = (int32_t)floorf((pointer->cursor.image_hotspot.x + 0.5f) * pointer->cursor.scale);
	pointer->cursor.hotspot.y = (int32_t)floorf((pointer->cursor.image_hotspot.y + 0.5f) * pointer->cursor.scale);
}

#ifndef ENABLE_DRM
// a cubic through four neighbours keeps the outline of a small image crisp
static void
cubic_weights(float t, float w[4])
{
	w[0] = ((-0.5f * t + 1) * t - 0.5f) * t;
	w[1] = (1.5f * t - 2.5f) * t * t + 1;
	w[2] = ((-1.5f * t + 2) * t + 0.5f) * t;
	w[3] = (0.5f * t - 0.5f) * t * t;
}

static void
enlarge(uint32_t *out, uint32_t width, uint32_t height, const struct wld_buffer *in, uint32_t in_width, uint32_t in_height,
        float scale)
{
	for (uint32_t y = 0; y < height; y++) {
		float fy = (y + 0.5f) / scale - 0.5f, wy[4];
		int32_t y0 = (int32_t)floorf(fy);

		cubic_weights(fy - y0, wy);
		for (uint32_t x = 0; x < width; x++) {
			float fx = (x + 0.5f) / scale - 0.5f, wx[4], sum[4] = { 0 };
			int32_t x0 = (int32_t)floorf(fx), c[4];

			cubic_weights(fx - x0, wx);
			for (int j = 0; j < 4; j++) {
				int32_t sy = y0 - 1 + j;

				if (sy < 0 || sy >= (int32_t)in_height)
					continue;
				for (int i = 0; i < 4; i++) {
					int32_t sx = x0 - 1 + i;
					uint32_t p;

					if (sx < 0 || sx >= (int32_t)in_width)
						continue;
					p = ((const uint32_t *)((const uint8_t *)in->map + (size_t)sy * in->pitch))[sx];
					for (int k = 0; k < 4; k++)
						sum[k] += wx[i] * wy[j] * (p >> (8 * k) & 0xff);
				}
			}
			c[3] = (int32_t)lroundf(MAX(0, MIN(sum[3], 255)));
			// premultiplied, so no colour may pass its alpha
			for (int k = 0; k < 3; k++)
				c[k] = (int32_t)lroundf(MAX(0, MIN(sum[k], (float)c[3])));
			out[y * width + x] = (uint32_t)c[3] << 24 | (uint32_t)c[2] << 16 | (uint32_t)c[1] << 8 | (uint32_t)c[0];
		}
	}
}

// makes cursor.buffer the image at the wanted size, the image itself when there is no larger one
static void
size_cursor(struct pointer *pointer, uint32_t in_width, uint32_t in_height)
{
	struct wld_buffer *image = pointer->cursor.image, *copy, *old = pointer->cursor.enlarged;
	float scale = pointer->cursor.scale;
	union wld_object object;
	uint32_t width, height;

	pointer->cursor.buffer = image;
	pointer->cursor.enlarged = NULL;
	in_width = MIN(in_width, image->width);
	in_height = MIN(in_height, image->height);
	if (scale == 1 || in_width == 0 || in_height == 0 || !wld_map(image))
		goto done;
	width = (uint32_t)ceilf(in_width * scale);
	height = (uint32_t)ceilf(in_height * scale);
	object.ptr = image->map ? malloc((size_t)width * height * 4) : NULL;
	if (object.ptr)
		enlarge(object.ptr, width, height, image, in_width, in_height, scale);
	wld_unmap(image);
	if (!object.ptr)
		goto done;
	copy = wld_import_buffer(swc.shm->context, WLD_OBJECT_DATA, object, width, height, WLD_FORMAT_ARGB8888, width * 4);
	pointer->cursor.enlarged = wld_create_buffer(swc.backend->context, width, height, WLD_FORMAT_ARGB8888,
	                                             WLD_FLAG_MAP | WLD_FLAG_CURSOR);
	if (copy && pointer->cursor.enlarged && wld_set_target_buffer(swc.shm->renderer, pointer->cursor.enlarged)) {
		wld_copy_rectangle(swc.shm->renderer, copy, 0, 0, 0, 0, width, height);
		wld_flush(swc.shm->renderer);
		pointer->cursor.buffer = pointer->cursor.enlarged;
	}
	if (copy)
		wld_buffer_unreference(copy);
	free(object.ptr);
done:
	if (old)
		wld_buffer_unreference(old);
}
#endif

static int
attach(struct view *view, struct wld_buffer *buffer)
{
	struct pointer *pointer = wl_container_of(view, pointer, cursor.view);
	struct surface *surface = pointer->cursor.surface;
#ifdef ENABLE_DRM
	struct screen *screen;
#endif

	if (surface && buffer == view->buffer && !pixman_region32_not_empty(&surface->state.damage)) {
		return 0;
	}

	wld_set_target_buffer(swc.shm->renderer, pointer->cursor.image);
	wld_fill_rectangle(swc.shm->renderer, 0x00000000, 0, 0,
	                   pointer->cursor.image->width,
	                   pointer->cursor.image->height);

	if (buffer) {
		wld_copy_rectangle(swc.shm->renderer, buffer, 0, 0, 0, 0, buffer->width,
		                   buffer->height);
	}

	wld_flush(swc.shm->renderer);
#ifndef ENABLE_DRM
	size_cursor(pointer, buffer ? buffer->width : 0, buffer ? buffer->height : 0);
#endif
	wld_damage_buffer(swc.backend->renderer, pointer->cursor.image, NULL);
	if (pointer->cursor.buffer != pointer->cursor.image)
		wld_damage_buffer(swc.backend->renderer, pointer->cursor.buffer, NULL);

#if defined(PD_VIRTIO_CURSOR) || defined(ENABLE_DARWIN_FB)
	bool hw_cursor_was_active = fb_hardware_cursor_active();
	if (buffer)
		(void)fb_set_hardware_cursor(pointer->cursor.buffer,
		                            pointer->cursor.hotspot.x,
		                            pointer->cursor.hotspot.y);
	else
		(void)fb_set_hardware_cursor(NULL, 0, 0);
	fb_move_hardware_cursor(view->geometry.x, view->geometry.y,
	                        pointer->cursor.hotspot.x,
	                        pointer->cursor.hotspot.y);
#endif

	if (surface) {
		pixman_region32_clear(&surface->state.damage);
	}

	/* TODO: Send an early release to the buffer */

	if (view_set_size(view, buffer ? (uint32_t)ceilf(buffer->width * pointer->cursor.scale) : 0,
	                  buffer ? (uint32_t)ceilf(buffer->height * pointer->cursor.scale) : 0)) {
		view_update_screens(view);
	}

#ifdef ENABLE_DRM
	wl_list_for_each(screen, &swc.screens, link) {
		view_attach(&screen->planes.cursor->view,
		            buffer ? pointer->cursor.buffer : NULL);
		view_update(&screen->planes.cursor->view);
	}
#else
	#if defined(PD_VIRTIO_CURSOR) || defined(ENABLE_DARWIN_FB)
	if (!hw_cursor_was_active || !fb_hardware_cursor_active())
	#endif
	compositor_schedule_present();
#endif

	return 0;
}

void
pointer_set_scale(struct pointer *pointer, float scale)
{
#ifndef ENABLE_DRM
	struct view *view = &pointer->cursor.view;

	scale = scale < 1 ? 1 : scale > 4 ? 4 : scale;
	if (scale == pointer->cursor.scale)
		return;
	pointer->cursor.scale = scale;
	place_hotspot(pointer);
	// the image is still there, a client draws its cursor only once
	size_cursor(pointer, view->buffer ? view->buffer->width : 0, view->buffer ? view->buffer->height : 0);
	if (view->buffer)
		view_set_size(view, (uint32_t)ceilf(view->buffer->width * scale), (uint32_t)ceilf(view->buffer->height * scale));
	view_set_position(view, wl_fixed_to_int(pointer->x) - pointer->cursor.hotspot.x,
	                  wl_fixed_to_int(pointer->y) - pointer->cursor.hotspot.y);
	view_update_screens(view);
	pointer_refresh_cursor(pointer);
	compositor_damage_all();
#endif
}

void
pointer_refresh_cursor(struct pointer *pointer)
{
#if defined(PD_VIRTIO_CURSOR) || defined(ENABLE_DARWIN_FB)
	struct view *view = &pointer->cursor.view;

	(void)fb_set_hardware_cursor(view->buffer ? pointer->cursor.buffer : NULL,
	                            pointer->cursor.hotspot.x,
	                            pointer->cursor.hotspot.y);
	fb_move_hardware_cursor(view->geometry.x, view->geometry.y,
	                        pointer->cursor.hotspot.x,
	                        pointer->cursor.hotspot.y);
#endif
}

static bool
move(struct view *view, int32_t x, int32_t y)
{
#ifdef ENABLE_DRM
	struct screen *screen;
#endif
#if defined(PD_VIRTIO_CURSOR) || defined(ENABLE_DARWIN_FB)
	struct pointer *pointer = wl_container_of(view, pointer, cursor.view);
	bool hw_cursor_was_active = fb_hardware_cursor_active();
#endif

	if (view_set_position(view, x, y)) {
		view_update_screens(view);
	}

#if defined(PD_VIRTIO_CURSOR) || defined(ENABLE_DARWIN_FB)
	fb_move_hardware_cursor(view->geometry.x, view->geometry.y,
	                        pointer->cursor.hotspot.x,
	                        pointer->cursor.hotspot.y);
#endif

#ifdef ENABLE_DRM
	wl_list_for_each(screen, &swc.screens, link) {
		view_move(&screen->planes.cursor->view, view->geometry.x,
		          view->geometry.y);
		view_update(&screen->planes.cursor->view);
	}
#else
	#if defined(PD_VIRTIO_CURSOR) || defined(ENABLE_DARWIN_FB)
	if (!hw_cursor_was_active || !fb_hardware_cursor_active())
	#endif
	compositor_schedule_present();
#endif

	return true;
}

static const struct view_impl view_impl = {
    .update = update,
    .attach = attach,
    .move = move,
};

static inline void
update_cursor(struct pointer *pointer)
{
	int32_t x = wl_fixed_to_int(pointer->x) - pointer->cursor.hotspot.x,
	        y = wl_fixed_to_int(pointer->y) - pointer->cursor.hotspot.y;

	view_move(&pointer->cursor.view, x, y);
}

static void
drop_client_cursor_surface(struct pointer *pointer)
{
	if (!pointer || !pointer->cursor.surface) {
		return;
	}
	surface_set_view(pointer->cursor.surface, NULL);
	wl_list_remove(&pointer->cursor.destroy_listener.link);
	pointer->cursor.surface = NULL;
}

static void
apply_cursor_override(struct pointer *pointer)
{
	if (!pointer || pointer->cursor.surface) {
		return;
	}

	pointer_set_cursor(pointer, cursor_left_ptr);
}

EXPORT void
swc_set_cursor(enum swc_cursor_kind kind)
{
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;

	cursor_override = kind;

	drop_client_cursor_surface(pointer);

	apply_cursor_override(pointer);
}

EXPORT void
swc_set_cursor_mode(enum swc_cursor_mode mode)
{
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;

	cursor_mode = mode;
	if (cursor_mode == SWC_CURSOR_MODE_COMPOSITOR) {
		drop_client_cursor_surface(pointer);
	}
	apply_cursor_override(pointer);
}

EXPORT void
swc_set_cursor_image(enum swc_cursor_kind kind, const uint32_t *argb8888,
                     uint32_t width, uint32_t height, int32_t hotspot_x,
                     int32_t hotspot_y)
{
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;

	if (kind < 0 || kind >= (int)ARRAY_LENGTH(cursor_images)) {
		return;
	}
	if (!argb8888 || width == 0 || height == 0) {
		return;
	}

	cursor_images[kind].data = argb8888;
	cursor_images[kind].width = width;
	cursor_images[kind].height = height;
	cursor_images[kind].hotspot_x = hotspot_x;
	cursor_images[kind].hotspot_y = hotspot_y;
	cursor_images[kind].active = true;

	if (cursor_mode == SWC_CURSOR_MODE_COMPOSITOR) {
		drop_client_cursor_surface(pointer);
	}
	apply_cursor_override(pointer);
}

EXPORT void
swc_clear_cursor_image(enum swc_cursor_kind kind)
{
	struct pointer *pointer = swc.seat ? swc.seat->pointer : NULL;

	if (kind < 0 || kind >= (int)ARRAY_LENGTH(cursor_images)) {
		return;
	}

	cursor_images[kind].active = false;
	cursor_images[kind].data = NULL;

	apply_cursor_override(pointer);
}

// the picture of a cursor, an image set with swc_set_cursor_image replaces the arrow
static const uint32_t *
cursor_picture(uint32_t id, uint32_t *width, uint32_t *height, int32_t *hotspot_x, int32_t *hotspot_y)
{
	const struct cursor *cursor = &cursor_metadata[id];

	if (id == cursor_left_ptr) {
		enum swc_cursor_kind kind = cursor_override;
		if (kind < 0 || kind >= (int)ARRAY_LENGTH(cursor_images)) {
			kind = SWC_CURSOR_DEFAULT;
		}

		if (cursor_images[kind].active) {
			*width = cursor_images[kind].width;
			*height = cursor_images[kind].height;
			*hotspot_x = cursor_images[kind].hotspot_x;
			*hotspot_y = cursor_images[kind].hotspot_y;
			return cursor_images[kind].data;
		}
	}
	*width = cursor->width;
	*height = cursor->height;
	*hotspot_x = cursor->hotspot_x;
	*hotspot_y = cursor->hotspot_y;
	return &cursor_data[cursor->offset];
}

const uint32_t *
pointer_arrow(uint32_t *width, uint32_t *height, int32_t *hotspot_x, int32_t *hotspot_y)
{
	return cursor_picture(cursor_left_ptr, width, height, hotspot_x, hotspot_y);
}

void
pointer_set_cursor(struct pointer *pointer, uint32_t id)
{
	uint32_t width, height;
	int32_t hotspot_x, hotspot_y;
	union wld_object object;
	struct wld_buffer *buffer;

	object.ptr = (void *)cursor_picture(id, &width, &height, &hotspot_x, &hotspot_y);

	if (pointer->cursor.internal_buffer) {
		wld_buffer_unreference(pointer->cursor.internal_buffer);
	}
	if (pointer->cursor.surface) {
		surface_set_view(pointer->cursor.surface, NULL);
		wl_list_remove(&pointer->cursor.destroy_listener.link);
		pointer->cursor.surface = NULL;
	}

	buffer = wld_import_buffer(swc.shm->context, WLD_OBJECT_DATA, object,
	                           width, height,
	                           WLD_FORMAT_ARGB8888, width * 4);
	if (!buffer) {
		WARNING("Failed to create cursor buffer\n");
	}
	pointer->cursor.internal_buffer = buffer;
	pointer->cursor.image_hotspot.x = hotspot_x;
	pointer->cursor.image_hotspot.y = hotspot_y;
	place_hotspot(pointer);
	update_cursor(pointer);
	view_attach(&pointer->cursor.view, buffer);
}

void
pointer_set_edge_cursor(struct pointer *pointer, uint32_t edges)
{
	uint32_t id = cursor_left_ptr;

	if (edges == (SWC_WINDOW_EDGE_TOP | SWC_WINDOW_EDGE_LEFT))
		id = cursor_top_left_corner;
	else if (edges == (SWC_WINDOW_EDGE_TOP | SWC_WINDOW_EDGE_RIGHT))
		id = cursor_top_right_corner;
	else if (edges == (SWC_WINDOW_EDGE_BOTTOM | SWC_WINDOW_EDGE_LEFT))
		id = cursor_bottom_left_corner;
	else if (edges == (SWC_WINDOW_EDGE_BOTTOM | SWC_WINDOW_EDGE_RIGHT))
		id = cursor_bottom_right_corner;
	else if (edges == SWC_WINDOW_EDGE_TOP)
		id = cursor_top_side;
	else if (edges == SWC_WINDOW_EDGE_BOTTOM)
		id = cursor_bottom_side;
	else if (edges == SWC_WINDOW_EDGE_LEFT)
		id = cursor_left_side;
	else if (edges == SWC_WINDOW_EDGE_RIGHT)
		id = cursor_right_side;
	pointer_set_cursor(pointer, id);
}

static bool
client_handle_motion(struct pointer_handler *handler, uint32_t time,
                     wl_fixed_t x, wl_fixed_t y)
{
	struct pointer *pointer = wl_container_of(handler, pointer, client_handler);
	struct wl_resource *resource;
	wl_fixed_t sx, sy;
	int32_t origin_x, origin_y;

	if (wl_list_empty(&pointer->focus.active)) {
		return false;
	}

	origin_x = pointer->focus.view->base.geometry.x -
	           pointer->focus.view->buffer_offset_x;
	origin_y = pointer->focus.view->base.geometry.y -
	           pointer->focus.view->buffer_offset_y;
	sx = x - wl_fixed_from_int(origin_x);
	sy = y - wl_fixed_from_int(origin_y);
	pointer->motion.held = pointer_hold_motion(pointer);
	if (pointer->motion.held) {
		pointer->motion.time = time;
		pointer->motion.x = sx;
		pointer->motion.y = sy;
		return false;
	}
	wl_resource_for_each(resource, &pointer->focus.active)
	    wl_pointer_send_motion(resource, time, sx, sy);
	return true;
}

static bool
client_handle_button(struct pointer_handler *handler, uint32_t time,
                     struct button *button, uint32_t state)
{
	struct pointer *pointer = wl_container_of(handler, pointer, client_handler);
	struct wl_resource *resource;

	if (wl_list_empty(&pointer->focus.active)) {
		return false;
	}

	pointer_send_held_motion(pointer);
	wl_resource_for_each(resource, &pointer->focus.active)
	    wl_pointer_send_button(resource, button->press.serial, time,
	                           button->press.value, state);
	return true;
}

static bool
client_handle_axis(struct pointer_handler *handler, uint32_t time,
                   enum wl_pointer_axis axis,
                   enum wl_pointer_axis_source source, wl_fixed_t value,
                   int value120)
{
	struct pointer *pointer = wl_container_of(handler, pointer, client_handler);
	struct wl_resource *resource;
	int ver;

	if (wl_list_empty(&pointer->focus.active)) {
		return false;
	}

	pointer_send_held_motion(pointer);
	if (pointer->client_axis_source != -1) {
		assert(pointer->client_axis_source == source);
		source = -1;
	} else {
		pointer->client_axis_source = source;
	}

	wl_resource_for_each(resource, &pointer->focus.active)
	{
		ver = wl_resource_get_version(resource);
		if (source != -1 && ver >= WL_POINTER_AXIS_SOURCE_SINCE_VERSION) {
			wl_pointer_send_axis_source(resource, source);
		}
		if (value120) {
			if (ver >= WL_POINTER_AXIS_VALUE120_SINCE_VERSION) {
				wl_pointer_send_axis_value120(resource, axis, value120);
			} else if (ver >= WL_POINTER_AXIS_DISCRETE_SINCE_VERSION) {
				wl_pointer_send_axis_discrete(resource, axis, value120 / 120);
			}
		}
		if (value) {
			wl_pointer_send_axis(resource, time, axis, value);
		} else if (ver >= WL_POINTER_AXIS_STOP_SINCE_VERSION) {
			wl_pointer_send_axis_stop(resource, time, axis);
		}
	}
	return true;
}

static void
client_handle_frame(struct pointer_handler *handler)
{
	struct pointer *pointer = wl_container_of(handler, pointer, client_handler);
	struct wl_resource *resource;

	wl_resource_for_each(resource, &pointer->focus.active)
	{
		if (wl_resource_get_version(resource) >=
		    WL_POINTER_FRAME_SINCE_VERSION) {
			wl_pointer_send_frame(resource);
		}
	}
	pointer->client_axis_source = -1;
}

bool
pointer_initialize(struct pointer *pointer)
{
	struct screen *screen = wl_container_of(swc.screens.next, screen, link);
	struct swc_rectangle *geom = &screen->base.geometry;

	/* Center cursor in the geometry of the first screen. */
	pointer->x = wl_fixed_from_int(geom->x + geom->width / 2);
	pointer->y = wl_fixed_from_int(geom->y + geom->height / 2);
	pointer->focus_handler.enter = enter;
	pointer->focus_handler.leave = leave;
	pointer->client_handler.motion = client_handle_motion;
	pointer->client_handler.button = client_handle_button;
	pointer->client_handler.axis = client_handle_axis;
	pointer->client_handler.frame = client_handle_frame;
	pointer->client_handler.pending = false;
	pointer->client_axis_source = -1;
	pointer->motion.held = false;
	pointer->motion.timer = wl_event_loop_add_timer(swc.event_loop, retry_held_motion, pointer);
	if (!pointer->motion.timer)
		return false;
	wl_list_init(&pointer->handlers);
	wl_list_insert(&pointer->handlers, &pointer->client_handler.link);
	wl_array_init(&pointer->buttons);

	view_initialize(&pointer->cursor.view, &view_impl);
	pointer->cursor.surface = NULL;
	pointer->cursor.destroy_listener.notify = &handle_cursor_surface_destroy;
	pointer->cursor.scale = 1;
	pointer->cursor.enlarged = NULL;
	pointer->cursor.image = pointer->cursor.buffer = wld_create_buffer(
	    swc.backend->context, swc.backend->cursor_width,
	    swc.backend->cursor_height,
	    WLD_FORMAT_ARGB8888, WLD_FLAG_MAP | WLD_FLAG_CURSOR);
	pointer->cursor.internal_buffer = NULL;

	if (!pointer->cursor.buffer) {
		return false;
	}

	pointer_set_cursor(pointer, cursor_left_ptr);

#ifdef ENABLE_DRM
	wl_list_for_each(screen, &swc.screens, link)
		if (screen->planes.cursor)
			view_attach(&screen->planes.cursor->view, pointer->cursor.buffer);
#endif

	input_focus_initialize(&pointer->focus, &pointer->focus_handler);
	pixman_region32_init(&pointer->region);

	return true;
}

void
pointer_finalize(struct pointer *pointer)
{
	wl_event_source_remove(pointer->motion.timer);
	input_focus_finalize(&pointer->focus);
	pixman_region32_fini(&pointer->region);
}

void
pointer_set_focus(struct pointer *pointer, struct compositor_view *view)
{
	input_focus_set(&pointer->focus, view);
}

static void
clip_position(struct pointer *pointer, wl_fixed_t fx, wl_fixed_t fy)
{
	int32_t x, y, last_x, last_y;
	pixman_box32_t box;

	x = wl_fixed_to_int(fx);
	y = wl_fixed_to_int(fy);
	last_x = wl_fixed_to_int(pointer->x);
	last_y = wl_fixed_to_int(pointer->y);

	if (!pixman_region32_contains_point(&pointer->region, x, y, NULL)) {
		if (!pixman_region32_contains_point(&pointer->region, last_x, last_y,
		                                    &box)) {
			// a mode change can leave the old position off screen, so clamp to what is left
			if (!pixman_region32_not_empty(&pointer->region)) {
				WARNING("cursor is not in the visible screen area\n");
				return;
			}
			box = *pixman_region32_extents(&pointer->region);
		}

		/* Do some clipping. */
		fx = wl_fixed_from_int(MAX(MIN(x, box.x2 - 1), box.x1));
		fy = wl_fixed_from_int(MAX(MIN(y, box.y2 - 1), box.y1));
	}

	pointer->x = fx;
	pointer->y = fy;
}

void
pointer_set_region(struct pointer *pointer, pixman_region32_t *region)
{
	pixman_region32_copy(&pointer->region, region);
	clip_position(pointer, pointer->x, pointer->y);
}

static void
set_cursor(struct wl_client *client, struct wl_resource *resource,
           uint32_t serial, struct wl_resource *surface_resource,
           int32_t hotspot_x, int32_t hotspot_y)
{
	struct pointer *pointer = wl_resource_get_user_data(resource);
	struct surface *surface;
	int32_t old_x = pointer->cursor.hotspot.x, old_y = pointer->cursor.hotspot.y;

	(void)serial;

	if (client != pointer->focus.client) {
		return;
	}

	/* If forcing compositor cursor, ignore client cursor surfaces. */
	if (cursor_mode == SWC_CURSOR_MODE_COMPOSITOR ||
	    cursor_override != SWC_CURSOR_DEFAULT) {
		return;
	}

	surface =
	    surface_resource ? wl_resource_get_user_data(surface_resource) : NULL;
	bool changed = surface != pointer->cursor.surface;
	if (changed)
		drop_client_cursor_surface(pointer);
	pointer->cursor.surface = surface;
	pointer->cursor.image_hotspot.x = hotspot_x;
	pointer->cursor.image_hotspot.y = hotspot_y;
	place_hotspot(pointer);

	if (surface) {
		if (changed) {
			surface_set_view(surface, &pointer->cursor.view);
			wl_resource_add_destroy_listener(surface->resource,
			                                 &pointer->cursor.destroy_listener);
		}
		update_cursor(pointer);
		// the image can come before its hot spot, a card that has both still holds the old one
		if (!changed && (pointer->cursor.hotspot.x != old_x || pointer->cursor.hotspot.y != old_y))
			pointer_refresh_cursor(pointer);
	} else if (pointer->cursor.view.buffer) {
		view_attach(&pointer->cursor.view, NULL);
	}
}

static const struct wl_pointer_interface pointer_impl = {
    .set_cursor = set_cursor,
    .release = destroy_resource,
};

static void
unbind(struct wl_resource *resource)
{
	struct pointer *pointer = wl_resource_get_user_data(resource);
	input_focus_remove_resource(&pointer->focus, resource);
}

struct wl_resource *
pointer_bind(struct pointer *pointer, struct wl_client *client,
             uint32_t version, uint32_t id)
{
	struct wl_resource *client_resource;

	client_resource =
	    wl_resource_create(client, &wl_pointer_interface, version, id);
	if (!client_resource) {
		return NULL;
	}
	wl_resource_set_implementation(client_resource, &pointer_impl, pointer,
	                               &unbind);
	input_focus_add_resource(&pointer->focus, client_resource);

	return client_resource;
}

struct button *
pointer_get_button(struct pointer *pointer, uint32_t serial)
{
	struct button *button;

	wl_array_for_each(button, &pointer->buttons)
	{
		if (button->press.serial == serial) {
			return button;
		}
	}

	return NULL;
}

void
pointer_handle_button(struct pointer *pointer, uint32_t time, uint32_t value,
                      uint32_t state)
{
	struct pointer_handler *handler;
	struct button *button;
	uint32_t serial;

	serial = wl_display_next_serial(swc.display);

	if (state == WL_POINTER_BUTTON_STATE_RELEASED) {
		wl_array_for_each(button, &pointer->buttons)
		{
			if (button->press.value == value) {
				if (button->handler) {
					button->press.serial = serial;
					button->handler->button(button->handler, time, button,
					                        state);
					button->handler->pending = true;
				}

				array_remove(&pointer->buttons, button, sizeof(*button));
				break;
			}
		}
	} else {
		button = wl_array_add(&pointer->buttons, sizeof(*button));

		if (!button) {
			return;
		}

		button->press.value = value;
		button->press.serial = serial;
		button->handler = NULL;
		button->taken = false;

		wl_list_for_each(handler, &pointer->handlers, link)
		{
			if (handler->button &&
			    handler->button(handler, time, button, state)) {
				button->handler = handler;
				handler->pending = true;
				break;
			}
		}
	}
}

void
pointer_handle_axis(struct pointer *pointer, uint32_t time,
                    enum wl_pointer_axis axis,
                    enum wl_pointer_axis_source source, wl_fixed_t value,
                    int value120)
{
	struct pointer_handler *handler;

	wl_list_for_each(handler, &pointer->handlers, link)
	{
		if (handler->axis &&
		    handler->axis(handler, time, axis, source, value, value120)) {
			handler->pending = true;
			break;
		}
	}
}

static void
move_to(struct pointer *pointer, uint32_t time, wl_fixed_t x, wl_fixed_t y)
{
	struct pointer_handler *handler;

	clip_position(pointer, x, y);

	wl_list_for_each(handler, &pointer->handlers, link)
	{
		if (handler->motion &&
		    handler->motion(handler, time, pointer->x, pointer->y)) {
			handler->pending = true;
			break;
		}
	}

	update_cursor(pointer);
	pointer_constraints_update(pointer);
}

/* Pointer acceleration for relative devices (mice, PS/2, virtio, IOHID).
 *
 * Devices report counts, the cursor moves in pixels. Counts go 1:1 while the hand is slow,
 * so small precise moves stay exact, and the gain rises smoothly with the hand's speed up
 * to a ceiling, so a quick flick crosses the screen. The gain is
 *
 *     g(v) = 1                                     v <= V0
 *     g(v) = 1 + (G - 1) * u / (1 + u)             u = (v - V0) / VH
 *
 * with v in counts per millisecond: continuous at V0, rising with slope (G - 1) / VH there and
 * saturating at G. G grows with the screen, so a 4K desktop is not twice as far to cross as
 * 1080p, while the slow 1:1 zone stays the same. The user's speed scales the whole curve.
 * Clients that ask for relative motion (zwp_relative_pointer) still get the raw counts.
 */
#define ACCEL_V0 0.25 /* counts/ms where acceleration starts, about 250 counts/s */
#define ACCEL_VH 2.0  /* counts/ms past V0 where the gain is half way to its ceiling */
#define ACCEL_GMAX 4.0 /* ceiling on a 1920x1080 screen */
#define ACCEL_IDLE_MS 100 /* a longer gap starts a new movement */
#define ACCEL_REPORT_MS 8 /* the report interval assumed for the first report of a movement */
#define ACCEL_CONF "/Library/Preferences/org.puredarwin.argon.conf"

static struct {
	bool init, trace, env_speed, env_enabled, enabled;
	double speed;
	time_t conf_mtime;
	uint32_t conf_checked;
	bool moving, fresh;
	uint32_t last_time, dt;
	double velocity, base_velocity, frame_dist;
	double rx, ry;
} accel;

static double
accel_parse_speed(const char *s, double fallback)
{
	char *end;
	double v = strtod(s, &end);

	if (end == s || !(v > 0))
		return fallback;
	return v < 0.1 ? 0.1 : v > 10.0 ? 10.0 : v;
}

// POINTER_SPEED= and POINTER_ACCEL= lines in the Argon conf, the last one wins, read again when it changes
static void
accel_read_conf(uint32_t time)
{
	struct stat st;
	char line[128];
	FILE *f;

	if (accel.init && (uint32_t)(time - accel.conf_checked) < 1000)
		return;
	accel.conf_checked = time;
	if (stat(ACCEL_CONF, &st) != 0)
		st.st_mtime = 0;
	if (accel.init && st.st_mtime == accel.conf_mtime)
		return;
	accel.conf_mtime = st.st_mtime;
	if (!accel.env_speed)
		accel.speed = 1.0;
	if (!accel.env_enabled)
		accel.enabled = true;
	if (st.st_mtime == 0 || !(f = fopen(ACCEL_CONF, "r")))
		return;
	while (fgets(line, sizeof(line), f)) {
		if (!accel.env_speed && strncmp(line, "POINTER_SPEED=", 14) == 0)
			accel.speed = accel_parse_speed(line + 14, 1.0);
		else if (!accel.env_enabled && strncmp(line, "POINTER_ACCEL=", 14) == 0)
			accel.enabled = line[14] != '0';
	}
	fclose(f);
}

static void
accel_setup(uint32_t time)
{
	const char *env;

	if (!accel.init) {
		accel.trace = getenv("ARGON_POINTER_TRACE") != NULL;
		if ((env = getenv("ARGON_POINTER_SPEED")) && *env) {
			accel.env_speed = true;
			accel.speed = accel_parse_speed(env, 1.0);
		}
		if ((env = getenv("ARGON_POINTER_ACCEL")) && *env) {
			accel.env_enabled = true;
			accel.enabled = env[0] != '0';
		}
	}
	accel_read_conf(time);
	accel.init = true;
}

static double
accel_gain(struct pointer *pointer, double v)
{
	pixman_box32_t *box = pixman_region32_extents(&pointer->region);
	double w = box->x2 - box->x1, h = box->y2 - box->y1;
	double screen = w > 0 && h > 0 ? sqrt(w * h / (1920.0 * 1080.0)) : 1.0;
	double gmax, u;

	screen = screen < 1.0 ? 1.0 : screen > 2.0 ? 2.0 : screen;
	gmax = 1.0 + (ACCEL_GMAX - 1.0) * screen;
	if (v <= ACCEL_V0)
		return 1.0;
	u = (v - ACCEL_V0) / ACCEL_VH;
	return 1.0 + (gmax - 1.0) * u / (1.0 + u);
}

// device counts to cursor pixels, the fraction below wl_fixed's 1/256 carries to the next report
static void
accel_apply(struct pointer *pointer, uint32_t time, wl_fixed_t dx, wl_fixed_t dy,
            wl_fixed_t *ox, wl_fixed_t *oy)
{
	double fx = wl_fixed_to_double(dx), fy = wl_fixed_to_double(dy);
	double dist = sqrt(fx * fx + fy * fy), gain = 1.0;
	uint32_t gap = time - accel.last_time;

	accel_setup(time);
	if (!accel.moving || gap > ACCEL_IDLE_MS) {
		// a new movement, its first report covers about one report interval
		accel.moving = true;
		accel.fresh = true;
		accel.dt = ACCEL_REPORT_MS;
		accel.frame_dist = dist;
		accel.base_velocity = accel.velocity = dist / accel.dt;
	} else if (gap == 0) {
		// the same millisecond, X and Y of one report arriving apart, so they count together
		accel.frame_dist += dist;
		accel.velocity = accel.fresh ? accel.frame_dist / accel.dt
		                             : 0.5 * (accel.base_velocity + accel.frame_dist / accel.dt);
	} else {
		accel.fresh = false;
		accel.dt = gap > 2 * ACCEL_REPORT_MS ? 2 * ACCEL_REPORT_MS : gap;
		accel.frame_dist = dist;
		accel.base_velocity = accel.velocity;
		// half of the last estimate smooths out jitter in report timing
		accel.velocity = 0.5 * (accel.base_velocity + dist / accel.dt);
	}
	accel.last_time = time;
	if (accel.enabled)
		gain = accel_gain(pointer, accel.velocity);
	gain *= accel.speed;
	fx = fx * gain + accel.rx;
	fy = fy * gain + accel.ry;
	*ox = wl_fixed_from_double(fx);
	*oy = wl_fixed_from_double(fy);
	accel.rx = fx - wl_fixed_to_double(*ox);
	accel.ry = fy - wl_fixed_to_double(*oy);
	if (accel.trace)
		fprintf(stderr, "pointer-accel: t=%u d=(%.2f,%.2f) v=%.3f gain=%.3f out=(%.3f,%.3f)\n", time,
		        wl_fixed_to_double(dx), wl_fixed_to_double(dy), accel.velocity, gain,
		        wl_fixed_to_double(*ox), wl_fixed_to_double(*oy));
}

static void
set_relative(struct pointer *pointer, bool relative)
{
#ifdef ENABLE_DARWIN_FB
	if (fb_set_cursor_relative(relative)) {
		pointer_refresh_cursor(pointer);
		compositor_damage_all();
	}
#endif
}

// the deltas go out before clipping, so relative motion keeps coming at the screen edge;
// relative-pointer clients get the raw deltas, the cursor moves by the accelerated ones
void
pointer_handle_relative_motion(struct pointer *pointer, uint32_t time,
                               wl_fixed_t dx, wl_fixed_t dy)
{
	wl_fixed_t ax, ay, x, y;

	set_relative(pointer, true);
#ifdef PD_VIRTIO_CURSOR
	// QEMU shows the host pointer as the guest cursor and has already accelerated it, the
	// cursor has to move by exactly the deltas QEMU sent or the two positions part
	if (fb_hardware_cursor_active()) {
		ax = dx;
		ay = dy;
		accel_setup(time);
		if (accel.trace)
			fprintf(stderr, "pointer-raw: t=%u d=(%d,%d) at=(%d,%d)\n", time, wl_fixed_to_int(dx),
			        wl_fixed_to_int(dy), wl_fixed_to_int(pointer->x), wl_fixed_to_int(pointer->y));
	} else
#endif
		accel_apply(pointer, time, dx, dy, &ax, &ay);
	x = pointer->x + ax;
	y = pointer->y + ay;

	if (pointer_constraints_motion(pointer, time, ax, ay, dx, dy, &x, &y))
		move_to(pointer, time, x, y);
}

void
pointer_handle_absolute_motion(struct pointer *pointer, uint32_t time,
                               wl_fixed_t x, wl_fixed_t y)
{
	wl_fixed_t dx = pointer->device_valid ? x - pointer->device_x : x - pointer->x;
	wl_fixed_t dy = pointer->device_valid ? y - pointer->device_y : y - pointer->y;

	set_relative(pointer, false);
	pointer->device_x = x;
	pointer->device_y = y;
	pointer->device_valid = true;
	if (pointer_constraints_motion(pointer, time, dx, dy, dx, dy, &x, &y))
		move_to(pointer, time, x, y);
}

// moves the cursor without motion events, for the cursor hint on unlock
void
pointer_warp(struct pointer *pointer, wl_fixed_t x, wl_fixed_t y)
{
	clip_position(pointer, x, y);
	update_cursor(pointer);
}

void
pointer_handle_frame(struct pointer *pointer)
{
	struct pointer_handler *handler;

	wl_list_for_each(handler, &pointer->handlers, link)
	{
		if (handler->pending && handler->frame) {
			handler->frame(handler);
			handler->pending = false;
		}
	}

	update_cursor(pointer);
}
