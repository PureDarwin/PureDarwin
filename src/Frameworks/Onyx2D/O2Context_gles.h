// O2Context_gles.h - a window backing context that draws on the GPU where it can and on the CPU otherwise
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Onyx2D/O2Context_builtin.h>
#import <Onyx2D/O2GLESDevice.h>

// the surface is mirrored by a GL texture in tiles, a tile is stale on one side when the other side drew last
#define O2GLES_TILE 64
enum {
    kO2TileGPUStale = 1,   // the CPU drew here, the texture does not have it
    kO2TileCPUStale = 2,   // the GPU drew here, the surface does not have it
};

#define O2_WINDOW_SPARES 3

@interface O2Context_gles : O2Context_builtin {
@public
    O2GLESDevice *_device;
    unsigned _texture;
    unsigned _framebuffer;
    unsigned _scratch;
    unsigned _scratchFramebuffer;
    int _tilesX, _tilesY;
    uint8_t *_tiles;
    BOOL _cpuOnly;
    // the device generation the GL names below were made under, see O2GLESDeviceCheckReset
    unsigned _generation;
    BOOL _cpuBoxSet;
    int _cpuBox[4];
    struct O2GLESDMABuf _dmabuf;
    unsigned long long _dmabufID;
    // more textures a window takes turns in, so the one the window server still reads is not drawn into. An app that
    // draws faster than the screen has one shown, one waiting and one on its way back
    struct {
        unsigned texture, framebuffer;
        struct O2GLESDMABuf dmabuf;
        unsigned long long id;
    } _spare[O2_WINDOW_SPARES];
    // presents the window server turned down, see O2WindowContextDMABufRefused
    int _dmabufRefusals;
}
@end

// the class a window's backing store uses: O2Context_gles when PD_O2_BACKEND allows it and a device exists, else fallback
ONYX2D_EXPORT Class O2WindowContextClass(Class fallback);

// a GLES context over caller memory (BGRA premultiplied, 4 bytes a pixel, tightly packed), NULL without a device
ONYX2D_EXPORT O2ContextRef O2GLESContextCreate(void *bytes, int width, int height);
// the GPU fills a whole pixel rect with a colour (copy), the test hook the first GPU op is checked with
ONYX2D_EXPORT void O2GLESContextTestFill(O2ContextRef context, int x, int y, int width, int height, float r, float g, float b, float a);

// the window's pixels as a GPU buffer for the window server to show: what the CPU drew is uploaded, what the GPU drew stays where it is,
// and the surface behind is left stale there. 1 with *out filled (the fd stays the context's, bufferID names the buffer), 0 when the
// window must be flushed through memory
ONYX2D_EXPORT int O2WindowContextPrepareDMABuf(O2ContextRef context, struct O2GLESDMABuf *out, unsigned long long *bufferID);

// the buffer just given to the window server is not drawn in again until it is released: the next frame goes to a spare texture that is idle,
// with the picture copied over. idle(windowID, bufferID) tells whether a buffer is released. With none free this waits a moment for one
ONYX2D_EXPORT void O2WindowContextDMABufPresented(O2ContextRef context, int windowID, int (*idle)(int windowID, unsigned long long bufferID));

// a texture of the shared ES device drawn into a window context like an image of that size (its first row the top) over what is there,
// without a read back: 1 when the GPU did it, 0 when this draw needs the CPU (a clip mask, alpha, a rotation) and the caller draws an image
ONYX2D_EXPORT int O2ContextDrawGLESTexture(O2ContextRef context, unsigned texture, int width, int height, O2Rect rect);

// the window server would not show the buffer O2WindowContextPrepareDMABuf gave: the window is flushed through memory. The exported
// texture is read back and replaced by one never exported, an exported texture that is drawn on and read back but never shown left
// i915 (Mesa 26.1) sampling stale data from the glyph atlas and image textures, so a translucent bar kept its background and lost
// its text and icons. After a second refusal the window does not export again
ONYX2D_EXPORT void O2WindowContextDMABufRefused(O2ContextRef context);

// where a read back is a round trip to a host (virgl) a window that cannot be shown from its GPU buffer is better drawn by the CPU: 1 there
ONYX2D_EXPORT int O2WindowContextReadbackIsSlow(O2ContextRef context);
// the window stops using the GPU: what the GPU holds is read back once, every later op draws on the CPU
ONYX2D_EXPORT void O2WindowContextAbandonGPU(O2ContextRef context);

// the glyph atlas is keyed by face pointers: a face about to be freed leaves it first
ONYX2D_EXPORT void O2GLESAtlasForgetFace(void *face);
