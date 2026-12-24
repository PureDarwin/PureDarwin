// CAContext.m - CAContext exports a layer's surface, CALayerHost shows one as a subsurface where its view sits.
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <QuartzCore/CAContext.h>
#import <QuartzCore/CAContext-Private.h>
#import <QuartzCore/CAMetalLayer.h>
#import <QuartzCore/CAMetalLayer-Private.h>
#import <QuartzCore/CALayerContext.h>
#import <CoreGraphics/CoreGraphics.h>
#import <OpenGL/OpenGL.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

NSString *const kCAContextCIFilterBehavior = @"kCAContextCIFilterBehavior";

// PD_CAMETAL_TRACE: which ids are made and where they are hosted
static int traceOn(void) {
    static int on = -1;

    if (on < 0)
        on = getenv("PD_CAMETAL_TRACE") != NULL;
    return on;
}

// a view not yet laid out in its window reports NaN: such a host sits at the window's corner until it is placed
static int position(CGFloat v) {
    return isfinite(v) ? (int)v : 0;
}

// WindowServer's calls, looked up so QuartzCore does not link it, and loaded by a process without AppKit
// (Chromium's GPU process)
static void *ws(const char *name) {
    void *sym = dlsym(RTLD_DEFAULT, name);

    if (sym == NULL && dlopen("/usr/lib/libWindowServer.dylib", RTLD_LAZY | RTLD_GLOBAL) != NULL)
        sym = dlsym(RTLD_DEFAULT, name);
    return sym;
}

static void (*saveGLBinding(void **binding))(void *const *) {
    int (*capture)(void **) = dlsym(RTLD_DEFAULT, "CGLPDCaptureBinding");
    void (*restore)(void *const *) = dlsym(RTLD_DEFAULT, "CGLPDRestoreBinding");
    return capture && restore && capture(binding) ? restore : NULL;
}

static CGRect layerContentExtent(CALayer *layer) {
    CGRect extent = [layer bounds];
    for (CALayer *child in [layer sublayers]) {
        if ([child isHidden])
            continue;
        CGRect childExtent = layerContentExtent(child);
        if (CGRectIsEmpty(childExtent))
            continue;
        CGRect frame = [child frame];
        CGRect childBounds = [child bounds];
        childExtent.origin.x += frame.origin.x - childBounds.origin.x;
        childExtent.origin.y += frame.origin.y - childBounds.origin.y;
        extent = CGRectIsEmpty(extent) ? childExtent : CGRectUnion(extent, childExtent);
    }
    return extent;
}

static void collectLayerContents(CALayer *layer, NSMutableArray *contents) {
    if ([layer isHidden])
        return;
    id value = [layer contents];
    if (value)
        [contents addObject:value];
    for (CALayer *child in [layer sublayers])
        collectLayerContents(child, contents);
}

static void syncLayerContents(CALayer *layer) {
    void (*flush)(const void *const *, size_t) = dlsym(RTLD_DEFAULT, "CGLPDFlushIOSurfaceTextures");
    if (!flush)
        return;
    NSMutableArray *contents = [NSMutableArray array];
    collectLayerContents(layer, contents);
    NSUInteger count = [contents count];
    if (count == 0)
        return;
    id *values = calloc(count, sizeof(*values));
    if (values) {
        [contents getObjects:values range:NSMakeRange(0, count)];
        flush((const void *const *)values, count);
        free(values);
    }
}

@implementation CAContext {
    CALayer *_layer;
    CAContextID _contextId;
    // an ordinary layer tree renders offscreen and its frames go to a surface of this context's own
    CALayerContext *_renderer;
    void *_surface;
    void *_presenter;
}

+ (instancetype)remoteContextWithOptions:(NSDictionary *)options {
    return [[[self alloc] init] autorelease];
}

+ (instancetype)remoteContext {
    return [self remoteContextWithOptions:nil];
}

+ (instancetype)contextWithCGSConnection:(int)connection options:(NSDictionary *)options {
    // The compatibility WindowServer connection is implicit.
    return [self remoteContextWithOptions:options];
}

- (void)dealloc {
    [self _pdStopRendering];
    [_layer release];
    [super dealloc];
}

- (void)_pdStopRendering {
    void (*destroyPresenter)(void *) = ws("_windowServerDestroyFramePresenter");

    [_renderer setDelegate:nil];
    [_renderer invalidate];
    [_renderer release];
    _renderer = nil;
    if (_presenter && destroyPresenter)
        destroyPresenter(_presenter);
    _presenter = NULL;
    // the surface stays with the compositor for the export's lifetime
    _surface = NULL;
}

// a layer that is not a CAMetalLayer: a surface made for it, exported, and fed each frame of the rendered tree
- (void *)_pdSurfaceForLayer:(CALayer *)layer {
    void *(*create)(void) = ws("_windowServerCreateSurface");
    void *(*createPresenter)(void *) = ws("_windowServerCreateFramePresenter");

    if (!create || !createPresenter || (_surface = create()) == NULL)
        return NULL;
    _presenter = createPresenter(_surface);
    void *binding[6];
    void (*restore)(void *const *) = saveGLBinding(binding);
    @try {
        CGRect initialFrame = [layer bounds];
        initialFrame.size.width = MAX(initialFrame.size.width, 1);
        initialFrame.size.height = MAX(initialFrame.size.height, 1);
        _renderer = [[CALayerContext alloc] initWithFrame:initialFrame];
        [_renderer setDelegate:self];
        [_renderer setLayer:layer];
    } @finally {
        if (restore)
            restore(binding);
    }
    return _surface;
}

// how far a layer's sublayers reach, in its own coordinates. A sublayer that masks keeps its own inside it
static CGSize layerExtent(CALayer *layer, CGPoint origin, int depth) {
    CGSize size = CGSizeZero;

    for (CALayer *sub in [layer sublayers]) {
        CGRect f = [sub frame];
        CGPoint o = CGPointMake(origin.x + f.origin.x, origin.y + f.origin.y);
        CGSize inner = depth < 8 && ![sub masksToBounds] ? layerExtent(sub, o, depth + 1) : CGSizeZero;

        size.width = fmax(size.width, fmax(o.x + f.size.width, inner.width));
        size.height = fmax(size.height, fmax(o.y + f.size.height, inner.height));
    }
    return size;
}

// the GL context current on this thread when a frame is rendered on it: the frame's own GL makes another current, and the
// thread may be Chromium's GPU thread, whose GL calls go wherever EGL points
struct glCurrent {
    void *display, *draw, *read, *context;
    void *cgl;
};

static void *egl(const char *name) {
    static void *lib;

    if (lib == NULL)
        lib = dlopen("/usr/lib/libEGL.1.dylib", RTLD_NOW | RTLD_LOCAL);
    return lib != NULL ? dlsym(lib, name) : NULL;
}

static struct glCurrent saveGLCurrent(void) {
    struct glCurrent c = { 0 };
    void *(*display)(void) = egl("eglGetCurrentDisplay");
    void *(*surface)(int) = egl("eglGetCurrentSurface");
    void *(*context)(void) = egl("eglGetCurrentContext");

    if (display && surface && context) {
        c.display = display(), c.context = context();
        c.draw = surface(0x3059), c.read = surface(0x305A); // EGL_DRAW, EGL_READ
    }
    c.cgl = CGLGetCurrentContext();
    return c;
}

static void restoreGLCurrent(struct glCurrent c) {
    unsigned (*makeCurrent)(void *, void *, void *, void *) = egl("eglMakeCurrent");
    void *(*context)(void) = egl("eglGetCurrentContext");

    if (CGLGetCurrentContext() != c.cgl)
        CGLSetCurrentContext(c.cgl);
    if (makeCurrent && context && context() != c.context && c.display != NULL)
        makeCurrent(c.display, c.draw, c.read, c.context);
}

// the tree changed: render it on this thread, leaving the thread's GL as it found it
- (void)layerContextNeedsDisplay:(CALayerContext *)context {
    struct glCurrent current = saveGLCurrent();

    [self _pdPresentFrame:context];
    restoreGLCurrent(current);
}

// render the tree at the layer's current size and present the frame
- (void)_pdPresentFrame:(CALayerContext *)context {
    int (*present)(void *, const void *, int, int, int) = ws("_windowServerPresentFrame");
    CGRect bounds = [_layer bounds];
    if (CGRectIsEmpty(bounds)) {
        CGRect extent = layerContentExtent(_layer);
        bounds = CGRectMake(0, 0, ceil(CGRectGetMaxX(extent)), ceil(CGRectGetMaxY(extent)));
    }
    CGImageRef image;

    // a root that was never sized (Chromium's) draws through its sublayers: the frame takes their extent
    if ((bounds.size.width < 1 || bounds.size.height < 1) && ![_layer masksToBounds])
        bounds.size = layerExtent(_layer, CGPointZero, 0);
    if (context != _renderer || !_presenter || !present || bounds.size.width < 1 || bounds.size.height < 1)
        return;
    void *binding[6];
    void (*restore)(void *const *) = saveGLBinding(binding);
    @try {
        if (restore && binding[0])
            syncLayerContents(_layer);
        [_renderer setFrame:CGRectMake(0, 0, bounds.size.width, bounds.size.height)];
        [_renderer render];
        // a frame drawn on the GPU goes to the compositor as it is
        {
            int (*presentDMA)(void *, int, int, int, int, uint32_t, uint64_t, uint64_t) = ws("_windowServerPresentFrameDMABuf");
            int (*idleDMA)(void *, uint64_t) = ws("_windowServerFrameDMABufIdle");
            int fd, stride;
            unsigned fourcc;
            unsigned long long modifier, bufferID;

            if (presentDMA && idleDMA && [_renderer GLESTexture] != 0 &&
                [_renderer exportFrameFD:&fd stride:&stride fourcc:&fourcc modifier:&modifier bufferID:&bufferID] &&
                presentDMA(_presenter, fd, (int)bounds.size.width, (int)bounds.size.height, stride, fourcc, modifier, bufferID)) {
                void *presenter = _presenter;

                [_renderer advanceFrameWithIdle:^BOOL(unsigned long long idleID) { return idleDMA(presenter, idleID) != 0; }];
                return;
            }
        }
        if ((image = [_renderer createImage]) == NULL)
            return;
        CFDataRef pixels = CGDataProviderCopyData(CGImageGetDataProvider(image));

        if (pixels) {
            present(_presenter, CFDataGetBytePtr(pixels), (int)CGImageGetWidth(image), (int)CGImageGetHeight(image),
                    (int)CGImageGetBytesPerRow(image));
            CFRelease(pixels);
        }
        CGImageRelease(image);
    } @finally {
        if (restore)
            restore(binding);
    }
}

- (CALayer *)layer {
    return _layer;
}

// the id names the layer's own surface: a CAMetalLayer's, made now if it has none, so the layer can be drawn before
// any window shows it
- (void)setLayer:(CALayer *)layer {
    uint32_t (*export)(void *) = ws("_windowServerExportSurface");
    void *surface = NULL;

    if (layer == _layer)
        return;
    [self _pdStopRendering];
    [layer retain];
    [_layer release];
    _layer = layer;
    _contextId = 0;
    if ([layer isKindOfClass:[CAMetalLayer class]])
        surface = [(CAMetalLayer *)layer _pdWaylandSurface:NULL];
    else if (layer != nil)
        surface = [self _pdSurfaceForLayer:layer];
    if (surface && export)
        _contextId = export(surface);
    // the first frame now, later ones as the tree changes
    if (_renderer)
        [self layerContextNeedsDisplay:_renderer];
    if (traceOn())
        fprintf(stderr, "CAContext %p: layer %p surface %p -> context %u\n", (void *)self, (void *)layer, surface, _contextId);
}

- (CAContextID)contextId {
    return _contextId;
}

- (void)invalidate {
    [self _pdStopRendering];
    [_layer release];
    _layer = nil;
    _contextId = 0;
}

@end

@interface CALayer (PDSuperLayer)
- (void)_setSuperLayer:(CALayer *)parent;
@end

// another process's context shown where this layer sits: a subsurface of the hosting view's window
@implementation CALayerHost {
    CAContextID _contextId;
    void *_subsurface;
    NSInteger _window;
    CGPoint _origin;
}

- (void)dealloc {
    [self _pdDetach];
    [super dealloc];
}

- (CAContextID)contextId {
    return _contextId;
}

// a host under a view's layer tree: the view places it, once it is in that tree and has an id
- (void)_pdAskHostingView {
    CALayer *root = self;
    id view;

    while ([root superlayer] != nil)
        root = [root superlayer];
    view = objc_getAssociatedObject(root, @selector(_pdUpdateMetalLayers));
    if (traceOn())
        fprintf(stderr, "CALayerHost %p: context %u, hosting view %p\n", (void *)self, _contextId, (void *)view);
    if (view != nil && _contextId != 0 && _subsurface == NULL)
        [view performSelector:@selector(_pdUpdateMetalLayers)];
}

- (void)_setSuperLayer:(CALayer *)parent {
    [super _setSuperLayer:parent];
    if (parent != nil)
        [self _pdAskHostingView];
}

// a new id is a new subsurface, at the same place in the same window
- (void)setContextId:(CAContextID)contextId {
    NSInteger window = _window;
    CGPoint origin = _origin;
    BOOL attached = _subsurface != NULL;

    if (traceOn())
        fprintf(stderr, "CALayerHost %p: context %u (attached %d)\n", (void *)self, contextId, attached);
    if (contextId == _contextId)
        return;
    _contextId = contextId;
    if (attached)
        [self _pdDetach];
    if (window)
        [self _pdAttachToWindowNumber:window origin:origin size:CGSizeZero];
    else
        [self _pdAskHostingView];
}

- (BOOL)_pdAttachToWindowNumber:(NSInteger)window origin:(CGPoint)origin size:(CGSize)size {
    void *(*import)(int, uint32_t, int, int) = ws("_windowServerImportSubsurface");

    _window = window, _origin = origin;
    if (_subsurface || !_contextId || !import)
        return _subsurface != NULL;
    _subsurface = import((int)window, _contextId, position(origin.x), position(origin.y));
    if (traceOn())
        fprintf(stderr, "CALayerHost %p: context %u in window %ld at %g,%g -> %p\n", (void *)self, _contextId, (long)window,
                origin.x, origin.y, _subsurface);
    return _subsurface != NULL;
}

- (void)_pdDetach {
    void (*destroy)(void *, void *) = ws("_windowServerDestroySubsurface");

    if (_subsurface && destroy)
        destroy(NULL, _subsurface);
    _subsurface = NULL;
    _window = 0;
}

- (BOOL)_pdIsAttached {
    return _subsurface != NULL;
}

- (void)setWindowOrigin:(CGPoint)origin {
    if (CGPointEqualToPoint(_origin, origin))
        return;
    void (*move)(int, void *, int, int) = ws("_windowServerMoveSubsurface");

    _origin = origin;
    if (traceOn())
        fprintf(stderr, "CALayerHost %p: context %u moves to %g,%g\n", (void *)self, _contextId, origin.x, origin.y);
    if (_subsurface && move)
        move((int)_window, _subsurface, position(origin.x), position(origin.y));
}

// the drawing process sizes its surface, the host only places it
- (void)_pdSetViewSize:(CGSize)size {
}

@end
