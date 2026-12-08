/*
 * rpc_x11.c - the window-server RPCs, served over X11 with libxcb.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <WindowServer/rpc.h>
#include <CoreGraphics/CGDirectDisplay_puredarwin.h>
#include <CoreGraphics/CGWindowLevel.h>
#include <CoreFoundation/CFBundle.h>
#include <xcb/xcb.h>
#include <xcb/xkb.h>
#include <xcb/xfixes.h>
#include <xcb/render.h>
#include <xcb/shm.h>
#include <xcb/shape.h>
#include <xcb/dri3.h>
#include <xcb/present.h>
#include <xcb/randr.h>
#include <xcb/xinerama.h>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-x11.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <errno.h>
#include <dlfcn.h>
#include <stdbool.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <pthread.h>
#include <poll.h>
#include <time.h>
#include <stdatomic.h>
#include <mach/mach_time.h>

extern int wsX11Selected(void);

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

// window levels are the values CGWindowLevelForKey returns
enum {
    kWSDesktopIconLevel = INT32_MIN + 45,
    kWSNormalLevel = 0,
    kWSFloatingLevel = 3,
    kWSModalPanelLevel = 8,
    kWSDockLevel = 20,
    kWSMainMenuLevel = 24,
    kWSPopUpMenuLevel = 101,
    kWSScreenSaverLevel = 1000,
};

// the NSEvent modifier bits
#define NS_SHIFT_MASK (1u << 17)
#define NS_CONTROL_MASK (1u << 18)
#define NS_ALTERNATE_MASK (1u << 19)
#define NS_COMMAND_MASK (1u << 20)
#define NS_NUMERIC_PAD_KEY_MASK (1u << 21)
#define NS_FUNCTION_KEY_MASK (1u << 23)

// libnotify ships in libSystem without its header in this SDK
extern uint32_t notify_register_check(const char *name, int *out_token);
extern uint32_t notify_set_state(int token, uint64_t state);

#define kLastInputNotifyName "org.puredarwin.hid.lastinput"

#define WS_DMA_SLOTS 4

struct wsWindow {
    int windowID;
    xcb_window_t xwin;
    int overrideRedirect;
    // AppKit frame, origin at the bottom left of the screen
    double x, y, w, h;
    unsigned style;
    uint32_t opacity;
    int level;
    int state;
    int mapped;
    int shown;
    // the backing store as the server sees it, 0 when it only gets put_image
    xcb_shm_seg_t shmSeg;
    // a 32-bit visual with a compositing manager, else 24-bit
    int argb;
    xcb_gcontext_t gc;
    int depth;
    // what was under a translucent popup when it appeared, BGRX, for windows with no compositor to blend them
    uint32_t *backdrop;
    // the background blur asked for, drawn into the backdrop since nothing else blurs
    int blurOn, blurRadius;
    char title[WS_TITLE_MAX];
    // the backing store AppKit maps by path and draws into
    void *pixels;
    size_t pixelsSize;
    int pixelsW, pixelsH;
    // the clear pixels cut from each corner row, for the shape set without a compositor
    uint8_t cornerCut[2 * 2 * 16];
    int shaped;
    int shmFd;
    // a GPU buffer the window shows, as a pixmap of the server and the buffer it was made from
    // a few buffers take turns, one the server still reads is busy until its idle notify arrives
    struct {
        uint64_t id;
        xcb_pixmap_t pixmap;
        int busy;
        // the pixmap went to the window whole once, damage can limit the later ones
        int whole;
        unsigned long used;
    } dma[WS_DMA_SLOTS];
    int dmaSelected;
    uint32_t presentSerial;
    // the size of the last configure, until the app has resized to it
    int configureW, configureH;
    // metal children asked for before the X window exists, made when it does
    struct { xcb_window_t id; int x, y, w, h; } pendingChild[4];
    int pendingChildren;
    struct wsWindow *next;
};

static struct {
    xcb_connection_t *conn;
    xcb_screen_t *screen;
    xcb_window_t root;
    xcb_gcontext_t gc;
    int depth;
    xcb_visualid_t argbVisual;
    int screenNumber;
    int connected;
    int failed;
    // 0 until the pointer has been over a window, the last button for _NET_WM_MOVERESIZE
    int lastButton, lastRootX, lastRootY;
    struct xkb_context *xkbContext;
    struct xkb_keymap *xkbKeymap;
    struct xkb_state *xkbState;
    int32_t xkbDevice;
    uint8_t xkbFirstEvent, xfixesFirstEvent, randrFirstEvent;
    int haveXfixes, haveRender, haveRandr, haveXinerama, haveShm, haveDmabuf, haveXfixesRegions;
    xcb_render_pictformat_t argbFormat;
    struct mach_event queue[256];
    unsigned queueHead, queueTail;
    pthread_mutex_t queueLock;
    pthread_cond_t queueReady;
    pthread_t thread;
    int running;
    int focusWindowID, pointerWindowID, activeAppWindowID, keyWindowID;
    struct wsWindow *windows;
    pthread_mutex_t lock;
    // AppKit's screen is one monitor, the primary one: its top left in root coordinates, its size, and the root's size
    int screenW, screenH, originX, originY, rootW, rootH;
    int usableX, usableY, usableW, usableH;
    int lastMouseX, lastMouseY;
    uint8_t keysDown[32];
} ws = { .lock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER, .queueLock = PTHREAD_MUTEX_INITIALIZER,
         .queueReady = PTHREAD_COND_INITIALIZER };

static pthread_mutex_t connectLock = PTHREAD_RECURSIVE_MUTEX_INITIALIZER;

static struct {
    xcb_atom_t wmProtocols, wmDeleteWindow, wmChangeState, netWmName, utf8String, netWmPid,
        netWmState, stateMaxVert, stateMaxHorz, stateFullscreen, stateAbove, typeAtom, typeNormal,
        typeDialog, typeUtility, typeDock, typeDesktop, typePopupMenu, netMoveResize, netActiveWindow,
        netWorkarea, clipboard, targets, motifHints, selProp, incr, atomAtom, stringAtom, wmClass, netWmOpacity;
} A;

static const char *const atomNames[] = {
    "WM_PROTOCOLS", "WM_DELETE_WINDOW", "WM_CHANGE_STATE", "_NET_WM_NAME", "UTF8_STRING", "_NET_WM_PID",
    "_NET_WM_STATE", "_NET_WM_STATE_MAXIMIZED_VERT", "_NET_WM_STATE_MAXIMIZED_HORZ", "_NET_WM_STATE_FULLSCREEN",
    "_NET_WM_STATE_ABOVE", "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_NORMAL", "_NET_WM_WINDOW_TYPE_DIALOG",
    "_NET_WM_WINDOW_TYPE_UTILITY", "_NET_WM_WINDOW_TYPE_DOCK", "_NET_WM_WINDOW_TYPE_DESKTOP",
    "_NET_WM_WINDOW_TYPE_POPUP_MENU", "_NET_WM_MOVERESIZE", "_NET_ACTIVE_WINDOW", "_NET_WORKAREA", "CLIPBOARD",
    "TARGETS", "_MOTIF_WM_HINTS", "PD_SELECTION", "INCR", "ATOM", "STRING", "WM_CLASS", "_NET_WM_WINDOW_OPACITY",
};

static void makePendingChildren(struct wsWindow *window);

static struct wsWindow *windowForID(int windowID) {
    for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
        if (w->windowID == windowID)
            return w;
    return NULL;
}

static struct wsWindow *windowForX(xcb_window_t xwin) {
    for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
        if (w->xwin == xwin)
            return w;
    return NULL;
}

static int trace(void) {
    static int on = -1;

    if (on < 0)
        on = getenv("PD_WS_TRACE") != NULL;
    return on;
}

// when this process last saw user input, published for idle time readers
static _Atomic uint64_t lastInputTime;
static int lastInputToken = -1;
static uint64_t lastInputPublished;

static void noteInput(void) {
    static mach_timebase_info_data_t timebase;
    uint64_t now;

    if (timebase.denom == 0)
        mach_timebase_info(&timebase);
    now = mach_absolute_time() * timebase.numer / timebase.denom;
    lastInputTime = now;
    if (now - lastInputPublished < 1000000000ULL)
        return;
    lastInputPublished = now;
    if (lastInputToken < 0 && notify_register_check(kLastInputNotifyName, &lastInputToken) != 0)
        return;
    notify_set_state(lastInputToken, now);
}

uint64_t _windowServerLastInputTime(void) {
    return lastInputTime;
}

static void queuePush(const struct mach_event *event) {
    pthread_mutex_lock(&ws.queueLock);

    unsigned next = (ws.queueTail + 1) % (unsigned)(sizeof(ws.queue) / sizeof(ws.queue[0]));
    if (next != ws.queueHead) {
        ws.queue[ws.queueTail] = *event;
        ws.queueTail = next;
    }
    pthread_cond_signal(&ws.queueReady);
    pthread_mutex_unlock(&ws.queueLock);
}


// ---- backing store ----

static void windowShmPath(int windowID, char *out, size_t outSize) {
    CFBundleRef bundle = CFBundleGetMainBundle();
    CFStringRef identifier = (bundle != NULL) ? CFBundleGetIdentifier(bundle) : NULL;
    char bundleID[192];

    if (identifier == NULL || !CFStringGetCString(identifier, bundleID, sizeof(bundleID), kCFStringEncodingUTF8))
        snprintf(bundleID, sizeof(bundleID), "unix.%u", (unsigned)getpid());
    wsWindowShmPath(bundleID, (unsigned)getpid(), (unsigned)windowID, out, outSize);
}

// the server maps the backing store itself, so a draw is a request naming the rectangle and no pixels cross the socket
static void windowShmAttach(struct wsWindow *window) {
    if (!ws.haveShm || window->shmFd < 0)
        return;
    int fd = dup(window->shmFd);

    if (fd < 0)
        return;
    xcb_shm_seg_t seg = xcb_generate_id(ws.conn);
    // the connection closes the descriptor once it has sent it
    xcb_generic_error_t *err = xcb_request_check(ws.conn, xcb_shm_attach_fd_checked(ws.conn, seg, fd, 1));

    if (err != NULL) {
        free(err);
        if (trace())
            fprintf(stderr, "WindowServer: x11 shm attach refused, windows use put_image\n");
        ws.haveShm = 0;
        return;
    }
    window->shmSeg = seg;
}

// sized to the frame, ARGB8888 as AppKit's surface writes it
static int windowCreateBuffer(struct wsWindow *window) {
    int width = (int)window->w, height = (int)window->h;
    size_t size = (size_t)width * 4 * (size_t)height;
    char path[256];

    if (width <= 0 || height <= 0)
        return 0;
    windowShmPath(window->windowID, path, sizeof(path));
    shm_unlink(path);
    window->shmFd = shm_open(path, O_CREAT | O_RDWR, 0600);
    if (window->shmFd < 0) {
        fprintf(stderr, "WindowServer: shm_open(%s) failed\n", path);
        return 0;
    }
    if (ftruncate(window->shmFd, (off_t)size) != 0) {
        close(window->shmFd);
        window->shmFd = -1;
        return 0;
    }
    window->pixels = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, window->shmFd, 0);
    if (window->pixels == MAP_FAILED) {
        window->pixels = NULL;
        close(window->shmFd);
        window->shmFd = -1;
        return 0;
    }
    window->pixelsSize = size;
    window->pixelsW = width;
    window->pixelsH = height;
    // a new size needs its corners measured again
    memset(window->cornerCut, 0xff, sizeof(window->cornerCut));
    windowShmAttach(window);
    return 1;
}

static void windowReleaseBuffer(struct wsWindow *window) {
    if (window->shmSeg != 0) {
        xcb_shm_detach(ws.conn, window->shmSeg);
        window->shmSeg = 0;
    }
    if (window->pixels != NULL) {
        munmap(window->pixels, window->pixelsSize);
        window->pixels = NULL;
        window->pixelsSize = 0;
    }
    if (window->shmFd >= 0) {
        close(window->shmFd);
        window->shmFd = -1;
    }
}

// the rectangle x0,y0-x1,y1 of the backing store to the window, in requests the server accepts
static void windowPutRect(struct wsWindow *window, int x0, int y0, int x1, int y1) {
    if (window->shmSeg != 0 && window->backdrop == NULL) {
        xcb_shm_put_image(ws.conn, window->xwin, window->gc, (uint16_t)window->pixelsW, (uint16_t)window->pixelsH,
                          (uint16_t)x0, (uint16_t)y0, (uint16_t)(x1 - x0), (uint16_t)(y1 - y0), (int16_t)x0, (int16_t)y0,
                          (uint8_t)window->depth, XCB_IMAGE_FORMAT_Z_PIXMAP, 0, window->shmSeg, 0);
        return;
    }
    size_t pitch = (size_t)window->pixelsW * 4;
    size_t maxBytes = (size_t)xcb_get_maximum_request_length(ws.conn) * 4;
    size_t rowBytes = (size_t)(x1 - x0) * 4;
    char *scratch = NULL;
    int copy = x0 != 0 || x1 != window->pixelsW || window->backdrop != NULL;

    if (maxBytes < 1024 || rowBytes == 0)
        return;
    maxBytes -= 64;
    int rows = (int)(maxBytes / rowBytes);

    if (rows < 1)
        return;
    if (copy)
        scratch = malloc(rowBytes * (size_t)(rows < y1 - y0 ? rows : y1 - y0));
    for (int y = y0; y < y1; y += rows) {
        int n = y1 - y < rows ? y1 - y : rows;
        const char *src = (const char *)window->pixels + (size_t)y * pitch + (size_t)x0 * 4;

        if (scratch != NULL) {
            for (int r = 0; r < n; r++) {
                const uint32_t *in = (const uint32_t *)(src + (size_t)r * pitch);
                uint32_t *out = (uint32_t *)(scratch + (size_t)r * rowBytes);

                if (window->backdrop == NULL) {
                    memcpy(out, in, rowBytes);
                    continue;
                }
                const uint32_t *bg = window->backdrop + (size_t)(y + r) * (size_t)window->pixelsW + (size_t)x0;

                // premultiplied source over what was behind the window
                for (int i = 0; i < x1 - x0; i++) {
                    uint32_t p = in[i], b = bg[i], inv = 255 - (p >> 24);
                    uint32_t rr = ((p >> 16) & 255) + ((((b >> 16) & 255) * inv + 127) / 255);
                    uint32_t gg = ((p >> 8) & 255) + ((((b >> 8) & 255) * inv + 127) / 255);
                    uint32_t bb = (p & 255) + (((b & 255) * inv + 127) / 255);

                    out[i] = 0xff000000u | (rr > 255 ? 255 : rr) << 16 | (gg > 255 ? 255 : gg) << 8 | (bb > 255 ? 255 : bb);
                }
            }
            src = scratch;
        }
        xcb_put_image(ws.conn, XCB_IMAGE_FORMAT_Z_PIXMAP, window->xwin, window->gc, (uint16_t)(x1 - x0), (uint16_t)n,
                      (int16_t)x0, (int16_t)y, 0, (uint8_t)window->depth, (uint32_t)(rowBytes * (size_t)n), (const uint8_t *)src);
    }
    free(scratch);
}

// without a compositor a 24-bit window shows its clear corners as black, so they are cut away with the shape extension
#define CORNER_ROWS 16
static void windowUpdateCornerShape(struct wsWindow *window) {
    int w = window->pixelsW, h = window->pixelsH, rows = h < 2 * CORNER_ROWS ? h / 2 : CORNER_ROWS;
    uint8_t cut[sizeof(window->cornerCut)];
    xcb_rectangle_t rects[2 * CORNER_ROWS + 1];
    int n = 0, any = 0;

    if (window->argb || window->backdrop != NULL || w < 2 * CORNER_ROWS || rows <= 0)
        return;
    memset(cut, 0, sizeof(cut));
    for (int band = 0; band < 2; band++) {
        for (int r = 0; r < rows; r++) {
            int y = band == 0 ? r : h - 1 - r;
            const uint32_t *row = (const uint32_t *)window->pixels + (size_t)y * (size_t)w;
            int l = 0, rr = 0;

            while (l < CORNER_ROWS && (row[l] >> 24) < 0x80)
                l++;
            while (rr < CORNER_ROWS && (row[w - 1 - rr] >> 24) < 0x80)
                rr++;
            cut[(band * CORNER_ROWS + r) * 2] = (uint8_t)l;
            cut[(band * CORNER_ROWS + r) * 2 + 1] = (uint8_t)rr;
            any |= l | rr;
            rects[n++] = (xcb_rectangle_t){ (int16_t)l, (int16_t)y, (uint16_t)(w - l - rr), 1 };
        }
    }
    if (memcmp(cut, window->cornerCut, sizeof(cut)) == 0 && (window->shaped || !any))
        return;
    memcpy(window->cornerCut, cut, sizeof(cut));
    rects[n++] = (xcb_rectangle_t){ 0, (int16_t)rows, (uint16_t)w, (uint16_t)(h - 2 * rows) };
    xcb_shape_rectangles(ws.conn, XCB_SHAPE_SO_SET, XCB_SHAPE_SK_BOUNDING, XCB_CLIP_ORDERING_UNSORTED, window->xwin, 0, 0, (uint32_t)n, rects);
    window->shaped = 1;
}

static void windowRefreshBackdrop(struct wsWindow *window);

static int windowPresentDamage(struct wsWindow *window, int dx, int dy, int dw, int dh) {
    if (window->xwin == 0 || window->pixels == NULL || window->pixelsW <= 0 || window->pixelsH <= 0)
        return 0;

    int x0 = dx < 0 ? 0 : dx, y0 = dy < 0 ? 0 : dy;
    int x1 = dx + dw > window->pixelsW ? window->pixelsW : dx + dw;
    int y1 = dy + dh > window->pixelsH ? window->pixelsH : dy + dh;

    if (x0 >= x1 || y0 >= y1)
        return 0;
    struct timespec t0, t1;
    static int stats = -1;

    if (stats < 0)
        stats = getenv("PD_WS_STATS") != NULL;
    if (stats)
        clock_gettime(CLOCK_MONOTONIC, &t0);
    if (stats) {
        static int named;

        if (!named++)
            fprintf(stderr, "WindowServer: x11 shm present, window %x damage\n", window->xwin);
    }
    windowPutRect(window, x0, y0, x1, y1);
    if (y0 < CORNER_ROWS || y1 > window->pixelsH - CORNER_ROWS)
        windowUpdateCornerShape(window);
    window->shown = 1;
    // the bars and popups over the desktop picture take its new pixels
    if (window->level < kWSDesktopIconLevel)
        for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
            if (w != window && w->backdrop != NULL)
                windowRefreshBackdrop(w);
    if (stats) {
        static double ms, area;
        static int n;

        xcb_flush(ws.conn);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        ms += (double)(t1.tv_sec - t0.tv_sec) * 1000.0 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
        area += (double)(x1 - x0) * (double)(y1 - y0);
        if (++n == 10) {
            static struct timespec last;
            double wall = last.tv_sec == 0 ? 0 : (double)(t1.tv_sec - last.tv_sec) + (double)(t1.tv_nsec - last.tv_nsec) / 1e9;

            last = t1;
            fprintf(stderr, "WindowServer: x11 stats: %d presents in %.2f s, %.3f ms each in the present call, %.0f pixels each, shm %d\n",
                    n, wall, ms / n, area / n, window->shmSeg != 0);
            ms = area = 0;
            n = 0;
        }
    }
    return 1;
}

static int windowEnsureRole(struct wsWindow *window);

// the window's GPU buffer made a pixmap once, then presented by copy for each frame: the pixels never pass through this process
static int windowPresentDMABuf(struct wsWindow *window, int fd, int width, int height, int stride, uint64_t bufferID, int dx, int dy, int dw, int dh) {
    static unsigned long useClock;
    int slot = -1;

    for (int i = 0; i < WS_DMA_SLOTS; i++)
        if (window->dma[i].pixmap != 0 && window->dma[i].id == bufferID)
            slot = i;
    if (slot < 0) {
        xcb_pixmap_t pixmap = xcb_generate_id(ws.conn);
        int own = dup(fd);

        if (own < 0)
            return 0;
        // the request closes the descriptor it is given
        xcb_generic_error_t *err = xcb_request_check(ws.conn, xcb_dri3_pixmap_from_buffer_checked(ws.conn, pixmap, window->xwin,
            (uint32_t)stride * (uint32_t)height, (uint16_t)width, (uint16_t)height, (uint16_t)stride, (uint8_t)window->depth, 32, own));

        if (err != NULL) {
            fprintf(stderr, "WindowServer: x11 refused a GPU buffer (error %d), windows use shm\n", err->error_code);
            free(err);
            ws.haveDmabuf = 0;
            return 0;
        }
        // a free slot, else the one least recently used
        for (int i = 0; i < WS_DMA_SLOTS; i++)
            if (window->dma[i].pixmap == 0) {
                slot = i;
                break;
            }
        if (slot < 0) {
            slot = 0;
            for (int i = 1; i < WS_DMA_SLOTS; i++)
                if (window->dma[i].used < window->dma[slot].used)
                    slot = i;
            xcb_free_pixmap(ws.conn, window->dma[slot].pixmap);
        }
        window->dma[slot].pixmap = pixmap;
        window->dma[slot].id = bufferID;
        window->dma[slot].whole = 0;
        window->dma[slot].busy = 0;
    }
    if (!window->dmaSelected) {
        // the server says when it is done with a pixmap, the next frame is drawn in one that is
        xcb_present_select_input(ws.conn, xcb_generate_id(ws.conn), window->xwin, XCB_PRESENT_EVENT_MASK_IDLE_NOTIFY);
        window->dmaSelected = 1;
    }
    window->dma[slot].used = ++useClock;
    xcb_xfixes_region_t region = XCB_NONE;

    if (getenv("PD_X11_NOREGION") == NULL && ws.haveXfixesRegions && window->dma[slot].whole && dw > 0 && dh > 0 && (dx > 0 || dy > 0 || dx + dw < width || dy + dh < height)) {
        xcb_rectangle_t rect = { (int16_t)dx, (int16_t)dy, (uint16_t)dw, (uint16_t)dh };

        region = xcb_generate_id(ws.conn);
        xcb_xfixes_create_region(ws.conn, region, 1, &rect);
    }
    {
        static int checkedOnce;
        int check = !checkedOnce && getenv("PD_WS_STATS") != NULL;
        xcb_void_cookie_t cookie = (check ? xcb_present_pixmap_checked : xcb_present_pixmap)(ws.conn, window->xwin, window->dma[slot].pixmap,
            ++window->presentSerial, XCB_NONE, region, 0, 0, XCB_NONE, XCB_NONE, XCB_NONE, XCB_PRESENT_OPTION_COPY, 0, 0, 0, 0, NULL);

        // the first present of a run is asked about, an error here is the server refusing the buffer after all
        if (check) {
            xcb_generic_error_t *err = xcb_request_check(ws.conn, cookie);

            checkedOnce = 1;
            fprintf(stderr, "WindowServer: x11 first dma-buf present %s (error %d major %d minor %d resource %x, present %d dri3 %d, region %x pixmap %x window %x damage %d,%d %dx%d)\n", err ? "refused" : "accepted",
                    err ? err->error_code : 0, err ? err->major_code : 0, err ? err->minor_code : 0, err ? err->resource_id : 0,
                    xcb_get_extension_data(ws.conn, &xcb_present_id)->major_opcode, xcb_get_extension_data(ws.conn, &xcb_dri3_id)->major_opcode, region, window->dma[slot].pixmap, window->xwin, dx, dy, dw, dh);
            free(err);
            // PD_WS_DUMP=path: what the server shows of this window right after, as a PPM, to check the buffer's pixels
            if (getenv("PD_WS_DUMP") != NULL) {
                // the copy is the server's to do, a moment later
                usleep(3000000);
                xcb_get_image_reply_t *img = xcb_get_image_reply(ws.conn, xcb_get_image(ws.conn, XCB_IMAGE_FORMAT_Z_PIXMAP, window->xwin, 0, 0,
                    (uint16_t)width, (uint16_t)height, ~0u), NULL);

                if (img != NULL) {
                    FILE *f = fopen(getenv("PD_WS_DUMP"), "wb");
                    const uint8_t *px = xcb_get_image_data(img);

                    if (f != NULL) {
                        fprintf(f, "P6\n%d %d\n255\n", width, height);
                        for (int i = 0; i < width * height; i++) {
                            fputc(px[i * 4 + 2], f), fputc(px[i * 4 + 1], f), fputc(px[i * 4], f);
                        }
                        fclose(f);
                    }
                    free(img);
                }
            }
        }
    }
    if (region != XCB_NONE)
        xcb_xfixes_destroy_region(ws.conn, region);
    window->shown = 1;
    window->dma[slot].whole = 1;
    window->dma[slot].busy = 1;
    {
        static int count;

        if (getenv("PD_WS_STATS") != NULL && (++count == 1 || count % 100 == 0))
            fprintf(stderr, "WindowServer: x11 dma-buf presents: %d, buffer %llu, %dx%d stride %d\n", count, (unsigned long long)bufferID, width, height, stride);
    }
    return 1;
}

int _windowServerPresentDMABuf(int windowID, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier, uint64_t bufferID,
                               int dx, int dy, int dw, int dh) {
    struct wsWindow *window;
    int result = 0;

    if (!ws.connected || !ws.haveDmabuf || fd < 0 || width <= 0 || height <= 0)
        return 0;
    pthread_mutex_lock(&ws.lock);
    window = windowForID(windowID);
    // a window with something behind it to blend, or none made yet, takes the shm path
    if (window != NULL && window->backdrop == NULL && windowEnsureRole(window)) {
        if (window->state == MINIMIZED || window->state == HIDDEN)
            result = 1;
        else if (dw > 0 && dh > 0 || !window->shown) {
            result = windowPresentDMABuf(window, fd, width, height, stride, bufferID, dx, dy, dw, dh);
            xcb_flush(ws.conn);
        }
        else
            result = 1;
    }
    pthread_mutex_unlock(&ws.lock);
    return result;
}

int _windowServerPresentFrameDMABuf(void *presenter, int fd, int width, int height, int stride, uint32_t fourcc, uint64_t modifier, uint64_t bufferID) {
    return 0;
}

int _windowServerFrameDMABufIdle(void *presenter, uint64_t bufferID) {
    return 1;
}

// whether the buffer is free to draw in: unknown to the server, or shown and released
int _windowServerDMABufIdle(int windowID, uint64_t bufferID) {
    struct wsWindow *window;
    int idle = 1;

    if (!ws.connected || !ws.haveDmabuf)
        return 1;
    pthread_mutex_lock(&ws.lock);
    window = windowForID(windowID);
    if (window != NULL)
        for (int i = 0; i < WS_DMA_SLOTS; i++)
            if (window->dma[i].pixmap != 0 && window->dma[i].id == bufferID)
                idle = !window->dma[i].busy;
    pthread_mutex_unlock(&ws.lock);
    return idle;
}

static int windowPresent(struct wsWindow *window) {
    return windowPresentDamage(window, 0, 0, INT32_MAX / 2, INT32_MAX / 2);
}

// ---- cursors ----

static struct {
    pthread_mutex_t lock;
    xcb_font_t font;
    xcb_cursor_t current, hiddenCursor, image;
    xcb_cursor_t named[160];
    const char *currentName;
    int hideCount;
} cursor = { .lock = PTHREAD_MUTEX_INITIALIZER };

// NSCursor names to glyphs of the X cursor font
static const struct { const char *name; int glyph; } cursorGlyphs[] = {
    { "arrowCursor", 68 }, { "IBeamCursor", 152 }, { "pointingHandCursor", 60 }, { "openHandCursor", 58 },
    { "closedHandCursor", 52 }, { "crosshairCursor", 34 }, { "resizeLeftRightCursor", 108 },
    { "resizeLeftCursor", 70 }, { "resizeRightCursor", 96 }, { "resizeUpDownCursor", 116 },
    { "resizeUpCursor", 138 }, { "resizeDownCursor", 16 }, { "operationNotAllowedCursor", 24 },
    { "dragCopyCursor", 90 }, { "dragLinkCursor", 68 }, { "contextualMenuCursor", 68 },
    { "IBeamCursorForVerticalLayout", 152 }, { "busyButClickableCursor", 150 }, { "columnResizeCursor", 108 },
    { "rowResizeCursor", 116 }, { "zoomInCursor", 68 }, { "zoomOutCursor", 68 },
    { "frameResizeTopLeftCursor", 134 }, { "frameResizeTopRightCursor", 136 },
    { "frameResizeBottomLeftCursor", 12 }, { "frameResizeBottomRightCursor", 14 },
};

// PD_X11_CURSOR_TRACE=1 logs every cursor the server is asked for and the error it answers, checked one by one
static int cursorTrace(void) {
    static int on = -1;

    if (on < 0)
        on = getenv("PD_X11_CURSOR_TRACE") != NULL;
    return on;
}

// in the trace the request is sent checked, the answer says whether the server took it
static int cursorChecked(xcb_void_cookie_t cookie, const char *what, unsigned id) {
    xcb_generic_error_t *err;

    if (!cursorTrace()) {
        xcb_discard_reply(ws.conn, cookie.sequence);
        return 1;
    }
    err = xcb_request_check(ws.conn, cookie);
    fprintf(stderr, "WindowServer: x11 cursor trace: %s id 0x%x -> %s", what, id, err == NULL ? "ok\n" : "");
    if (err != NULL) {
        fprintf(stderr, "X error %d (major %d minor %d, bad value 0x%x)\n", err->error_code, err->major_code, err->minor_code,
                err->resource_id);
        free(err);
        return 0;
    }
    return 1;
}

static void cursorApplyAll(xcb_cursor_t c) {
    uint32_t v[1] = { c };

    pthread_mutex_lock(&ws.lock);
    for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
        if (w->xwin != 0) {
            xcb_void_cookie_t cookie = xcb_change_window_attributes_checked(ws.conn, w->xwin, XCB_CW_CURSOR, v);

            if (cursorTrace()) {
                char what[64];

                snprintf(what, sizeof(what), "define on window 0x%x cursor", w->xwin);
                cursorChecked(cookie, what, c);
            } else {
                xcb_discard_reply(ws.conn, cookie.sequence);
            }
        }
    pthread_mutex_unlock(&ws.lock);
    xcb_flush(ws.conn);
}

static xcb_cursor_t cursorGlyph(int glyph) {
    if (glyph < 0 || glyph >= 160)
        return 0;
    if (cursor.named[glyph] == 0) {
        if (cursor.font == 0) {
            cursor.font = xcb_generate_id(ws.conn);
            cursorChecked(xcb_open_font_checked(ws.conn, cursor.font, 6, "cursor"), "open font \"cursor\"", cursor.font);
        }
        xcb_cursor_t c = xcb_generate_id(ws.conn);
        char what[48];

        snprintf(what, sizeof(what), "named glyph %d cursor", glyph);
        if (!cursorChecked(xcb_create_glyph_cursor_checked(ws.conn, c, cursor.font, cursor.font, (uint16_t)glyph, (uint16_t)(glyph + 1),
                                                           0, 0, 0, 0xffff, 0xffff, 0xffff), what, c))
            return 0;
        cursor.named[glyph] = c;
    }
    return cursor.named[glyph];
}

// with the lock held: what the pointer shows over our windows now
static void cursorUpdateLocked(void) {
    xcb_cursor_t c = cursor.hideCount > 0 ? cursor.hiddenCursor : cursor.current;

    if (c != 0)
        cursorApplyAll(c);
}

static xcb_cursor_t cursorBlank(void) {
    if (cursor.hiddenCursor == 0) {
        xcb_pixmap_t pm = xcb_generate_id(ws.conn);
        xcb_gcontext_t gc = xcb_generate_id(ws.conn);
        xcb_rectangle_t one = { 0, 0, 1, 1 };
        uint32_t zero[1] = { 0 };

        // a new pixmap holds whatever the server had there, the cursor's one bit must be clear or it shows a dot
        xcb_create_pixmap(ws.conn, 1, pm, ws.root, 1, 1);
        xcb_create_gc(ws.conn, gc, pm, XCB_GC_FOREGROUND, zero);
        xcb_poly_fill_rectangle(ws.conn, pm, gc, 1, &one);
        xcb_free_gc(ws.conn, gc);
        cursor.hiddenCursor = xcb_generate_id(ws.conn);
        cursorChecked(xcb_create_cursor_checked(ws.conn, cursor.hiddenCursor, pm, pm, 0, 0, 0, 0, 0, 0, 0, 0), "blank cursor", cursor.hiddenCursor);
        xcb_free_pixmap(ws.conn, pm);
    }
    return cursor.hiddenCursor;
}

static int ensureConnected(void);
static xcb_atom_t atomNamed(const char *name);

void _windowServerSetCursorNamed(const char *name) {
    int glyph = 68;

    if (!ensureConnected())
        return;
    if (name == NULL)
        name = "arrowCursor";
    if (trace() || cursorTrace())
        fprintf(stderr, "WindowServer: x11 cursor trace: named %s\n", name);
    for (size_t i = 0; i < sizeof(cursorGlyphs) / sizeof(cursorGlyphs[0]); i++)
        if (strcmp(cursorGlyphs[i].name, name) == 0)
            glyph = cursorGlyphs[i].glyph;
    pthread_mutex_lock(&cursor.lock);
    xcb_cursor_t c = cursorGlyph(glyph);

    // AppKit sets the cursor on every move, only a change goes to the server
    if (c != 0 && c != cursor.current) {
        cursor.current = c;
        cursorUpdateLocked();
    }
    pthread_mutex_unlock(&cursor.lock);
}

// argb is premultiplied ARGB8888 in host order
void _windowServerSetCursorImage(const void *argb, int width, int height, int hotX, int hotY) {
    if (!ensureConnected() || argb == NULL || width <= 0 || height <= 0 || width > 256 || height > 256 ||
        !ws.haveRender || ws.argbFormat == 0) {
        if (cursorTrace())
            fprintf(stderr, "WindowServer: x11 cursor trace: image cursor %dx%d refused (render %d, format 0x%x), arrow stays\n",
                    width, height, ws.haveRender, (unsigned)ws.argbFormat);
        return;
    }
    // an image without a visible pixel would leave no pointer at all, the arrow stands in
    size_t visible = 0;

    for (size_t i = 0, n = (size_t)width * (size_t)height; i < n; i++)
        visible += (((const uint32_t *)argb)[i] >> 24) != 0;
    if (cursorTrace())
        fprintf(stderr, "WindowServer: x11 cursor trace: image cursor %dx%d hot %d,%d, %zu visible pixels\n", width, height, hotX, hotY, visible);
    if (visible == 0) {
        _windowServerSetCursorNamed("arrowCursor");
        return;
    }
    xcb_pixmap_t pm = xcb_generate_id(ws.conn);
    xcb_render_picture_t pic = xcb_generate_id(ws.conn);
    xcb_cursor_t c = xcb_generate_id(ws.conn);
    xcb_gcontext_t gc = xcb_generate_id(ws.conn);

    xcb_create_pixmap(ws.conn, 32, pm, ws.root, (uint16_t)width, (uint16_t)height);
    xcb_create_gc(ws.conn, gc, pm, 0, NULL);
    xcb_put_image(ws.conn, XCB_IMAGE_FORMAT_Z_PIXMAP, pm, gc, (uint16_t)width, (uint16_t)height, 0, 0, 0, 32,
                  (uint32_t)(width * height * 4), argb);
    xcb_render_create_picture(ws.conn, pic, pm, ws.argbFormat, 0, NULL);
    int ok = cursorChecked(xcb_render_create_cursor_checked(ws.conn, c, pic, (uint16_t)hotX, (uint16_t)hotY), "image cursor", c);

    xcb_render_free_picture(ws.conn, pic);
    xcb_free_gc(ws.conn, gc);
    xcb_free_pixmap(ws.conn, pm);
    if (!ok) {
        // the server refused it, the arrow keeps the pointer visible
        _windowServerSetCursorNamed("arrowCursor");
        return;
    }
    pthread_mutex_lock(&cursor.lock);
    if (cursor.image != 0)
        xcb_free_cursor(ws.conn, cursor.image);
    cursor.image = c;
    cursor.current = c;
    cursorUpdateLocked();
    pthread_mutex_unlock(&cursor.lock);
}

// hides nest as on macOS, each show undoes one hide
void _windowServerSetCursorHidden(int hidden) {
    if (!ensureConnected())
        return;
    pthread_mutex_lock(&cursor.lock);
    cursor.hideCount += hidden ? 1 : -1;
    if (cursor.hideCount < 0)
        cursor.hideCount = 0;
    if (cursorTrace())
        fprintf(stderr, "WindowServer: x11 cursor trace: %s, hide count now %d\n", hidden ? "hide" : "unhide", cursor.hideCount);
    cursorBlank();
    cursorUpdateLocked();
    pthread_mutex_unlock(&cursor.lock);
}

// ---- window roles ----

static xcb_atom_t windowTypeAtom(struct wsWindow *window) {
    if (window->level <= kWSDesktopIconLevel)
        return A.typeDesktop;
    if (window->level >= kWSMainMenuLevel)
        return A.typePopupMenu;
    if (window->level >= kWSDockLevel)
        return A.typeDock;
    if (window->level == kWSModalPanelLevel)
        return A.typeDialog;
    if (window->level == kWSFloatingLevel)
        return A.typeUtility;
    return A.typeNormal;
}

// the dock, menus, tooltips, the menu bar and anything above them is placed by AppKit, not by a window manager, and so is
// the desktop picture, which a tiling manager would otherwise treat as a window to arrange
static int levelIsOverrideRedirect(int level) {
    return level >= kWSDockLevel || level <= kWSDesktopIconLevel;
}

static void windowSetTitle(struct wsWindow *window) {
    size_t n = strnlen(window->title, sizeof(window->title));

    xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, XCB_ATOM_WM_NAME, A.utf8String, 8, (uint32_t)n, window->title);
    xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, A.netWmName, A.utf8String, 8, (uint32_t)n, window->title);
}

// a modal or floating panel is a transient of the window it serves
static void windowSetTransient(struct wsWindow *window) {
    struct wsWindow *parent = NULL;

    if (window->level != kWSModalPanelLevel && window->level != kWSFloatingLevel)
        return;
    parent = windowForID(ws.keyWindowID);
    if (parent == NULL || parent == window || parent->xwin == 0 || parent->level != kWSNormalLevel) {
        parent = NULL;
        for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
            if (w != window && w->xwin != 0 && w->level == kWSNormalLevel && w->shown && w->mapped) {
                parent = w;
                break;
            }
    }
    if (parent != NULL)
        xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, XCB_ATOM_WM_TRANSIENT_FOR,
                            XCB_ATOM_WINDOW, 32, 1, &parent->xwin);
}

static void windowSetHints(struct wsWindow *window) {
    // WM_NORMAL_HINTS: flags, x, y, width, height, min and max size, the rest unused
    uint32_t nh[18] = { 0 };
    int topY = ws.originY + ws.screenH - (int)window->y - (int)window->h;

    nh[0] = 1u << 2 | 1u << 0;                 // PSize, USPosition below when it is a placed window
    if (!window->overrideRedirect && window->level == kWSNormalLevel)
        nh[0] = 1u << 2 | 1u << 3;             // PSize | PPosition
    nh[1] = (uint32_t)(ws.originX + (int)window->x);
    nh[2] = (uint32_t)topY;
    nh[3] = (uint32_t)window->w;
    nh[4] = (uint32_t)window->h;
    if (!(window->style & 8) && window->level < kWSMainMenuLevel) {      // not resizable
        nh[0] |= 1u << 4 | 1u << 5;                                      // PMinSize | PMaxSize
        nh[5] = nh[7] = (uint32_t)window->w;
        nh[6] = nh[8] = (uint32_t)window->h;
    }
    xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, XCB_ATOM_WM_NORMAL_HINTS,
                        XCB_ATOM_WM_SIZE_HINTS, 32, 18, nh);
}

// a compositing manager owns _NET_WM_CM_S<screen>, windows can then carry alpha
static int compositorRunning(void) {
    char name[32];

    snprintf(name, sizeof(name), "_NET_WM_CM_S%d", ws.screenNumber);
    xcb_atom_t atom = atomNamed(name);
    xcb_get_selection_owner_reply_t *r = atom != XCB_NONE ?
        xcb_get_selection_owner_reply(ws.conn, xcb_get_selection_owner(ws.conn, atom), NULL) : NULL;
    int running = r != NULL && r->owner != XCB_NONE;

    free(r);
    return running;
}

static void windowSetOpacity(struct wsWindow *window) {
    if (window->opacity == UINT32_MAX)
        xcb_delete_property(ws.conn, window->xwin, A.netWmOpacity);
    else
        xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, A.netWmOpacity,
                            XCB_ATOM_CARDINAL, 32, 1, &window->opacity);
}

static void windowCreateX(struct wsWindow *window) {
    uint32_t mask = XCB_CW_BACK_PIXMAP | XCB_CW_BORDER_PIXEL | XCB_CW_OVERRIDE_REDIRECT | XCB_CW_EVENT_MASK | XCB_CW_COLORMAP | XCB_CW_CURSOR;
    uint32_t events = XCB_EVENT_MASK_KEY_PRESS | XCB_EVENT_MASK_KEY_RELEASE | XCB_EVENT_MASK_BUTTON_PRESS |
                      XCB_EVENT_MASK_BUTTON_RELEASE | XCB_EVENT_MASK_ENTER_WINDOW | XCB_EVENT_MASK_LEAVE_WINDOW |
                      XCB_EVENT_MASK_POINTER_MOTION | XCB_EVENT_MASK_EXPOSURE | XCB_EVENT_MASK_STRUCTURE_NOTIFY |
                      XCB_EVENT_MASK_FOCUS_CHANGE | XCB_EVENT_MASK_PROPERTY_CHANGE;
    int topY = ws.originY + ws.screenH - (int)window->y - (int)window->h;
    CFBundleRef bundle = CFBundleGetMainBundle();
    CFStringRef identifier = bundle != NULL ? CFBundleGetIdentifier(bundle) : NULL;
    char appID[256] = "", cls[600];
    xcb_cursor_t c = cursor.hideCount > 0 ? cursor.hiddenCursor : cursor.current;
    uint32_t values[6];
    xcb_colormap_t colormap = XCB_NONE;

    window->argb = ws.argbVisual != 0 && compositorRunning();
    window->depth = window->argb ? 32 : ws.depth;
    if (window->argb) {
        colormap = xcb_generate_id(ws.conn);
        xcb_create_colormap(ws.conn, XCB_COLORMAP_ALLOC_NONE, colormap, ws.root, ws.argbVisual);
    }
    window->overrideRedirect = levelIsOverrideRedirect(window->level);
    window->xwin = xcb_generate_id(ws.conn);
    values[0] = XCB_BACK_PIXMAP_NONE;
    values[1] = 0;
    values[2] = (uint32_t)window->overrideRedirect;
    values[3] = events;
    values[4] = colormap;
    values[5] = c;
    if (!window->argb) {
        // no colormap of its own: the mask bit goes and the cursor takes its place
        mask &= ~(uint32_t)XCB_CW_COLORMAP;
        values[4] = c;
    }
    xcb_create_window(ws.conn, window->argb ? 32 : XCB_COPY_FROM_PARENT, window->xwin, ws.root, (int16_t)(ws.originX + (int)window->x), (int16_t)topY,
                      (uint16_t)(window->w > 0 ? window->w : 1), (uint16_t)(window->h > 0 ? window->h : 1), 0,
                      XCB_WINDOW_CLASS_INPUT_OUTPUT, window->argb ? ws.argbVisual : XCB_COPY_FROM_PARENT, mask, values);
    if (cursorTrace())
        fprintf(stderr, "WindowServer: x11 cursor trace: window 0x%x created with cursor 0x%x (hide count %d)\n", window->xwin, c,
                cursor.hideCount);
    window->gc = xcb_generate_id(ws.conn);
    {
        uint32_t gv[1] = { 0 };

        xcb_create_gc(ws.conn, window->gc, window->xwin, XCB_GC_GRAPHICS_EXPOSURES, gv);
    }
    if (window->opacity != UINT32_MAX)
        windowSetOpacity(window);
    makePendingChildren(window);
    if (trace())
        fprintf(stderr, "WindowServer: x11 window %d -> 0x%x level %d frame {{%g, %g}, {%g, %g}} \"%s\"\n",
                window->windowID, window->xwin, window->level, window->x, window->y, window->w, window->h, window->title);

    if (!window->overrideRedirect) {
        uint32_t hints[9] = { 1u << 0, 1, 0 };      // InputHint, the window wants the keyboard focus
        uint32_t pid = (uint32_t)getpid();

        windowSetTitle(window);
        windowSetHints(window);
        xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, XCB_ATOM_WM_HINTS, XCB_ATOM_WM_HINTS, 32, 9, hints);
        xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, A.wmProtocols, XCB_ATOM_ATOM, 32, 1, &A.wmDeleteWindow);
        xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, A.netWmPid, XCB_ATOM_CARDINAL, 32, 1, &pid);
        if (identifier != NULL)
            CFStringGetCString(identifier, appID, sizeof(appID), kCFStringEncodingUTF8);
        if (appID[0] == '\0')
            snprintf(appID, sizeof(appID), "puredarwin");
        // instance then class, the bundle identifier names the app to window rules
        size_t n = (size_t)snprintf(cls, sizeof(cls), "%s%c%s", appID, 0, appID) + 1;

        xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, XCB_ATOM_WM_CLASS, XCB_ATOM_STRING, 8, (uint32_t)n, cls);
        // AppKit draws the title bar and its buttons itself, so the window manager adds no frame unless PD_X11_DECOR is set
        if (getenv("PD_X11_DECOR") == NULL) {
            uint32_t motif[5] = { 1u << 1, 0, 0, 0, 0 };    // MWM_HINTS_DECORATIONS, none

            xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, A.motifHints, A.motifHints, 32, 5, motif);
        }
        windowSetTransient(window);
    }
    xcb_atom_t type = windowTypeAtom(window);

    xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, A.typeAtom, XCB_ATOM_ATOM, 32, 1, &type);
    if (window->level == kWSFloatingLevel || window->level == kWSModalPanelLevel)
        xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, A.netWmState, XCB_ATOM_ATOM, 32, 1, &A.stateAbove);
}

static void windowDestroyX(struct wsWindow *window) {
    if (window->xwin != 0) {
        xcb_free_gc(ws.conn, window->gc);
        for (int i = 0; i < WS_DMA_SLOTS; i++)
            if (window->dma[i].pixmap != 0) {
                xcb_free_pixmap(ws.conn, window->dma[i].pixmap);
                window->dma[i].pixmap = 0;
            }
        xcb_destroy_window(ws.conn, window->xwin);
        window->xwin = 0;
    }
    free(window->backdrop);
    window->backdrop = NULL;
    window->mapped = 0;
    window->shown = 0;
}

// asks the window manager to change a _NET_WM_STATE flag of a mapped window
static void windowNetState(struct wsWindow *window, int add, xcb_atom_t one, xcb_atom_t two) {
    xcb_client_message_event_t ev = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = window->xwin,
                                      .type = A.netWmState };

    ev.data.data32[0] = (uint32_t)add;
    ev.data.data32[1] = one;
    ev.data.data32[2] = two;
    ev.data.data32[3] = 1;
    xcb_send_event(ws.conn, 0, ws.root, XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY, (const char *)&ev);
}

static void windowCaptureBackdrop(struct wsWindow *window);
static void windowRefreshBackdrop(struct wsWindow *window);

// desktop icons go just above the desktop picture, another app's window of desktop type, else to the bottom
static void windowStackOverDesktop(struct wsWindow *window) {
    xcb_query_tree_reply_t *tree = xcb_query_tree_reply(ws.conn, xcb_query_tree(ws.conn, ws.root), NULL);
    xcb_window_t picture = 0;
    uint32_t values[2];

    if (tree != NULL) {
        xcb_window_t *kids = xcb_query_tree_children(tree);

        for (int i = 0, n = xcb_query_tree_children_length(tree); i < n; i++) {
            if (kids[i] == window->xwin || windowForX(kids[i]) != NULL)
                continue;
            xcb_get_property_reply_t *r = xcb_get_property_reply(ws.conn,
                xcb_get_property(ws.conn, 0, kids[i], A.typeAtom, XCB_ATOM_ATOM, 0, 1), NULL);

            if (r != NULL && xcb_get_property_value_length(r) >= 4 && *(xcb_atom_t *)xcb_get_property_value(r) == A.typeDesktop)
                picture = kids[i];
            free(r);
        }
        free(tree);
    }
    if (picture != 0) {
        values[0] = picture;
        values[1] = XCB_STACK_MODE_ABOVE;
        xcb_configure_window(ws.conn, window->xwin, XCB_CONFIG_WINDOW_SIBLING | XCB_CONFIG_WINDOW_STACK_MODE, values);
    } else {
        values[0] = XCB_STACK_MODE_BELOW;
        xcb_configure_window(ws.conn, window->xwin, XCB_CONFIG_WINDOW_STACK_MODE, values);
    }
}

static void windowMap(struct wsWindow *window) {
    if (window->xwin == 0 || window->mapped)
        return;
    if (window->overrideRedirect && !window->argb && window->backdrop == NULL)
        windowCaptureBackdrop(window);
    xcb_map_window(ws.conn, window->xwin);
    // the desktop picture stays under everything, windows mapped later go above it
    if (window->level < kWSDesktopIconLevel) {
        uint32_t below[1] = { XCB_STACK_MODE_BELOW };

        xcb_configure_window(ws.conn, window->xwin, XCB_CONFIG_WINDOW_STACK_MODE, below);
    } else if (window->level == kWSDesktopIconLevel)
        windowStackOverDesktop(window);
    window->mapped = 1;
    // popups mapped before the desktop picture blend over it from now on
    if (window->level < kWSDesktopIconLevel)
        for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
            if (w != window && w->backdrop != NULL)
                windowRefreshBackdrop(w);
}

static void windowUnmap(struct wsWindow *window) {
    if (window->xwin == 0 || !window->mapped)
        return;
    xcb_unmap_window(ws.conn, window->xwin);
    window->mapped = 0;
}

static void windowIconify(struct wsWindow *window) {
    xcb_client_message_event_t ev = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = window->xwin,
                                      .type = A.wmChangeState };

    ev.data.data32[0] = 3;      // IconicState
    xcb_send_event(ws.conn, 0, ws.root, XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY, (const char *)&ev);
}

// the blur the compositor gives, three box passes each way as neuwld's CPU blur, edges clamped
#define WS_BLUR_RADIUS 30
static void backdropBlur(uint32_t *px, int w, int h) {
    int r = WS_BLUR_RADIUS / 3, n = w > h ? w : h;
    uint32_t *line = malloc((size_t)n * 4), *out = malloc((size_t)n * 4);

    if (line == NULL || out == NULL) {
        free(line);
        free(out);
        return;
    }
    for (int pass = 0; pass < 6; pass++) {
        int across = pass % 2 == 0, len = across ? w : h, count = across ? h : w;

        for (int k = 0; k < count; k++) {
            uint32_t sr = 0, sg = 0, sb = 0;

            for (int i = 0; i < len; i++)
                line[i] = across ? px[(size_t)k * w + i] : px[(size_t)i * w + k];
            for (int i = -r; i <= r; i++) {
                uint32_t p = line[i < 0 ? 0 : i >= len ? len - 1 : i];

                sr += (p >> 16) & 255, sg += (p >> 8) & 255, sb += p & 255;
            }
            for (int i = 0; i < len; i++) {
                uint32_t d = (uint32_t)(2 * r + 1), add = line[i + r + 1 >= len ? len - 1 : i + r + 1], sub = line[i - r < 0 ? 0 : i - r];

                out[i] = 0xff000000u | (sr / d) << 16 | (sg / d) << 8 | sb / d;
                sr += ((add >> 16) & 255) - ((sub >> 16) & 255);
                sg += ((add >> 8) & 255) - ((sub >> 8) & 255);
                sb += (add & 255) - (sub & 255);
            }
            for (int i = 0; i < len; i++) {
                if (across)
                    px[(size_t)k * w + i] = out[i];
                else
                    px[(size_t)i * w + k] = out[i];
            }
        }
    }
    free(line);
    free(out);
}

// the desktop picture, the window drawn under all others
static struct wsWindow *desktopPictureWindow(void) {
    for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
        if (w->xwin != 0 && w->level < kWSDesktopIconLevel && w->pixels != NULL && w->w > 0 && w->pixelsW > 0)
            return w;
    return NULL;
}

// fills the backdrop from the desktop picture's pixels, which stay right after it redraws, 0 without one
static int backdropFromDesktop(struct wsWindow *window, struct wsWindow *desk) {
    int w = window->pixelsW, h = window->pixelsH;
    double scale = desk->pixelsW / desk->w;
    // the top left of the window in the desktop picture's pixels, AppKit frames start at the bottom
    int left = (int)((window->x - desk->x) * scale + 0.5), top = (int)(((desk->y + desk->h) - (window->y + window->h)) * scale + 0.5);
    const uint32_t *src = desk->pixels;

    if (desk == window)
        return 0;
    for (int y = 0; y < h; y++) {
        int sy = top + y < 0 ? 0 : top + y >= desk->pixelsH ? desk->pixelsH - 1 : top + y;

        for (int x = 0; x < w; x++) {
            int sx = left + x < 0 ? 0 : left + x >= desk->pixelsW ? desk->pixelsW - 1 : left + x;

            window->backdrop[(size_t)y * w + x] = src[(size_t)sy * desk->pixelsW + sx] | 0xff000000u;
        }
    }
    return 1;
}

// popups with translucent pixels and no compositor to blend them keep a copy of the screen behind them, blended in on each draw
static void windowCaptureBackdrop(struct wsWindow *window) {
    int w = window->pixelsW, h = window->pixelsH;
    const uint32_t *px = window->pixels;
    struct wsWindow *desk = desktopPictureWindow();
    int translucent = 0;

    if (window->pixels == NULL || w <= 0 || h <= 0)
        return;
    for (size_t i = 0, n = (size_t)w * (size_t)h; i < n && !translucent; i++)
        translucent = (px[i] >> 24) != 255;
    if (!translucent)
        return;
    window->backdrop = calloc((size_t)w * (size_t)h, 4);
    if (window->backdrop == NULL)
        return;
    if (desk == NULL || !backdropFromDesktop(window, desk)) {
        int left = ws.originX + (int)window->x, top = ws.originY + ws.screenH - (int)window->y - h;
        int cx0 = left < 0 ? 0 : left, cy0 = top < 0 ? 0 : top;
        int cx1 = left + w > ws.rootW ? ws.rootW : left + w, cy1 = top + h > ws.rootH ? ws.rootH : top + h;

        if (cx0 >= cx1 || cy0 >= cy1)
            return;
        xcb_get_image_reply_t *r = xcb_get_image_reply(ws.conn, xcb_get_image(ws.conn, XCB_IMAGE_FORMAT_Z_PIXMAP, ws.root,
            (int16_t)cx0, (int16_t)cy0, (uint16_t)(cx1 - cx0), (uint16_t)(cy1 - cy0), ~0u), NULL);

        if (r != NULL && xcb_get_image_data_length(r) >= (cx1 - cx0) * (cy1 - cy0) * 4) {
            const uint32_t *data = (const uint32_t *)xcb_get_image_data(r);

            for (int y = cy0; y < cy1; y++)
                memcpy(window->backdrop + (size_t)(y - top) * (size_t)w + (size_t)(cx0 - left),
                       data + (size_t)(y - cy0) * (size_t)(cx1 - cx0), (size_t)(cx1 - cx0) * 4);
        }
        free(r);
    }
    if (window->blurOn)
        backdropBlur(window->backdrop, w, h);
}

// a new desktop picture or blur shows through every translucent popup again
static void windowRefreshBackdrop(struct wsWindow *window) {
    if (window->argb || !window->overrideRedirect || !window->mapped)
        return;
    free(window->backdrop);
    window->backdrop = NULL;
    windowCaptureBackdrop(window);
    if (window->backdrop != NULL)
        windowPresent(window);
}

// the first flush gives a window its X window and shows it
static int windowEnsureRole(struct wsWindow *window) {
    if (window->xwin == 0) {
        windowCreateX(window);
        if (window->state == MAXIMIZED) {
            xcb_atom_t st[2] = { A.stateMaxVert, A.stateMaxHorz };
            xcb_change_property(ws.conn, XCB_PROP_MODE_APPEND, window->xwin, A.netWmState, XCB_ATOM_ATOM, 32, 2, st);
        } else if (window->state == FULLSCREEN) {
            xcb_change_property(ws.conn, XCB_PROP_MODE_APPEND, window->xwin, A.netWmState, XCB_ATOM_ATOM, 32, 1, &A.stateFullscreen);
        }
    }
    if (!window->mapped && window->state != MINIMIZED && window->state != HIDDEN) {
        windowMap(window);
    }
    return window->xwin != 0;
}

static kern_return_t windowCreate(struct wsRPCWindow *msg) {
    if (!ensureConnected())
        return KERN_FAILURE;
    if (windowForID(msg->windowID) != NULL)
        return KERN_SUCCESS;

    struct wsWindow *window = calloc(1, sizeof(struct wsWindow));

    window->shmFd = -1;
    window->windowID = msg->windowID;
    window->opacity = UINT32_MAX;
    window->x = msg->x;
    window->y = msg->y;
    window->w = msg->w;
    window->h = msg->h;
    window->style = msg->style;
    window->level = msg->level;
    strncpy(window->title, msg->title, sizeof(window->title) - 1);
    window->next = ws.windows;
    ws.windows = window;
    windowCreateBuffer(window);
    return KERN_SUCCESS;
}

static kern_return_t windowDestroy(struct wsRPCWindow *msg) {
    struct wsWindow **link = &ws.windows;

    while (*link != NULL) {
        struct wsWindow *window = *link;

        if (window->windowID == msg->windowID) {
            *link = window->next;
            windowDestroyX(window);
            windowReleaseBuffer(window);
            if (ws.focusWindowID == window->windowID)
                ws.focusWindowID = 0;
            if (ws.pointerWindowID == window->windowID)
                ws.pointerWindowID = 0;
            if (ws.activeAppWindowID == window->windowID)
                ws.activeAppWindowID = 0;
            if (ws.keyWindowID == window->windowID)
                ws.keyWindowID = 0;
            free(window);
            xcb_flush(ws.conn);
            return KERN_SUCCESS;
        }
        link = &window->next;
    }
    return KERN_SUCCESS;
}

static void windowConfigureX(struct wsWindow *window, int withPosition) {
    uint32_t v[4];
    uint16_t mask = XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT;
    int n = 0;

    if (withPosition) {
        mask |= XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y;
        v[n++] = (uint32_t)(ws.originX + (int)window->x);
        v[n++] = (uint32_t)(ws.originY + ws.screenH - (int)window->y - (int)window->h);
    }
    v[n++] = (uint32_t)(window->w > 0 ? window->w : 1);
    v[n++] = (uint32_t)(window->h > 0 ? window->h : 1);
    xcb_configure_window(ws.conn, window->xwin, mask, v);
}

static kern_return_t windowModifyState(struct wsRPCWindow *msg) {
    struct wsWindow *window = windowForID(msg->windowID);

    // AppKit sends the modify before the create for a window it has just built
    if (window == NULL) {
        kern_return_t created = windowCreate(msg);

        if (created != KERN_SUCCESS)
            return created;
        window = windowForID(msg->windowID);
        if (window == NULL)
            return KERN_FAILURE;
    }
    double oldX = window->x, oldY = window->y, oldW = window->w, oldH = window->h;

    if (msg->w > 0 && msg->h > 0 && (msg->w != window->w || msg->h != window->h)) {
        window->w = msg->w;
        window->h = msg->h;
        // the pixels on screen stay up until AppKit flushes ones drawn at the new size
        windowReleaseBuffer(window);
        windowCreateBuffer(window);
    }
    window->style = msg->style;

    int titleChanged = 0;

    if (msg->title[0] != '\0' && strncmp(window->title, msg->title, sizeof(window->title) - 1) != 0) {
        strncpy(window->title, msg->title, sizeof(window->title) - 1);
        titleChanged = 1;
    }
    if (titleChanged && window->xwin != 0 && !window->overrideRedirect)
        windowSetTitle(window);

    if (msg->level != window->level) {
        int wasOR = levelIsOverrideRedirect(window->level);

        window->level = msg->level;
        if (window->xwin != 0) {
            if (wasOR != levelIsOverrideRedirect(window->level)) {
                // override-redirect is fixed at creation, rebuild the window
                windowDestroyX(window);
                windowEnsureRole(window);
                windowPresent(window);
            } else {
                xcb_atom_t type = windowTypeAtom(window);

                xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, window->xwin, A.typeAtom, XCB_ATOM_ATOM, 32, 1, &type);
                if (window->level == kWSModalPanelLevel || window->level == kWSFloatingLevel) {
                    windowSetTransient(window);
                    if (window->mapped)
                        windowNetState(window, 1, A.stateAbove, 0);
                } else {
                    xcb_delete_property(ws.conn, window->xwin, XCB_ATOM_WM_TRANSIENT_FOR);
                    if (window->mapped)
                        windowNetState(window, 0, A.stateAbove, 0);
                }
            }
        }
    }

    if (msg->state != window->state) {
        int was = window->state;

        window->state = msg->state;
        if (window->xwin != 0) {
            // leave the old maximize or full screen first, then enter the new
            if (window->mapped && was == FULLSCREEN)
                windowNetState(window, 0, A.stateFullscreen, 0);
            if (window->mapped && was == MAXIMIZED && msg->state != MAXIMIZED)
                windowNetState(window, 0, A.stateMaxVert, A.stateMaxHorz);
            switch (msg->state) {
            case MINIMIZED:
                if (window->mapped)
                    windowIconify(window);
                break;
            case HIDDEN:
                windowUnmap(window);
                break;
            case MAXIMIZED:
                windowMap(window);
                windowNetState(window, 1, A.stateMaxVert, A.stateMaxHorz);
                break;
            case FULLSCREEN:
                windowMap(window);
                windowNetState(window, 1, A.stateFullscreen, 0);
                break;
            case NORMAL:
                if (was == MINIMIZED || was == HIDDEN) {
                    // an iconified window is mapped again to come back
                    window->mapped = 0;
                    windowMap(window);
                    windowPresent(window);
                }
                break;
            default:
                break;
            }
        }
    }

    // the app answering a configure keeps its old origin, sending that would undo the window manager's placement
    int answersConfigure = (window->configureW > 0 && msg->w == window->configureW && msg->h == window->configureH);
    int posChanged = (msg->x != oldX || msg->y != oldY);
    int sizeChanged = (msg->w != oldW || msg->h != oldH);

    if (answersConfigure)
        window->configureW = window->configureH = 0;
    window->x = msg->x;
    window->y = msg->y;
    window->w = msg->w;
    window->h = msg->h;
    if (window->xwin != 0 && !answersConfigure && (posChanged || sizeChanged))
        windowConfigureX(window, posChanged || window->overrideRedirect);
    xcb_flush(ws.conn);
    return KERN_SUCCESS;
}

// ---- clipboard ----

static struct {
    pthread_mutex_t lock;
    pthread_cond_t cond;
    xcb_window_t window;
    char **mimes;
    int count;
    WSSelectionSendHandler handler;
    unsigned generation;
    // a conversion this process asked for
    int pending, done;
    char **foreignMimes;
    int foreignCount;
    unsigned foreignGeneration;
} sel = { .lock = PTHREAD_MUTEX_INITIALIZER, .cond = PTHREAD_COND_INITIALIZER, .generation = 1 };

static xcb_atom_t atomNamed(const char *name) {
    xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(ws.conn, xcb_intern_atom(ws.conn, 0, (uint16_t)strlen(name), name), NULL);
    xcb_atom_t atom = r != NULL ? r->atom : XCB_NONE;

    free(r);
    return atom;
}

static char *atomNameOf(xcb_atom_t atom) {
    xcb_get_atom_name_reply_t *r = xcb_get_atom_name_reply(ws.conn, xcb_get_atom_name(ws.conn, atom), NULL);
    char *name = NULL;

    if (r != NULL) {
        name = strndup(xcb_get_atom_name_name(r), (size_t)xcb_get_atom_name_name_length(r));
        free(r);
    }
    return name;
}

// reads a pipe to its end on a thread of its own, so a writer on the calling thread never fills it
struct pipeReader {
    int fd;
    char *buffer;
    size_t length;
};

static void *pipeReaderMain(void *arg) {
    struct pipeReader *r = arg;
    size_t capacity = 0;

    for (;;) {
        if (r->length == capacity) {
            char *grown = realloc(r->buffer, capacity ? capacity * 2 : 4096);

            if (grown == NULL)
                break;
            r->buffer = grown;
            capacity = capacity ? capacity * 2 : 4096;
        }
        ssize_t got = read(r->fd, r->buffer + r->length, capacity - r->length);

        if (got <= 0)
            break;
        r->length += (size_t)got;
    }
    close(r->fd);
    return NULL;
}

// what the owner's handler writes for one MIME type, malloc'd
static void *selectionBytes(const char *mime, WSSelectionSendHandler handler, size_t *lengthOut) {
    int fds[2];
    pthread_t thread;
    struct pipeReader reader = { 0 };

    *lengthOut = 0;
    if (handler == NULL || pipe(fds) != 0)
        return NULL;
    reader.fd = fds[0];
    if (pthread_create(&thread, NULL, pipeReaderMain, &reader) != 0) {
        close(fds[0]);
        close(fds[1]);
        return NULL;
    }
    handler(mime, fds[1]);      // closes its end
    pthread_join(thread, NULL);
    *lengthOut = reader.length;
    return reader.buffer;
}

static void selectionFree(char **mimes, int count) {
    for (int i = 0; i < count; i++)
        free(mimes[i]);
    free(mimes);
}

int _windowServerSetSelection(const char *const *mimeTypes, int count, WSSelectionSendHandler handler) {
    if (!ws.connected)
        return 0;
    pthread_mutex_lock(&sel.lock);
    selectionFree(sel.mimes, sel.count);
    sel.mimes = count > 0 ? calloc((size_t)count, sizeof(char *)) : NULL;
    sel.count = sel.mimes != NULL ? count : 0;
    for (int i = 0; i < sel.count; i++)
        sel.mimes[i] = strdup(mimeTypes[i]);
    sel.handler = handler;
    sel.generation++;
    pthread_mutex_unlock(&sel.lock);
    xcb_set_selection_owner(ws.conn, sel.count > 0 ? sel.window : XCB_NONE, A.clipboard, XCB_CURRENT_TIME);
    xcb_flush(ws.conn);
    return 1;
}

int _windowServerSelectionIsOurs(void) {
    int ours;

    pthread_mutex_lock(&sel.lock);
    ours = sel.count > 0;
    pthread_mutex_unlock(&sel.lock);
    return ours;
}

unsigned _windowServerSelectionGeneration(void) {
    unsigned generation;

    if (!ws.connected)
        return 0;
    pthread_mutex_lock(&sel.lock);
    generation = sel.generation;
    pthread_mutex_unlock(&sel.lock);
    return generation;
}

// asks the owner to convert the clipboard to target and waits for the answer in our property, malloc'd, NULL for none
static void *selectionConvert(xcb_atom_t target, size_t *lengthOut, xcb_atom_t *typeOut, int *formatOut) {
    struct timespec until;
    void *result = NULL;

    *lengthOut = 0;
    pthread_mutex_lock(&sel.lock);
    sel.pending = 1;
    sel.done = 0;
    pthread_mutex_unlock(&sel.lock);
    xcb_delete_property(ws.conn, sel.window, A.selProp);
    xcb_convert_selection(ws.conn, sel.window, A.clipboard, target, A.selProp, XCB_CURRENT_TIME);
    xcb_flush(ws.conn);
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += 2;
    pthread_mutex_lock(&sel.lock);
    while (!sel.done && pthread_cond_timedwait(&sel.cond, &sel.lock, &until) == 0)
        ;
    int got = sel.done == 1;

    sel.pending = 0;
    pthread_mutex_unlock(&sel.lock);
    if (!got)
        return NULL;
    xcb_get_property_reply_t *r = xcb_get_property_reply(ws.conn,
        xcb_get_property(ws.conn, 1, sel.window, A.selProp, XCB_GET_PROPERTY_TYPE_ANY, 0, 0x3fffffff), NULL);

    if (r != NULL && r->type != XCB_NONE && r->type != A.incr) {
        int len = xcb_get_property_value_length(r);

        result = malloc((size_t)len + 1);
        if (result != NULL) {
            memcpy(result, xcb_get_property_value(r), (size_t)len);
            *lengthOut = (size_t)len;
            if (typeOut != NULL)
                *typeOut = r->type;
            if (formatOut != NULL)
                *formatOut = r->format;
        }
    }
    free(r);
    return result;
}

int _windowServerCopySelectionMimeTypes(char ***mimeTypesOut) {
    int count = 0;

    *mimeTypesOut = NULL;
    if (!ws.connected)
        return 0;
    pthread_mutex_lock(&sel.lock);
    if (sel.count > 0) {
        *mimeTypesOut = calloc((size_t)sel.count, sizeof(char *));
        for (int i = 0; *mimeTypesOut != NULL && i < sel.count; i++)
            (*mimeTypesOut)[count++] = strdup(sel.mimes[i]);
        pthread_mutex_unlock(&sel.lock);
        return count;
    }
    unsigned generation = sel.generation;

    if (sel.foreignGeneration == generation && sel.foreignMimes != NULL) {
        *mimeTypesOut = calloc((size_t)sel.foreignCount, sizeof(char *));
        for (int i = 0; *mimeTypesOut != NULL && i < sel.foreignCount; i++)
            (*mimeTypesOut)[count++] = strdup(sel.foreignMimes[i]);
        pthread_mutex_unlock(&sel.lock);
        return count;
    }
    pthread_mutex_unlock(&sel.lock);

    size_t length;
    xcb_atom_t type = 0;
    int format = 0;
    void *data = selectionConvert(A.targets, &length, &type, &format);

    if (data == NULL || format != 32)
        return 0;
    size_t n = length / 4;
    char **names = calloc(n + 1, sizeof(char *));
    int have = 0;

    for (size_t i = 0; names != NULL && i < n; i++) {
        char *name = atomNameOf(((xcb_atom_t *)data)[i]);

        if (name == NULL)
            continue;
        if (strcmp(name, "TARGETS") == 0 || strcmp(name, "TIMESTAMP") == 0 || strcmp(name, "MULTIPLE") == 0 ||
            strcmp(name, "SAVE_TARGETS") == 0 || strcmp(name, "DELETE") == 0) {
            free(name);
            continue;
        }
        names[have++] = name;
    }
    free(data);
    pthread_mutex_lock(&sel.lock);
    selectionFree(sel.foreignMimes, sel.foreignCount);
    sel.foreignMimes = names;
    sel.foreignCount = have;
    sel.foreignGeneration = generation;
    *mimeTypesOut = calloc((size_t)have + 1, sizeof(char *));
    for (int i = 0; *mimeTypesOut != NULL && i < have; i++)
        (*mimeTypesOut)[count++] = strdup(names[i]);
    pthread_mutex_unlock(&sel.lock);
    return count;
}

void *_windowServerReadSelection(const char *mimeType, size_t *lengthOut) {
    *lengthOut = 0;
    if (!ws.connected)
        return NULL;
    pthread_mutex_lock(&sel.lock);
    if (sel.count > 0) {
        WSSelectionSendHandler handler = sel.handler;

        pthread_mutex_unlock(&sel.lock);
        return selectionBytes(mimeType, handler, lengthOut);
    }
    pthread_mutex_unlock(&sel.lock);

    xcb_atom_t target = atomNamed(mimeType);

    if (target == XCB_NONE)
        return NULL;
    return selectionConvert(target, lengthOut, NULL, NULL);
}

static void selectionRequest(const xcb_selection_request_event_t *rq) {
    xcb_selection_notify_event_t n = { .response_type = XCB_SELECTION_NOTIFY, .time = rq->time,
                                       .requestor = rq->requestor, .selection = rq->selection,
                                       .target = rq->target, .property = XCB_NONE };
    xcb_atom_t prop = rq->property != XCB_NONE ? rq->property : rq->target;
    size_t maxBytes = (size_t)xcb_get_maximum_request_length(ws.conn) * 4;

    pthread_mutex_lock(&sel.lock);
    int ours = sel.count > 0 && rq->selection == A.clipboard;
    WSSelectionSendHandler handler = sel.handler;
    char **mimes = NULL;
    int count = 0;

    if (ours) {
        mimes = calloc((size_t)sel.count, sizeof(char *));
        for (int i = 0; mimes != NULL && i < sel.count; i++)
            mimes[count++] = strdup(sel.mimes[i]);
    }
    pthread_mutex_unlock(&sel.lock);

    if (ours && rq->target == A.targets) {
        xcb_atom_t *atoms = calloc((size_t)count + 2, sizeof(xcb_atom_t));
        int have = 0;

        if (atoms != NULL) {
            atoms[have++] = A.targets;
            for (int i = 0; i < count; i++) {
                xcb_atom_t a = atomNamed(mimes[i]);

                if (a != XCB_NONE)
                    atoms[have++] = a;
            }
            xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, rq->requestor, prop, A.atomAtom, 32, (uint32_t)have, atoms);
            n.property = prop;
            free(atoms);
        }
    } else if (ours) {
        char *name = atomNameOf(rq->target);

        for (int i = 0; name != NULL && i < count; i++) {
            if (strcmp(name, mimes[i]) != 0)
                continue;
            size_t length;
            void *data = selectionBytes(name, handler, &length);

            if (data != NULL && length + 100 < maxBytes) {
                xcb_atom_t type = rq->target == A.utf8String ? A.utf8String : rq->target == A.stringAtom ? A.stringAtom : rq->target;

                xcb_change_property(ws.conn, XCB_PROP_MODE_REPLACE, rq->requestor, prop, type, 8, (uint32_t)length, data);
                n.property = prop;
            }
            free(data);
            break;
        }
        free(name);
    }
    selectionFree(mimes, count);
    xcb_send_event(ws.conn, 0, rq->requestor, 0, (const char *)&n);
    xcb_flush(ws.conn);
}

// ---- keyboard ----

// evdev key codes (linux/input-event-codes.h) to the Mac virtual key codes NSEvent keyCode carries.
// 0 means unmapped, since A is the only key whose Mac code is 0
static const uint8_t macKeyCodes[256] = {
    [1] = 0x35,
    [2] = 0x12,
    [3] = 0x13,
    [4] = 0x14,
    [5] = 0x15,
    [6] = 0x17,
    [7] = 0x16,
    [8] = 0x1a,
    [9] = 0x1c,
    [10] = 0x19,
    [11] = 0x1d,
    [12] = 0x1b,
    [13] = 0x18,
    [14] = 0x33,
    [15] = 0x30,
    [16] = 0x0c,
    [17] = 0x0d,
    [18] = 0x0e,
    [19] = 0x0f,
    [20] = 0x11,
    [21] = 0x10,
    [22] = 0x20,
    [23] = 0x22,
    [24] = 0x1f,
    [25] = 0x23,
    [26] = 0x21,
    [27] = 0x1e,
    [28] = 0x24,
    [29] = 0x3b,
    [30] = 0x00,
    [31] = 0x01,
    [32] = 0x02,
    [33] = 0x03,
    [34] = 0x05,
    [35] = 0x04,
    [36] = 0x26,
    [37] = 0x28,
    [38] = 0x25,
    [39] = 0x29,
    [40] = 0x27,
    [41] = 0x32,
    [42] = 0x38,
    [43] = 0x2a,
    [44] = 0x06,
    [45] = 0x07,
    [46] = 0x08,
    [47] = 0x09,
    [48] = 0x0b,
    [49] = 0x2d,
    [50] = 0x2e,
    [51] = 0x2b,
    [52] = 0x2f,
    [53] = 0x2c,
    [54] = 0x3c,
    [55] = 0x43,
    [56] = 0x3a,
    [57] = 0x31,
    [58] = 0x39,
    [59] = 0x7a,
    [60] = 0x78,
    [61] = 0x63,
    [62] = 0x76,
    [63] = 0x60,
    [64] = 0x61,
    [65] = 0x62,
    [66] = 0x64,
    [67] = 0x65,
    [68] = 0x6d,
    [69] = 0x47,
    [71] = 0x59,
    [72] = 0x5b,
    [73] = 0x5c,
    [74] = 0x4e,
    [75] = 0x56,
    [76] = 0x57,
    [77] = 0x58,
    [78] = 0x45,
    [79] = 0x53,
    [80] = 0x54,
    [81] = 0x55,
    [82] = 0x52,
    [83] = 0x41,
    [86] = 0x0a,
    [87] = 0x67,
    [88] = 0x6f,
    [96] = 0x4c,
    [97] = 0x3e,
    [98] = 0x4b,
    [100] = 0x3d,
    [102] = 0x73,
    [103] = 0x7e,
    [104] = 0x74,
    [105] = 0x7b,
    [106] = 0x7c,
    [107] = 0x77,
    [108] = 0x7d,
    [109] = 0x79,
    [110] = 0x72,
    [111] = 0x75,
    [113] = 0x4a,
    [114] = 0x49,
    [115] = 0x48,
    [117] = 0x51,
    [125] = 0x37,
    [126] = 0x36,
    [138] = 0x72,
    [183] = 0x69,
    [184] = 0x6b,
    [185] = 0x71,
    [186] = 0x6a,
    [187] = 0x40,
    [188] = 0x4f,
    [189] = 0x50,
    [190] = 0x5a,
};


static unsigned short macKeyCode(uint32_t key) {
    if (key == 30)
        return 0x00;
    return key < 256 && macKeyCodes[key] ? macKeyCodes[key] : 0xFFFF;
}

// the NSUpArrowFunctionKey values and friends
static uint32_t functionKeyForKeysym(xkb_keysym_t sym) {
    if (sym >= XKB_KEY_F1 && sym <= XKB_KEY_F35)
        return 0xF704 + (sym - XKB_KEY_F1);

    switch (sym) {
    case XKB_KEY_Up: case XKB_KEY_KP_Up: return 0xF700;
    case XKB_KEY_Down: case XKB_KEY_KP_Down: return 0xF701;
    case XKB_KEY_Left: case XKB_KEY_KP_Left: return 0xF702;
    case XKB_KEY_Right: case XKB_KEY_KP_Right: return 0xF703;
    case XKB_KEY_Insert: case XKB_KEY_KP_Insert: return 0xF727;
    case XKB_KEY_Delete: case XKB_KEY_KP_Delete: return 0xF728;
    case XKB_KEY_Home: case XKB_KEY_KP_Home: return 0xF729;
    case XKB_KEY_End: case XKB_KEY_KP_End: return 0xF72B;
    case XKB_KEY_Page_Up: case XKB_KEY_KP_Page_Up: return 0xF72C;
    case XKB_KEY_Page_Down: case XKB_KEY_KP_Page_Down: return 0xF72D;
    case XKB_KEY_Print: return 0xF72E;
    case XKB_KEY_Scroll_Lock: return 0xF72F;
    case XKB_KEY_Pause: return 0xF730;
    case XKB_KEY_Menu: return 0xF735;
    case XKB_KEY_Help: return 0xF746;
    }
    return 0;
}

// writes c as NUL-terminated UTF-8 into an 8-byte event field
static void encodeUTF8(uint32_t c, char out[8]) {
    memset(out, 0, 8);
    if (c == 0)
        return;

    if (c < 0x80) {
        out[0] = (char)c;
    } else if (c < 0x800) {
        out[0] = (char)(0xC0 | (c >> 6));
        out[1] = (char)(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out[0] = (char)(0xE0 | (c >> 12));
        out[1] = (char)(0x80 | ((c >> 6) & 0x3F));
        out[2] = (char)(0x80 | (c & 0x3F));
    } else {
        out[0] = (char)(0xF0 | (c >> 18));
        out[1] = (char)(0x80 | ((c >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((c >> 6) & 0x3F));
        out[3] = (char)(0x80 | (c & 0x3F));
    }
}


static void keymapLoad(void) {
    if (ws.xkbContext == NULL)
        ws.xkbContext = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (ws.xkbContext == NULL)
        return;
    ws.xkbDevice = xkb_x11_get_core_keyboard_device_id(ws.conn);
    if (ws.xkbDevice < 0)
        return;
    struct xkb_keymap *map = xkb_x11_keymap_new_from_device(ws.xkbContext, ws.conn, ws.xkbDevice, XKB_KEYMAP_COMPILE_NO_FLAGS);
    struct xkb_state *state = map != NULL ? xkb_x11_state_new_from_device(map, ws.conn, ws.xkbDevice) : NULL;

    if (map == NULL || state == NULL) {
        fprintf(stderr, "WindowServer: could not read the X keymap\n");
        if (map != NULL)
            xkb_keymap_unref(map);
        return;
    }
    if (ws.xkbState != NULL)
        xkb_state_unref(ws.xkbState);
    if (ws.xkbKeymap != NULL)
        xkb_keymap_unref(ws.xkbKeymap);
    ws.xkbKeymap = map;
    ws.xkbState = state;
}

// which X modifier acts as Command: PD_X11_COMMAND is super (the default), alt or ctrl, the last one for keyboards where Ctrl+C copies
static unsigned commandMask(void) {
    static int command = -1;

    if (command < 0) {
        const char *choice = getenv("PD_X11_COMMAND");

        command = choice != NULL && strcmp(choice, "ctrl") == 0 ? XCB_MOD_MASK_CONTROL
                : choice != NULL && strcmp(choice, "alt") == 0 ? XCB_MOD_MASK_1 : XCB_MOD_MASK_4;
    }
    return (unsigned)command;
}

static unsigned modsFromState(unsigned state) {
    unsigned command = commandMask();
    unsigned mods = 0;

    if (state & XCB_MOD_MASK_SHIFT)
        mods |= NS_SHIFT_MASK;
    if ((state & XCB_MOD_MASK_CONTROL) && command != XCB_MOD_MASK_CONTROL)
        mods |= NS_CONTROL_MASK;
    if ((state & XCB_MOD_MASK_1) && command != XCB_MOD_MASK_1)
        mods |= NS_ALTERNATE_MASK;
    if (state & command)
        mods |= NS_COMMAND_MASK;
    return mods;
}

static double lastPointerX, lastPointerY;
static int leftButtonDown, rightButtonDown, otherButtonDown;
static int pointerFocus;

static void keyEvent(const xcb_key_press_event_t *ev, int pressed) {
    struct mach_event event = { 0 };
    int windowID = ws.focusWindowID;
    struct wsWindow *window;
    uint32_t keycode = ev->detail;
    uint32_t evdev = keycode >= 8 ? keycode - 8 : 0;
    int repeat = 0;

    noteInput();
    if (windowID == 0) {
        struct wsWindow *under = windowForX(ev->event);

        windowID = under != NULL ? under->windowID : 0;
    }
    if (pressed) {
        repeat = (ws.keysDown[keycode >> 3] >> (keycode & 7)) & 1;
        ws.keysDown[keycode >> 3] |= (uint8_t)(1u << (keycode & 7));
    } else {
        ws.keysDown[keycode >> 3] &= (uint8_t)~(1u << (keycode & 7));
    }
    window = windowForID(windowID);
    event.windowID = windowID;
    event.code = pressed ? WS_KEY_DOWN : WS_KEY_UP;
    event.keycode = macKeyCode(evdev);
    event.mods = modsFromState(ev->state);
    event.repeat = repeat;
    event.x = window != NULL ? ws.lastMouseX - window->x : lastPointerX;
    event.y = window != NULL ? ws.lastMouseY - window->y : lastPointerY;
    if (ws.xkbState != NULL) {
        // Command does not shape the text, Ctrl+C as Command is still the letter c
        xkb_state_update_mask(ws.xkbState, ev->state & 0xff & ~commandMask(), 0, 0, 0, 0, (ev->state >> 13) & 3);

        xkb_keysym_t sym = xkb_state_key_get_one_sym(ws.xkbState, keycode);
        uint32_t function = functionKeyForKeysym(sym);

        if (function != 0) {
            encodeUTF8(function, event.chars);
            encodeUTF8(function, event.charsIg);
            event.mods |= NS_FUNCTION_KEY_MASK;
            if (function >= 0xF700 && function <= 0xF703)
                event.mods |= NS_NUMERIC_PAD_KEY_MASK;
        } else {
            xkb_state_key_get_utf8(ws.xkbState, keycode, event.chars, sizeof(event.chars));
            encodeUTF8(xkb_keysym_to_utf32(sym), event.charsIg);
            // macOS reports backspace as DEL and shift-tab as NSBackTabCharacter
            if (sym == XKB_KEY_BackSpace || sym == XKB_KEY_ISO_Left_Tab) {
                uint32_t c = (sym == XKB_KEY_BackSpace) ? 0x7F : 0x19;

                encodeUTF8(c, event.chars);
                encodeUTF8(c, event.charsIg);
            }
        }
    }
    if (trace())
        fprintf(stderr, "WindowServer: x11 key %u %s to window %d\n", keycode, pressed ? "down" : "up", windowID);
    queuePush(&event);
}

// ---- pointer ----

static void pointerPosition(struct wsWindow *window, int rootX, int rootY, int eventX, int eventY) {
    lastPointerX = eventX;
    lastPointerY = eventY;
    ws.lastMouseX = rootX - ws.originX;
    ws.lastMouseY = ws.screenH - (rootY - ws.originY);
    ws.lastRootX = rootX;
    ws.lastRootY = rootY;
    (void)window;
}

static void buttonEvent(const xcb_button_press_event_t *ev, int pressed) {
    struct mach_event event = { 0 };
    struct wsWindow *window = windowForX(ev->event);

    if (window == NULL)
        return;
    noteInput();
    ws.pointerWindowID = window->windowID;
    pointerPosition(window, ev->root_x, ev->root_y, ev->event_x, ev->event_y);
    event.windowID = window->windowID;
    event.x = ev->event_x;
    event.y = window->h - ev->event_y;
    event.mods = modsFromState(ev->state);
    if (ev->detail >= 4 && ev->detail <= 7) {
        if (!pressed)
            return;
        event.code = WS_SCROLL_WHEEL;
        if (ev->detail == 4)
            event.dy = 3;
        else if (ev->detail == 5)
            event.dy = -3;
        else if (ev->detail == 6)
            event.dx = 3;
        else
            event.dx = -3;
        queuePush(&event);
        return;
    }
    if (ev->detail == 1) {
        event.code = pressed ? WS_LEFT_MOUSE_DOWN : WS_LEFT_MOUSE_UP;
        leftButtonDown = pressed;
    } else if (ev->detail == 3) {
        event.code = pressed ? WS_RIGHT_MOUSE_DOWN : WS_RIGHT_MOUSE_UP;
        rightButtonDown = pressed;
    } else if (ev->detail == 2) {
        event.code = pressed ? WS_OTHER_MOUSE_DOWN : WS_OTHER_MOUSE_UP;
        otherButtonDown = pressed;
    } else {
        return;
    }
    if (pressed)
        ws.lastButton = ev->detail;
    if (trace())
        fprintf(stderr, "WindowServer: x11 button %d %s window=%d at %d,%d\n", ev->detail, pressed ? "down" : "up",
                window->windowID, ev->event_x, ev->event_y);
    queuePush(&event);
}

static void motionEvent(const xcb_motion_notify_event_t *ev) {
    struct mach_event event = { 0 };
    struct wsWindow *window = windowForX(ev->event);

    if (window == NULL)
        return;
    noteInput();
    ws.pointerWindowID = window->windowID;
    event.windowID = window->windowID;
    event.code = leftButtonDown ? WS_LEFT_MOUSE_DRAGGED : rightButtonDown ? WS_RIGHT_MOUSE_DRAGGED
               : otherButtonDown ? WS_OTHER_MOUSE_DRAGGED : WS_MOUSE_MOVED;
    event.x = ev->event_x;
    event.y = window->h - ev->event_y;
    event.dx = ev->event_x - lastPointerX;
    event.dy = ev->event_y - lastPointerY;
    event.mods = modsFromState(ev->state);
    pointerPosition(window, ev->root_x, ev->root_y, ev->event_x, ev->event_y);
    queuePush(&event);
}

static void focusGained(struct wsWindow *window) {
    struct mach_event event = { 0 };

    ws.focusWindowID = window->windowID;
    if (!window->overrideRedirect)
        ws.activeAppWindowID = window->windowID;
    ws.keyWindowID = window->windowID;
    event.windowID = window->windowID;
    event.code = WS_EVENT_FOCUS_GAINED;
    queuePush(&event);
}

static void focusLost(struct wsWindow *window) {
    struct mach_event event = { 0 };

    memset(ws.keysDown, 0, sizeof(ws.keysDown));
    if (ws.keyWindowID == window->windowID)
        ws.keyWindowID = 0;
    event.windowID = window->windowID;
    event.code = WS_EVENT_FOCUS_LOST;
    queuePush(&event);
}

static void enterEvent(const xcb_enter_notify_event_t *ev) {
    struct wsWindow *window = windowForX(ev->event);

    if (window == NULL || ev->mode != XCB_NOTIFY_MODE_NORMAL)
        return;
    ws.pointerWindowID = window->windowID;
    if (!window->overrideRedirect)
        ws.activeAppWindowID = window->windowID;
    pointerPosition(window, ev->root_x, ev->root_y, ev->event_x, ev->event_y);
    leftButtonDown = rightButtonDown = otherButtonDown = 0;
    // no window manager owns the focus, so it follows the pointer
    if (pointerFocus && !window->overrideRedirect && ws.focusWindowID != window->windowID)
        focusGained(window);
}

static void leaveEvent(const xcb_leave_notify_event_t *ev) {
    struct wsWindow *window = windowForX(ev->event);
    struct mach_event event = { 0 };

    if (window == NULL || ev->mode != XCB_NOTIFY_MODE_NORMAL)
        return;
    event.windowID = window->windowID;
    event.code = WS_MOUSE_EXITED;
    event.x = ev->event_x;
    event.y = window->h - ev->event_y;
    event.mods = modsFromState(ev->state);
    queuePush(&event);
    if (pointerFocus && ws.focusWindowID == window->windowID && !window->overrideRedirect) {
        focusLost(window);
        ws.focusWindowID = 0;
    }
}

// ---- screen ----

static void usableAreaRead(void) {
    xcb_get_property_reply_t *r = xcb_get_property_reply(ws.conn,
        xcb_get_property(ws.conn, 0, ws.root, A.netWorkarea, XCB_ATOM_CARDINAL, 0, 4), NULL);

    ws.usableW = 0;
    if (r != NULL && r->format == 32 && xcb_get_property_value_length(r) >= 16) {
        const int32_t *v = xcb_get_property_value(r);

        // the window manager's work area, clipped to what it can fill
        int x0 = v[0] - ws.originX, y0 = v[1] - ws.originY, x1 = x0 + v[2], y1 = y0 + v[3];

        if (x0 < 0)
            x0 = 0;
        if (y0 < 0)
            y0 = 0;
        if (x1 > ws.screenW)
            x1 = ws.screenW;
        if (y1 > ws.screenH)
            y1 = ws.screenH;
        if (x1 > x0 && y1 > y0) {
            ws.usableX = x0;
            ws.usableY = y0;
            ws.usableW = x1 - x0;
            ws.usableH = y1 - y0;
        }
    }
    free(r);
}

// the primary monitor is AppKit's screen, else the whole root when the server has no monitors to tell
static void screenRefresh(void) {
    int x = 0, y = 0, w = ws.rootW, h = ws.rootH;
    xcb_randr_get_monitors_reply_t *r = ws.haveRandr ?
        xcb_randr_get_monitors_reply(ws.conn, xcb_randr_get_monitors(ws.conn, ws.root, 1), NULL) : NULL;

    if (r != NULL) {
        xcb_randr_monitor_info_iterator_t it = xcb_randr_get_monitors_monitors_iterator(r);
        xcb_randr_monitor_info_t *pick = NULL;

        const char *want = getenv("PD_X11_MONITOR");
        int index = 0;

        for (; it.rem > 0; xcb_randr_monitor_info_next(&it), index++) {
            if (it.data->width == 0 || it.data->height == 0)
                continue;
            // PD_X11_MONITOR=N picks the Nth monitor of the server's list as the screen
            if (want != NULL && index == atoi(want)) {
                pick = it.data;
                break;
            }
            if (want == NULL && (pick == NULL || (it.data->primary && !pick->primary)))
                pick = it.data;
        }
        if (pick != NULL) {
            x = pick->x;
            y = pick->y;
            w = pick->width;
            h = pick->height;
        }
    }
    free(r);
    // a server whose monitors are one screen across the lot still has the heads Xinerama lists, the first is the main one
    if (w == ws.rootW && h == ws.rootH && ws.haveXinerama) {
        xcb_xinerama_query_screens_reply_t *q = xcb_xinerama_query_screens_reply(ws.conn, xcb_xinerama_query_screens(ws.conn), NULL);

        if (q != NULL && xcb_xinerama_query_screens_screen_info_length(q) > 1) {
            xcb_xinerama_screen_info_t *head = xcb_xinerama_query_screens_screen_info(q);

            x = head->x_org;
            y = head->y_org;
            w = head->width;
            h = head->height;
        }
        free(q);
    }
    if (w <= 0 || h <= 0)
        return;
    ws.originX = x;
    ws.originY = y;
    ws.screenW = w;
    ws.screenH = h;
    CGDirectDisplaySetMainDisplayBounds(CGRectMake(0, 0, w, h));
}

// the window's top left in root coordinates, the server's own for a window the manager did not move into a frame
static int windowRootPosition(struct wsWindow *window, int *xOut, int *yOut) {
    xcb_translate_coordinates_reply_t *r = xcb_translate_coordinates_reply(ws.conn,
        xcb_translate_coordinates(ws.conn, window->xwin, ws.root, 0, 0), NULL);

    if (r == NULL)
        return 0;
    *xOut = r->dst_x;
    *yOut = r->dst_y;
    free(r);
    return 1;
}

static void configureEvent(const xcb_configure_notify_event_t *ev) {
    struct wsWindow *window;

    if (ev->event == ws.root && ev->window == ws.root) {
        struct mach_event event = { 0 };

        ws.rootW = ev->width;
        ws.rootH = ev->height;
        screenRefresh();
        event.code = WS_EVENT_USABLE_AREA;
        queuePush(&event);
        return;
    }
    window = windowForX(ev->window);
    if (window == NULL || window->overrideRedirect)
        return;

    int x = ev->x, y = ev->y;

    // a reparenting window manager reports the frame-relative origin, so ask where the window really is
    if (!(ev->response_type & 0x80) && !windowRootPosition(window, &x, &y))
        return;
    x -= ws.originX;
    y -= ws.originY;
    if (x != (int)window->x || ws.screenH - y - (int)ev->height != (int)window->y) {
        struct mach_event event = { 0 };

        window->x = x;
        window->y = ws.screenH - y - (int)ev->height;
        event.windowID = window->windowID;
        event.code = WS_EVENT_MOVED;
        event.x = x;
        event.y = y;
        queuePush(&event);
    }
    if (ev->width > 0 && ev->height > 0 && (ev->width != (int)window->w || ev->height != (int)window->h)) {
        struct mach_event event = { 0 };

        window->configureW = ev->width;
        window->configureH = ev->height;
        event.windowID = window->windowID;
        event.code = WS_EVENT_CONFIGURE;
        event.dx = ev->width;
        event.dy = ev->height;
        queuePush(&event);
    }
}

// ---- event thread ----

// a desktop picture another app shows reaches this app's popups only through the screen: they step aside
// a moment while it is read again, twice as the picture may still be drawing
static int backdropRecapturing;

static void *backdropRecaptureMain(void *arg) {
    (void)arg;
    for (int pass = 0; pass < 2; pass++) {
        usleep(pass == 0 ? 400000 : 1500000);
        pthread_mutex_lock(&ws.lock);
        for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
            if (w->backdrop != NULL && w->overrideRedirect && w->mapped && !w->argb)
                xcb_unmap_window(ws.conn, w->xwin);
        xcb_flush(ws.conn);
        pthread_mutex_unlock(&ws.lock);
        // the picture repaints what the popups uncovered
        usleep(120000);
        pthread_mutex_lock(&ws.lock);
        for (struct wsWindow *w = ws.windows; w != NULL; w = w->next) {
            if (w->backdrop == NULL || !w->overrideRedirect || !w->mapped || w->argb)
                continue;
            free(w->backdrop);
            w->backdrop = NULL;
            windowCaptureBackdrop(w);
            xcb_map_window(ws.conn, w->xwin);
            windowPresent(w);
        }
        xcb_flush(ws.conn);
        pthread_mutex_unlock(&ws.lock);
    }
    pthread_mutex_lock(&ws.lock);
    backdropRecapturing = 0;
    pthread_mutex_unlock(&ws.lock);
    return NULL;
}

static void backdropRecaptureSoon(void) {
    pthread_t thread;

    if (backdropRecapturing)
        return;
    for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
        if (w->backdrop != NULL && w->overrideRedirect && w->mapped && !w->argb) {
            backdropRecapturing = 1;
            if (pthread_create(&thread, NULL, backdropRecaptureMain, NULL) == 0)
                pthread_detach(thread);
            else
                backdropRecapturing = 0;
            return;
        }
}

static void handleEvent(xcb_generic_event_t *ev) {
    uint8_t type = ev->response_type & 0x7f;

    pthread_mutex_lock(&ws.lock);
    switch (type) {
    case XCB_GE_GENERIC: {
        xcb_present_generic_event_t *ge = (xcb_present_generic_event_t *)ev;

        if (ws.haveDmabuf && ge->extension == xcb_get_extension_data(ws.conn, &xcb_present_id)->major_opcode &&
            ge->evtype == XCB_PRESENT_EVENT_IDLE_NOTIFY) {
            xcb_present_idle_notify_event_t *idle = (xcb_present_idle_notify_event_t *)ev;

            for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
                for (int i = 0; i < WS_DMA_SLOTS; i++)
                    if (w->dma[i].pixmap == idle->pixmap)
                        w->dma[i].busy = 0;
        }
        break;
    }
    case XCB_KEY_PRESS:
        keyEvent((xcb_key_press_event_t *)ev, 1);
        break;
    case XCB_KEY_RELEASE:
        keyEvent((xcb_key_press_event_t *)ev, 0);
        break;
    case XCB_BUTTON_PRESS:
        buttonEvent((xcb_button_press_event_t *)ev, 1);
        break;
    case XCB_BUTTON_RELEASE:
        buttonEvent((xcb_button_press_event_t *)ev, 0);
        break;
    case XCB_MOTION_NOTIFY:
        motionEvent((xcb_motion_notify_event_t *)ev);
        break;
    case XCB_ENTER_NOTIFY:
        enterEvent((xcb_enter_notify_event_t *)ev);
        break;
    case XCB_LEAVE_NOTIFY:
        leaveEvent((xcb_leave_notify_event_t *)ev);
        break;
    case XCB_FOCUS_IN: {
        xcb_focus_in_event_t *f = (xcb_focus_in_event_t *)ev;
        struct wsWindow *window = windowForX(f->event);

        if (window == NULL || window->overrideRedirect || f->mode == XCB_NOTIFY_MODE_GRAB || f->mode == XCB_NOTIFY_MODE_UNGRAB ||
            f->detail == XCB_NOTIFY_DETAIL_POINTER || f->detail == XCB_NOTIFY_DETAIL_POINTER_ROOT || f->detail == XCB_NOTIFY_DETAIL_NONE)
            break;
        pointerFocus = 0;
        if (ws.focusWindowID != window->windowID)
            focusGained(window);
        break;
    }
    case XCB_FOCUS_OUT: {
        xcb_focus_out_event_t *f = (xcb_focus_out_event_t *)ev;
        struct wsWindow *window = windowForX(f->event);

        if (window == NULL || f->mode == XCB_NOTIFY_MODE_GRAB || f->mode == XCB_NOTIFY_MODE_UNGRAB ||
            f->detail == XCB_NOTIFY_DETAIL_POINTER || f->detail == XCB_NOTIFY_DETAIL_POINTER_ROOT)
            break;
        if (ws.focusWindowID == window->windowID)
            ws.focusWindowID = 0;
        focusLost(window);
        break;
    }
    case XCB_EXPOSE: {
        xcb_expose_event_t *e = (xcb_expose_event_t *)ev;
        struct wsWindow *window = windowForX(e->window);

        if (window != NULL && window->shown)
            windowPutRect(window, e->x < window->pixelsW ? e->x : 0, e->y < window->pixelsH ? e->y : 0,
                          e->x + e->width < window->pixelsW ? e->x + e->width : window->pixelsW,
                          e->y + e->height < window->pixelsH ? e->y + e->height : window->pixelsH);
        xcb_flush(ws.conn);
        break;
    }
    case XCB_MAP_NOTIFY: {
        xcb_map_notify_event_t *e = (xcb_map_notify_event_t *)ev;

        if (e->event == ws.root && windowForX(e->window) == NULL) {
            xcb_get_property_reply_t *r = xcb_get_property_reply(ws.conn,
                xcb_get_property(ws.conn, 0, e->window, A.typeAtom, XCB_ATOM_ATOM, 0, 1), NULL);

            if (r != NULL && xcb_get_property_value_length(r) >= 4 && *(xcb_atom_t *)xcb_get_property_value(r) == A.typeDesktop)
                backdropRecaptureSoon();
            free(r);
        }
        break;
    }

    case XCB_CONFIGURE_NOTIFY:
        configureEvent((xcb_configure_notify_event_t *)ev);
        break;
    case XCB_CLIENT_MESSAGE: {
        xcb_client_message_event_t *m = (xcb_client_message_event_t *)ev;
        struct wsWindow *window = windowForX(m->window);

        if (window != NULL && m->type == A.wmProtocols && m->data.data32[0] == A.wmDeleteWindow) {
            struct mach_event event = { 0 };

            event.windowID = window->windowID;
            event.code = WS_EVENT_CLOSE;
            queuePush(&event);
        }
        break;
    }
    case XCB_PROPERTY_NOTIFY: {
        xcb_property_notify_event_t *p = (xcb_property_notify_event_t *)ev;

        if (p->window == ws.root && p->atom == A.netWorkarea) {
            struct mach_event event = { 0 };

            usableAreaRead();
            event.code = WS_EVENT_USABLE_AREA;
            queuePush(&event);
        }
        break;
    }
    case XCB_SELECTION_REQUEST:
        selectionRequest((xcb_selection_request_event_t *)ev);
        break;
    case XCB_SELECTION_CLEAR:
        pthread_mutex_lock(&sel.lock);
        selectionFree(sel.mimes, sel.count);
        sel.mimes = NULL;
        sel.count = 0;
        sel.generation++;
        pthread_mutex_unlock(&sel.lock);
        break;
    case XCB_SELECTION_NOTIFY:
        pthread_mutex_lock(&sel.lock);
        if (sel.pending && ((xcb_selection_notify_event_t *)ev)->property != XCB_NONE) {
            sel.done = 1;
            pthread_cond_broadcast(&sel.cond);
        } else if (sel.pending) {
            // refused: let the waiter go without data
            sel.done = 2;
            pthread_cond_broadcast(&sel.cond);
        }
        pthread_mutex_unlock(&sel.lock);
        break;
    case 0:
        if (trace())
            fprintf(stderr, "WindowServer: x11 error %d request %d.%d\n", ((xcb_generic_error_t *)ev)->error_code,
                    ((xcb_generic_error_t *)ev)->major_code, ((xcb_generic_error_t *)ev)->minor_code);
        break;
    default:
        if (ws.haveRandr && type == ws.randrFirstEvent + XCB_RANDR_SCREEN_CHANGE_NOTIFY) {
            struct mach_event event = { 0 };

            screenRefresh();
            usableAreaRead();
            event.code = WS_EVENT_USABLE_AREA;
            queuePush(&event);
        } else if (ws.haveXfixes && type == ws.xfixesFirstEvent + XCB_XFIXES_SELECTION_NOTIFY) {
            pthread_mutex_lock(&sel.lock);
            sel.generation++;
            pthread_mutex_unlock(&sel.lock);
        } else if (type == ws.xkbFirstEvent) {
            uint8_t xkbType = ((xcb_xkb_new_keyboard_notify_event_t *)ev)->xkbType;

            if (xkbType == XCB_XKB_NEW_KEYBOARD_NOTIFY || xkbType == XCB_XKB_MAP_NOTIFY)
                keymapLoad();
        }
        break;
    }
    pthread_mutex_unlock(&ws.lock);
}

static void *eventThreadMain(void *unused) {
    xcb_generic_event_t *ev;

    while (ws.running && (ev = xcb_wait_for_event(ws.conn)) != NULL) {
        handleEvent(ev);
        free(ev);
    }
    ws.running = 0;
    pthread_mutex_lock(&ws.queueLock);
    pthread_cond_broadcast(&ws.queueReady);
    pthread_mutex_unlock(&ws.queueLock);
    return NULL;
}

// ---- connection ----

// the cookie for a display from the Xauthority file, the stub libXau of this tree reads none
static xcb_auth_info_t authInfo;

static uint16_t be16(const unsigned char *p) {
    return (uint16_t)(p[0] << 8 | p[1]);
}

static int authLoad(const char *display) {
    const char *file = getenv("XAUTHORITY");
    char path[512], host[256] = "", number[16] = "";
    const char *colon = strrchr(display, ':');
    FILE *f;

    if (colon == NULL)
        return 0;
    snprintf(number, sizeof(number), "%d", atoi(colon + 1));
    if (file == NULL) {
        const char *home = getenv("HOME");

        if (home == NULL)
            return 0;
        snprintf(path, sizeof(path), "%s/.Xauthority", home);
        file = path;
    }
    f = fopen(file, "rb");
    if (f == NULL)
        return 0;
    gethostname(host, sizeof(host) - 1);
    for (;;) {
        unsigned char hdr[2];
        char *fields[4] = { 0 };
        size_t lens[4] = { 0 };
        uint16_t family;
        int ok = 1;

        if (fread(hdr, 1, 2, f) != 2)
            break;
        family = be16(hdr);
        for (int i = 0; i < 4 && ok; i++) {
            if (fread(hdr, 1, 2, f) != 2) {
                ok = 0;
                break;
            }
            lens[i] = be16(hdr);
            fields[i] = malloc(lens[i] + 1);
            if (fields[i] == NULL || fread(fields[i], 1, lens[i], f) != lens[i]) {
                ok = 0;
                break;
            }
            fields[i][lens[i]] = '\0';
        }
        if (ok && strcmp(fields[1], number) == 0 && strcmp(fields[2], "MIT-MAGIC-COOKIE-1") == 0 &&
            (family == 65535 || (family == 256 && strcmp(fields[0], host) == 0))) {
            authInfo.name = fields[2];
            authInfo.namelen = (int)lens[2];
            authInfo.data = fields[3];
            authInfo.datalen = (int)lens[3];
            free(fields[0]);
            free(fields[1]);
            fclose(f);
            return 1;
        }
        for (int i = 0; i < 4; i++)
            free(fields[i]);
        if (!ok)
            break;
    }
    fclose(f);
    return 0;
}

static int connectDisplay(int forSurfaces);

static int ensureConnected(void) {
    return connectDisplay(0);
}

// a process that denied itself window server connections (Chromium's GPU process) still shares surfaces with
// CAContext, as on macOS, where that goes to the render server
static int connectDisplay(int forSurfaces) {
    const char *display = getenv("DISPLAY");
    bool (*denied)(void) = (bool (*)(void))dlsym(RTLD_DEFAULT, "_CGSWindowServerConnectionsDenied");

    pthread_mutex_lock(&connectLock);
    if (ws.connected || ws.failed) {
        int ok = ws.connected;

        pthread_mutex_unlock(&connectLock);
        return ok;
    }
    // CGSSetDenyWindowServerConnections(true) was called: this process has no window server, as on macOS
    if (display == NULL) {
        ws.failed = 1;
        pthread_mutex_unlock(&connectLock);
        return 0;
    }
    if (!forSurfaces && denied != NULL && denied()) {
        pthread_mutex_unlock(&connectLock);
        return 0;
    }
    int haveAuth = authLoad(display);
    int screenNumber = 0;

    for (int attempt = 0; attempt < 40; attempt++) {
        ws.conn = xcb_connect_to_display_with_auth_info(display, haveAuth ? &authInfo : NULL, &screenNumber);
        if (ws.conn != NULL && xcb_connection_has_error(ws.conn) == 0)
            break;
        if (ws.conn != NULL)
            xcb_disconnect(ws.conn);
        ws.conn = NULL;
        usleep(50000);
    }
    if (ws.conn == NULL) {
        fprintf(stderr, "WindowServer: cannot open the X display %s\n", display);
        ws.failed = 1;
        pthread_mutex_unlock(&connectLock);
        return 0;
    }

    const xcb_setup_t *setup = xcb_get_setup(ws.conn);
    xcb_screen_iterator_t it = xcb_setup_roots_iterator(setup);

    for (int i = 0; i < screenNumber && it.rem > 0; i++)
        xcb_screen_next(&it);
    ws.screenNumber = screenNumber;
    ws.screen = it.data;
    for (xcb_depth_iterator_t di = xcb_screen_allowed_depths_iterator(ws.screen); di.rem > 0 && ws.argbVisual == 0; xcb_depth_next(&di)) {
        if (di.data->depth != 32)
            continue;
        for (xcb_visualtype_iterator_t vi = xcb_depth_visuals_iterator(di.data); vi.rem > 0; xcb_visualtype_next(&vi))
            if (vi.data->_class == XCB_VISUAL_CLASS_TRUE_COLOR && vi.data->red_mask == 0xff0000 &&
                vi.data->green_mask == 0xff00 && vi.data->blue_mask == 0xff) {
                ws.argbVisual = vi.data->visual_id;
                break;
            }
    }
    ws.root = ws.screen->root;
    ws.depth = ws.screen->root_depth;
    if (ws.depth != 24 && ws.depth != 32) {
        fprintf(stderr, "WindowServer: the X screen is %d bits deep, 24 is needed\n", ws.depth);
        xcb_disconnect(ws.conn);
        ws.failed = 1;
        pthread_mutex_unlock(&connectLock);
        return 0;
    }

    xcb_intern_atom_cookie_t cookies[sizeof(atomNames) / sizeof(atomNames[0])];
    xcb_atom_t *atoms = (xcb_atom_t *)&A;

    for (size_t i = 0; i < sizeof(atomNames) / sizeof(atomNames[0]); i++)
        cookies[i] = xcb_intern_atom(ws.conn, 0, (uint16_t)strlen(atomNames[i]), atomNames[i]);
    for (size_t i = 0; i < sizeof(atomNames) / sizeof(atomNames[0]); i++) {
        xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(ws.conn, cookies[i], NULL);

        atoms[i] = r != NULL ? r->atom : XCB_NONE;
        free(r);
    }
    A.atomAtom = XCB_ATOM_ATOM;
    A.stringAtom = XCB_ATOM_STRING;

    ws.gc = xcb_generate_id(ws.conn);
    {
        uint32_t v[1] = { 0 };

        xcb_create_gc(ws.conn, ws.gc, ws.root, XCB_GC_GRAPHICS_EXPOSURES, v);
    }

    // the keymap and the state the server keeps, so keys follow the user's layout
    {
        uint8_t first = 0;

        if (xkb_x11_setup_xkb_extension(ws.conn, 1, 0, XKB_X11_SETUP_XKB_EXTENSION_NO_FLAGS, NULL, NULL, &first, NULL)) {
            uint16_t events = XCB_XKB_EVENT_TYPE_NEW_KEYBOARD_NOTIFY | XCB_XKB_EVENT_TYPE_MAP_NOTIFY;

            ws.xkbFirstEvent = first;
            xcb_xkb_select_events(ws.conn, XCB_XKB_ID_USE_CORE_KBD, events, 0, events, 0, 0, NULL);
            // a held key repeats as presses alone, without releases between
            free(xcb_xkb_per_client_flags_reply(ws.conn,
                xcb_xkb_per_client_flags(ws.conn, XCB_XKB_ID_USE_CORE_KBD, XCB_XKB_PER_CLIENT_FLAG_DETECTABLE_AUTO_REPEAT,
                                         XCB_XKB_PER_CLIENT_FLAG_DETECTABLE_AUTO_REPEAT, 0, 0, 0), NULL));
            keymapLoad();
        } else {
            fprintf(stderr, "WindowServer: the X server has no XKB, keys will not carry text\n");
        }
    }

    // the hidden window the clipboard works through
    sel.window = xcb_generate_id(ws.conn);
    {
        uint32_t v[1] = { XCB_EVENT_MASK_PROPERTY_CHANGE };

        xcb_create_window(ws.conn, XCB_COPY_FROM_PARENT, sel.window, ws.root, -10, -10, 1, 1, 0,
                          XCB_WINDOW_CLASS_INPUT_ONLY, XCB_COPY_FROM_PARENT, XCB_CW_EVENT_MASK, v);
    }
    {
        const xcb_query_extension_reply_t *x = xcb_get_extension_data(ws.conn, &xcb_xfixes_id);

        if (x != NULL && x->present) {
            xcb_xfixes_query_version_reply_t *v = xcb_xfixes_query_version_reply(ws.conn, xcb_xfixes_query_version(ws.conn, 2, 0), NULL);

            if (v != NULL) {
                ws.haveXfixes = 1;
                // regions came with version 2
                ws.haveXfixesRegions = v->major_version >= 2;
                ws.xfixesFirstEvent = x->first_event;
                xcb_xfixes_select_selection_input(ws.conn, sel.window, A.clipboard, XCB_XFIXES_SELECTION_EVENT_MASK_SET_SELECTION_OWNER);
            }
            free(v);
        }
    }
    {
        const xcb_query_extension_reply_t *x = xcb_get_extension_data(ws.conn, &xcb_render_id);

        if (x != NULL && x->present) {
            xcb_render_query_pict_formats_reply_t *r = xcb_render_query_pict_formats_reply(ws.conn, xcb_render_query_pict_formats(ws.conn), NULL);

            if (r != NULL) {
                xcb_render_pictforminfo_iterator_t pi = xcb_render_query_pict_formats_formats_iterator(r);

                for (; pi.rem > 0; xcb_render_pictforminfo_next(&pi)) {
                    xcb_render_pictforminfo_t *f = pi.data;

                    if (f->depth == 32 && f->direct.alpha_mask == 0xff && f->direct.alpha_shift == 24 &&
                        f->direct.red_mask == 0xff && f->direct.red_shift == 16) {
                        ws.argbFormat = f->id;
                        ws.haveRender = 1;
                        break;
                    }
                }
            }
            free(r);
        }
    }

    {
        const xcb_query_extension_reply_t *x = xcb_get_extension_data(ws.conn, &xcb_shm_id);

        // fd passing needs SHM 1.2, PD_X11_NOSHM=1 keeps put_image for comparison
        if (x != NULL && x->present && getenv("PD_X11_NOSHM") == NULL) {
            xcb_shm_query_version_reply_t *v = xcb_shm_query_version_reply(ws.conn, xcb_shm_query_version(ws.conn), NULL);

            ws.haveShm = v != NULL && (v->major_version > 1 || (v->major_version == 1 && v->minor_version >= 2));
            free(v);
        }
    }
    // DRI3 and Present take a window's GPU buffer without a copy through this process, PD_X11_NODMABUF=1 keeps the shm path
    {
        const xcb_query_extension_reply_t *d3 = xcb_get_extension_data(ws.conn, &xcb_dri3_id);
        const xcb_query_extension_reply_t *pr = xcb_get_extension_data(ws.conn, &xcb_present_id);

        if (d3 != NULL && d3->present && pr != NULL && pr->present && getenv("PD_X11_NODMABUF") == NULL) {
            xcb_dri3_query_version_reply_t *v3 = xcb_dri3_query_version_reply(ws.conn, xcb_dri3_query_version(ws.conn, 1, 0), NULL);
            xcb_present_query_version_reply_t *vp = xcb_present_query_version_reply(ws.conn, xcb_present_query_version(ws.conn, 1, 0), NULL);

            ws.haveDmabuf = v3 != NULL && vp != NULL;
            free(v3);
            free(vp);
        }
    }
    // windows made before AppKit names a cursor show the arrow, not the root's
    cursor.current = cursorGlyph(68);

    // a screen without a window manager has the focus follow the pointer
    {
        xcb_get_input_focus_reply_t *f = xcb_get_input_focus_reply(ws.conn, xcb_get_input_focus(ws.conn), NULL);

        pointerFocus = f == NULL || f->focus <= 1;
        free(f);
    }
    {
        // substructure notify shows another app's desktop picture appearing under the bars
        uint32_t v[1] = { XCB_EVENT_MASK_STRUCTURE_NOTIFY | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY | XCB_EVENT_MASK_PROPERTY_CHANGE };

        xcb_change_window_attributes(ws.conn, ws.root, XCB_CW_EVENT_MASK, v);
    }
    xcb_flush(ws.conn);
    {
        const xcb_query_extension_reply_t *x = xcb_get_extension_data(ws.conn, &xcb_randr_id);

        if (x != NULL && x->present) {
            xcb_randr_query_version_reply_t *v = xcb_randr_query_version_reply(ws.conn, xcb_randr_query_version(ws.conn, 1, 5), NULL);

            ws.haveRandr = v != NULL && (v->major_version > 1 || v->minor_version >= 5);
            ws.randrFirstEvent = x->first_event;
            free(v);
            if (ws.haveRandr)
                xcb_randr_select_input(ws.conn, ws.root, XCB_RANDR_NOTIFY_MASK_SCREEN_CHANGE);
        }
    }
    {
        const xcb_query_extension_reply_t *x = xcb_get_extension_data(ws.conn, &xcb_xinerama_id);

        if (x != NULL && x->present) {
            xcb_xinerama_is_active_reply_t *a = xcb_xinerama_is_active_reply(ws.conn, xcb_xinerama_is_active(ws.conn), NULL);

            ws.haveXinerama = a != NULL && a->state;
            free(a);
        }
    }
    {
        xcb_get_geometry_reply_t *g = xcb_get_geometry_reply(ws.conn, xcb_get_geometry(ws.conn, ws.root), NULL);

        if (g != NULL) {
            ws.rootW = g->width;
            ws.rootH = g->height;
            screenRefresh();
        }
        free(g);
    }
    usableAreaRead();
    if (trace())
        fprintf(stderr, "WindowServer: x11 %s screen %dx%d depth %d, keymap %s, focus %s\n", display, ws.screenW, ws.screenH,
                ws.depth, ws.xkbState != NULL ? "yes" : "no", pointerFocus ? "follows the pointer" : "by window manager");

    ws.connected = 1;
    ws.running = 1;
    pthread_create(&ws.thread, NULL, eventThreadMain, NULL);
    pthread_mutex_unlock(&connectLock);
    return 1;
}

int _windowServerConnect(void) {
    return ensureConnected();
}

// the display layer asks for a geometry before AppKit builds NSDisplay
static void discoverDisplay(void) {
    if (!ws.connected && getenv("DISPLAY") != NULL)
        ensureConnected();
}

__attribute__((constructor)) static void registerDiscoverer(void) {
    if (wsX11Selected())
        CGDirectDisplaySetDiscoverer(discoverDisplay);
}

int _windowServerReceiveMessage(PortMessage *msg) {
    if (msg == NULL || !ws.connected)
        return 0;

    pthread_mutex_lock(&ws.queueLock);
    while (ws.queueHead == ws.queueTail && ws.running)
        pthread_cond_wait(&ws.queueReady, &ws.queueLock);
    if (ws.queueHead == ws.queueTail) {
        pthread_mutex_unlock(&ws.queueLock);
        return 0;
    }

    struct mach_event event = ws.queue[ws.queueHead];

    ws.queueHead = (ws.queueHead + 1) % (unsigned)(sizeof(ws.queue) / sizeof(ws.queue[0]));
    pthread_mutex_unlock(&ws.queueLock);

    memset(msg, 0, sizeof(*msg));
    msg->header.msgh_id = MSG_ID_INLINE;
    msg->code = CODE_INPUT_EVENT;
    msg->len = (int)sizeof(event);
    msg->pid = (int)getpid();
    memcpy(msg->data, &event, sizeof(event));
    return 1;
}

// ---- interactive move and resize ----

// the pointer button is held down in AppKit's tracking, the window manager takes the grab over and the release never comes here
static void releaseHeldButtons(struct wsWindow *window) {
    struct mach_event event = { 0 };
    int held[3] = { leftButtonDown, rightButtonDown, otherButtonDown };
    int ups[3] = { WS_LEFT_MOUSE_UP, WS_RIGHT_MOUSE_UP, WS_OTHER_MOUSE_UP };

    event.windowID = window->windowID;
    event.x = lastPointerX;
    event.y = window->h - lastPointerY;
    for (int i = 0; i < 3; i++) {
        if (!held[i])
            continue;
        event.code = ups[i];
        queuePush(&event);
    }
    leftButtonDown = rightButtonDown = otherButtonDown = 0;
}

// direction is a _NET_WM_MOVERESIZE value
static kern_return_t windowMoveResize(int windowID, int direction) {
    struct wsWindow *window = windowForID(windowID);
    xcb_client_message_event_t ev = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .type = A.netMoveResize };

    if (window == NULL || window->xwin == 0 || window->overrideRedirect || ws.lastButton == 0)
        return KERN_FAILURE;
    ev.window = window->xwin;
    ev.data.data32[0] = (uint32_t)ws.lastRootX;
    ev.data.data32[1] = (uint32_t)ws.lastRootY;
    ev.data.data32[2] = (uint32_t)direction;
    ev.data.data32[3] = (uint32_t)ws.lastButton;
    ev.data.data32[4] = 1;
    // the manager grabs the pointer, ours must go first
    xcb_ungrab_pointer(ws.conn, XCB_CURRENT_TIME);
    xcb_send_event(ws.conn, 0, ws.root, XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY, (const char *)&ev);
    xcb_flush(ws.conn);
    releaseHeldButtons(window);
    ws.lastButton = 0;
    return KERN_SUCCESS;
}

static int moveResizeDirection(int edges) {
    switch (edges) {
    case kWSResizeTopLeft: return 0;
    case kWSResizeTop: return 1;
    case kWSResizeTopRight: return 2;
    case kWSResizeRight: return 3;
    case kWSResizeBottomRight: return 4;
    case kWSResizeBottom: return 5;
    case kWSResizeBottomLeft: return 6;
    case kWSResizeLeft: return 7;
    }
    return -1;
}

// ---- RPC ----

kern_return_t _windowServerRPC(void *data, size_t len, void *reply, int *replyLen) {
    kern_return_t result = KERN_SUCCESS;

    if (data == NULL || len < sizeof(struct wsRPCBase))
        return KERN_INVALID_ARGUMENT;

    struct wsRPCBase *base = (struct wsRPCBase *)data;

    if (base->code == kWSWindowCreate || base->code == kWSWindowModifyState) {
        if (!ensureConnected())
            return KERN_FAILURE;
    } else if (!ws.connected && base->code != kCGGetLastMouseDelta && base->code != kWSGetWindowInfo &&
               base->code != kWSGetUsableArea && base->code != kCGGetMouseLocation) {
        return KERN_SUCCESS;
    }
    pthread_mutex_lock(&ws.lock);
    if (trace() && base->code != kWSGetWindowInfo && base->code != kCGGetMouseLocation && base->code != kCGGetLastMouseDelta)
        fprintf(stderr, "WindowServer: x11 rpc %u window %d\n", base->code, ((struct wsRPCWindow *)data)->windowID);
    switch (base->code) {
    case kWSWindowCreate:
        result = windowCreate((struct wsRPCWindow *)data);
        break;

    case kWSWindowDestroy:
        result = windowDestroy((struct wsRPCWindow *)data);
        break;

    case kWSWindowModifyState:
        result = windowModifyState((struct wsRPCWindow *)data);
        break;

    case kWSWindowFlush: {
        struct wsRPCWindow *msg = (struct wsRPCWindow *)data;
        struct wsWindow *window = windowForID(msg->windowID);

        if (window == NULL || window->pixels == NULL)
            break;
        // the X window exists from the first flush, an unmapped one gets no pixels until it is shown
        if (!windowEnsureRole(window))
            break;
        if (window->state == MINIMIZED || window->state == HIDDEN)
            break;
        if (msg->damageValid && (msg->damageW <= 0 || msg->damageH <= 0) && window->shown)
            break;
        if (msg->damageValid && window->shown)
            windowPresentDamage(window, msg->damageX, msg->damageY, msg->damageW, msg->damageH);
        else
            windowPresent(window);
        xcb_flush(ws.conn);
        break;
    }

    // without a compositor the blur goes into the backdrop a translucent popup is blended over
    case kWSWindowSetBlur: {
        struct wsRPCSimple *msg = (struct wsRPCSimple *)data;
        struct wsWindow *window = windowForID(msg->val1);

        if (window == NULL) {
            result = KERN_FAILURE;
            break;
        }
        if (window->blurOn != (int)msg->val2) {
            window->blurOn = (int)msg->val2, window->blurRadius = (int)msg->val4;
            windowRefreshBackdrop(window);
            xcb_flush(ws.conn);
        }
        break;
    }

    // a click-through window is left solid
    case kWSWindowSetIgnoresMouse:
        if (windowForID(((struct wsRPCSimple *)data)->val1) == NULL)
            result = KERN_FAILURE;
        break;

    case kWSWindowSetAlpha: {
        if (len < sizeof(struct wsRPCWindowAlpha)) {
            result = KERN_INVALID_ARGUMENT;
            break;
        }
        const struct wsRPCWindowAlpha *msg = data;
        struct wsWindow *window = windowForID(msg->windowID);

        if (window == NULL) {
            result = KERN_FAILURE;
            break;
        }
        window->opacity = msg->multiplier;
        if (window->xwin != XCB_NONE) {
            windowSetOpacity(window);
            xcb_flush(ws.conn);
        }
        break;
    }

    case kWSWindowMove:
        result = windowMoveResize(((struct wsRPCSimple *)data)->val1, 8);
        break;

    case kWSWindowResize: {
        struct wsRPCSimple *msg = (struct wsRPCSimple *)data;
        int direction = moveResizeDirection(msg->val2);

        result = direction < 0 ? KERN_FAILURE : windowMoveResize(msg->val1, direction);
        break;
    }

    case kCGGetLastMouseDelta:
    case kWSGetWindowInfo: {
        if (reply == NULL || replyLen == NULL || (size_t)*replyLen < sizeof(struct wsRPCWindow) ||
            len < sizeof(struct wsRPCWindow)) {
            result = KERN_INVALID_ARGUMENT;
            break;
        }
        struct wsRPCWindow *in = (struct wsRPCWindow *)data;
        struct wsRPCWindow *out = (struct wsRPCWindow *)reply;
        int wanted = in->windowID != 0 ? in->windowID : ws.activeAppWindowID;
        struct wsWindow *window = wanted != 0 ? windowForID(wanted) : NULL;

        memset(out, 0, sizeof(*out));
        out->base.code = kWSGetWindowInfo;
        out->base.len = sizeof(*out) - sizeof(struct wsRPCBase);
        if (window != NULL) {
            out->windowID = window->windowID;
            out->x = window->x;
            out->y = window->y;
            out->w = window->w;
            out->h = window->h;
            out->state = window->state;
            out->level = window->level;
            strncpy(out->title, window->title, sizeof(out->title) - 1);
        }
        *replyLen = sizeof(struct wsRPCWindow);
        break;
    }

    case kWSGetUsableArea: {
        if (reply == NULL || replyLen == NULL || (size_t)*replyLen < sizeof(struct wsRPCSimple)) {
            result = KERN_INVALID_ARGUMENT;
            break;
        }
        struct wsRPCSimple *out = (struct wsRPCSimple *)reply;

        memset(out, 0, sizeof(*out));
        out->base.code = kWSGetUsableArea;
        out->base.len = sizeof(*out) - sizeof(struct wsRPCBase);
        if (ensureConnected() && ws.usableW > 0 && ws.screenH > 0) {
            out->val1 = ws.usableX;
            out->val2 = ws.screenH - ws.usableY - ws.usableH;
            out->val3 = ws.usableW;
            out->val4 = ws.usableH;
        }
        *replyLen = sizeof(struct wsRPCSimple);
        break;
    }

    case kCGGetMouseLocation: {
        if (reply == NULL || replyLen == NULL || (size_t)*replyLen < sizeof(struct wsRPCSimple)) {
            result = KERN_INVALID_ARGUMENT;
            break;
        }
        struct wsRPCSimple *out = (struct wsRPCSimple *)reply;

        if (ws.connected) {
            xcb_query_pointer_reply_t *p = xcb_query_pointer_reply(ws.conn, xcb_query_pointer(ws.conn, ws.root), NULL);

            if (p != NULL) {
                ws.lastMouseX = p->root_x - ws.originX;
                ws.lastMouseY = ws.screenH - (p->root_y - ws.originY);
                free(p);
            }
        }
        out->val1 = ws.lastMouseX;
        out->val2 = ws.lastMouseY;
        *replyLen = sizeof(struct wsRPCSimple);
        break;
    }

    // there is no pointer lock on X11 and no confinement either
    case kCGAssociateMouseAndMouseCursorPosition:
        result = KERN_FAILURE;
        break;

    case kWSWindowSetConfinement:
        break;

    // screen coordinates from the top left
    case kCGWarpMouseCursorPosition: {
        struct wsRPCSimple *msg = (struct wsRPCSimple *)data;

        xcb_warp_pointer(ws.conn, XCB_NONE, ws.root, 0, 0, 0, 0, (int16_t)(ws.originX + msg->val1), (int16_t)(ws.originY + msg->val2));
        xcb_flush(ws.conn);
        break;
    }

    default:
        fprintf(stderr, "WindowServer: unhandled RPC code %u\n", base->code);
        result = KERN_INVALID_ARGUMENT;
        break;
    }
    pthread_mutex_unlock(&ws.lock);
    return result;
}

// asks the window manager to bring the window forward
int _windowServerActivateWindow(int windowID) {
    struct wsWindow *window;
    int ok = 0;

    if (!ensureConnected())
        return 0;
    pthread_mutex_lock(&ws.lock);
    window = windowForID(windowID);
    if (window != NULL && window->xwin != 0 && !window->overrideRedirect) {
        xcb_client_message_event_t ev = { .response_type = XCB_CLIENT_MESSAGE, .format = 32, .window = window->xwin,
                                          .type = A.netActiveWindow };

        ev.data.data32[0] = 1;
        xcb_send_event(ws.conn, 0, ws.root, XCB_EVENT_MASK_SUBSTRUCTURE_REDIRECT | XCB_EVENT_MASK_SUBSTRUCTURE_NOTIFY, (const char *)&ev);
        xcb_flush(ws.conn);
        ok = 1;
    }
    pthread_mutex_unlock(&ws.lock);
    return ok;
}

// ---- what X11 has no counterpart for ---

void *_windowServerWaylandDisplay(void) { return NULL; }
void *_windowServerCreateSubsurface(int windowID, int x, int y, void **subsurfaceOut) {
    if (subsurfaceOut != NULL)
        *subsurfaceOut = NULL;
    return NULL;
}

// metal: a CAMetalLayer on an X display presents into a child X window of its window, which the layer's frame
// positions. The window is the client's own, so Vulkan's xcb surface on this connection and window is a DRI3 present
void *_windowServerX11Connection(void) {
    return ensureConnected() ? ws.conn : NULL;
}

// the child X window for a metal layer: made now when the window has its X window, else when it gets one
static void makeChild(xcb_window_t parent, int windowID, xcb_window_t child, int x, int y, int width, int height) {
    // no background and no events: the window under it takes the input, nothing is painted over the frames
    uint32_t values[2] = { XCB_BACK_PIXMAP_NONE, 0 };

    xcb_create_window(ws.conn, XCB_COPY_FROM_PARENT, child, parent, (int16_t)x, (int16_t)y, (uint16_t)width, (uint16_t)height,
                      0, XCB_WINDOW_CLASS_INPUT_OUTPUT, XCB_COPY_FROM_PARENT, XCB_CW_BACK_PIXMAP | XCB_CW_EVENT_MASK, values);
    if (parent != ws.root)
        xcb_map_window(ws.conn, child);
    if (trace())
        fprintf(stderr, "WindowServer: x11 metal child 0x%x of window %d at %d,%d %dx%d\n", child, windowID, x, y, width, height);
}

// a child asked for before its window has an X window exists under the root, so a Vulkan surface can be made on it
// at once, and moves into the window when that is made
static void makePendingChildren(struct wsWindow *window) {
    for (int i = 0; i < window->pendingChildren; i++) {
        xcb_reparent_window(ws.conn, window->pendingChild[i].id, window->xwin, (int16_t)window->pendingChild[i].x,
                            (int16_t)window->pendingChild[i].y);
        xcb_map_window(ws.conn, window->pendingChild[i].id);
    }
    window->pendingChildren = 0;
}

// a child still waiting for its window, whichever window that is
static int pendingChildSlot(xcb_window_t child, struct wsWindow **window) {
    for (struct wsWindow *w = ws.windows; w != NULL; w = w->next)
        for (int i = 0; i < w->pendingChildren; i++)
            if (w->pendingChild[i].id == child) {
                *window = w;
                return i;
            }
    return -1;
}

unsigned long _windowServerX11CreateChild(int windowID, int x, int y, int width, int height) {
    struct wsWindow *window;
    xcb_window_t child = 0;

    if (!ensureConnected() || width <= 0 || height <= 0)
        return 0;
    pthread_mutex_lock(&ws.lock);
    if ((window = windowForID(windowID)) == NULL) {
        if (trace())
            fprintf(stderr, "WindowServer: x11 metal child: no window %d\n", windowID);
    } else if (window->xwin != 0) {
        child = xcb_generate_id(ws.conn);
        makeChild(window->xwin, windowID, child, x, y, width, height);
        xcb_flush(ws.conn);
    } else if (window->pendingChildren < 4) {
        child = xcb_generate_id(ws.conn);
        makeChild(ws.root, windowID, child, 0, 0, width, height);
        xcb_flush(ws.conn);
        window->pendingChild[window->pendingChildren].id = child;
        window->pendingChild[window->pendingChildren].x = x, window->pendingChild[window->pendingChildren].y = y;
        window->pendingChild[window->pendingChildren].w = width, window->pendingChild[window->pendingChildren].h = height;
        window->pendingChildren++;
    }
    pthread_mutex_unlock(&ws.lock);
    return child;
}

void _windowServerX11ResizeChild(unsigned long child, int width, int height) {
    uint32_t values[2] = { (uint32_t)width, (uint32_t)height };
    struct wsWindow *owner;
    int slot;

    if (child == 0 || width <= 0 || height <= 0 || !ensureConnected())
        return;
    if (trace())
        fprintf(stderr, "WindowServer: x11 metal child resize waits for the lock\n");
    pthread_mutex_lock(&ws.lock);
    if ((slot = pendingChildSlot((xcb_window_t)child, &owner)) >= 0) {
        owner->pendingChild[slot].w = width, owner->pendingChild[slot].h = height;
    }
    xcb_configure_window(ws.conn, (xcb_window_t)child, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, values);
    xcb_flush(ws.conn);
    pthread_mutex_unlock(&ws.lock);
    if (trace())
        fprintf(stderr, "WindowServer: x11 metal child resize done\n");
    
}

// across processes (CAContext / CALayerHost): a surface is an unmapped X window of the exporting client, its handle
// is the XID, and the host reparents it into its own window. X windows are shared by every client of the server
#define MAX_IMPORTED 16
static xcb_window_t imported[MAX_IMPORTED];

void *_windowServerCreateSurface(void) {
    uint32_t values[2] = { XCB_BACK_PIXMAP_NONE, 1 };
    xcb_window_t w;

    if (!connectDisplay(1))
        return NULL;
    pthread_mutex_lock(&ws.lock);
    w = xcb_generate_id(ws.conn);
    xcb_create_window(ws.conn, XCB_COPY_FROM_PARENT, w, ws.root, 0, 0, 1, 1, 0, XCB_WINDOW_CLASS_INPUT_OUTPUT,
                      XCB_COPY_FROM_PARENT, XCB_CW_BACK_PIXMAP | XCB_CW_OVERRIDE_REDIRECT, values);
    xcb_flush(ws.conn);
    pthread_mutex_unlock(&ws.lock);
    if (trace())
        fprintf(stderr, "WindowServer: x11 surface 0x%x\n", w);
    return (void *)(uintptr_t)w;
}

uint32_t _windowServerExportSurface(void *surface) {
    return (uint32_t)(uintptr_t)surface;
}

static void *reparentInto(int windowID, xcb_window_t child, int x, int y) {
    struct wsWindow *window;
    void *result = NULL;

    if (child == 0 || !ensureConnected())
        return NULL;
    pthread_mutex_lock(&ws.lock);
    if ((window = windowForID(windowID)) != NULL && window->xwin != 0) {
        xcb_reparent_window(ws.conn, child, window->xwin, (int16_t)x, (int16_t)y);
        xcb_map_window(ws.conn, child);
        xcb_flush(ws.conn);
        result = (void *)(uintptr_t)child;
    }
    pthread_mutex_unlock(&ws.lock);
    if (trace())
        fprintf(stderr, "WindowServer: x11 surface 0x%x into window %d at %d,%d -> %p\n", child, windowID, x, y, result);
    return result;
}

void *_windowServerAttachSubsurface(int windowID, void *surface, int x, int y) {
    return reparentInto(windowID, (xcb_window_t)(uintptr_t)surface, x, y);
}

void *_windowServerImportSubsurface(int windowID, uint32_t handle, int x, int y) {
    void *sub = reparentInto(windowID, (xcb_window_t)handle, x, y);

    if (sub != NULL)
        for (int i = 0; i < MAX_IMPORTED; i++)
            if (imported[i] == 0) {
                imported[i] = (xcb_window_t)handle;
                break;
            }
    return sub;
}

// an imported surface is another client's window: the host gives it back to the root instead of destroying it
static int takeImported(xcb_window_t w) {
    for (int i = 0; i < MAX_IMPORTED; i++)
        if (imported[i] == w) {
            imported[i] = 0;
            return 1;
        }
    return 0;
}

void _windowServerMoveSubsurface(int windowID, void *subsurface, int x, int y) {
    uint32_t values[2] = { (uint32_t)x, (uint32_t)y };
    struct wsWindow *owner;
    int slot;

    if (subsurface == NULL || !ensureConnected())
        return;
    if (trace())
        fprintf(stderr, "WindowServer: x11 metal child move waits for the lock\n");
    pthread_mutex_lock(&ws.lock);
    if ((slot = pendingChildSlot((xcb_window_t)(uintptr_t)subsurface, &owner)) >= 0) {
        owner->pendingChild[slot].x = x, owner->pendingChild[slot].y = y;
    } else {
        xcb_configure_window(ws.conn, (xcb_window_t)(uintptr_t)subsurface, XCB_CONFIG_WINDOW_X | XCB_CONFIG_WINDOW_Y, values);
        xcb_flush(ws.conn);
    }
    pthread_mutex_unlock(&ws.lock);
    if (trace())
        fprintf(stderr, "WindowServer: x11 metal child move done\n");
    
}

void _windowServerDestroySubsurface(void *surface, void *subsurface) {
    xcb_window_t child = (xcb_window_t)(uintptr_t)(subsurface != NULL ? subsurface : surface);
    struct wsWindow *owner;
    int slot;

    if (child == 0 || !ensureConnected())
        return;
    pthread_mutex_lock(&ws.lock);
    if ((slot = pendingChildSlot(child, &owner)) >= 0)
        owner->pendingChild[slot] = owner->pendingChild[--owner->pendingChildren];
    if (takeImported(child)) {
        xcb_unmap_window(ws.conn, child);
        xcb_reparent_window(ws.conn, child, ws.root, 0, 0);
    } else
        xcb_destroy_window(ws.conn, child);
    xcb_flush(ws.conn);
    pthread_mutex_unlock(&ws.lock);
}
// a context's frames as pixels, kept in a pixmap that is its surface window's background, so the frame shows when
// the host maps the window and after every expose. The window takes each frame's size
struct x11FramePresenter {
    xcb_window_t window;
    xcb_pixmap_t pixmap;
    xcb_gcontext_t gc;
    uint8_t depth;
    int width, height;
};

void *_windowServerCreateFramePresenter(void *surface) {
    struct x11FramePresenter *p = NULL;
    xcb_get_geometry_reply_t *geo;

    if (surface == NULL || !connectDisplay(1))
        return NULL;
    pthread_mutex_lock(&ws.lock);
    geo = xcb_get_geometry_reply(ws.conn, xcb_get_geometry(ws.conn, (xcb_window_t)(uintptr_t)surface), NULL);
    // BGRA rows go to the server as they are, which needs a 24 or 32 bit visual
    if (geo != NULL && (geo->depth == 24 || geo->depth == 32) && (p = calloc(1, sizeof(*p))) != NULL) {
        p->window = (xcb_window_t)(uintptr_t)surface;
        p->depth = geo->depth;
        p->width = geo->width, p->height = geo->height;
        p->gc = xcb_generate_id(ws.conn);
        xcb_create_gc(ws.conn, p->gc, p->window, 0, NULL);
        xcb_flush(ws.conn);
    }
    pthread_mutex_unlock(&ws.lock);
    free(geo);
    if (trace())
        fprintf(stderr, "WindowServer: x11 frame presenter for surface %p -> %p\n", surface, (void *)p);
    return p;
}

void *_windowServerAcquireFrame(void *presenter, int width, int height, int *pitch) { return NULL; }
int _windowServerCommitFrame(void *presenter, void *pixels, int width, int height) { return 0; }
void _windowServerCancelFrame(void *presenter, void *pixels) {}

int _windowServerPresentFrame(void *presenter, const void *pixels, int width, int height, int pitch) {
    struct x11FramePresenter *p = presenter;
    size_t rowBytes = (size_t)width * 4, max;
    uint8_t *packed = NULL;
    int rows;

    if (p == NULL || pixels == NULL || width <= 0 || height <= 0 || pitch < (int)rowBytes)
        return -1;
    pthread_mutex_lock(&ws.lock);
    if (p->pixmap == XCB_NONE || width != p->width || height != p->height) {
        uint32_t size[2] = { (uint32_t)width, (uint32_t)height };

        if (p->pixmap != XCB_NONE)
            xcb_free_pixmap(ws.conn, p->pixmap);
        p->pixmap = xcb_generate_id(ws.conn);
        xcb_create_pixmap(ws.conn, p->depth, p->pixmap, p->window, (uint16_t)width, (uint16_t)height);
        xcb_configure_window(ws.conn, p->window, XCB_CONFIG_WINDOW_WIDTH | XCB_CONFIG_WINDOW_HEIGHT, size);
        p->width = width, p->height = height;
    }
    // in strips that each fit one request
    max = (size_t)xcb_get_maximum_request_length(ws.conn) * 4 - 64;
    rows = (int)(max / rowBytes);
    if (rows < 1)
        rows = 1;
    if (rows > height)
        rows = height;
    if ((size_t)pitch != rowBytes && (packed = malloc(rowBytes * (size_t)rows)) == NULL) {
        pthread_mutex_unlock(&ws.lock);
        return -1;
    }
    for (int y = 0; y < height; y += rows) {
        int n = height - y < rows ? height - y : rows;
        const uint8_t *src = (const uint8_t *)pixels + (size_t)y * (size_t)pitch;

        if (packed != NULL) {
            for (int r = 0; r < n; r++)
                memcpy(packed + (size_t)r * rowBytes, src + (size_t)r * (size_t)pitch, rowBytes);
            src = packed;
        }
        xcb_put_image(ws.conn, XCB_IMAGE_FORMAT_Z_PIXMAP, p->pixmap, p->gc, (uint16_t)width, (uint16_t)n, 0, (int16_t)y,
                      0, p->depth, (uint32_t)(rowBytes * (size_t)n), src);
    }
    xcb_change_window_attributes(ws.conn, p->window, XCB_CW_BACK_PIXMAP, &p->pixmap);
    xcb_clear_area(ws.conn, 0, p->window, 0, 0, 0, 0);
    xcb_flush(ws.conn);
    pthread_mutex_unlock(&ws.lock);
    free(packed);
    return 0;
}

void _windowServerDestroyFramePresenter(void *presenter) {
    struct x11FramePresenter *p = presenter;

    if (p == NULL)
        return;
    pthread_mutex_lock(&ws.lock);
    xcb_free_gc(ws.conn, p->gc);
    if (p->pixmap != XCB_NONE)
        xcb_free_pixmap(ws.conn, p->pixmap);
    xcb_flush(ws.conn);
    pthread_mutex_unlock(&ws.lock);
    free(p);
}

int _windowServerDragStart(int windowID, const char *const *mimeTypes, int count, uint32_t actions, const void *argb,
                           int width, int height, int hotX, int hotY, WSSelectionSendHandler handler) { return 0; }
int _windowServerDragState(uint32_t *actionOut) {
    if (actionOut != NULL)
        *actionOut = 0;
    return WS_DRAG_NONE;
}
void _windowServerDragEnd(void) {}
int _windowServerCopyDragMimeTypes(char ***mimeTypesOut, uint32_t *sourceActionsOut) {
    *mimeTypesOut = NULL;
    if (sourceActionsOut != NULL)
        *sourceActionsOut = 0;
    return 0;
}
void _windowServerDragAccept(const char *mimeType, uint32_t actions, uint32_t preferred) {}
uint32_t _windowServerDragAction(void) { return 0; }
void *_windowServerReadDrag(const char *mimeType, size_t *lengthOut) {
    *lengthOut = 0;
    return NULL;
}
void _windowServerDragFinish(void) {}
