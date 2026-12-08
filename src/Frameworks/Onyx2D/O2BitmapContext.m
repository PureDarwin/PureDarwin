/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Onyx2D/O2BitmapContext.h>
#import <Onyx2D/O2GraphicsState.h>
#import <Onyx2D/O2Image.h>
#import <Onyx2D/O2DataProvider.h>
#import <Onyx2D/O2ColorSpace.h>
#import <Onyx2D/O2Exceptions.h>
#import <Onyx2D/O2Surface.h>
#import <Onyx2D/O2Encoder_PNG.h>
#import <Onyx2D/O2DataConsumer.h>
@implementation O2BitmapContext

-initWithSurface:(O2Surface *)surface flipped:(BOOL)flipped {
   O2AffineTransform flip=flipped?O2AffineTransformIdentity:O2AffineTransformMake(1,0,0,-1,0,O2ImageGetHeight(surface));
   O2GState  *initialState=[[[O2GState alloc] initWithDeviceTransform:flip] autorelease];

   [super initWithGraphicsState:initialState];
   _surface=[surface retain];
   return self;
}

-(Class)surfaceClass {
   return [O2Surface class];
}

-initWithBytes:(void *)bytes width:(size_t)width height:(size_t)height bitsPerComponent:(size_t)bitsPerComponent bytesPerRow:(size_t)bytesPerRow colorSpace:(O2ColorSpaceRef)colorSpace bitmapInfo:(O2BitmapInfo)bitmapInfo releaseCallback:(O2BitmapContextReleaseDataCallback)releaseCallback releaseInfo:(void *)releaseInfo {
   // like Quartz, an empty bitmap is not a context: a view that has no size yet asks for one
   if(width==0 || height==0){
    [self release];
    return nil;
   }

   O2Surface *surface=[[[self surfaceClass] alloc] initWithBytes:bytes width:width height:height bitsPerComponent:bitsPerComponent bytesPerRow:bytesPerRow colorSpace:colorSpace bitmapInfo:bitmapInfo];

   if(surface==nil){
    [self release];
    return nil;
   }

   [self initWithSurface:surface flipped:NO];
   [surface release];
   return self;
}

-(void)dealloc {
   [_surface release];
   [super dealloc];
}

-(O2Surface *)surface {
   return _surface;
}

O2ContextRef O2BitmapContextCreateWithData(void *data,size_t width,size_t height,size_t bitsPerComponent,size_t bytesPerRow,O2ColorSpaceRef colorSpace,O2BitmapInfo bitmapInfo,O2BitmapContextReleaseDataCallback releaseCallback,void *releaseInfo) {
   return [O2Context createWithBytes:data width:width height:height bitsPerComponent:bitsPerComponent bytesPerRow:bytesPerRow colorSpace:colorSpace bitmapInfo:bitmapInfo releaseCallback:releaseCallback releaseInfo:releaseInfo];
}

O2ContextRef O2BitmapContextCreate(void *data,size_t width,size_t height,size_t bitsPerComponent,size_t bytesPerRow,O2ColorSpaceRef colorSpace,O2BitmapInfo bitmapInfo) {
   return O2BitmapContextCreateWithData(data,width,height,bitsPerComponent,bytesPerRow,colorSpace,bitmapInfo,NULL,NULL);
}

// the getters answer 0 for a context that is not a bitmap context, as Quartz does
static O2Surface *bitmapSurface(O2ContextRef context) {
   return [context isKindOfClass:[O2BitmapContext class]] ? ((O2BitmapContextRef)context)->_surface : nil;
}

void  *O2BitmapContextGetData(O2ContextRef selfX) {
   return [bitmapSurface(selfX) pixelBytes];
}

size_t O2BitmapContextGetWidth(O2ContextRef selfX) {
   O2Surface *surface=bitmapSurface(selfX);

   return surface ? O2ImageGetWidth((O2ImageRef)surface) : 0;
}

size_t O2BitmapContextGetHeight(O2ContextRef selfX) {
   O2Surface *surface=bitmapSurface(selfX);

   return surface ? O2ImageGetHeight((O2ImageRef)surface) : 0;
}

size_t O2BitmapContextGetBitsPerComponent(O2ContextRef selfX) {
   O2Surface *surface=bitmapSurface(selfX);

   return surface ? O2ImageGetBitsPerComponent((O2ImageRef)surface) : 0;
}

size_t O2BitmapContextGetBitsPerPixel(O2ContextRef self) {
   if(bitmapSurface(self)==nil)
    return 0;
   size_t result=O2BitmapContextGetBitsPerComponent(self)*O2ColorSpaceGetNumberOfComponents(O2BitmapContextGetColorSpace(self));
   
   switch(O2BitmapContextGetAlphaInfo(self)){
   
    case kO2ImageAlphaNone:
     break;
     
    case kO2ImageAlphaPremultipliedLast:
     result+=O2BitmapContextGetBitsPerComponent(self);
     break;

    case kO2ImageAlphaPremultipliedFirst:
     result+=O2BitmapContextGetBitsPerComponent(self);
     break;

    case kO2ImageAlphaLast:
     result+=O2BitmapContextGetBitsPerComponent(self);
     break;

    case kO2ImageAlphaFirst:
     result+=O2BitmapContextGetBitsPerComponent(self);
     break;

    case kO2ImageAlphaNoneSkipLast:
     break;

    case kO2ImageAlphaNoneSkipFirst:
     break;

    case kO2ImageAlphaOnly:
     break;
   }
   
   return result;
}

size_t O2BitmapContextGetBytesPerRow(O2ContextRef selfX) {
   O2Surface *surface=bitmapSurface(selfX);

   return surface ? O2ImageGetBytesPerRow((O2ImageRef)surface) : 0;
}

O2ColorSpaceRef  O2BitmapContextGetColorSpace(O2ContextRef selfX) {
   O2Surface *surface=bitmapSurface(selfX);

   return surface ? O2ImageGetColorSpace((O2ImageRef)surface) : 0;
}

O2ImageAlphaInfo O2BitmapContextGetAlphaInfo(O2ContextRef selfX) {
   O2Surface *surface=bitmapSurface(selfX);

   return surface ? O2ImageGetAlphaInfo((O2ImageRef)surface) : 0;
}

O2BitmapInfo O2BitmapContextGetBitmapInfo(O2ContextRef selfX) {
   O2Surface *surface=bitmapSurface(selfX);

   return surface ? O2ImageGetBitmapInfo((O2ImageRef)surface) : 0;
}

/* -[NSBitmapImageRep initWithFocusedViewRect:] feeds this straight to
 * -initWithData:, which decodes an image file, so this returns encoded PNG
 * rather than raw pixels. Without it every icon resize raised, because the
 * abstract O2Context version is an invalid-abstract-invocation. */
-(NSData *)captureBitmapInRect:(NSRect)rect {
   if(_surface==nil)
    return nil;

   O2ImageRef whole=O2SurfaceCreateImage(_surface);

   if(whole==NULL)
    return nil;

   /* An empty or out-of-bounds rect means "everything"; O2ImageCreateWithImageInRect
    * cannot crop to nothing. */
   O2ImageRef image=whole;

   if(rect.size.width>=1 && rect.size.height>=1){
    O2ImageRef cropped=O2ImageCreateWithImageInRect(whole,rect);

    if(cropped!=NULL){
     image=cropped;
     O2ImageRelease(whole);
    }
   }

   CFMutableDataRef data=CFDataCreateMutable(kCFAllocatorDefault,0);
   O2DataConsumerRef consumer=(data!=NULL)?O2DataConsumerCreateWithCFData(data):NULL;

   if(consumer!=NULL){
    O2PNGEncoderRef encoder=O2PNGEncoderCreate(consumer);

    if(encoder!=NULL){
     O2PNGEncoderWriteImage(encoder,image,NULL);
     O2PNGEncoderDealloc(encoder);
    }
    O2DataConsumerRelease(consumer);
   }

   O2ImageRelease(image);

   if(data==NULL)
    return nil;

   return [(NSData *)data autorelease];
}

O2ImageRef O2BitmapContextCreateImage(O2ContextRef selfX) {
   O2BitmapContextRef self=(O2BitmapContextRef)selfX;

   /* Callers reach here with a nil context when an image has no drawable
    * representation; that is their bug, but it should not be a crash. */
   if(self==NULL)
    return NULL;
   // Quartz gives NULL for a context that is not a bitmap context, Tk asks the view's context
   if(![selfX isKindOfClass:[O2BitmapContext class]])
    return NULL;

   return O2SurfaceCreateImage(self->_surface);
}

@end
