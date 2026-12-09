// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// dmabuf-spike: can the ES device's textures be exported as dma-bufs and imported again
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *EGLDisplay, *EGLContext, *EGLConfig, *EGLImage, *EGLSurface;
typedef int32_t EGLint;
typedef unsigned EGLBoolean, EGLenum;

#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#define EGL_NONE 0x3038
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES3_BIT 0x40
#define EGL_EXTENSIONS 0x3055
#define EGL_GL_TEXTURE_2D 0x30B1
#define EGL_LINUX_DMA_BUF_EXT 0x3270
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056
#define EGL_LINUX_DRM_FOURCC_EXT 0x3271
#define EGL_DMA_BUF_PLANE0_FD_EXT 0x3272
#define EGL_DMA_BUF_PLANE0_OFFSET_EXT 0x3273
#define EGL_DMA_BUF_PLANE0_PITCH_EXT 0x3274
#define EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT 0x3443
#define EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT 0x3444

int main(void)
{
    void *egl = dlopen("/usr/lib/libEGL.1.dylib", RTLD_NOW);
    void *(*getProc)(const char *) = dlsym(egl, "eglGetProcAddress");
    EGLDisplay (*getPlatformDisplay)(EGLenum, void *, const EGLint *) = dlsym(egl, "eglGetPlatformDisplay");
    EGLBoolean (*init)(EGLDisplay, EGLint *, EGLint *) = dlsym(egl, "eglInitialize");
    EGLBoolean (*bindAPI)(EGLenum) = dlsym(egl, "eglBindAPI");
    EGLBoolean (*chooseConfig)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) = dlsym(egl, "eglChooseConfig");
    EGLContext (*createContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *) = dlsym(egl, "eglCreateContext");
    EGLBoolean (*makeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = dlsym(egl, "eglMakeCurrent");
    const char *(*queryString)(EGLDisplay, EGLint) = dlsym(egl, "eglQueryString");
    EGLImage (*createImage)(EGLDisplay, EGLContext, EGLenum, void *, const EGLint *) = NULL;
    EGLint (*getError)(void) = dlsym(egl, "eglGetError");
    EGLDisplay dpy = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    EGLint major, minor, n = 0;
    EGLint cfgAttr[] = { 0x3033, 1, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_NONE };
    EGLint ctxAttr[] = { EGL_CONTEXT_MAJOR_VERSION, 3, 0x30FB, 0, EGL_NONE };
    EGLConfig config;
    createImage = getProc("eglCreateImageKHR");

    if (!dpy || !init(dpy, &major, &minor))
        return printf("no display\n"), 1;
    bindAPI(EGL_OPENGL_ES_API);
    if (!chooseConfig(dpy, cfgAttr, &config, 1, &n) || n < 1)
        return printf("no config\n"), 1;
    EGLContext ctx = createContext(dpy, config, NULL, ctxAttr);
    if (!ctx || !makeCurrent(dpy, NULL, NULL, ctx))
        return printf("no context\n"), 1;
    printf("egl extensions: %s\n", queryString(dpy, EGL_EXTENSIONS));

    void (*genTextures)(int, unsigned *) = getProc("glGenTextures");
    void (*bindTexture)(unsigned, unsigned) = getProc("glBindTexture");
    void (*texImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *) = getProc("glTexImage2D");
    const unsigned char *(*getString)(unsigned) = getProc("glGetString");
    unsigned tex;
    unsigned char *px = calloc(64 * 64, 4);

    printf("renderer %s\n", getString(0x1F01));
    genTextures(1, &tex), bindTexture(0xDE1, tex);
    texImage2D(0xDE1, 0, 0x1908, 64, 64, 0, 0x1908, 0x1401, px);
    EGLImage img = createImage(dpy, ctx, EGL_GL_TEXTURE_2D, (void *)(uintptr_t)tex, (EGLint[]){ EGL_NONE });
    printf("image %p error %x\n", img, getError());

    EGLBoolean (*query)(EGLDisplay, EGLImage, int *, int *, uint64_t *) = getProc("eglExportDMABUFImageQueryMESA");
    EGLBoolean (*exp)(EGLDisplay, EGLImage, int *, EGLint *, EGLint *) = getProc("eglExportDMABUFImageMESA");
    int fourcc = 0, planes = 0;
    uint64_t mod = 0;
    int fd = -1;
    EGLint stride = 0, offset = 0;

    if (!query || !exp)
        return printf("no dma-buf export\n"), 1;
    if (!query(dpy, img, &fourcc, &planes, &mod))
        return printf("query failed %x\n", getError()), 1;
    printf("fourcc %.4s planes %d modifier %llx\n", (char *)&fourcc, planes, (unsigned long long)mod);
    if (!exp(dpy, img, &fd, &stride, &offset))
        return printf("export failed %x\n", getError()), 1;
    printf("fd %d stride %d offset %d\n", fd, stride, offset);

    EGLint attrs[] = { EGL_WIDTH, 64, EGL_HEIGHT, 64, EGL_LINUX_DRM_FOURCC_EXT, fourcc, EGL_DMA_BUF_PLANE0_FD_EXT, fd,
                       EGL_DMA_BUF_PLANE0_OFFSET_EXT, offset, EGL_DMA_BUF_PLANE0_PITCH_EXT, stride,
                       EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, (EGLint)(mod & 0xffffffff), EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, (EGLint)(mod >> 32), EGL_NONE };
    EGLImage back = createImage(dpy, NULL, EGL_LINUX_DMA_BUF_EXT, NULL, attrs);
    printf("reimport %p error %x\n", back, getError());
    return back ? 0 : 1;
}
