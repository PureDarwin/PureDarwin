// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// metal-depth-test: pipelines without a fragment function, depth compare sampling and clip distances, by pixel counts
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIZE 64

static NSString *const source =
    @"#include <metal_stdlib>\n"
     "using namespace metal;\n"
     "struct Quad { float4 rect; float z; };\n"
     "struct Out { float4 at [[position]]; };\n"
     "vertex Out quad(uint i [[vertex_id]], constant Quad &q [[buffer(0)]]) {\n"
     "  float2 p = q.rect.xy + float2(i & 1, i >> 1) * q.rect.zw;\n"
     "  return { float4(p.x / 32 - 1, 1 - p.y / 32, q.z, 1) };\n"
     "}\n"
     "struct Clipped { float4 at [[position]]; float clip [[clip_distance]] [2]; float copy [[user(clip0)]]; };\n"
     "vertex Clipped clipped(uint i [[vertex_id]], constant Quad &q [[buffer(0)]]) {\n"
     "  float2 p = q.rect.xy + float2(i & 1, i >> 1) * q.rect.zw;\n"
     "  Clipped o = {};\n"
     "  o.at = float4(p.x / 32 - 1, 1 - p.y / 32, q.z, 1);\n"
     "  o.clip[0] = p.x - 16;\n"
     "  o.clip[1] = 40 - p.x;\n"
     "  o.copy = o.clip[0];\n"
     "  return o;\n"
     "}\n"
     "fragment float4 white() { return float4(1); }\n"
     "fragment void nothing() {}\n"
     "fragment float4 lit(Out in [[stage_in]], depth2d<float> d [[texture(0)]]) {\n"
     "  constexpr sampler s(coord::normalized, filter::nearest, address::clamp_to_edge, compare_func::less_equal);\n"
     "  return float4(d.sample_compare(s, in.at.xy / 64, 0.5));\n"
     "}\n"
     "fragment float4 bound(Out in [[stage_in]], depth2d<float> d [[texture(0)]], sampler s [[sampler(0)]]) {\n"
     "  return float4(d.sample_compare(s, in.at.xy / 64, 0.5, level(0)));\n"
     "}\n"
     "fragment float4 edge(depth2d<float> d [[texture(0)]], sampler s [[sampler(0)]]) {\n"
     "  return float4(d.sample_compare(s, float2(0.5, 0.25), 0.5, level(0)));\n"
     "}\n"
     "fragment float4 plain(Out in [[stage_in]], depth2d<float> d [[texture(0)]]) {\n"
     "  constexpr sampler s(filter::nearest);\n"
     "  return float4(d.sample(s, in.at.xy / 64) == 0.25 ? 1 : 0);\n"
     "}\n";

struct quad {
  float x, y, w, h, z, pad[3];
};

static int failed, checked;

static void check(const char *what, long got, long want, long slack) {
  int ok = labs(got - want) <= slack;

  checked++, failed += !ok;
  printf(ok ? "ok    %s: %ld\n" : "WRONG %s: %ld, expected %ld\n", what, got, want);
}

static id<MTLDevice> device;
static id<MTLLibrary> lib;
static id<MTLCommandQueue> queue;
static id<MTLTexture> colour, depth;
static id<MTLSamplerState> sampler;

static id<MTLRenderPipelineState> pipeline(NSString *v, NSString *f, BOOL hasColour, BOOL hasDepth) {
  MTLRenderPipelineDescriptor *d = [[MTLRenderPipelineDescriptor new] autorelease];
  NSError *error = nil;

  d.vertexFunction = [[lib newFunctionWithName:v] autorelease];
  if (f)
    d.fragmentFunction = [[lib newFunctionWithName:f] autorelease];
  if (hasColour)
    d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
  if (hasDepth)
    d.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
  id<MTLRenderPipelineState> p = [[device newRenderPipelineStateWithDescriptor:d error:&error] autorelease];
  if (!p)
    printf("WRONG pipeline %s: %s\n", f ? [f UTF8String] : "without a fragment function", [[error description] UTF8String]), failed++;
  return p;
}

// one quad in a pass of its own
static void pass(id<MTLRenderPipelineState> p, BOOL useColour, BOOL useDepth, BOOL reads, struct quad q) {
  MTLRenderPassDescriptor *d = [MTLRenderPassDescriptor renderPassDescriptor];
  id<MTLCommandBuffer> cb = [queue commandBuffer];

  if (useColour) {
    d.colorAttachments[0].texture = colour, d.colorAttachments[0].loadAction = MTLLoadActionClear;
    d.colorAttachments[0].storeAction = MTLStoreActionStore;
  }
  if (useDepth) {
    d.depthAttachment.texture = depth, d.depthAttachment.loadAction = MTLLoadActionClear;
    d.depthAttachment.storeAction = MTLStoreActionStore, d.depthAttachment.clearDepth = 1;
  }
  id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:d];
  if (p) {
    [e setRenderPipelineState:p];
    if (useDepth) {
      MTLDepthStencilDescriptor *dd = [[MTLDepthStencilDescriptor new] autorelease];
      dd.depthCompareFunction = MTLCompareFunctionLess, dd.depthWriteEnabled = YES;
      [e setDepthStencilState:[[device newDepthStencilStateWithDescriptor:dd] autorelease]];
    }
    if (reads)
      [e setFragmentTexture:depth atIndex:0], [e setFragmentSamplerState:sampler atIndex:0];
    [e setVertexBytes:&q length:sizeof(q) atIndex:0];
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
  }
  [e endEncoding];
  [cb commit];
  [cb waitUntilCompleted];
}

static uint32_t px[SIZE * SIZE];

static long lit(void) {
  long n = 0;

  [colour getBytes:px bytesPerRow:SIZE * 4 fromRegion:MTLRegionMake2D(0, 0, SIZE, SIZE) mipmapLevel:0];
  for (int i = 0; i < SIZE * SIZE; i++) {
    n += (px[i] & 0xff) == 0xff;
  }
  return n;
}

int main(void) {
  @autoreleasepool {
    NSError *error = nil;
    struct quad all = { 0, 0, 64, 64, 0.25f }, left = { 0, 0, 32, 64, 0.25f };

    device = [MTLCreateSystemDefaultDevice() autorelease];
    lib = [[device newLibraryWithSource:source options:nil error:&error] autorelease];
    queue = [[device newCommandQueue] autorelease];
    if (!lib) {
      printf("no library: %s\n", [[error description] UTF8String]);
      return 2;
    }
    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:SIZE height:SIZE mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget;
    colour = [[device newTextureWithDescriptor:td] autorelease];
    td.pixelFormat = MTLPixelFormatDepth32Float, td.storageMode = MTLStorageModePrivate;
    td.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
    depth = [[device newTextureWithDescriptor:td] autorelease];
    MTLSamplerDescriptor *sd = [[MTLSamplerDescriptor new] autorelease];
    sd.minFilter = sd.magFilter = MTLSamplerMinMagFilterLinear, sd.compareFunction = MTLCompareFunctionLessEqual;
    sampler = [[device newSamplerStateWithDescriptor:sd] autorelease];

    // the depth of the left half, by a pipeline without a fragment function and no colour at all
    pass(pipeline(@"quad", nil, NO, YES), NO, YES, NO, left);
    pass(pipeline(@"quad", @"plain", YES, NO), YES, NO, YES, all);
    check("depth written without a fragment function", lit(), 2048, 0);
    pass(pipeline(@"quad", @"lit", YES, NO), YES, NO, YES, all);
    check("compare, constexpr sampler", lit(), 2048, 0);
    // linear: the column on each side of the edge gets a share, or stays whole at texel centres
    pass(pipeline(@"quad", @"bound", YES, NO), YES, NO, YES, all);
    check("compare, bound linear sampler", lit(), 2048, 0);
    pass(pipeline(@"quad", @"edge", YES, NO), YES, NO, YES, all);
    lit();
    check("compare between two texels", px[0] & 0xff, 128, 1);

    // with a colour attachment the pixels stay as the pass cleared them
    pass(pipeline(@"quad", nil, YES, YES), YES, YES, NO, all);
    check("colour without a fragment function", lit(), 0, 0);
    pass(pipeline(@"quad", @"plain", YES, NO), YES, NO, YES, all);
    check("its depth", lit(), 4096, 0);
    pass(pipeline(@"quad", @"nothing", YES, YES), YES, YES, NO, left);
    check("colour under a void fragment function", lit(), 0, 0);
    pass(pipeline(@"quad", @"plain", YES, NO), YES, NO, YES, all);
    check("its depth", lit(), 2048, 0);

    // columns 16 to 39, the CPU path does not clip
    pass(pipeline(@"clipped", @"white", YES, NO), YES, NO, NO, all);
    check("two clip distances", lit(), 24 * 64, 0);
    printf("%d checks, %d wrong\n", checked, failed);
  }
  return failed != 0;
}
