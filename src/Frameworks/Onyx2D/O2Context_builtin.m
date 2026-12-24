/*
 * Copyright (c) 2007 The Khronos Group Inc.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and /or associated documentation files
 * (the "Materials "), to deal in the Materials without restriction,
 * including without limitation the rights to use, copy, modify, merge,
 * publish, distribute, sublicense, and/or sell copies of the Materials,
 * and to permit persons to whom the Materials are furnished to do so,
 * subject to the following conditions: 
 *
 * The above copyright notice and this permission notice shall be included 
 * in all copies or substantial portions of the Materials. 
 *
 * THE MATERIALS ARE PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
 * EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
 * IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
 * DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE MATERIALS OR
 * THE USE OR OTHER DEALINGS IN THE MATERIALS.
 */
#import <Onyx2D/O2Context_builtin.h>
#include <time.h>
#import <Onyx2D/O2MutablePath.h>
#import <Onyx2D/O2Image.h>
#import <Onyx2D/O2Color.h>
#import <Onyx2D/O2Surface.h>
#import <Onyx2D/O2Exceptions.h>
#import <Onyx2D/O2GraphicsState.h>
#import "VGPath.h"
#import <Onyx2D/O2Paint_color.h>
#import <Onyx2D/O2Font_freetype.h>
#ifdef FREETYPE_PRESENT
#include FT_OUTLINE_H
#endif
#import <Onyx2D/O2Paint_image.h>
#import <Onyx2D/O2Paint_axialGradient.h>
#import <Onyx2D/O2Paint_radialGradient.h>
#import <Onyx2D/O2Paint_pattern.h>
#import "O2ClipState.h"
#import "O2ClipPhase.h"
#import <Onyx2D/O2Shading.h>
#import "O2SubpixelText.h"

#define MAX_SAMPLES     COVERAGE_MULTIPLIER

void O2DContextClipAndFillEdges(O2Context_builtin *self,int fillRuleMask);

#define O2_CLIP_MASKS_KEPT 3

// a clip mask built for a list of clip phases, with the viewport before and after building it
@interface O2ClipMask : NSObject {
@public
   NSArray *_phases;
   O2Context_builtin *_mask;
   int _in[4],_out[4];
}
@end

@implementation O2ClipMask
-(void)dealloc {
   [_phases release];
   [_mask release];
   [super dealloc];
}
@end

// the same phase objects in the same order, a saved state's copy shares them with the state it was copied from
static BOOL O2ClipPhasesSame(NSArray *a,NSArray *b){
   NSUInteger i,count=[a count];

   if(a==nil || b==nil || count!=[b count])
    return NO;
   for(i=0;i<count;i++)
    if([a objectAtIndex:i]!=[b objectAtIndex:i])
     return NO;
   return YES;
}

@implementation O2Context_builtin

#ifdef FREETYPE_PRESENT
// glyph rendering moved here from AppKit's O2Context_builtin_FT so plain bitmap contexts draw text
static void applyCoverageToSpan_lRGBA8888_PRE(O2argb8u *dst,unsigned char *coverageSpan,O2argb8u *src,int length){
   int i;
   
   // source over: the glyph coverage scales the premultiplied colour, the destination keeps what its alpha leaves
   for(i=0;i<length;i++,src++,dst++){
    unsigned coverage=coverageSpan[i]+(coverageSpan[i]>>7);
    O2argb8u r=O2argb8uMultiplyByCoverage(*src,coverage);
    unsigned alpha=r.a+(r.a>>7);

    *dst=O2argb8uAdd(r,O2argb8uMultiplyByCoverage(*dst,inverseCoverage(alpha)));
   }
}


// a glyph can land partly or wholly outside the surface (a window laying out text before it is sized, a label running past an edge),
// so the spans are clipped before they are read and written.
static void drawFreeTypeBitmap(O2Context_builtin *self,O2Surface *surface,FT_Bitmap *bitmap,int x,int y,O2Paint *paint){
   int            width=bitmap->width;
   int            height=bitmap->rows;
   // glyphs are written straight to the surface, so the rasterizer viewport (where CGContextClipToRect ends up)
   // is applied here too, keeping text inside its view's clip.
   int            clipLeft=MAX(0,self->_vpx);
   int            clipTop=MAX(0,self->_vpy);
   int            clipRight=MIN((int)O2ImageGetWidth((O2ImageRef)surface),
                                self->_vpx+self->_vpwidth);
   int            clipBottom=MIN((int)O2ImageGetHeight((O2ImageRef)surface),
                                 self->_vpy+self->_vpheight);
   int            pitch=(bitmap->pitch>0)?bitmap->pitch:width;
   int            row;
   O2argb8u      *dstBuffer;
   O2argb8u      *srcBuffer;
   unsigned char *coverageRow=bitmap->buffer;

   if(width<=0 || height<=0 || coverageRow==NULL)
    return;

   dstBuffer=__builtin_alloca(width*sizeof(O2argb8u));
   srcBuffer=__builtin_alloca(width*sizeof(O2argb8u));

   if(clipRight<=clipLeft || clipBottom<=clipTop)
    return;

   for(row=0;row<height;row++,y++,coverageRow+=pitch){
    if(y<clipTop || y>=clipBottom)
     continue;

    int leading=(x<clipLeft)?clipLeft-x:0;
    int visible=width-leading;

    if(x+width>clipRight)
     visible-=(x+width)-clipRight;

    if(visible<=0)
     continue;

    int            spanX=x+leading;
    int            length=visible;
    unsigned char *coverage=coverageRow+leading;
    O2argb8u      *dst=dstBuffer;

    // a clip mask scales the glyph's coverage
    if(self->_clipContext!=nil){
     unsigned char *scaled=__builtin_alloca(length),*maskSpan=__builtin_alloca(length);
     int            k;

     O2Image_read_a8u(self->_clipContext->_surface,spanX,y,maskSpan,length);
     for(k=0;k<length;k++)
      scaled[k]=(unsigned char)((coverage[k]*maskSpan[k]+127)/255);
     coverage=scaled;
    }
    O2argb8u      *src=srcBuffer;
    O2argb8u      *direct=surface->_read_argb8u(surface,spanX,y,dst,length);

    if(direct!=NULL)
     dst=direct;

    while(YES){
     int chunk=O2PaintReadSpan_argb8u_PRE(paint,spanX,y,src,length);

     if(chunk<0)
      chunk=-chunk;
     else {
      applyCoverageToSpan_lRGBA8888_PRE(dst,coverage,src,chunk);

      if(direct==NULL)
       O2SurfaceWriteSpan_argb8u_PRE(surface,spanX,y,dst,chunk);
     }
     coverage+=chunk;

     length-=chunk;
     spanX+=chunk;
     src+=chunk;
     dst+=chunk;

     if(length<=0)
      break;
    }
   }
}

// whether every pixel under a glyph box is opaque, subpixel colour only works over a known backdrop
static BOOL glyphBoxOpaque(O2Surface *surface,int x,int y,int width,int height,int clipLeft,int clipTop,int clipRight,int clipBottom){
   O2ImageAlphaInfo info=O2ImageGetAlphaInfo((O2ImageRef)surface);
   int x0=MAX(x,clipLeft),x1=MIN(x+width,clipRight),y0=MAX(y,clipTop),y1=MIN(y+height,clipBottom),row,k;

   if(info==kO2ImageAlphaNone || info==kO2ImageAlphaNoneSkipFirst || info==kO2ImageAlphaNoneSkipLast)
    return YES;
   if(x1<=x0)
    return YES;
   O2argb8u *span=__builtin_alloca((x1-x0)*sizeof(O2argb8u));
   for(row=y0;row<y1;row++){
    O2argb8u *pixels=surface->_read_argb8u(surface,x0,row,span,x1-x0);

    if(pixels==NULL)
     pixels=span;
    for(k=0;k<x1-x0;k++)
     if(pixels[k].a!=255)
      return NO;
   }
   return YES;
}

// a glyph of three physical subpixel coverages a pixel, blended per channel; NO when the backdrop is not opaque and grey-scale should draw it
static BOOL drawSubpixelBitmap(O2Context_builtin *self,O2Surface *surface,const unsigned char *buffer,int width,int height,int pitch,int x,int y,O2argb8u colour,int layout){
   int clipLeft=MAX(0,self->_vpx);
   int clipTop=MAX(0,self->_vpy);
   int clipRight=MIN((int)O2ImageGetWidth((O2ImageRef)surface),self->_vpx+self->_vpwidth);
   int clipBottom=MIN((int)O2ImageGetHeight((O2ImageRef)surface),self->_vpy+self->_vpheight);
   O2argb8u probe;
   uint8_t *base=(uint8_t *)&probe;
   int rOff,gOff,bOff,row;

   if(width<=0 || height<=0 || buffer==NULL || clipRight<=clipLeft || clipBottom<=clipTop)
    return YES;
   if(!glyphBoxOpaque(surface,x,y,width,height,clipLeft,clipTop,clipRight,clipBottom))
    return NO;

   rOff=(int)((uint8_t *)&probe.r-base);
   gOff=(int)((uint8_t *)&probe.g-base);
   bOff=(int)((uint8_t *)&probe.b-base);

   O2argb8u *spanBuffer=__builtin_alloca(width*sizeof(O2argb8u));
   unsigned char *maskSpan=__builtin_alloca(width);

   for(row=0;row<height;row++,y++,buffer+=pitch){
    if(y<clipTop || y>=clipBottom)
     continue;

    int leading=(x<clipLeft)?clipLeft-x:0;
    int length=width-leading;

    if(x+width>clipRight)
     length-=(x+width)-clipRight;
    if(length<=0)
     continue;

    int spanX=x+leading;
    const unsigned char *mask=NULL;

    if(self->_clipContext!=nil){
     O2Image_read_a8u(self->_clipContext->_surface,spanX,y,maskSpan,length);
     mask=maskSpan;
    }
    O2argb8u *dst=surface->_read_argb8u(surface,spanX,y,spanBuffer,length);
    BOOL direct=dst!=NULL;

    if(!direct)
     dst=spanBuffer;
    O2SubpixelBlendSpan((uint8_t *)dst,rOff,gOff,bOff,buffer+leading*3,mask,length,layout,colour.r,colour.g,colour.b,colour.a);
    if(!direct)
     O2SurfaceWriteSpan_argb8u_PRE(surface,spanX,y,dst,length);
   }
   return YES;
}
#endif


+(BOOL)canInitBitmap {
   return YES;
}

+(BOOL)canInitBackingWithContext:(O2Context *)context deviceDictionary:(NSDictionary *)deviceDictionary {
   NSString *name=[deviceDictionary objectForKey:@"CGContext"];

   if(name==nil)
    return YES;
    
   return [name isEqual:@"Onyx"];
}

-(void)reallocateForSurface {
   size_t width=O2ImageGetWidth(_surface);
   
   if(self->_winding!=NULL)
    free(self->_winding);
    // +1 is so we can modify the the next winding value without a bounds check
    self->_winding=calloc((width*MAX_SAMPLES)+1,sizeof(int));
   if(self->_increase!=NULL)
    free(self->_increase);
    self->_increase=malloc(width*sizeof(int));
    int i;
    for(i=0;i<width;i++)
     self->_increase[i]=INT_MAX;
}


-initWithSurface:(O2Surface *)surface flipped:(BOOL)flipped {
   [super initWithSurface:surface flipped:flipped];
        
   _clipContext=nil;
   
   O2PaintRef paint=[[O2Paint_color alloc] initWithGray:0 alpha:1 surfaceToPaintTransform:O2AffineTransformIdentity];

   O2ContextSetupPaintAndBlendMode(self,paint,kO2BlendModeNormal);

   O2PaintRelease(paint);
   
   _vpwidth=self->_vpheight=0;
   
   _edgeCount=0;
   _edgeCapacity=256;
   _edges=NSZoneMalloc(NULL,self->_edgeCapacity*sizeof(Edge *));
   _sortCache=NSZoneMalloc(NULL,(self->_edgeCapacity/2 + 1)*sizeof(Edge *));
   
   sampleSizeShift=0;
   numSamples=0;
   samplesWeight=0;
   samplesX=NSZoneMalloc(NULL,MAX_SAMPLES*sizeof(O2Float));

   O2RasterizerSetViewport(self,0,0,O2ImageGetWidth(_surface),O2ImageGetHeight(_surface));
   [self reallocateForSurface];
   return self;
}

-initWithSize:(O2Size)size context:(O2Context *)context {
   O2Surface *surface=[context createSurfaceWithWidth:size.width height:size.height];
   
   if(surface==nil){
    [self dealloc];
    return nil;
   }
   
   [self initWithSurface:surface flipped:NO];
   
   [surface release];
   
   return self;
}

-(void)dealloc {
   [_clipContext release];
   [_clipMasks release];
   [_paint release];
   
   if(_edges!=NULL)
    NSZoneFree(NULL,_edges);
   {
    int i;

    for(i=0;i<_edgeChunkCount;i++)
     free(_edgeChunks[i]);
    free(_edgeChunks);
    flushSamples(self);
    while(_coverageFree!=NULL){
     void *next=*(void **)_coverageFree;

     free(_coverageFree);
     _coverageFree=next;
    }
   }
   if(_sortCache!=NULL)
    NSZoneFree(NULL,_sortCache);

   if(_winding!=NULL) 
    free(_winding);
   if(_increase!=NULL)
    free(_increase);
   if(samplesX!=NULL)
    NSZoneFree(NULL,samplesX);
   
   [super dealloc];
}

-(O2Surface *)surface {
   return _surface;
}

-(void)setWidth:(size_t)width height:(size_t)height reallocateOnlyIfRequired:(BOOL)roir {
   [_surface setWidth:width height:height reallocateOnlyIfRequired:roir];
   [self reallocateForSurface];
   O2RasterizerSetViewport(self,0,0,O2ImageGetWidth(_surface),O2ImageGetHeight(_surface));
   O2AffineTransform flip={1,0,0,-1,0,O2ImageGetHeight(_surface)};
   O2GStateSetDeviceSpaceCTM(O2ContextCurrentGState(self),flip);
}

-(O2Surface *)createSurfaceWithWidth:(size_t)width height:(size_t)height {
  return [[[self surfaceClass] alloc] initWithBytes:NULL width:width height:height bitsPerComponent:O2ImageGetBitsPerComponent(_surface) bytesPerRow:0 colorSpace:O2ImageGetColorSpace(_surface) bitmapInfo:O2ImageGetBitmapInfo(_surface)];
}

-(O2Size)size {
   return O2SizeMake(O2ImageGetWidth(_surface),O2ImageGetHeight(_surface));
}

-(void)beginTransparencyLayerWithInfo:(NSDictionary *)unused {
   O2LayerRef layer=O2LayerCreateWithContext(self,[self size],unused);
   
   [self->_layerStack addObject:layer];
   O2LayerRelease(layer);
   O2ContextSaveGState(self);
	
	/**
	 * From Cocoa doc :
	 * graphics state parameters remain unchanged except for alpha (which is set to 1), shadow (which is turned off), blend mode (which is set to normal), 
	 * and other parameters that affect the final composite.
	 */
	O2GStateSetBlendMode(O2ContextCurrentGState(self), kO2BlendModeNormal);
	[O2ContextCurrentGState(self) setShadowOffset:O2SizeZero blur:0. color:nil];
	O2GStateSetAlpha(O2ContextCurrentGState(self), 1.);
}

-(void)endTransparencyLayer {
   O2LayerRef layer=O2LayerRetain([self->_layerStack lastObject]);
   
   O2ContextRestoreGState(self);
   [self->_layerStack removeLastObject];

   O2Size size=[self size];

   if (O2ContextCurrentGState(self)->_shadowKernel) {
    O2Surface *shadow=[self createSurfaceWithWidth:O2ImageGetWidth(_surface) height:O2ImageGetHeight(_surface)];
   
    O2SurfaceGaussianBlur(shadow,O2LayerGetSurface(layer),O2ContextCurrentGState(self)->_shadowKernel,O2ContextCurrentGState(self)->_shadowColor);
    O2ContextDrawImage(self,O2RectMake(O2ContextCurrentGState(self)->_shadowOffset.width,O2ContextCurrentGState(self)->_shadowOffset.height,size.width,size.height),shadow);
   }
   
   O2ContextDrawLayerInRect(self,O2RectMake(0,0,size.width,size.height),layer);
   O2LayerRelease(layer);
}

void O2ContextDeviceClipReset_builtin(O2Context_builtin *self){
   O2RasterizerSetViewport(self,0,0,O2ImageGetWidth(self->_surface),O2ImageGetHeight(self->_surface));
}

ONYX2D_STATIC void O2ContextClipViewportToPath(O2Context_builtin *self,O2Path *path) {
   O2Rect viewport=O2RectMake(self->_vpx,self->_vpy,self->_vpwidth,self->_vpheight);
   O2Rect rect=O2PathGetBoundingBox(path);
    
   rect=O2RectIntegral(rect);
    
   viewport=O2RectIntersection(viewport,rect);

   self->_vpx=viewport.origin.x;
   self->_vpy=viewport.origin.y;
   self->_vpwidth=viewport.size.width;
   self->_vpheight=viewport.size.height;
}

void O2ContextDeviceClipToNonZeroPath_builtin(O2Context_builtin *self,O2Path *path){
   O2ContextClipViewportToPath(self,path);
}

void O2ContextDeviceClipToEvenOddPath_builtin(O2Context_builtin *self,O2Path *path){
   O2ContextClipViewportToPath(self,path);
}

// a device space clip path filled into an alpha layer the size of the context, only the box x0,y0 to x1,y1 is
// filled and read, the rest stays clear: nothing outside the viewport is drawn
static uint8_t *O2ClipPathCoverage(O2Context_builtin *self,O2Path *path,BOOL evenOdd,int width,int height,int x0,int y0,int x1,int y1){
   uint8_t   *layer=calloc((size_t)width*height,1);
   O2Surface *surface;
   O2Context *context;

   if(layer==NULL)
    return NULL;
   if(x1<=x0 || y1<=y0)
    return layer;
   // a new surface starts clear
   surface=[self createSurfaceWithWidth:width height:height];
   // flipped is the identity, the path is in surface rows already, and the CPU rasteriser fills it even for a GPU window
   context=[[O2Context_builtin alloc] initWithSurface:surface flipped:YES];
   O2ContextClipToRect(context,O2RectMake(x0,y0,x1-x0,y1-y0));
   O2ContextSetShouldAntialias(context,O2ContextCurrentGState(self)->_shouldAntialias);
   O2ContextSetGrayFillColor(context,1,1);
   O2ContextAddPath(context,path);
   if(evenOdd)
    O2ContextEOFillPath(context);
   else
    O2ContextFillPath(context);
   for(int y=y0;y<y1;y++)
    O2Image_read_a8u(surface,x0,y,layer+(size_t)y*width+x0,x1-x0);
   O2ContextRelease(context);
   [surface release];
   return layer;
}

// multiplies layer into coverage, or copies it for the first, inside the box only
static void O2ClipCoverageCombine(uint8_t *coverage,const uint8_t *layer,BOOL first,int width,int x0,int y0,int x1,int y1){
   for(int y=y0;y<y1;y++){
    size_t row=(size_t)y*width;

    if(first)
     memcpy(coverage+row+x0,layer+row+x0,x1-x0);
    else
     for(int x=x0;x<x1;x++)
      coverage[row+x]=(uint8_t)((coverage[row+x]*layer[row+x]+127)/255);
   }
}

// the coverage of the mask clips in device pixels, multiplied together: one alpha surface the size of the context, read by the rasteriser and the glyph blend
// when more than one shaped path clips, those paths go into it too, the viewport alone only holds their boxes
-(void)buildClipMaskFromPhases:(NSArray *)phases withPaths:(BOOL)withPaths {
   int width=(int)O2ImageGetWidth(_surface),height=(int)O2ImageGetHeight(_surface);
   uint8_t *coverage=calloc((size_t)width*height,1);
   BOOL first=YES;
   int x0=MAX(0,_vpx),y0=MAX(0,_vpy),x1=MIN(width,_vpx+_vpwidth),y1=MIN(height,_vpy+_vpheight);
   // the viewport already holds every clip's box, coverage outside it is never read: the work stays inside it
   int bx0=x0,by0=y0,bx1=MAX(x0,x1),by1=MAX(y0,y1);

   if(coverage==NULL)
    return;
   for(O2ClipPhase *phase in phases){
    if(O2ClipPhasePhaseType(phase)!=O2ClipPhaseMask){
     O2Rect box;

     // rectangles are in the viewport already
     if(!withPaths || O2PathIsRect(O2ClipPhaseObject(phase),&box))
      continue;
     uint8_t *layer=O2ClipPathCoverage(self,O2ClipPhaseObject(phase),O2ClipPhasePhaseType(phase)==O2ClipPhaseEOPath,width,height,bx0,by0,bx1,by1);

     if(layer==NULL)
      continue;
     O2ClipCoverageCombine(coverage,layer,first,width,bx0,by0,bx1,by1);
     first=NO;
     free(layer);
     continue;
    }
    O2Image *image=O2ClipPhaseObject(phase);
    O2Rect rect=O2ClipPhaseMaskRect(phase);
    O2Float w=(O2Float)O2ImageGetWidth(image),h=(O2Float)O2ImageGetHeight(image);

    if(w<=0 || h<=0 || rect.size.width==0 || rect.size.height==0){
     x1=x0;
     break;
    }
    // the image pixel to surface pixel map the CPU draws images with
    O2AffineTransform t=O2AffineTransformMakeTranslation(rect.origin.x,rect.origin.y);

    t=O2AffineTransformScale(t,rect.size.width/w,rect.size.height/h);
    t=O2AffineTransformConcat(t,O2ClipPhaseMaskTransform(phase));
    O2AffineTransform i2u=O2AffineTransformMakeTranslation(0,h);

    i2u=O2AffineTransformScale(i2u,1,-1);
    t=O2AffineTransformConcat(i2u,t);
    O2AffineTransform inverse=O2AffineTransformInvert(t);
    O2Point c0=O2PointApplyAffineTransform(O2PointMake(0,0),t),c1=O2PointApplyAffineTransform(O2PointMake(w,0),t),c2=O2PointApplyAffineTransform(O2PointMake(0,h),t),c3=O2PointApplyAffineTransform(O2PointMake(w,h),t);
    int bx0=(int)floor(MIN(MIN(c0.x,c1.x),MIN(c2.x,c3.x))),bx1=(int)ceil(MAX(MAX(c0.x,c1.x),MAX(c2.x,c3.x)));
    int by0=(int)floor(MIN(MIN(c0.y,c1.y),MIN(c2.y,c3.y))),by1=(int)ceil(MAX(MAX(c0.y,c1.y),MAX(c2.y,c3.y)));
    int nx0=MAX(x0,bx0),ny0=MAX(y0,by0),nx1=MIN(x1,bx1),ny1=MIN(y1,by1);
    uint8_t *layer=calloc((size_t)width*height,1);

    if(layer==NULL)
     continue;
    for(int y=ny0;y<ny1;y++)
     for(int x=nx0;x<nx1;x++){
      O2Point p=O2PointApplyAffineTransform(O2PointMake(x+0.5,y+0.5),inverse);
      int ix=(int)floor(p.x),iy=(int)floor(p.y);
      uint8_t a=0;

      if(ix>=0 && iy>=0 && ix<(int)w && iy<(int)h){
       O2Image_read_a8u(image,ix,iy,&a,1);
       // an image mask paints where its samples are 0
       if(O2ImageIsMask(image))
        a=255-a;
      }
      layer[(size_t)y*width+x]=a;
     }
    O2ClipCoverageCombine(coverage,layer,first,width,bx0,by0,bx1,by1);
    first=NO;
    free(layer);
    // nothing outside the mask's box can show
    x0=MAX(x0,nx0);
    y0=MAX(y0,ny0);
    x1=MIN(x1,nx1);
    y1=MIN(y1,ny1);
   }
   if(x1<=x0 || y1<=y0){
    _vpx=x0;
    _vpy=y0;
    _vpwidth=0;
    _vpheight=0;
   }
   else {
    _vpx=x0;
    _vpy=y0;
    _vpwidth=x1-x0;
    _vpheight=y1-y0;
   }
   O2Surface *surface=[self createSurfaceWithWidth:width height:height];
   O2argb8u *row=malloc((size_t)width*sizeof(O2argb8u));

   // the new surface is clear, only the box has coverage to write
   for(int y=by0;y<by1;y++){
    for(int x=bx0;x<bx1;x++){
     O2argb8u pixel;

     memset(&pixel,0,sizeof(pixel));
     pixel.a=coverage[(size_t)y*width+x];
     row[x-bx0]=pixel;
    }
    O2SurfaceWriteSpan_argb8u_PRE(surface,bx0,y,row,bx1-bx0);
   }
   free(row);
   free(coverage);
   [_clipContext release];
   _clipContext=[[O2Context_builtin alloc] initWithSurface:surface flipped:NO];
   [surface release];
}

-(void)clipToState:(O2ClipState *)clipState {
   O2GState *gState=O2ContextCurrentGState(self);
   NSArray *phases=[O2GStateClipState(gState) clipPhases];
   int      i,count=[phases count];
   BOOL     masked=NO;
   int      paths=0;
   O2Rect   rect;
   
   O2ContextDeviceClipReset_builtin(self);
   
   for(i=0;i<count;i++){
    O2ClipPhase *phase=[phases objectAtIndex:i];
    O2Path       *path;
    
    switch(O2ClipPhasePhaseType(phase)){
    
     case O2ClipPhaseNonZeroPath:;
      path=O2ClipPhaseObject(phase);
   O2ContextDeviceClipToNonZeroPath_builtin(self,path);
      if(!O2PathIsRect(path,&rect))
       paths++;
      break;

     case O2ClipPhaseEOPath:;
      path=O2ClipPhaseObject(phase);
   O2ContextDeviceClipToEvenOddPath_builtin(self,path);
      if(!O2PathIsRect(path,&rect))
       paths++;
      break;
      
     case O2ClipPhaseMask:
      masked=YES;
      break;
    }
   }
   if(masked || paths>1){
    int in[4]={_vpx,_vpy,_vpwidth,_vpheight};
    size_t width=O2ImageGetWidth(_surface),height=O2ImageGetHeight(_surface);
    NSUInteger at;

    // a restore, or a clip back to phases seen a moment ago, takes the mask built for them: rebuilding it on each
    // save and restore around a shaped clip was most of the time such a view spent drawing
    for(at=0;at<[_clipMasks count];at++){
     O2ClipMask *kept=[_clipMasks objectAtIndex:at];

     if(O2ClipPhasesSame(kept->_phases,phases) && memcmp(in,kept->_in,sizeof(in))==0 &&
        O2ImageGetWidth(kept->_mask->_surface)==width && O2ImageGetHeight(kept->_mask->_surface)==height){
      [kept retain];
      [_clipMasks removeObjectAtIndex:at];
      [_clipMasks insertObject:kept atIndex:0];
      [kept release];
      [kept->_mask retain];
      [_clipContext release];
      _clipContext=kept->_mask;
      _vpx=kept->_out[0];
      _vpy=kept->_out[1];
      _vpwidth=kept->_out[2];
      _vpheight=kept->_out[3];
      return;
     }
    }
    [self buildClipMaskFromPhases:phases withPaths:paths>1];
    if(_clipContext!=nil){
     O2ClipMask *kept=[[O2ClipMask alloc] init];

     kept->_phases=[[NSArray alloc] initWithArray:phases];
     kept->_mask=[_clipContext retain];
     memcpy(kept->_in,in,sizeof(in));
     kept->_out[0]=_vpx;
     kept->_out[1]=_vpy;
     kept->_out[2]=_vpwidth;
     kept->_out[3]=_vpheight;
     if(_clipMasks==nil)
      _clipMasks=[[NSMutableArray alloc] init];
     [_clipMasks insertObject:kept atIndex:0];
     [kept release];
     // each is a surface the size of the context
     while([_clipMasks count]>O2_CLIP_MASKS_KEPT)
      [_clipMasks removeLastObject];
    }
   }
   else if(_clipContext!=nil){
    [_clipContext release];
    _clipContext=nil;
   }
}

// alpha is the global alpha, multiplied into the colour
ONYX2D_STATIC O2Paint *paintFromColor(O2Context_builtin *self,O2ColorRef color,O2AffineTransform surfaceToPaintMatrix,O2Float alpha){
   O2Paint      *result=nil;
   O2PatternRef pattern=O2ColorGetPattern(color);
   
   if(pattern!=NULL){
    O2GState        *gState=O2ContextCurrentGState(self);
    O2Size           size=[pattern bounds].size;
    O2Surface       *surface=(size.width>=1 && size.height>=1) ? [self createSurfaceWithWidth:size.width height:size.height] : nil;

    // a cell with no pixels paints nothing
    if(surface==nil)
     return [[O2Paint_color alloc] initWithGray:0 alpha:0 surfaceToPaintTransform:surfaceToPaintMatrix];

    O2BitmapContext *context=[[[self class] alloc] initWithSurface:surface flipped:NO];

    O2ContextClearRect(context,O2RectMake(0,0,size.width,size.height));
// do save/restore? probably pointless
    [pattern drawInContext:context];
    
    result=[[O2Paint_pattern alloc] initWithImage:surface surfaceToPaintTransform:surfaceToPaintMatrix phase:O2GStatePatternPhase(gState)];
    
    O2ContextRelease(context);
    [surface release];
   }
   else {
    size_t    count=O2ColorGetNumberOfComponents(color);
    const CGFloat *components=O2ColorGetComponents(color);

    if(count==2)
     result=[[O2Paint_color alloc] initWithGray:components[0]  alpha:components[1]*alpha surfaceToPaintTransform:surfaceToPaintMatrix];
    else if(count==4)
     result=[[O2Paint_color alloc] initWithRed:components[0] green:components[1] blue:components[2] alpha:components[3]*alpha surfaceToPaintTransform:surfaceToPaintMatrix];
    else
     result=[[O2Paint_color alloc] initWithGray:0 alpha:alpha surfaceToPaintTransform:surfaceToPaintMatrix];
   }
    
   return result;
   }

// ---- shadows: what is drawn under a shape, the shape's coverage blurred, tinted and moved by the offset

// no blur: the coverage tinted with the shadow colour
static void O2SurfaceGaussianBlurNone(O2Surface *self,O2Surface *src,O2ColorRef color) {
   size_t w=O2ImageGetWidth(src),h=O2ImageGetHeight(src),x,y;
   const CGFloat *c=O2ColorGetComponents(color);
   size_t n=O2ColorGetNumberOfComponents(color);
   O2Float r=n>=4?c[0]:c[0],g=n>=4?c[1]:c[0],b=n>=4?c[2]:c[0],a=n>=4?c[3]:c[1];
   O2argb8u *row=malloc(w*sizeof(O2argb8u)),*in=malloc(w*sizeof(O2argb8u));

   for(y=0;y<h;y++){
    O2argb8u *direct=src->_read_argb8u(src,0,(int)y,in,(int)w);

    if(direct!=NULL)
     memcpy(in,direct,w*sizeof(O2argb8u));
    for(x=0;x<w;x++){
     O2Float cov=in[x].a/255.0f*a;
     O2argb8u p;

     p.a=(uint8_t)lround(cov*255);
     p.r=(uint8_t)lround(r*cov*255);
     p.g=(uint8_t)lround(g*cov*255);
     p.b=(uint8_t)lround(b*cov*255);
     row[x]=p;
    }
    O2SurfaceWriteSpan_argb8u_PRE(self,0,(int)y,row,(int)w);
   }
   free(row);
   free(in);
}

-(BOOL)shadowActive {
   O2GState *gState=O2ContextCurrentGState(self);

   return _shadowDepth==0 && gState->_shadowKernel!=NULL && gState->_shadowColor!=nil;
}

// the device box of the path to be drawn, grown for a stroke
-(O2Rect)deviceBoundsOfPathStroked:(BOOL)stroked {
   O2GState *gState=O2ContextCurrentGState(self);
   O2Rect box=O2PathGetBoundingBox(_path);
   O2AffineTransform toDevice=O2AffineTransformConcat(O2AffineTransformInvert(gState->_userSpaceTransform),gState->_deviceSpaceTransform);
   O2Point c[4]={O2PointMake(box.origin.x,box.origin.y),O2PointMake(box.origin.x+box.size.width,box.origin.y),O2PointMake(box.origin.x,box.origin.y+box.size.height),O2PointMake(box.origin.x+box.size.width,box.origin.y+box.size.height)};
   O2Float minX=1e30,minY=1e30,maxX=-1e30,maxY=-1e30,grow=0;
   int i;

   for(i=0;i<4;i++){
    O2Point p=O2PointApplyAffineTransform(c[i],toDevice);

    minX=MIN(minX,p.x);
    minY=MIN(minY,p.y);
    maxX=MAX(maxX,p.x);
    maxY=MAX(maxY,p.y);
   }
   if(stroked){
    O2Float scale=sqrt(fabs(gState->_deviceSpaceTransform.a*gState->_deviceSpaceTransform.d-gState->_deviceSpaceTransform.b*gState->_deviceSpaceTransform.c));

    grow=gState->_lineWidth*scale*RI_MAX(gState->_miterLimit,1.0f)*0.5+2;
   }
   return O2RectMake(minX-grow,minY-grow,maxX-minX+2*grow,maxY-minY+2*grow);
}

// three box blurs standing in for a Gaussian of deviation sigma (the widths that match its variance), integer sliding sums, zero outside
static void boxWidths(O2Float sigma,int *widths){
   O2Float ideal=sqrt(12.0*sigma*sigma/3+1);
   int lower=(int)floor(ideal),upper;
   O2Float m;
   int i;

   if(lower%2==0)
    lower--;
   if(lower<1)
    lower=1;
   upper=lower+2;
   m=round((12.0*sigma*sigma-3.0*lower*lower-12.0*lower-9.0)/(-4.0*lower-4.0));
   for(i=0;i<3;i++)
    widths[i]=i<m?lower:upper;
}

static void boxBlurRows(uint8_t *data,uint8_t *temp,int w,int h,int radius){
   int size=2*radius+1,y;
   unsigned inverse=(65536+size/2)/size;

   for(y=0;y<h;y++){
    const uint8_t *in=data+(size_t)y*w;
    uint8_t *out=temp+(size_t)y*w;
    unsigned sum=0;
    int x;

    for(x=0;x<=radius && x<w;x++)
     sum+=in[x];
    for(x=0;x<w;x++){
     out[x]=(uint8_t)((sum*inverse+32768)>>16);
     if(x+radius+1<w)
      sum+=in[x+radius+1];
     if(x-radius>=0)
      sum-=in[x-radius];
    }
   }
}

static void boxBlurColumns(uint8_t *data,uint8_t *temp,int w,int h,int radius,unsigned *columns){
   int size=2*radius+1,x,y;
   unsigned inverse=(65536+size/2)/size;

   memset(columns,0,(size_t)w*sizeof(unsigned));
   for(y=0;y<=radius && y<h;y++)
    for(x=0;x<w;x++)
     columns[x]+=data[(size_t)y*w+x];
   for(y=0;y<h;y++){
    uint8_t *out=temp+(size_t)y*w;

    for(x=0;x<w;x++)
     out[x]=(uint8_t)((columns[x]*inverse+32768)>>16);
    if(y+radius+1<h){
     const uint8_t *add=data+(size_t)(y+radius+1)*w;

     for(x=0;x<w;x++)
      columns[x]+=add[x];
    }
    if(y-radius>=0){
     const uint8_t *sub=data+(size_t)(y-radius)*w;

     for(x=0;x<w;x++)
      columns[x]-=sub[x];
    }
   }
}

// the scratch's alpha blurred, w*h bytes
static uint8_t *O2SurfaceShadowAlpha(O2Surface *scratch,O2Float sigma){
   int w=(int)O2ImageGetWidth(scratch),h=(int)O2ImageGetHeight(scratch),x,y,pass;
   uint8_t *a=malloc((size_t)w*h),*t=malloc((size_t)w*h);
   unsigned *columns=malloc((size_t)w*sizeof(unsigned));
   O2argb8u *row=malloc((size_t)w*sizeof(O2argb8u));
   int widths[3];

   for(y=0;y<h;y++){
    O2argb8u *direct=scratch->_read_argb8u(scratch,0,y,row,w);
    O2argb8u *src=direct!=NULL?direct:row;
    uint8_t *out=a+(size_t)y*w;

    for(x=0;x<w;x++)
     out[x]=src[x].a;
   }
   boxWidths(sigma,widths);
   for(pass=0;pass<3;pass++){
    int radius=(widths[pass]-1)/2;

    if(radius<1)
     continue;
    boxBlurRows(a,t,w,h,radius);
    boxBlurColumns(t,a,w,h,radius,columns);
   }
   free(t);
   free(columns);
   free(row);
   return a;
}

// the premultiplied pixel for each blurred coverage
static void O2ShadowTable(O2ColorRef color,O2argb8u *table){
   const CGFloat *c=O2ColorGetComponents(color);
   size_t n=O2ColorGetNumberOfComponents(color);
   O2Float r=c[0],g=n>=4?c[1]:c[0],b=n>=4?c[2]:c[0],alpha=n>=4?c[3]:c[1];
   int i;

   for(i=0;i<256;i++){
    O2Float cov=i/255.0f*alpha;
    O2argb8u p;

    p.a=(uint8_t)lround(cov*255);
    p.r=(uint8_t)lround(r*cov*255);
    p.g=(uint8_t)lround(g*cov*255);
    p.b=(uint8_t)lround(b*cov*255);
    table[i]=p;
   }
}

// runs block drawing into a transparent surface that stands for the device box x,y,w,h: its result is the op's own pixels, premultiplied, the context's state as before
-(O2Surface *)renderScratchX:(int)rx0 y:(int)ry0 width:(int)rw height:(int)rh block:(void (^)(void))block {
   O2GState *gState=O2ContextCurrentGState(self);
   O2Surface *savedSurface=_surface;
   int savedVX=_vpx,savedVY=_vpy,savedVW=_vpwidth,savedVH=_vpheight;
   O2AffineTransform savedDevice=gState->_deviceSpaceTransform;
   O2BlendMode savedBlend=gState->_blendMode;
   O2Context_builtin *savedClip=_clipContext;
   NSMutableArray *savedLayers=_layerStack;
   O2Surface *scratch=[self createSurfaceWithWidth:rw height:rh];

   if([scratch pixelBytes]!=NULL)
    memset([scratch pixelBytes],0,O2ImageGetBytesPerRow((O2ImageRef)scratch)*rh);
   else {
    O2argb8u *row=calloc(rw,sizeof(O2argb8u));
    int y;

    for(y=0;y<rh;y++)
     O2SurfaceWriteSpan_argb8u_PRE(scratch,0,y,row,rw);
    free(row);
   }
   _surface=scratch;
   [self reallocateForSurface];
   O2RasterizerSetViewport(self,0,0,rw,rh);
   gState->_deviceSpaceTransform=O2AffineTransformConcat(savedDevice,O2AffineTransformMakeTranslation(-rx0,-ry0));
   gState->_blendMode=kO2BlendModeNormal;
   NSMutableArray *savedMasks=_clipMasks;

   _clipContext=nil;
   // the kept masks belong to the surface outside, a clip in here builds its own
   _clipMasks=nil;
   _layerStack=[[NSMutableArray alloc] init];
   _shadowDepth++;
   block();
   _shadowDepth--;
   [_layerStack release];
   _layerStack=savedLayers;
   _clipContext=savedClip;
   [_clipMasks release];
   _clipMasks=savedMasks;
   gState->_blendMode=savedBlend;
   gState->_deviceSpaceTransform=savedDevice;
   _surface=savedSurface;
   [self reallocateForSurface];
   O2RasterizerSetViewport(self,savedVX,savedVY,savedVW,savedVH);
   _vpx=savedVX;
   _vpy=savedVY;
   _vpwidth=savedVW;
   _vpheight=savedVH;
   return scratch;
}

// runs block with the shadow of what it draws drawn first: the block draws once into a transparent scratch to find the shape
-(void)drawShadowedBounds:(O2Rect)bounds block:(void (^)(void))block {
   O2GState *gState=O2ContextCurrentGState(self);
   O2AffineTransform baseToDevice=O2AffineTransformConcat(O2AffineTransformInvert(gState->_userSpaceTransform),gState->_deviceSpaceTransform);
   O2AffineTransform linear=baseToDevice;
   O2Float deviceScale=sqrt(fabs(baseToDevice.a*baseToDevice.d-baseToDevice.b*baseToDevice.c));
   O2Float sigma=gState->_shadowBlur*0.5*deviceScale;
   int margin=(int)ceil(sigma*3)+1;
   O2Size offset=gState->_shadowOffset;

   linear.tx=linear.ty=0;
   O2Size deviceOffset=O2SizeApplyAffineTransform(offset,linear);
   int offx=(int)lround(deviceOffset.width),offy=(int)lround(deviceOffset.height);
   O2Surface *target=([_layerStack count]>0)?O2LayerGetSurface([_layerStack lastObject]):_surface;
   int surfaceWidth=(int)O2ImageGetWidth(_surface),surfaceHeight=(int)O2ImageGetHeight(_surface);
   // where the shadow lands, and the box of the shape that can reach it
   int vx0=MAX(0,_vpx),vy0=MAX(0,_vpy),vx1=MIN(surfaceWidth,_vpx+_vpwidth),vy1=MIN(surfaceHeight,_vpy+_vpheight);
   int rx0=MAX((int)floor(bounds.origin.x)-margin,vx0-offx-margin),ry0=MAX((int)floor(bounds.origin.y)-margin,vy0-offy-margin);
   int rx1=MIN((int)ceil(bounds.origin.x+bounds.size.width)+margin,vx1-offx+margin),ry1=MIN((int)ceil(bounds.origin.y+bounds.size.height)+margin,vy1-offy+margin);
   int rw=rx1-rx0,rh=ry1-ry0;

   struct timespec t0,t1,t2,t3,t4;
   BOOL timing=getenv("PD_O2_SHADOW_TIME")!=NULL;

   _shadowDepth++;
   if(timing)
    clock_gettime(CLOCK_MONOTONIC,&t0);
   if(rw>0 && rh>0 && (long)rw*rh<=16*1024*1024 && vx1>vx0 && vy1>vy0){
    O2MutablePath *savedPath=O2PathCreateMutableCopy(_path);
    O2AffineTransform savedText=_textMatrix;
    int y;
    O2Surface *scratch=[self renderScratchX:rx0 y:ry0 width:rw height:rh block:block];

    _textMatrix=savedText;
    [_path release];
    _path=savedPath;
    if(timing)
     clock_gettime(CLOCK_MONOTONIC,&t1);

    // the shadow: the scratch's coverage blurred, then tinted through a table as it is composited
    BOOL slow=sigma>0.3f && getenv("PD_O2_SLOW_BLUR")!=NULL;
    O2Surface *shadow=nil;
    uint8_t *alpha=NULL;
    O2argb8u table[256];

    if(slow){
     O2GaussianKernelRef kernel=O2CreateGaussianKernelWithDeviation(sigma);

     shadow=[self createSurfaceWithWidth:rw height:rh];
     O2SurfaceGaussianBlur(shadow,scratch,kernel,gState->_shadowColor);
     O2GaussianKernelRelease(kernel);
    }
    else if(sigma>0.3f)
     alpha=O2SurfaceShadowAlpha(scratch,sigma);
    else {
     shadow=[self createSurfaceWithWidth:rw height:rh];
     O2SurfaceGaussianBlurNone(shadow,scratch,gState->_shadowColor);
    }
    if(alpha!=NULL)
     O2ShadowTable(gState->_shadowColor,table);
    if(timing)
     clock_gettime(CLOCK_MONOTONIC,&t2);
    // composited under the shape, through the clip
    int x0=MAX(vx0,rx0+offx),y0=MAX(vy0,ry0+offy),x1=MIN(vx1,rx1+offx),y1=MIN(vy1,ry1+offy);
    O2argb8u *src=malloc((size_t)MAX(x1-x0,1)*sizeof(O2argb8u)),*dst=malloc((size_t)MAX(x1-x0,1)*sizeof(O2argb8u));
    uint8_t *mask=(_clipContext!=nil)?malloc(MAX(x1-x0,1)):NULL;

    for(y=y0;y<y1 && x1>x0;y++){
     int length=x1-x0,i;
     O2argb8u *dstDirect;

     if(alpha!=NULL){
      const uint8_t *row=alpha+(size_t)(y-offy-ry0)*rw+(x0-offx-rx0);

      for(i=0;i<length;i++)
       src[i]=table[row[i]];
     }
     else {
      O2argb8u *direct=shadow->_read_argb8u(shadow,x0-offx-rx0,y-offy-ry0,src,length);

      if(direct!=NULL)
       memcpy(src,direct,length*sizeof(O2argb8u));
     }
     if(mask!=NULL){
      O2Image_read_a8u(_clipContext->_surface,x0,y,mask,length);
      for(i=0;i<length;i++){
       O2argb8u s=src[i];

       s.r=(s.r*mask[i]+127)/255;
       s.g=(s.g*mask[i]+127)/255;
       s.b=(s.b*mask[i]+127)/255;
       s.a=(s.a*mask[i]+127)/255;
       src[i]=s;
      }
     }
     dstDirect=target->_read_argb8u(target,x0,y,dst,length);
     if(dstDirect!=NULL)
      memcpy(dst,dstDirect,length*sizeof(O2argb8u));
     O2BlendSpanNormal_8888(src,dst,length);
     O2SurfaceWriteSpan_argb8u_PRE(target,x0,y,src,length);
    }
    free(src);
    free(dst);
    free(mask);
    free(alpha);
    [shadow release];
    [scratch release];
    if(timing){
     clock_gettime(CLOCK_MONOTONIC,&t3);
     fprintf(stderr,"shadow %dx%d: scratch %.2f ms, blur %.2f ms, composite %.2f ms\n",rw,rh,(t1.tv_sec-t0.tv_sec)*1e3+(t1.tv_nsec-t0.tv_nsec)/1e6,(t2.tv_sec-t1.tv_sec)*1e3+(t2.tv_nsec-t1.tv_nsec)/1e6,(t3.tv_sec-t2.tv_sec)*1e3+(t3.tv_nsec-t2.tv_nsec)/1e6);
    }
   }
   block();
   _shadowDepth--;
}

-(void)drawPath:(O2PathDrawingMode)drawingMode {
   O2GState *gState=O2ContextCurrentGState(self);

   if([self shadowActive]){
    O2Rect bounds=[self deviceBoundsOfPathStroked:drawingMode>=kO2PathStroke];

    [self drawShadowedBounds:bounds block:^{ [self drawPath:drawingMode]; }];
    return;
   }
   
   O2RasterizerSetShouldAntialias(self,gState->_shouldAntialias,gState->_antialiasingQuality);

/* Path construction is affected by the CTM, and the stroke pen is affected by the CTM , this means path points and the stroke can be affected by different transforms as the CTM can change during path construction and before stroking. For example, creation of transformed shapes which are drawn using an untransformed pen. The current tesselator expects everything to be in user coordinates and it tesselates from there into device space, but the path points are already in base coordinates. So, path points are brought from base coordinates into the active coordinate space using an inverted transform and then everything is tesselated using the CTM into device space.  */
 
   O2AffineTransform userToSurfaceMatrix=gState->_deviceSpaceTransform;

   O2PathApplyTransform(_path,O2AffineTransformInvert(gState->_userSpaceTransform));
   VGPath *vgPath=[[VGPath alloc] initWithKGPath:_path];

   VGPathSetDeviceScale(vgPath,sqrt(fabs(userToSurfaceMatrix.a*userToSurfaceMatrix.d-userToSurfaceMatrix.b*userToSurfaceMatrix.c)));
   if(drawingMode!=kO2PathStroke){
    O2AffineTransform surfaceToPaintMatrix =userToSurfaceMatrix;//context->m_pathUserToSurface * context->m_fillPaintToUser;
    
    surfaceToPaintMatrix=O2AffineTransformInvert(surfaceToPaintMatrix);

    O2Paint *paint=paintFromColor(self,gState->_fillColor,surfaceToPaintMatrix,gState->_alpha);

    O2ContextSetupPaintAndBlendMode(self,paint,gState->_blendMode);
    O2PaintRelease(paint);
    
     VGPathFill(vgPath,userToSurfaceMatrix,self);
                
     VGFillRuleMask fillRule=(drawingMode==kO2PathFill || drawingMode==kO2PathFillStroke)?VG_NON_ZERO:VG_EVEN_ODD;
                
     O2DContextClipAndFillEdges(self,fillRule);
   }

   if(drawingMode>=kO2PathStroke){
    if(gState->_lineWidth > 0.0f){
     O2AffineTransform surfaceToPaintMatrix=userToSurfaceMatrix;// = context->m_pathUserToSurface * context->m_strokePaintToUser;

     surfaceToPaintMatrix=O2AffineTransformInvert(surfaceToPaintMatrix);

     O2Paint *paint=paintFromColor(self,gState->_strokeColor,surfaceToPaintMatrix,gState->_alpha);
     O2ContextSetupPaintAndBlendMode(self,paint,gState->_blendMode);
     O2PaintRelease(paint);
     
      O2RasterizerClear(self);
                                 
      VGPathStroke(vgPath,userToSurfaceMatrix, self, gState->_dashLengths,gState->_dashLengthsCount, gState->_dashPhase, YES /* context->m_strokeDashPhaseReset ? YES : NO*/,
        gState->_lineWidth, gState->_lineCap,  gState->_lineJoin, RI_MAX(gState->_miterLimit, 1.0f));

      O2DContextClipAndFillEdges(self,VG_NON_ZERO);
    }
   }

   O2ContextSetPaint(self,nil);
   [vgPath release];
   O2RasterizerClear(self);
   O2PathReset(_path);
}

#ifdef FREETYPE_PRESENT
// rendered glyphs by face, size and glyph, text redraws the same few hundred glyphs every frame
typedef struct {
   FT_Face face;
   FT_F26Dot6 size;
   FT_F26Dot6 sizeX;
   FT_UInt glyph;
   int phase;
   // 1: bitmap holds three filtered subpixel coverages a pixel, at three times the width before filtering
   int lcd;
   FT_Bitmap bitmap;
   FT_Int left, top;
   FT_Pos advance;
} O2GlyphCacheEntry;

#define O2_GLYPH_CACHE_SIZE 4096
static O2GlyphCacheEntry *glyphCache;
static unsigned glyphCacheCount;

// glyphs are hinted vertically only, at a quarter pixel phase, so they land where the advances put them
static O2GlyphCacheEntry *cachedGlyph(FT_Face face,FT_F26Dot6 size,FT_F26Dot6 sizeX,FT_UInt glyph,int phase,int lcd){
   unsigned i,hash;

   if(glyphCache==NULL)
    glyphCache=calloc(O2_GLYPH_CACHE_SIZE,sizeof(O2GlyphCacheEntry));
   hash=(unsigned)(((uintptr_t)face>>4)*31+size*17+sizeX*13+glyph*2654435761u+phase*7+lcd*5);
   for(i=0;i<O2_GLYPH_CACHE_SIZE;i++){
    O2GlyphCacheEntry *entry=&glyphCache[(hash+i)%O2_GLYPH_CACHE_SIZE];

    if(entry->face==face && entry->size==size && entry->sizeX==sizeX && entry->glyph==glyph && entry->phase==phase && entry->lcd==lcd)
     return entry;
    if(entry->face!=NULL)
     continue;

    // full enough that probing gets slow, start over
    if(glyphCacheCount>O2_GLYPH_CACHE_SIZE*3/4){
     unsigned j;

     for(j=0;j<O2_GLYPH_CACHE_SIZE;j++)
      free(glyphCache[j].bitmap.buffer);
     memset(glyphCache,0,O2_GLYPH_CACHE_SIZE*sizeof(O2GlyphCacheEntry));
     glyphCacheCount=0;
     return cachedGlyph(face,size,sizeX,glyph,phase,lcd);
    }
    // unhinted as macOS draws, light hinting snapped the x-height up a pixel and squeezed small details like the dot of an i
    if(FT_Load_Glyph(face,glyph,FT_LOAD_NO_HINTING|FT_LOAD_NO_BITMAP)!=0)
     return NULL;
    if(face->glyph->format==FT_GLYPH_FORMAT_OUTLINE){
     // subpixel text rasterizes the outline three times as wide, one coverage per subpixel
     if(lcd){
      FT_Matrix wide={3*0x10000,0,0,0x10000};

      FT_Outline_Transform(&face->glyph->outline,&wide);
     }
     FT_Outline_Translate(&face->glyph->outline,phase*16*(lcd?3:1),0);
    }
    else if(lcd)
     return NULL;
    if(FT_Render_Glyph(face->glyph,FT_RENDER_MODE_NORMAL)!=0)
     return NULL;

    FT_GlyphSlot slot=face->glyph;
    size_t bytes=(size_t)abs(slot->bitmap.pitch)*slot->bitmap.rows;

    entry->face=face;
    entry->size=size;
    entry->sizeX=sizeX;
    entry->glyph=glyph;
    entry->phase=phase;
    entry->lcd=lcd;
    entry->bitmap=slot->bitmap;
    entry->bitmap.buffer=bytes?malloc(bytes):NULL;
    if(bytes)
     memcpy(entry->bitmap.buffer,slot->bitmap.buffer,bytes);
    entry->left=slot->bitmap_left;
    entry->top=slot->bitmap_top;
    entry->advance=slot->advance.x;
    if(lcd){
     int pixelLeft,pixelWidth,row,srcPitch=abs(slot->bitmap.pitch);
     unsigned char *filtered;

     O2SubpixelFilterExtent(slot->bitmap_left,slot->bitmap.width,&pixelLeft,&pixelWidth);
     filtered=(slot->bitmap.rows>0 && slot->bitmap.width>0)?malloc((size_t)pixelWidth*3*slot->bitmap.rows):NULL;
     for(row=0;filtered!=NULL && row<(int)slot->bitmap.rows;row++)
      O2SubpixelFilterRow(entry->bitmap.buffer+row*srcPitch,slot->bitmap_left,slot->bitmap.width,filtered+row*pixelWidth*3,pixelLeft,pixelWidth);
     free(entry->bitmap.buffer);
     entry->bitmap.buffer=filtered;
     entry->bitmap.width=pixelWidth;
     entry->bitmap.pitch=pixelWidth*3;
     entry->left=pixelLeft;
    }
    glyphCacheCount++;
    return entry;
   }
   return NULL;
}
#endif

// one rendered glyph, 8 bit coverage rows, blended in the paint at x,y: the face, size, glyph and phase say which glyph it is
-(void)drawGlyphBuffer:(const unsigned char *)buffer width:(int)width rows:(int)rows pitch:(int)pitch face:(void *)face size:(long)size glyph:(unsigned)glyph phase:(int)phase x:(int)x y:(int)y paint:(O2Paint *)paint {
#ifdef FREETYPE_PRESENT
   FT_Bitmap bitmap;

   memset(&bitmap,0,sizeof(bitmap));
   bitmap.width=width;
   bitmap.rows=rows;
   bitmap.pitch=pitch;
   bitmap.buffer=(unsigned char *)buffer;
   drawFreeTypeBitmap(self,_surface,&bitmap,x,y,paint);
#endif
}

// a context whose pixels the CPU owns can blend subpixel text, a GPU one draws grey-scale
-(BOOL)canDrawSubpixelText {
   return YES;
}

-(void)showGlyphs:(const O2Glyph *)glyphs advances:(const O2Size *)advances count:(unsigned)count {
   // the glyph cache is shared by every context and the face sizes change per call: one thread at a time
   O2FreeTypeGuard();
#ifdef FREETYPE_PRESENT
   O2AffineTransform transform=O2ContextGetUserSpaceToDeviceSpaceTransform(self);
   O2GState         *gState=O2ContextCurrentGState(self);
   O2Paint          *paint;
   O2Point           point=O2PointApplyAffineTransform(NSMakePoint(_textMatrix.tx,_textMatrix.ty),transform);
   O2Font           *font=gState->_font;
   FT_Face           face=NULL;
   FT_Error          ftError;
   unsigned          i;

   if(gState->_fontIsDirty)
    O2GStateClearFontIsDirty(gState);

   // both O2Font_freetype in Onyx2D and AppKit's O2Font_FT answer -face
   if([font respondsToSelector:@selector(face)])
    face=[(O2Font_freetype *)font face];
   if(face==NULL)
    return;

   // a glyph is the font size in text space: the text matrix and then the transform to the device scale it, as a text engine that draws at size 1 with a scaled matrix expects
   O2AffineTransform linear=_textMatrix;

   linear.tx=linear.ty=0;
   linear=O2AffineTransformConcat(linear,transform);
   O2Float scaleX=sqrt(linear.a*linear.a+linear.b*linear.b),scaleY=sqrt(linear.c*linear.c+linear.d*linear.d);
   FT_F26Dot6 width64=(FT_F26Dot6)lround(gState->_pointSize*scaleX*64),height64=(FT_F26Dot6)lround(gState->_pointSize*scaleY*64);

   if(width64<=0 || height64<=0 || width64>(4096<<6) || height64>(4096<<6))
    return;

   if([self shadowActive]){
    O2Float wpx=width64/64.0,hpx=height64/64.0;
    O2Rect bounds=O2RectMake(point.x-wpx,point.y-1.5*hpx,(count+1)*wpx*1.6+wpx,2.2*hpx);

    [self drawShadowedBounds:bounds block:^{ [self showGlyphs:glyphs advances:advances count:count]; }];
    return;
   }
   if((ftError=FT_Set_Char_Size(face,width64,height64,72.0,72.0))){
    NSLog(@"FT_Set_Char_Size returned %d",ftError);
    return;
   }

   paint=paintFromColor(self,gState->_fillColor,O2AffineTransformIdentity,gState->_alpha);

   // coloured subpixel text: smoothing asked for and allowed, a plain fill, no rotation, skew or mirror, a 1x surface and a horizontal RGB or BGR display;
   // the backdrop is checked per glyph and grey-scale draws over anything not opaque
   int       layout=O2SubpixelLayoutNone;
   O2argb8u  colour;

   if(gState->_shouldSmoothFonts && gState->_allowsFontSmoothing && gState->_textDrawingMode==kO2TextFill && gState->_blendMode==kO2BlendModeNormal &&
      [paint isKindOfClass:[O2Paint_color class]] && fabs(linear.b)<1e-4 && fabs(linear.c)<1e-4 && linear.a>0 &&
      fabs(fabs(_userToDeviceTransform.a)-1)<1e-3 && fabs(fabs(_userToDeviceTransform.d)-1)<1e-3 && [self canDrawSubpixelText])
    layout=O2SubpixelTextLayout();
   if(layout!=O2SubpixelLayoutNone){
    O2PaintReadSpan_argb8u_PRE(paint,0,0,&colour,1);
    if(colour.a==0)
     layout=O2SubpixelLayoutNone;
   }

   O2Float textAdvance=0;

   for(i=0;i<count;i++){
    if(advances!=NULL)
     point=O2PointApplyAffineTransform(NSMakePoint(_textMatrix.tx+_textMatrix.a*textAdvance,_textMatrix.ty+_textMatrix.b*textAdvance),transform);

    // the pen position in whole pixels; X uses quarter-pixel phase, Y snaps to floor(userY) (ceil in top-down device space) matching CoreGraphics
    O2Float quarters=floor(point.x*4+0.5);
    int     whole=(int)floor(quarters/4),wholeY=(int)ceil(point.y-1e-4);
    int     phase=(int)(quarters-whole*4);
    O2GlyphCacheEntry *glyph=NULL;

    if(layout!=O2SubpixelLayoutNone){
     glyph=cachedGlyph(face,height64,width64,glyphs[i],phase,1);
     if(glyph!=NULL && drawSubpixelBitmap(self,_surface,glyph->bitmap.buffer,glyph->bitmap.width,glyph->bitmap.rows,glyph->bitmap.pitch,whole+glyph->left,wholeY-glyph->top,colour,layout)){
      if(advances!=NULL)
       textAdvance+=advances[i].width;
      else
       point.x+=glyph->advance>>6;
      continue;
     }
    }
    glyph=cachedGlyph(face,height64,width64,glyphs[i],phase,0);

    if(glyph!=NULL && glyph->bitmap.buffer!=NULL)
     [self drawGlyphBuffer:glyph->bitmap.buffer width:glyph->bitmap.width rows:glyph->bitmap.rows pitch:glyph->bitmap.pitch face:face size:((long)height64+((long)width64<<32)) glyph:glyphs[i] phase:phase x:whole+glyph->left y:wholeY-glyph->top paint:paint];

    if(advances!=NULL)
     textAdvance+=advances[i].width;
    else if(glyph!=NULL)
     point.x+=glyph->advance>>6;
   }

   O2PaintRelease(paint);

   // move the text position past the run in text space
   if(advances==NULL){
    int     glyphAdvances[count];
    O2Float total=0;

    O2FontGetGlyphAdvances(font,glyphs,count,glyphAdvances);
    for(i=0;i<count;i++)
     total+=glyphAdvances[i];

    textAdvance=(total/O2FontGetUnitsPerEm(font))*gState->_pointSize;
   }
   _textMatrix.tx+=_textMatrix.a*textAdvance;
   _textMatrix.ty+=_textMatrix.b*textAdvance;
#endif
}

-(void)drawShading:(O2Shading *)shading {
   O2GState    *gState=O2ContextCurrentGState(self);

   if([self shadowActive]){
    [self drawShadowedBounds:O2RectMake(_vpx,_vpy,_vpwidth,_vpheight) block:^{ [self drawShading:shading]; }];
    return;
   }
   O2ClipState *clipState=O2GStateClipState(gState);
   O2Paint         *paint;

   O2RasterizerSetShouldAntialias(self,gState->_shouldAntialias,gState->_antialiasingQuality);

   if([shading isAxial])
    paint=[[O2Paint_axialGradient alloc] initWithShading:shading deviceTransform:gState->_deviceSpaceTransform];
   else
    paint=[[O2Paint_radialGradient alloc] initWithShading:shading deviceTransform:gState->_deviceSpaceTransform];
  
   O2ContextSetupPaintAndBlendMode(self,paint,gState->_blendMode);
   O2PaintRelease(paint);
 
   switch(O2ClipStateGetType(clipState)){
   
    case O2ClipStateTypeOnePath:
    case O2ClipStateTypeOneRectOnePath:;
     VGPath *vgPath=[[VGPath alloc] initWithKGPath:O2ClipStateOnePath(clipState)];
     VGPathFill(vgPath,O2AffineTransformIdentity,self);
     break;
    
    default:
    case O2ClipStateTypeNone:     
    case O2ClipStateTypeOneRect:
    case O2ClipStateTypeOneRectManyPaths:
    case O2ClipStateTypeManyPaths:
    case O2ClipStateTypeManyPathsAndMasks:
   O2DContextAddEdge(self,O2PointMake(0,0), O2PointMake(0,O2ImageGetHeight(_surface)));
   O2DContextAddEdge(self,O2PointMake(O2ImageGetWidth(_surface),0), O2PointMake(O2ImageGetWidth(_surface),O2ImageGetHeight(_surface)));
     break;
   }

   O2DContextClipAndFillEdges(self,VG_NON_ZERO);
   O2ContextSetPaint(self,nil);
   O2RasterizerClear(self);
}

static inline O2AffineTransform createImageToSurfaceTransform(O2ImageRef image,O2Rect rect,O2AffineTransform deviceTransform){
   O2AffineTransform result=O2AffineTransformMakeTranslation(rect.origin.x,rect.origin.y);
   
   result=O2AffineTransformScale(result,rect.size.width/(O2Float)O2ImageGetWidth(image),rect.size.height/(O2Float)O2ImageGetHeight(image));
   result=O2AffineTransformConcat(result,deviceTransform);
   
   O2AffineTransform i2u=O2AffineTransformMakeTranslation(0,O2ImageGetHeight(image));
   i2u=O2AffineTransformScale(i2u,1,-1);

   result=O2AffineTransformConcat(i2u,result);

   return result;
}

-(void)drawImage:(O2Image *)image inRect:(O2Rect)rect {
   O2GState  *gState=O2ContextCurrentGState(self);

   if([self shadowActive]){
    O2AffineTransform t=createImageToSurfaceTransform(image,rect,gState->_deviceSpaceTransform);
    O2Float w=(O2Float)O2ImageGetWidth(image),h=(O2Float)O2ImageGetHeight(image);
    O2Point c[4]={O2PointApplyAffineTransform(O2PointMake(0,0),t),O2PointApplyAffineTransform(O2PointMake(w,0),t),O2PointApplyAffineTransform(O2PointMake(0,h),t),O2PointApplyAffineTransform(O2PointMake(w,h),t)};
    O2Float x0=MIN(MIN(c[0].x,c[1].x),MIN(c[2].x,c[3].x)),x1=MAX(MAX(c[0].x,c[1].x),MAX(c[2].x,c[3].x));
    O2Float y0=MIN(MIN(c[0].y,c[1].y),MIN(c[2].y,c[3].y)),y1=MAX(MAX(c[0].y,c[1].y),MAX(c[2].y,c[3].y));

    [self drawShadowedBounds:O2RectMake(x0-1,y0-1,x1-x0+2,y1-y0+2) block:^{ [self drawImage:image inRect:rect]; }];
    return;
   }
   O2ImageRef softMask=O2ImageGetMask(image);
        
   O2AffineTransform imageToSurface=createImageToSurfaceTransform(image,rect,gState->_deviceSpaceTransform);
   O2AffineTransform maskToSurface;
   
   if(softMask==NULL)
    maskToSurface=O2AffineTransformIdentity;
   else
    maskToSurface=createImageToSurfaceTransform(softMask,rect,gState->_deviceSpaceTransform);

		//transform image corners into the surface space
   O2Point p0=O2PointMake(0, 0);
   O2Point p1=O2PointMake(0, (O2Float)O2ImageGetHeight(image));
   O2Point p2=O2PointMake((O2Float)O2ImageGetWidth(image), (O2Float)O2ImageGetHeight(image));
   O2Point p3=O2PointMake((O2Float)O2ImageGetWidth(image), 0);
   p0 = O2PointApplyAffineTransform(p0,imageToSurface);
   p1 = O2PointApplyAffineTransform(p1,imageToSurface);
   p2 = O2PointApplyAffineTransform(p2,imageToSurface);
   p3 = O2PointApplyAffineTransform(p3,imageToSurface);


   O2RasterizerSetShouldAntialias(self,gState->_shouldAntialias,gState->_antialiasingQuality);

 // FIX, adjustable, do we even need this ??
   O2AffineTransform fillPaintToUser=O2AffineTransformIdentity;

   O2AffineTransform surfaceToPaintMatrix = O2AffineTransformConcat(imageToSurface,fillPaintToUser);
        
   surfaceToPaintMatrix=O2AffineTransformInvert(surfaceToPaintMatrix);

   O2Paint *paint=paintFromColor(self,gState->_fillColor,surfaceToPaintMatrix,1);
   O2InterpolationQuality iq;
   if(gState->_interpolationQuality==kO2InterpolationDefault)
    iq=kO2InterpolationLow;
   else
    iq=gState->_interpolationQuality;

   O2Paint *imagePaint=[[O2Paint_image allocWithZone:NULL] initWithImage:image mask:softMask mode:VG_DRAW_IMAGE_NORMAL paint:paint interpolationQuality:iq surfaceToImage:O2AffineTransformInvert(imageToSurface) surfaceToMask:O2AffineTransformInvert(maskToSurface)];
   // a global alpha below one fades the image as it is read
   [(O2Paint_image *)imagePaint setFade:gState->_alpha];
        
   O2ContextSetupPaintAndBlendMode(self,imagePaint,gState->_blendMode);
   
   O2PaintRelease(paint);
   O2PaintRelease(imagePaint);


   O2DContextAddEdge(self,p0, p1);
   O2DContextAddEdge(self,p1, p2);
   O2DContextAddEdge(self,p2, p3);
   O2DContextAddEdge(self,p3, p0);
   O2DContextClipAndFillEdges(self,VG_EVEN_ODD);

   O2ContextSetPaint(self,nil);

   O2RasterizerClear(self);
}

-(void)drawLayer:(O2LayerRef)layer inRect:(O2Rect)rect {
   O2ImageRef image=O2LayerGetSurface(layer);
   
   [self drawImage:image inRect:rect];
}

void O2RasterizerSetViewport(O2Context_builtin *self,int x,int y,int width,int height) {
	RI_ASSERT(vpwidth >= 0 && vpheight >= 0);
    self->_vpx=x;
    self->_vpy=y;
    self->_vpwidth=width;
    self->_vpheight=height;
}

void O2RasterizerClear(O2Context_builtin *self) {
   self->_edgeCount=0;
   self->_edgePoolUsed=0;
}

#define EDGE_CHUNK 512

static Edge *poolEdge(O2Context_builtin *self){
   int index=self->_edgePoolUsed++;
   int chunk=index/EDGE_CHUNK;

   if(chunk>=self->_edgeChunkCount){
    self->_edgeChunks=realloc(self->_edgeChunks,(size_t)(chunk+1)*sizeof(void *));
    self->_edgeChunks[chunk]=malloc(EDGE_CHUNK*sizeof(Edge));
    self->_edgeChunkCount=chunk+1;
   }
   return (Edge *)self->_edgeChunks[chunk]+index%EDGE_CHUNK;
}

// the arrays hold numSamples values, kept on a list when an edge leaves the active ones
static O2Float *takeSamples(O2Context_builtin *self){
   void *array=self->_sampleFree;

   if(array!=NULL){
    self->_sampleFree=*(void **)array;
    return array;
   }
   return malloc(MAX(self->numSamples*sizeof(O2Float),sizeof(void *)));
}

static void giveSamples(O2Context_builtin *self,O2Float *array){
   *(void **)array=self->_sampleFree;
   self->_sampleFree=array;
}

static void flushSamples(O2Context_builtin *self){
   while(self->_sampleFree!=NULL){
    void *next=*(void **)self->_sampleFree;

    free(self->_sampleFree);
    self->_sampleFree=next;
   }
}

void O2DContextAddEdge(O2Context_builtin *self,const O2Point v0, const O2Point v1) {

	if(v0.y == v1.y)
		return;	//skip horizontal edges (they don't affect rasterization since we scan horizontally)

    if(v0.y<self->_vpy && v1.y<self->_vpy)  // ignore below miny
     return;
    
    int MaxY=self->_vpy+self->_vpheight;
    
    if(v0.y>=MaxY && v1.y>=MaxY) // ignore above maxy
     return;
         
	Edge *edge=poolEdge(self);
    if(self->_edgeCount+1>=self->_edgeCapacity){
     self->_edgeCapacity*=2;
     self->_edges=NSZoneRealloc(NULL,self->_edges,self->_edgeCapacity*sizeof(Edge *));
     self->_sortCache=NSZoneRealloc(NULL,self->_sortCache,(self->_edgeCapacity/2 + 1)*sizeof(Edge *));
    }
    self->_edges[self->_edgeCount]=edge;
    self->_edgeCount++;
    
    if(v0.y < v1.y){	//edge is going upward
        edge->v0 = v0;
        edge->v1 = v1;
        edge->direction = 1;
    }
    else {	//edge is going downward
        edge->v0 = v1;
        edge->v1 = v0;
        edge->direction = -1;
    }

    edge->next=NULL;
}

// Returns a radical inverse of a given integer for Hammersley point set.
ONYX2D_STATIC double radicalInverseBase2(unsigned int i)
{
	if( i == 0 )
		return 0.0;
	double p = 0.0;
	double f = 0.5f;
	double ff = f;
    unsigned int j;
	for(j=0;j<32;j++)
	{
		if( i & (1<<j) )
			p += f;
		f *= ff;
	}
	return p;
}

void O2RasterizerSetShouldAntialias(O2Context_builtin *self,BOOL antialias,int quality) {
   static int cap=-1;

   // PD_O2_AA_SAMPLES caps the anti-aliasing samples, for comparing with other renderers
   if(cap<0)
    cap=getenv("PD_O2_AA_SAMPLES")!=NULL?atoi(getenv("PD_O2_AA_SAMPLES")):MAX_SAMPLES;
   if(quality>cap)
    quality=cap;
   quality=RI_INT_CLAMP(quality,1,MAX_SAMPLES);
   
   self->alias=(!antialias || quality==1)?YES:NO;
   
#if 0
   {
    self->numSamples=1;
			self->samplesX[0] = 0.5;
			self->samplesInitialY = 0.5;
			self->samplesDeltaY = 0;
			self->samplesWeight = MAX_SAMPLES;
   }
   else
#endif   
   
   if(self->numSamples==quality)
    return;
    
   int shift;
   int numberOfSamples=1;

   for(shift=0;numberOfSamples<quality;shift++)
    numberOfSamples<<=1;

// quality is a hint and may not match the number of samples, recheck for optimization
   if(self->numSamples==numberOfSamples)
    return;
    
   flushSamples(self);
   self->sampleSizeShift=shift;
   self->numSamples = numberOfSamples;

   self->samplesInitialY = ((O2Float)(0.5f)) / (O2Float)numberOfSamples;
   self->samplesDeltaY = ((O2Float)(1.0f)) / (O2Float)numberOfSamples;

   int i;
   for(i=0;i<numberOfSamples;i++){
    self->samplesX[i] = (O2Float)radicalInverseBase2(i);
    self->samplesWeight=MAX_SAMPLES/numberOfSamples;
   }
}

ONYX2D_STATIC void O2ApplyCoverageAndMaskToSpan_largb32f_PRE(O2argb32f *dst,int icoverage,O2Float *mask,O2argb32f *src,int length){
   int i;
   
   for(i=0;i<length;i++){
    O2argb32f r=src[i];
    O2argb32f d=dst[i];
    O2Float coverage=zeroToOneFromCoverage(icoverage);
    O2Float cov=mask[i]*coverage;
     
    dst[i]=O2argb32fAdd(O2argb32fMultiplyByFloat(r , cov) , O2argb32fMultiplyByFloat(d , (1.0f - cov)));
   }
}

ONYX2D_STATIC void O2ApplyCoverageToSpan_largb32f_PRE(O2argb32f *dst,int icoverage,O2argb32f *src,int length){
   int i;
   O2Float coverage=zeroToOneFromCoverage(icoverage);
   
   for(i=0;i<length;i++){
    O2argb32f r=src[i];
    O2argb32f d=dst[i];
     
    dst[i]=O2argb32fAdd(O2argb32fMultiplyByFloat(r , coverage) , O2argb32fMultiplyByFloat(d , (1.0f - coverage)));
   }
}
         
   
/* Paint functions can selectively paint or not paint at all, e.g. gradients with extend turned off, they do this by returning a negative chunk for a pixels which aren't generated and positive chunk for pixels that are. We need to make sure we cover the entire span so we loop until the span is complete.
 */
ONYX2D_STATIC_INLINE void O2RasterizeWriteCoverageSpan8888_Normal(O2Surface *surface,O2Surface *mask,O2Paint *paint,int x, int y,int coverage,int length,O2BlendSpan_argb8u blendFunction) {
    O2argb8u *dst=__builtin_alloca(length*sizeof(O2argb8u));
    O2argb8u *direct=surface->_read_argb8u(surface,x,y,dst,length);
   
    if(direct!=NULL)
     dst=direct;
     
    O2argb8u *src=__builtin_alloca(length*sizeof(O2argb8u));
    
    while(YES){
     int chunk=O2PaintReadSpan_argb8u_PRE(paint,x,y,src,length);
           
     if(chunk<0) // skip
      chunk=-chunk;
     else {
      O2argb8u_sover_by_coverage(src,dst,coverage,chunk);
     // FIXME: doesnt handle mask if present

      if(direct==NULL){
   	 //write result to the destination surface
       O2SurfaceWriteSpan_argb8u_PRE(surface,x,y,dst,chunk);
      }
     }
     length-=chunk;
     if(length==0)
      break;
      
     x+=chunk;
     src+=chunk;
     dst+=chunk;
    }
}


ONYX2D_STATIC_INLINE void O2RasterizeWriteCoverageSpan8888_Copy(O2Surface *surface,O2Surface *mask,O2Paint *paint,int x, int y,int coverage,int length,O2BlendSpan_argb8u blendFunction) {
   O2argb8u *dst=__builtin_alloca(length*sizeof(O2argb8u));
   O2argb8u *direct=surface->_read_argb8u(surface,x,y,dst,length);
   
   if(direct!=NULL)
    dst=direct;
     
   O2argb8u *src=__builtin_alloca(length*sizeof(O2argb8u));
    
   while(YES){
    int chunk=O2PaintReadSpan_argb8u_PRE(paint,x,y,src,length);
           
    if(chunk<0) // skip
     chunk=-chunk;
    else {
     O2argb8u_copy_by_coverage(src,dst,coverage,chunk);
     // FIXME: doesnt handle mask if present

     if(direct==NULL){
     //write result to the destination surface
      O2SurfaceWriteSpan_argb8u_PRE(surface,x,y,dst,chunk);
     }
    }
    
    length-=chunk;
    if(length==0)
     break;
      
    x+=chunk;
    src+=chunk;
    dst+=chunk;
   }
}

ONYX2D_STATIC_INLINE void O2RasterizeWriteCoverageSpan8888(O2Surface *surface,O2Surface *mask,O2Paint *paint,int x, int y,int coverage,int length,O2BlendSpan_argb8u blendFunction) {
   O2argb8u *dst=__builtin_alloca(length*sizeof(O2argb8u));
   O2argb8u *direct=surface->_read_argb8u(surface,x,y,dst,length);
   
   if(direct!=NULL)
    dst=direct;
     
   O2argb8u *src=__builtin_alloca(length*sizeof(O2argb8u));
   
   while(YES){
    int chunk=O2PaintReadSpan_argb8u_PRE(paint,x,y,src,length);

    if(chunk<0) // skip
     chunk=-chunk;
    else {
     blendFunction(src,dst,chunk);
    
     //apply masking
     if(mask==NULL)
      O2ApplyCoverageToSpan_largb8u_PRE(dst,coverage,src,chunk);
     else {
      uint8_t maskSpan[chunk];
     
      O2Image_read_a8u(mask,x,y,maskSpan,chunk);
      O2ApplyCoverageAndMaskToSpan_largb8u_PRE(dst,coverage,maskSpan,src,chunk);
     }

     if(direct==NULL){
      //write result to the destination surface
      O2SurfaceWriteSpan_argb8u_PRE(surface,x,y,dst,chunk);
     }
    }
    
    length-=chunk;
    if(length==0)
     break;
      
    x+=chunk;
    src+=chunk;
    dst+=chunk;
   }
}

ONYX2D_STATIC_INLINE void O2RasterizeWriteCoverageSpanffff(O2Surface *surface,O2Surface *mask,O2Paint *paint,int x, int y,int coverage,int length,O2BlendSpan_argb32f blendFunction) {
   O2argb32f *dst=__builtin_alloca(length*sizeof(O2argb32f));
   O2argb32f *direct=O2Image_read_argb32f(surface,x,y,dst,length);

   if(direct!=NULL)
    dst=direct;

   O2argb32f *src=__builtin_alloca(length*sizeof(O2argb32f));

   while(YES){
    int chunk=O2PaintReadSpan_largb32f_PRE(paint,x,y,src,length);
    
    if(chunk<0) // skip
     chunk=-chunk;
    else {
     blendFunction(src,dst,chunk);
    
     //apply masking
 	 if(mask==NULL)
      O2ApplyCoverageToSpan_largb32f_PRE(dst,coverage,src,chunk);
     else {
      O2Float maskSpan[length];
     
      O2ImageReadSpan_Af_MASK(mask,x,y,maskSpan,chunk);
      O2ApplyCoverageAndMaskToSpan_largb32f_PRE(dst,coverage,maskSpan,src,chunk);
     }
    
     if(direct==NULL){
  	 //write result to the destination surface
      O2SurfaceWriteSpan_largb32f_PRE(surface,x,y,dst,chunk);
     }
    }

    length-=chunk;
    if(length==0)
     break;
      
    x+=chunk;
    src+=chunk;
    dst+=chunk;
   }
}

ONYX2D_STATIC_INLINE void sortEdgesByMinY(Edge **edges,int count,Edge **B){
  int h, i, j, k, l, m, n = count;
  Edge  *A;

  for (h = 1; h < n; h += h)
  {
     for (m = n - 1 - h; m >= 0; m -= h + h)
     {
        l = m - h + 1;
        if (l < 0)
           l = 0;

        for (i = 0, j = l; j <= m; i++, j++)
           B[i] = edges[j];

        for (i = 0, k = l; k < j && j <= m + h; k++)
        {
           A = edges[j];
           if (A->v0.y>B[i]->v0.y)
              edges[k] = B[i++];
           else
           {
              edges[k] = A;
              j++;
           }
        }

        while (k < j)
           edges[k++] = B[i++];
     }
  }
}

ONYX2D_STATIC_INLINE void initEdgeForAET(O2Context_builtin *self,Edge *edge,int scany){
   //compute edge min and max x-coordinates for this scanline
   
   O2Point vd = Vector2Subtract(edge->v1,edge->v0);
   O2Float wl = 1.0f /vd.y;
   edge->vdxwl=vd.x*wl;

   if(edge->v0.x<edge->v1.x){
    edge->isVertical=0;
    edge->bminx=edge->v0.x;
    edge->bmaxx=edge->v1.x;
   }
   else {
    edge->isVertical=(edge->v0.x==edge->v1.x)?1:0;
    edge->bminx=edge->v1.x;
    edge->bmaxx=edge->v0.x;
   }
       
   edge->sxPre = edge->v0.x-(edge->v0.y*edge->vdxwl);
   edge->exPre=edge->sxPre;
   edge->sxPre+=(scany-1)*edge->vdxwl;
   edge->exPre+=(scany+1)*edge->vdxwl;

   O2Float autosx = RI_CLAMP(edge->sxPre, edge->bminx, edge->bmaxx);
   O2Float autoex  = RI_CLAMP(edge->exPre, edge->bminx, edge->bmaxx); 
   O2Float minx=RI_MIN(autosx,autoex);
      
   edge->minx = MAX(self->_vpx,minx);
   edge->samples=takeSamples(self);
   
   O2Float *pre=edge->samples;
   int      i,numberOfSamples=self->numSamples;
   O2Float  sampleY=self->samplesInitialY;
   O2Float  deltaY=self->samplesDeltaY;
   O2Float *samplesX=self->samplesX;
       
   O2Float  normalX=edge->v0.y-edge->v1.y;
   O2Float  normalY=edge->v0.x-edge->v1.x;
   O2Float min=0,max=0;
       
   for(i=0;i<numberOfSamples;sampleY+=deltaY,samplesX++,i++){
    O2Float value=sampleY*normalY-*samplesX*normalX;
        
    *pre++ = value;
        
    if(i==0)
     min=max=value;
    else {
     min=MIN(min,value);
     max=MAX(max,value);
    }
   }
   edge->minSample=min;
   edge->maxSample=max;
}

ONYX2D_STATIC_INLINE void incrementEdgeForAET(Edge *edge,int vpx){
   edge->sxPre+= edge->vdxwl;
   edge->exPre+= edge->vdxwl;
   
   O2Float autosx=RI_CLAMP(edge->sxPre, edge->bminx, edge->bmaxx);
   O2Float autoex=RI_CLAMP(edge->exPre, edge->bminx, edge->bmaxx); 
   O2Float minx=RI_MIN(autosx,autoex);
      
   edge->minx = MAX(vpx,minx);
}

ONYX2D_STATIC_INLINE void removeEdgeFromAET(O2Context_builtin *self,Edge *edge){
   giveSamples(self,edge->samples);
}

typedef struct CoverageNode {
   struct CoverageNode *next;
   int scanx;
   int coverage;
   int length;
} CoverageNode;

void O2DContextFillEdgesOnSurface(O2Context_builtin *self,O2Surface *surface,O2Image *mask,O2Paint *paint,int fillRuleMask) {
   int    edgeCount=self->_edgeCount;
   Edge **edges=self->_edges;
      
   CoverageNode *freeCoverage=(CoverageNode *)self->_coverageFree;
   CoverageNode *currentCoverage=NULL;
   
   sortEdgesByMinY(edges,edgeCount,self->_sortCache);

   int ylimit=self->_vpy+self->_vpheight;
   int xlimit=self->_vpx+self->_vpwidth;

   Edge *activeRoot=NULL;
   int nextAvailableEdge=0;

   int scany;

   int *winding=self->_winding;
   int  numberOfSamples=self->numSamples;
   int  shiftNumberOfSamples=self->sampleSizeShift;
   int  totalActiveEdges=0;
   int  totalActiveVerticalEdgesFullCoverage=0;
   
   for(scany=self->_vpy;scany<ylimit;scany++){
    Edge *edge,*previous=NULL;
    int   unchangedActiveEdges=1;
    
    // increment and remove edges out of range
    for(edge=activeRoot;edge!=NULL;edge=edge->next){
     if(edge->v1.y>scany){
      incrementEdgeForAET(edge,self->_vpx);
      previous=edge;
      
      if(edge->isVertical){
       if(edge->v0.y<scany && edge->v1.y>=(scany+1)){
        if(!edge->isFullCoverage){
         edge->isFullCoverage=1;
         unchangedActiveEdges=0;
         totalActiveVerticalEdgesFullCoverage++;
        }
       }
       else {
        if(edge->isFullCoverage){
         edge->isFullCoverage=0;
         unchangedActiveEdges=0;
         totalActiveVerticalEdgesFullCoverage--;
        }
       }
      }
     }
     else {
      unchangedActiveEdges=0;
      
      totalActiveEdges--;
      if(edge->isVertical && edge->isFullCoverage)
       totalActiveVerticalEdgesFullCoverage--;
      
      removeEdgeFromAET(self,edge);
      if(previous==NULL)
       activeRoot=edge->next;
      else
       previous->next=edge->next;
     }
    }

     // load more available edges
    for(;nextAvailableEdge<edgeCount;nextAvailableEdge++){
     edge=edges[nextAvailableEdge];
        
     if(edge->v0.y>=(scany+1))
      break;
     
     unchangedActiveEdges=0;
     edge->next=activeRoot;
     activeRoot=edge;
     initEdgeForAET(self,edge,scany);
     totalActiveEdges++;
     
     if(edge->isVertical){
      if(edge->v0.y<scany && edge->v1.y>=(scany+1)){
       edge->isFullCoverage=1;
       totalActiveVerticalEdgesFullCoverage++;
      }
      else {
       edge->isFullCoverage=0;
      }
     }
    }

    if(unchangedActiveEdges){
     if(activeRoot==NULL && nextAvailableEdge==edgeCount)
      break;
      
     if(totalActiveVerticalEdgesFullCoverage==totalActiveEdges){
      CoverageNode *node;
      
      for(node=currentCoverage;node!=NULL;node=node->next){
#if 0
       if(node->scanx<self->_vpx || node->scanx+node->length>xlimit || scany>=ylimit || scany<self->_vpy){
        NSLog(@"drawing out of viewport, node %d %d %d",node->scanx,scany,node->length);
        NSLog(@"viewport=%d %d %d %d",self->_vpx,self->_vpy,self->_vpwidth,self->_vpheight);
        NSLog(@"xlimit=%d,ylimit=%d",xlimit,ylimit);
        }
#endif
       self->_writeCoverageFunction(surface,mask,paint,node->scanx,scany,node->coverage,node->length,self->_blendFunction);
      }
      continue;
     }
    }
    
    int minx=xlimit,maxx=0;
    int *increase=self->_increase;

    for(edge=activeRoot;edge!=NULL;edge=edge->next){
     if(edge->minx>=xlimit){
      maxx=MAX(maxx,xlimit);
      continue;
     }

     O2Float  deltaY=self->samplesDeltaY;
     O2Float  scanFloatY=scany+self->samplesInitialY;
     O2Float  v0y=edge->v0.y;
     O2Float  v1y=edge->v1.y;

     int      belowY=0;
     int      aboveY;
       
     for(;scanFloatY<v0y && belowY<numberOfSamples;scanFloatY+=deltaY)
      belowY++;

     if(scany+1<v1y)
      aboveY=numberOfSamples;
     else {
      aboveY=belowY;
      for(;scanFloatY<v1y && aboveY<numberOfSamples;scanFloatY+=deltaY)
       aboveY++;
     }
      
      // it is possible for the edge to be inside the scanline a tiny bit and below/above first/last sample, skip it
     if(aboveY-belowY==0)
      continue;

     int direction=edge->direction;
     int scanx=edge->minx;
       
     minx=MIN(minx,scanx);

     O2Float normalX=edge->v0.y-edge->v1.y;
     O2Float normalY=edge->v0.x-edge->v1.x;
     O2Float pcxnormal=(scanx-edge->v0.x)*normalX-(scany-edge->v0.y)*normalY;
        
     int *windptr=winding+(scanx<<shiftNumberOfSamples);
            
     O2Float *pre=edge->samples;
            
     for(;;pcxnormal+=normalX,windptr+=numberOfSamples){
      /*
        Some edges do have pcxnormal>edge->maxSample when the normalX is less than zero
        we should be able to eliminate that condition prior to the loop to avoid an iteration.
        
        For now they just end up in the general loop
       */
       
      if(increase[scanx]==INT_MAX)
       increase[scanx]=0;
                       
      if(pcxnormal<=edge->minSample){
        windptr[belowY]+=direction;
                                   
        if(aboveY!=numberOfSamples)
         windptr[aboveY]-=direction;
        else if(belowY==0){
         increase[scanx]+=direction;
         break;
        }
       }
       else {
        int idx=belowY;

         while(idx<aboveY){
          if(pcxnormal<=pre[idx]){
           windptr[idx]+=direction;
           windptr[idx+1]-=direction;
          }
                         
          idx++;
         }
          
        if(aboveY==numberOfSamples){
         // if we overwrote past the last value, undo it, this is cheaper than not writing it
         if(pcxnormal<=pre[idx-1])
          windptr[idx]+=direction;
        }
       }

      scanx++;
      if(scanx==xlimit)
       break;
     }

     maxx=MAX(maxx,scanx);

    }        
    minx=MAX(self->_vpx,minx);
    maxx=MIN(xlimit,maxx+1);
        
    int *maxAdvance=increase+maxx;

    increase+=minx;
    for(;increase<maxAdvance;increase++)               
     if(*increase!=INT_MAX){
      break;
     }
         
 	int accum=0;

    int *windptr=winding+((increase-self->_increase)<<shiftNumberOfSamples);
    int *windend=windptr+numberOfSamples;
    
    CoverageNode *node;
    for(node=currentCoverage;node!=NULL;){
     CoverageNode *next=node->next;
     node->next=freeCoverage;
     freeCoverage=node;
     node=next;
    }
    currentCoverage=NULL;    

    for(;increase<maxAdvance;){
     int total=accum;
     int coverage=0;

     if(fillRuleMask==1){
      do{       
       total+=*windptr;
       
       coverage+=(total&0x01);

       *windptr++=0;
      }while(windptr<windend);
     }
     else {
      do{
       total+=*windptr;
       
       coverage+=total?1:0;

       *windptr++=0;
      }while(windptr<windend);
     }

     int *advance=increase+1;
     for(;advance<maxAdvance;advance++)
      if(*advance!=INT_MAX){
       break;
      }

	    if(coverage>0){

      if(self->alias)
       coverage=256;
      else
       coverage*=self->samplesWeight;
      
      int scanx=increase-self->_increase;
      
      CoverageNode *node;
      
      if(freeCoverage==NULL)
       node=NSZoneMalloc(NULL,sizeof(CoverageNode));
      else {
       node=freeCoverage;
       freeCoverage=freeCoverage->next;
      }
      node->next=currentCoverage;
      currentCoverage=node;
      node->scanx=scanx;
      node->coverage=coverage;
      node->length=(advance-increase);
     }
     
     windend+=(advance-increase)<<shiftNumberOfSamples;
     windptr=windend-numberOfSamples;

     accum+=*increase;
     *increase=INT_MAX;
     increase=advance;
    }
    
    for(node=currentCoverage;node!=NULL;node=node->next){
#if 0
#warning viewport assert enabled
       if(node->scanx<self->_vpx || node->scanx+node->length>xlimit || scany>=ylimit || scany<self->_vpy){
        NSLog(@"drawing out of viewport, node %d %d %d",node->scanx,scany,node->length);
        NSLog(@"viewport=%d %d %d %d",self->_vpx,self->_vpy,self->_vpwidth,self->_vpheight);
        NSLog(@"xlimit=%d,ylimit=%d",xlimit,ylimit);
        }
#endif
     self->_writeCoverageFunction(surface,mask,paint,node->scanx,scany,node->coverage,node->length,self->_blendFunction);
    }
   }
      
   for(;activeRoot!=NULL;activeRoot=activeRoot->next)
    removeEdgeFromAET(self,activeRoot);

   {
    CoverageNode *node,*next;

    // the nodes stay with the context for the next fill
    for(node=currentCoverage;node!=NULL;node=next){
     next=node->next;
     node->next=freeCoverage;
     freeCoverage=node;
    }
    self->_coverageFree=freeCoverage;
   }
}

void O2DContextClipAndFillEdges(O2Context_builtin *self,int fillRuleMask){
   O2Image *mask=(self->_clipContext!=nil)?self->_clipContext->_surface:nil;
   O2Surface *surface;

   if(self->_edgeSink!=NULL){
    int    i,count=self->_edgeCount;
    float *edges=malloc((size_t)(count>0?count:1)*5*sizeof(float));

    for(i=0;i<count;i++){
     Edge *e=self->_edges[i];

     edges[i*5+0]=e->v0.x;
     edges[i*5+1]=e->v0.y;
     edges[i*5+2]=e->v1.x;
     edges[i*5+3]=e->v1.y;
     edges[i*5+4]=e->direction;
    }
    self->_edgeSink(fillRuleMask,edges,count);
    free(edges);
    return;
   }
   
   if([self->_layerStack count]>0)
    surface=O2LayerGetSurface([self->_layerStack lastObject]);
   else
    surface=self->_surface;
    
   O2DContextFillEdgesOnSurface(self,surface,mask,self->_paint,fillRuleMask);
}

void O2ContextSetupPaintAndBlendMode(O2Context_builtin *self,O2PaintRef paint,O2BlendMode blendMode) {
   RI_ASSERT(blendMode >= kO2BlendModeNormal && blendMode <= kO2BlendModePlusLighter);
   
   self->_blend_argb8u_PRE=NULL;
   self->_writeCoverage_argb8u_PRE=NULL;
   
   O2ContextSetPaint(self,paint);

   if(O2PaintIsOpaque(self->_paint) && (blendMode==kO2BlendModeNormal))
    blendMode=kO2BlendModeCopy;
   
   switch(blendMode){
   
    case kO2BlendModeNormal:
     self->_blend_argb8u_PRE=O2BlendSpanNormal_8888;
     self->_blend_argb32f_PRE=O2BlendSpanNormal_ffff;
     self->_writeCoverage_argb8u_PRE=O2RasterizeWriteCoverageSpan8888_Normal;
     break;
     
	case kO2BlendModeMultiply:
     self->_blend_argb32f_PRE=O2BlendSpanMultiply_ffff;
     break;
     
	case kO2BlendModeScreen:
     self->_blend_argb32f_PRE=O2BlendSpanScreen_ffff;
	 break;

	case kO2BlendModeOverlay:
     self->_blend_argb32f_PRE=O2BlendSpanOverlay_ffff;
     break;
        
	case kO2BlendModeDarken:
     self->_blend_argb32f_PRE=O2BlendSpanDarken_ffff;
     break;

	case kO2BlendModeLighten:
     self->_blend_argb32f_PRE=O2BlendSpanLighten_ffff;
     break;

	case kO2BlendModeColorDodge:
     self->_blend_argb32f_PRE=O2BlendSpanColorDodge_ffff;
     break;
        
	case kO2BlendModeColorBurn:
     self->_blend_argb32f_PRE=O2BlendSpanColorBurn_ffff;
     break;
        
	case kO2BlendModeHardLight:
     self->_blend_argb32f_PRE=O2BlendSpanHardLight_ffff;
     break;
        
	case kO2BlendModeSoftLight:
     self->_blend_argb32f_PRE=O2BlendSpanSoftLight_ffff;
     break;
        
	case kO2BlendModeDifference:
     self->_blend_argb32f_PRE=O2BlendSpanDifference_ffff;
     break;
        
	case kO2BlendModeExclusion:
     self->_blend_argb32f_PRE=O2BlendSpanExclusion_ffff;
     break;
        
	case kO2BlendModeHue:
     self->_blend_argb32f_PRE=O2BlendSpanHue_ffff;
     break; 
        
	case kO2BlendModeSaturation:
     self->_blend_argb32f_PRE=O2BlendSpanSaturation_ffff;
     break;
        
	case kO2BlendModeColor:
     self->_blend_argb32f_PRE=O2BlendSpanColor_ffff;
     break;
        
	case kO2BlendModeLuminosity:
     self->_blend_argb32f_PRE=O2BlendSpanLuminosity_ffff;
     break;
        
	case kO2BlendModeClear:
     self->_blend_argb8u_PRE=O2BlendSpanClear_8888;
     self->_blend_argb32f_PRE=O2BlendSpanClear_ffff;
     break;

	case kO2BlendModeCopy:
     self->_blend_argb8u_PRE=O2BlendSpanCopy_8888;
     self->_blend_argb32f_PRE=O2BlendSpanCopy_ffff;
     self->_writeCoverage_argb8u_PRE=O2RasterizeWriteCoverageSpan8888_Copy;
     break;

	case kO2BlendModeSourceIn:
     self->_blend_argb8u_PRE=O2BlendSpanSourceIn_8888;
     self->_blend_argb32f_PRE=O2BlendSpanSourceIn_ffff;
     break;

	case kO2BlendModeSourceOut:
     self->_blend_argb32f_PRE=O2BlendSpanSourceOut_ffff;
     break;

	case kO2BlendModeSourceAtop:
     self->_blend_argb32f_PRE=O2BlendSpanSourceAtop_ffff;
     break;

	case kO2BlendModeDestinationOver:
     self->_blend_argb32f_PRE=O2BlendSpanDestinationOver_ffff;
     break;

	case kO2BlendModeDestinationIn:
     self->_blend_argb32f_PRE=O2BlendSpanDestinationIn_ffff;
     break;

	case kO2BlendModeDestinationOut:
     self->_blend_argb32f_PRE=O2BlendSpanDestinationOut_ffff;
     break;

	case kO2BlendModeDestinationAtop:
     self->_blend_argb32f_PRE=O2BlendSpanDestinationAtop_ffff;
     break;

	case kO2BlendModeXOR:
     self->_blend_argb8u_PRE=O2BlendSpanXOR_8888;
     self->_blend_argb32f_PRE=O2BlendSpanXOR_ffff;
     break;

	case kO2BlendModePlusDarker:
     self->_blend_argb32f_PRE=O2BlendSpanPlusDarker_ffff;
     break;

	case kO2BlendModePlusLighter:
     self->_blend_argb8u_PRE=O2BlendSpanPlusLighter_8888;
     self->_blend_argb32f_PRE=O2BlendSpanPlusLighter_ffff;
     break;
   }

   // the shortcuts for plain blends do not read the clip mask
   if(self->_clipContext!=nil)
    self->_writeCoverage_argb8u_PRE=NULL;
   if(self->_writeCoverage_argb8u_PRE!=NULL){
    self->_blendFunction=NULL;
    self->_writeCoverageFunction=self->_writeCoverage_argb8u_PRE;
   }
   else {
    if(self->_blend_argb8u_PRE!=NULL){
     self->_blendFunction=self->_blend_argb8u_PRE;
     self->_writeCoverageFunction=O2RasterizeWriteCoverageSpan8888;
    }
    else {
     self->_blendFunction=self->_blend_argb32f_PRE;
     self->_writeCoverageFunction=O2RasterizeWriteCoverageSpanffff;
    }
   }
}

void O2ContextSetPaint(O2Context_builtin *self,O2PaintRef paint) {
   paint=O2PaintRetain(paint);
   O2PaintRelease(self->_paint);
   self->_paint=paint;
}


// the device pixels a copy moves: the source box (x0,y0,x1,y1) and the offset to its destination, NO when nothing moves
-(BOOL)copyBox:(long *)box delta:(long *)delta forRect:(O2Rect)rect toPoint:(O2Point)point {
   O2AffineTransform ctm=O2ContextCurrentGState(self)->_deviceSpaceTransform;

   if(ctm.b!=0 || ctm.c!=0 || ctm.a==0 || ctm.d==0)
    return NO;

   O2Point p0=O2PointApplyAffineTransform(rect.origin,ctm);
   O2Point p1=O2PointApplyAffineTransform(O2PointMake(rect.origin.x+rect.size.width,rect.origin.y+rect.size.height),ctm);
   O2Point q0=O2PointApplyAffineTransform(point,ctm);
   long x0=lround(MIN(p0.x,p1.x)),x1=lround(MAX(p0.x,p1.x));
   long y0=lround(MIN(p0.y,p1.y)),y1=lround(MAX(p0.y,p1.y));
   long dx=lround(q0.x-p0.x),dy=lround(q0.y-p0.y);
   long width=O2ImageGetWidth(_surface),height=O2ImageGetHeight(_surface);

   // clamp the source so both it and its destination lie inside the surface
   x0=MAX(x0,MAX(0,-dx));
   y0=MAX(y0,MAX(0,-dy));
   x1=MIN(x1,MIN(width,width-dx));
   y1=MIN(y1,MIN(height,height-dy));
   if(x1<=x0 || y1<=y0 || (dx==0 && dy==0))
    return NO;
   box[0]=x0;
   box[1]=y0;
   box[2]=x1;
   box[3]=y1;
   delta[0]=dx;
   delta[1]=dy;
   return YES;
}

// moves rendered pixels inside the surface, rect and point in user space: scrolling uses it to keep what is already drawn
-(void)copyBitsInRect:(O2Rect)rect toPoint:(O2Point)point gState:(int)gState {
   long box[4],delta[2];
   size_t bpp=O2ImageGetBitsPerPixel(_surface)/8,stride=O2ImageGetBytesPerRow(_surface);
   uint8_t *bytes=[_surface pixelBytes];

   if(bytes==NULL || ![self copyBox:box delta:delta forRect:rect toPoint:point])
    return;

   long   x0=box[0],y0=box[1],x1=box[2],y1=box[3],dx=delta[0],dy=delta[1];
   size_t rowBytes=(x1-x0)*bpp;
   long   y;

   if(dy>0){
    for(y=y1-1;y>=y0;y--)
     memmove(bytes+(y+dy)*stride+(x0+dx)*bpp,bytes+y*stride+x0*bpp,rowBytes);
   }
   else {
    for(y=y0;y<y1;y++)
     memmove(bytes+(y+dy)*stride+(x0+dx)*bpp,bytes+y*stride+x0*bpp,rowBytes);
   }
}


// whether a fill is whole pixel rects of one plain colour that need no edge coverage: their device boxes, the colour and whether it covers
-(BOOL)integralBoxes:(long (*)[4])box forRects:(const O2Rect *)rects count:(unsigned)count pixel:(O2argb8u *)pixelOut opaque:(BOOL *)opaqueOut {
   static int off=-1;
   O2GState *gState=O2ContextCurrentGState(self);
   O2AffineTransform ctm=gState->_deviceSpaceTransform;
   O2BlendMode mode=gState->_blendMode;
   unsigned i;

   if(off<0)
    off=getenv("PD_NO_RECT_FASTPATH")!=NULL;
   if(off || count==0 || _clipContext!=nil || [_layerStack count]>0 || gState->_shadowKernel!=NULL)
    return NO;
   if(O2ColorGetPattern(gState->_fillColor)!=NULL || (mode!=kO2BlendModeNormal && mode!=kO2BlendModeCopy))
    return NO;
   if(ctm.b!=0 || ctm.c!=0 || ctm.a==0 || ctm.d==0)
    return NO;

   for(i=0;i<count;i++){
    O2Point p0=O2PointApplyAffineTransform(rects[i].origin,ctm);
    O2Point p1=O2PointApplyAffineTransform(O2PointMake(rects[i].origin.x+rects[i].size.width,rects[i].origin.y+rects[i].size.height),ctm);
    O2Float v[4]={MIN(p0.x,p1.x),MIN(p0.y,p1.y),MAX(p0.x,p1.x),MAX(p0.y,p1.y)};
    int     k;

    for(k=0;k<4;k++){
     if(fabs(v[k]-round(v[k]))>1e-6 || fabs(v[k])>1e7)
      return NO;
     box[i][k]=lround(v[k]);
    }
   }

   O2Paint *paint=paintFromColor(self,gState->_fillColor,O2AffineTransformIdentity,gState->_alpha);
   O2argb8u pixel;
   BOOL     opaque=O2PaintIsOpaque(paint) || mode==kO2BlendModeCopy;

   // rects that overlap would blend twice where a filled path blends once
   if(!opaque && count>1){
    O2PaintRelease(paint);
    return NO;
   }
   O2PaintReadSpan_argb8u_PRE(paint,0,0,&pixel,1);
   O2PaintRelease(paint);
   *pixelOut=pixel;
   *opaqueOut=opaque;
   return YES;
}

-(BOOL)fillIntegralRects:(const O2Rect *)rects count:(unsigned)count {
   long (*box)[4]=alloca((count>0?count:1)*sizeof(*box));
   O2argb8u pixel;
   BOOL     opaque;
   unsigned i;

   if(![self integralBoxes:box forRects:rects count:count pixel:&pixel opaque:&opaque])
    return NO;

   long left=MAX(0,_vpx),top=MAX(0,_vpy);
   long right=MIN((long)O2ImageGetWidth((O2ImageRef)_surface),(long)_vpx+_vpwidth);
   long bottom=MIN((long)O2ImageGetHeight((O2ImageRef)_surface),(long)_vpy+_vpheight);
   O2argb8u dst[1024];
   uint32_t packed=*(uint32_t *)&pixel;

   for(i=0;i<count;i++){
    long x0=MAX(box[i][0],left),y0=MAX(box[i][1],top),x1=MIN(box[i][2],right),y1=MIN(box[i][3],bottom),x,y;
    O2argb8u *first=NULL;

    for(y=y0;y<y1;y++){
     for(x=x0;x<x1;){
      int length=MIN(1024,(int)(x1-x));
      O2argb8u *direct=_surface->_read_argb8u(_surface,(int)x,(int)y,dst,length);
      O2argb8u *row=direct!=NULL?direct:dst;
      uint32_t *words=(uint32_t *)row;
      int       j;

      if(opaque){
       // the first row is written once, the rest of a direct surface copies it
       if(direct!=NULL && first!=NULL && x==x0 && length==x1-x0)
        memcpy(row,first,length*sizeof(O2argb8u));
       else
        for(j=0;j<length;j++)
         words[j]=packed;
       if(direct!=NULL && x==x0 && length==x1-x0)
        first=row;
      }
      else {
       // the arithmetic of O2BlendSpanNormal_8888 with one source, applied in place
       uint32_t srb=packed&0x00FF00FF,sag=(packed>>8)&0x00FF00FF,sa=255-(packed>>24);

       for(j=0;j<length;j++){
        uint32_t d=words[j],drb=d&0x00FF00FF,dag=(d>>8)&0x00FF00FF;
        uint32_t rb=srb+Mul8x2(drb,sa),ag=sag+Mul8x2(dag,sa);
        O2argb8u r;

        r.a=RI_INT_MIN(ag>>16,255);
        r.r=RI_INT_MIN(rb>>16,255);
        r.g=RI_INT_MIN(ag&0xFFFF,255);
        r.b=RI_INT_MIN(rb&0xFFFF,255);
        words[j]=*(uint32_t *)&r;
       }
      }
      if(direct==NULL)
       O2SurfaceWriteSpan_argb8u_PRE(_surface,(int)x,(int)y,row,length);
      x+=length;
     }
    }
   }
   return YES;
}

@end
