// SPDX-License-Identifier: MIT
// iosurface-dmabuf-test: a surface made with kIOSurfacePDGPU has a dma-buf behind it: the CPU mapping and the GPU see the same pages,
// in this process and in a spawned child that got the surface by its Mach port
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <fcntl.h>
#include <mach/mach.h>
#include <spawn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

typedef struct __IOSurface *IOSurfaceRef;
extern const CFStringRef kIOSurfaceWidth, kIOSurfaceHeight, kIOSurfaceBytesPerElement, kIOSurfacePixelFormat, kIOSurfacePDGPU;
IOSurfaceRef IOSurfaceCreate(CFDictionaryRef);
mach_port_t IOSurfaceCreateMachPort(IOSurfaceRef);
IOSurfaceRef IOSurfaceLookupFromMachPort(mach_port_t);
void *IOSurfaceGetBaseAddress(IOSurfaceRef);
int IOSurfaceLock(IOSurfaceRef, uint32_t, uint32_t *), IOSurfaceUnlock(IOSurfaceRef, uint32_t, uint32_t *);
int IOSurfacePDCopyDMABuf(IOSurfaceRef, int *fd, int *stride, int *offset, unsigned *fourcc, unsigned long long *modifier);
extern int _NSGetExecutablePath(char *, uint32_t *);

#define W 64
#define H 32
static int failures;
static const char *who = "parent";

static void check(int ok, const char *what) {
    printf("%s %s: %s\n", ok ? "ok  " : "FAIL", who, what);
    if (!ok)
        failures++;
}

static void put(CFMutableDictionaryRef d, CFStringRef k, long long v) {
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberLongLongType, &v);
    CFDictionarySetValue(d, k, n);
    CFRelease(n);
}

// what the GPU sees of the dma-buf: imported as a texture and read back as RGBA
typedef void *EGLDisplay, *EGLContext, *EGLConfig, *EGLImage, *EGLSurface;
typedef int32_t EGLint;

static int gpuRead(int fd, int stride, int offset, unsigned fourcc, unsigned char *rgba) {
    void *egl = dlopen("/usr/lib/libEGL.1.dylib", RTLD_NOW);
    void *(*getProc)(const char *) = egl ? dlsym(egl, "eglGetProcAddress") : NULL;
    EGLDisplay (*getPlatformDisplay)(unsigned, void *, const EGLint *) = egl ? dlsym(egl, "eglGetPlatformDisplay") : NULL;
    unsigned (*init)(EGLDisplay, EGLint *, EGLint *) = egl ? dlsym(egl, "eglInitialize") : NULL;
    unsigned (*bindAPI)(unsigned) = egl ? dlsym(egl, "eglBindAPI") : NULL;
    unsigned (*chooseConfig)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) = egl ? dlsym(egl, "eglChooseConfig") : NULL;
    EGLContext (*createContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *) = egl ? dlsym(egl, "eglCreateContext") : NULL;
    unsigned (*makeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = egl ? dlsym(egl, "eglMakeCurrent") : NULL;
    EGLConfig config;
    EGLint n = 0, cfg[] = { 0x3033, 1, 0x3040, 0x40, 0x3038 }, ctxa[] = { 0x3098, 3, 0x30FB, 0, 0x3038 };

    if (!getProc || !getPlatformDisplay || !init || !chooseConfig || !createContext || !makeCurrent)
        return 0;
    EGLDisplay dpy = getPlatformDisplay(0x31DD, NULL, NULL);
    if (!dpy || !init(dpy, NULL, NULL) || !bindAPI(0x30A0) || !chooseConfig(dpy, cfg, &config, 1, &n) || n < 1)
        return 0;
    EGLContext ctx = createContext(dpy, config, NULL, ctxa);
    if (!ctx || !makeCurrent(dpy, NULL, NULL, ctx))
        return 0;
    EGLImage (*createImage)(EGLDisplay, EGLContext, unsigned, void *, const EGLint *) = getProc("eglCreateImageKHR");
    void (*target)(unsigned, void *) = getProc("glEGLImageTargetTexture2DOES");
    void (*genTextures)(int, unsigned *) = getProc("glGenTextures");
    void (*bindTexture)(unsigned, unsigned) = getProc("glBindTexture");
    void (*genFramebuffers)(int, unsigned *) = getProc("glGenFramebuffers");
    void (*bindFramebuffer)(unsigned, unsigned) = getProc("glBindFramebuffer");
    void (*framebufferTexture)(unsigned, unsigned, unsigned, unsigned, int) = getProc("glFramebufferTexture2D");
    unsigned (*checkFramebuffer)(unsigned) = getProc("glCheckFramebufferStatus");
    void (*readPixels)(int, int, int, int, unsigned, unsigned, void *) = getProc("glReadPixels");
    EGLint attrs[] = { 0x3057, W, 0x3056, H, 0x3271, (EGLint)fourcc, 0x3272, fd, 0x3273, offset, 0x3274, stride,
                       0x3443, 0, 0x3444, 0, 0x3038 };
    unsigned tex, fbo;

    if (!createImage || !target)
        return 0;
    EGLImage image = createImage(dpy, NULL, 0x3270, NULL, attrs);

    if (!image)
        return 0;
    genTextures(1, &tex), bindTexture(0xDE1, tex);
    target(0xDE1, image);
    genFramebuffers(1, &fbo), bindFramebuffer(0x8D40, fbo);
    framebufferTexture(0x8D40, 0x8CE0, 0xDE1, tex, 0);
    if (checkFramebuffer(0x8D40) != 0x8CD5)
        return 0;
    readPixels(0, 0, W, H, 0x1908, 0x1401, rgba);
    return 1;
}

// the pattern the creator wrote: BGRA pixel (x, y) is 0xff, x, y, 0x55 in ARGB order, and (0,0) is changed by the child
static uint32_t pattern(int x, int y) {
    return 0xff000000u | (uint32_t)x << 16 | (uint32_t)y << 8 | 0x55;
}

static void verify(IOSurfaceRef s, int childWrote) {
    int fd, stride, offset;
    unsigned fourcc;
    unsigned long long modifier;
    uint32_t *px = IOSurfaceGetBaseAddress(s);

    check(IOSurfacePDCopyDMABuf(s, &fd, &stride, &offset, &fourcc, &modifier) == 1, "the surface has a dma-buf");
    if (failures)
        return;
    check(stride >= W * 4 && offset == 4096 && modifier == 0, "its layout is linear after the header page");
    // the dma-buf mapped by hand shows the pixels the surface's own mapping holds
    uint8_t *map = mmap(NULL, 4096 + (size_t)stride * H, PROT_READ, MAP_SHARED, fd, 0);

    check(map != MAP_FAILED, "mapped the dma-buf");
    if (map != MAP_FAILED) {
        int same = 1;

        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                if (*(uint32_t *)(map + offset + (size_t)y * stride + x * 4) != px[y * (stride / 4) + x])
                    same = 0;
        check(same, "the dma-buf pages are the surface's pixels");
    }
    uint8_t rgba[W * H * 4];

    if (!gpuRead(fd, stride, offset, fourcc, rgba)) {
        printf("skip %s: no GL import here\n", who);
    } else {
        int good = 1;

        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++) {
                uint32_t want = (x == 0 && y == 0 && childWrote) ? 0xffaabbcc : pattern(x, y);
                // the texture's first row is the first row of the pages, and a read of its framebuffer starts there
                const uint8_t *g = rgba + ((size_t)y * W + x) * 4;

                if (g[0] != ((want >> 16) & 255) || g[1] != ((want >> 8) & 255) || g[2] != (want & 255) || g[3] != 255)
                    good = 0;
            }
        check(good, "the GPU reads the same pixels through the import");
    }
    close(fd);
}

static int child(void) {
    mach_port_t *ports = NULL;
    mach_msg_type_number_t count = 0;
    IOSurfaceRef s = NULL;

    who = "child";
    check(mach_ports_lookup(mach_task_self(), &ports, &count) == KERN_SUCCESS && count > 0 && ports[0] != MACH_PORT_NULL, "inherited the surface port");
    if (count > 0)
        s = IOSurfaceLookupFromMachPort(ports[0]);
    check(s != NULL, "looked the surface up");
    if (!s)
        return 1;
    verify(s, 0);
    IOSurfaceLock(s, 0, NULL);
    ((uint32_t *)IOSurfaceGetBaseAddress(s))[0] = 0xffaabbcc;
    IOSurfaceUnlock(s, 0, NULL);
    return failures;
}

int main(int argc, char **argv) {
    if (argc > 1)
        return child();
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);

    put(d, kIOSurfaceWidth, W), put(d, kIOSurfaceHeight, H), put(d, kIOSurfaceBytesPerElement, 4), put(d, kIOSurfacePixelFormat, 'BGRA');
    CFDictionarySetValue(d, kIOSurfacePDGPU, kCFBooleanTrue);
    IOSurfaceRef s = IOSurfaceCreate(d);

    check(s != NULL, "created a GPU surface");
    if (!s)
        return 1;
    uint32_t *px = IOSurfaceGetBaseAddress(s);
    int fd, stride, offset;
    unsigned fourcc;
    unsigned long long modifier;

    if (!IOSurfacePDCopyDMABuf(s, &fd, &stride, &offset, &fourcc, &modifier)) {
        printf("skip: this host gives no dma-buf memory (no /dev/udmabuf)\n");
        return 0;
    }
    close(fd);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            px[y * (stride / 4) + x] = pattern(x, y);
    verify(s, 0);
    mach_port_t port = IOSurfaceCreateMachPort(s);
    char self[1024], *args[] = { self, "child", NULL };
    uint32_t size = sizeof(self);
    pid_t pid;
    int status = 0;

    check(mach_ports_register(mach_task_self(), &port, 1) == KERN_SUCCESS, "registered the port for the child");
    _NSGetExecutablePath(self, &size);
    check(posix_spawn(&pid, self, NULL, NULL, args, NULL) == 0, "spawned the child");
    waitpid(pid, &status, 0);
    check(WIFEXITED(status) && WEXITSTATUS(status) == 0, "the child passed");
    check(px[0] == 0xffaabbcc, "sees the child's write");
    verify(s, 1);
    printf("%d failures\n", failures);
    return failures != 0;
}
