// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// metal-visibility-test: visibility results with known sample counts, read by the CPU, a blit and a kernel
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <stdio.h>
#include <string.h>

#define SIZE 64
#define MANY 600
#define UNTOUCHED 0xffffffffffffffffull

// the samples build against darling-metal's own headers, which lack these
enum { Disabled = 0, AnySample = 1, Counting = 2 };

@interface NSObject (Visibility)
- (void)setVisibilityResultMode:(NSUInteger)mode offset:(NSUInteger)offset;
@end

static NSString *const source =
    @"#include <metal_stdlib>\n"
     "using namespace metal;\n"
     "struct Quad { float4 rect; float z; };\n"
     "struct Out { float4 at [[position]]; };\n"
     "vertex Out quad(uint i [[vertex_id]], constant Quad &q [[buffer(0)]]) {\n"
     "  float2 p = q.rect.xy + float2(i & 1, i >> 1) * q.rect.zw;\n"
     "  return { float4(p.x / 32 - 1, 1 - p.y / 32, q.z, 1) };\n"
     "}\n"
     "fragment float4 fill() { return float4(1, 0, 0, 1); }\n"
     "fragment float4 stripes(float4 p [[position]]) {\n"
     "  if (uint(p.x) & 1) discard_fragment();\n"
     "  return float4(0, 1, 0, 1);\n"
     "}\n"
     "kernel void copy(device const uint2 *in [[buffer(0)]], device uint2 *out [[buffer(1)]], uint i [[thread_position_in_grid]]) {\n"
     "  out[i] = in[i];\n"
     "}\n";

struct quad {
  float x, y, w, h, z, pad[3];
};

static int failed, checked;

static void check(const char *what, uint64_t got, uint64_t want) {
  checked++;
  if (got == want) {
    printf("ok    %s: %llu\n", what, got);
    return;
  }
  failed++;
  printf("WRONG %s: %llu, expected %llu\n", what, got, want);
}

static void draw(id<MTLRenderCommandEncoder> e, float x, float y, float w, float h, float z) {
  struct quad q = { x, y, w, h, z };

  [e setVertexBytes:&q length:sizeof(q) atIndex:0];
  [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
}

int main(void) {
  @autoreleasepool {
    id<MTLDevice> device = [MTLCreateSystemDefaultDevice() autorelease];
    NSError *error = nil;
    id<MTLLibrary> lib = [[device newLibraryWithSource:source options:nil error:&error] autorelease];
    id<MTLCommandQueue> queue = [[device newCommandQueue] autorelease];

    if (!lib) {
      printf("no library: %s\n", [[error description] UTF8String]);
      return 2;
    }
    MTLRenderPipelineDescriptor *pd = [[MTLRenderPipelineDescriptor new] autorelease];
    pd.vertexFunction = [[lib newFunctionWithName:@"quad"] autorelease];
    pd.fragmentFunction = [[lib newFunctionWithName:@"fill"] autorelease];
    pd.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
    pd.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
    id<MTLRenderPipelineState> fill = [[device newRenderPipelineStateWithDescriptor:pd error:&error] autorelease];
    pd.fragmentFunction = [[lib newFunctionWithName:@"stripes"] autorelease];
    id<MTLRenderPipelineState> stripes = [[device newRenderPipelineStateWithDescriptor:pd error:&error] autorelease];
    id<MTLComputePipelineState> copy =
        [[device newComputePipelineStateWithFunction:[[lib newFunctionWithName:@"copy"] autorelease] error:&error] autorelease];
    if (!fill || !stripes || !copy) {
      printf("no pipeline: %s\n", [[error description] UTF8String]);
      return 2;
    }

    MTLDepthStencilDescriptor *dd = [[MTLDepthStencilDescriptor new] autorelease];
    dd.depthCompareFunction = MTLCompareFunctionLess, dd.depthWriteEnabled = YES;
    id<MTLDepthStencilState> writes = [[device newDepthStencilStateWithDescriptor:dd] autorelease];
    dd.depthWriteEnabled = NO;
    id<MTLDepthStencilState> tests = [[device newDepthStencilStateWithDescriptor:dd] autorelease];

    MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:SIZE height:SIZE mipmapped:NO];
    td.usage = MTLTextureUsageRenderTarget;
    id<MTLTexture> colour = [[device newTextureWithDescriptor:td] autorelease];
    td.pixelFormat = MTLPixelFormatDepth32Float, td.storageMode = MTLStorageModePrivate;
    id<MTLTexture> depth = [[device newTextureWithDescriptor:td] autorelease];

    size_t bytes = (16 + MANY) * 8;
    id<MTLBuffer> shared = [[device newBufferWithLength:bytes options:MTLResourceStorageModeShared] autorelease];
    id<MTLBuffer> private = [[device newBufferWithLength:bytes options:MTLResourceStorageModePrivate] autorelease];
    id<MTLBuffer> blitted = [[device newBufferWithLength:bytes options:MTLResourceStorageModeShared] autorelease];
    id<MTLBuffer> computed = [[device newBufferWithLength:bytes options:MTLResourceStorageModeShared] autorelease];
    memset([shared contents], 0xff, bytes);

    MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
    pass.colorAttachments[0].texture = colour, pass.colorAttachments[0].loadAction = MTLLoadActionClear;
    pass.colorAttachments[0].storeAction = MTLStoreActionStore;
    pass.depthAttachment.texture = depth, pass.depthAttachment.loadAction = MTLLoadActionClear, pass.depthAttachment.clearDepth = 1;
    pass.visibilityResultBuffer = shared;

    id<MTLCommandBuffer> cb = [queue commandBuffer];
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:pass];
    [e setRenderPipelineState:fill];
    [e setDepthStencilState:tests];
    [e setVisibilityResultMode:Counting offset:0];
    draw(e, 0, 0, 64, 64, 0.5f);
    // the occluder, uncounted: the left half
    [e setVisibilityResultMode:Disabled offset:0];
    [e setDepthStencilState:writes];
    draw(e, 0, 0, 32, 64, 0.2f);
    [e setDepthStencilState:tests];
    [e setVisibilityResultMode:Counting offset:8];
    draw(e, 4, 4, 20, 20, 0.5f);
    [e setVisibilityResultMode:Counting offset:16];
    draw(e, 0, 0, 64, 64, 0.5f);
    [e setVisibilityResultMode:AnySample offset:24];
    draw(e, 30, 0, 3, 1, 0.5f);
    [e setVisibilityResultMode:AnySample offset:32];
    draw(e, 0, 0, 32, 64, 0.5f);
    // two places in turn
    [e setVisibilityResultMode:Counting offset:40];
    draw(e, 40, 0, 16, 16, 0.5f);
    [e setVisibilityResultMode:Counting offset:48];
    draw(e, 40, 0, 8, 8, 0.5f);
    [e setVisibilityResultMode:Counting offset:40];
    draw(e, 40, 32, 10, 10, 0.5f);
    // nothing drawn
    [e setVisibilityResultMode:Counting offset:56];
    // cut by the scissor, then thinned by the shader
    [e setVisibilityResultMode:Counting offset:64];
    [e setScissorRect:(MTLScissorRect){ 40, 40, 10, 10 }];
    draw(e, 0, 0, 64, 64, 0.5f);
    [e setScissorRect:(MTLScissorRect){ 0, 0, 64, 64 }];
    [e setRenderPipelineState:stripes];
    [e setVisibilityResultMode:Counting offset:72];
    draw(e, 32, 0, 32, 64, 0.5f);
    [e endEncoding];
    // the same place again in a later pass starts over
    pass.colorAttachments[0].loadAction = pass.depthAttachment.loadAction = MTLLoadActionLoad;
    e = [cb renderCommandEncoderWithDescriptor:pass];
    [e setRenderPipelineState:fill];
    [e setDepthStencilState:tests];
    [e setVisibilityResultMode:Counting offset:48];
    draw(e, 40, 0, 5, 5, 0.5f);
    [e endEncoding];
    [cb commit];
    [cb waitUntilCompleted];

    const uint64_t *r = [shared contents];
    check("all visible", r[0], 4096);
    check("hidden", r[1], 0);
    check("half hidden", r[2], 2048);
    check("boolean, one pixel passes", r[3] != 0, 1);
    check("boolean, hidden", r[4], 0);
    check("two draws, one place", r[5], 356);
    check("a later pass starts over", r[6], 25);
    check("no draws", r[7], 0);
    check("scissor", r[8], 100);
    check("discarding shader", r[9], 1024);
    check("never named", r[10], UNTOUCHED);

    // more than a batch holds, into private memory a blit and a kernel read in the same command buffer
    pass.visibilityResultBuffer = private;
    pass.depthAttachment.loadAction = MTLLoadActionClear;
    cb = [queue commandBuffer];
    e = [cb renderCommandEncoderWithDescriptor:pass];
    [e setRenderPipelineState:fill];
    [e setDepthStencilState:tests];
    for (int i = 0; i < MANY; i++) {
      [e setVisibilityResultMode:Counting offset:i * 8];
      draw(e, 0, 0, i % 64 + 1, i % 7 + 1, 0.5f);
    }
    [e endEncoding];
    id<MTLComputeCommandEncoder> c = [cb computeCommandEncoder];
    [c setComputePipelineState:copy];
    [c setBuffer:private offset:0 atIndex:0];
    [c setBuffer:computed offset:0 atIndex:1];
    [c dispatchThreads:MTLSizeMake(MANY, 1, 1) threadsPerThreadgroup:MTLSizeMake(64, 1, 1)];
    [c endEncoding];
    id<MTLBlitCommandEncoder> b = [cb blitCommandEncoder];
    [b copyFromBuffer:private sourceOffset:0 toBuffer:blitted destinationOffset:0 size:MANY * 8];
    [b endEncoding];
    [cb commit];
    [cb waitUntilCompleted];

    int wrongBlit = 0, wrongKernel = 0;
    for (int i = 0; i < MANY; i++) {
      uint64_t want = (uint64_t)(i % 64 + 1) * (i % 7 + 1);
      wrongBlit += ((uint64_t *)[blitted contents])[i] != want;
      wrongKernel += ((uint64_t *)[computed contents])[i] != want;
    }
    check("600 results read by a blit, wrong ones", wrongBlit, 0);
    check("600 results read by a kernel, wrong ones", wrongKernel, 0);
    printf("%d checks, %d wrong\n", checked, failed);
  }
  return failed != 0;
}
