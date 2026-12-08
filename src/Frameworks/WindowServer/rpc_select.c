/*
 * rpc_select.c - picks the window-server backend a process runs on.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <WindowServer/rpc.h>
#include <CoreGraphics/CGDirectDisplay_puredarwin.h>
#include <stdlib.h>
#include <string.h>

/* PD_WINDOWSERVER=x11 or wayland decides. Without it a Wayland display wins, then an X display,
 * and a process with neither keeps the Wayland behaviour. */
static int useX11(void) {
    static int choice = -1;

    if (choice < 0) {
        const char *forced = getenv("PD_WINDOWSERVER");

        if (forced != NULL && forced[0] != '\0')
            choice = strcmp(forced, "x11") == 0;
        else
            choice = getenv("WAYLAND_DISPLAY") == NULL && getenv("DISPLAY") != NULL;
    }
    return choice;
}

// the Wayland backend registers its display discoverer through here, the X11 one registers itself
void wsWaylandSetDiscoverer(void (*discover)(void)) {
    if (!useX11())
        CGDirectDisplaySetDiscoverer(discover);
}

int wsX11Selected(void) {
    return useX11();
}

uint64_t wsWayland_windowServerLastInputTime(void);
uint64_t wsX11_windowServerLastInputTime(void);
uint64_t _windowServerLastInputTime(void) {
    return useX11() ? wsX11_windowServerLastInputTime() : wsWayland_windowServerLastInputTime();
}

void wsWayland_windowServerSetCursorNamed(const char *name);
void wsX11_windowServerSetCursorNamed(const char *name);
void _windowServerSetCursorNamed(const char *name) {
    if (useX11())
        wsX11_windowServerSetCursorNamed(name);
    else
        wsWayland_windowServerSetCursorNamed(name);
}

void wsWayland_windowServerSetCursorImage(const void *argb, int width, int height, int hotX, int hotY);
void wsX11_windowServerSetCursorImage(const void *argb, int width, int height, int hotX, int hotY);
void _windowServerSetCursorImage(const void *argb, int width, int height, int hotX, int hotY) {
    if (useX11())
        wsX11_windowServerSetCursorImage(argb, width, height, hotX, hotY);
    else
        wsWayland_windowServerSetCursorImage(argb, width, height, hotX, hotY);
}

void wsWayland_windowServerSetCursorHidden(int hidden);
void wsX11_windowServerSetCursorHidden(int hidden);
void _windowServerSetCursorHidden(int hidden) {
    if (useX11())
        wsX11_windowServerSetCursorHidden(hidden);
    else
        wsWayland_windowServerSetCursorHidden(hidden);
}

int wsWayland_windowServerConnect(void);
int wsX11_windowServerConnect(void);
int _windowServerConnect(void) {
    return useX11() ? wsX11_windowServerConnect() : wsWayland_windowServerConnect();
}

int wsWayland_windowServerReceiveMessage(PortMessage *msg);
int wsX11_windowServerReceiveMessage(PortMessage *msg);
int _windowServerReceiveMessage(PortMessage *msg) {
    return useX11() ? wsX11_windowServerReceiveMessage(msg) : wsWayland_windowServerReceiveMessage(msg);
}

kern_return_t wsWayland_windowServerRPC(void *data, size_t len, void *reply, int *replyLen);
kern_return_t wsX11_windowServerRPC(void *data, size_t len, void *reply, int *replyLen);
kern_return_t _windowServerRPC(void *data, size_t len, void *reply, int *replyLen) {
    return useX11() ? wsX11_windowServerRPC(data, len, reply, replyLen) : wsWayland_windowServerRPC(data, len, reply, replyLen);
}

int wsWayland_windowServerActivateWindow(int windowID);
int wsX11_windowServerActivateWindow(int windowID);
int _windowServerActivateWindow(int windowID) {
    return useX11() ? wsX11_windowServerActivateWindow(windowID) : wsWayland_windowServerActivateWindow(windowID);
}

void * wsWayland_windowServerWaylandDisplay(void);
void * wsX11_windowServerWaylandDisplay(void);
void *_windowServerWaylandDisplay(void) {
    return useX11() ? wsX11_windowServerWaylandDisplay() : wsWayland_windowServerWaylandDisplay();
}

void * wsWayland_windowServerX11Connection(void);
void * wsX11_windowServerX11Connection(void);
void *_windowServerX11Connection(void) {
    return useX11() ? wsX11_windowServerX11Connection() : wsWayland_windowServerX11Connection();
}

unsigned long wsWayland_windowServerX11CreateChild(int windowID, int x, int y, int width, int height);
unsigned long wsX11_windowServerX11CreateChild(int windowID, int x, int y, int width, int height);
unsigned long _windowServerX11CreateChild(int windowID, int x, int y, int width, int height) {
    return useX11() ? wsX11_windowServerX11CreateChild(windowID, x, y, width, height) : wsWayland_windowServerX11CreateChild(windowID, x, y, width, height);
}

void wsWayland_windowServerX11ResizeChild(unsigned long child, int width, int height);
void wsX11_windowServerX11ResizeChild(unsigned long child, int width, int height);
void _windowServerX11ResizeChild(unsigned long child, int width, int height) {
    if (useX11())
        wsX11_windowServerX11ResizeChild(child, width, height);
    else
        wsWayland_windowServerX11ResizeChild(child, width, height);
}

void * wsWayland_windowServerCreateSurface(void);
void * wsX11_windowServerCreateSurface(void);
void *_windowServerCreateSurface(void) {
    return useX11() ? wsX11_windowServerCreateSurface() : wsWayland_windowServerCreateSurface();
}

void * wsWayland_windowServerAttachSubsurface(int windowID, void *surface, int x, int y);
void * wsX11_windowServerAttachSubsurface(int windowID, void *surface, int x, int y);
void *_windowServerAttachSubsurface(int windowID, void *surface, int x, int y) {
    return useX11() ? wsX11_windowServerAttachSubsurface(windowID, surface, x, y) : wsWayland_windowServerAttachSubsurface(windowID, surface, x, y);
}

uint32_t wsWayland_windowServerExportSurface(void *surface);
uint32_t wsX11_windowServerExportSurface(void *surface);
uint32_t _windowServerExportSurface(void *surface) {
    return useX11() ? wsX11_windowServerExportSurface(surface) : wsWayland_windowServerExportSurface(surface);
}

void * wsWayland_windowServerImportSubsurface(int windowID, uint32_t handle, int x, int y);
void * wsX11_windowServerImportSubsurface(int windowID, uint32_t handle, int x, int y);
void *_windowServerImportSubsurface(int windowID, uint32_t handle, int x, int y) {
    return useX11() ? wsX11_windowServerImportSubsurface(windowID, handle, x, y) : wsWayland_windowServerImportSubsurface(windowID, handle, x, y);
}

void * wsWayland_windowServerCreateSubsurface(int windowID, int x, int y, void **subsurfaceOut);
void * wsX11_windowServerCreateSubsurface(int windowID, int x, int y, void **subsurfaceOut);
void *_windowServerCreateSubsurface(int windowID, int x, int y, void **subsurfaceOut) {
    return useX11() ? wsX11_windowServerCreateSubsurface(windowID, x, y, subsurfaceOut) : wsWayland_windowServerCreateSubsurface(windowID, x, y, subsurfaceOut);
}

void wsWayland_windowServerMoveSubsurface(int windowID, void *subsurface, int x, int y);
void wsX11_windowServerMoveSubsurface(int windowID, void *subsurface, int x, int y);
void _windowServerMoveSubsurface(int windowID, void *subsurface, int x, int y) {
    if (useX11())
        wsX11_windowServerMoveSubsurface(windowID, subsurface, x, y);
    else
        wsWayland_windowServerMoveSubsurface(windowID, subsurface, x, y);
}

void wsWayland_windowServerDestroySubsurface(void *surface, void *subsurface);
void wsX11_windowServerDestroySubsurface(void *surface, void *subsurface);
void _windowServerDestroySubsurface(void *surface, void *subsurface) {
    if (useX11())
        wsX11_windowServerDestroySubsurface(surface, subsurface);
    else
        wsWayland_windowServerDestroySubsurface(surface, subsurface);
}

void * wsWayland_windowServerCreateFramePresenter(void *surface);
void * wsX11_windowServerCreateFramePresenter(void *surface);
void *_windowServerCreateFramePresenter(void *surface) {
    return useX11() ? wsX11_windowServerCreateFramePresenter(surface) : wsWayland_windowServerCreateFramePresenter(surface);
}

void * wsWayland_windowServerAcquireFrame(void *presenter, int width, int height, int *pitch);
void * wsX11_windowServerAcquireFrame(void *presenter, int width, int height, int *pitch);
void *_windowServerAcquireFrame(void *presenter, int width, int height, int *pitch) {
    return useX11() ? wsX11_windowServerAcquireFrame(presenter, width, height, pitch) : wsWayland_windowServerAcquireFrame(presenter, width, height, pitch);
}

int wsWayland_windowServerCommitFrame(void *presenter, void *pixels, int width, int height);
int wsX11_windowServerCommitFrame(void *presenter, void *pixels, int width, int height);
int _windowServerCommitFrame(void *presenter, void *pixels, int width, int height) {
    return useX11() ? wsX11_windowServerCommitFrame(presenter, pixels, width, height) : wsWayland_windowServerCommitFrame(presenter, pixels, width, height);
}

void wsWayland_windowServerCancelFrame(void *presenter, void *pixels);
void wsX11_windowServerCancelFrame(void *presenter, void *pixels);
void _windowServerCancelFrame(void *presenter, void *pixels) {
    if (useX11())
        wsX11_windowServerCancelFrame(presenter, pixels);
    else
        wsWayland_windowServerCancelFrame(presenter, pixels);
}

int wsWayland_windowServerPresentFrameDMABuf(void *presenter, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier, uint64_t bufferID);
int wsX11_windowServerPresentFrameDMABuf(void *presenter, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier, uint64_t bufferID);
int _windowServerPresentFrameDMABuf(void *presenter, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier, uint64_t bufferID) {
    return useX11() ? wsX11_windowServerPresentFrameDMABuf(presenter, fd, width, height, stride, fourcc, modifier, bufferID)
                    : wsWayland_windowServerPresentFrameDMABuf(presenter, fd, width, height, stride, fourcc, modifier, bufferID);
}
int wsWayland_windowServerFrameDMABufIdle(void *presenter, uint64_t bufferID);
int wsX11_windowServerFrameDMABufIdle(void *presenter, uint64_t bufferID);
int _windowServerFrameDMABufIdle(void *presenter, uint64_t bufferID) {
    return useX11() ? wsX11_windowServerFrameDMABufIdle(presenter, bufferID) : wsWayland_windowServerFrameDMABufIdle(presenter, bufferID);
}

int wsWayland_windowServerDMABufIdle(int windowID, uint64_t bufferID);
int wsX11_windowServerDMABufIdle(int windowID, uint64_t bufferID);
int _windowServerDMABufIdle(int windowID, uint64_t bufferID) {
    return useX11() ? wsX11_windowServerDMABufIdle(windowID, bufferID) : wsWayland_windowServerDMABufIdle(windowID, bufferID);
}

int wsWayland_windowServerPresentDMABuf(int windowID, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier, uint64_t bufferID, int dx, int dy, int dw, int dh);
int wsX11_windowServerPresentDMABuf(int windowID, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier, uint64_t bufferID, int dx, int dy, int dw, int dh);
int _windowServerPresentDMABuf(int windowID, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier, uint64_t bufferID, int dx, int dy, int dw, int dh) {
    return useX11() ? wsX11_windowServerPresentDMABuf(windowID, fd, width, height, stride, fourcc, modifier, bufferID, dx, dy, dw, dh)
                    : wsWayland_windowServerPresentDMABuf(windowID, fd, width, height, stride, fourcc, modifier, bufferID, dx, dy, dw, dh);
}

int wsWayland_windowServerPresentFrame(void *presenter, const void *pixels, int width, int height, int pitch);
int wsX11_windowServerPresentFrame(void *presenter, const void *pixels, int width, int height, int pitch);
int _windowServerPresentFrame(void *presenter, const void *pixels, int width, int height, int pitch) {
    return useX11() ? wsX11_windowServerPresentFrame(presenter, pixels, width, height, pitch) : wsWayland_windowServerPresentFrame(presenter, pixels, width, height, pitch);
}

void wsWayland_windowServerDestroyFramePresenter(void *presenter);
void wsX11_windowServerDestroyFramePresenter(void *presenter);
void _windowServerDestroyFramePresenter(void *presenter) {
    if (useX11())
        wsX11_windowServerDestroyFramePresenter(presenter);
    else
        wsWayland_windowServerDestroyFramePresenter(presenter);
}

int wsWayland_windowServerSetSelection(const char *const *mimeTypes, int count, WSSelectionSendHandler handler);
int wsX11_windowServerSetSelection(const char *const *mimeTypes, int count, WSSelectionSendHandler handler);
int _windowServerSetSelection(const char *const *mimeTypes, int count, WSSelectionSendHandler handler) {
    return useX11() ? wsX11_windowServerSetSelection(mimeTypes, count, handler) : wsWayland_windowServerSetSelection(mimeTypes, count, handler);
}

int wsWayland_windowServerSelectionIsOurs(void);
int wsX11_windowServerSelectionIsOurs(void);
int _windowServerSelectionIsOurs(void) {
    return useX11() ? wsX11_windowServerSelectionIsOurs() : wsWayland_windowServerSelectionIsOurs();
}

unsigned wsWayland_windowServerSelectionGeneration(void);
unsigned wsX11_windowServerSelectionGeneration(void);
unsigned _windowServerSelectionGeneration(void) {
    return useX11() ? wsX11_windowServerSelectionGeneration() : wsWayland_windowServerSelectionGeneration();
}

int wsWayland_windowServerCopySelectionMimeTypes(char ***mimeTypesOut);
int wsX11_windowServerCopySelectionMimeTypes(char ***mimeTypesOut);
int _windowServerCopySelectionMimeTypes(char ***mimeTypesOut) {
    return useX11() ? wsX11_windowServerCopySelectionMimeTypes(mimeTypesOut) : wsWayland_windowServerCopySelectionMimeTypes(mimeTypesOut);
}

void * wsWayland_windowServerReadSelection(const char *mimeType, size_t *lengthOut);
void * wsX11_windowServerReadSelection(const char *mimeType, size_t *lengthOut);
void *_windowServerReadSelection(const char *mimeType, size_t *lengthOut) {
    return useX11() ? wsX11_windowServerReadSelection(mimeType, lengthOut) : wsWayland_windowServerReadSelection(mimeType, lengthOut);
}

int wsWayland_windowServerDragStart(int windowID, const char *const *mimeTypes, int count, uint32_t actions, const void *argb, int width, int height, int hotX, int hotY, WSSelectionSendHandler handler);
int wsX11_windowServerDragStart(int windowID, const char *const *mimeTypes, int count, uint32_t actions, const void *argb, int width, int height, int hotX, int hotY, WSSelectionSendHandler handler);
int _windowServerDragStart(int windowID, const char *const *mimeTypes, int count, uint32_t actions, const void *argb, int width, int height, int hotX, int hotY, WSSelectionSendHandler handler) {
    return useX11() ? wsX11_windowServerDragStart(windowID, mimeTypes, count, actions, argb, width, height, hotX, hotY, handler) : wsWayland_windowServerDragStart(windowID, mimeTypes, count, actions, argb, width, height, hotX, hotY, handler);
}

int wsWayland_windowServerDragState(uint32_t *actionOut);
int wsX11_windowServerDragState(uint32_t *actionOut);
int _windowServerDragState(uint32_t *actionOut) {
    return useX11() ? wsX11_windowServerDragState(actionOut) : wsWayland_windowServerDragState(actionOut);
}

void wsWayland_windowServerDragEnd(void);
void wsX11_windowServerDragEnd(void);
void _windowServerDragEnd(void) {
    if (useX11())
        wsX11_windowServerDragEnd();
    else
        wsWayland_windowServerDragEnd();
}

int wsWayland_windowServerCopyDragMimeTypes(char ***mimeTypesOut, uint32_t *sourceActionsOut);
int wsX11_windowServerCopyDragMimeTypes(char ***mimeTypesOut, uint32_t *sourceActionsOut);
int _windowServerCopyDragMimeTypes(char ***mimeTypesOut, uint32_t *sourceActionsOut) {
    return useX11() ? wsX11_windowServerCopyDragMimeTypes(mimeTypesOut, sourceActionsOut) : wsWayland_windowServerCopyDragMimeTypes(mimeTypesOut, sourceActionsOut);
}

void wsWayland_windowServerDragAccept(const char *mimeType, uint32_t actions, uint32_t preferred);
void wsX11_windowServerDragAccept(const char *mimeType, uint32_t actions, uint32_t preferred);
void _windowServerDragAccept(const char *mimeType, uint32_t actions, uint32_t preferred) {
    if (useX11())
        wsX11_windowServerDragAccept(mimeType, actions, preferred);
    else
        wsWayland_windowServerDragAccept(mimeType, actions, preferred);
}

uint32_t wsWayland_windowServerDragAction(void);
uint32_t wsX11_windowServerDragAction(void);
uint32_t _windowServerDragAction(void) {
    return useX11() ? wsX11_windowServerDragAction() : wsWayland_windowServerDragAction();
}

void * wsWayland_windowServerReadDrag(const char *mimeType, size_t *lengthOut);
void * wsX11_windowServerReadDrag(const char *mimeType, size_t *lengthOut);
void *_windowServerReadDrag(const char *mimeType, size_t *lengthOut) {
    return useX11() ? wsX11_windowServerReadDrag(mimeType, lengthOut) : wsWayland_windowServerReadDrag(mimeType, lengthOut);
}

void wsWayland_windowServerDragFinish(void);
void wsX11_windowServerDragFinish(void);
void _windowServerDragFinish(void) {
    if (useX11())
        wsX11_windowServerDragFinish();
    else
        wsWayland_windowServerDragFinish();
}

