#import <Foundation/NSObject.h>
#import <ApplicationServices/ApplicationServices.h>
#import <CoreVideo/CoreVideo.h>

@class CALayer, O2Surface;

@interface CARenderer : NSObject {
    void *_cglContext;
    CGRect _bounds;
    CALayer *_rootLayer;
    void *_gles;
    void *_glesSpare[2];
    BOOL _glesFlipped;
    CGSize _glesSize;
}

@property(assign) CGRect bounds;
@property(retain) CALayer *layer;

+ (CARenderer *)rendererWithCGLContext:(void *)cglContext options:(NSDictionary *)options;

// renders with OpenGL ES 3.0 on the shared device into a texture of the given pixel size, nil when there is no ES device
+ (CARenderer *)rendererWithGLESSize:(CGSize)size;

// the colour texture the ES renderer draws into, its name on the ES device
- (unsigned)GLESTexture;

// the frame as RGBA, bottom row first, width*height*4 bytes
// frees textures of the ES device the layers no longer use, returning NO if the target is unavailable
- (BOOL)deleteGLESTextures:(const unsigned *)names count:(int)count;

// rows run top down in the texture and the read, a window's order, instead of GL's
- (void)setGLESFlipped:(BOOL)flipped;

// the frame just rendered as a dma-buf for a compositor, no read back: NO when the device cannot export
- (BOOL)exportGLESFrameFD:(int *)fd stride:(int *)stride fourcc:(unsigned *)fourcc modifier:(unsigned long long *)modifier bufferID:(unsigned long long *)bufferID;

// after the frame was handed over: the next one is rendered in a target whose buffer the compositor released (idle says so for a buffer id),
// the same one when none is
- (void)advanceGLESFrameWithIdle:(BOOL (^)(unsigned long long bufferID))idle;

- (BOOL)readPixelsRGBA:(void *)buffer;

- (void)beginFrameAtTime:(CFTimeInterval)currentTime timeStamp:(CVTimeStamp *)timeStamp;

- (void)render;

- (void)endFrame;

// the layer tree drawn by the CPU, for a renderer made without a GL context
- (void)renderSoftwareInContext:(CGContextRef)context;

@end
