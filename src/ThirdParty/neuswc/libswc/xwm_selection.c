// xwm_selection.c - the clipboard between X11 programs and the desktop, both ways
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Copied data stays with the program that has it until someone pastes. A paste then runs as one transfer: from
// a Wayland client's pipe into a property of the X window that asks, or from a property into a client's pipe.

#include "data.h"
#include "data_device.h"
#include "event.h"
#include "internal.h"
#include "seat.h"
#include "util.h"
#include "xserver.h"
#include "xwm_private.h"

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <unistd.h>
#include <wayland-server.h>
#include <xcb/xfixes.h>

#define ATOM(name) xwm.atoms[ATOM_##name]
// more than this goes over in pieces, the INCR way
#define CHUNK (64 * 1024)
// what one turn of the event loop reads from a property or writes to a pipe
#define READ_SIZE (256 * 1024)
#define WRITE_SIZE (64 * 1024)
#define MAX_TRANSFERS 32
#define MAX_MIME_LENGTH 255
#define MAX_TYPES 64
#define TRANSFER_TIMEOUT_MS 30000

// to an X window that pastes
struct outgoing {
	struct wl_list link;
	xcb_selection_request_event_t request;
	int fd;
	struct wl_event_source *source, *timer;
	struct wl_array data;
	bool finished, incremental, property_set, last_sent;
};

// from the X client that owns the clipboard
struct incoming {
	struct wl_list link;
	xcb_window_t window;
	int fd;
	struct wl_event_source *source, *timer;
	struct wl_array data;
	size_t written;
	// how much of the current property has been read, in 32 bit units
	uint32_t offset;
	// more: the property has data left, wanted: the owner is to write the next piece
	bool incremental, finished, started, more, wanted;
};

struct x_type {
	xcb_atom_t atom;
	char *mime;
};

static struct {
	struct wl_list outgoing, incoming;
	struct wl_listener selection_listener;
	bool listening;
	// what we offer the desktop for an X client, NULL while something else is on the clipboard
	struct wl_resource *source;
	struct x_type types[MAX_TYPES];
	size_t type_count;
	xcb_timestamp_t timestamp;
	bool owner;
	// atoms for the types of a Wayland client's data
	struct x_type offered[MAX_TYPES];
	size_t offered_count;
	unsigned generation;
} clip;

static size_t
transfer_count(void)
{
	return wl_list_length(&clip.outgoing) + wl_list_length(&clip.incoming);
}

static void
set_nonblocking(int fd)
{
	fcntl(fd, F_SETFD, FD_CLOEXEC);
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
}

static void
free_types(struct x_type *types, size_t *count)
{
	for (size_t i = 0; i < *count; i++)
		free(types[i].mime);
	*count = 0;
}

/* the desktop's data to X */

// another transfer to the same window still has to hear of its properties
static bool
is_requestor_busy(const struct outgoing *out)
{
	struct outgoing *other;

	wl_list_for_each(other, &clip.outgoing, link) {
		if (other != out && other->incremental && other->request.requestor == out->request.requestor)
			return true;
	}
	return false;
}

static void
end_outgoing(struct outgoing *out)
{
	if (out->source)
		wl_event_source_remove(out->source);
	if (out->timer)
		wl_event_source_remove(out->timer);
	if (out->fd >= 0)
		close(out->fd);
	if (out->incremental && out->request.requestor != xwm.selection_window && !is_requestor_busy(out)) {
		// the window manager may watch the same window, its own mask goes back in place
		uint32_t mask = xwm_event_mask(out->request.requestor);

		xcb_change_window_attributes(xwm.connection, out->request.requestor, XCB_CW_EVENT_MASK, &mask);
	}
	wl_array_release(&out->data);
	wl_list_remove(&out->link);
	free(out);
	xwm_flush();
}

static void
answer(const xcb_selection_request_event_t *request, xcb_atom_t property)
{
	xcb_selection_notify_event_t event = {
	    .response_type = XCB_SELECTION_NOTIFY,
	    .time = request->time,
	    .requestor = request->requestor,
	    .selection = request->selection,
	    .target = request->target,
	    .property = property,
	};

	xcb_send_event(xwm.connection, false, request->requestor, XCB_EVENT_MASK_NO_EVENT, (const char *)&event);
	xwm_flush();
}

static int
handle_timeout_out(void *data)
{
	struct outgoing *out = data;

	if (!out->incremental)
		answer(&out->request, XCB_ATOM_NONE);
	end_outgoing(out);
	return 0;
}

// the next piece, once the X client has taken the last one away. Nothing at all is the end
static void
send_piece(struct outgoing *out)
{
	size_t size = MIN(out->data.size, CHUNK);

	if (out->property_set || out->last_sent || (size == 0 && !out->finished))
		return;
	xcb_change_property(xwm.connection, XCB_PROP_MODE_REPLACE, out->request.requestor, out->request.property,
	                    out->request.target, 8, size, out->data.data);
	xwm_flush();
	out->property_set = true;
	out->last_sent = size == 0;
	if (size > 0)
		array_remove(&out->data, out->data.data, size);
	wl_event_source_timer_update(out->timer, TRANSFER_TIMEOUT_MS);
}

static int
handle_out_readable(int fd, uint32_t mask, void *data)
{
	struct outgoing *out = data;
	char buffer[16384];
	ssize_t length;

	(void)mask;
	length = read(fd, buffer, sizeof(buffer));
	if (length < 0 && (errno == EAGAIN || errno == EINTR))
		return 0;
	if (length > 0) {
		void *space = wl_array_add(&out->data, length);

		if (space)
			memcpy(space, buffer, length);
		else
			length = 0;
	}
	if (length <= 0) {
		out->finished = true;
		wl_event_source_remove(out->source);
		out->source = NULL;
	}

	if (!out->incremental && out->data.size > CHUNK) {
		uint32_t size = out->data.size, events = xwm_event_mask(out->request.requestor) | XCB_EVENT_MASK_PROPERTY_CHANGE;

		out->incremental = true;
		out->property_set = true;
		xcb_change_window_attributes(xwm.connection, out->request.requestor, XCB_CW_EVENT_MASK, &events);
		xcb_change_property(xwm.connection, XCB_PROP_MODE_REPLACE, out->request.requestor, out->request.property,
		                    ATOM(INCR), 32, 1, &size);
		answer(&out->request, out->request.property);
	} else if (out->incremental) {
		send_piece(out);
	} else if (out->finished) {
		xcb_change_property(xwm.connection, XCB_PROP_MODE_REPLACE, out->request.requestor, out->request.property,
		                    out->request.target, 8, out->data.size, out->data.data);
		answer(&out->request, out->request.property);
		end_outgoing(out);
		return 0;
	}
	// a client that writes faster than X takes it waits, instead of filling the compositor's memory
	if (out->source)
		wl_event_source_fd_update(out->source, out->data.size > 16 * CHUNK ? 0 : WL_EVENT_READABLE);
	return 0;
}

static struct wl_resource *
current_selection(void)
{
	return swc.seat->data_device->selection;
}

static bool
is_text(const char *mime)
{
	return strcmp(mime, "text/plain;charset=utf-8") == 0 || strcmp(mime, "UTF8_STRING") == 0;
}

static xcb_atom_t
atom_for_mime(const char *mime)
{
	if (is_text(mime))
		return ATOM(UTF8_STRING);
	for (size_t i = 0; i < clip.offered_count; i++) {
		if (strcmp(clip.offered[i].mime, mime) == 0)
			return clip.offered[i].atom;
	}
	return XCB_ATOM_NONE;
}

static const char *
mime_for_target(struct wl_resource *source, xcb_atom_t target)
{
	const char *plain = NULL;
	char **mime;

	wl_array_for_each(mime, data_source_types(source)) {
		if (atom_for_mime(*mime) == target)
			return *mime;
		if (strcmp(*mime, "text/plain") == 0)
			plain = *mime;
	}
	// old programs only ask for these
	if (target == ATOM(UTF8_STRING) || target == ATOM(TEXT))
		return plain;
	return NULL;
}

static void
send_targets(const xcb_selection_request_event_t *request, struct wl_resource *source)
{
	xcb_atom_t targets[MAX_TYPES + 4], atom;
	uint32_t count = 0;
	char **mime;
	bool text = false;

	targets[count++] = ATOM(TARGETS);
	targets[count++] = ATOM(TIMESTAMP);
	wl_array_for_each(mime, data_source_types(source)) {
		atom = atom_for_mime(*mime);
		text |= is_text(*mime) || strcmp(*mime, "text/plain") == 0;
		if (atom != XCB_ATOM_NONE && atom != ATOM(UTF8_STRING) && count < MAX_TYPES)
			targets[count++] = atom;
	}
	if (text)
		targets[count++] = ATOM(UTF8_STRING);
	xcb_change_property(xwm.connection, XCB_PROP_MODE_REPLACE, request->requestor, request->property, XCB_ATOM_ATOM,
	                    32, count, targets);
	answer(request, request->property);
}

static void
handle_request(const xcb_selection_request_event_t *event)
{
	struct wl_resource *source = current_selection();
	xcb_selection_request_event_t request = *event;
	struct outgoing *out;
	const char *mime;
	int fds[2];

	// ICCCM: a client from long ago leaves the property out
	if (request.property == XCB_ATOM_NONE)
		request.property = request.target;
	if (request.selection != ATOM(CLIPBOARD) || !clip.owner || !source || source == clip.source) {
		answer(&request, XCB_ATOM_NONE);
		return;
	}
	if (request.target == ATOM(TARGETS)) {
		send_targets(&request, source);
		return;
	}
	if (request.target == ATOM(TIMESTAMP)) {
		xcb_change_property(xwm.connection, XCB_PROP_MODE_REPLACE, request.requestor, request.property,
		                    XCB_ATOM_INTEGER, 32, 1, &clip.timestamp);
		answer(&request, request.property);
		return;
	}
	mime = mime_for_target(source, request.target);
	if (!mime || transfer_count() >= MAX_TRANSFERS || !(out = calloc(1, sizeof(*out)))) {
		answer(&request, XCB_ATOM_NONE);
		return;
	}
	if (pipe(fds) != 0) {
		free(out);
		answer(&request, XCB_ATOM_NONE);
		return;
	}
	set_nonblocking(fds[0]);
	fcntl(fds[1], F_SETFD, FD_CLOEXEC);
	out->request = request;
	out->fd = fds[0];
	wl_array_init(&out->data);
	wl_list_insert(&clip.outgoing, &out->link);
	out->source = wl_event_loop_add_fd(swc.event_loop, out->fd, WL_EVENT_READABLE, handle_out_readable, out);
	out->timer = wl_event_loop_add_timer(swc.event_loop, handle_timeout_out, out);
	// takes the write end
	data_source_send(source, mime, fds[1]);
	if (!out->source || !out->timer) {
		answer(&request, XCB_ATOM_NONE);
		end_outgoing(out);
		return;
	}
	wl_event_source_timer_update(out->timer, TRANSFER_TIMEOUT_MS);
}

/* X's data to the desktop */

static void
end_incoming(struct incoming *in)
{
	xwm_forget(in);
	if (in->source)
		wl_event_source_remove(in->source);
	if (in->timer)
		wl_event_source_remove(in->timer);
	close(in->fd);
	xcb_destroy_window(xwm.connection, in->window);
	xwm_flush();
	wl_array_release(&in->data);
	wl_list_remove(&in->link);
	free(in);
}

static int
handle_timeout_in(void *data)
{
	end_incoming(data);
	return 0;
}

static void
handle_data(void *data, void *answer_data);

static void
read_piece(struct incoming *in)
{
	xcb_get_property_cookie_t cookie = xcb_get_property(xwm.connection, 0, in->window, ATOM(_PD_SELECTION),
	                                                    XCB_GET_PROPERTY_TYPE_ANY, in->offset, READ_SIZE / 4);

	if (in->timer)
		wl_event_source_timer_update(in->timer, TRANSFER_TIMEOUT_MS);
	xwm_flush();
	// may end the transfer at once
	xwm_expect(cookie.sequence, handle_data, in);
}

// taking the property away asks the owner for the next piece
static void
want_piece(struct incoming *in)
{
	in->offset = 0;
	in->wanted = true;
	xcb_delete_property(xwm.connection, in->window, ATOM(_PD_SELECTION));
	xwm_flush();
	if (in->timer)
		wl_event_source_timer_update(in->timer, TRANSFER_TIMEOUT_MS);
}

static int
handle_in_writable(int fd, uint32_t mask, void *data)
{
	struct incoming *in = data;
	size_t end = MIN(in->data.size, in->written + WRITE_SIZE);
	struct pollfd room = {.fd = fd, .events = POLLOUT};

	(void)mask;
	// the client can take the non blocking mode back, a pipe with room takes this much either way
	while (in->written < end) {
		ssize_t length;

		if (poll(&room, 1, 0) <= 0)
			return 0;
		length = write(fd, (char *)in->data.data + in->written, MIN(end - in->written, PIPE_BUF));
		if (length < 0 && (errno == EAGAIN || errno == EINTR))
			return 0;
		// the reader has gone away
		if (length < 0) {
			end_incoming(in);
			return 0;
		}
		in->written += length;
	}
	if (in->written < in->data.size)
		return 0;
	in->data.size = in->written = 0;
	if (in->finished) {
		end_incoming(in);
		return 0;
	}
	// not only switched off, a reader that goes away now would be reported without end
	wl_event_source_remove(in->source);
	in->source = NULL;
	if (in->more)
		read_piece(in);
	else
		want_piece(in);
	return 0;
}

static void
handle_data(void *data, void *answer_data)
{
	struct incoming *in = data;
	xcb_get_property_reply_t *reply = answer_data;
	size_t length = reply ? (size_t)xcb_get_property_value_length(reply) : 0;
	void *space;

	if (!reply || reply->type == XCB_ATOM_NONE) {
		end_incoming(in);
		return;
	}
	if (reply->type == ATOM(INCR) && !in->incremental) {
		in->incremental = true;
		want_piece(in);
		return;
	}
	in->more = length > 0 && reply->bytes_after > 0;
	in->finished = !in->more && (!in->incremental || (length == 0 && in->offset == 0));
	in->offset += length / 4;
	if (length > 0) {
		if (!(space = wl_array_add(&in->data, length))) {
			end_incoming(in);
			return;
		}
		memcpy(space, xcb_get_property_value(reply), length);
	}
	if (!in->source)
		in->source = wl_event_loop_add_fd(swc.event_loop, in->fd, WL_EVENT_WRITABLE, handle_in_writable, in);
	if (!in->source)
		end_incoming(in);
}

static struct incoming *
find_incoming(xcb_window_t id)
{
	struct incoming *in;

	wl_list_for_each(in, &clip.incoming, link) {
		if (in->window == id)
			return in;
	}
	return NULL;
}

// a Wayland client pastes what an X client copied
static void
source_send(void *data, const char *mime, int fd)
{
	struct incoming *in = NULL;
	xcb_atom_t target = XCB_ATOM_NONE;
	uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;

	(void)data;
	for (size_t i = 0; i < clip.type_count && target == XCB_ATOM_NONE; i++) {
		if (strcmp(clip.types[i].mime, mime) == 0)
			target = clip.types[i].atom;
	}
	if (target == XCB_ATOM_NONE || !xwm.connection || transfer_count() >= MAX_TRANSFERS ||
	    !(in = calloc(1, sizeof(*in)))) {
		close(fd);
		return;
	}
	set_nonblocking(fd);
	in->fd = fd;
	in->window = xcb_generate_id(xwm.connection);
	wl_array_init(&in->data);
	wl_list_insert(&clip.incoming, &in->link);
	in->timer = wl_event_loop_add_timer(swc.event_loop, handle_timeout_in, in);
	if (in->timer)
		wl_event_source_timer_update(in->timer, TRANSFER_TIMEOUT_MS);
	// a window of its own for each transfer, so two at once do not mix
	xcb_create_window(xwm.connection, 0, in->window, xwm.screen->root, -10, -10, 1, 1, 0,
	                  XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, XCB_CW_EVENT_MASK, &mask);
	xcb_convert_selection(xwm.connection, in->window, ATOM(CLIPBOARD), target, ATOM(_PD_SELECTION),
	                      clip.timestamp);
	xwm_flush();
}

static void
handle_source_gone(void *data)
{
	(void)data;
	clip.source = NULL;
}

static const struct data_source_handler source_handler = {
	.send = source_send,
	.destroyed = handle_source_gone,
};

static void
add_type(xcb_atom_t atom, const char *mime, size_t length)
{
	if (clip.type_count >= MAX_TYPES)
		return;
	for (size_t i = 0; i < clip.type_count; i++) {
		if (strlen(clip.types[i].mime) == length && strncmp(clip.types[i].mime, mime, length) == 0)
			return;
	}
	if ((clip.types[clip.type_count].mime = strndup(mime, length)))
		clip.types[clip.type_count++].atom = atom;
}

// the clipboard's new types are complete, so the desktop gets to see it
static void
offer_types(void)
{
	struct wl_resource *source;

	if (clip.type_count == 0 || !swc_xserver.client)
		return;
	source = data_source_new_internal(swc_xserver.client, &source_handler, NULL);
	if (!source)
		return;
	for (size_t i = 0; i < clip.type_count; i++)
		data_source_add_type(source, clip.types[i].mime);
	data_device_set_selection(swc.seat->data_device, source);
	// set after it, taking the old one away clears it
	clip.source = source;
}

struct name_request {
	unsigned generation;
	xcb_atom_t atom;
	bool last;
};

static void
handle_type_name(void *data, void *answer_data)
{
	struct name_request *request = data;
	xcb_get_atom_name_reply_t *reply = answer_data;

	if (request->generation == clip.generation) {
		if (reply) {
			const char *name = xcb_get_atom_name_name(reply);
			size_t length = xcb_get_atom_name_name_length(reply);

			// names with a slash are mime types, the rest is X's own business. One longer than a message to a
			// Wayland client may be would end that client
			if (length <= MAX_MIME_LENGTH && memchr(name, '/', length))
				add_type(request->atom, name, length);
		}
		if (request->last)
			offer_types();
	}
	free(request);
}

static void
handle_targets(void *data, void *answer_data)
{
	xcb_get_property_reply_t *reply = answer_data;
	const xcb_atom_t *atoms = reply ? xcb_get_property_value(reply) : NULL;
	size_t count = reply && reply->format == 32 ? xcb_get_property_value_length(reply) / 4 : 0, asked = 0;
	xcb_atom_t text = XCB_ATOM_NONE, names[MAX_TYPES];

	(void)data;
	free_types(clip.types, &clip.type_count);
	clip.generation++;
	for (size_t i = 0; i < count; i++) {
		if (atoms[i] == ATOM(UTF8_STRING))
			text = atoms[i];
		else if (atoms[i] == XCB_ATOM_STRING && text == XCB_ATOM_NONE)
			text = atoms[i];
		else if (atoms[i] > 68 && atoms[i] != ATOM(TARGETS) && atoms[i] != ATOM(TIMESTAMP) &&
		         atoms[i] != ATOM(TEXT) && atoms[i] != ATOM(DELETE) && asked < MAX_TYPES)
			names[asked++] = atoms[i];
	}
	if (text != XCB_ATOM_NONE) {
		add_type(text, "text/plain;charset=utf-8", 24);
		add_type(text, "UTF8_STRING", 11);
		add_type(text, "text/plain", 10);
	}
	if (asked == 0)
		offer_types();
	for (size_t i = 0; i < asked; i++) {
		struct name_request *request = calloc(1, sizeof(*request));

		if (!request)
			break;
		request->generation = clip.generation;
		request->atom = names[i];
		request->last = i == asked - 1;
		xwm_expect(xcb_get_atom_name(xwm.connection, names[i]).sequence, handle_type_name, request);
	}
	xwm_flush();
}

static void
handle_owner_change(xcb_xfixes_selection_notify_event_t *event)
{
	if (event->selection != ATOM(CLIPBOARD))
		return;
	if (event->owner == xwm.selection_window) {
		clip.timestamp = event->selection_timestamp;
		return;
	}
	clip.owner = false;
	if (event->owner == XCB_WINDOW_NONE) {
		// the program that had it is gone, and its data with it
		if (clip.source && current_selection() == clip.source)
			data_device_set_selection(swc.seat->data_device, NULL);
		return;
	}
	clip.timestamp = event->timestamp;
	xcb_convert_selection(xwm.connection, xwm.selection_window, ATOM(CLIPBOARD), ATOM(TARGETS), ATOM(_PD_SELECTION),
	                      event->timestamp);
	xwm_flush();
}

static void
handle_converted(xcb_selection_notify_event_t *event)
{
	struct incoming *in = find_incoming(event->requestor);
	xcb_get_property_cookie_t cookie;

	if (in) {
		// any client can send this event again
		if (in->started)
			return;
		in->started = true;
		if (event->property == XCB_ATOM_NONE)
			end_incoming(in);
		else
			read_piece(in);
		return;
	}
	if (event->requestor != xwm.selection_window || event->target != ATOM(TARGETS) ||
	    event->property == XCB_ATOM_NONE)
		return;
	cookie = xcb_get_property(xwm.connection, 1, xwm.selection_window, ATOM(_PD_SELECTION), XCB_ATOM_ATOM, 0, 4096);
	xwm_expect(cookie.sequence, handle_targets, NULL);
	xwm_flush();
}

void
xwm_selection_event(xcb_generic_event_t *event)
{
	uint8_t type = event->response_type & ~0x80;

	if (type == XCB_SELECTION_REQUEST)
		handle_request((void *)event);
	else if (type == XCB_SELECTION_NOTIFY)
		handle_converted((void *)event);
	else if (type == xwm.xfixes->first_event + XCB_XFIXES_SELECTION_NOTIFY)
		handle_owner_change((void *)event);
}

bool
xwm_selection_property(xcb_property_notify_event_t *event)
{
	struct outgoing *out;
	struct incoming *in;

	if (event->state == XCB_PROPERTY_NEW_VALUE) {
		if (event->window == xwm.selection_window)
			return true;
		if (!(in = find_incoming(event->window)))
			return false;
		// the first value is announced by the selection event, only later pieces are told this way. One that
		// was not asked for would pile up in our memory
		if (in->wanted && event->atom == ATOM(_PD_SELECTION)) {
			in->wanted = false;
			read_piece(in);
		}
		return true;
	}
	wl_list_for_each(out, &clip.outgoing, link) {
		if (!out->incremental || out->request.requestor != event->window || out->request.property != event->atom)
			continue;
		out->property_set = false;
		if (out->last_sent) {
			end_outgoing(out);
			return true;
		}
		send_piece(out);
		// a paused client goes on once there is room again
		if (out->source && out->data.size <= 16 * CHUNK)
			wl_event_source_fd_update(out->source, WL_EVENT_READABLE);
		return true;
	}
	return event->window == xwm.selection_window || find_incoming(event->window) != NULL;
}

static void
handle_offered_name(void *data, void *answer_data)
{
	struct x_type *type = data;
	xcb_intern_atom_reply_t *reply = answer_data;

	type->atom = reply ? reply->atom : XCB_ATOM_NONE;
}

// the desktop has something new on the clipboard, X clients come to us for it
static void
handle_selection(struct wl_listener *listener, void *data)
{
	struct event *event = data;
	struct wl_resource *source = current_selection();
	char **mime;

	(void)listener;
	if (event->type != DATA_DEVICE_EVENT_SELECTION_CHANGED || !xwm.connection)
		return;
	if (source && data_source_is_internal(source))
		return;
	for (size_t i = 0; i < clip.offered_count; i++)
		xwm_forget(&clip.offered[i]);
	free_types(clip.offered, &clip.offered_count);
	if (!source) {
		if (clip.owner)
			xcb_set_selection_owner(xwm.connection, XCB_WINDOW_NONE, ATOM(CLIPBOARD), clip.timestamp);
		clip.owner = false;
		xwm_flush();
		return;
	}
	wl_array_for_each(mime, data_source_types(source)) {
		struct x_type *type = &clip.offered[clip.offered_count];

		if (!strchr(*mime, '/') || clip.offered_count >= MAX_TYPES || !(type->mime = strdup(*mime)))
			continue;
		type->atom = XCB_ATOM_NONE;
		clip.offered_count++;
		xwm_expect(xcb_intern_atom(xwm.connection, 0, strlen(*mime), *mime).sequence, handle_offered_name, type);
	}
	clip.owner = true;
	// taken again each time, so X clients that follow the clipboard hear of it
	xcb_set_selection_owner(xwm.connection, xwm.selection_window, ATOM(CLIPBOARD), XCB_CURRENT_TIME);
	xwm_flush();
}

void
xwm_selection_initialize(void)
{
	struct event event = {.type = DATA_DEVICE_EVENT_SELECTION_CHANGED};
	uint32_t mask = XCB_EVENT_MASK_PROPERTY_CHANGE;

	memset(&clip, 0, sizeof(clip));
	wl_list_init(&clip.outgoing);
	wl_list_init(&clip.incoming);
	xwm.selection_window = xcb_generate_id(xwm.connection);
	xcb_create_window(xwm.connection, 0, xwm.selection_window, xwm.screen->root, -10, -10, 1, 1, 0,
	                  XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, XCB_CW_EVENT_MASK, &mask);
	xcb_xfixes_select_selection_input(xwm.connection, xwm.selection_window, ATOM(CLIPBOARD),
	                                  XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER |
	                                      XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_WINDOW_DESTROY |
	                                      XCB_XFIXES_SELECTION_EVENT_MASK_SELECTION_CLIENT_CLOSE);
	clip.selection_listener.notify = handle_selection;
	wl_signal_add(&swc.seat->data_device->event_signal, &clip.selection_listener);
	clip.listening = true;
	// what was copied before the first X program started
	if (current_selection())
		handle_selection(&clip.selection_listener, &event);
}

void
xwm_selection_finalize(void)
{
	struct outgoing *out, *next_out;
	struct incoming *in, *next_in;

	if (!clip.listening)
		return;
	clip.listening = false;
	wl_list_remove(&clip.selection_listener.link);
	if (clip.source && current_selection() == clip.source)
		data_device_set_selection(swc.seat->data_device, NULL);
	wl_list_for_each_safe(out, next_out, &clip.outgoing, link)
		end_outgoing(out);
	wl_list_for_each_safe(in, next_in, &clip.incoming, link)
		end_incoming(in);
	free_types(clip.types, &clip.type_count);
	free_types(clip.offered, &clip.offered_count);
}
