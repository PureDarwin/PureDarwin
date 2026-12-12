/*
 * message.h - the window-server message ABI AppKit is written against.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

/* Do not reorder these fields without checking those initialisers. */

#ifndef WINDOWSERVER_MESSAGE_H
#define WINDOWSERVER_MESSAGE_H

#include <stdint.h>
#include <stdio.h>
#include <mach/mach.h>
#include <mach/message.h>

#define WINDOWSERVER_SVC_NAME "org.puredarwin.WindowServer"

enum {
    kWSWindowCreate = 1,
    kWSWindowDestroy = 2,
    kWSWindowModifyState = 3,
    kWSWindowSetFrame = 4,
    kWSWindowSetTitle = 5,
    kWSWindowOrder = 6,
    kWSWindowFlush = 7,
    kWSWindowMove = 8,
    kWSWindowResize = 9,
    // wsRPCSimple: window, on, inset from the edges, corner radius
    kWSWindowSetBlur = 10,
    // wsRPCSimple: window, 1 to let pointer events pass through to what is below
    kWSWindowSetIgnoresMouse = 11,
    // wsRPCWindow: window, confinement rect in window coordinates, zero size to clear
    kWSWindowSetConfinement = 12,
    kWSWindowSetAlpha = 13,
    kCGGetLastMouseDelta = 100,
    kCGGetMouseLocation = 101,
    /* windowID 0 asks for the active application window. */
    kWSGetWindowInfo = 102,
    // wsRPCSimple: 0 locks the pointer for mouse-look, 1 releases it
    kCGAssociateMouseAndMouseCursorPosition = 103,
    // wsRPCSimple: x, y in screen coordinates from the top left
    kCGWarpMouseCursorPosition = 104,
    // wsRPCSimple reply: the area windows may cover as Cocoa x, y, width, height, all 0 when unknown
    kWSGetUsableArea = 105,
};

enum {
    kWSResizeTop = 1,
    kWSResizeBottom = 2,
    kWSResizeLeft = 4,
    kWSResizeTopLeft = 5,
    kWSResizeBottomLeft = 6,
    kWSResizeRight = 8,
    kWSResizeTopRight = 9,
    kWSResizeBottomRight = 10,
};

enum {
    NORMAL = 0,
    MINIMIZED = 1,
    MAXIMIZED = 2,
    HIDDEN = 3,
    CLOSED = 4,
    FULLSCREEN = 5,
};

enum {
    MSG_ID_INLINE = 1000,
    MSG_ID_PORT = 1001,
};

enum {
    CODE_WINDOW_STATE = 1,
    CODE_EVENT = 2,
    CODE_INPUT_EVENT = 3,
    CODE_ACTIVATION_STATE = 4,
    CODE_APP_LAUNCHED = 5,
    CODE_APP_EXITED = 6,
    CODE_APP_HIDE = 7,
    CODE_APP_BECAME_ACTIVE = 8,
    CODE_APP_BECAME_INACTIVE = 9,
    CODE_MENU_FOR_APP = 10,
    CODE_ADD_STATUS_ITEM = 11,
    CODE_STATUS_ITEM_ADDED = 12,
    CODE_ITEM_CLICKED = 13,
    CODE_ADD_RECENT_ITEM = 14,
};

enum {
    CODE_X = 90,
    CODE_XX = 91,
    CODE_XXX = 92,
    CODE_XXXX = 93,
};

#define WS_TITLE_MAX 256
#define WS_BUNDLEID_MAX 256
#define WS_INLINE_MAX 16384

struct wsRPCBase {
    uint32_t code;
    uint32_t len;
};

struct wsRPCWindow {
    struct wsRPCBase base;
    int windowID;
    double x;
    double y;
    double w;
    double h;
    unsigned int style;
    int state;
    char title[WS_TITLE_MAX];
    int level;
    // kWSWindowFlush only: the changed area in buffer pixels, top-left origin, when damageValid is set
    int damageValid;
    int damageX, damageY, damageW, damageH;
};

struct wsRPCSimple {
    struct wsRPCBase base;
    int val1;
    int val2;
    int val3;
    int val4;
};

struct wsRPCWindowAlpha {
    struct wsRPCBase base;
    int windowID;
    uint32_t multiplier;
};

/* Not NSEventType values: the compositor reporting which surface holds
 * keyboard focus, so AppKit can follow it with the key window. Chosen above
 * every NSEventType so they cannot collide with a real event code. */
#define WS_EVENT_FOCUS_GAINED 1000
#define WS_EVENT_FOCUS_LOST   1001
// the compositor asks for a toplevel size (dx, dy) or for the window to close
#define WS_EVENT_CONFIGURE    1002
#define WS_EVENT_CLOSE        1003
// the compositor moved the window, x and y are its top left in screen coordinates
#define WS_EVENT_MOVED        1004
// a drag from another client over a window, x and y are window-local like pointer events
#define WS_EVENT_DRAG_ENTER   1005
#define WS_EVENT_DRAG_MOTION  1006
#define WS_EVENT_DRAG_LEAVE   1007
#define WS_EVENT_DRAG_DROP    1008
// the usable screen area changed, a panel such as the dock came, went or resized
#define WS_EVENT_USABLE_AREA  1009
// the compositor closed a menu's popup, a click outside the application or its grab ending
#define WS_EVENT_POPUP_DONE   1010
// the compositor's fullscreen state for a toplevel changed, dx is 1 on and 0 off
#define WS_EVENT_FULLSCREEN   1011

struct mach_event {
    int windowID;
    int code;
    double x;
    double y;
    double dx;
    double dy;
    unsigned int mods;
    unsigned short keycode;
    int repeat;
    char chars[8];
    char charsIg[8];
};

struct mach_activation_data {
    int active;
    int windowID;
};

typedef struct {
    mach_msg_header_t header;
    mach_msg_size_t msgh_descriptor_count;
    mach_msg_port_descriptor_t descriptor;
    int code;
    int len;
    int pid;
    char bundleID[WS_BUNDLEID_MAX];
    char data[WS_INLINE_MAX];
} PortMessage;

typedef PortMessage ReceiveMessage;
typedef PortMessage Message;


/*
 * shm_open names are capped at PSHMNAMLEN (31) on Darwin, which a reverse-DNS
 * bundle identifier exceeds on its own, so the identifier is folded into an
 * FNV-1a hash rather than embedded.
 */
static inline void wsWindowShmPath(const char *bundleID, unsigned pid,
                                   unsigned windowID, char *out,
                                   size_t outSize) {
    uint32_t hash = 2166136261u;

    for (const char *c = bundleID; c != NULL && *c != '\0'; c++) {
        hash = (hash ^ (unsigned char)*c) * 16777619u;
    }
    snprintf(out, outSize, "/pd.%08x.%u.%u", hash, pid, windowID);
}

#endif /* WINDOWSERVER_MESSAGE_H */
