// xwm_private.h - what the X11 window manager and its clipboard share
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef SWC_XWM_PRIVATE_H
#define SWC_XWM_PRIVATE_H

#include <stdbool.h>
#include <xcb/xcb.h>

// from _NET_SUPPORTED to _NET_WM_WINDOW_TYPE_DND is what _NET_SUPPORTED announces
#define XWM_ATOMS(X)                                                                                                   \
	X(WL_SURFACE_SERIAL)                                                                                               \
	X(WM_CHANGE_STATE)                                                                                                 \
	X(WM_DELETE_WINDOW)                                                                                                \
	X(WM_PROTOCOLS)                                                                                                    \
	X(WM_S0)                                                                                                           \
	X(WM_STATE)                                                                                                        \
	X(WM_TAKE_FOCUS)                                                                                                   \
	X(_MOTIF_WM_HINTS)                                                                                                 \
	X(_NET_WM_CM_S0)                                                                                                   \
	X(UTF8_STRING)                                                                                                     \
	X(CLIPBOARD)                                                                                                       \
	X(CLIPBOARD_MANAGER)                                                                                               \
	X(TARGETS)                                                                                                         \
	X(TIMESTAMP)                                                                                                       \
	X(TEXT)                                                                                                            \
	X(INCR)                                                                                                            \
	X(DELETE)                                                                                                          \
	X(_PD_SELECTION)                                                                                                   \
	X(_XWAYLAND_RANDR_EMU_MONITOR_RECTS)                                                                               \
	X(_NET_SUPPORTED)                                                                                                  \
	X(_NET_SUPPORTING_WM_CHECK)                                                                                        \
	X(_NET_ACTIVE_WINDOW)                                                                                              \
	X(_NET_CLIENT_LIST)                                                                                                \
	X(_NET_CLIENT_LIST_STACKING)                                                                                       \
	X(_NET_CLOSE_WINDOW)                                                                                               \
	X(_NET_CURRENT_DESKTOP)                                                                                            \
	X(_NET_FRAME_EXTENTS)                                                                                              \
	X(_NET_NUMBER_OF_DESKTOPS)                                                                                         \
	X(_NET_REQUEST_FRAME_EXTENTS)                                                                                      \
	X(_NET_WM_ICON)                                                                                                    \
	X(_NET_WM_MOVERESIZE)                                                                                              \
	X(_NET_WM_NAME)                                                                                                    \
	X(_NET_WM_PID)                                                                                                     \
	X(_NET_WM_STATE)                                                                                                   \
	X(_NET_WM_STATE_FOCUSED)                                                                                           \
	X(_NET_WM_STATE_FULLSCREEN)                                                                                        \
	X(_NET_WM_STATE_HIDDEN)                                                                                            \
	X(_NET_WM_STATE_MAXIMIZED_HORZ)                                                                                    \
	X(_NET_WM_STATE_MAXIMIZED_VERT)                                                                                    \
	X(_NET_WM_STATE_MODAL)                                                                                             \
	X(_NET_WORKAREA)                                                                                                   \
	X(_NET_WM_WINDOW_TYPE)                                                                                             \
	X(_NET_WM_WINDOW_TYPE_NORMAL)                                                                                      \
	X(_NET_WM_WINDOW_TYPE_DIALOG)                                                                                      \
	X(_NET_WM_WINDOW_TYPE_UTILITY)                                                                                     \
	X(_NET_WM_WINDOW_TYPE_TOOLBAR)                                                                                     \
	X(_NET_WM_WINDOW_TYPE_SPLASH)                                                                                      \
	X(_NET_WM_WINDOW_TYPE_DESKTOP)                                                                                     \
	X(_NET_WM_WINDOW_TYPE_DOCK)                                                                                        \
	X(_NET_WM_WINDOW_TYPE_MENU)                                                                                        \
	X(_NET_WM_WINDOW_TYPE_DROPDOWN_MENU)                                                                               \
	X(_NET_WM_WINDOW_TYPE_POPUP_MENU)                                                                                  \
	X(_NET_WM_WINDOW_TYPE_COMBO)                                                                                       \
	X(_NET_WM_WINDOW_TYPE_TOOLTIP)                                                                                     \
	X(_NET_WM_WINDOW_TYPE_NOTIFICATION)                                                                                \
	X(_NET_WM_WINDOW_TYPE_DND)

enum atom {
#define X(name) ATOM_##name,
	XWM_ATOMS(X)
#undef X
	ATOM_COUNT,
	ATOM_FIRST_SUPPORTED = ATOM__NET_SUPPORTED,
	ATOM_LAST_SUPPORTED = ATOM_COUNT - 1,
};

struct xwm {
	xcb_connection_t *connection;
	xcb_screen_t *screen;
	const xcb_query_extension_reply_t *composite, *xfixes;
	xcb_atom_t atoms[ATOM_COUNT];
	xcb_window_t selection_window;
};

extern struct xwm xwm;

// reply is NULL when the request failed
typedef void (*xwm_reply_handler)(void *data, void *reply);

void
xwm_expect(unsigned sequence, xwm_reply_handler handler, void *data);
void
xwm_forget(void *data);
// sends what was asked of the server at the end of this round of the event loop
void
xwm_flush(void);
// the events the window manager itself wants from a window
uint32_t
xwm_event_mask(xcb_window_t id);

void
xwm_selection_initialize(void);
void
xwm_selection_finalize(void);
void
xwm_selection_event(xcb_generic_event_t *event);
// true for a property the clipboard waits for
bool
xwm_selection_property(xcb_property_notify_event_t *event);

#endif
