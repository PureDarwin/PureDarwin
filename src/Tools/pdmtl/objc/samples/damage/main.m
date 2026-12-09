// main.m - metal-damage-test: partial updates of a render target, then a shifted copy of it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A page scrolls by drawing its previous content shifted into a second target, while the changed parts are drawn
// into rectangles of the targets. Two BGRA targets alternate: scissored solid draws touch part of one, a draw of
// the other target samples it shifted by a few rows, and the result is compared with the same steps on the CPU.
// Variants: 0 waits after every pass, 1 queues the passes of a round and waits once, 2 also writes a rectangle from
// the CPU each round, 3 reads the source back between its updates and its use, 4 draws the shift under an explicit
// viewport and scissor, 5 composes a grid of tile textures, partly redrawn each frame, into a window sized target
// through scissors, as a compositor does, 6 is variant 0 with the shifted copy sampling the source through a view of
// another pixel format (red and blue swap), 7 is the same with 2048 by 2048 targets, viewport or scissor passes, blits and CPU writes,
// 10 reads several targets back after GPU writes, 11 is a browser's swap chain of IOSurfaces (see run_chromium),
// 12 is 11 with tiles that are IOSurfaces too, some made again each frame, 13 is 12 with the window compositor's
// work queued behind the frame's on one queue, encoded before the frame has run, 14 draws a non-indexed pass
// followed by an indexed vertex-buffer textured pass across several command buffers to check binding-cache resets
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>
#include <dlfcn.h>

enum { W = 192, H = 256, ROUNDS = 24 };

static NSString *const source = @
  "#include <metal_stdlib>\n"
  "using namespace metal;\n"
  "struct VOut { float4 position [[position]]; };\n"
  "vertex VOut tri_vertex(uint vid [[vertex_id]]) {\n"
  "  float2 p = float2((vid << 1) & 2, vid & 2);\n"
  "  VOut o;\n"
  "  o.position = float4(p * 2.0 - 1.0, 0, 1);\n"
  "  return o;\n"
  "}\n"
  "fragment float4 solid_fragment(VOut in [[stage_in]], constant float4 &color [[buffer(0)]]) {\n"
  "  return color;\n"
  "}\n"
  "fragment float4 shift_fragment(VOut in [[stage_in]], constant int &dy [[buffer(0)]],\n"
  "                               texture2d<float> src [[texture(0)]]) {\n"
  "  int2 at = int2(in.position.xy) + int2(0, dy);\n"
  "  if (at.y < 0 || at.y >= int(src.get_height()))\n"
  "    return float4(0, 0, 0, 1);\n"
  "  return src.read(uint2(at));\n"
  "}\n"
  "fragment float4 place_fragment(VOut in [[stage_in]], constant int2 &origin [[buffer(0)]],\n"
  "                               texture2d<float> src [[texture(0)]]) {\n"
  "  int2 at = int2(in.position.xy) - origin;\n"
  "  return src.read(uint2(at));\n"
  "}\n"
  "struct VIn { float2 pos [[attribute(0)]]; float2 uv [[attribute(1)]]; };\n"
  "struct VTex { float4 position [[position]]; float2 uv; };\n"
  "vertex VTex buf_vertex(VIn v [[stage_in]]) {\n"
  "  VTex o; o.position = float4(v.pos, 0, 1); o.uv = v.uv; return o;\n"
  "}\n"
  "fragment float4 sample_fragment(VTex in [[stage_in]], texture2d<float> src [[texture(0)]],\n"
  "                                sampler smp [[sampler(0)]]) {\n"
  "  return src.sample(smp, in.uv);\n"
  "}\n";

static __thread uint32_t lcg_state = 12345;
static __thread int cur_variant;
static pthread_mutex_t big_mu = PTHREAD_MUTEX_INITIALIZER;
static int lock_mode;
#define LK(m) do { if (lock_mode == (m) || lock_mode == 9) pthread_mutex_lock(&big_mu); } while (0)
#define UK(m) do { if (lock_mode == (m) || lock_mode == 9) pthread_mutex_unlock(&big_mu); } while (0)
static uint32_t rnd(uint32_t n) {
  lcg_state = lcg_state * 1664525u + 1013904223u;
  return (lcg_state >> 8) % n;
}

typedef struct {
  id<MTLTexture> tex, rgba;
  uint8_t cpu[W * H * 4];
} Target;

static id<MTLDevice> device;
static __thread void *tl_queue, *tl_last;
#define queue ((__bridge id<MTLCommandQueue>)tl_queue)
#define last ((__bridge id<MTLCommandBuffer>)tl_last)
#define set_queue(q) (tl_queue = (void *)CFBridgingRetain(q))
#define set_last(c) (tl_last = (void *)CFBridgingRetain(c))
static id<MTLRenderPipelineState> solid, shift, place, indexed_sample;

static void model_fill(Target *t, int x, int y, int w, int h, const uint8_t c[4]) {
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++)
      memcpy(t->cpu + (j * W + i) * 4, c, 4);
}

static __thread int model_swap;

static void model_shift(Target *dst, const Target *src, int dy) {
  for (int j = 0; j < H; j++) {
    for (int i = 0; i < W; i++) {
      uint8_t *p = dst->cpu + (j * W + i) * 4;
      if (j + dy < 0 || j + dy >= H)
        p[0] = p[1] = p[2] = 0, p[3] = 255;
      else
        memcpy(p, src->cpu + ((j + dy) * W + i) * 4, 4);
      if (model_swap && j + dy >= 0 && j + dy < H) {
        uint8_t t = p[0];

        p[0] = p[2], p[2] = t;
      }
    }
  }
}

static void finish(void) {
  if (last)
    [last waitUntilCompleted];
  tl_last = NULL;
}

static MTLRenderPassDescriptor *pass(id<MTLTexture> t, BOOL clear) {
  MTLRenderPassDescriptor *p = [MTLRenderPassDescriptor renderPassDescriptor];
  p.colorAttachments[0].texture = t;
  p.colorAttachments[0].loadAction = clear ? MTLLoadActionClear : MTLLoadActionLoad;
  p.colorAttachments[0].storeAction = MTLStoreActionStore;
  p.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 1);
  return p;
}

static int compare(Target *t, const char *what, int round);
static int step_mode;

// colour bytes are B G R A: the shader's float4 is R G B A and the target is BGRA
static void draw_solid(Target *t, int x, int y, int w, int h, BOOL clear, int wait) {
  LK(1);
  LK(2);
  uint8_t c[4] = { (uint8_t)(rnd(200) + 40), (uint8_t)(rnd(200) + 40), (uint8_t)(rnd(200) + 40), 255 };
  float color[4] = { c[2] / 255.0f, c[1] / 255.0f, c[0] / 255.0f, 1 };
  id<MTLCommandBuffer> cb = [queue commandBuffer];
  id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass(t->tex, clear)];

  if (clear)
    memset(t->cpu, 0, sizeof(t->cpu));
  [enc setRenderPipelineState:solid];
  [enc setScissorRect:(MTLScissorRect){ (NSUInteger)x, (NSUInteger)y, (NSUInteger)w, (NSUInteger)h }];
  [enc setFragmentBytes:color length:sizeof(color) atIndex:0];
  [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
  [enc endEncoding];
  [cb commit];
  set_last(cb);
  model_fill(t, x, y, w, h, c);
  UK(2);
  if (wait)
    finish();
  UK(1);
  if (step_mode && wait)
    compare(t, "after a solid draw", -1);
}

static void draw_shift(Target *dst, Target *src, int dy, BOOL explicit_rect, int wait) {
  LK(1);
  LK(2);
  id<MTLCommandBuffer> cb = [queue commandBuffer];
  id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass(dst->tex, NO)];
  int32_t d = dy;

  [enc setRenderPipelineState:shift];
  if (explicit_rect) {
    [enc setViewport:(MTLViewport){ 0, 0, W, H, 0, 1 }];
    [enc setScissorRect:(MTLScissorRect){ 0, 0, W, H }];
  }
  [enc setFragmentBytes:&d length:sizeof(d) atIndex:0];
  [enc setFragmentTexture:model_swap ? src->rgba : src->tex atIndex:0];
  [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
  [enc endEncoding];
  [cb commit];
  set_last(cb);
  model_shift(dst, src, dy);
  UK(2);
  if (wait)
    finish();
  UK(1);
}

static int compare(Target *t, const char *what, int round) {
  uint8_t px[W * H * 4];
  int bad = 0, first = -1;

  LK(1);
  LK(3);
  finish();
  [t->tex getBytes:px bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
  UK(3);
  UK(1);
  for (int i = 0; i < W * H; i++) {
    if (memcmp(px + i * 4, t->cpu + i * 4, 4)) {
      if (first < 0)
        first = i;
      bad++;
    }
  }
  if (bad)
    printf("  v%d round %d %s: %d of %d pixels differ, first at %d,%d: got %02x%02x%02x%02x want %02x%02x%02x%02x\n", cur_variant, round,
           what, bad, W * H, first % W, first / W, px[first * 4], px[first * 4 + 1], px[first * 4 + 2], px[first * 4 + 3],
           t->cpu[first * 4], t->cpu[first * 4 + 1], t->cpu[first * 4 + 2], t->cpu[first * 4 + 3]);
  return bad != 0;
}

enum { TILE = 128, GRID = 4, SPARE = 6, TW = TILE * GRID, FRAMES = 40 };

// a compositor: GRID x GRID tiles (and spares that take over a position now and then) drawn into a target, only
// inside a damage rectangle, after parts of the tiles were redrawn
static int run_tiles(void) {
  Target *tiles[GRID * GRID + SPARE], *win = calloc(1, sizeof(Target));
  int at[GRID * GRID], bad = 0, ntiles = GRID * GRID + SPARE;
  uint8_t *wcpu = calloc(1, TW * TW * 4);
  id<MTLTexture> wtex;

  lcg_state = 777;
  for (int k = 0; k < ntiles; k++) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                   width:W height:H mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModeShared;
    tiles[k] = calloc(1, sizeof(Target));
    tiles[k]->tex = [device newTextureWithDescriptor:td];
    draw_solid(tiles[k], 0, 0, W, H, YES, 0);
    if (k < GRID * GRID)
      at[k] = k;
  }
  finish();
  MTLTextureDescriptor *wd = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                 width:TW height:TW mipmapped:NO];
  wd.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
  wd.storageMode = MTLStorageModeShared;
  wtex = [device newTextureWithDescriptor:wd];
  {
    MTLRenderPassDescriptor *p = pass(wtex, YES);
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    [[cb renderCommandEncoderWithDescriptor:p] endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    for (int i = 0; i < TW * TW; i++)
      wcpu[i * 4 + 3] = 255;
  }
  for (int frame = 0; frame < FRAMES; frame++) {
    int dx = (int)rnd(TW - 32), dy = (int)rnd(TW - 32), dw = 32 + (int)rnd(TW - dx - 31), dh = 32 + (int)rnd(TW - dy - 31);

    // parts of a few tiles are redrawn (a tile is only W by H: the compositor shows its top left TILE by TILE)
    for (int k = 0; k < 5; k++) {
      int t = (int)rnd((uint32_t)ntiles), w = 8 + (int)rnd(TILE - 8), h = 8 + (int)rnd(TILE - 8);

      draw_solid(tiles[t], (int)rnd((uint32_t)(TILE - w + 1)), (int)rnd((uint32_t)(TILE - h + 1)), w, h, NO, 0);
    }
    // a spare takes over a position, with fresh content
    if (frame % 7 == 3) {
      int pos = (int)rnd(GRID * GRID), spare = GRID * GRID + (int)rnd(SPARE), old = at[pos];

      for (int k = 0; k < GRID * GRID; k++) {
        if (at[k] == spare)
          pos = k, old = spare;
      }
      draw_solid(tiles[spare], 0, 0, TILE, TILE, NO, 0);
      (void)old, at[pos] = spare;
    }
    // compose the damage rectangle
    for (int pos = 0; pos < GRID * GRID; pos++) {
      int ox = (pos % GRID) * TILE, oy = (pos / GRID) * TILE;
      int x0 = ox > dx ? ox : dx, y0 = oy > dy ? oy : dy;
      int x1 = ox + TILE < dx + dw ? ox + TILE : dx + dw, y1 = oy + TILE < dy + dh ? oy + TILE : dy + dh;
      Target *src = tiles[at[pos]];
      int32_t origin[2] = { ox, oy };

      if (x1 <= x0 || y1 <= y0)
        continue;
      id<MTLCommandBuffer> cb = [queue commandBuffer];
      id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass(wtex, NO)];

      [enc setRenderPipelineState:place];
      [enc setScissorRect:(MTLScissorRect){ (NSUInteger)x0, (NSUInteger)y0, (NSUInteger)(x1 - x0), (NSUInteger)(y1 - y0) }];
      [enc setFragmentBytes:origin length:sizeof(origin) atIndex:0];
      [enc setFragmentTexture:src->tex atIndex:0];
      [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      [enc endEncoding];
      [cb commit];
      set_last(cb);
      for (int y = y0; y < y1; y++)
        memcpy(wcpu + (y * TW + x0) * 4, src->cpu + ((y - oy) * W + (x0 - ox)) * 4, (size_t)(x1 - x0) * 4);
    }
    finish();
    {
      uint8_t *px = malloc(TW * TW * 4);
      int diff = 0, first = -1;

      [wtex getBytes:px bytesPerRow:TW * 4 fromRegion:MTLRegionMake2D(0, 0, TW, TW) mipmapLevel:0];
      for (int i = 0; i < TW * TW; i++) {
        if (memcmp(px + i * 4, wcpu + i * 4, 4)) {
          if (first < 0)
            first = i;
          diff++;
        }
      }
      if (diff)
        printf("  frame %d: %d of %d pixels differ, first at %d,%d: got %02x%02x%02x%02x want %02x%02x%02x%02x\n", frame,
               diff, TW * TW, first % TW, first / TW, px[first * 4], px[first * 4 + 1], px[first * 4 + 2], px[first * 4 + 3],
               wcpu[first * 4], wcpu[first * 4 + 1], wcpu[first * 4 + 2], wcpu[first * 4 + 3]);
      bad += diff != 0;
      free(px);
    }
  }
  printf("variant 5: %s\n", bad ? "WRONG" : "ok");
  return bad != 0;
}


static int smode;
enum { BW = 2048, NBIG = 6, BFRAMES = 30 };

typedef struct {
  id<MTLTexture> tex;
  uint8_t *cpu;
} Big;

static void big_fill(Big *t, int x, int y, int w, int h, const uint8_t c[4]) {
  for (int j = y; j < y + h; j++)
    for (int i = x; i < x + w; i++)
      memcpy(t->cpu + ((size_t)j * BW + i) * 4, c, 4);
}

static int big_compare(Big *t, int frame, const char *what) {
  uint8_t *px = malloc((size_t)BW * BW * 4);
  int bad = 0, first = -1;

  finish();
  if (smode == 0) {
    [t->tex getBytes:px bytesPerRow:BW * 4 fromRegion:MTLRegionMake2D(0, 0, BW, BW) mipmapLevel:0];
  } else {
    // managed and private storage: through a blit, into the texture's CPU copy or a shared buffer
    id<MTLBuffer> buf = [device newBufferWithLength:(NSUInteger)BW * BW * 4 options:MTLResourceStorageModeShared];
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];

    [bl copyFromTexture:t->tex sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
             sourceSize:MTLSizeMake(BW, BW, 1) toBuffer:buf destinationOffset:0 destinationBytesPerRow:BW * 4
      destinationBytesPerImage:(NSUInteger)BW * BW * 4];
    [bl endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    memcpy(px, buf.contents, (size_t)BW * BW * 4);
  }
  for (size_t i = 0; i < (size_t)BW * BW; i++) {
    if (memcmp(px + i * 4, t->cpu + i * 4, 4)) {
      if (first < 0)
        first = (int)i;
      bad++;
    }
  }
  if (bad)
    printf("  frame %d %s: %d pixels differ, first at %d,%d: got %02x%02x%02x%02x want %02x%02x%02x%02x\n", frame, what,
           bad, first % BW, first / BW, px[first * 4], px[first * 4 + 1], px[first * 4 + 2], px[first * 4 + 3],
           t->cpu[first * 4], t->cpu[first * 4 + 1], t->cpu[first * 4 + 2], t->cpu[first * 4 + 3]);
  free(px);
  return bad != 0;
}

// 2048 by 2048 targets, as the GPU raster tiles are: several partial passes under a viewport alone (or a scissor)
// with loads, CPU writes and blits between them, then other targets are drawn from them in the same command buffer
static int run_big(void) {
  Big t[NBIG];
  int bad = 0;

  lcg_state = 4242;
  for (int k = 0; k < NBIG; k++) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                   width:BW height:BW mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = smode == 0 ? MTLStorageModeShared : smode == 1 ? MTLStorageModeManaged : MTLStorageModePrivate;
    t[k].tex = [device newTextureWithDescriptor:td];
    t[k].cpu = calloc(1, (size_t)BW * BW * 4);
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    [[cb renderCommandEncoderWithDescriptor:pass(t[k].tex, YES)] endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    for (size_t i = 0; i < (size_t)BW * BW; i++)
      t[k].cpu[i * 4 + 3] = 255;
  }
  for (int frame = 0; frame < BFRAMES; frame++) {
    id<MTLCommandBuffer> cb = [queue commandBuffer];

    // partial passes: a viewport alone, a scissor alone, loads
    for (int n = 0; n < 6; n++) {
      Big *a = &t[rnd(NBIG)];
      int w = 64 + (int)rnd(900), h = 16 + (int)rnd(300), x = (int)rnd(BW - w + 1), y = (int)rnd(BW - h + 1);
      uint8_t c[4] = { (uint8_t)(rnd(200) + 40), (uint8_t)(rnd(200) + 40), (uint8_t)(rnd(200) + 40), 255 };
      float color[4] = { c[2] / 255.0f, c[1] / 255.0f, c[0] / 255.0f, 1 };
      id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass(a->tex, NO)];

      [enc setRenderPipelineState:solid];
      if (n & 1)
        [enc setViewport:(MTLViewport){ x, y, w, h, 0, 1 }];
      else
        [enc setScissorRect:(MTLScissorRect){ (NSUInteger)x, (NSUInteger)y, (NSUInteger)w, (NSUInteger)h }];
      [enc setFragmentBytes:color length:sizeof(color) atIndex:0];
      [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      [enc endEncoding];
      big_fill(a, x, y, w, h, c);
    }
    // a blit between targets
    if (frame % 3 == 1) {
      int ia = (int)rnd(NBIG), ib = (int)rnd(NBIG), w = 100 + (int)rnd(500), h = 50 + (int)rnd(300);
      int sx = (int)rnd(BW - w + 1), sy = (int)rnd(BW - h + 1), dx = (int)rnd(BW - w + 1), dy = (int)rnd(BW - h + 1);

      if (ia != ib) {
        id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];

        [bl copyFromTexture:t[ia].tex sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(sx, sy, 0)
                 sourceSize:MTLSizeMake(w, h, 1) toTexture:t[ib].tex destinationSlice:0 destinationLevel:0
          destinationOrigin:MTLOriginMake(dx, dy, 0)];
        [bl endEncoding];
        for (int j = 0; j < h; j++)
          memcpy(t[ib].cpu + ((size_t)(dy + j) * BW + dx) * 4, t[ia].cpu + ((size_t)(sy + j) * BW + sx) * 4, (size_t)w * 4);
      }
    }
    // an upload as a browser makes it: a staging buffer written by the CPU, blitted into part of a target, and part of
    // a target blitted out to a buffer the CPU reads
    if (frame % 2 == 0) {
      Big *a = &t[rnd(NBIG)];
      int w = 64 + (int)rnd(400), h = 16 + (int)rnd(200), x = (int)rnd(BW - w + 1), y = (int)rnd(BW - h + 1);
      id<MTLBuffer> up = [device newBufferWithLength:(NSUInteger)w * h * 4 options:MTLResourceStorageModeShared];
      uint8_t *u = up.contents;

      for (int i = 0; i < w * h; i++)
        u[i * 4] = (uint8_t)frame, u[i * 4 + 1] = (uint8_t)(i >> 3), u[i * 4 + 2] = (uint8_t)(i & 255), u[i * 4 + 3] = 255;
      id<MTLBlitCommandEncoder> bl = [cb blitCommandEncoder];

      [bl copyFromBuffer:up sourceOffset:0 sourceBytesPerRow:w * 4 sourceBytesPerImage:(NSUInteger)w * h * 4
              sourceSize:MTLSizeMake(w, h, 1) toTexture:a->tex destinationSlice:0 destinationLevel:0
       destinationOrigin:MTLOriginMake(x, y, 0)];
      [bl endEncoding];
      for (int j = 0; j < h; j++)
        memcpy(a->cpu + ((size_t)(y + j) * BW + x) * 4, u + (size_t)j * w * 4, (size_t)w * 4);
    }
    // sampling passes in the same command buffer: a part of one target from another
    for (int n = 0; n < 3; n++) {
      int ia = (int)rnd(NBIG), ib = (int)rnd(NBIG);
      int w = 128 + (int)rnd(700), h = 64 + (int)rnd(400), vx = (int)rnd(BW - w + 1), vy = (int)rnd(BW - h + 1);
      int sx = (int)rnd(BW - w + 1), sy = (int)rnd(BW - h + 1);
      int32_t origin[2] = { vx - sx, vy - sy };

      if (ia == ib)
        continue;
      id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass(t[ib].tex, NO)];

      [enc setRenderPipelineState:place];
      [enc setViewport:(MTLViewport){ vx, vy, w, h, 0, 1 }];
      [enc setFragmentBytes:origin length:sizeof(origin) atIndex:0];
      [enc setFragmentTexture:t[ia].tex atIndex:0];
      [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      [enc endEncoding];
      for (int j = 0; j < h; j++)
        memcpy(t[ib].cpu + ((size_t)(vy + j) * BW + vx) * 4, t[ia].cpu + ((size_t)(sy + j) * BW + sx) * 4, (size_t)w * 4);
    }
    [cb commit];
    set_last(cb);
    finish();
    // a CPU write into a target, as an upload would be
    if (frame % 4 == 2 && smode != 2) {
      Big *a = &t[rnd(NBIG)];
      uint8_t cpu[200 * 40 * 4];
      int x = (int)rnd(BW - 200), y = (int)rnd(BW - 40);

      for (int i = 0; i < 200 * 40; i++)
        cpu[i * 4] = (uint8_t)frame, cpu[i * 4 + 1] = (uint8_t)i, cpu[i * 4 + 2] = 99, cpu[i * 4 + 3] = 255;
      [a->tex replaceRegion:MTLRegionMake2D(x, y, 200, 40) mipmapLevel:0 withBytes:cpu bytesPerRow:200 * 4];
      for (int j = 0; j < 40; j++)
        memcpy(a->cpu + ((size_t)(y + j) * BW + x) * 4, cpu + j * 200 * 4, 200 * 4);
    }
    // two targets are read back each frame, the rest stay on the GPU until sampled again
    bad += big_compare(&t[frame % NBIG], frame, "read back");
    bad += big_compare(&t[(frame * 5 + 2) % NBIG], frame, "read back");
  }
  for (int k = 0; k < NBIG; k++)
    bad += big_compare(&t[k], 99, "final");
  printf("variant 7: %s\n", bad ? "WRONG" : "ok");
  return bad != 0;
}

// a browser's swap chain: raster tiles of 320 by 256 are partly redrawn, the display compositor draws them into one of
// three rotating IOSurfaces through its texture of the surface, and the window compositor samples that surface through
// a texture of its own on another queue. Halfway the surfaces are made again at a smaller size, as a resize does.
enum { CT_W = 320, CT_H = 256, CT_N = 8, CWIN_W = 960, CWIN_H = 512, CFRAMES = 48 };

@protocol PDDamageSurfaceDevice
- (id<MTLTexture>)newTextureWithDescriptor:(MTLTextureDescriptor *)d iosurface:(id)surface plane:(NSUInteger)plane;
@end

static id (*surf_create)(NSDictionary *);
static void *(*surf_base)(id);
static size_t (*surf_bpr)(id);
static int (*surf_lock)(id, uint32_t, uint32_t *);
static int (*surf_unlock)(id, uint32_t, uint32_t *);

typedef struct {
  id surface;
  id<MTLTexture> draw, show;
  int w, h, used;
  uint8_t *cpu;
} Swap;

static id<MTLTexture> c_texture(int w, int h, id surface) {
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                 width:w height:h mipmapped:NO];
  td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
  if (surface)
    return [(id<PDDamageSurfaceDevice>)device newTextureWithDescriptor:td iosurface:surface plane:0];
  td.storageMode = MTLStorageModeShared;
  return [device newTextureWithDescriptor:td];
}

// src's texel (x - ox, y - oy) into dst inside the rectangle, in an encoder of its own
static void c_place(id<MTLCommandBuffer> cb, id<MTLTexture> dst, id<MTLTexture> src, int ox, int oy, int x, int y, int w,
                    int h, BOOL clear) {
  id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass(dst, clear)];
  int32_t origin[2] = { ox, oy };

  [enc setRenderPipelineState:place];
  [enc setScissorRect:(MTLScissorRect){ (NSUInteger)x, (NSUInteger)y, (NSUInteger)w, (NSUInteger)h }];
  [enc setFragmentBytes:origin length:sizeof(origin) atIndex:0];
  [enc setFragmentTexture:src atIndex:0];
  [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
  [enc endEncoding];
}

static void c_model_clear(uint8_t *m, int w, int h) {
  memset(m, 0, (size_t)w * h * 4);
  for (int i = 0; i < w * h; i++)
    m[i * 4 + 3] = 255;
}

static void c_model_place(uint8_t *dst, int dw, const uint8_t *src, int sw, int ox, int oy, int x, int y, int w, int h) {
  for (int j = y; j < y + h; j++)
    memcpy(dst + ((size_t)j * dw + x) * 4, src + ((size_t)(j - oy) * sw + (x - ox)) * 4, (size_t)w * 4);
}

static int c_check(const uint8_t *got, size_t gbpr, const uint8_t *want, int w, int h, int frame, const char *what) {
  int bad = 0, fx = 0, fy = 0;

  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      if (memcmp(got + y * gbpr + x * 4, want + ((size_t)y * w + x) * 4, 4) && !bad++)
        fx = x, fy = y;
    }
  }
  if (bad) {
    const uint8_t *g = got + fy * gbpr + fx * 4, *e = want + ((size_t)fy * w + fx) * 4;
    printf("  v%d frame %d %s: %d of %d pixels differ, first at %d,%d: got %02x%02x%02x%02x want %02x%02x%02x%02x\n",
           cur_variant, frame, what, bad, w * h, fx, fy, g[0], g[1], g[2], g[3], e[0], e[1], e[2], e[3]);
  }
  return bad != 0;
}

static void c_make_swaps(Swap *s, int w, int h) {
  for (int k = 0; k < 3; k++) {
    NSDictionary *props = @{ @"IOSurfaceWidth": @(w), @"IOSurfaceHeight": @(h), @"IOSurfaceBytesPerElement": @4,
                             @"IOSurfacePixelFormat": @((unsigned)'BGRA') };

    free(s[k].cpu);
    s[k].surface = surf_create(props);
    s[k].draw = c_texture(w, h, s[k].surface);
    s[k].show = c_texture(w, h, s[k].surface);
    s[k].w = w, s[k].h = h, s[k].used = 0;
    s[k].cpu = calloc(1, (size_t)w * h * 4);
  }
}

static int run_chromium(int churn, int nowait) {
  void *lib = dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", RTLD_NOW | RTLD_GLOBAL);
  id<MTLTexture> tiles[CT_N], win = c_texture(CWIN_W, CWIN_H, nil);
  uint8_t *tcpu[CT_N], *wcpu = calloc(1, CWIN_W * CWIN_H * 4), *px = malloc(CWIN_W * CWIN_H * 4);
  id<MTLCommandQueue> wq = [device newCommandQueue];
  Swap swaps[3] = { 0 };
  int bad = 0, sw = 3 * CT_W, sh = 2 * CT_H;

  surf_create = lib ? dlsym(lib, "IOSurfaceCreate") : NULL;
  surf_base = lib ? dlsym(lib, "IOSurfaceGetBaseAddress") : NULL;
  surf_bpr = lib ? dlsym(lib, "IOSurfaceGetBytesPerRow") : NULL;
  surf_lock = lib ? dlsym(lib, "IOSurfaceLock") : NULL;
  surf_unlock = lib ? dlsym(lib, "IOSurfaceUnlock") : NULL;
  if (!surf_create || !surf_base || !surf_bpr || !surf_lock || !surf_unlock) {
    printf("variant 11: WRONG, no IOSurface.framework\n");
    return 1;
  }
  cur_variant = nowait ? 13 : churn ? 12 : 11;
  lcg_state = 1111;
  {
    id<MTLCommandBuffer> cb = [queue commandBuffer];

    for (int k = 0; k < CT_N; k++) {
      tiles[k] = c_texture(CT_W, CT_H, nil);
      tcpu[k] = calloc(1, CT_W * CT_H * 4);
      c_model_clear(tcpu[k], CT_W, CT_H);
      [[cb renderCommandEncoderWithDescriptor:pass(tiles[k], YES)] endEncoding];
    }
    [cb commit];
    [cb waitUntilCompleted];
  }
  c_make_swaps(swaps, sw, sh);
  for (int frame = 0; frame < CFRAMES; frame++) {
    if (frame == CFRAMES / 2) {
      sw = 2 * CT_W, sh = 2 * CT_H;
      c_make_swaps(swaps, sw, sh);
    }
    Swap *s = &swaps[frame % 3];
    int cols = sw / CT_W, rows = sh / CT_H, full = !s->used || frame % 4 == 0;
    int dx = full ? 0 : (int)rnd((uint32_t)sw - 32), dy = full ? 0 : (int)rnd((uint32_t)sh - 32);
    int dw = full ? sw : 32 + (int)rnd((uint32_t)(sw - dx - 31)), dh = full ? sh : 32 + (int)rnd((uint32_t)(sh - dy - 31));
    id<MTLCommandBuffer> cb = [queue commandBuffer];

    // tiles of pages scrolled away go, new ones take their bridge bytes and are drawn whole first
    for (int k = 0; churn && k < 2; k++) {
      int t = (int)rnd(CT_N);
      uint8_t c[4] = { (uint8_t)(rnd(200) + 40), (uint8_t)(rnd(200) + 40), (uint8_t)(rnd(200) + 40), 255 };
      NSDictionary *props = @{ @"IOSurfaceWidth": @(CT_W), @"IOSurfaceHeight": @(CT_H), @"IOSurfaceBytesPerElement": @4,
                               @"IOSurfacePixelFormat": @((unsigned)'BGRA') };
      MTLRenderPassDescriptor *p;

      tiles[t] = nil;
      tiles[t] = c_texture(CT_W, CT_H, surf_create(props));
      p = pass(tiles[t], YES);
      p.colorAttachments[0].clearColor = MTLClearColorMake(c[2] / 255.0, c[1] / 255.0, c[0] / 255.0, 1);
      [[cb renderCommandEncoderWithDescriptor:p] endEncoding];
      for (int i = 0; i < CT_W * CT_H; i++)
        memcpy(tcpu[t] + i * 4, c, 4);
    }
    // raster: parts of a few tiles, in the command buffer the compositor's draws follow
    for (int k = 0; k < 3; k++) {
      int t = (int)rnd(CT_N), w = 16 + (int)rnd(CT_W - 16), h = 16 + (int)rnd(CT_H - 16);
      int x = (int)rnd((uint32_t)(CT_W - w + 1)), y = (int)rnd((uint32_t)(CT_H - h + 1));
      uint8_t c[4] = { (uint8_t)(rnd(200) + 40), (uint8_t)(rnd(200) + 40), (uint8_t)(rnd(200) + 40), 255 };
      float color[4] = { c[2] / 255.0f, c[1] / 255.0f, c[0] / 255.0f, 1 };
      id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:pass(tiles[t], NO)];

      [enc setRenderPipelineState:solid];
      [enc setScissorRect:(MTLScissorRect){ (NSUInteger)x, (NSUInteger)y, (NSUInteger)w, (NSUInteger)h }];
      [enc setFragmentBytes:color length:sizeof(color) atIndex:0];
      [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      [enc endEncoding];
      for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
          memcpy(tcpu[t] + ((size_t)j * CT_W + i) * 4, c, 4);
    }
    // the display compositor: the tiles inside the damage rectangle, into the surface drawn three frames ago
    if (full) {
      [[cb renderCommandEncoderWithDescriptor:pass(s->draw, YES)] endEncoding];
      c_model_clear(s->cpu, sw, sh);
    }
    for (int p = 0; p < cols * rows; p++) {
      int t = (p + frame / 6) % CT_N, ox = (p % cols) * CT_W, oy = (p / cols) * CT_H;
      int x0 = ox > dx ? ox : dx, y0 = oy > dy ? oy : dy;
      int x1 = ox + CT_W < dx + dw ? ox + CT_W : dx + dw, y1 = oy + CT_H < dy + dh ? oy + CT_H : dy + dh;

      if (x1 <= x0 || y1 <= y0)
        continue;
      c_place(cb, s->draw, tiles[t], ox, oy, x0, y0, x1 - x0, y1 - y0, NO);
      c_model_place(s->cpu, sw, tcpu[t], CT_W, ox, oy, x0, y0, x1 - x0, y1 - y0);
    }
    [cb commit];
    // with nowait the window compositor's work follows on the same queue, encoded before the frame ran
    if (!nowait) {
      [cb waitUntilCompleted];
      surf_lock(s->surface, 1, NULL);
      bad += c_check(surf_base(s->surface), surf_bpr(s->surface), s->cpu, sw, sh, frame, "surface");
      surf_unlock(s->surface, 1, NULL);
    }
    s->used = 1;
    // the window compositor, through its own texture of the surface, twice with the same inputs
    for (int k = 0; k < 2; k++) {
      id<MTLCommandBuffer> wcb = [nowait ? queue : wq commandBuffer];

      c_place(wcb, win, s->show, 0, 0, 0, 0, sw, sh, YES);
      [wcb commit];
      [wcb waitUntilCompleted];
      c_model_clear(wcpu, CWIN_W, CWIN_H);
      c_model_place(wcpu, CWIN_W, s->cpu, sw, 0, 0, 0, 0, sw, sh);
      [win getBytes:px bytesPerRow:CWIN_W * 4 fromRegion:MTLRegionMake2D(0, 0, CWIN_W, CWIN_H) mipmapLevel:0];
      bad += c_check(px, CWIN_W * 4, wcpu, CWIN_W, CWIN_H, frame, k ? "window again" : "window");
    }
  }
  printf("variant %d: %s\n", cur_variant, bad ? "WRONG" : "ok");
  return bad != 0;
}

static int run_variant(int variant);

static void *thread_main(void *arg) {
  static int variants[6] = { 0, 2, 5, 6, 100, 101 };
  int *fails = arg;

  // DAMAGE_VARIANTS=3,3,0,0,0,0 picks what each thread runs
  if (getenv("DAMAGE_VARIANTS")) {
    const char *e = getenv("DAMAGE_VARIANTS");

    for (int k = 0; k < 6 && *e; k++) {
      variants[k] = atoi(e);
      while (*e && *e != ',')
        e++;
      if (*e == ',')
        e++;
    }
  }

  @autoreleasepool {
    set_queue([device newCommandQueue]);
    *fails = run_variant(variants[(*fails)]);
  }
  return NULL;
}

// several targets written by the GPU and then read back one after another: the staging pieces of the readbacks
// sit one after the other in a block
static int run_many(void) {
  enum { N = 6 };
  Target *t[N];
  int bad = 0;

  lcg_state = 99;
  for (int k = 0; k < N; k++) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                   width:W height:H mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModeShared;
    t[k] = calloc(1, sizeof(Target));
    t[k]->tex = [device newTextureWithDescriptor:td];
  }
  for (int round = 0; round < 8; round++) {
    for (int k = 0; k < N; k++) {
      int w = 16 + (int)rnd(W - 16), h = 8 + (int)rnd(60);

      draw_solid(t[k], (int)rnd(W - w + 1), (int)rnd(H - h + 1), w, h, NO, 0);
    }
    finish();
    for (int k = 0; k < N; k++)
      bad += compare(t[k], "read back after several writes", round);
  }
  printf("variant 10: %s\n", bad ? "WRONG" : "ok");
  return bad != 0;
}

static int run_variant(int variant) {
  model_swap = 0;
  if (variant == 10)
    return run_many();
  if (variant >= 11 && variant <= 13)
    return run_chromium(variant >= 12, variant == 13);
  if (variant == 14) {
    // non-indexed draw (no vertex/index buffer or sampler) then indexed vertex-buffer textured draw,
    // repeated across 4 readback-separated command buffers
    enum { S = 64 };
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                   width:S height:S mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModeShared;
    id<MTLTexture> dst = [device newTextureWithDescriptor:td];
    id<MTLTexture> src = [device newTextureWithDescriptor:td];
    uint8_t green[S * S * 4], got[S * S * 4];
    for (int i = 0; i < S * S; i++)
      green[i * 4 + 0] = 20, green[i * 4 + 1] = 210, green[i * 4 + 2] = 40, green[i * 4 + 3] = 255;
    [src replaceRegion:MTLRegionMake2D(0, 0, S, S) mipmapLevel:0 withBytes:green bytesPerRow:S * 4];
    // right half quad in NDC: x in [0, 1], y in [-1, 1]
    float verts[4 * 4] = {
      0.0f, -1.0f, 0.0f, 0.0f,
      1.0f, -1.0f, 1.0f, 0.0f,
      0.0f,  1.0f, 0.0f, 1.0f,
      1.0f,  1.0f, 1.0f, 1.0f,
    };
    uint16_t idx[6] = { 0, 1, 2, 2, 1, 3 };
    id<MTLBuffer> vb = [device newBufferWithBytes:verts length:sizeof(verts) options:MTLResourceStorageModeShared];
    id<MTLBuffer> ib = [device newBufferWithBytes:idx length:sizeof(idx) options:MTLResourceStorageModeShared];
    MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor alloc] init];
    sd.minFilter = MTLSamplerMinMagFilterNearest;
    sd.magFilter = MTLSamplerMinMagFilterNearest;
    id<MTLSamplerState> smp = [device newSamplerStateWithDescriptor:sd];
    float red[4] = { 200.0f / 255.0f, 30.0f / 255.0f, 10.0f / 255.0f, 1.0f };
    int bad = 0;

    for (int f = 0; f < 4; f++) {
      id<MTLCommandBuffer> cb = [queue commandBuffer];
      MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
      rp.colorAttachments[0].texture = dst;
      rp.colorAttachments[0].loadAction = MTLLoadActionDontCare;
      rp.colorAttachments[0].storeAction = MTLStoreActionStore;
      id<MTLRenderCommandEncoder> enc = [cb renderCommandEncoderWithDescriptor:rp];
      [enc setRenderPipelineState:solid];
      [enc setFragmentBytes:red length:sizeof(red) atIndex:0];
      [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
      [enc setRenderPipelineState:indexed_sample];
      [enc setVertexBuffer:vb offset:0 atIndex:0];
      [enc setFragmentTexture:src atIndex:0];
      [enc setFragmentSamplerState:smp atIndex:0];
      [enc drawIndexedPrimitives:MTLPrimitiveTypeTriangle indexCount:6 indexType:MTLIndexTypeUInt16
                     indexBuffer:ib indexBufferOffset:0];
      [enc endEncoding];
      [cb commit];
      [cb waitUntilCompleted];
      memset(got, 0, sizeof(got));
      [dst getBytes:got bytesPerRow:S * 4 fromRegion:MTLRegionMake2D(0, 0, S, S) mipmapLevel:0];
      for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
          const uint8_t *p = got + (y * S + x) * 4;
          uint8_t eb = x < S / 2 ? 10 : 20, eg = x < S / 2 ? 30 : 210, er = x < S / 2 ? 200 : 40;
          if (abs((int)p[0] - eb) > 2 || abs((int)p[1] - eg) > 2 || abs((int)p[2] - er) > 2) {
            if (!bad)
              printf("variant 14: frame %d at %d,%d got %u,%u,%u want %u,%u,%u\n",
                     f, x, y, p[0], p[1], p[2], eb, eg, er);
            bad++;
          }
        }
      }
    }
    printf("variant 14: %s\n", bad ? "WRONG" : "ok");
    return bad != 0;
  }
  // a spinner: 100 reads a texture back again and again, 101 draws into its own target and waits, no checks
  if (variant == 100 || variant == 101) {
    Target *t = calloc(1, sizeof(Target));
    uint8_t px[W * H * 4];
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                   width:W height:H mipmapped:NO];

    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModeShared;
    t->tex = [device newTextureWithDescriptor:td];
    for (int i = 0; i < 300; i++) {
      if (variant == 100)
        [t->tex getBytes:px bytesPerRow:W * 4 fromRegion:MTLRegionMake2D(0, 0, W, H) mipmapLevel:0];
      else
        draw_solid(t, 0, 0, W, H, i == 0, 1);
    }
    return 0;
  }
  cur_variant = variant;
  if (variant == 8) {
    pthread_t th[6];
    int f[6], bad = 0;
    int mask = getenv("DAMAGE_THREADS") ? atoi(getenv("DAMAGE_THREADS")) : 15;

    // four threads with a queue each, as a browser's raster and compositor threads would be
    for (int k = 0; k < 6; k++) {
      f[k] = k;
      if (mask & (1 << k))
        pthread_create(&th[k], NULL, thread_main, &f[k]);
      else
        f[k] = 0;
    }
    for (int k = 0; k < 6; k++) {
      if (mask & (1 << k))
        pthread_join(th[k], NULL), bad += f[k];
    }
    printf("variant 8: %s\n", bad ? "WRONG" : "ok");
    return bad != 0;
  }
  if (variant == 7)
    return run_big();
  if (variant == 5)
    return run_tiles();
  Target *t[2] = { calloc(1, sizeof(Target)), calloc(1, sizeof(Target)) };
  int bad = 0, wait = variant != 1;

  lcg_state = 12345 + variant;
  for (int k = 0; k < 2; k++) {
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                   width:W height:H mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    td.storageMode = MTLStorageModeShared;
    t[k]->tex = [device newTextureWithDescriptor:td];
    if (variant == 6 || variant == 9)
      t[k]->rgba = [t[k]->tex newTextureViewWithPixelFormat:MTLPixelFormatRGBA8Unorm];
  }
  model_swap = variant == 6 || variant == 9;
  // page content: bands of colour in the first target
  draw_solid(t[0], 0, 0, W, H, YES, 1);
  for (int b = 0; b < 16; b++)
    draw_solid(t[0], 0, b * 16, W, 16, NO, wait);
  for (int round = 0; round < ROUNDS; round++) {
    Target *a = t[round & 1], *b = t[(round & 1) ^ 1];
    int dy = 8 + (int)rnd(40);

    // a few partial updates of the source, as new rows and avatars would be
    for (int k = 0; k < 3; k++) {
      int w = 16 + (int)rnd(W - 16), h = 8 + (int)rnd(48), x = (int)rnd(W - w + 1), y = (int)rnd(H - h + 1);

      draw_solid(a, x, y, w, h, NO, wait);
    }
    if (variant == 2) {
      uint8_t cpu[40 * 20 * 4];
      int x = (int)rnd(W - 40), y = (int)rnd(H - 20);

      finish();
      for (int i = 0; i < 40 * 20; i++)
        cpu[i * 4] = 10 + (uint8_t)round, cpu[i * 4 + 1] = (uint8_t)(i & 255), cpu[i * 4 + 2] = 200, cpu[i * 4 + 3] = 255;
      [a->tex replaceRegion:MTLRegionMake2D(x, y, 40, 20) mipmapLevel:0 withBytes:cpu bytesPerRow:40 * 4];
      for (int j = 0; j < 20; j++)
        memcpy(a->cpu + ((y + j) * W + x) * 4, cpu + j * 40 * 4, 40 * 4);
    }
    if (variant == 3)
      bad += compare(a, "source before the shift", round);
    // a browser makes a new view of a target each frame: the GPU's pending writes must survive it
    if (variant == 9)
      a->rgba = [a->tex newTextureViewWithPixelFormat:MTLPixelFormatRGBA8Unorm];
    draw_shift(b, a, dy, variant == 4, wait);
    bad += compare(b, "shifted copy", round);
  }
  printf("variant %d: %s\n", variant, bad ? "WRONG" : "ok");
  return bad != 0;
}

int main(int argc, char **argv) {
  @autoreleasepool {
    NSError *error = nil;
    int fails = 0;

    device = MTLCreateSystemDefaultDevice();
    if (!device) {
      printf("no Metal device\n");
      return 1;
    }
    set_queue([device newCommandQueue]);
    id<MTLLibrary> lib = [device newLibraryWithSource:source options:nil error:&error];
    if (!lib) {
      printf("newLibraryWithSource: failed: %s\n", error.localizedDescription.UTF8String);
      return 1;
    }
    MTLRenderPipelineDescriptor *rpd = [[MTLRenderPipelineDescriptor alloc] init];
    rpd.vertexFunction = [lib newFunctionWithName:@"tri_vertex"];
    rpd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    rpd.fragmentFunction = [lib newFunctionWithName:@"solid_fragment"];
    solid = [device newRenderPipelineStateWithDescriptor:rpd error:&error];
    rpd.fragmentFunction = [lib newFunctionWithName:@"shift_fragment"];
    shift = [device newRenderPipelineStateWithDescriptor:rpd error:&error];
    rpd.fragmentFunction = [lib newFunctionWithName:@"place_fragment"];
    place = [device newRenderPipelineStateWithDescriptor:rpd error:&error];
    MTLVertexDescriptor *vd = [MTLVertexDescriptor vertexDescriptor];
    vd.attributes[0].format = MTLVertexFormatFloat2;
    vd.attributes[0].offset = 0;
    vd.attributes[0].bufferIndex = 0;
    vd.attributes[1].format = MTLVertexFormatFloat2;
    vd.attributes[1].offset = 8;
    vd.attributes[1].bufferIndex = 0;
    vd.layouts[0].stride = 16;
    MTLRenderPipelineDescriptor *irpd = [[MTLRenderPipelineDescriptor alloc] init];
    irpd.vertexFunction = [lib newFunctionWithName:@"buf_vertex"];
    irpd.fragmentFunction = [lib newFunctionWithName:@"sample_fragment"];
    irpd.vertexDescriptor = vd;
    irpd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    indexed_sample = [device newRenderPipelineStateWithDescriptor:irpd error:&error];
    if (!solid || !shift || !place || !indexed_sample) {
      printf("pipeline failed: %s\n", error.localizedDescription.UTF8String);
      return 1;
    }
    smode = argc > 2 ? atoi(argv[2]) : 0;
    step_mode = getenv("DAMAGE_STEP") != NULL;
    lock_mode = getenv("DAMAGE_LOCK") ? atoi(getenv("DAMAGE_LOCK")) : 0;
    if (argc > 1) {
      // a comma separated list runs those variants in order
      for (const char *e = argv[1]; *e; e += *e == ',') {
        fails += run_variant(atoi(e));
        while (*e && *e != ',')
          e++;
      }
    } else {
      for (int v = 0; v < 15; v++)
        fails += run_variant(v);
    }
    printf("%s\n", fails ? "FAIL" : "PASS");
    return fails != 0;
  }
}
