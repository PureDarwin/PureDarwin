// SPDX-License-Identifier: MIT
// calayer-golden: layer trees rendered by CARenderer into an FBO, dumped to a file or compared with one
// usage: calayer-golden leak | dump FILE | cmp FILE [tolerance] [es]
// with es the layer trees are drawn by the OpenGL ES renderer (PD_O2_BACKEND=gles), the file stays the desktop GL reference
#define GL_GLEXT_PROTOTYPES 1
#include <OpenGL/OpenGL.h>
#include <GL/gl.h>
#include <GL/glext.h>
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double x, y; } TPoint;
typedef struct { double x, y, w, h; } TRect;
typedef struct { double m[16]; } TXform;
typedef void *CGColorRef;

#define N 96
#define SCENES 8

static void *(*msg)(void *, void *, ...);
static void *(*cls)(const char *);
static void *(*sel)(const char *);
static CGColorRef (*colorRGB)(double, double, double, double);

static void *makeLayer(TRect frame) {
    void *layer = msg(cls("CALayer"), sel("layer"));

    ((void (*)(void *, void *, TRect))msg)(layer, sel("setBounds:"), (TRect){ 0, 0, frame.w, frame.h });
    ((void (*)(void *, void *, TPoint))msg)(layer, sel("setPosition:"), (TPoint){ frame.x + frame.w / 2, frame.y + frame.h / 2 });
    return layer;
}

static void setColor(void *layer, const char *setter, double r, double g, double b, double a) {
    ((void (*)(void *, void *, CGColorRef))msg)(layer, sel(setter), colorRGB(r, g, b, a));
}
static void setFloat(void *layer, const char *setter, double value) {
    ((void (*)(void *, void *, double))msg)(layer, sel(setter), value);
}
static void setF32(void *layer, const char *setter, float value) {
    ((void (*)(void *, void *, float))msg)(layer, sel(setter), value);
}
static void setBool(void *layer, const char *setter, int value) {
    ((void (*)(void *, void *, signed char))msg)(layer, sel(setter), (signed char)value);
}
static void setPoint(void *layer, const char *setter, TPoint p) {
    ((void (*)(void *, void *, TPoint))msg)(layer, sel(setter), p);
}
static void add(void *parent, void *child) { msg(parent, sel("addSublayer:"), child); }

// a 16x16 image: red and white checks with a green stripe and a transparent corner
static void *makeImage(void) {
    void *(*createCtx)(void *, size_t, size_t, size_t, size_t, void *, uint32_t) = dlsym(RTLD_DEFAULT, "CGBitmapContextCreate");
    void *(*space)(void) = dlsym(RTLD_DEFAULT, "CGColorSpaceCreateDeviceRGB");
    void *(*mkimage)(void *) = dlsym(RTLD_DEFAULT, "CGBitmapContextCreateImage");
    static unsigned char px[16 * 16 * 4];

    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            unsigned char *p = px + (y * 16 + x) * 4;
            int check = ((x / 4) + (y / 4)) & 1;
            // premultiplied BGRA
            p[0] = check ? 255 : 0, p[1] = check ? 255 : 0, p[2] = 255, p[3] = 255;
            if (y >= 6 && y < 9)
                p[0] = 0, p[1] = 255, p[2] = 0;
            if (x < 3 && y < 3)
                p[0] = p[1] = p[2] = p[3] = 0;
        }
    void *ctx = createCtx(px, 16, 16, 8, 64, space(), 2 | (2 << 12));
    return mkimage(ctx);
}

static void *lastRoot;

static void buildScene(int which, void *renderer) {
    void *root = makeLayer((TRect){ 0, 0, N, N });

    lastRoot = root;

    setColor(root, "setBackgroundColor:", 0.1, 0.2, 0.6, 1);
    msg(renderer, sel("setLayer:"), root);
    switch (which) {
    case 0: { // opacity, nested
        void *a = makeLayer((TRect){ 8, 8, 56, 56 });
        setColor(a, "setBackgroundColor:", 1, 0.5, 0, 1);
        setF32(a, "setOpacity:", 0.5f);
        void *b = makeLayer((TRect){ 20, 20, 60, 60 });
        setColor(b, "setBackgroundColor:", 0, 1, 0.5, 1);
        add(root, a), add(a, b);
        void *c = makeLayer((TRect){ 50, 4, 40, 30 });
        setColor(c, "setBackgroundColor:", 1, 1, 1, 0.5);
        add(root, c);
        break;
    }
    case 1: { // rounded corners, border, clipping
        void *a = makeLayer((TRect){ 8, 8, 80, 80 });
        setColor(a, "setBackgroundColor:", 1, 1, 0, 1);
        setFloat(a, "setCornerRadius:", 20);
        setBool(a, "setMasksToBounds:", 1);
        setFloat(a, "setBorderWidth:", 3);
        setColor(a, "setBorderColor:", 1, 0, 0, 1);
        void *b = makeLayer((TRect){ -10, 30, 70, 30 });
        setColor(b, "setBackgroundColor:", 0, 0.7, 0, 1);
        add(root, a), add(a, b);
        break;
    }
    case 2: { // contents, nearest and linear
        void *a = makeLayer((TRect){ 8, 8, 40, 40 });
        msg(a, sel("setContents:"), makeImage());
        void *b = makeLayer((TRect){ 52.1, 8.1, 40, 40 }); // off the texel ties, where GPUs and llvmpipe round differently
        msg(b, sel("setContents:"), makeImage());
        msg(b, sel("setMagnificationFilter:"), (void *)CFSTR("nearest"));
        void *c = makeLayer((TRect){ 8, 52, 40, 40 });
        msg(c, sel("setContents:"), makeImage());
        ((void (*)(void *, void *, TRect))msg)(c, sel("setContentsRect:"), (TRect){ 0.25, 0.25, 0.5, 0.5 });
        add(root, a), add(root, b), add(root, c);
        break;
    }
    case 3: { // a rotated and scaled layer
        void *a = makeLayer((TRect){ 20, 20, 50, 40 });
        setColor(a, "setBackgroundColor:", 1, 0.2, 0.2, 1);
        TXform t = { { 0.8, 0.6, 0, 0, -0.6, 0.8, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
        ((void (*)(void *, void *, TXform))msg)(a, sel("setTransform:"), t);
        void *b = makeLayer((TRect){ 5, 5, 20, 20 });
        setColor(b, "setBackgroundColor:", 1, 1, 1, 1);
        add(root, a), add(a, b);
        break;
    }
    case 4: { // shadow with blur
        void *a = makeLayer((TRect){ 20, 30, 40, 40 });
        setColor(a, "setBackgroundColor:", 1, 1, 1, 1);
        setColor(a, "setShadowColor:", 0, 0, 0, 1);
        setF32(a, "setShadowOpacity:", 0.8f);
        setFloat(a, "setShadowRadius:", 6);
        setPoint(a, "setShadowOffset:", (TPoint){ 4, -6 });
        add(root, a);
        break;
    }
    case 5: { // a mask layer
        void *a = makeLayer((TRect){ 10, 10, 76, 76 });
        setColor(a, "setBackgroundColor:", 1, 1, 0, 1);
        void *m = makeLayer((TRect){ 20, 20, 36, 36 });
        setColor(m, "setBackgroundColor:", 1, 1, 1, 1);
        setFloat(m, "setCornerRadius:", 12);
        msg(a, sel("setMask:"), m);
        add(root, a);
        break;
    }
    case 6: { // flipped geometry with contents
        void *a = makeLayer((TRect){ 8, 8, 80, 80 });
        setColor(a, "setBackgroundColor:", 0.3, 0.3, 0.3, 1);
        setBool(a, "setGeometryFlipped:", 1);
        void *b = makeLayer((TRect){ 4, 4, 30, 30 });
        msg(b, sel("setContents:"), makeImage());
        void *c = makeLayer((TRect){ 40, 4, 30, 14 });
        setColor(c, "setBackgroundColor:", 1, 0, 1, 1);
        add(root, a), add(a, b), add(a, c);
        break;
    }
    case 7: { // z positions, anchor point, hidden
        void *a = makeLayer((TRect){ 10, 10, 50, 50 });
        setColor(a, "setBackgroundColor:", 1, 0, 0, 1);
        setFloat(a, "setZPosition:", 1);
        void *b = makeLayer((TRect){ 30, 30, 50, 50 });
        setColor(b, "setBackgroundColor:", 0, 1, 0, 1);
        void *c = makeLayer((TRect){ 5, 60, 30, 30 });
        setColor(c, "setBackgroundColor:", 1, 1, 1, 1);
        setPoint(c, "setAnchorPoint:", (TPoint){ 0, 0 });
        void *d = makeLayer((TRect){ 60, 5, 30, 30 });
        setColor(d, "setBackgroundColor:", 0, 0, 0, 1);
        setBool(d, "setHidden:", 1);
        add(root, a), add(root, b), add(root, c), add(root, d);
        break;
    }
    }
}

static int useES;

static void renderScene(void *renderer) {
    if (!useES)
        glClearColor(0, 0, 0, 0);
    if (!useES)
        glClear(GL_COLOR_BUFFER_BIT | GL_STENCIL_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    ((void (*)(void *, void *, double, void *))msg)(renderer, sel("beginFrameAtTime:timeStamp:"), 0.0, NULL);
    msg(renderer, sel("render"));
    msg(renderer, sel("endFrame"));
}


// the ES renderer leaves the shared device as Onyx2D's GPU drawing expects it: a layer frame, then path fills and strokes on a window
// context (PD_O2_BACKEND=gles PD_O2_NATIVE_PATH=1), compared with the same drawn by the CPU
static int leakTest(void) {
    typedef struct { double x, y, w, h; } TR;
    void *(*createGPU)(void *, int, int) = dlsym(RTLD_DEFAULT, "O2GLESContextCreate");
    void *(*space)(void) = dlsym(RTLD_DEFAULT, "CGColorSpaceCreateDeviceRGB");
    void *(*bitmap)(void *, size_t, size_t, size_t, size_t, void *, uint32_t) = dlsym(RTLD_DEFAULT, "CGBitmapContextCreate");
    void *(*data)(void *) = dlsym(RTLD_DEFAULT, "CGBitmapContextGetData");
    void (*fillColor)(void *, double, double, double, double) = dlsym(RTLD_DEFAULT, "CGContextSetRGBFillColor");
    void (*strokeColor)(void *, double, double, double, double) = dlsym(RTLD_DEFAULT, "CGContextSetRGBStrokeColor");
    void (*begin)(void *) = dlsym(RTLD_DEFAULT, "CGContextBeginPath");
    void (*ellipse)(void *, TR) = dlsym(RTLD_DEFAULT, "CGContextAddEllipseInRect");
    void (*fillRect)(void *, TR) = dlsym(RTLD_DEFAULT, "CGContextFillRect");
    void (*fillPath)(void *) = dlsym(RTLD_DEFAULT, "CGContextFillPath");
    void (*strokePath)(void *) = dlsym(RTLD_DEFAULT, "CGContextStrokePath");
    void (*lineWidth)(void *, double) = dlsym(RTLD_DEFAULT, "CGContextSetLineWidth");
    void (*flush)(void *) = dlsym(RTLD_DEFAULT, "CGContextFlush");
    enum { LW = 200, LH = 150 };
    static unsigned char gpuBytes[LW * LH * 4];
    void *ref = bitmap(NULL, LW, LH, 8, LW * 4, space(), 2 | (2 << 12));
    void *gpu = createGPU ? createGPU(gpuBytes, LW, LH) : NULL;
    int bad = 0, worst = 0;

    if (!gpu) {
        printf("FAIL no GPU window context (PD_O2_BACKEND=gles)\n");
        return 1;
    }
    void *pool = msg(msg(cls("NSAutoreleasePool"), sel("alloc")), sel("init"));
    typedef struct { double w, h; } TSize;
    void *renderer = ((void *(*)(void *, void *, TSize))msg)(cls("CARenderer"), sel("rendererWithGLESSize:"), (TSize){ 96, 96 });

    if (!renderer) {
        printf("FAIL no ES renderer\n");
        return 1;
    }
    useES = 1;
    for (int round = 0; round < 3; round++) {
        buildScene(round % 3, renderer);
        renderScene(renderer);
        for (int k = 0; k < 2; k++) {
            void *c = k ? gpu : ref;

            fillColor(c, 0.85, 0.85, 0.9, 1);
            fillRect(c, (TR){ 0, 0, LW, LH });
            fillColor(c, 0.2 + 0.2 * round, 0.5, 0.3, 0.8);
            begin(c);
            ellipse(c, (TR){ 10.3, 12.2, 90.5, 60.1 });
            fillPath(c);
            strokeColor(c, 0.7, 0.1, 0.2, 1);
            lineWidth(c, 3);
            begin(c);
            ellipse(c, (TR){ 60.5, 50.5, 100, 70 });
            strokePath(c);
            fillColor(c, 0.9, 0.5, 0.1, 1);
            fillRect(c, (TR){ 150, 20, 30, 30 });
            flush(c);
        }
        const unsigned char *a = gpuBytes, *b = data(ref);

        for (int q = 0; q < LW * LH * 4; q++) {
            int d = abs(a[q] - b[q]);

            if (d > worst)
                worst = d;
            if (d > 96)
                bad++;
        }
    }
    msg(pool, sel("drain"));
    printf("%s state after layer frames: worst %d, %d bytes over 96\n", bad ? "FAIL" : "ok  ", worst, bad);
    return bad != 0;
}

int main(int argc, char **argv) {
    CGLPixelFormatAttribute attrs[] = { kCGLPFAColorSize, 24, kCGLPFAAlphaSize, 8, 0 };
    CGLPixelFormatObj pix = NULL;
    CGLContextObj ctx = NULL;
    GLint npix = 0;
    GLuint fbo, color, ds;
    static unsigned char out[SCENES][N * N * 4], ref[SCENES][N * N * 4];

    if (argc < 2 || (strcmp(argv[1], "leak") && (argc < 3 || (strcmp(argv[1], "dump") && strcmp(argv[1], "cmp"))))) {
        printf("usage: calayer-golden dump|cmp FILE [tolerance]\n");
        return 2;
    }
    if (!dlopen("/System/Library/Frameworks/QuartzCore.framework/QuartzCore", RTLD_NOW | RTLD_GLOBAL)) {
        printf("FAIL no QuartzCore: %s\n", dlerror());
        return 1;
    }
    msg = dlsym(RTLD_DEFAULT, "objc_msgSend"), cls = dlsym(RTLD_DEFAULT, "objc_getClass");
    sel = dlsym(RTLD_DEFAULT, "sel_registerName");
    colorRGB = dlsym(RTLD_DEFAULT, "CGColorCreateSRGB");
    if (!colorRGB)
        colorRGB = dlsym(RTLD_DEFAULT, "CGColorCreateGenericRGB");
    useES = argc > 4 && (!strcmp(argv[4], "es") || !strcmp(argv[4], "ctx"));
    int useCtx = argc > 4 && !strcmp(argv[4], "ctx");
    void *layerContext = NULL;
    void *pool, *renderer;

    if (useES) {
        typedef struct { double w, h; } TSize;
        pool = msg(msg(cls("NSAutoreleasePool"), sel("alloc")), sel("init"));
        renderer = ((void *(*)(void *, void *, TSize))msg)(cls("CARenderer"), sel("rendererWithGLESSize:"), (TSize){ N, N });
        if (!renderer) {
            printf("FAIL no ES device\n");
            return 1;
        }
        if (useCtx) {
            typedef struct { double x, y, w, h; } TR;
            layerContext = ((void *(*)(void *, void *, TR))msg)(msg(cls("CALayerContext"), sel("alloc")), sel("initWithFrame:"), (TR){ 0, 0, N, N });
        }
    } else {
    if (argc >= 2 && !strcmp(argv[1], "leak"))
        return leakTest();
    if (CGLChoosePixelFormat(attrs, &pix, &npix) != kCGLNoError || CGLCreateContext(pix, NULL, &ctx) != kCGLNoError ||
        CGLSetCurrentContext(ctx) != kCGLNoError) {
        printf("FAIL no CGL context\n");
        return 1;
    }
    glGenFramebuffers(1, &fbo), glGenTextures(1, &color), glGenRenderbuffers(1, &ds);
    glBindTexture(GL_TEXTURE_2D, color);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, N, N, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, color, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, ds);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, N, N);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, ds);
    glBindTexture(GL_TEXTURE_2D, 0);
    glViewport(0, 0, N, N);
    glMatrixMode(GL_PROJECTION), glLoadIdentity(), glOrtho(0, N, 0, N, -100, 100);
    glMatrixMode(GL_MODELVIEW);
    glEnable(GL_TEXTURE_2D);
    glEnableClientState(GL_VERTEX_ARRAY), glEnableClientState(GL_TEXTURE_COORD_ARRAY);

    pool = msg(msg(cls("NSAutoreleasePool"), sel("alloc")), sel("init"));
    renderer = msg(cls("CARenderer"), sel("rendererWithCGLContext:options:"), ctx, NULL);

    }

    for (int s = 0; s < SCENES; s++) {
        buildScene(s, renderer);
        if (!useCtx)
            renderScene(renderer);
        if (useCtx) {
            // the window path: the context renders and reads back a top-down BGRA image
            void *(*copyData)(void *) = dlsym(RTLD_DEFAULT, "CGDataProviderCopyData");
            void *(*provider)(void *) = dlsym(RTLD_DEFAULT, "CGImageGetDataProvider");
            const unsigned char *(*bytes)(void *) = dlsym(RTLD_DEFAULT, "CFDataGetBytePtr");

            msg(layerContext, sel("setLayer:"), lastRoot);
            msg(layerContext, sel("render"));
            void *image = msg(layerContext, sel("createImage"));
            const unsigned char *px = image ? bytes(copyData(provider(image))) : NULL;

            if (!px) {
                printf("FAIL no image from the layer context\n");
                return 1;
            }
            for (int y = 0; y < N; y++)
                for (int x = 0; x < N; x++) {
                    const unsigned char *p = px + ((N - 1 - y) * N + x) * 4;
                    unsigned char *o = out[s] + (y * N + x) * 4;

                    o[0] = p[2], o[1] = p[1], o[2] = p[0], o[3] = p[3];
                }
        }
        else if (useES)
            ((int (*)(void *, void *, void *))msg)(renderer, sel("readPixelsRGBA:"), out[s]);
        else
            glReadPixels(0, 0, N, N, GL_RGBA, GL_UNSIGNED_BYTE, out[s]);
    }
    msg(pool, sel("drain"));
    if (!strcmp(argv[1], "dump")) {
        FILE *f = fopen(argv[2], "wb");

        if (!f || fwrite(out, sizeof out, 1, f) != 1) {
            printf("FAIL cannot write %s\n", argv[2]);
            return 1;
        }
        fclose(f);
        printf("wrote %d scenes\n", SCENES);
        return 0;
    }
    FILE *f = fopen(argv[2], "rb");
    int tol = argc > 3 ? atoi(argv[3]) : 0, failures = 0;

    if (!f || fread(ref, sizeof ref, 1, f) != 1) {
        printf("FAIL cannot read %s\n", argv[2]);
        return 1;
    }
    for (int s = 0; s < SCENES; s++) {
        int worst = 0, bad = 0;

        for (int i = 0; i < N * N * 4; i++) {
            int d = abs(out[s][i] - ref[s][i]);
            if (d > worst)
                worst = d;
            if (d > tol)
                bad++;
        }
        printf("%s scene %d: worst %d, %d bytes over %d\n", bad ? "FAIL" : "ok  ", s, worst, bad, tol);
        failures += bad != 0;
    }
    printf("%d failures\n", failures);
    return failures != 0;
}
