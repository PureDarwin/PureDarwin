// O2GLESDevice.h - the process-wide OpenGL ES 3.0 device behind Onyx2D's GPU backend
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Onyx2D/O2Geometry.h>

typedef enum {
    kO2BackendSoftware,
    kO2BackendGLES,
    kO2BackendAuto,
} O2BackendMode;

typedef struct O2GLESDevice O2GLESDevice;

// PD_O2_BACKEND=software|gles|auto, auto when unset: auto uses a real GPU and stays on the CPU rasteriser without one (no render node, llvmpipe,
// virgl), gles takes any ES 3.0 device, software never looks
ONYX2D_EXPORT O2BackendMode O2GraphicsBackendMode(void);

// the shared device, NULL when the mode is software or no usable device exists, the answer is decided once per process
ONYX2D_EXPORT O2GLESDevice *O2GLESDeviceShared(void);

// why the device is what it is: its renderer and version, or the reason there is none
ONYX2D_EXPORT const char *O2GLESDeviceDescription(void);

// the render node the device draws on ("/dev/dri/renderD129"), NULL when it is not known. Its dma-bufs are only shown on the same GPU
ONYX2D_EXPORT const char *O2GLESDeviceRenderNode(O2GLESDevice *self);

// the render node the compositor draws on, from PD_RENDER_NODE or the argon-gpu file neuswc writes in the runtime directory, NULL when
// neither names one. Copied into node
ONYX2D_EXPORT const char *O2CompositorRenderNode(char *node, unsigned long size);

// makes the device's context current on the calling thread
ONYX2D_EXPORT int O2GLESDeviceMakeCurrent(O2GLESDevice *self);

// the ES 3.0 entry points the backend draws with, looked up through eglGetProcAddress
struct O2GLESFunctions {
    void (*GenTextures)(int, unsigned *);
    void (*DeleteTextures)(int, const unsigned *);
    void (*BindTexture)(unsigned, unsigned);
    void (*TexImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
    void (*TexSubImage2D)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
    void (*TexParameteri)(unsigned, unsigned, int);
    void (*GenFramebuffers)(int, unsigned *);
    void (*DeleteFramebuffers)(int, const unsigned *);
    void (*BindFramebuffer)(unsigned, unsigned);
    void (*FramebufferTexture2D)(unsigned, unsigned, unsigned, unsigned, int);
    unsigned (*CheckFramebufferStatus)(unsigned);
    void (*Viewport)(int, int, int, int);
    void (*Scissor)(int, int, int, int);
    void (*Enable)(unsigned);
    void (*Disable)(unsigned);
    void (*ClearColor)(float, float, float, float);
    void (*Clear)(unsigned);
    void (*ReadPixels)(int, int, int, int, unsigned, unsigned, void *);
    void (*PixelStorei)(unsigned, int);
    void (*Finish)(void);
    unsigned (*GetError)(void);
    unsigned (*CreateShader)(unsigned);
    void (*DeleteShader)(unsigned);
    void (*ShaderSource)(unsigned, int, const char *const *, const int *);
    void (*CompileShader)(unsigned);
    void (*GetShaderiv)(unsigned, unsigned, int *);
    void (*GetShaderInfoLog)(unsigned, int, int *, char *);
    unsigned (*CreateProgram)(void);
    void (*AttachShader)(unsigned, unsigned);
    void (*LinkProgram)(unsigned);
    void (*GetProgramiv)(unsigned, unsigned, int *);
    void (*GetProgramInfoLog)(unsigned, int, int *, char *);
    void (*UseProgram)(unsigned);
    int (*GetUniformLocation)(unsigned, const char *);
    void (*Uniform1i)(int, int);
    void (*Uniform2f)(int, float, float);
    void (*Uniform4f)(int, float, float, float, float);
    void (*Uniform4ui)(int, unsigned, unsigned, unsigned, unsigned);
    void (*Uniform4i)(int, int, int, int, int);
    void (*DrawArrays)(unsigned, int, int);
    void (*CopyTexSubImage2D)(unsigned, int, int, int, int, int, int, int);
    void (*ActiveTexture)(unsigned);
    void (*GenBuffers)(int, unsigned *);
    void (*DeleteBuffers)(int, const unsigned *);
    void (*BindBuffer)(unsigned, unsigned);
    void (*BufferData)(unsigned, long, const void *, unsigned);
    void (*VertexAttribPointer)(unsigned, int, unsigned, unsigned char, int, const void *);
    void (*EnableVertexAttribArray)(unsigned);
    void (*DisableVertexAttribArray)(unsigned);
    void (*BlendFunc)(unsigned, unsigned);
    void (*Uniform3f)(int, float, float, float);
    void (*Uniform1f)(int, float);
    void (*GetIntegerv)(unsigned, int *);
    void (*GenRenderbuffers)(int, unsigned *);
    void (*DeleteRenderbuffers)(int, const unsigned *);
    void (*BindRenderbuffer)(unsigned, unsigned);
    void (*RenderbufferStorageMultisample)(unsigned, int, unsigned, int, int);
    void (*FramebufferRenderbuffer)(unsigned, unsigned, unsigned, unsigned);
    void (*BlitFramebuffer)(int, int, int, int, int, int, int, int, unsigned, unsigned);
    void (*StencilFunc)(unsigned, int, unsigned);
    void (*StencilOp)(unsigned, unsigned, unsigned);
    void (*StencilOpSeparate)(unsigned, unsigned, unsigned, unsigned);
    void (*ColorMask)(unsigned char, unsigned char, unsigned char, unsigned char);
    void (*ClearStencil)(int);
};

// the GL values the backend uses
#define O2GL_TEXTURE_2D 0x0DE1
#define O2GL_FRAMEBUFFER 0x8D40
#define O2GL_COLOR_ATTACHMENT0 0x8CE0
#define O2GL_FRAMEBUFFER_COMPLETE 0x8CD5
#define O2GL_BGRA_EXT 0x80E1
#define O2GL_UNSIGNED_BYTE 0x1401
#define O2GL_UNPACK_ROW_LENGTH 0x0CF2
#define O2GL_PACK_ROW_LENGTH 0x0D02
#define O2GL_UNPACK_ALIGNMENT 0x0CF5
#define O2GL_PACK_ALIGNMENT 0x0D05
#define O2GL_TEXTURE_MIN_FILTER 0x2801
#define O2GL_TEXTURE_MAG_FILTER 0x2800
#define O2GL_NEAREST 0x2600
#define O2GL_SCISSOR_TEST 0x0C11
#define O2GL_COLOR_BUFFER_BIT 0x4000
#define O2GL_VERTEX_SHADER 0x8B31
#define O2GL_FRAGMENT_SHADER 0x8B30
#define O2GL_COMPILE_STATUS 0x8B81
#define O2GL_LINK_STATUS 0x8B82
#define O2GL_TRIANGLE_STRIP 5
#define O2GL_TEXTURE0 0x84C0
#define O2GL_ARRAY_BUFFER 0x8892
#define O2GL_STREAM_DRAW 0x88E0
#define O2GL_FLOAT 0x1406
#define O2GL_TRIANGLES 4
#define O2GL_R8 0x8229
#define O2GL_RENDERBUFFER 0x8D41
#define O2GL_DEPTH24_STENCIL8 0x88F0
#define O2GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#define O2GL_RGBA8 0x8058
#define O2GL_STENCIL_TEST 0x0B90
#define O2GL_INCR_WRAP 0x8507
#define O2GL_DECR_WRAP 0x8508
#define O2GL_INVERT 0x150A
#define O2GL_KEEP 0x1E00
#define O2GL_ALWAYS 0x0207
#define O2GL_NOTEQUAL 0x0205
#define O2GL_FRONT 0x0404
#define O2GL_BACK 0x0405
#define O2GL_STENCIL_BUFFER_BIT 0x00000400
#define O2GL_MAX_SAMPLES 0x8D57
#define O2GL_READ_FRAMEBUFFER 0x8CA8
#define O2GL_DRAW_FRAMEBUFFER 0x8CA9
#define O2GL_BLEND 0x0BE2
#define O2GL_ONE 1
#define O2GL_ONE_MINUS_SRC_ALPHA 0x0303
#define O2GL_RED 0x1903

ONYX2D_EXPORT const struct O2GLESFunctions *O2GLESDeviceFunctions(O2GLESDevice *self);
// whether textures and reads can use the surface's BGRA byte order directly
ONYX2D_EXPORT int O2GLESDeviceHasBGRA(O2GLESDevice *self);

// a texture's storage as a dma-buf, the pixels shared and not copied. fd is the caller's to close, the format is a DRM fourcc and the
// modifier DRM_FORMAT_MOD_INVALID where the driver picks the layout itself. 0 without EGL_MESA_image_dma_buf_export
struct O2GLESDMABuf {
    int fd;
    int stride, offset;
    unsigned fourcc;
    unsigned long long modifier;
};
ONYX2D_EXPORT int O2GLESDeviceExportTexture(O2GLESDevice *self, unsigned texture, struct O2GLESDMABuf *out);

// the texture's storage becomes the dma-buf's, a view of the same memory, the descriptor stays the caller's. 0 without EGL dma-buf import
ONYX2D_EXPORT int O2GLESDeviceImportTexture(O2GLESDevice *self, unsigned texture, const struct O2GLESDMABuf *buf, int width, int height);

// a read back from this device waits on a host (virgl): tens of milliseconds even for a few pixels
ONYX2D_EXPORT int O2GLESDeviceReadbackIsSlow(O2GLESDevice *self);

// an op on the device holds the lock; the EGL context stays current on the thread between ops and is let go when another thread waits
ONYX2D_EXPORT void O2GLESDeviceLock(O2GLESDevice *self);
ONYX2D_EXPORT void O2GLESDeviceUnlock(O2GLESDevice *self);

// GPU resets. The device's context is robust where EGL allows it, so a reset is reported rather than ending the process.
// CheckReset asks (call it between ops, holding no GL names, a present is a good place): after a reset the context is
// replaced, the generation goes up, the handler runs and 1 is returned. A GL name made under an older generation is gone
// and must not be used or deleted
ONYX2D_EXPORT int O2GLESDeviceCheckReset(O2GLESDevice *self);
ONYX2D_EXPORT unsigned O2GLESDeviceGeneration(O2GLESDevice *self);
// called after a reset, outside the device lock, so the toolkit can redraw what was only on the GPU. One handler a process
ONYX2D_EXPORT void O2GLESDeviceSetResetHandler(O2GLESDevice *self, void (*handler)(void));
