/*
 * rpc.h - entry point AppKit calls to reach the window server.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#ifndef WINDOWSERVER_RPC_H
#define WINDOWSERVER_RPC_H

#include <WindowServer/message.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * reply/replyLen may be NULL for a message that expects nothing back.
 */
kern_return_t _windowServerRPC(void *data, size_t len, void *reply, int *replyLen);

/* Establishes the compositor connection and discovers display geometry before
 * AppKit constructs NSDisplay. */
int _windowServerConnect(void);

/*
 * Returns 1 when msg was filled, 0 if the connection is gone.
 */
int _windowServerReceiveMessage(PortMessage *msg);

#if defined(__EMSCRIPTEN__)
// a page: the window's pixels are memory the window server owns, AppKit draws into them in place
void *_windowServerWindowBuffer(int windowID, size_t *sizeOut);
// called after each input event is queued, AppKit drains the queue from there instead of a receive thread
void _windowServerWebSetPump(void (*pump)(void));
#endif

// metal: the process's wl_display, and a desynchronised child surface of a window at (x, y) from its top left
// (wl_surface, with its wl_subsurface in *subsurfaceOut) for CAMetalLayer to present into with Vulkan. NULL without a wl_subcompositor or window.
void *_windowServerWaylandDisplay(void);
void *_windowServerCreateSubsurface(int windowID, int x, int y, void **subsurfaceOut);
// the same on an X11 host: the process's xcb_connection_t, and a child X window of the window at (x, y) of the given
// size for CAMetalLayer to present into with a Vulkan xcb surface. 0 and NULL without an X display. The child's
// XID is also what the move and destroy calls take as the subsurface
void *_windowServerX11Connection(void);
unsigned long _windowServerX11CreateChild(int windowID, int x, int y, int width, int height);
void _windowServerX11ResizeChild(unsigned long child, int width, int height);
// the same in two steps: a child surface on its own, then made a subsurface of a window (NULL while the window
// has no surface yet)
void *_windowServerCreateSurface(void);
void *_windowServerAttachSubsurface(int windowID, void *surface, int x, int y);
// across processes (CAContext / CALayerHost): a handle for a surface, and another process's surface by its handle as a
// subsurface of a window. 0 or NULL where the compositor cannot
uint32_t _windowServerExportSurface(void *surface);
void *_windowServerImportSubsurface(int windowID, uint32_t handle, int x, int y);
void _windowServerMoveSubsurface(int windowID, void *subsurface, int x, int y);
void _windowServerDestroySubsurface(void *surface, void *subsurface);

// a release-tracked SHM presenter for a child surface. Pixels are premultiplied BGRA8,
// the presenter owns three buffers and never overwrites a busy one.
void *_windowServerCreateFramePresenter(void *surface);
void *_windowServerAcquireFrame(void *presenter, int width, int height, int *pitch);
int _windowServerCommitFrame(void *presenter, void *pixels, int width, int height);
void _windowServerCancelFrame(void *presenter, void *pixels);
int _windowServerPresentFrame(void *presenter, const void *pixels, int width, int height, int pitch);
// the same for a GPU buffer: a dma-buf shown on the presenter's surface without a copy, bufferID names it so one import serves every frame, the
// idle call says whether the compositor released it. 1 presented, 0 when this display cannot and the caller presents memory
int _windowServerPresentFrameDMABuf(void *presenter, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier, uint64_t bufferID);
int _windowServerFrameDMABufIdle(void *presenter, uint64_t bufferID);
void _windowServerDestroyFramePresenter(void *presenter);


// the window's pixels as a GPU buffer (a dma-buf of the given size, stride and DRM format) shown without a copy through this
// process, bufferID names the buffer so one import serves every frame, the damage is in buffer pixels. 1 when presented,
// 0 when the display, the window or the buffer cannot, and the caller then draws into the window's shared memory instead
int _windowServerPresentDMABuf(int windowID, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier,
                               uint64_t bufferID, int damageX, int damageY, int damageW, int damageH);

// whether the compositor is done with a buffer given to _windowServerPresentDMABuf, so the next frame can be drawn in it.
// Buffers not presented yet are idle
int _windowServerDMABufIdle(int windowID, uint64_t bufferID);

// the pointer over this process's windows: an NSCursor name (arrowCursor, IBeamCursor, ...) or an
// xcursor name, an ARGB8888 image with its hot spot, or hidden
void _windowServerSetCursorNamed(const char *name);
void _windowServerSetCursorImage(const void *argb, int width, int height, int hotX, int hotY);
void _windowServerSetCursorHidden(int hidden);

// the clipboard through wl_data_device: the handler writes the bytes of one MIME type to fd and closes it,
// it runs on the event thread. The generation changes whenever the selection does.
typedef void (*WSSelectionSendHandler)(const char *mimeType, int fd);
int _windowServerSetSelection(const char *const *mimeTypes, int count, WSSelectionSendHandler handler);
int _windowServerSelectionIsOurs(void);
unsigned _windowServerSelectionGeneration(void);
int _windowServerCopySelectionMimeTypes(char ***mimeTypesOut);
void *_windowServerReadSelection(const char *mimeType, size_t *lengthOut);

// drag and drop between clients. The source side starts a drag on the window holding the pointer
// button and polls its state, the bytes of each MIME type go out through the handler on the event thread.
enum { WS_DRAG_NONE, WS_DRAG_ACTIVE, WS_DRAG_DROPPED, WS_DRAG_FINISHED, WS_DRAG_CANCELLED };
int _windowServerDragStart(int windowID, const char *const *mimeTypes, int count, uint32_t actions,
                           const void *argb, int width, int height, int hotX, int hotY,
                           WSSelectionSendHandler handler);
int _windowServerDragState(uint32_t *actionOut);
void _windowServerDragEnd(void);
// the destination side follows WS_EVENT_DRAG_* events and answers through these
int _windowServerCopyDragMimeTypes(char ***mimeTypesOut, uint32_t *sourceActionsOut);
void _windowServerDragAccept(const char *mimeType, uint32_t actions, uint32_t preferred);
uint32_t _windowServerDragAction(void);
void *_windowServerReadDrag(const char *mimeType, size_t *lengthOut);
void _windowServerDragFinish(void);

// when this process last saw a key, button, wheel or pointer motion, in nanoseconds of mach_absolute_time, 0 for never
uint64_t _windowServerLastInputTime(void);

// asks the window manager to raise and focus the window, 0 when the compositor has no way to
int _windowServerActivateWindow(int windowID);

#ifdef __cplusplus
}
#endif

#endif /* WINDOWSERVER_RPC_H */
