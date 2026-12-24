// SPDX-License-Identifier: MIT
// the ways an app shows a CAMetalLayer drawable: presentDrawable:, present from the scheduled handler, and present after
// commit. Each has to show the drawable after the command buffer's work, which the presented handler checks here
// with a buffer that the same command buffer fills last. "metal-present-test hold" leaves the window up
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <dispatch/dispatch.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { WITH_BUFFER, WHEN_SCHEDULED, AFTER_COMMIT, TWO_BUFFERS, WAYS };
static const char *const names[WAYS] = { "presentDrawable:", "present in the scheduled handler", "present after commit",
                                         "present after two buffers" };

@interface LayerView : NSView
@end
@implementation LayerView
- (CALayer *)makeBackingLayer {
  return [CAMetalLayer layer];
}
@end

static id<MTLDevice> device;
static id<MTLCommandQueue> queue;

static id<MTLCommandBuffer> frame(id<CAMetalDrawable> drawable, id<MTLBuffer> done, MTLLoadAction load) {
  id<MTLCommandBuffer> cb = [queue commandBuffer];
  MTLRenderPassDescriptor *pass = [MTLRenderPassDescriptor renderPassDescriptor];
  id<MTLBlitCommandEncoder> blit;

  pass.colorAttachments[0].texture = drawable.texture;
  pass.colorAttachments[0].loadAction = load;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0.6, 0.2, 1);
  [[cb renderCommandEncoderWithDescriptor:pass] endEncoding];
  blit = [cb blitCommandEncoder];
  // enough work that a present which does not wait comes first
  for (int i = 0; i < 64; i++)
    [blit fillBuffer:done range:NSMakeRange(0, [done length]) value:1];
  [blit fillBuffer:done range:NSMakeRange(0, [done length]) value:2];
  [blit endEncoding];
  return cb;
}

// 1 when the presented handler ran after the work, 0 when before, -1 when it never ran
static int show(CAMetalLayer *layer, int way) {
  id<MTLBuffer> done = [device newBufferWithLength:4 << 20 options:MTLResourceStorageModeShared];
  id<CAMetalDrawable> drawable = [layer nextDrawable];
  dispatch_semaphore_t shown = dispatch_semaphore_create(0);
  id<MTLCommandBuffer> cb, first = nil;
  __block int after = -1;

  if (!drawable)
    return -1;
  memset([done contents], 0, [done length]);
  [drawable addPresentedHandler:^(id<MTLDrawable> d) {
    const uint8_t *p = [done contents];

    after = p[0] == 2 && p[[done length] - 1] == 2;
    dispatch_semaphore_signal(shown);
  }];
  if (way == TWO_BUFFERS) {
    first = frame(drawable, done, MTLLoadActionClear);
    [first commit];
  }
  cb = frame(drawable, done, first ? MTLLoadActionLoad : MTLLoadActionClear);
  if (way == WITH_BUFFER)
    [cb presentDrawable:drawable];
  if (way == WHEN_SCHEDULED)
    [cb addScheduledHandler:^(id<MTLCommandBuffer> b) {
      [drawable present];
    }];
  [cb commit];
  if (way == AFTER_COMMIT || way == TWO_BUFFERS)
    [drawable present];
  dispatch_semaphore_wait(shown, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC));
  [cb waitUntilCompleted];
  return after;
}

int main(int argc, char **argv) {
  NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
  int failures = 0;
  NSWindow *window;
  LayerView *view;
  CAMetalLayer *layer;

  [NSApplication sharedApplication];
  if (!(device = MTLCreateSystemDefaultDevice())) {
    printf("FAIL no Metal device\n");
    return 1;
  }
  queue = [device newCommandQueue];
  window = [[NSWindow alloc] initWithContentRect:NSMakeRect(200, 200, 320, 240)
                                       styleMask:NSTitledWindowMask
                                         backing:NSBackingStoreBuffered
                                           defer:NO];
  view = [[LayerView alloc] initWithFrame:NSMakeRect(0, 0, 320, 240)];
  [view setWantsLayer:YES];
  [window setContentView:view];
  [window makeKeyAndOrderFront:nil];
  layer = (CAMetalLayer *)[view layer];
  layer.device = device;
  [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:1]];
  for (int way = 0; way < WAYS; way++) {
    for (int i = 0; i < 5; i++) {
      int r = show(layer, way);

      if (r != 1) {
        printf("FAIL %s: %s\n", names[way], r < 0 ? "no picture was shown" : "shown before the work was done");
        failures++;
        break;
      }
      if (i == 4)
        printf("ok   %s\n", names[way]);
      [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];
    }
  }
  printf("%d failures\n", failures);
  fflush(stdout);
  if (argc > 1 && !strcmp(argv[1], "hold"))
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:20]];
  [pool release];
  return failures != 0;
}
