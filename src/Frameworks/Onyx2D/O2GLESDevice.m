// O2GLESDevice.m - the process-wide OpenGL ES 3.0 device behind Onyx2D's GPU backend
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Onyx2D/O2GLESDevice.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// the EGL and GL entry points used here are looked up at run time, as CGL does: a machine without Mesa's libraries
// has no device, not a link failure. Types and values are the public ABI.
typedef void *EGLDisplay;
typedef void *EGLContext;
typedef void *EGLSurface;
typedef void *EGLConfig;
typedef int EGLint;
typedef unsigned EGLBoolean;
typedef unsigned EGLenum;
typedef void *EGLDeviceEXT;
typedef intptr_t EGLAttrib;

#define EGL_NONE 0x3038
#define EGL_SURFACE_TYPE 0x3033
#define EGL_PBUFFER_BIT 0x0001
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_ES3_BIT 0x0040
#define EGL_OPENGL_ES_API 0x30A0
#define EGL_EXTENSIONS 0x3055
#define EGL_WIDTH 0x3057
#define EGL_DRAW 0x3059
#define EGL_READ 0x305A
#define EGL_HEIGHT 0x3056
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#define EGL_CONTEXT_MINOR_VERSION 0x30FB
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#define EGL_PLATFORM_DEVICE_EXT 0x313F
#define EGL_DEVICE_EXT 0x322C
#define EGL_DRM_RENDER_NODE_FILE_EXT 0x3377
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_EXTENSIONS 0x1F03
// EGL_EXT_create_context_robustness, the GL ES form of reset notification
#define EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_EXT 0x3138
#define EGL_LOSE_CONTEXT_ON_RESET_EXT 0x31BF
#define GL_UNKNOWN_CONTEXT_RESET 0x8255

struct O2GLESDevice {
    void *egl;
    EGLDisplay display;
    EGLContext context;
    EGLSurface pbuffer;
    char description[256];
    char renderNode[64];
    EGLBoolean (*eglMakeCurrent)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
    EGLContext (*eglGetCurrentContext)(void);
    EGLDisplay (*eglGetCurrentDisplay)(void);
    EGLSurface (*eglGetCurrentSurface)(EGLint);
    const unsigned char *(*glGetString)(unsigned);
    struct O2GLESFunctions gl;
    int hasBGRA;
    void *(*eglGetProcAddress)(const char *);
    // what a lost context is replaced with: the config it was made from and the calls that make another
    EGLConfig config;
    EGLContext (*eglCreateContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *);
    EGLBoolean (*eglDestroyContext)(EGLDisplay, EGLContext);
    int robust;
    unsigned (*glGetGraphicsResetStatus)(void);
    // counts the contexts this device has had, GL names made under an older one mean nothing now
    unsigned generation;
    unsigned checks, simulateAfter;
    void (*resetHandler)(void);
};

static struct O2GLESDevice device;
static char failure[256];
static pthread_once_t once = PTHREAD_ONCE_INIT;
static int usable;

// the context the calling thread had current before the device's, an app's OpenGL context stays current while its windows draw
static _Thread_local struct {
    EGLDisplay display;
    EGLSurface draw, read;
    EGLContext context;
} caller;
// how often this thread holds the device lock. QuartzCore draws without it and puts the caller's context back itself
static _Thread_local int threadDepth;

static void saveCaller(O2GLESDevice *self)
{
    caller.context = self->eglGetCurrentContext();
    if (caller.context == NULL)
        return;
    caller.display = self->eglGetCurrentDisplay();
    caller.draw = self->eglGetCurrentSurface(EGL_DRAW);
    caller.read = self->eglGetCurrentSurface(EGL_READ);
}

static void restoreCaller(O2GLESDevice *self)
{
    if (caller.context == NULL)
        return;
    // one made current since then stays
    if (self->eglGetCurrentContext() == self->context)
        self->eglMakeCurrent(caller.display, caller.draw, caller.read, caller.context);
    caller.context = NULL;
}

O2BackendMode O2GraphicsBackendMode(void)
{
    static int mode = -1;

    if (mode < 0) {
        const char *value = getenv("PD_O2_BACKEND");

        if (value != NULL && strcmp(value, "gles") == 0)
            mode = kO2BackendGLES;
        else if (value != NULL && strcmp(value, "software") == 0)
            mode = kO2BackendSoftware;
        else
            mode = kO2BackendAuto;
    }
    return (O2BackendMode)mode;
}

static int refuse(const char *format, const char *detail)
{
    snprintf(failure, sizeof(failure), format, detail != NULL ? detail : "");
    if (getenv("PD_O2_TRACE") != NULL)
        fprintf(stderr, "Onyx2D: no GLES device: %s\n", failure);
    return 0;
}

// virgl is a device here: measured in a PD VM on virgl over an RX 7800 XT (2026-11), GPU ops win where the result stays on the GPU (scaled image 24 ms to 0.7 ms,
// gradient 44 to 6, 400 controls 1300 to 180 with the native path) but each read back waits on the host (25-45 ms per flush of typed text against 0.1-0.8 ms
// on the CPU), so a window that cannot be shown from its GPU buffer leaves the GPU, see O2WindowContextAbandonGPU
static int hasCPURenderer(const char *renderer)
{
    return strstr(renderer, "llvmpipe") != NULL || strstr(renderer, "softpipe") != NULL || strstr(renderer, "swrast") != NULL ||
        strstr(renderer, "Software") != NULL;
}

// how many render nodes this process can open
static int renderNodes(void)
{
    int nodes = 0;

    for (int i = 128; i < 136; i++) {
        char path[32];

        snprintf(path, sizeof(path), "/dev/dri/renderD%d", i);
        if (access(path, R_OK | W_OK) == 0)
            nodes++;
    }
    return nodes;
}

// auto without anything a GPU needs is answered before any library is loaded: no usable render node, or software rendering asked for
static int plausibleGPU(void)
{
    if (getenv("LIBGL_ALWAYS_SOFTWARE") != NULL || getenv("GALLIUM_DRIVER") != NULL)
        return 0;
    return renderNodes() > 0;
}

static int readNode(const char *file, char *node, unsigned long size)
{
    FILE *f = fopen(file, "r");
    char line[64];
    size_t length;

    if (f == NULL)
        return 0;
    if (fgets(line, sizeof(line), f) == NULL) {
        fclose(f);
        return 0;
    }
    fclose(f);
    length = strcspn(line, "\r\n");
    line[length] = 0;
    if (strncmp(line, "/dev/dri/renderD", 16) != 0 || length >= size)
        return 0;
    memcpy(node, line, length + 1);
    return 1;
}

const char *O2CompositorRenderNode(char *node, unsigned long size)
{
    const char *value = getenv("PD_RENDER_NODE");
    const char *dir = getenv("XDG_RUNTIME_DIR");
    char path[256];

    if (node == NULL || size == 0)
        return NULL;
    if (value != NULL && strncmp(value, "/dev/dri/renderD", 16) == 0 && strlen(value) < size) {
        memcpy(node, value, strlen(value) + 1);
        return node;
    }
    if (dir != NULL && *dir) {
        snprintf(path, sizeof(path), "%s/argon-gpu", dir);
        if (readNode(path, node, size))
            return node;
    }
    snprintf(path, sizeof(path), "/var/run/user/%u/argon-gpu", (unsigned)getuid());
    if (readNode(path, node, size))
        return node;
    if (getuid() != 0 && readNode("/var/run/user/0/argon-gpu", node, size))
        return node;
    return NULL;
}

// the EGL device whose render node is node, through EGL_EXT_device_enumeration
static EGLDeviceEXT findDevice(void *(*getProcAddress)(const char *), const char *node)
{
    EGLBoolean (*queryDevices)(EGLint, EGLDeviceEXT *, EGLint *) = getProcAddress("eglQueryDevicesEXT");
    const char *(*queryDeviceString)(EGLDeviceEXT, EGLint) = getProcAddress("eglQueryDeviceStringEXT");
    EGLDeviceEXT devices[16];
    EGLint count = 0;

    if (queryDevices == NULL || queryDeviceString == NULL || !queryDevices(16, devices, &count))
        return NULL;
    for (EGLint i = 0; i < count; i++) {
        const char *extensions = queryDeviceString(devices[i], EGL_EXTENSIONS);
        const char *file;

        if (extensions == NULL || strstr(extensions, "EGL_EXT_device_drm_render_node") == NULL)
            continue;
        file = queryDeviceString(devices[i], EGL_DRM_RENDER_NODE_FILE_EXT);
        if (file != NULL && strcmp(file, node) == 0)
            return devices[i];
    }
    return NULL;
}

// the render node behind an initialized display, EGL_EXT_device_query
static void learnRenderNode(void *(*getProcAddress)(const char *))
{
    EGLBoolean (*queryDisplayAttrib)(EGLDisplay, EGLint, EGLAttrib *) = getProcAddress("eglQueryDisplayAttribEXT");
    const char *(*queryDeviceString)(EGLDeviceEXT, EGLint) = getProcAddress("eglQueryDeviceStringEXT");
    EGLAttrib value = 0;
    const char *extensions, *file;

    if (device.renderNode[0] || queryDisplayAttrib == NULL || queryDeviceString == NULL || !queryDisplayAttrib(device.display, EGL_DEVICE_EXT, &value) || !value)
        return;
    extensions = queryDeviceString((EGLDeviceEXT)value, EGL_EXTENSIONS);
    if (extensions == NULL || strstr(extensions, "EGL_EXT_device_drm_render_node") == NULL)
        return;
    file = queryDeviceString((EGLDeviceEXT)value, EGL_DRM_RENDER_NODE_FILE_EXT);
    if (file != NULL && strncmp(file, "/dev/dri/renderD", 16) == 0)
        snprintf(device.renderNode, sizeof(device.renderNode), "%s", file);
}

static const EGLint contextAttributes[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE };

// a robust context where EGL offers one: radeonsi aborts the process on a GPU reset unless the context asked to be told
// (amdgpu_ctx_set_sw_reset_status, PIPE_CONTEXT_LOSE_CONTEXT_ON_RESET), a robust one reports it through glGetGraphicsResetStatus
static EGLContext createDeviceContext(const char *extensions)
{
    EGLContext context = NULL;

    device.robust = 0;
    if (extensions != NULL && strstr(extensions, "EGL_EXT_create_context_robustness") != NULL && getenv("PD_O2_NO_ROBUST") == NULL) {
        const EGLint robust[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0,
            EGL_CONTEXT_OPENGL_RESET_NOTIFICATION_STRATEGY_EXT, EGL_LOSE_CONTEXT_ON_RESET_EXT, EGL_NONE };

        context = device.eglCreateContext(device.display, device.config, NULL, robust);
        device.robust = context != NULL;
    }
    if (context == NULL)
        context = device.eglCreateContext(device.display, device.config, NULL, contextAttributes);
    return context;
}

// a thread leaves the context current after its op, so another one that draws next needs it current on both. The op lock
// keeps them apart. Our Mesa's own call, without it the second thread only gets the context when it waited for the lock
static void shareContextThreads(EGLContext context)
{
    EGLBoolean (*share)(EGLDisplay, EGLContext) = dlsym(device.egl, "eglPDShareContextThreads");

    if (share != NULL)
        share(device.display, context);
}

static int openDevice(void)
{
    EGLDisplay (*getPlatformDisplay)(EGLenum, void *, const EGLint *);
    EGLDisplay (*getDisplay)(void *);
    EGLBoolean (*initialize)(EGLDisplay, EGLint *, EGLint *);
    EGLBoolean (*bindAPI)(EGLenum);
    EGLBoolean (*chooseConfig)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *);
    EGLContext (*createContext)(EGLDisplay, EGLConfig, EGLContext, const EGLint *);
    EGLSurface (*createPbuffer)(EGLDisplay, EGLConfig, const EGLint *);
    const char *(*queryString)(EGLDisplay, EGLint);
    void *(*getProcAddress)(const char *);
    const EGLint configAttributes[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_NONE };
    const EGLint pbufferAttributes[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
    EGLConfig config;
    EGLint configCount = 0;
    const char *extensions, *renderer, *version;
    int surfaceless;

    device.egl = dlopen("/usr/lib/libEGL.1.dylib", RTLD_NOW | RTLD_LOCAL);
    if (device.egl == NULL)
        return refuse("libEGL is not available%s", NULL);
    getPlatformDisplay = dlsym(device.egl, "eglGetPlatformDisplay");
    getDisplay = dlsym(device.egl, "eglGetDisplay");
    initialize = dlsym(device.egl, "eglInitialize");
    bindAPI = dlsym(device.egl, "eglBindAPI");
    chooseConfig = dlsym(device.egl, "eglChooseConfig");
    createContext = dlsym(device.egl, "eglCreateContext");
    createPbuffer = dlsym(device.egl, "eglCreatePbufferSurface");
    queryString = dlsym(device.egl, "eglQueryString");
    getProcAddress = dlsym(device.egl, "eglGetProcAddress");
    device.eglGetProcAddress = getProcAddress;
    device.eglMakeCurrent = dlsym(device.egl, "eglMakeCurrent");
    device.eglGetCurrentContext = dlsym(device.egl, "eglGetCurrentContext");
    device.eglGetCurrentDisplay = dlsym(device.egl, "eglGetCurrentDisplay");
    device.eglGetCurrentSurface = dlsym(device.egl, "eglGetCurrentSurface");
    if (initialize == NULL || bindAPI == NULL || chooseConfig == NULL || createContext == NULL || createPbuffer == NULL ||
        queryString == NULL || getProcAddress == NULL || device.eglMakeCurrent == NULL || device.eglGetCurrentContext == NULL ||
        device.eglGetCurrentDisplay == NULL || device.eglGetCurrentSurface == NULL || (getPlatformDisplay == NULL && getDisplay == NULL))
        return refuse("libEGL lacks entry points%s", NULL);

    // with several GPUs a window's dma-buf is only shown if it comes from the compositor's GPU: on a Ryzen iGPU plus RX 7800 XT
    // surfaceless took the first node, the iGPU, and the 7800 XT rejected the compositor's next submission (amdgpu EBUSY, Mesa
    // aborted). So the device is the compositor's render node, and auto draws on the CPU when that cannot be matched.
    // PD_O2_BACKEND=gles takes surfaceless's choice then
    if (renderNodes() > 1) {
        char node[64];
        EGLDeviceEXT match = NULL;

        if (O2CompositorRenderNode(node, sizeof(node)) == NULL) {
            if (O2GraphicsBackendMode() == kO2BackendAuto)
                return refuse("several render nodes and the compositor names none%s", NULL);
        } else if (getPlatformDisplay == NULL || (match = findDevice(getProcAddress, node)) == NULL) {
            if (O2GraphicsBackendMode() == kO2BackendAuto)
                return refuse("no EGL device for the compositor's %s", node);
        } else {
            device.display = getPlatformDisplay(EGL_PLATFORM_DEVICE_EXT, match, NULL);
            snprintf(device.renderNode, sizeof(device.renderNode), "%s", node);
            if (device.display == NULL && O2GraphicsBackendMode() == kO2BackendAuto)
                return refuse("no EGL display on the compositor's %s", node);
        }
    }
    // surfaceless needs no window system, so it works with no display server at all
    if (device.display == NULL && getPlatformDisplay != NULL) {
        device.renderNode[0] = 0;
        device.display = getPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    }
    if (device.display == NULL && getDisplay != NULL)
        device.display = getDisplay(NULL);
    if (device.display == NULL || !initialize(device.display, NULL, NULL))
        return refuse("no EGL display%s", NULL);
    learnRenderNode(getProcAddress);
    if (!bindAPI(EGL_OPENGL_ES_API))
        return refuse("no OpenGL ES API%s", NULL);
    if (!chooseConfig(device.display, configAttributes, &config, 1, &configCount) || configCount < 1)
        return refuse("no ES 3.0 config%s", NULL);
    extensions = queryString(device.display, EGL_EXTENSIONS);
    device.config = config;
    device.eglCreateContext = createContext;
    device.eglDestroyContext = dlsym(device.egl, "eglDestroyContext");
    device.context = createDeviceContext(extensions);
    if (device.context == NULL)
        return refuse("no ES 3.0 context%s", NULL);
    shareContextThreads(device.context);

    surfaceless = extensions != NULL && strstr(extensions, "EGL_KHR_surfaceless_context") != NULL;
    if (!surfaceless) {
        device.pbuffer = createPbuffer(device.display, config, pbufferAttributes);
        if (device.pbuffer == NULL)
            return refuse("no surface for the context%s", NULL);
    }
    saveCaller(&device);
    if (!device.eglMakeCurrent(device.display, device.pbuffer, device.pbuffer, device.context))
        return refuse("the context cannot be made current%s", NULL);

    device.glGetString = getProcAddress("glGetString");
    if (device.glGetString == NULL)
        return refuse("no glGetString%s", NULL);
#define LOAD(name) if ((device.gl.name = getProcAddress("gl" #name)) == NULL) return refuse("no gl" #name "%s", NULL)
    LOAD(GenTextures); LOAD(DeleteTextures); LOAD(BindTexture); LOAD(TexImage2D); LOAD(TexSubImage2D); LOAD(TexParameteri);
    LOAD(GenFramebuffers); LOAD(DeleteFramebuffers); LOAD(BindFramebuffer); LOAD(FramebufferTexture2D); LOAD(CheckFramebufferStatus);
    LOAD(Viewport); LOAD(Scissor); LOAD(Enable); LOAD(Disable); LOAD(ClearColor); LOAD(Clear); LOAD(ReadPixels);
    LOAD(PixelStorei); LOAD(Finish); LOAD(GetError);
    LOAD(CreateShader); LOAD(DeleteShader); LOAD(ShaderSource); LOAD(CompileShader); LOAD(GetShaderiv); LOAD(GetShaderInfoLog);
    LOAD(CreateProgram); LOAD(AttachShader); LOAD(LinkProgram); LOAD(GetProgramiv); LOAD(GetProgramInfoLog); LOAD(UseProgram);
    LOAD(GetUniformLocation); LOAD(Uniform1i); LOAD(Uniform2f); LOAD(Uniform4f); LOAD(Uniform4ui); LOAD(Uniform4i); LOAD(DrawArrays);
    LOAD(CopyTexSubImage2D); LOAD(ActiveTexture);
    LOAD(GenBuffers); LOAD(DeleteBuffers); LOAD(BindBuffer); LOAD(BufferData); LOAD(VertexAttribPointer); LOAD(EnableVertexAttribArray);
    LOAD(DisableVertexAttribArray); LOAD(BlendFunc); LOAD(Uniform3f); LOAD(Uniform1f);
    LOAD(GetIntegerv); LOAD(GenRenderbuffers); LOAD(DeleteRenderbuffers); LOAD(BindRenderbuffer); LOAD(RenderbufferStorageMultisample);
    LOAD(FramebufferRenderbuffer); LOAD(BlitFramebuffer); LOAD(StencilFunc); LOAD(StencilOp); LOAD(StencilOpSeparate); LOAD(ColorMask); LOAD(ClearStencil);
#undef LOAD
    {
        const char *glExtensions = (const char *)device.glGetString(GL_EXTENSIONS);

        device.hasBGRA = glExtensions != NULL && strstr(glExtensions, "GL_EXT_texture_format_BGRA8888") != NULL;
    }
    device.glGetGraphicsResetStatus = getProcAddress("glGetGraphicsResetStatusEXT");
    if (device.glGetGraphicsResetStatus == NULL)
        device.glGetGraphicsResetStatus = getProcAddress("glGetGraphicsResetStatusKHR");
    {
        const char *simulate = getenv("PD_O2_SIMULATE_RESET");

        device.simulateAfter = simulate != NULL ? (unsigned)atoi(simulate) : 0;
    }
    renderer = (const char *)device.glGetString(GL_RENDERER);
    version = (const char *)device.glGetString(GL_VERSION);
    if (renderer == NULL || version == NULL)
        return refuse("the context answers no strings%s", NULL);
    snprintf(device.description, sizeof(device.description), "%s, %s", renderer, version);
    if (strstr(version, "OpenGL ES 3") == NULL)
        return refuse("not OpenGL ES 3: %s", device.description);
    if (O2GraphicsBackendMode() == kO2BackendAuto && hasCPURenderer(renderer))
        return refuse("a CPU renderer: %s", device.description);
    if (getenv("PD_O2_TRACE") != NULL)
        fprintf(stderr, "Onyx2D: GLES device %s on %s%s\n", device.description, device.renderNode[0] ? device.renderNode : "an unknown node",
            device.robust ? ", robust" : "");
    return 1;
}

static void initialize(void)
{
    if (O2GraphicsBackendMode() == kO2BackendSoftware) {
        snprintf(failure, sizeof(failure), "PD_O2_BACKEND is software");
        return;
    }
    // the probe starts the first time a window or a layer asks, once per process, and costs nothing where there is no render node
    if (O2GraphicsBackendMode() == kO2BackendAuto && !plausibleGPU()) {
        snprintf(failure, sizeof(failure), "no GPU render node");
        return;
    }
    usable = openDevice();
    if (device.context != NULL)
        restoreCaller(&device);
    if (!usable)
        device.eglMakeCurrent = NULL;
}

O2GLESDevice *O2GLESDeviceShared(void)
{
    pthread_once(&once, initialize);
    return usable ? &device : NULL;
}

const char *O2GLESDeviceRenderNode(O2GLESDevice *self)
{
    return self != NULL && self->renderNode[0] ? self->renderNode : NULL;
}

const char *O2GLESDeviceDescription(void)
{
    pthread_once(&once, initialize);
    return usable ? device.description : failure;
}

int O2GLESDeviceMakeCurrent(O2GLESDevice *self)
{
    if (self == NULL || self->context == NULL)
        return 0;
    // other code in the process (CGL contexts) makes its own context current on this thread, so ask EGL rather than remember
    if (self->eglGetCurrentContext() == self->context)
        return 1;
    if (threadDepth > 0)
        saveCaller(self);
    else
        caller.context = NULL;
    if (!self->eglMakeCurrent(self->display, self->pbuffer, self->pbuffer, self->context)) {
        if (getenv("PD_O2_TRACE") != NULL)
            fprintf(stderr, "Onyx2D: the GL context is busy on another thread\n");
        return 0;
    }
    return 1;
}

const struct O2GLESFunctions *O2GLESDeviceFunctions(O2GLESDevice *self)
{
    return self != NULL ? &self->gl : NULL;
}

int O2GLESDeviceHasBGRA(O2GLESDevice *self)
{
    return self != NULL && self->hasBGRA;
}

#define EGL_GL_TEXTURE_2D_KHR 0x30B1

int O2GLESDeviceExportTexture(O2GLESDevice *self, unsigned texture, struct O2GLESDMABuf *out)
{
    void *(*createImage)(EGLDisplay, EGLContext, EGLenum, void *, const EGLint *);
    EGLBoolean (*destroyImage)(EGLDisplay, void *);
    EGLBoolean (*query)(EGLDisplay, void *, int *, int *, unsigned long long *);
    EGLBoolean (*export)(EGLDisplay, void *, int *, EGLint *, EGLint *);
    const EGLint none[] = { EGL_NONE };
    int fourcc = 0, planes = 0;
    unsigned long long modifier = 0;
    struct O2GLESDMABuf buffer = { .fd = -1 };
    void *image;
    int ok;

    if (self == NULL || self->eglGetProcAddress == NULL || !O2GLESDeviceMakeCurrent(self))
        return 0;
    createImage = self->eglGetProcAddress("eglCreateImageKHR");
    destroyImage = self->eglGetProcAddress("eglDestroyImageKHR");
    query = self->eglGetProcAddress("eglExportDMABUFImageQueryMESA");
    export = self->eglGetProcAddress("eglExportDMABUFImageMESA");
    if (createImage == NULL || destroyImage == NULL || query == NULL || export == NULL)
        return 0;
    image = createImage(self->display, self->context, EGL_GL_TEXTURE_2D_KHR, (void *)(uintptr_t)texture, none);
    if (image == NULL)
        return 0;
    // Mesa can change the backing allocation when it exports the descriptor.
    ok = query(self->display, image, NULL, &planes, NULL) && planes == 1 &&
        export(self->display, image, &buffer.fd, &buffer.stride, &buffer.offset) && buffer.fd >= 0 &&
        query(self->display, image, &fourcc, NULL, &modifier);
    destroyImage(self->display, image);
    if (!ok) {
        if (buffer.fd >= 0)
            close(buffer.fd);
        return 0;
    }
    buffer.fourcc = (unsigned)fourcc;
    buffer.modifier = modifier;
    *out = buffer;
    return 1;
}

#define EGL_LINUX_DMA_BUF_EXT 0x3270
#define EGL_LINUX_DRM_FOURCC_EXT 0x3271
#define EGL_DMA_BUF_PLANE0_FD_EXT 0x3272
#define EGL_DMA_BUF_PLANE0_OFFSET_EXT 0x3273
#define EGL_DMA_BUF_PLANE0_PITCH_EXT 0x3274
#define EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT 0x3443
#define EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT 0x3444

int O2GLESDeviceImportTexture(O2GLESDevice *self, unsigned texture, const struct O2GLESDMABuf *buf, int width, int height)
{
    void *(*createImage)(EGLDisplay, EGLContext, EGLenum, void *, const EGLint *);
    EGLBoolean (*destroyImage)(EGLDisplay, void *);
    void (*target)(unsigned, void *);
    void *image;
    EGLint attributes[] = { EGL_WIDTH, width, EGL_HEIGHT, height, EGL_LINUX_DRM_FOURCC_EXT, (EGLint)buf->fourcc,
        EGL_DMA_BUF_PLANE0_FD_EXT, buf->fd, EGL_DMA_BUF_PLANE0_OFFSET_EXT, buf->offset, EGL_DMA_BUF_PLANE0_PITCH_EXT, buf->stride,
        EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT, (EGLint)(buf->modifier & 0xffffffffu), EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT, (EGLint)(buf->modifier >> 32),
        EGL_NONE };

    if (self == NULL || self->eglGetProcAddress == NULL || !O2GLESDeviceMakeCurrent(self))
        return 0;
    createImage = self->eglGetProcAddress("eglCreateImageKHR");
    destroyImage = self->eglGetProcAddress("eglDestroyImageKHR");
    target = self->eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (createImage == NULL || destroyImage == NULL || target == NULL)
        return 0;
    image = createImage(self->display, NULL, EGL_LINUX_DMA_BUF_EXT, NULL, attributes);
    if (image == NULL)
        return 0;
    self->gl.GetError();
    self->gl.BindTexture(O2GL_TEXTURE_2D, texture);
    target(O2GL_TEXTURE_2D, image);
    destroyImage(self->display, image);
    return self->gl.GetError() == 0;
}

int O2GLESDeviceReadbackIsSlow(O2GLESDevice *self)
{
    return self != NULL && strstr(self->description, "virgl") != NULL;
}

static pthread_mutex_t opLock;
static pthread_once_t opLockOnce = PTHREAD_ONCE_INIT;
static int opDepth;
static int opWaiters;

static void opLockInit(void)
{
    pthread_mutexattr_t attr;

    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&opLock, &attr);
}

void O2GLESDeviceLock(O2GLESDevice *self)
{
    pthread_once(&opLockOnce, opLockInit);
    __atomic_add_fetch(&opWaiters, 1, __ATOMIC_SEQ_CST);
    pthread_mutex_lock(&opLock);
    __atomic_sub_fetch(&opWaiters, 1, __ATOMIC_SEQ_CST);
    opDepth++;
    threadDepth++;
}

void O2GLESDeviceUnlock(O2GLESDevice *self)
{
    threadDepth--;
    if (--opDepth == 0 && self != NULL) {
        restoreCaller(self);
        if (__atomic_load_n(&opWaiters, __ATOMIC_SEQ_CST) > 0 && self->eglGetCurrentContext() == self->context)
            self->eglMakeCurrent(self->display, NULL, NULL, NULL);
    }
    pthread_mutex_unlock(&opLock);
}

unsigned O2GLESDeviceGeneration(O2GLESDevice *self)
{
    return self != NULL ? self->generation : 0;
}

void O2GLESDeviceSetResetHandler(O2GLESDevice *self, void (*handler)(void))
{
    if (self != NULL)
        self->resetHandler = handler;
}

int O2GLESDeviceCheckReset(O2GLESDevice *self)
{
    const char *(*queryString)(EGLDisplay, EGLint);
    unsigned status = 0;
    EGLContext context;

    if (self == NULL)
        return 0;
    O2GLESDeviceLock(self);
    // a context that could not be replaced last time is tried again
    if (self->context != NULL) {
        if (!O2GLESDeviceMakeCurrent(self)) {
            O2GLESDeviceUnlock(self);
            return 0;
        }
        if (self->robust && self->glGetGraphicsResetStatus != NULL)
            status = self->glGetGraphicsResetStatus();
        // PD_O2_SIMULATE_RESET=N: the Nth check reports a reset, once, for testing where no GPU reset can be forced
        if (status == 0 && self->simulateAfter != 0 && ++self->checks == self->simulateAfter)
            status = GL_UNKNOWN_CONTEXT_RESET;
        if (status == 0) {
            O2GLESDeviceUnlock(self);
            return 0;
        }
        fprintf(stderr, "Onyx2D: the GPU was reset (status 0x%x), the GL context is replaced and windows redraw\n", status);
        self->eglMakeCurrent(self->display, NULL, NULL, NULL);
        if (self->eglDestroyContext != NULL)
            self->eglDestroyContext(self->display, self->context);
        self->context = NULL;
        // every GL name made so far belongs to the lost context
        self->generation++;
    }
    queryString = dlsym(self->egl, "eglQueryString");
    context = createDeviceContext(queryString != NULL ? queryString(self->display, EGL_EXTENSIONS) : NULL);
    if (context != NULL && self->eglMakeCurrent(self->display, self->pbuffer, self->pbuffer, context))
        shareContextThreads(self->context = context);
    else {
        if (context != NULL && self->eglDestroyContext != NULL)
            self->eglDestroyContext(self->display, context);
        fprintf(stderr, "Onyx2D: no new GL context after the reset yet, windows draw on the CPU\n");
    }
    O2GLESDeviceUnlock(self);
    if (self->resetHandler != NULL)
        self->resetHandler();
    return 1;
}
