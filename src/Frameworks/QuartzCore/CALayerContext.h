#import <Foundation/NSObject.h>
#import <CoreGraphics/CGGeometry.h>
#import <CoreGraphics/CGImage.h>
#import <OpenGL/OpenGL.h>

@class CARenderer, CALayer, CGLPixelSurface, NSTimer, NSMutableArray, NSNumber;

@interface CALayerContext : NSObject {
    CGRect _frame;
    CGLPixelFormatObj _pixelFormat;
    CGLContextObj _glContext;
    CALayer *_layer;
    CARenderer *_renderer;

    NSMutableArray *_deleteTextureIds;

    NSTimer *_timer;
    id _delegate;
    BOOL _renderScheduled;
    BOOL _usesES;
    // no OpenGL here, the CPU draws the layers
    BOOL _software;
}

- initWithFrame:(CGRect)rect;

- (void)setFrame:(CGRect)value;
- (void)setLayer:(CALayer *)layer;

// the ES target's texture on the shared ES device, 0 on the CGL path. Its top row is the first row, over the frame size
- (unsigned)GLESTexture;

// the rendered frame as a dma-buf, and the swap to a released target afterwards, see CARenderer
- (BOOL)exportFrameFD:(int *)fd stride:(int *)stride fourcc:(unsigned *)fourcc modifier:(unsigned long long *)modifier bufferID:(unsigned long long *)bufferID;
- (void)advanceFrameWithIdle:(BOOL (^)(unsigned long long))idle;

- (void)invalidate;

- (void)render;

- (void)startTimerIfNeeded;

- (void)deleteTextureId:(NSNumber *)textureId;

// the delegate hears -layerContextNeedsDisplay: after the layer tree changes
- (void)setDelegate:delegate;
- (void)_layerTreeChanged;
// the last render as an image, rows top down, premultiplied BGRA
- (CGImageRef)createImage;

@end
