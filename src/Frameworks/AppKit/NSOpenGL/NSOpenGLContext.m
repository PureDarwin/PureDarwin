/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#include <pthread.h>
#import <AppKit/NSOpenGLContext.h>
#import <AppKit/NSOpenGLPixelFormat.h>
#import <AppKit/NSGraphicsContext.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSView.h>
#import <QuartzCore/CALayer.h>
#import <QuartzCore/CATransform3D.h>
#import <AppKit/NSWindow-Private.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl.h>
#import <ApplicationServices/ApplicationServices.h>
#include <stdlib.h>
#import <objc/runtime.h>
#include <string.h>
#include <dispatch/dispatch.h>
#import <Foundation/NSThread-Private.h>

// OpenGL.framework: swaps a view's pbuffer pair and names the shown one with an IOSurface
extern void *CGLPDPresentDrawable(CGLContextObj context);
// whether a surface is such a frame
extern int CGLPDGetSurfaceDMABuf(void *surface,int *fd,int *stride,int *offset,unsigned *fourcc,unsigned long long *modifier);
// what CGLFlushDrawable shows a frame with, programs also call that without going through flushBuffer
extern void CGLPDSetPresenter(CGLContextObj context,void (*present)(void *info),void *info);

@interface NSOpenGLContext(private)
-(void)_clearCurrentContext;
-(void)_presentFrame;
@end

static void _presentContext(void *info) {
   [(NSOpenGLContext *)info _presentFrame];
}

static void _freeImageBytes(void *info,const void *data,size_t size) {
   free((void *)data);
}

@implementation NSOpenGLContext

static inline NSOpenGLContext *_currentContext(){
   return (NSOpenGLContext *)NSThreadSharedInstanceDoNotCreate(@"NSOpenGLContext");
}

static void _setCurrentContext(NSOpenGLContext *context){
   [NSCurrentThread() setSharedObject:context forClassName:@"NSOpenGLContext"];
}

static inline void _clearCurrentContext(){
   [_currentContext() _clearCurrentContext];
   _setCurrentContext(nil);
}

+(NSOpenGLContext *)currentContext {
   return _currentContext();
}

+(void)clearCurrentContext {
   _clearCurrentContext();
}

-initWithFormat:(NSOpenGLPixelFormat *)pixelFormat shareContext:(NSOpenGLContext *)shareContext {
   CGLError error;

    if(_pixelFormat!=nil){
        // Cocoa's NSOpenGLContext can withstand a double init and I know of at least one app that does it
        // Maybe Cocoa just leaks, we don't
        [_pixelFormat release];
        _pixelFormat==nil;
        CGLReleaseContext(_glContext);
        _glContext=NULL;
    }
    
   _pixelFormat=[pixelFormat retain];
   if((error=CGLCreateContext([_pixelFormat CGLPixelFormatObj],[shareContext CGLContextObj],(CGLContextObj *)&_glContext))!=kCGLNoError)
    NSLog(@"CGLCreateContext failed with %d in %s %d",error,__FILE__,__LINE__);
        
   return self;
}

// wraps a context created with CGL directly, Wine's winemac makes its own and hands it in here
-initWithCGLContextObj:(void *)context {
   CGLPixelFormatObj format;

   if(context==NULL){
    [self release];
    return nil;
   }
   _glContext=CGLRetainContext(context);
   format=CGLGetPixelFormat(context);
   if(format!=NULL)
    _pixelFormat=[[NSOpenGLPixelFormat alloc] initWithCGLPixelFormatObj:format];
   return self;
}

-(void)dealloc {
// FIXME: this doesn't actually work because if we are the current context we're retained by the thread shared object dict
   if(_currentContext()==self)
      _clearCurrentContext();
   CGLPDSetPresenter(_glContext,NULL,self);
   [_pixelFormat release];
   _view=nil;
   
   
   CGLReleaseContext(_glContext);
   [super dealloc];
}

-(NSOpenGLPixelFormat *)pixelFormat {
   return _pixelFormat;
}

-(NSView *)view {
   return _view;
}

-(NSOpenGLPixelBuffer *)pixelBuffer {
   NSUnimplementedMethod();
   return nil;
}

-(GLenum)pixelBufferCubeMapFace {
   NSUnimplementedMethod();
   return 0;
}

-(GLint)pixelBufferMipMapLevel {
   NSUnimplementedMethod();
   return 0;
}

-(void *)CGLContextObj {
   return _glContext;
}

-(void)getValues:(GLint *)vals forParameter:(NSOpenGLContextParameter)parameter {   
   CGLGetParameter(_glContext,parameter,vals);
}

-(void)setValues:(const GLint *)vals forParameter:(NSOpenGLContextParameter)parameter {   
   CGLSetParameter(_glContext,parameter,vals);
}

-(void)updateViewParameters {
    NSRect rect=[_view bounds];
    
    if([_view window]!=nil)
        rect=[_view convertRect:rect toView:nil];
   
   GLint size[2]={
    rect.size.width,
    rect.size.height };
   GLint origin[2]={
    rect.origin.x,
    rect.origin.y };
   GLint hidden[1]= {
    [_view isHidden] ? 1 : 0
   };
   
   CGLSetParameter(_glContext,kCGLCPSurfaceBackingSize,size);
   CGLSetParameter(_glContext,kCGLCPSurfaceBackingOrigin,origin);
   CGLSetParameter(_glContext,kCGLCPSurfaceHidden,hidden);
}

-(void)setView:(NSView *)view {
   if(_view!=view)
    _hasPrepared=NO;
    
   _view=view;
      
   CGLLockContext(_glContext);
   
   GLint num[1]={[[_view window] windowNumber]};
   
   CGLSetParameter(_glContext,kCGLCPSurfaceWindowNumber,num);
   CGLPDSetPresenter(_glContext,view!=nil ? _presentContext : NULL,self);
   
   [self update];

   CGLUnlockContext(_glContext);
}

-(void)makeCurrentContext {
   CGLError error;
   
   if((error=CGLSetCurrentContext(_glContext))!=kCGLNoError)
    NSLog(@"CGLSetCurrentContext failed with %d in %s %d",error,__FILE__,__LINE__);
    
   _setCurrentContext(self);

#if 0
/*
   We need to reload the view values when becoming current because it may
   have moved windows since the last make current
 */
 // Possible this shouldnt be done here, especially on a non-main thread
 
 // Don't do this here due to threading reason. Figure out where to do this when moving windows, view _setWindow ?
   [self updateViewParameters];
#endif

   if(!_hasPrepared){
    _hasPrepared=YES;

// NSOpenGLContext will call prepareOpenGL on any view, not just NSOpenGLView    
    if([_view respondsToSelector:@selector(prepareOpenGL)])
     [_view performSelector:@selector(prepareOpenGL)];
   }
   
}

-(void)_clearCurrentContext {
   CGLError error;
   
   if((error=CGLSetCurrentContext(NULL))!=kCGLNoError)
    NSLog(@"CGLSetCurrentContext failed with %d in %s %d",error,__FILE__,__LINE__);
}

-(int)currentVirtualScreen {
   NSUnimplementedMethod();
   return 0;
}

-(void)setCurrentVirtualScreen:(int)screen {
   NSUnimplementedMethod();
}

-(void)setFullScreen {
   if(_view!=nil)
    NSLog(@"NSOpenGLContext has view, full-screen not allowed");
    
   NSUnimplementedMethod();
}

-(void)setOffscreen:(void *)bytes width:(long)width height:(long)height rowbytes:(long)rowbytes {
   NSUnimplementedMethod();
}

-(void)setPixelBuffer:(NSOpenGLPixelBuffer *)pixelBuffer cubeMapFace:(unsigned long)cubeMapFace mipMapLeve:(long)mipMapLevel currentVirtualScreen:(int)screen {
   NSUnimplementedMethod();
}

-(void)setTextureImageToPixelBuffer:(NSOpenGLPixelBuffer *)pixelBuffer colorBuffer:(GLenum)source {
   NSUnimplementedMethod();
}

-(void)update {
    [self updateViewParameters];
}

-(void)clearDrawable {
    [self setView:nil];
}

-(void)copyAttributesFromContext:(NSOpenGLContext *)context withMask:(unsigned int)mask {
   NSUnimplementedMethod();
}

-(void)createTexture:(GLenum)identifier fromView:(NSView *)view internalFormat:(GLenum)internalFormat {
   NSUnimplementedMethod();
}

// the drawable as a top-down image: GL reads rows bottom up, pixels as BGRA words
static CGImageRef _createImageFromDrawable(CGLContextObj context) {
   GLint size[2]={0,0},alignment,rowLength,readBuffer,drawBuffer;

   if(CGLGetParameter(context,kCGLCPSurfaceBackingSize,size)!=kCGLNoError || size[0]<=0 || size[1]<=0)
    return NULL;

   size_t   rowBytes=(size_t)size[0]*4;
   uint8_t *pixels=malloc(rowBytes*size[1]);
   uint8_t *flipped=malloc(rowBytes*size[1]);

#if defined(__EMSCRIPTEN__)
   // WebGL reads only RGBA bytes and has no read buffer to choose: read those and swap red and blue into BGRA
   (void)readBuffer;
   drawBuffer=0;
   (void)rowLength;
   glGetIntegerv(GL_PACK_ALIGNMENT,&alignment);
   glPixelStorei(GL_PACK_ALIGNMENT,4);
   glReadPixels(0,0,size[0],size[1],GL_RGBA,GL_UNSIGNED_BYTE,pixels);
   glPixelStorei(GL_PACK_ALIGNMENT,alignment);
   for(size_t i=0;i<(size_t)size[0]*size[1];i++){
    uint8_t red=pixels[i*4];

    pixels[i*4]=pixels[i*4+2];
    pixels[i*4+2]=red;
   }
#else
   // the buffer the frame was drawn to: Mesa's pbuffers read the front one by default
   glGetIntegerv(GL_READ_BUFFER,&readBuffer);
   glGetIntegerv(GL_DRAW_BUFFER,&drawBuffer);
   glGetIntegerv(GL_PACK_ALIGNMENT,&alignment);
   glGetIntegerv(GL_PACK_ROW_LENGTH,&rowLength);
   glReadBuffer(drawBuffer);
   glPixelStorei(GL_PACK_ALIGNMENT,4);
   glPixelStorei(GL_PACK_ROW_LENGTH,0);
   glReadPixels(0,0,size[0],size[1],GL_BGRA,GL_UNSIGNED_INT_8_8_8_8_REV,pixels);
   glPixelStorei(GL_PACK_ALIGNMENT,alignment);
   glPixelStorei(GL_PACK_ROW_LENGTH,rowLength);
   glReadBuffer(readBuffer);
#endif

   // PD_GL_TRACE=1 logs each frame's size and how much of it was drawn
   if(getenv("PD_GL_TRACE")){
    size_t drawn=0;

    for(size_t i=0;i<(size_t)size[0]*size[1];i++)
     drawn+=((uint32_t *)pixels)[i]!=0;
    NSLog(@"flushBuffer %dx%d buffer %x drawn %zu",size[0],size[1],drawBuffer,drawn);
   }
   for(GLint y=0;y<size[1];y++)
    memcpy(flipped+rowBytes*y,pixels+rowBytes*(size[1]-1-y),rowBytes);
   free(pixels);

   CGColorSpaceRef   space=CGColorSpaceCreateDeviceRGB();
   CGDataProviderRef provider=CGDataProviderCreateWithData(NULL,flipped,rowBytes*size[1],_freeImageBytes);
   CGImageRef        image=CGImageCreate(size[0],size[1],8,32,rowBytes,space,kCGBitmapByteOrder32Little|kCGImageAlphaNoneSkipFirst,
                                         provider,NULL,NO,kCGRenderingIntentDefault);

   CGDataProviderRelease(provider);
   CGColorSpaceRelease(space);
   return image;
}

// the layer tree and the window belong to the main thread, a frame flushed on a render thread is handed over
static void _setLayerContents(NSView *view,CALayer *layer,CFTypeRef contents) {
   if([NSThread isMainThread]){
    [layer setContents:(id)contents];
    [[view window] flushWindow];
    return;
   }
   [view retain];
   [layer retain];
   CFRetain(contents);
   dispatch_async(dispatch_get_main_queue(),^{
    [layer setContents:(id)contents];
    [[view window] flushWindow];
    CFRelease(contents);
    [layer release];
    [view release];
   });
}

// whether nothing behind the layer shows through: a presented frame is stored without alpha and fills its layer
__attribute__((visibility("hidden"))) BOOL _NSOpenGLFrameCoversLayer(CALayer *layer) {
   int                fd,stride,offset;
   unsigned           fourcc;
   unsigned long long modifier;

   if([layer contents]==nil || !CGLPDGetSurfaceDMABuf((void *)[layer contents],&fd,&stride,&offset,&fourcc,&modifier))
    return NO;
   return ![layer isHidden] && [layer opacity]>=1 && [layer cornerRadius]==0 && [layer mask]==nil
     && [[layer contentsGravity] isEqualToString:kCAGravityResize] && CATransform3DIsIdentity([layer transform]);
}

// the view's own drawing must not replace the frame in the layer
static void _keepFrameInLayer(CALayer *layer) {
   if(layer!=nil && objc_getAssociatedObject(layer,@selector(flushBuffer))==nil)
    objc_setAssociatedObject(layer,@selector(flushBuffer),[NSNumber numberWithBool:YES],OBJC_ASSOCIATION_RETAIN);
}

// a view without a layer gets one for its frames, reading them back costs a large window half its frame rate
static void _presentInNewLayer(NSView *view,CFTypeRef surface) {
   if(![NSThread isMainThread]){
    [view retain];
    CFRetain(surface);
    dispatch_async(dispatch_get_main_queue(),^{
     _presentInNewLayer(view,surface);
     CFRelease(surface);
     [view release];
    });
    return;
   }
   if([view window]==nil)
    return;
   if([view layer]==nil)
    [view setWantsLayer:YES];
   _keepFrameInLayer([view layer]);
   _setLayerContents(view,[view layer],surface);
}

// NSView's own focus: NSOpenGLView's would take the GL context to this thread
static void _drawImageInView(NSView *view,CGImageRef image) {
   if([view window]==nil || ![view canDraw])
    return;
   ((void (*)(id,SEL))[NSView instanceMethodForSelector:@selector(lockFocus)])(view,@selector(lockFocus));

   CGContextRef port=[[NSGraphicsContext currentContext] graphicsPort];
   NSRect       bounds=[view bounds];

   CGContextSaveGState(port);
   if([view isFlipped]){
    CGContextTranslateCTM(port,0,bounds.origin.y*2+bounds.size.height);
    CGContextScaleCTM(port,1,-1);
   }
   CGContextDrawImage(port,CGRectMake(bounds.origin.x,bounds.origin.y,bounds.size.width,bounds.size.height),image);
   CGContextRestoreGState(port);
   ((void (*)(id,SEL))[NSView instanceMethodForSelector:@selector(unlockFocus)])(view,@selector(unlockFocus));
   [[view window] flushWindow];
}

// the window's drawing belongs to the main thread: a render thread leaves its frame there, a newer one takes its place
static void _drawImageOnMainThread(NSView *view,CGImageRef image) {
   static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
   static char            key;
   BOOL                   waiting;

   pthread_mutex_lock(&lock);
   waiting=objc_getAssociatedObject(view,&key)!=nil;
   objc_setAssociatedObject(view,&key,(id)image,OBJC_ASSOCIATION_RETAIN);
   pthread_mutex_unlock(&lock);
   if(waiting)
    return;
   [view retain];
   dispatch_async(dispatch_get_main_queue(),^{
    pthread_mutex_lock(&lock);
    CGImageRef newest=(CGImageRef)[objc_getAssociatedObject(view,&key) retain];
    objc_setAssociatedObject(view,&key,nil,OBJC_ASSOCIATION_RETAIN);
    pthread_mutex_unlock(&lock);
    if(newest!=NULL)
     _drawImageInView(view,newest);
    CGImageRelease(newest);
    [view release];
   });
}

-(void)flushBuffer {
   CGLContextObj previous=CGLGetCurrentContext();

   if(previous!=_glContext)
    CGLSetCurrentContext(_glContext);
   CGLFlushDrawable(_glContext);
   if(previous!=_glContext)
    CGLSetCurrentContext(previous);
}

// there is no GL surface in the window here: the frame is read back and drawn into the view like any other content
-(void)_presentFrame {
   CGLContextObj previous=CGLGetCurrentContext();
   CGImageRef    image;
   BOOL          focused;
   void         *surface=NULL;

   if(_view==nil || [_view window]==nil)
    return;

   // a layer-backed view shows its layer's contents, a frame drawn under lockFocus never reaches the screen
   CALayer *layer=[_view layer];

   _keepFrameInLayer(layer);
   if(previous!=_glContext)
    CGLSetCurrentContext(_glContext);
   // the layer samples the pbuffer the frame was drawn in, so nothing is read back
   surface=CGLPDPresentDrawable(_glContext);
   image=surface==NULL ? _createImageFromDrawable(_glContext) : NULL;
   if(previous!=_glContext)
    CGLSetCurrentContext(previous);

   if(surface!=NULL){
    if(getenv("PD_GL_TRACE"))
     NSLog(@"flushBuffer presents surface %p",surface);
    if(layer!=nil)
     _setLayerContents(_view,layer,surface);
    else
     _presentInNewLayer(_view,surface);
    return;
   }
   if(image==NULL)
    return;

   if(layer!=nil){
    _setLayerContents(_view,layer,image);
    CGImageRelease(image);
    return;
   }

   if(![NSThread isMainThread]){
    _drawImageOnMainThread(_view,image);
    CGImageRelease(image);
    return;
   }

   focused=([NSView focusView]==_view);
   if(focused || [_view lockFocusIfCanDraw]){
    CGContextRef port=[[NSGraphicsContext currentContext] graphicsPort];
    NSRect       bounds=[_view bounds];

    CGContextSaveGState(port);
    if([_view isFlipped]){
     CGContextTranslateCTM(port,0,bounds.origin.y*2+bounds.size.height);
     CGContextScaleCTM(port,1,-1);
    }
    CGContextDrawImage(port,CGRectMake(bounds.origin.x,bounds.origin.y,bounds.size.width,bounds.size.height),image);
    CGContextRestoreGState(port);
    if(!focused)
     [_view unlockFocus];
    // drawNow-style drawing outside -display has nobody else to flush it, inside -display the flush waits
    [[_view window] flushWindow];
   }
   CGImageRelease(image);
}

@end
