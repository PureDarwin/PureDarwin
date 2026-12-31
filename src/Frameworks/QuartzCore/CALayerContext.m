#import <QuartzCore/CALayerContext.h>
#import <QuartzCore/CALayer.h>
#import <QuartzCore/CARenderer.h>
#import <Onyx2D/O2GLESDevice.h>
#import <Foundation/NSString.h>
#import <Foundation/NSArray.h>
#import <OpenGL/gl.h>
#import <CoreGraphics/CoreGraphics.h>
#include <stdatomic.h>
#include <string.h>
#include <stdlib.h>
#include <dispatch/dispatch.h>
#include <os/lock.h>

@interface CALayer(private)
-(void)_setContext:(CALayerContext *)context;
-(void)_contextWillGoAway:(CALayerContext *)context;
-(NSNumber *)_textureId;
-(void)_setTextureId:(NSNumber *)value;
@end

// every live context, so a committed transaction reaches them all: an app can redraw an
// IOSurface it already set as contents and only commit, which changes no layer property
#define MAX_LIVE_CONTEXTS 64
static CALayerContext *liveContexts[MAX_LIVE_CONTEXTS];
static os_unfair_lock liveContextsLock=OS_UNFAIR_LOCK_INIT;

// a surface shown under this layer changed since it was last drawn
BOOL CALayerTreeHasNewSurface(CALayer *layer) __attribute__((visibility("hidden")));

@implementation CALayerContext

// Metal calls this on its own thread when the GPU's work reached surfaces. A client sets a surface as contents as soon
// as it committed that work, so a frame may have been drawn without it
+(void)_surfacesWritten {
   static atomic_bool scheduled;

   if(atomic_exchange(&scheduled,true))
    return;
   dispatch_async(dispatch_get_main_queue(),^{
    CALayerContext *contexts[MAX_LIVE_CONTEXTS];
    int count=0;

    atomic_store(&scheduled,false);
    os_unfair_lock_lock(&liveContextsLock);
    for(int i=0;i<MAX_LIVE_CONTEXTS;i++)
     if(liveContexts[i]!=nil)
      contexts[count++]=[liveContexts[i] retain];
    os_unfair_lock_unlock(&liveContextsLock);
    @autoreleasepool {
     for(int i=0;i<count;i++){
      if(CALayerTreeHasNewSurface(contexts[i]->_layer) && [contexts[i]->_delegate respondsToSelector:@selector(layerContextNeedsDisplay:)])
       [contexts[i]->_delegate performSelector:@selector(layerContextNeedsDisplay:) withObject:contexts[i]];
      [contexts[i] release];
     }
    }
   });
}

+(void)_transactionCommitted {
   CALayerContext *contexts[MAX_LIVE_CONTEXTS];
   int count=0;

   os_unfair_lock_lock(&liveContextsLock);
   for(int i=0;i<MAX_LIVE_CONTEXTS;i++)
    if(liveContexts[i]!=nil)
     contexts[count++]=[liveContexts[i] retain];
   os_unfair_lock_unlock(&liveContextsLock);
   for(int i=0;i<count;i++){
    if([contexts[i]->_delegate isKindOfClass:NSClassFromString(@"CAContext")]){
     @autoreleasepool {
      if([contexts[i]->_delegate respondsToSelector:@selector(layerContextNeedsDisplay:)])
       [contexts[i]->_delegate performSelector:@selector(layerContextNeedsDisplay:) withObject:contexts[i]];
     }
    } else {
     [contexts[i] _layerTreeChanged];
    }
    [contexts[i] release];
   }
}


-initWithFrame:(CGRect)rect {
   CGLError error;

   _frame=rect;
   // layers that go away queue their texture names here, the next frame frees them
   _deleteTextureIds=[[NSMutableArray alloc] init];
   // with the ES backend chosen the layers are drawn by OpenGL ES, a CGL context is not made
   if(O2GraphicsBackendMode()!=kO2BackendSoftware && (_renderer=[[CARenderer rendererWithGLESSize:rect.size] retain])!=nil){
    _usesES=YES;
    [_renderer setGLESFlipped:YES];
    os_unfair_lock_lock(&liveContextsLock);
    for(int i=0;i<MAX_LIVE_CONTEXTS;i++)
     if(liveContexts[i]==nil){
      liveContexts[i]=self;
      break;
     }
    os_unfair_lock_unlock(&liveContextsLock);
    return self;
   }

   // alpha for the readback over the window, stencil for rounded clipping and masks
   CGLPixelFormatAttribute attributes[]={
    kCGLPFAColorSize,24,
    kCGLPFAAlphaSize,8,
    kCGLPFADepthSize,16,
    kCGLPFAStencilSize,8,
    0,
   };
   GLint numberOfVirtualScreens;
      
   CGLChoosePixelFormat(attributes,&_pixelFormat,&numberOfVirtualScreens);

   if((error=CGLCreateContext(_pixelFormat,NULL,&_glContext))!=kCGLNoError){
    static dispatch_once_t once;

    dispatch_once(&once,^{ NSLog(@"no OpenGL (%d), layers are drawn by the CPU",error); });
    _glContext=NULL;
    _software=YES;
   }

   _frame=rect;
   
   GLint width=rect.size.width;
   GLint height=rect.size.height;
   
   GLint backingOrigin[2]={rect.origin.x,rect.origin.y};
   GLint backingSize[2]={width,height};
   GLint opacity=0;

   if(!_software){
    CGLSetParameter(_glContext,kCGLCPSurfaceBackingOrigin,backingOrigin);
    CGLSetParameter(_glContext,kCGLCPSurfaceBackingSize,backingSize);
    CGLSetParameter(_glContext,kCGLCPSurfaceOpacity,&opacity);
   }

   _renderer=[[CARenderer rendererWithCGLContext:_glContext options:nil] retain];
   [_renderer setBounds:CGRectMake(0,0,rect.size.width,rect.size.height)];
   os_unfair_lock_lock(&liveContextsLock);
   for(int i=0;i<MAX_LIVE_CONTEXTS;i++)
    if(liveContexts[i]==nil){
     liveContexts[i]=self;
     break;
    }
   os_unfair_lock_unlock(&liveContextsLock);
      
   return self;
}

-(void)dealloc {
   os_unfair_lock_lock(&liveContextsLock);
   for(int i=0;i<MAX_LIVE_CONTEXTS;i++)
    if(liveContexts[i]==self)
     liveContexts[i]=nil;
   os_unfair_lock_unlock(&liveContextsLock);
   [_timer invalidate];
   [_timer release];
   [_deleteTextureIds release];
   [_renderer release];
   // layers outlive their window's context, the tree must not keep pointing at it
   [_layer _contextWillGoAway:self];
   [_layer release];
   [super dealloc];
}

-(void)setFrame:(CGRect)rect {
   BOOL resized=rect.size.width!=_frame.size.width || rect.size.height!=_frame.size.height;

   _frame=rect;
   if(_usesES){
    if(resized){
     CARenderer *renderer=[[CARenderer rendererWithGLESSize:rect.size] retain];

     if(renderer!=nil){
      [renderer setGLESFlipped:YES];
      [renderer setLayer:_layer];
      [_renderer release];
      _renderer=renderer;
     }
    }
    return;
   }
   if(_software){
    [_renderer setBounds:CGRectMake(0,0,rect.size.width,rect.size.height)];
    return;
   }
   
   GLint width=rect.size.width;
   GLint height=rect.size.height;
   
   GLint backingOrigin[2]={rect.origin.x,rect.origin.y};
   GLint backingSize[2]={width,height};

   CGLSetParameter(_glContext,kCGLCPSurfaceBackingOrigin,backingOrigin);
   CGLSetParameter(_glContext,kCGLCPSurfaceBackingSize,backingSize);
   [_renderer setBounds:CGRectMake(0,0,rect.size.width,rect.size.height)];
}

-(void)setLayer:(CALayer *)layer {
   layer=[layer retain];
   // the tree being replaced keeps no pointer to this context, which can go away before it does
   if(_layer!=layer)
    [_layer _contextWillGoAway:self];
   [_layer release];
   _layer=layer;

   [_layer _setContext:self];
   [_renderer setLayer:layer];
}

-(void)invalidate {
   // the view is going away: a redisplay block already queued must not message it
   _delegate=nil;
   os_unfair_lock_lock(&liveContextsLock);
   for(int i=0;i<MAX_LIVE_CONTEXTS;i++)
    if(liveContexts[i]==self)
     liveContexts[i]=nil;
   os_unfair_lock_unlock(&liveContextsLock);
}

-(void)assignTextureIdsToLayerTree:(CALayer *)layer {

   if([layer _textureId]==nil){
    GLuint texture;
    
    glGenTextures(1,&texture);
    [layer _setTextureId:[NSNumber numberWithUnsignedInt:texture]];
   }
   
   for(CALayer *child in layer.sublayers)
    [self assignTextureIdsToLayerTree:child];
}

static void prepareLayerTree(CALayer *layer) {
   if (layer == nil || layer.hidden)
    return;
   [layer layoutIfNeeded];
   [layer displayIfNeeded];
   NSArray *subs = [[layer sublayers] copy];
   for (CALayer *child in subs)
    prepareLayerTree(child);
   [subs release];
}

-(BOOL)deletePendingGLESTextures {
   NSUInteger count=[_deleteTextureIds count],i=0;
   if(count==0)
    return YES;
   unsigned names[count];

   for(NSNumber *number in _deleteTextureIds)
    names[i++]=[number unsignedIntValue];
   if(![_renderer deleteGLESTextures:names count:(int)count])
    return NO;
   [_deleteTextureIds removeAllObjects];
   return YES;
}

-(void)renderLayer:(CALayer *)layer {
   @autoreleasepool {
   prepareLayerTree(layer);
   if(_usesES){
    BOOL deleted=[self deletePendingGLESTextures];
    [_renderer render];
    // Rendering may have created a replacement for a busy target.
    if(!deleted)
     [self deletePendingGLESTextures];
    return;
   }
   // -createImage draws them
   if(_software)
    return;
   // an app that made its own context current once draws into it after this
   CGLContextObj previous=CGLGetCurrentContext();

   CGLSetCurrentContext(_glContext);

   glEnable(GL_DEPTH_TEST);
   //glShadeModel(GL_SMOOTH);

   GLint width=_frame.size.width;
   GLint height=_frame.size.height;
   
   glViewport(0,0,width,height);
   glMatrixMode(GL_PROJECTION);
   glLoadIdentity();
   // deep enough for nested sublayers, each a step nearer than its parent
   glOrtho(0,width,0,height,-1000,1000);
   glMatrixMode(GL_MODELVIEW);
   glLoadIdentity();
   glEnable(GL_TEXTURE_2D);
   glEnableClientState(GL_VERTEX_ARRAY);
   glEnableClientState(GL_TEXTURE_COORD_ARRAY);
   
   GLsizei i=0;
   GLuint  deleteIds[[_deleteTextureIds count]];
   
   for(NSNumber *number in _deleteTextureIds)
    deleteIds[i++]=[number unsignedIntValue];
   
   if(i>0)
    glDeleteTextures(i,deleteIds);
   
   [_deleteTextureIds removeAllObjects];
   
   [self assignTextureIdsToLayerTree:layer];
   
   [_renderer render];
   if(previous!=_glContext)
    CGLSetCurrentContext(previous);
   }
}

-(void)render {
   [self renderLayer:_layer];
}

static BOOL layerTreeHasAnimations(CALayer *layer) {
   if(layer==nil)
    return NO;
   if([[layer animationKeys] count]>0)
    return YES;
   for(CALayer *child in [layer sublayers])
    if(layerTreeHasAnimations(child))
     return YES;
   return NO;
}

-(void)timer:(NSTimer *)timer {
   [_renderer beginFrameAtTime:CACurrentMediaTime() timeStamp:NULL];
   [self render];
   [_renderer endFrame];
   if(_delegate!=nil)
    [_delegate layerContextNeedsDisplay:self];
   if(!layerTreeHasAnimations(_layer)){
    [_timer invalidate];
    [_timer release];
    _timer=nil;
   }
}

-(void)startTimerIfNeeded {
   if(_timer==nil)
    _timer=[[NSTimer scheduledTimerWithTimeInterval:1.0/60.0 target:self selector:@selector(timer:) userInfo:nil repeats:YES] retain];
}

-(void)deleteTextureId:(NSNumber *)textureId {
   if(textureId==nil)
    return;
   [_deleteTextureIds addObject:textureId];
}

-(void)setDelegate:delegate {
   _delegate=delegate;
}

// coalesced so a burst of property changes costs one display
-(void)_layerTreeChanged {
   if(_renderScheduled || _delegate==nil)
    return;
   _renderScheduled=YES;
   [self retain];
   // runs inside a run loop wait, so it drains its own pool (a frame's contents and images)
   dispatch_async(dispatch_get_main_queue(),^{
    @autoreleasepool {
     _renderScheduled=NO;
     if([_delegate respondsToSelector:@selector(layerContextNeedsDisplay:)])
      [_delegate performSelector:@selector(layerContextNeedsDisplay:) withObject:self];
    }
    [self release];
   });
}

static void releasePixels(void *info,const void *data,size_t size){
   free((void *)data);
}

-(BOOL)exportFrameFD:(int *)fd stride:(int *)stride fourcc:(unsigned *)fourcc modifier:(unsigned long long *)modifier bufferID:(unsigned long long *)bufferID {
   return _usesES && [_renderer exportGLESFrameFD:fd stride:stride fourcc:fourcc modifier:modifier bufferID:bufferID];
}

-(void)advanceFrameWithIdle:(BOOL (^)(unsigned long long))idle {
   if(_usesES)
    [_renderer advanceGLESFrameWithIdle:idle];
}

-(unsigned)GLESTexture {
   return _usesES ? [_renderer GLESTexture] : 0;
}

-(CGImageRef)createImage {
   size_t width=_frame.size.width,height=_frame.size.height,row=width*4;
   uint8_t *flipped,*pixels;

   if(width==0 || height==0)
    return NULL;
   if(_software){
    CGColorSpaceRef rgb=CGColorSpaceCreateDeviceRGB();
    CGContextRef bitmap=CGBitmapContextCreate(NULL,width,height,8,row,rgb,kCGImageAlphaPremultipliedFirst|kCGBitmapByteOrder32Little);
    CGImageRef drawn=NULL;

    CGColorSpaceRelease(rgb);
    if(bitmap!=NULL){
     [_renderer renderSoftwareInContext:bitmap];
     drawn=CGBitmapContextCreateImage(bitmap);
     CGContextRelease(bitmap);
    }
    return drawn;
   }
   pixels=malloc(row*height);
   flipped=malloc(row*height);
   if(pixels==NULL || flipped==NULL){
    free(pixels);
    free(flipped);
    return NULL;
   }
   if(_usesES){
    // the ES target reads back as RGBA
    if(![_renderer readPixelsRGBA:pixels]){
     free(pixels);
     free(flipped);
     return NULL;
    }
    for(size_t i=0;i<width*height;i++){
     uint8_t *p=pixels+i*4,t=p[0];

     p[0]=p[2];
     p[2]=t;
    }
   }
   else {
    CGLContextObj previous=CGLGetCurrentContext();

    CGLSetCurrentContext(_glContext);
    glPixelStorei(GL_PACK_ALIGNMENT,1);
    glReadPixels(0,0,width,height,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
    if(previous!=_glContext)
     CGLSetCurrentContext(previous);
   }
   for(size_t y=0;y<height;y++)
    memcpy(flipped+y*row,pixels+(_usesES ? y : height-1-y)*row,row);
   free(pixels);

   CGDataProviderRef provider=CGDataProviderCreateWithData(NULL,flipped,row*height,releasePixels);
   CGColorSpaceRef space=CGColorSpaceCreateDeviceRGB();
   CGImageRef image=CGImageCreate(width,height,8,32,row,space,kCGImageAlphaPremultipliedFirst|kCGBitmapByteOrder32Little,provider,NULL,NO,kCGRenderingIntentDefault);

   CGColorSpaceRelease(space);
   CGDataProviderRelease(provider);
   return image;
}

@end

