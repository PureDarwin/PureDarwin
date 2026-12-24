// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// metal-upload-test: many large textures and draws that read more buffer memory than may be mapped at once. Run it with
// AIRJITD_VK_MAP_MB=96, no draw may be declined for the map budget then
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>

#include <stdio.h>
#include <stdlib.h>

#define SIZE 1024
#define PER_PASS 24
#define PASSES 10

static NSString *const source =
    @"#include <metal_stdlib>\n"
     "using namespace metal;\n"
     "struct Out { float4 at [[position]]; };\n"
     "vertex Out cell(uint i [[vertex_id]], constant uint &n [[buffer(0)]]) {\n"
     "  float2 p = float2(n + (i & 1), i >> 1);\n"
     "  return { float4(p.x / 12 - 1, 1 - 2 * p.y, 0, 1) };\n"
     "}\n"
     "fragment float4 last(texture2d<float> t [[texture(0)]]) {\n"
     "  return t.read(uint2(1023, 1023));\n"
     "}\n"
     "fragment float4 ends(constant uint &n [[buffer(1)]], device const uint *a [[buffer(2)]], device const uint *b [[buffer(3)]],\n"
     "                     device const uint *c [[buffer(4)]]) {\n"
     "  uint wrong = 0;\n"
     "  for (uint i = 65535; i < n; i += 65536)\n"
     "    wrong += (a[i] != i + 1) + (b[i] != i + 2) + (c[i] != i + 3);\n"
     "  return float4(wrong == 0 ? 1 : 0);\n"
     "}\n";

#define WORDS (24u << 20)

// three buffers of 96 MB in one draw, twice, the second time with a changed one
static int buffers(id<MTLDevice> device, id<MTLLibrary> lib, id<MTLCommandQueue> queue, id<MTLTexture> target) {
  NSError *error = nil;
  MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
  id<MTLBuffer> b[3];
  uint32_t n = WORDS, zero = 0, px[PER_PASS];
  int wrong = 0;

  d.vertexFunction = [lib newFunctionWithName:@"cell"], d.fragmentFunction = [lib newFunctionWithName:@"ends"];
  d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
  id<MTLRenderPipelineState> p = [device newRenderPipelineStateWithDescriptor:d error:&error];
  for (unsigned k = 0; k < 3; k++) {
    b[k] = [device newBufferWithLength:WORDS * 4ul options:MTLResourceStorageModeShared];
    uint32_t *w = [b[k] contents];
    for (uint32_t i = 0; i < WORDS; i++) {
      w[i] = i + 1 + k;
    }
  }
  for (unsigned turn = 0; turn < 3; turn++) {
    id<MTLCommandBuffer> cb = [queue commandBuffer];
    MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
    // the last word read of one buffer, wrong in the second turn only
    ((uint32_t *)[b[1] contents])[WORDS - 1] = turn == 1 ? 0 : WORDS + 1;
    rp.colorAttachments[0].texture = target, rp.colorAttachments[0].loadAction = MTLLoadActionClear;
    id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
    [e setRenderPipelineState:p];
    [e setVertexBytes:&zero length:4 atIndex:0];
    [e setFragmentBytes:&n length:4 atIndex:1];
    for (unsigned k = 0; k < 3; k++) {
      [e setFragmentBuffer:b[k] offset:0 atIndex:2 + k];
    }
    [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
    [e endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    [target getBytes:px bytesPerRow:PER_PASS * 4 fromRegion:MTLRegionMake2D(0, 0, PER_PASS, 1) mipmapLevel:0];
    wrong += px[0] != (turn == 1 ? 0 : 0xffffffffu);
  }
  printf("3 draws over 288 MB of buffers, %d wrong\n", wrong);
  return wrong;
}

int main(void) {
  id<MTLDevice> device = MTLCreateSystemDefaultDevice();
  NSError *error = nil;
  id<MTLLibrary> lib = [device newLibraryWithSource:source options:nil error:&error];
  id<MTLCommandQueue> queue = [device newCommandQueue];
  uint32_t *texels = malloc(SIZE * SIZE * 4), px[PER_PASS];
  int wrong = 0;

  if (!lib) {
    printf("no library: %s\n", [[error description] UTF8String]);
    return 2;
  }
  MTLRenderPipelineDescriptor *d = [MTLRenderPipelineDescriptor new];
  d.vertexFunction = [lib newFunctionWithName:@"cell"], d.fragmentFunction = [lib newFunctionWithName:@"last"];
  d.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
  id<MTLRenderPipelineState> p = [device newRenderPipelineStateWithDescriptor:d error:&error];
  MTLTextureDescriptor *td = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm width:PER_PASS height:1 mipmapped:NO];
  td.usage = MTLTextureUsageRenderTarget;
  id<MTLTexture> target = [device newTextureWithDescriptor:td];
  td.width = td.height = SIZE, td.usage = MTLTextureUsageShaderRead;

  for (unsigned n = 0; n < PASSES; n++) {
    @autoreleasepool {
      id<MTLCommandBuffer> cb = [queue commandBuffer];
      MTLRenderPassDescriptor *rp = [MTLRenderPassDescriptor renderPassDescriptor];
      rp.colorAttachments[0].texture = target, rp.colorAttachments[0].loadAction = MTLLoadActionClear;
      id<MTLRenderCommandEncoder> e = [cb renderCommandEncoderWithDescriptor:rp];
      [e setRenderPipelineState:p];
      for (unsigned i = 0; i < PER_PASS; i++) {
        id<MTLTexture> t = [[device newTextureWithDescriptor:td] autorelease];
        texels[SIZE * SIZE - 1] = 0xff000000u | n << 8 | (i + 1);
        [t replaceRegion:MTLRegionMake2D(0, 0, SIZE, SIZE) mipmapLevel:0 withBytes:texels bytesPerRow:SIZE * 4];
        [e setFragmentTexture:t atIndex:0];
        [e setVertexBytes:&i length:4 atIndex:0];
        [e drawPrimitives:MTLPrimitiveTypeTriangleStrip vertexStart:0 vertexCount:4];
      }
      [e endEncoding];
      [cb commit];
      [cb waitUntilCompleted];
      [target getBytes:px bytesPerRow:PER_PASS * 4 fromRegion:MTLRegionMake2D(0, 0, PER_PASS, 1) mipmapLevel:0];
      for (unsigned i = 0; i < PER_PASS; i++) {
        wrong += px[i] != (0xff000000u | n << 8 | (i + 1));
      }
    }
  }
  printf("%d textures, %d wrong\n", PASSES * PER_PASS, wrong);
  wrong += buffers(device, lib, queue, target);
  return wrong != 0;
}
