/*
 * event_queue.h - an application's events between its display connection and AppKit.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#ifndef WINDOWSERVER_EVENT_QUEUE_H
#define WINDOWSERVER_EVENT_QUEUE_H

#include <WindowServer/message.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// the NSEventType values NSApplication's translation switches on, spelled out as AppKit's headers are Objective-C
enum {
    WS_LEFT_MOUSE_DOWN  = 1,
    WS_LEFT_MOUSE_UP    = 2,
    WS_RIGHT_MOUSE_DOWN = 3,
    WS_RIGHT_MOUSE_UP   = 4,
    WS_MOUSE_MOVED      = 5,
    WS_LEFT_MOUSE_DRAGGED  = 6,
    WS_RIGHT_MOUSE_DRAGGED = 7,
    WS_MOUSE_EXITED     = 9,
    WS_KEY_DOWN         = 10,
    WS_KEY_UP           = 11,
    WS_SCROLL_WHEEL     = 22,
    WS_OTHER_MOUSE_DOWN = 25,
    WS_OTHER_MOUSE_UP   = 26,
    WS_OTHER_MOUSE_DRAGGED = 27,
};

/* The queue grows with what the application has not read, so a slow one loses nothing. One that never reads is
 * bounded: past the limit new presses and scrolling are turned away, a turned away press together with its release,
 * and the reserve is kept for the releases of earlier presses and for focus and window changes. */
#define WS_QUEUE_LIMIT   65536u
#define WS_QUEUE_RESERVE 4096u
#define WS_QUEUE_START   64u

// zeroed is empty, the owner's lock covers every call
struct wsEventQueue {
    struct mach_event *events;
    unsigned head, count, capacity;
    int full;
    // presses turned away, by key code and then the three buttons
    unsigned char refused[256 + 3];
};

static inline int wsEventJoins(int code) {
    return code == WS_SCROLL_WHEEL || code == WS_MOUSE_MOVED || code == WS_LEFT_MOUSE_DRAGGED || code == WS_RIGHT_MOUSE_DRAGGED ||
           code == WS_OTHER_MOUSE_DRAGGED || code == WS_EVENT_DRAG_MOTION;
}

// where a press or release is remembered in refused, -1 for anything else
static inline int wsEventPressSlot(const struct mach_event *event, int *down) {
    int code = event->code;

    *down = code == WS_KEY_DOWN || code == WS_LEFT_MOUSE_DOWN || code == WS_RIGHT_MOUSE_DOWN || code == WS_OTHER_MOUSE_DOWN;
    switch (code) {
    case WS_KEY_DOWN: case WS_KEY_UP: return event->keycode & 0xff;
    case WS_LEFT_MOUSE_DOWN: case WS_LEFT_MOUSE_UP: return 256;
    case WS_RIGHT_MOUSE_DOWN: case WS_RIGHT_MOUSE_UP: return 257;
    case WS_OTHER_MOUSE_DOWN: case WS_OTHER_MOUSE_UP: return 258;
    }
    return -1;
}

static inline int wsEventQueueGrow(struct wsEventQueue *queue) {
    unsigned capacity = queue->capacity != 0 ? queue->capacity * 2 : WS_QUEUE_START;
    struct mach_event *events = malloc(capacity * sizeof(*events));

    if (events == NULL)
        return 0;
    for (unsigned i = 0; i < queue->count; i++)
        events[i] = queue->events[(queue->head + i) % queue->capacity];
    free(queue->events);
    queue->events = events;
    queue->head = 0;
    queue->capacity = capacity;
    return 1;
}

static inline void wsEventQueuePush(struct wsEventQueue *queue, const struct mach_event *event) {
    unsigned limit = WS_QUEUE_LIMIT;
    int down, slot = wsEventPressSlot(event, &down);

    // motion and scrolling join their own kind still waiting right before them, never across another event.
    // A touchpad scrolls in more steps than a window can draw
    if (queue->count > 0 && wsEventJoins(event->code)) {
        struct mach_event *last = &queue->events[(queue->head + queue->count - 1) % queue->capacity];

        if (last->code == event->code && last->windowID == event->windowID && last->mods == event->mods) {
            double dx = last->dx + event->dx, dy = last->dy + event->dy;

            *last = *event;
            last->dx = dx;
            last->dy = dy;
            return;
        }
    }
    if (slot >= 0 && !down && queue->refused[slot]) {
        queue->refused[slot] = 0;
        return;
    }
    if ((slot >= 0 && !down) || event->code == WS_MOUSE_EXITED ||
        (event->code >= WS_EVENT_FOCUS_GAINED && event->code != WS_EVENT_DRAG_MOTION))
        limit += WS_QUEUE_RESERVE;

    if (queue->count >= limit || (queue->count == queue->capacity && !wsEventQueueGrow(queue))) {
        // a repeat turned away leaves the press it repeats, whose release is still wanted
        if (slot >= 0 && down && !event->repeat)
            queue->refused[slot] = 1;
        if (!queue->full)
            fprintf(stderr, "WindowServer: %u events unread, turning new input away\n", queue->count);
        queue->full = 1;
        return;
    }
    if (slot >= 0 && down)
        queue->refused[slot] = 0;
    queue->events[(queue->head + queue->count) % queue->capacity] = *event;
    queue->count++;
}

// 0 when nothing is waiting
static inline int wsEventQueuePop(struct wsEventQueue *queue, struct mach_event *event) {
    if (queue->count == 0)
        return 0;
    *event = queue->events[queue->head];
    queue->head = (queue->head + 1) % queue->capacity;
    queue->count--;
    // a backlog worked off gives its memory back
    if (queue->count == 0 && queue->capacity > WS_QUEUE_START) {
        free(queue->events);
        queue->events = NULL;
        queue->head = queue->capacity = 0;
        queue->full = 0;
    }
    return 1;
}

#endif /* WINDOWSERVER_EVENT_QUEUE_H */
