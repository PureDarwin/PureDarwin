/* swc: data.h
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

#ifndef SWC_DATA_H
#define SWC_DATA_H

#include <stdbool.h>
#include <stdint.h>

struct wl_array;
struct wl_client;

// a source the compositor itself speaks for, such as an X11 program
struct data_source_handler {
	// takes fd over
	void (*send)(void *data, const char *mime_type, int fd);
	void (*destroyed)(void *data);
};

struct wl_resource *
data_source_new(struct wl_client *client, uint32_t version, uint32_t id);
// lives as long as client, which never hears of it
struct wl_resource *
data_source_new_internal(struct wl_client *client, const struct data_source_handler *handler, void *data);
bool
data_source_is_internal(struct wl_resource *source);
bool
data_source_add_type(struct wl_resource *source, const char *mime_type);
struct wl_array *
data_source_types(struct wl_resource *source);
// takes fd over
void
data_source_send(struct wl_resource *source, const char *mime_type, int fd);
// something else is on the clipboard now
void
data_source_cancel(struct wl_resource *source);
struct wl_resource *
data_offer_new(struct wl_client *client, struct wl_resource *source,
               uint32_t version);
void
data_send_mime_types(struct wl_resource *source, struct wl_resource *offer);
void
data_offer_start_drag(struct wl_resource *offer);
bool
data_source_drop_ok(struct wl_resource *source);
void
data_source_set_dropped(struct wl_resource *source, void (*finished)(void *context), void *context);
void
data_source_clear_finished(struct wl_resource *source);

#endif
