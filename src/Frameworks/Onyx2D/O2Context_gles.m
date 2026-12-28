// O2Context_gles.m - a window backing context that draws on the GPU where it can and on the CPU otherwise
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import <Onyx2D/O2Context_gles.h>
#import <Onyx2D/O2GraphicsState.h>
#import <Onyx2D/O2Surface.h>
#import <Onyx2D/O2ColorSpace.h>
#import <Onyx2D/O2Image.h>
#import <Onyx2D/O2MutablePath.h>
#import <Onyx2D/O2Paint_image.h>
#import <Onyx2D/O2Paint_color.h>
#import <Onyx2D/O2Paint_axialGradient.h>
#import <Onyx2D/O2Paint_radialGradient.h>
#import <Onyx2D/O2Shading.h>
#import <Onyx2D/O2ClipState.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// process-wide counts, PD_O2_STATS=1 prints them when the process ends
static unsigned long cpuOps[6], gpuOps[7], uploadedBytes, downloadedBytes;
static const char *opNames[6] = { "path", "glyphs", "image", "shading", "rects", "copybits" };

static void printStats(void)
{
    fprintf(stderr, "Onyx2D: ops on the CPU:");
    for (int i = 0; i < 6; i++)
        fprintf(stderr, " %s %lu", opNames[i], cpuOps[i]);
    fprintf(stderr, ", on the GPU: rects %lu copies %lu images %lu glyphs %lu shadings %lu paths %lu native %lu, uploaded %lu KB, downloaded %lu KB\n", gpuOps[0], gpuOps[1], gpuOps[2], gpuOps[3], gpuOps[4], gpuOps[5], gpuOps[6], uploadedBytes / 1024, downloadedBytes / 1024);
}

static void registerStats(void)
{
    static int registered;

    if (!registered && getenv("PD_O2_STATS") != NULL) {
        registered = 1;
        atexit(printStats);
    }
}

// every entry point holds the device for its whole op: a second thread waits for it, and gets the context
typedef struct { O2GLESDevice *device; } O2OpGuard;

static inline O2OpGuard O2OpBegin(void)
{
    O2GLESDevice *device = O2GLESDeviceShared();

    if (device != NULL)
        O2GLESDeviceLock(device);
    return (O2OpGuard){ device };
}

static inline void O2OpEnd(O2OpGuard *guard)
{
    if (guard->device != NULL)
        O2GLESDeviceUnlock(guard->device);
}

#define O2_GL_OP O2OpGuard _opGuard __attribute__((cleanup(O2OpEnd))) = O2OpBegin()


Class O2WindowContextClass(Class fallback)
{
    if (O2GLESDeviceShared() == NULL)
        return fallback;
    registerStats();
    return [O2Context_gles class];
}

static int verifyReports;

static void finishGlyphs(void);

@implementation O2Context_gles

static inline int surfaceWidth(O2Context_gles *self)
{
    return (int)O2ImageGetWidth((O2ImageRef)self->_surface);
}

static inline int surfaceHeight(O2Context_gles *self)
{
    return (int)O2ImageGetHeight((O2ImageRef)self->_surface);
}

// the texture and framebuffer that mirror the surface, left unset when anything about them fails
static void createMirror(O2Context_gles *self)
{
    const struct O2GLESFunctions *gl;
    int width = surfaceWidth(self), height = surfaceHeight(self);
    O2GLESDevice *device = O2GLESDeviceShared();

    if (device == NULL || !O2GLESDeviceHasBGRA(device) || width <= 0 || height <= 0)
        return;
    // only the byte order the window server's buffer has, 4 bytes a pixel
    if (O2ImageGetBitsPerPixel((O2ImageRef)self->_surface) != 32 || O2ImageGetBytesPerRow((O2ImageRef)self->_surface) % 4 != 0)
        return;
    if (!O2GLESDeviceMakeCurrent(device))
        return;
    gl = O2GLESDeviceFunctions(device);
    gl->GetError();
    gl->GenTextures(1, &self->_texture);
    gl->BindTexture(O2GL_TEXTURE_2D, self->_texture);
    gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MIN_FILTER, O2GL_NEAREST);
    gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MAG_FILTER, O2GL_NEAREST);
    gl->TexImage2D(O2GL_TEXTURE_2D, 0, O2GL_BGRA_EXT, width, height, 0, O2GL_BGRA_EXT, O2GL_UNSIGNED_BYTE, NULL);
    gl->GenFramebuffers(1, &self->_framebuffer);
    gl->BindFramebuffer(O2GL_FRAMEBUFFER, self->_framebuffer);
    gl->FramebufferTexture2D(O2GL_FRAMEBUFFER, O2GL_COLOR_ATTACHMENT0, O2GL_TEXTURE_2D, self->_texture, 0);
    if (gl->GetError() != 0 || gl->CheckFramebufferStatus(O2GL_FRAMEBUFFER) != O2GL_FRAMEBUFFER_COMPLETE) {
        gl->DeleteFramebuffers(1, &self->_framebuffer);
        gl->DeleteTextures(1, &self->_texture);
        self->_framebuffer = self->_texture = 0;
        return;
    }
    self->_tilesX = (width + O2GLES_TILE - 1) / O2GLES_TILE;
    self->_tilesY = (height + O2GLES_TILE - 1) / O2GLES_TILE;
    self->_tiles = malloc((size_t)self->_tilesX * self->_tilesY);
    // the texture starts empty, the surface is the truth everywhere
    memset(self->_tiles, kO2TileGPUStale, (size_t)self->_tilesX * self->_tilesY);
    self->_device = device;
    self->_generation = O2GLESDeviceGeneration(device);
}

static void forgetDeviceObjects(void);

// after a GPU reset the context's GL names belong to the lost context: they are dropped unused, the surface is the
// truth again and a new mirror is made on the new context. What only the GPU had drawn is gone, the reset handler
// has the toolkit redraw it
static void dropIfStale(O2Context_gles *self)
{
    static unsigned forgotten;
    unsigned generation;

    if (self->_device == NULL || (generation = O2GLESDeviceGeneration(self->_device)) == self->_generation)
        return;
    if (forgotten != generation) {
        forgotten = generation;
        forgetDeviceObjects();
    }
    if (self->_dmabuf.fd >= 0)
        close(self->_dmabuf.fd);
    self->_dmabuf.fd = -1;
    for (int i = 0; i < O2_WINDOW_SPARES; i++) {
        if (self->_spare[i].dmabuf.fd >= 0)
            close(self->_spare[i].dmabuf.fd);
        self->_spare[i].dmabuf.fd = -1;
        self->_spare[i].texture = self->_spare[i].framebuffer = 0;
        self->_spare[i].id = 0;
    }
    self->_texture = self->_framebuffer = self->_scratch = self->_scratchFramebuffer = 0;
    free(self->_tiles);
    self->_tiles = NULL;
    self->_device = NULL;
    self->_cpuBoxSet = NO;
    // a window that had already left the GPU stays on the CPU
    if (self->_cpuOnly)
        return;
    createMirror(self);
    self->_cpuOnly = self->_device == NULL;
}

-initWithSurface:(O2Surface *)surface flipped:(BOOL)flipped {
   // descriptor 0 is stdin, so "none" is -1
   _dmabuf.fd=-1;
   for(int i=0;i<O2_WINDOW_SPARES;i++)
    _spare[i].dmabuf.fd=-1;
   O2_GL_OP;
   [super initWithSurface:surface flipped:flipped];
   createMirror(self);
   return self;
}

-(void)dealloc {
   O2_GL_OP;
   // names from before a GPU reset are not deleted, they are gone with their context
   if(_device!=NULL && O2GLESDeviceGeneration(_device)!=_generation)
    _device=NULL;
   finishGlyphs();
   if(group.owner==self)
    group.owner=nil;
   if(_device!=NULL && O2GLESDeviceMakeCurrent(_device)){
    const struct O2GLESFunctions *gl=O2GLESDeviceFunctions(_device);

    gl->DeleteFramebuffers(1,&_framebuffer);
    gl->DeleteTextures(1,&_texture);
    if(_scratchFramebuffer!=0)
     gl->DeleteFramebuffers(1,&_scratchFramebuffer);
    if(_scratch!=0)
     gl->DeleteTextures(1,&_scratch);
   }
   if(_dmabuf.fd>=0)
    close(_dmabuf.fd);
   for(int i=0;i<O2_WINDOW_SPARES;i++){
    if(_spare[i].dmabuf.fd>=0)
     close(_spare[i].dmabuf.fd);
    if(_spare[i].texture!=0 && _device!=NULL && O2GLESDeviceMakeCurrent(_device)){
     O2GLESDeviceFunctions(_device)->DeleteFramebuffers(1,&_spare[i].framebuffer);
     O2GLESDeviceFunctions(_device)->DeleteTextures(1,&_spare[i].texture);
    }
   }
   free(_tiles);
   [super dealloc];
}

// the GL context could not be made current: what the GPU holds cannot be read, the window goes on with the CPU alone
static void contextLost(O2Context_gles *self)
{
    if (self->_cpuOnly)
        return;
    self->_cpuOnly = YES;
    fprintf(stderr, "Onyx2D: the GL context could not be made current, a window goes on without the GPU\n");
}


// a run of tiles with the flag, as a pixel rect, calls back per run in the tile range of a pixel rect
typedef void (*TileRun)(O2Context_gles *self, int x, int y, int width, int height);

static void forStaleRuns(O2Context_gles *self, int x0, int y0, int x1, int y1, int flag, TileRun run)
{
    int width = surfaceWidth(self), height = surfaceHeight(self);

    x0 = MAX(x0, 0);
    y0 = MAX(y0, 0);
    x1 = MIN(x1, width);
    y1 = MIN(y1, height);
    if (x1 <= x0 || y1 <= y0)
        return;
    for (int ty = y0 / O2GLES_TILE; ty <= (y1 - 1) / O2GLES_TILE; ty++) {
        int tx = x0 / O2GLES_TILE, last = (x1 - 1) / O2GLES_TILE;

        while (tx <= last) {
            int start;

            if (!(self->_tiles[ty * self->_tilesX + tx] & flag)) {
                tx++;
                continue;
            }
            start = tx;
            while (tx <= last && (self->_tiles[ty * self->_tilesX + tx] & flag)) {
                self->_tiles[ty * self->_tilesX + tx] &= ~flag;
                tx++;
            }
            run(self, start * O2GLES_TILE, ty * O2GLES_TILE, MIN(tx * O2GLES_TILE, width) - start * O2GLES_TILE,
                MIN((ty + 1) * O2GLES_TILE, height) - ty * O2GLES_TILE);
        }
    }
}

static void uploadRun(O2Context_gles *self, int x, int y, int width, int height)
{
    const struct O2GLESFunctions *gl = O2GLESDeviceFunctions(self->_device);
    size_t stride = O2ImageGetBytesPerRow((O2ImageRef)self->_surface);
    uint8_t *bytes = [self->_surface pixelBytes];

    gl->BindTexture(O2GL_TEXTURE_2D, self->_texture);
    gl->PixelStorei(O2GL_UNPACK_ALIGNMENT, 4);
    gl->PixelStorei(O2GL_UNPACK_ROW_LENGTH, (int)(stride / 4));
    gl->TexSubImage2D(O2GL_TEXTURE_2D, 0, x, y, width, height, O2GL_BGRA_EXT, O2GL_UNSIGNED_BYTE, bytes + y * stride + x * 4);
    gl->PixelStorei(O2GL_UNPACK_ROW_LENGTH, 0);
    uploadedBytes += (size_t)width * height * 4;
}

static void downloadRun(O2Context_gles *self, int x, int y, int width, int height)
{
    const struct O2GLESFunctions *gl = O2GLESDeviceFunctions(self->_device);
    size_t stride = O2ImageGetBytesPerRow((O2ImageRef)self->_surface);
    uint8_t *bytes = [self->_surface pixelBytes];

    gl->BindFramebuffer(O2GL_FRAMEBUFFER, self->_framebuffer);
    gl->PixelStorei(O2GL_PACK_ALIGNMENT, 4);
    gl->PixelStorei(O2GL_PACK_ROW_LENGTH, (int)(stride / 4));
    gl->ReadPixels(x, y, width, height, O2GL_BGRA_EXT, O2GL_UNSIGNED_BYTE, bytes + y * stride + x * 4);
    gl->PixelStorei(O2GL_PACK_ROW_LENGTH, 0);
    downloadedBytes += (size_t)width * height * 4;
}

// the GPU is about to draw in the pixel rect: it needs what the CPU drew there
-(void)gpuWillDrawInX:(int)x0 y:(int)y0 x1:(int)x1 y1:(int)y1 {
   dropIfStale(self);
   finishGlyphs();
   if(_device==NULL)
    return;
   if(!O2GLESDeviceMakeCurrent(_device)){
    contextLost(self);
    return;
   }
   forStaleRuns(self,x0,y0,x1,y1,kO2TileGPUStale,uploadRun);
}

-(void)gpuDidDrawInX:(int)x0 y:(int)y0 x1:(int)x1 y1:(int)y1 {
   dropIfStale(self);
   if(_device==NULL)
    return;
   x0=MAX(x0,0);
   y0=MAX(y0,0);
   x1=MIN(x1,surfaceWidth(self));
   y1=MIN(y1,surfaceHeight(self));
   for(int ty=y0/O2GLES_TILE;x1>x0 && y1>y0 && ty<=(y1-1)/O2GLES_TILE;ty++)
    for(int tx=x0/O2GLES_TILE;tx<=(x1-1)/O2GLES_TILE;tx++)
     _tiles[ty*_tilesX+tx]=kO2TileCPUStale;
}

// the CPU is about to read or draw in the pixel rect: it needs what the GPU drew there
-(void)cpuWillTouchX:(int)x0 y:(int)y0 x1:(int)x1 y1:(int)y1 {
   dropIfStale(self);
   static int one=-1;

   finishGlyphs();
   if(_device==NULL)
    return;
   if(!O2GLESDeviceMakeCurrent(_device)){
    contextLost(self);
    return;
   }
   if(one<0){
    // PD_O2_READ_ONE=0 or 1 overrides; by default where a read is a round trip to a host
    const char *setting=getenv("PD_O2_READ_ONE");

    one=setting!=NULL?atoi(setting)!=0:O2GLESDeviceReadbackIsSlow(_device);
   }
   if(one){
    // many runs cost a round trip each where a read is slow to start (virgl): one read of their box, when no tile in it holds newer CPU pixels
    int tx0=MAX(x0,0)/O2GLES_TILE,ty0=MAX(y0,0)/O2GLES_TILE,tx1=(MIN(x1,surfaceWidth(self))-1)/O2GLES_TILE,ty1=(MIN(y1,surfaceHeight(self))-1)/O2GLES_TILE;
    int bx0=1<<30,by0=1<<30,bx1=-1,by1=-1,runs=0,clean=1;

    for(int ty=ty0;ty<=ty1 && ty>=0;ty++){
     int inRun=0;

     for(int tx=tx0;tx<=tx1;tx++){
      uint8_t f=_tiles[ty*_tilesX+tx];

      if(f&kO2TileCPUStale){
       if(!inRun)
        runs++;
       inRun=1;
       bx0=MIN(bx0,tx),by0=MIN(by0,ty),bx1=MAX(bx1,tx),by1=MAX(by1,ty);
      }
      else
       inRun=0;
     }
    }
    for(int ty=by0;ty<=by1 && runs>1;ty++)
     for(int tx=bx0;tx<=bx1;tx++)
      if(_tiles[ty*_tilesX+tx]&kO2TileGPUStale)
       clean=0;
    if(runs>1 && clean){
     int px0=bx0*O2GLES_TILE,py0=by0*O2GLES_TILE,px1=MIN((bx1+1)*O2GLES_TILE,surfaceWidth(self)),py1=MIN((by1+1)*O2GLES_TILE,surfaceHeight(self));

     for(int ty=by0;ty<=by1;ty++)
      for(int tx=bx0;tx<=bx1;tx++)
       _tiles[ty*_tilesX+tx]&=~kO2TileCPUStale;
     downloadRun(self,px0,py0,px1-px0,py1-py0);
     return;
    }
   }
   forStaleRuns(self,x0,y0,x1,y1,kO2TileCPUStale,downloadRun);
}

// the CPU drew in the pixel rect, the texture there is out of date
-(void)cpuDidDrawX:(int)x0 y:(int)y0 x1:(int)x1 y1:(int)y1 {
   dropIfStale(self);
   if(_device==NULL)
    return;
   x0=MAX(x0,0);
   y0=MAX(y0,0);
   x1=MIN(x1,surfaceWidth(self));
   y1=MIN(y1,surfaceHeight(self));
   for(int ty=y0/O2GLES_TILE;x1>x0 && y1>y0 && ty<=(y1-1)/O2GLES_TILE;ty++)
    for(int tx=x0/O2GLES_TILE;tx<=(x1-1)/O2GLES_TILE;tx++)
     _tiles[ty*_tilesX+tx]|=kO2TileGPUStale;
}

// what a CPU op may touch: the clip viewport, rects and glyphs land inside it
// a shadow is drawn by the CPU code, so every op under one, and the drawing inside it, stays on the CPU
-(BOOL)gpuForbidden {
   dropIfStale(self);
   return _cpuOnly || _shadowDepth>0 || O2ContextCurrentGState(self)->_shadowKernel!=NULL;
}

-(void)cpuOpBegin {
   dropIfStale(self);
   if(_device!=NULL && !_cpuOnly)
    [self cpuWillTouchX:MAX(_vpx,0) y:MAX(_vpy,0) x1:_vpx+_vpwidth y1:_vpy+_vpheight];
}

-(void)cpuOpEnd {
   dropIfStale(self);
   if(_device!=NULL && !_cpuOnly){
    if(_cpuBoxSet)
     [self cpuDidDrawX:_cpuBox[0] y:_cpuBox[1] x1:_cpuBox[2] y1:_cpuBox[3]];
    else
     [self cpuDidDrawX:MAX(_vpx,0) y:MAX(_vpy,0) x1:_vpx+_vpwidth y1:_vpy+_vpheight];
   }
   _cpuBoxSet=NO;
}

// a CPU op that only reaches a device box takes the GPU pixels of that box alone, where a read is a round trip (virgl) the viewport of a
// whole window is the difference between one small read and 14 MB; PD_O2_CPU_VIEWPORT=1 takes the viewport as before
-(void)cpuOpBeginBox:(O2Rect)box {
   dropIfStale(self);
   static int whole=-1;
   int x0,y0,x1,y1;

   if(whole<0)
    whole=getenv("PD_O2_CPU_VIEWPORT")!=NULL;
   if(whole){
    [self cpuOpBegin];
    return;
   }
   if(_device==NULL || _cpuOnly)
    return;
   x0=MAX((int)floor(box.origin.x),MAX(_vpx,0));
   y0=MAX((int)floor(box.origin.y),MAX(_vpy,0));
   x1=MIN((int)ceil(box.origin.x+box.size.width),_vpx+_vpwidth);
   y1=MIN((int)ceil(box.origin.y+box.size.height),_vpy+_vpheight);
   if(x1<x0)
    x1=x0;
   if(y1<y0)
    y1=y0;
   _cpuBox[0]=x0;
   _cpuBox[1]=y0;
   _cpuBox[2]=x1;
   _cpuBox[3]=y1;
   _cpuBoxSet=YES;
   [self cpuWillTouchX:x0 y:y0 x1:x1 y1:y1];
}

// a box grown to where the shadow of what is drawn in it lands, with its blur
-(O2Rect)cpuBoxWithShadow:(O2Rect)box {
   O2GState *gState=O2ContextCurrentGState(self);

   if(gState->_shadowKernel!=NULL && gState->_shadowColor!=nil){
    O2AffineTransform linear=O2AffineTransformConcat(O2AffineTransformInvert(gState->_userSpaceTransform),gState->_deviceSpaceTransform);
    O2Float scale=sqrt(fabs(linear.a*linear.d-linear.b*linear.c));
    int margin=(int)ceil(gState->_shadowBlur*0.5*scale*3)+2;
    O2Size offset;

    linear.tx=linear.ty=0;
    offset=O2SizeApplyAffineTransform(gState->_shadowOffset,linear);
    O2Float x0=MIN(box.origin.x,box.origin.x+offset.width)-margin,y0=MIN(box.origin.y,box.origin.y+offset.height)-margin;
    O2Float x1=MAX(box.origin.x+box.size.width,box.origin.x+box.size.width+offset.width)+margin;
    O2Float y1=MAX(box.origin.y+box.size.height,box.origin.y+box.size.height+offset.height)+margin;

    box=O2RectMake(x0,y0,x1-x0,y1-y0);
   }
   return box;
}

// the device box a path op reaches: the path, a stroke around it and, under a shadow, the shadow with its blur
-(O2Rect)cpuBoxOfPathMode:(O2PathDrawingMode)mode {
   return [self cpuBoxWithShadow:[self deviceBoundsOfPathStroked:mode>=kO2PathStroke]];
}

// an image rect, taken through both transforms an image can be drawn with so the box holds it either way
-(O2Rect)cpuBoxOfImageRect:(O2Rect)rect {
   O2GState *gState=O2ContextCurrentGState(self);
   O2AffineTransform toDevice=O2AffineTransformConcat(O2AffineTransformInvert(gState->_userSpaceTransform),gState->_deviceSpaceTransform);
   O2AffineTransform both[2]={gState->_deviceSpaceTransform,toDevice};
   O2Float minX=1e30,minY=1e30,maxX=-1e30,maxY=-1e30;

   for(int t=0;t<2;t++)
    for(int c=0;c<4;c++){
     O2Point p=O2PointApplyAffineTransform(O2PointMake(rect.origin.x+(c&1?rect.size.width:0),rect.origin.y+(c&2?rect.size.height:0)),both[t]);

     minX=MIN(minX,p.x);
     minY=MIN(minY,p.y);
     maxX=MAX(maxX,p.x);
     maxY=MAX(maxY,p.y);
    }
   return [self cpuBoxWithShadow:O2RectMake(minX-2,minY-2,maxX-minX+4,maxY-minY+4)];
}

// the device box of a glyph run, as the CPU code takes it for a shadow: a generous box around the text position
-(O2Rect)cpuBoxOfGlyphRun:(unsigned)count {
   O2GState *gState=O2ContextCurrentGState(self);
   O2AffineTransform transform=O2ContextGetUserSpaceToDeviceSpaceTransform(self);
   O2Point point=O2PointApplyAffineTransform(O2PointMake(_textMatrix.tx,_textMatrix.ty),transform);
   O2AffineTransform linear=_textMatrix;

   linear.tx=linear.ty=0;
   linear=O2AffineTransformConcat(linear,transform);
   O2Float wpx=gState->_pointSize*sqrt(linear.a*linear.a+linear.b*linear.b),hpx=gState->_pointSize*sqrt(linear.c*linear.c+linear.d*linear.d);

   return [self cpuBoxWithShadow:O2RectMake(point.x-wpx,point.y-1.5*hpx,(count+1)*wpx*1.6+wpx,2.2*hpx)];
}

-(void)drawPath:(O2PathDrawingMode)mode {
   O2_GL_OP;
   dropIfStale(self);
   if(_shadowDepth>0){
    [super drawPath:mode];
    return;
   }
   if([self gpuDrawPathNative:mode]){
    gpuOps[6]++;
    return;
   }
   if([self gpuDrawPath:mode]){
    gpuOps[5]++;
    return;
   }
   cpuOps[0]++;
   [self cpuOpBeginBox:[self cpuBoxOfPathMode:mode]];
   [super drawPath:mode];
   [self cpuOpEnd];
}

// subpixel text is blended on the CPU, which only pays where the CPU owns the pixels: a GPU surface draws grey-scale
-(BOOL)canDrawSubpixelText {
   dropIfStale(self);
   return _device==NULL || _cpuOnly;
}

-(void)showGlyphs:(const O2Glyph *)glyphs advances:(const O2Size *)advances count:(unsigned)count {
   O2_GL_OP;
   dropIfStale(self);
   // under a shadow the run and its shadow are drawn by the CPU code, as one op
   if(_shadowDepth==0 && [self gpuForbidden]){
    [self cpuOpBeginBox:[self cpuBoxOfGlyphRun:count]];
    [super showGlyphs:glyphs advances:advances count:count];
    [self cpuOpEnd];
    return;
   }
   [super showGlyphs:glyphs advances:advances count:count];
}

-(void)drawImage:(O2Image *)image inRect:(O2Rect)rect {
   O2_GL_OP;
   dropIfStale(self);
   if(_shadowDepth>0){
    [super drawImage:image inRect:rect];
    return;
   }
   if([self gpuDrawImage:image inRect:rect]){
    gpuOps[2]++;
    return;
   }
   cpuOps[2]++;
   [self cpuOpBeginBox:[self cpuBoxOfImageRect:rect]];
   [super drawImage:image inRect:rect];
   [self cpuOpEnd];
}

-(void)drawShading:(O2Shading *)shading {
   O2_GL_OP;
   dropIfStale(self);
   if(_shadowDepth>0){
    [super drawShading:shading];
    return;
   }
   if([self gpuDrawShading:shading]){
    gpuOps[4]++;
    return;
   }
   cpuOps[3]++;
   [self cpuOpBegin];
   [super drawShading:shading];
   [self cpuOpEnd];
}

// the rect fill program: opaque fills are a scissored clear, translucent ones read the destination from a copy and blend with
// the integer arithmetic of the CPU blend, so the two agree to the bit
static unsigned fillProgram;
static int fillUniforms[5];
static int fillProgramFailed;

static unsigned compile(const struct O2GLESFunctions *gl, unsigned type, const char *source)
{
    unsigned shader = gl->CreateShader(type);
    int status = 0;

    gl->ShaderSource(shader, 1, &source, NULL);
    gl->CompileShader(shader);
    gl->GetShaderiv(shader, O2GL_COMPILE_STATUS, &status);
    if (!status) {
        char log[512] = "";

        gl->GetShaderInfoLog(shader, sizeof(log), NULL, log);
        if (getenv("PD_O2_TRACE") != NULL)
            fprintf(stderr, "Onyx2D: shader failed: %s\n", log);
        gl->DeleteShader(shader);
        return 0;
    }
    return shader;
}

static int buildFillProgram(const struct O2GLESFunctions *gl)
{
    static const char *vertex =
        "#version 300 es\n"
        "uniform vec4 rect;\n"
        "uniform vec2 size;\n"
        "void main() {\n"
        "  vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));\n"
        "  gl_Position = vec4(mix(rect.xy, rect.zw, c) / size * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n";
    static const char *fragment =
        "#version 300 es\n"
        "precision highp float;\n"
        "precision highp int;\n"
        "uniform highp sampler2D dst;\n"
        "uniform uvec4 src;\n"
        "out vec4 color;\n"
        "uint mul(uint c, uint a) { uint i = a * c + 128u; return (i + (i >> 8)) >> 8; }\n"
        "void main() {\n"
        "  uvec4 d = uvec4(texelFetch(dst, ivec2(gl_FragCoord.xy), 0) * 255.0 + 0.5);\n"
        "  uint sa = 255u - src.a;\n"
        "  uvec4 r = min(src + uvec4(mul(d.r, sa), mul(d.g, sa), mul(d.b, sa), mul(d.a, sa)), uvec4(255u));\n"
        "  color = vec4(r) / 255.0;\n"
        "}\n";
    unsigned vs, fs;
    int status = 0;

    if (fillProgram != 0)
        return 1;
    if (fillProgramFailed)
        return 0;
    vs = compile(gl, O2GL_VERTEX_SHADER, vertex);
    fs = vs != 0 ? compile(gl, O2GL_FRAGMENT_SHADER, fragment) : 0;
    if (fs == 0) {
        fillProgramFailed = 1;
        return 0;
    }
    fillProgram = gl->CreateProgram();
    gl->AttachShader(fillProgram, vs);
    gl->AttachShader(fillProgram, fs);
    gl->LinkProgram(fillProgram);
    gl->GetProgramiv(fillProgram, O2GL_LINK_STATUS, &status);
    if (!status) {
        fillProgram = 0;
        fillProgramFailed = 1;
        return 0;
    }
    fillUniforms[0] = gl->GetUniformLocation(fillProgram, "rect");
    fillUniforms[1] = gl->GetUniformLocation(fillProgram, "size");
    fillUniforms[2] = gl->GetUniformLocation(fillProgram, "dst");
    fillUniforms[3] = gl->GetUniformLocation(fillProgram, "src");
    return 1;
}

// the scratch texture holds a copy of what a translucent fill blends over
static int ensureScratch(O2Context_gles *self)
{
    const struct O2GLESFunctions *gl = O2GLESDeviceFunctions(self->_device);

    if (self->_scratch != 0)
        return 1;
    gl->GenTextures(1, &self->_scratch);
    gl->BindTexture(O2GL_TEXTURE_2D, self->_scratch);
    gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MIN_FILTER, O2GL_NEAREST);
    gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MAG_FILTER, O2GL_NEAREST);
    gl->TexImage2D(O2GL_TEXTURE_2D, 0, O2GL_BGRA_EXT, surfaceWidth(self), surfaceHeight(self), 0, O2GL_BGRA_EXT, O2GL_UNSIGNED_BYTE, NULL);
    return gl->GetError() == 0;
}

static int ensureScratchFramebuffer(O2Context_gles *self)
{
    const struct O2GLESFunctions *gl = O2GLESDeviceFunctions(self->_device);

    if (self->_scratchFramebuffer != 0)
        return 1;
    gl->GenFramebuffers(1, &self->_scratchFramebuffer);
    gl->BindFramebuffer(O2GL_FRAMEBUFFER, self->_scratchFramebuffer);
    gl->FramebufferTexture2D(O2GL_FRAMEBUFFER, O2GL_COLOR_ATTACHMENT0, O2GL_TEXTURE_2D, self->_scratch, 0);
    return gl->CheckFramebufferStatus(O2GL_FRAMEBUFFER) == O2GL_FRAMEBUFFER_COMPLETE;
}

// images drawn whole pixel to whole pixel keep a texture of their own, read once through the same paint the CPU draws with
typedef struct {
    O2Image *image;   // not retained: the image's dealloc calls O2GLESImageForget
    unsigned texture;
    size_t bytes;
    unsigned long used;
    int dead;         // the image is gone, the texture is deleted at the next use of the cache
} ImageEntry;

#define IMAGE_CACHE_ENTRIES 256
#define IMAGE_CACHE_BYTES (128u << 20)
static ImageEntry imageCache[IMAGE_CACHE_ENTRIES];
static unsigned long imageClock;
static size_t imageCacheBytes;
static int imageCacheUsed;

static void evictImage(const struct O2GLESFunctions *gl, ImageEntry *entry)
{
    gl->DeleteTextures(1, &entry->texture);
    imageCacheBytes -= entry->bytes;
    memset(entry, 0, sizeof(*entry));
}

// an image that goes leaves the cache: its entry cannot match a new image at its address, its texture goes at the next use
void O2GLESImageForget(void *image)
{
    O2GLESDevice *device;

    // an image that goes in a process that never cached one does not bring up the device
    if (!imageCacheUsed || (device = O2GLESDeviceShared()) == NULL)
        return;
    O2GLESDeviceLock(device);
    for (int i = 0; i < IMAGE_CACHE_ENTRIES; i++)
        if (imageCache[i].image == image && image != NULL) {
            imageCache[i].image = nil;
            imageCache[i].dead = 1;
        }
    O2GLESDeviceUnlock(device);
}

// a texture drawn as an image by O2ContextDrawGLESTexture, for the length of that call
static unsigned overrideTexture;
static int overrideWidth, overrideHeight;

static unsigned imageTexture(const struct O2GLESFunctions *gl, O2Image *image)
{
    if (overrideTexture != 0)
        return overrideTexture;
    size_t width = O2ImageGetWidth(image), height = O2ImageGetHeight(image), bytes = width * height * 4;
    ImageEntry *free_ = NULL, *oldest = NULL;

    imageCacheUsed = 1;
    O2argb8u *pixels;
    O2Paint *color, *paint;

    for (int i = 0; i < IMAGE_CACHE_ENTRIES; i++) {
        ImageEntry *entry = &imageCache[i];

        if (entry->dead)
            evictImage(gl, entry);
        if (entry->image == image) {
            entry->used = ++imageClock;
            return entry->texture;
        }
        if (entry->image == nil) {
            if (free_ == NULL)
                free_ = entry;
        } else if (oldest == NULL || entry->used < oldest->used)
            oldest = entry;
    }
    if (width == 0 || height == 0 || width > 4096 || height > 4096)
        return 0;
    while ((free_ == NULL || imageCacheBytes + bytes > IMAGE_CACHE_BYTES) && oldest != NULL) {
        evictImage(gl, oldest);
        free_ = oldest;
        oldest = NULL;
        for (int i = 0; i < IMAGE_CACHE_ENTRIES; i++)
            if (imageCache[i].image != nil && (oldest == NULL || imageCache[i].used < oldest->used))
                oldest = &imageCache[i];
        if (free_ == NULL)
            continue;
    }
    if (free_ == NULL)
        return 0;
    pixels = malloc(bytes);
    if (pixels == NULL)
        return 0;
    color = [[O2Paint_color alloc] initWithGray:0 alpha:1 surfaceToPaintTransform:O2AffineTransformIdentity];
    paint = [[O2Paint_image allocWithZone:NULL] initWithImage:image mask:NULL mode:VG_DRAW_IMAGE_NORMAL paint:color interpolationQuality:kO2InterpolationNone
        surfaceToImage:O2AffineTransformIdentity surfaceToMask:O2AffineTransformIdentity];
    O2PaintRelease(color);
    for (size_t y = 0; y < height; y++) {
        size_t x = 0;

        while (x < width) {
            int chunk = O2PaintReadSpan_argb8u_PRE(paint, (int)x, (int)y, pixels + y * width + x, (int)(width - x));

            if (chunk < 0) {
                chunk = -chunk;
                memset(pixels + y * width + x, 0, chunk * sizeof(O2argb8u));
            }
            if (chunk == 0)
                break;
            x += chunk;
        }
    }
    O2PaintRelease(paint);
    {
        unsigned texture = 0;

        gl->GetError();
        gl->GenTextures(1, &texture);
        gl->BindTexture(O2GL_TEXTURE_2D, texture);
        gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MIN_FILTER, 0x2601);
        gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MAG_FILTER, 0x2601);
        gl->TexParameteri(O2GL_TEXTURE_2D, 0x2802, 0x812F);
        gl->TexParameteri(O2GL_TEXTURE_2D, 0x2803, 0x812F);
        gl->PixelStorei(O2GL_UNPACK_ALIGNMENT, 4);
        gl->PixelStorei(O2GL_UNPACK_ROW_LENGTH, 0);
        gl->TexImage2D(O2GL_TEXTURE_2D, 0, O2GL_BGRA_EXT, (int)width, (int)height, 0, O2GL_BGRA_EXT, O2GL_UNSIGNED_BYTE, pixels);
        free(pixels);
        if (gl->GetError() != 0) {
            gl->DeleteTextures(1, &texture);
            return 0;
        }
        free_->image = image;
        free_->texture = texture;
        free_->bytes = bytes;
        free_->used = ++imageClock;
        imageCacheBytes += bytes;
        uploadedBytes += bytes;
        return texture;
    }
}

static unsigned imageProgram;
static int imageUniforms[5];
static int imageProgramFailed;

static int buildImageProgram(const struct O2GLESFunctions *gl)
{
    static const char *vertex =
        "#version 300 es\n"
        "uniform vec4 rect;\n"
        "uniform vec2 size;\n"
        "void main() {\n"
        "  vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));\n"
        "  gl_Position = vec4(mix(rect.xy, rect.zw, c) / size * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n";
    static const char *fragment =
        "#version 300 es\n"
        "precision highp float;\n"
        "precision highp int;\n"
        "uniform highp sampler2D dst;\n"
        "uniform highp sampler2D img;\n"
        "uniform ivec4 map;\n"
        "out vec4 color;\n"
        "uint mul(uint c, uint a) { uint i = a * c + 128u; return (i + (i >> 8)) >> 8; }\n"
        "void main() {\n"
        "  ivec2 p = ivec2(gl_FragCoord.xy);\n"
        "  uvec4 s = uvec4(texelFetch(img, ivec2(map.x * p.x + map.y, map.z * p.y + map.w), 0) * 255.0 + 0.5);\n"
        "  uvec4 d = uvec4(texelFetch(dst, p, 0) * 255.0 + 0.5);\n"
        "  uint sa = 255u - s.a;\n"
        "  uvec4 r = min(s + uvec4(mul(d.r, sa), mul(d.g, sa), mul(d.b, sa), mul(d.a, sa)), uvec4(255u));\n"
        "  color = vec4(r) / 255.0;\n"
        "}\n";
    unsigned vs, fs;
    int status = 0;

    if (imageProgram != 0)
        return 1;
    if (imageProgramFailed)
        return 0;
    vs = compile(gl, O2GL_VERTEX_SHADER, vertex);
    fs = vs != 0 ? compile(gl, O2GL_FRAGMENT_SHADER, fragment) : 0;
    if (fs == 0) {
        imageProgramFailed = 1;
        return 0;
    }
    imageProgram = gl->CreateProgram();
    gl->AttachShader(imageProgram, vs);
    gl->AttachShader(imageProgram, fs);
    gl->LinkProgram(imageProgram);
    gl->GetProgramiv(imageProgram, O2GL_LINK_STATUS, &status);
    if (!status) {
        imageProgram = 0;
        imageProgramFailed = 1;
        return 0;
    }
    imageUniforms[0] = gl->GetUniformLocation(imageProgram, "rect");
    imageUniforms[1] = gl->GetUniformLocation(imageProgram, "size");
    imageUniforms[2] = gl->GetUniformLocation(imageProgram, "dst");
    imageUniforms[3] = gl->GetUniformLocation(imageProgram, "img");
    imageUniforms[4] = gl->GetUniformLocation(imageProgram, "map");
    return 1;
}

// an image under any scale and mirroring without rotation: the GPU's bilinear sampling and an analytic edge coverage, with its own blending
static unsigned scaledProgram;
static int scaledUniforms[6];
static int scaledProgramFailed;

static int buildScaledProgram(const struct O2GLESFunctions *gl)
{
    static const char *vertex =
        "#version 300 es\n"
        "uniform vec4 rect;\n"
        "uniform vec2 size;\n"
        "void main() {\n"
        "  vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));\n"
        "  gl_Position = vec4(mix(rect.xy, rect.zw, c) / size * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n";
    static const char *fragment =
        "#version 300 es\n"
        "precision highp float;\n"
        "uniform highp sampler2D img;\n"
        "uniform vec4 map;\n"
        "uniform vec4 bounds;\n"
        "uniform vec2 isize;\n"
        "out vec4 color;\n"
        "void main() {\n"
        "  vec2 p = gl_FragCoord.xy;\n"
        "  vec2 uv = vec2((p.x - map.y) / map.x, (p.y - map.w) / map.z) / isize;\n"
        "  vec2 q = floor(p);\n"
        "  vec2 o = clamp(min(q + 1.0, bounds.zw) - max(q, bounds.xy), 0.0, 1.0);\n"
        "  color = texture(img, uv) * (o.x * o.y);\n"
        "}\n";
    unsigned vs, fs;
    int status = 0;

    if (scaledProgram != 0)
        return 1;
    if (scaledProgramFailed)
        return 0;
    vs = compile(gl, O2GL_VERTEX_SHADER, vertex);
    fs = vs != 0 ? compile(gl, O2GL_FRAGMENT_SHADER, fragment) : 0;
    if (fs == 0) {
        scaledProgramFailed = 1;
        return 0;
    }
    scaledProgram = gl->CreateProgram();
    gl->AttachShader(scaledProgram, vs);
    gl->AttachShader(scaledProgram, fs);
    gl->LinkProgram(scaledProgram);
    gl->GetProgramiv(scaledProgram, O2GL_LINK_STATUS, &status);
    if (!status) {
        scaledProgram = 0;
        scaledProgramFailed = 1;
        return 0;
    }
    scaledUniforms[0] = gl->GetUniformLocation(scaledProgram, "rect");
    scaledUniforms[1] = gl->GetUniformLocation(scaledProgram, "size");
    scaledUniforms[2] = gl->GetUniformLocation(scaledProgram, "img");
    scaledUniforms[3] = gl->GetUniformLocation(scaledProgram, "map");
    scaledUniforms[4] = gl->GetUniformLocation(scaledProgram, "bounds");
    scaledUniforms[5] = gl->GetUniformLocation(scaledProgram, "isize");
    return 1;
}

// path edges rasterised by the GPU: each edge is a quad from the edge to the right of the box that adds or subtracts one in the stencil, so the stencil holds
// the winding number per sample, a cover pass then paints where it is not zero (or odd) and the multisample resolve is the anti-aliased coverage
static unsigned nativeEdgeProgram, nativeSolidProgram, nativeVertexBuffer;
static int nativeEdgeUniforms[2], nativeSolidUniforms[3];
static unsigned nativeMSAAFramebuffer, nativeColorRB, nativeStencilRB, nativeResolveFramebuffer, nativeResolveTexture;
static int nativeWidth, nativeHeight, nativeSamples, nativeFailed;

static int buildNativePrograms(const struct O2GLESFunctions *gl)
{
    static const char *edgeVertex =
        "#version 300 es\n"
        "layout(location = 0) in vec2 pos;\n"
        "uniform vec2 origin;\n"
        "uniform vec2 size;\n"
        "void main() { gl_Position = vec4((pos - origin) / size * 2.0 - 1.0, 0.0, 1.0); }\n";
    static const char *edgeFragment =
        "#version 300 es\n"
        "precision mediump float;\n"
        "out vec4 c;\n"
        "void main() { c = vec4(0.0); }\n";
    static const char *solidVertex =
        "#version 300 es\n"
        "uniform vec4 rect;\n"
        "uniform vec2 size;\n"
        "void main() {\n"
        "  vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));\n"
        "  gl_Position = vec4(mix(rect.xy, rect.zw, c) / size * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n";
    static const char *solidFragment =
        "#version 300 es\n"
        "precision highp float;\n"
        "uniform vec4 color;\n"
        "out vec4 o;\n"
        "void main() { o = color; }\n";
    unsigned vs, fs;
    int status = 0;

    if (nativeEdgeProgram != 0 && nativeSolidProgram != 0)
        return 1;
    vs = compile(gl, O2GL_VERTEX_SHADER, edgeVertex);
    fs = vs != 0 ? compile(gl, O2GL_FRAGMENT_SHADER, edgeFragment) : 0;
    if (fs == 0)
        return 0;
    nativeEdgeProgram = gl->CreateProgram();
    gl->AttachShader(nativeEdgeProgram, vs);
    gl->AttachShader(nativeEdgeProgram, fs);
    gl->LinkProgram(nativeEdgeProgram);
    gl->GetProgramiv(nativeEdgeProgram, O2GL_LINK_STATUS, &status);
    if (!status)
        return 0;
    nativeEdgeUniforms[0] = gl->GetUniformLocation(nativeEdgeProgram, "origin");
    nativeEdgeUniforms[1] = gl->GetUniformLocation(nativeEdgeProgram, "size");
    vs = compile(gl, O2GL_VERTEX_SHADER, solidVertex);
    fs = vs != 0 ? compile(gl, O2GL_FRAGMENT_SHADER, solidFragment) : 0;
    if (fs == 0)
        return 0;
    nativeSolidProgram = gl->CreateProgram();
    gl->AttachShader(nativeSolidProgram, vs);
    gl->AttachShader(nativeSolidProgram, fs);
    gl->LinkProgram(nativeSolidProgram);
    gl->GetProgramiv(nativeSolidProgram, O2GL_LINK_STATUS, &status);
    if (!status)
        return 0;
    nativeSolidUniforms[0] = gl->GetUniformLocation(nativeSolidProgram, "rect");
    nativeSolidUniforms[1] = gl->GetUniformLocation(nativeSolidProgram, "size");
    nativeSolidUniforms[2] = gl->GetUniformLocation(nativeSolidProgram, "color");
    if (nativeVertexBuffer == 0)
        gl->GenBuffers(1, &nativeVertexBuffer);
    return 1;
}

// the multisample targets and the texture the resolve lands in, big enough for the box, replaced when a bigger box comes
static int ensureNativeTargets(const struct O2GLESFunctions *gl, int width, int height)
{
    int maxSamples = 0, w, h;

    if (nativeFailed)
        return 0;
    if (nativeMSAAFramebuffer != 0 && width <= nativeWidth && height <= nativeHeight)
        return 1;
    gl->GetIntegerv(O2GL_MAX_SAMPLES, &maxSamples);
    nativeSamples = maxSamples >= 8 ? 8 : maxSamples >= 4 ? 4 : 0;
    if (nativeSamples == 0) {
        nativeFailed = 1;
        return 0;
    }
    w = MAX(width, nativeWidth);
    h = MAX(height, nativeHeight);
    if (nativeMSAAFramebuffer != 0) {
        gl->DeleteFramebuffers(1, &nativeMSAAFramebuffer);
        gl->DeleteRenderbuffers(1, &nativeColorRB);
        gl->DeleteRenderbuffers(1, &nativeStencilRB);
        gl->DeleteFramebuffers(1, &nativeResolveFramebuffer);
        gl->DeleteTextures(1, &nativeResolveTexture);
    }
    gl->GetError();
    gl->GenRenderbuffers(1, &nativeColorRB);
    gl->BindRenderbuffer(O2GL_RENDERBUFFER, nativeColorRB);
    gl->RenderbufferStorageMultisample(O2GL_RENDERBUFFER, nativeSamples, O2GL_RGBA8, w, h);
    gl->GenRenderbuffers(1, &nativeStencilRB);
    gl->BindRenderbuffer(O2GL_RENDERBUFFER, nativeStencilRB);
    gl->RenderbufferStorageMultisample(O2GL_RENDERBUFFER, nativeSamples, O2GL_DEPTH24_STENCIL8, w, h);
    gl->GenFramebuffers(1, &nativeMSAAFramebuffer);
    gl->BindFramebuffer(O2GL_FRAMEBUFFER, nativeMSAAFramebuffer);
    gl->FramebufferRenderbuffer(O2GL_FRAMEBUFFER, O2GL_COLOR_ATTACHMENT0, O2GL_RENDERBUFFER, nativeColorRB);
    gl->FramebufferRenderbuffer(O2GL_FRAMEBUFFER, O2GL_DEPTH_STENCIL_ATTACHMENT, O2GL_RENDERBUFFER, nativeStencilRB);
    gl->GenTextures(1, &nativeResolveTexture);
    gl->BindTexture(O2GL_TEXTURE_2D, nativeResolveTexture);
    gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MIN_FILTER, 0x2601);
    gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MAG_FILTER, 0x2601);
    gl->TexParameteri(O2GL_TEXTURE_2D, 0x2802, 0x812F);
    gl->TexParameteri(O2GL_TEXTURE_2D, 0x2803, 0x812F);
    gl->TexImage2D(O2GL_TEXTURE_2D, 0, O2GL_RGBA8, w, h, 0, 0x1908, O2GL_UNSIGNED_BYTE, NULL);
    gl->GenFramebuffers(1, &nativeResolveFramebuffer);
    gl->BindFramebuffer(O2GL_FRAMEBUFFER, nativeResolveFramebuffer);
    gl->FramebufferTexture2D(O2GL_FRAMEBUFFER, O2GL_COLOR_ATTACHMENT0, O2GL_TEXTURE_2D, nativeResolveTexture, 0);
    if (gl->GetError() != 0 || gl->CheckFramebufferStatus(O2GL_FRAMEBUFFER) != O2GL_FRAMEBUFFER_COMPLETE) {
        nativeFailed = 1;
        return 0;
    }
    gl->BindFramebuffer(O2GL_FRAMEBUFFER, nativeMSAAFramebuffer);
    if (gl->CheckFramebufferStatus(O2GL_FRAMEBUFFER) != O2GL_FRAMEBUFFER_COMPLETE) {
        nativeFailed = 1;
        return 0;
    }
    nativeWidth = w;
    nativeHeight = h;
    return 1;
}

typedef struct {
    int rule;
    float *edges;
    int count;
    uint32_t colour;
} NativeBatch;

-(BOOL)gpuDrawPathNative:(O2PathDrawingMode)mode {
   static int off=-1,forced=-1;
   const struct O2GLESFunctions *gl;
   O2GState *gState=O2ContextCurrentGState(self);
   O2Rect box;
   long left,top,right,bottom;
   int width,height,i;
   __block int batchCount=0;
   NativeBatch batchStorage[2];
   NativeBatch *batches=batchStorage;

   if(off<0){
    const char *renderer=O2GLESDeviceDescription();

    off=getenv("PD_O2_NO_NATIVE_PATH")!=NULL;
    forced=getenv("PD_O2_NATIVE_PATH")!=NULL;
    // multisampling on a CPU renderer or through virgl costs more than the scratch path, unless asked for
    if(!forced && (strstr(renderer,"llvmpipe")!=NULL || strstr(renderer,"virgl")!=NULL || strstr(renderer,"softpipe")!=NULL || strstr(renderer,"swrast")!=NULL))
     off=1;
    // On Ada, Zink over NVK can drop coverage in the multisampled stencil path.
    // Use the CPU rasterized coverage that gpuDrawPath composites into the same GPU backing store.
    if(!forced && strstr(renderer,"(NVK AD")!=NULL)
     off=1;
   }
   if(exactBlend<0)
    exactBlend=getenv("PD_O2_EXACT")!=NULL;
   if(off || exactBlend || nativeFailed || _device==NULL || _clipContext!=nil || [_layerStack count]>0 || [self gpuForbidden] || gState->_blendMode!=kO2BlendModeNormal || !gState->_shouldAntialias)
    return NO;
   if(mode!=kO2PathStroke && O2ColorGetPattern(gState->_fillColor)!=NULL)
    return NO;
   if(mode>=kO2PathStroke && (O2ColorGetPattern(gState->_strokeColor)!=NULL || gState->_lineWidth<=0))
    return NO;
   box=[self deviceBoundsOfPathStroked:mode>=kO2PathStroke];
   left=MAX((long)floor(box.origin.x),MAX(0,_vpx));
   top=MAX((long)floor(box.origin.y),MAX(0,_vpy));
   right=MIN((long)ceil(box.origin.x+box.size.width),MIN((long)surfaceWidth(self),(long)_vpx+_vpwidth));
   bottom=MIN((long)ceil(box.origin.y+box.size.height),MIN((long)surfaceHeight(self),(long)_vpy+_vpheight));
   if(right<=left || bottom<=top)
    return NO;
   width=(int)(right-left);
   height=(int)(bottom-top);
   if(width>4096 || height>4096)
    return NO;
   if(getenv("PD_O2_NATIVE_MAX")!=NULL && width>atoi(getenv("PD_O2_NATIVE_MAX")))
    return NO;
   if(!O2GLESDeviceMakeCurrent(_device))
    return NO;
   gl=O2GLESDeviceFunctions(_device);
   if(!buildScaledProgram(gl) || !buildNativePrograms(gl) || !ensureNativeTargets(gl,width,height))
    return NO;

   // the CPU tessellates, the edges come here instead of the rasteriser
   _edgeSink=^(int rule,const float *edges,int count){
    if(batchCount<2 && count>0){
     O2argb8u pixel;
     O2Paint *paint=self->_paint;

     memset(&pixel,0,sizeof(pixel));
     if(paint!=nil)
      O2PaintReadSpan_argb8u_PRE(paint,0,0,&pixel,1);
     batches[batchCount].rule=rule;
     batches[batchCount].edges=malloc((size_t)count*5*sizeof(float));
     memcpy(batches[batchCount].edges,edges,(size_t)count*5*sizeof(float));
     batches[batchCount].count=count;
     batches[batchCount].colour=pixel.r|(pixel.g<<8)|(pixel.b<<16)|((uint32_t)pixel.a<<24);
     batchCount++;
    }
   };
   [super drawPath:mode];
   _edgeSink=NULL;
   if(getenv("PD_O2_TRACE_NATIVE")!=NULL)
    fprintf(stderr,"native path: mode %d box %ld,%ld-%ld,%ld batches %d vp %d,%d %dx%d surface %dx%d\n",(int)mode,left,top,right,bottom,batchCount,_vpx,_vpy,_vpwidth,_vpheight,surfaceWidth(self),surfaceHeight(self));

   [self gpuWillDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   for(i=0;i<batchCount;i++){
    NativeBatch *batch=&batches[i];
    float *vertices=malloc((size_t)batch->count*6*2*sizeof(float));
    int n=0,e;
    float colour[4]={(batch->colour&0xFF)/255.0f,((batch->colour>>8)&0xFF)/255.0f,((batch->colour>>16)&0xFF)/255.0f,(batch->colour>>24)/255.0f};

    for(e=0;e<batch->count;e++){
     const float *edge=batch->edges+e*5;
     // on the GPU's subpixel grid, so the quads of neighbouring edges meet exactly
     float ax=roundf(edge[0]*256.0f)/256.0f,ay=roundf(edge[1]*256.0f)/256.0f,bx=roundf(edge[2]*256.0f)/256.0f,by=roundf(edge[3]*256.0f)/256.0f,reach=MAX((float)right,MAX(ax,bx));
     float v[6][2];

     if(MIN(ax,bx)>=right || ay==by)
      continue;
     // the quad from the edge out to the right, two triangles, wound by the edge's direction
     if(edge[4]>0){
      float t[6][2]={{ax,ay},{bx,by},{reach,by},{ax,ay},{reach,by},{reach,ay}};

      memcpy(v,t,sizeof(t));
     }
     else {
      float t[6][2]={{bx,by},{ax,ay},{reach,by},{ax,ay},{reach,ay},{reach,by}};

      memcpy(v,t,sizeof(t));
     }
     memcpy(vertices+n*2,v,sizeof(v));
     n+=6;
    }
    gl->BindFramebuffer(O2GL_FRAMEBUFFER,nativeMSAAFramebuffer);
    gl->Viewport(0,0,width,height);
    gl->Disable(O2GL_SCISSOR_TEST);
    gl->ColorMask(1,1,1,1);
    gl->ClearColor(0,0,0,0);
    gl->ClearStencil(0);
    gl->Clear(O2GL_COLOR_BUFFER_BIT|O2GL_STENCIL_BUFFER_BIT);
    if(n>0){
     gl->ColorMask(0,0,0,0);
     gl->Enable(O2GL_STENCIL_TEST);
     gl->StencilFunc(O2GL_ALWAYS,0,0xFF);
     if(batch->rule==1)
      gl->StencilOp(O2GL_KEEP,O2GL_KEEP,O2GL_INVERT);
     else {
      gl->StencilOpSeparate(O2GL_FRONT,O2GL_KEEP,O2GL_KEEP,O2GL_INCR_WRAP);
      gl->StencilOpSeparate(O2GL_BACK,O2GL_KEEP,O2GL_KEEP,O2GL_DECR_WRAP);
     }
     gl->UseProgram(nativeEdgeProgram);
     gl->Uniform2f(nativeEdgeUniforms[0],(float)left,(float)top);
     gl->Uniform2f(nativeEdgeUniforms[1],(float)width,(float)height);
     gl->BindBuffer(O2GL_ARRAY_BUFFER,nativeVertexBuffer);
     gl->BufferData(O2GL_ARRAY_BUFFER,(long)n*2*sizeof(float),vertices,O2GL_STREAM_DRAW);
     gl->VertexAttribPointer(0,2,O2GL_FLOAT,0,2*sizeof(float),(const void *)0);
     gl->EnableVertexAttribArray(0);
     gl->DrawArrays(O2GL_TRIANGLES,0,n);
     gl->DisableVertexAttribArray(0);
     gl->BindBuffer(O2GL_ARRAY_BUFFER,0);
     // the cover pass paints the colour where the winding is not zero
     gl->ColorMask(1,1,1,1);
     gl->StencilFunc(O2GL_NOTEQUAL,0,0xFF);
     gl->StencilOp(O2GL_KEEP,O2GL_KEEP,O2GL_KEEP);
     gl->UseProgram(nativeSolidProgram);
     gl->Uniform4f(nativeSolidUniforms[0],0,0,(float)width,(float)height);
     gl->Uniform2f(nativeSolidUniforms[1],(float)width,(float)height);
     gl->Uniform4f(nativeSolidUniforms[2],colour[0],colour[1],colour[2],colour[3]);
     gl->DrawArrays(O2GL_TRIANGLE_STRIP,0,4);
     gl->Disable(O2GL_STENCIL_TEST);
    }
    // the resolve is the coverage-weighted colour, over the window like a scratch
    gl->BindFramebuffer(O2GL_READ_FRAMEBUFFER,nativeMSAAFramebuffer);
    gl->BindFramebuffer(O2GL_DRAW_FRAMEBUFFER,nativeResolveFramebuffer);
    gl->BlitFramebuffer(0,0,width,height,0,0,width,height,O2GL_COLOR_BUFFER_BIT,O2GL_NEAREST);
    gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
    gl->Viewport(0,0,surfaceWidth(self),surfaceHeight(self));
    gl->ActiveTexture(O2GL_TEXTURE0);
    gl->BindTexture(O2GL_TEXTURE_2D,nativeResolveTexture);
    gl->UseProgram(scaledProgram);
    gl->Uniform1i(scaledUniforms[2],0);
    gl->Uniform4f(scaledUniforms[3],1,(float)left,1,(float)top);
    gl->Uniform4f(scaledUniforms[4],(float)left,(float)top,(float)right,(float)bottom);
    gl->Uniform2f(scaledUniforms[5],(float)nativeWidth,(float)nativeHeight);
    gl->Uniform2f(scaledUniforms[1],(float)surfaceWidth(self),(float)surfaceHeight(self));
    gl->Uniform4f(scaledUniforms[0],(float)left,(float)top,(float)right,(float)bottom);
    gl->Enable(O2GL_BLEND);
    gl->BlendFunc(O2GL_ONE,O2GL_ONE_MINUS_SRC_ALPHA);
    gl->DrawArrays(O2GL_TRIANGLE_STRIP,0,4);
    gl->Disable(O2GL_BLEND);
    gl->UseProgram(0);
    free(vertices);
    free(batch->edges);
   }
   [self gpuDidDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   return YES;
}

// the pixels a CPU op drew into a transparent scratch, composited on the GPU: the texture that carries them grows with the biggest op
static unsigned opTexture;
static int opWidth, opHeight;

-(BOOL)gpuDrawPath:(O2PathDrawingMode)mode {
   static int gpuOff=-1;
   const struct O2GLESFunctions *gl;
   O2GState *gState=O2ContextCurrentGState(self);
   O2Rect box;
   long left,top,right,bottom;
   O2Surface *scratch;
   int width,height;

   if(gpuOff<0)
    gpuOff=getenv("PD_O2_NO_GPU_PATH")!=NULL;
   if(exactBlend<0)
    exactBlend=getenv("PD_O2_EXACT")!=NULL;
   if(gpuOff || exactBlend || _device==NULL || _clipContext!=nil || [_layerStack count]>0 || [self gpuForbidden] || gState->_blendMode!=kO2BlendModeNormal)
    return NO;
   box=[self deviceBoundsOfPathStroked:mode>=kO2PathStroke];
   left=MAX((long)floor(box.origin.x),MAX(0,_vpx));
   top=MAX((long)floor(box.origin.y),MAX(0,_vpy));
   right=MIN((long)ceil(box.origin.x+box.size.width),MIN((long)surfaceWidth(self),(long)_vpx+_vpwidth));
   bottom=MIN((long)ceil(box.origin.y+box.size.height),MIN((long)surfaceHeight(self),(long)_vpy+_vpheight));
   if(right<=left || bottom<=top){
    // nothing of it can show, the path is still used up
    O2PathReset(_path);
    return YES;
   }
   width=(int)(right-left);
   height=(int)(bottom-top);
   if((long)width*height>4*1024*1024)
    return NO;
   if(!O2GLESDeviceMakeCurrent(_device))
    return NO;
   gl=O2GLESDeviceFunctions(_device);
   if(!buildScaledProgram(gl))
    return NO;
   if(opTexture==0 || width>opWidth || height>opHeight){
    int w=MAX(width,opWidth),h=MAX(height,opHeight);

    // a bigger texture replaces the old one
    if(opTexture!=0)
     gl->DeleteTextures(1,&opTexture);
    gl->GetError();
    gl->GenTextures(1,&opTexture);
    gl->BindTexture(O2GL_TEXTURE_2D,opTexture);
    gl->TexParameteri(O2GL_TEXTURE_2D,O2GL_TEXTURE_MIN_FILTER,0x2601);
    gl->TexParameteri(O2GL_TEXTURE_2D,O2GL_TEXTURE_MAG_FILTER,0x2601);
    gl->TexParameteri(O2GL_TEXTURE_2D,0x2802,0x812F);
    gl->TexParameteri(O2GL_TEXTURE_2D,0x2803,0x812F);
    gl->TexImage2D(O2GL_TEXTURE_2D,0,O2GL_BGRA_EXT,w,h,0,O2GL_BGRA_EXT,O2GL_UNSIGNED_BYTE,NULL);
    if(gl->GetError()!=0){
     gl->DeleteTextures(1,&opTexture);
     opTexture=0;
     opWidth=opHeight=0;
     return NO;
    }
    opWidth=w;
    opHeight=h;
   }
   scratch=[self renderScratchX:(int)left y:(int)top width:width height:height block:^{ [super drawPath:mode]; }];
   [self gpuWillDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   {
    size_t stride=O2ImageGetBytesPerRow((O2ImageRef)scratch);

    gl->ActiveTexture(O2GL_TEXTURE0);
    gl->BindTexture(O2GL_TEXTURE_2D,opTexture);
    gl->PixelStorei(O2GL_UNPACK_ALIGNMENT,4);
    gl->PixelStorei(O2GL_UNPACK_ROW_LENGTH,(int)(stride/4));
    gl->TexSubImage2D(O2GL_TEXTURE_2D,0,0,0,width,height,O2GL_BGRA_EXT,O2GL_UNSIGNED_BYTE,[scratch pixelBytes]);
    gl->PixelStorei(O2GL_UNPACK_ROW_LENGTH,0);
    uploadedBytes+=(size_t)width*height*4;
   }
   gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
   gl->Viewport(0,0,surfaceWidth(self),surfaceHeight(self));
   gl->UseProgram(scaledProgram);
   gl->Uniform1i(scaledUniforms[2],0);
   gl->Uniform4f(scaledUniforms[3],1,(float)left,1,(float)top);
   gl->Uniform4f(scaledUniforms[4],(float)left,(float)top,(float)right,(float)bottom);
   gl->Uniform2f(scaledUniforms[5],(float)opWidth,(float)opHeight);
   gl->Uniform2f(scaledUniforms[1],(float)surfaceWidth(self),(float)surfaceHeight(self));
   gl->Uniform4f(scaledUniforms[0],(float)left,(float)top,(float)right,(float)bottom);
   gl->Enable(O2GL_BLEND);
   gl->BlendFunc(O2GL_ONE,O2GL_ONE_MINUS_SRC_ALPHA);
   gl->DrawArrays(O2GL_TRIANGLE_STRIP,0,4);
   gl->Disable(O2GL_BLEND);
   gl->UseProgram(0);
   [self gpuDidDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   [scratch release];
   return YES;
}

-(BOOL)gpuDrawImageScaled:(O2Image *)image transform:(O2AffineTransform)t {
   const struct O2GLESFunctions *gl;
   O2Float w=overrideTexture?overrideWidth:(O2Float)O2ImageGetWidth(image),h=overrideTexture?overrideHeight:(O2Float)O2ImageGetHeight(image);
   O2Point c0=O2PointApplyAffineTransform(O2PointMake(0,0),t),c1=O2PointApplyAffineTransform(O2PointMake(w,h),t);
   double bx0=MIN(c0.x,c1.x),by0=MIN(c0.y,c1.y),bx1=MAX(c0.x,c1.x),by1=MAX(c0.y,c1.y);
   long left=MAX((long)floor(bx0),MAX(0,_vpx)),top=MAX((long)floor(by0),MAX(0,_vpy));
   long right=MIN((long)ceil(bx1),MIN((long)surfaceWidth(self),(long)_vpx+_vpwidth)),bottom=MIN((long)ceil(by1),MIN((long)surfaceHeight(self),(long)_vpy+_vpheight));
   unsigned texture;

   if(right<=left || bottom<=top)
    return YES;
   if(!O2GLESDeviceMakeCurrent(_device))
    return NO;
   gl=O2GLESDeviceFunctions(_device);
   if(!buildScaledProgram(gl))
    return NO;
   if((texture=imageTexture(gl,image))==0)
    return NO;
   [self gpuWillDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
   gl->Viewport(0,0,surfaceWidth(self),surfaceHeight(self));
   gl->ActiveTexture(O2GL_TEXTURE0);
   gl->BindTexture(O2GL_TEXTURE_2D,texture);
   gl->UseProgram(scaledProgram);
   gl->Uniform1i(scaledUniforms[2],0);
   gl->Uniform4f(scaledUniforms[3],(float)t.a,(float)t.tx,(float)t.d,(float)t.ty);
   gl->Uniform4f(scaledUniforms[4],(float)bx0,(float)by0,(float)bx1,(float)by1);
   gl->Uniform2f(scaledUniforms[5],(float)w,(float)h);
   gl->Uniform2f(scaledUniforms[1],(float)surfaceWidth(self),(float)surfaceHeight(self));
   gl->Uniform4f(scaledUniforms[0],(float)left,(float)top,(float)right,(float)bottom);
   gl->Enable(O2GL_BLEND);
   gl->BlendFunc(O2GL_ONE,O2GL_ONE_MINUS_SRC_ALPHA);
   gl->DrawArrays(O2GL_TRIANGLE_STRIP,0,4);
   gl->Disable(O2GL_BLEND);
   gl->UseProgram(0);
   [self gpuDidDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   return YES;
}

// an image drawn one to one at whole pixels, over what is there with plain alpha: the CPU's integer blend per pixel
-(BOOL)gpuDrawImage:(O2Image *)image inRect:(O2Rect)rect {
   static int gpuOff=-1;
   const struct O2GLESFunctions *gl;
   O2GState *gState=O2ContextCurrentGState(self);
   O2AffineTransform ctm=gState->_deviceSpaceTransform,t;
   O2Float w=overrideTexture?overrideWidth:(O2Float)O2ImageGetWidth(image),h=overrideTexture?overrideHeight:(O2Float)O2ImageGetHeight(image);
   O2Point c0,c1;
   long x0,y0,x1,y1,left,top,right,bottom;
   unsigned texture;
   int sx,sy,ox,oy;

   if(gpuOff<0)
    gpuOff=getenv("PD_O2_NO_GPU_IMAGE")!=NULL;
   if(gpuOff || _device==NULL || (overrideTexture==0 && O2ImageGetMask(image)!=NULL) || _clipContext!=nil || [_layerStack count]>0 || [self gpuForbidden])
    return NO;
   if(gState->_alpha!=1 || gState->_blendMode!=kO2BlendModeNormal || w<=0 || h<=0)
    return NO;

   // image pixel to surface pixel, the transform the CPU draws with
   t=O2AffineTransformMakeTranslation(rect.origin.x,rect.origin.y);
   t=O2AffineTransformScale(t,rect.size.width/w,rect.size.height/h);
   t=O2AffineTransformConcat(t,ctm);
   {
    O2AffineTransform i2u=O2AffineTransformMakeTranslation(0,h);

    i2u=O2AffineTransformScale(i2u,1,-1);
    t=O2AffineTransformConcat(i2u,t);
   }
   if(exactBlend<0)
    exactBlend=getenv("PD_O2_EXACT")!=NULL;
   // without the exact mode any scale and mirroring goes through the GPU's own sampling and blending
   if(!exactBlend && t.b==0 && t.c==0 && t.a!=0 && t.d!=0)
    return [self gpuDrawImageScaled:image transform:t];
   if(t.b!=0 || t.c!=0 || fabs(fabs(t.a)-1)>1e-9 || fabs(fabs(t.d)-1)>1e-9)
    return NO;
   c0=O2PointApplyAffineTransform(O2PointMake(0,0),t);
   c1=O2PointApplyAffineTransform(O2PointMake(w,h),t);
   if(fabs(c0.x-round(c0.x))>1e-6 || fabs(c0.y-round(c0.y))>1e-6 || fabs(c1.x-round(c1.x))>1e-6 || fabs(c1.y-round(c1.y))>1e-6)
    return NO;
   x0=lround(MIN(c0.x,c1.x));
   x1=lround(MAX(c0.x,c1.x));
   y0=lround(MIN(c0.y,c1.y));
   y1=lround(MAX(c0.y,c1.y));
   // the image pixel under surface pixel p: p-translation, or mirrored
   sx=t.a>0?1:-1;
   sy=t.d>0?1:-1;
   ox=t.a>0?(int)lround(-t.tx):(int)lround(t.tx)-1;
   oy=t.d>0?(int)lround(-t.ty):(int)lround(t.ty)-1;
   left=MAX(x0,MAX(0,_vpx));
   top=MAX(y0,MAX(0,_vpy));
   right=MIN(x1,MIN((long)surfaceWidth(self),(long)_vpx+_vpwidth));
   bottom=MIN(y1,MIN((long)surfaceHeight(self),(long)_vpy+_vpheight));
   if(right<=left || bottom<=top)
    return YES;

   if(!O2GLESDeviceMakeCurrent(_device))
    return NO;
   gl=O2GLESDeviceFunctions(_device);
   if(!buildImageProgram(gl) || !ensureScratch(self))
    return NO;
   if((texture=imageTexture(gl,image))==0)
    return NO;
   [self gpuWillDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
   gl->Viewport(0,0,surfaceWidth(self),surfaceHeight(self));
   gl->ActiveTexture(O2GL_TEXTURE0);
   gl->BindTexture(O2GL_TEXTURE_2D,_scratch);
   gl->CopyTexSubImage2D(O2GL_TEXTURE_2D,0,(int)left,(int)top,(int)left,(int)top,(int)(right-left),(int)(bottom-top));
   gl->ActiveTexture(O2GL_TEXTURE0+1);
   gl->BindTexture(O2GL_TEXTURE_2D,texture);
   gl->UseProgram(imageProgram);
   gl->Uniform1i(imageUniforms[2],0);
   gl->Uniform1i(imageUniforms[3],1);
   gl->Uniform4i(imageUniforms[4],sx,ox,sy,oy);
   gl->Uniform2f(imageUniforms[1],(float)surfaceWidth(self),(float)surfaceHeight(self));
   gl->Uniform4f(imageUniforms[0],(float)left,(float)top,(float)right,(float)bottom);
   gl->DrawArrays(O2GL_TRIANGLE_STRIP,0,4);
   gl->UseProgram(0);
   gl->ActiveTexture(O2GL_TEXTURE0);
   [self gpuDidDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   return YES;
}

// glyph masks live in one R8 atlas, a run of glyphs is drawn at once and blends with the CPU's coverage arithmetic
#define ATLAS_SIZE 2048
#define ATLAS_SLOTS 8192
#define GROUP_MAX 2048

typedef struct {
    void *face;
    long size;
    unsigned glyph;
    int phase;
    int x, y, w, h;
    int used;
    unsigned char *mask;
} AtlasSlot;

static int drawingGroup;
static AtlasSlot atlasSlots[ATLAS_SLOTS];
static unsigned atlasTexture;
static int atlasX, atlasY, atlasRow;
static unsigned glyphProgram, glyphBuffer;
static int glyphUniforms[4];
static int glyphProgramFailed;
static unsigned glyphFastProgram;
static int glyphFastUniforms[2];
static int glyphFastFailed;
// PD_O2_EXACT=1: every blend reads the destination and does the CPU's integer arithmetic, otherwise the GPU's own blending
static int exactBlend = -1;

// the quads of the glyphs waiting for their draw, all one colour and clip, none overlapping another
static struct {
    O2Context_gles *owner;
    uint32_t colour;
    int clip[4];
    int count;
    int bounds[4];
    int rects[GROUP_MAX][4];
    AtlasSlot *slots[GROUP_MAX];
    float vertices[GROUP_MAX * 6 * 8];
} group;

static int buildGlyphProgram(const struct O2GLESFunctions *gl)
{
    static const char *vertex =
        "#version 300 es\n"
        "layout(location = 0) in vec2 pos;\n"
        "layout(location = 1) in vec2 uv;\n"
        "uniform vec2 size;\n"
        "out vec2 v_uv;\n"
        "void main() {\n"
        "  gl_Position = vec4(pos / size * 2.0 - 1.0, 0.0, 1.0);\n"
        "  v_uv = uv;\n"
        "}\n";
    static const char *fragment =
        "#version 300 es\n"
        "precision highp float;\n"
        "precision highp int;\n"
        "uniform highp sampler2D dst;\n"
        "uniform highp sampler2D atlas;\n"
        "uniform uvec4 src;\n"
        "in vec2 v_uv;\n"
        "out vec4 color;\n"
        "void main() {\n"
        "  uint c = uint(texelFetch(atlas, ivec2(floor(v_uv)), 0).r * 255.0 + 0.5);\n"
        "  if (c == 0u)\n"
        "    discard;\n"
        "  uint cov = c + (c >> 7u);\n"
        "  uvec4 d = uvec4(texelFetch(dst, ivec2(gl_FragCoord.xy), 0) * 255.0 + 0.5);\n"
        "  uvec4 r = (src * cov) >> 8u;\n"
        "  uint inv = 256u - (r.a + (r.a >> 7u));\n"
        "  uvec4 o = min(r + ((d * inv) >> 8u), uvec4(255u));\n"
        "  color = vec4(o) / 255.0;\n"
        "}\n";
    unsigned vs, fs;
    int status = 0;

    if (glyphProgram != 0)
        return 1;
    if (glyphProgramFailed)
        return 0;
    vs = compile(gl, O2GL_VERTEX_SHADER, vertex);
    fs = vs != 0 ? compile(gl, O2GL_FRAGMENT_SHADER, fragment) : 0;
    if (fs == 0) {
        glyphProgramFailed = 1;
        return 0;
    }
    glyphProgram = gl->CreateProgram();
    gl->AttachShader(glyphProgram, vs);
    gl->AttachShader(glyphProgram, fs);
    gl->LinkProgram(glyphProgram);
    gl->GetProgramiv(glyphProgram, O2GL_LINK_STATUS, &status);
    if (!status) {
        glyphProgram = 0;
        glyphProgramFailed = 1;
        return 0;
    }
    glyphUniforms[0] = gl->GetUniformLocation(glyphProgram, "size");
    glyphUniforms[1] = gl->GetUniformLocation(glyphProgram, "dst");
    glyphUniforms[2] = gl->GetUniformLocation(glyphProgram, "atlas");
    glyphUniforms[3] = gl->GetUniformLocation(glyphProgram, "src");
    return 1;
}

static int buildGlyphFastProgram(const struct O2GLESFunctions *gl)
{
    static const char *vertex =
        "#version 300 es\n"
        "layout(location = 0) in vec2 pos;\n"
        "layout(location = 1) in vec2 uv;\n"
        "layout(location = 2) in vec4 col;\n"
        "uniform vec2 size;\n"
        "out vec2 v_uv;\n"
        "flat out vec4 v_col;\n"
        "void main() {\n"
        "  gl_Position = vec4(pos / size * 2.0 - 1.0, 0.0, 1.0);\n"
        "  v_uv = uv;\n"
        "  v_col = col;\n"
        "}\n";
    static const char *fragment =
        "#version 300 es\n"
        "precision highp float;\n"
        "precision highp int;\n"
        "uniform highp sampler2D atlas;\n"
        "in vec2 v_uv;\n"
        "flat in vec4 v_col;\n"
        "out vec4 color;\n"
        "void main() {\n"
        "  uint c = uint(texelFetch(atlas, ivec2(floor(v_uv)), 0).r * 255.0 + 0.5);\n"
        "  if (c == 0u)\n"
        "    discard;\n"
        "  uint cov = c + (c >> 7u);\n"
        "  uvec4 r = (uvec4(v_col + 0.5) * cov) >> 8u;\n"
        "  color = vec4(r) / 255.0;\n"
        "}\n";
    unsigned vs, fs;
    int status = 0;

    if (glyphFastProgram != 0)
        return 1;
    if (glyphFastFailed)
        return 0;
    vs = compile(gl, O2GL_VERTEX_SHADER, vertex);
    fs = vs != 0 ? compile(gl, O2GL_FRAGMENT_SHADER, fragment) : 0;
    if (fs == 0) {
        glyphFastFailed = 1;
        return 0;
    }
    glyphFastProgram = gl->CreateProgram();
    gl->AttachShader(glyphFastProgram, vs);
    gl->AttachShader(glyphFastProgram, fs);
    gl->LinkProgram(glyphFastProgram);
    gl->GetProgramiv(glyphFastProgram, O2GL_LINK_STATUS, &status);
    if (!status) {
        glyphFastProgram = 0;
        glyphFastFailed = 1;
        return 0;
    }
    glyphFastUniforms[0] = gl->GetUniformLocation(glyphFastProgram, "size");
    glyphFastUniforms[1] = gl->GetUniformLocation(glyphFastProgram, "atlas");
    return 1;
}

static int ensureAtlas(const struct O2GLESFunctions *gl)
{
    if (atlasTexture != 0)
        return 1;
    gl->GetError();
    gl->GenTextures(1, &atlasTexture);
    gl->BindTexture(O2GL_TEXTURE_2D, atlasTexture);
    gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MIN_FILTER, O2GL_NEAREST);
    gl->TexParameteri(O2GL_TEXTURE_2D, O2GL_TEXTURE_MAG_FILTER, O2GL_NEAREST);
    gl->PixelStorei(O2GL_UNPACK_ALIGNMENT, 1);
    gl->TexImage2D(O2GL_TEXTURE_2D, 0, O2GL_R8, ATLAS_SIZE, ATLAS_SIZE, 0, O2GL_RED, O2GL_UNSIGNED_BYTE, NULL);
    if (gl->GetError() != 0) {
        gl->DeleteTextures(1, &atlasTexture);
        atlasTexture = 0;
        return 0;
    }
    if (glyphBuffer == 0)
        gl->GenBuffers(1, &glyphBuffer);
    return 1;
}

// where a glyph is in the atlas, adding it when it is new, NULL when it does not fit
static AtlasSlot *atlasGlyph(const struct O2GLESFunctions *gl, void *face, long size, unsigned glyph, int phase, const unsigned char *buffer, int width, int rows, int pitch, int *reset)
{
    unsigned hash = (unsigned)(((uintptr_t)face >> 4) * 31 + size * 17 + glyph * 2654435761u + phase * 7);
    AtlasSlot *slot = NULL;

    *reset = 0;
    for (int probe = 0; probe < ATLAS_SLOTS; probe++) {
        AtlasSlot *candidate = &atlasSlots[(hash + probe) % ATLAS_SLOTS];

        if (candidate->used && candidate->face == face && candidate->size == size && candidate->glyph == glyph && candidate->phase == phase)
            return candidate;
        if (!candidate->used) {
            slot = candidate;
            break;
        }
    }
    if (width > 256 || rows > 256)
        return NULL;
    // a shelf at a time, a full atlas starts over (the caller draws what is pending first)
    if (slot == NULL || atlasX + width > ATLAS_SIZE) {
        if (slot != NULL && atlasY + atlasRow + rows <= ATLAS_SIZE) {
            atlasY += atlasRow;
            atlasX = 0;
            atlasRow = 0;
        } else {
            *reset = 1;
            return NULL;
        }
    }
    if (atlasY + rows > ATLAS_SIZE) {
        *reset = 1;
        return NULL;
    }
    slot->used = 1;
    slot->face = face;
    slot->size = size;
    slot->glyph = glyph;
    slot->phase = phase;
    slot->x = atlasX;
    slot->y = atlasY;
    slot->w = width;
    slot->h = rows;
    // a packed copy for telling whether two glyphs touch the same pixel
    slot->mask = malloc((size_t)width * rows);
    if (slot->mask != NULL)
        for (int row = 0; row < rows; row++)
            memcpy(slot->mask + (size_t)row * width, buffer + (size_t)row * pitch, width);
    gl->BindTexture(O2GL_TEXTURE_2D, atlasTexture);
    gl->PixelStorei(O2GL_UNPACK_ALIGNMENT, 1);
    gl->PixelStorei(O2GL_UNPACK_ROW_LENGTH, pitch);
    gl->TexSubImage2D(O2GL_TEXTURE_2D, 0, atlasX, atlasY, width, rows, O2GL_RED, O2GL_UNSIGNED_BYTE, buffer);
    gl->PixelStorei(O2GL_UNPACK_ROW_LENGTH, 0);
    atlasX += width;
    if (rows > atlasRow)
        atlasRow = rows;
    uploadedBytes += (size_t)width * rows;
    return slot;
}

static void atlasReset(void)
{
    for (int i = 0; i < ATLAS_SLOTS; i++)
        free(atlasSlots[i].mask);
    memset(atlasSlots, 0, sizeof(atlasSlots));
    atlasX = atlasY = atlasRow = 0;
}

// a face that goes may be followed by another at its address: its glyphs leave the atlas (all of them, the atlas is a cache)
void O2GLESAtlasForgetFace(void *face)
{
    for (int i = 0; i < ATLAS_SLOTS; i++)
        if (atlasSlots[i].used && atlasSlots[i].face == face) {
            finishGlyphs();
            atlasReset();
            return;
        }
}

// draws the pending glyph quads, nothing else may touch the surface before this
static void drawGlyphGroup(void)
{
    O2Context_gles *self = group.owner;
    const struct O2GLESFunctions *gl;
    int x0, y0, x1, y1;

    if (self == nil || group.count == 0) {
        group.count = 0;
        return;
    }
    drawingGroup = 1;
    gl = O2GLESDeviceFunctions(self->_device);
    x0 = MAX(group.bounds[0], group.clip[0]);
    y0 = MAX(group.bounds[1], group.clip[1]);
    x1 = MIN(group.bounds[2], group.clip[2]);
    y1 = MIN(group.bounds[3], group.clip[3]);
    if (x1 > x0 && y1 > y0 && O2GLESDeviceMakeCurrent(self->_device)) {
        [self gpuWillDrawInX:x0 y:y0 x1:x1 y1:y1];
        gl->BindFramebuffer(O2GL_FRAMEBUFFER, self->_framebuffer);
        gl->Viewport(0, 0, surfaceWidth(self), surfaceHeight(self));
        gl->Enable(O2GL_SCISSOR_TEST);
        gl->Scissor(x0, y0, x1 - x0, y1 - y0);
        gl->BindBuffer(O2GL_ARRAY_BUFFER, glyphBuffer);
        gl->BufferData(O2GL_ARRAY_BUFFER, (long)group.count * 6 * 8 * sizeof(float), group.vertices, O2GL_STREAM_DRAW);
        gl->VertexAttribPointer(0, 2, O2GL_FLOAT, 0, 8 * sizeof(float), (const void *)0);
        gl->VertexAttribPointer(1, 2, O2GL_FLOAT, 0, 8 * sizeof(float), (const void *)(2 * sizeof(float)));
        gl->EnableVertexAttribArray(0);
        gl->EnableVertexAttribArray(1);
        if (!exactBlend) {
            gl->ActiveTexture(O2GL_TEXTURE0);
            gl->BindTexture(O2GL_TEXTURE_2D, atlasTexture);
            gl->UseProgram(glyphFastProgram);
            gl->Uniform1i(glyphFastUniforms[1], 0);
            gl->Uniform2f(glyphFastUniforms[0], (float)surfaceWidth(self), (float)surfaceHeight(self));
            gl->VertexAttribPointer(2, 4, O2GL_FLOAT, 0, 8 * sizeof(float), (const void *)(4 * sizeof(float)));
            gl->EnableVertexAttribArray(2);
            gl->Enable(O2GL_BLEND);
            gl->BlendFunc(O2GL_ONE, O2GL_ONE_MINUS_SRC_ALPHA);
            gl->DrawArrays(O2GL_TRIANGLES, 0, group.count * 6);
            gl->Disable(O2GL_BLEND);
            gl->DisableVertexAttribArray(2);
        }
        else {
            gl->ActiveTexture(O2GL_TEXTURE0);
            gl->BindTexture(O2GL_TEXTURE_2D, self->_scratch);
            gl->CopyTexSubImage2D(O2GL_TEXTURE_2D, 0, x0, y0, x0, y0, x1 - x0, y1 - y0);
            gl->ActiveTexture(O2GL_TEXTURE0 + 1);
            gl->BindTexture(O2GL_TEXTURE_2D, atlasTexture);
            gl->UseProgram(glyphProgram);
            gl->Uniform1i(glyphUniforms[1], 0);
            gl->Uniform1i(glyphUniforms[2], 1);
            gl->Uniform2f(glyphUniforms[0], (float)surfaceWidth(self), (float)surfaceHeight(self));
            gl->Uniform4ui(glyphUniforms[3], group.colour & 0xFF, (group.colour >> 8) & 0xFF, (group.colour >> 16) & 0xFF, group.colour >> 24);
            gl->DrawArrays(O2GL_TRIANGLES, 0, group.count * 6);
        }
        gl->DisableVertexAttribArray(0);
        gl->DisableVertexAttribArray(1);
        gl->BindBuffer(O2GL_ARRAY_BUFFER, 0);
        gl->UseProgram(0);
        gl->Disable(O2GL_SCISSOR_TEST);
        gl->ActiveTexture(O2GL_TEXTURE0);
        [self gpuDidDrawInX:x0 y:y0 x1:x1 y1:y1];
        gpuOps[3] += group.count;
    }
    group.count = 0;
    drawingGroup = 0;
}

// the draw order is the op order: whatever draws next on any context finishes the glyph group first
static void finishGlyphs(void)
{
    if (group.count > 0 && !drawingGroup)
        drawGlyphGroup();
}

-(void)drawGlyphBuffer:(const unsigned char *)buffer width:(int)width rows:(int)rows pitch:(int)pitch face:(void *)face size:(long)size glyph:(unsigned)glyph phase:(int)phase x:(int)x y:(int)y paint:(O2Paint *)paint {
   O2_GL_OP;
   dropIfStale(self);
   static int gpuOff=-1;
   const struct O2GLESFunctions *gl;
   O2argb8u pixel;
   uint32_t colour;
   int clip[4],reset;
   AtlasSlot *slot;

   if(gpuOff<0)
    gpuOff=getenv("PD_O2_NO_GPU_GLYPHS")!=NULL;
   if(exactBlend<0)
    exactBlend=getenv("PD_O2_EXACT")!=NULL;
   if(_shadowDepth>0){
    [super drawGlyphBuffer:buffer width:width rows:rows pitch:pitch face:face size:size glyph:glyph phase:phase x:x y:y paint:paint];
    return;
   }
   if(gpuOff || _device==NULL || _clipContext!=nil || [self gpuForbidden] || ![paint isKindOfClass:[O2Paint_color class]] || width<=0 || rows<=0 || buffer==NULL){
    [self cpuOpBeginBox:O2RectMake(x,y,width,rows)];
    [super drawGlyphBuffer:buffer width:width rows:rows pitch:pitch face:face size:size glyph:glyph phase:phase x:x y:y paint:paint];
    [self cpuOpEnd];
    return;
   }
   if(!O2GLESDeviceMakeCurrent(_device)){
    [self cpuOpBeginBox:O2RectMake(x,y,width,rows)];
    [super drawGlyphBuffer:buffer width:width rows:rows pitch:pitch face:face size:size glyph:glyph phase:phase x:x y:y paint:paint];
    [self cpuOpEnd];
    return;
   }
   gl=O2GLESDeviceFunctions(_device);
   if(!(exactBlend?buildGlyphProgram(gl):buildGlyphFastProgram(gl)) || !ensureAtlas(gl) || (exactBlend && !ensureScratch(self))){
    [self cpuOpBeginBox:O2RectMake(x,y,width,rows)];
    [super drawGlyphBuffer:buffer width:width rows:rows pitch:pitch face:face size:size glyph:glyph phase:phase x:x y:y paint:paint];
    [self cpuOpEnd];
    return;
   }
   O2PaintReadSpan_argb8u_PRE(paint,0,0,&pixel,1);
   colour=*(uint32_t *)&pixel;
   // the uniform wants r,g,b,a in the low to high bytes
   colour=pixel.r|(pixel.g<<8)|(pixel.b<<16)|((uint32_t)pixel.a<<24);
   clip[0]=MAX(0,_vpx);
   clip[1]=MAX(0,_vpy);
   clip[2]=MIN(surfaceWidth(self),_vpx+_vpwidth);
   clip[3]=MIN(surfaceHeight(self),_vpy+_vpheight);

   // a group is one context, colour and clip
   if(group.count>0 && (group.owner!=self || (exactBlend && group.colour!=colour) || memcmp(group.clip,clip,sizeof(clip))!=0))
    drawGlyphGroup();
   slot=atlasGlyph(gl,face,size,glyph,phase,buffer,width,rows,pitch,&reset);
   if(slot==NULL && reset){
    // the atlas starts over, quads that name old places have to be drawn first
    drawGlyphGroup();
    atlasReset();
    slot=atlasGlyph(gl,face,size,glyph,phase,buffer,width,rows,pitch,&reset);
   }
   if(slot==NULL){
    drawGlyphGroup();
    [self cpuOpBeginBox:O2RectMake(x,y,width,rows)];
    [super drawGlyphBuffer:buffer width:width rows:rows pitch:pitch face:face size:size glyph:glyph phase:phase x:x y:y paint:paint];
    [self cpuOpEnd];
    return;
   }
   // glyphs that overlap would blend over the same unchanged copy: the earlier ones are drawn first
   for(int i=0;exactBlend && i<group.count;i++)
    if(x<group.rects[i][2] && x+width>group.rects[i][0] && y<group.rects[i][3] && y+rows>group.rects[i][1]){
     int touch=1;

     // boxes that overlap do not mean glyphs that do: look at the pixels both cover
     if(slot->mask!=NULL && group.slots[i]->mask!=NULL){
      int ox0=MAX(x,group.rects[i][0]),oy0=MAX(y,group.rects[i][1]),ox1=MIN(x+width,group.rects[i][2]),oy1=MIN(y+rows,group.rects[i][3]);

      touch=0;
      for(int py=oy0;py<oy1 && !touch;py++)
       for(int px=ox0;px<ox1;px++)
        if(slot->mask[(py-y)*width+(px-x)]!=0 && group.slots[i]->mask[(py-group.rects[i][1])*(group.rects[i][2]-group.rects[i][0])+(px-group.rects[i][0])]!=0){
         touch=1;
         break;
        }
     }
     if(touch){
      drawGlyphGroup();
      break;
     }
    }
   if(group.count==GROUP_MAX)
    drawGlyphGroup();
   if(group.count==0){
    group.owner=self;
    group.colour=colour;
    memcpy(group.clip,clip,sizeof(clip));
    group.bounds[0]=x;
    group.bounds[1]=y;
    group.bounds[2]=x+width;
    group.bounds[3]=y+rows;
   }
   else {
    group.bounds[0]=MIN(group.bounds[0],x);
    group.bounds[1]=MIN(group.bounds[1],y);
    group.bounds[2]=MAX(group.bounds[2],x+width);
    group.bounds[3]=MAX(group.bounds[3],y+rows);
   }
   {
    float *v=&group.vertices[group.count*48];
    float x0=x,y0=y,x1=x+width,y1=y+rows,u0=slot->x,v0=slot->y,u1=slot->x+width,v1=slot->y+rows;
    float cr=pixel.r,cg=pixel.g,cb=pixel.b,ca=pixel.a;
    const float quad[6][8]={{x0,y0,u0,v0,cr,cg,cb,ca},{x1,y0,u1,v0,cr,cg,cb,ca},{x0,y1,u0,v1,cr,cg,cb,ca},
                            {x1,y0,u1,v0,cr,cg,cb,ca},{x1,y1,u1,v1,cr,cg,cb,ca},{x0,y1,u0,v1,cr,cg,cb,ca}};

    memcpy(v,quad,sizeof(quad));
    group.rects[group.count][0]=x;
    group.rects[group.count][1]=y;
    group.rects[group.count][2]=x+width;
    group.rects[group.count][3]=y+rows;
    group.slots[group.count]=slot;
    group.count++;
   }
}

// a linear gradient over the clip: the ramp the CPU would sample is a one row texture, the shader finds the position along the axis
static unsigned gradientProgram, gradientRamp;
static int gradientUniforms[7];
static int gradientProgramFailed;

static int buildGradientProgram(const struct O2GLESFunctions *gl)
{
    static const char *vertex =
        "#version 300 es\n"
        "uniform vec4 rect;\n"
        "uniform vec2 size;\n"
        "void main() {\n"
        "  vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));\n"
        "  gl_Position = vec4(mix(rect.xy, rect.zw, c) / size * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n";
    static const char *fragment =
        "#version 300 es\n"
        "precision highp float;\n"
        "uniform highp sampler2D ramp;\n"
        "uniform vec3 rowX;\n"
        "uniform vec3 rowY;\n"
        "uniform vec4 axis;\n"
        "uniform vec2 start;\n"
        "out vec4 color;\n"
        "void main() {\n"
        "  vec2 p = vec2(dot(rowX, vec3(gl_FragCoord.xy, 1.0)), dot(rowY, vec3(gl_FragCoord.xy, 1.0))) - start;\n"
        "  float g = axis.z == 0.0 ? 1.0 : dot(p, axis.xy) * axis.z;\n"
        "  float n = float(textureSize(ramp, 0).x);\n"
        "  color = texture(ramp, vec2((clamp(g, 0.0, 1.0) * (n - 1.0) + 0.5) / n, 0.5));\n"
        "}\n";
    unsigned vs, fs;
    int status = 0;

    if (gradientProgram != 0)
        return 1;
    if (gradientProgramFailed)
        return 0;
    vs = compile(gl, O2GL_VERTEX_SHADER, vertex);
    fs = vs != 0 ? compile(gl, O2GL_FRAGMENT_SHADER, fragment) : 0;
    if (fs == 0) {
        gradientProgramFailed = 1;
        return 0;
    }
    gradientProgram = gl->CreateProgram();
    gl->AttachShader(gradientProgram, vs);
    gl->AttachShader(gradientProgram, fs);
    gl->LinkProgram(gradientProgram);
    gl->GetProgramiv(gradientProgram, O2GL_LINK_STATUS, &status);
    if (!status) {
        gradientProgram = 0;
        gradientProgramFailed = 1;
        return 0;
    }
    gradientUniforms[0] = gl->GetUniformLocation(gradientProgram, "rect");
    gradientUniforms[1] = gl->GetUniformLocation(gradientProgram, "size");
    gradientUniforms[2] = gl->GetUniformLocation(gradientProgram, "ramp");
    gradientUniforms[3] = gl->GetUniformLocation(gradientProgram, "rowX");
    gradientUniforms[4] = gl->GetUniformLocation(gradientProgram, "rowY");
    gradientUniforms[5] = gl->GetUniformLocation(gradientProgram, "axis");
    gradientUniforms[6] = gl->GetUniformLocation(gradientProgram, "start");
    return 1;
}

static unsigned radialProgram;
static int radialUniforms[8];
static int radialProgramFailed;

static int buildRadialProgram(const struct O2GLESFunctions *gl)
{
    static const char *vertex =
        "#version 300 es\n"
        "uniform vec4 rect;\n"
        "uniform vec2 size;\n"
        "void main() {\n"
        "  vec2 c = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));\n"
        "  gl_Position = vec4(mix(rect.xy, rect.zw, c) / size * 2.0 - 1.0, 0.0, 1.0);\n"
        "}\n";
    static const char *fragment =
        "#version 300 es\n"
        "precision highp float;\n"
        "uniform highp sampler2D ramp;\n"
        "uniform vec3 rowX;\n"
        "uniform vec3 rowY;\n"
        "uniform vec2 center;\n"
        "uniform vec2 focus;\n"
        "uniform float radius;\n"
        "out vec4 color;\n"
        "void main() {\n"
        "  float g = 1.0;\n"
        "  if (radius > 0.0) {\n"
        "    vec2 fp = focus - center;\n"
        "    float dd = -1.0 / (dot(fp, fp) - radius * radius);\n"
        "    vec2 p = vec2(dot(rowX, vec3(gl_FragCoord.xy, 1.0)), dot(rowY, vec3(gl_FragCoord.xy, 1.0))) - center;\n"
        "    vec2 d = p - fp;\n"
        "    float cross = p.x * fp.y - p.y * fp.x;\n"
        "    float q = radius * radius * dot(d, d) - cross * cross;\n"
        "    g = q >= 0.0 ? (dot(fp, d) + sqrt(q)) * dd : 0.0;\n"
        "  }\n"
        "  float n = float(textureSize(ramp, 0).x);\n"
        "  color = texture(ramp, vec2((clamp(g, 0.0, 1.0) * (n - 1.0) + 0.5) / n, 0.5));\n"
        "}\n";
    unsigned vs, fs;
    int status = 0;

    if (radialProgram != 0)
        return 1;
    if (radialProgramFailed)
        return 0;
    vs = compile(gl, O2GL_VERTEX_SHADER, vertex);
    fs = vs != 0 ? compile(gl, O2GL_FRAGMENT_SHADER, fragment) : 0;
    if (fs == 0) {
        radialProgramFailed = 1;
        return 0;
    }
    radialProgram = gl->CreateProgram();
    gl->AttachShader(radialProgram, vs);
    gl->AttachShader(radialProgram, fs);
    gl->LinkProgram(radialProgram);
    gl->GetProgramiv(radialProgram, O2GL_LINK_STATUS, &status);
    if (!status) {
        radialProgram = 0;
        radialProgramFailed = 1;
        return 0;
    }
    radialUniforms[0] = gl->GetUniformLocation(radialProgram, "rect");
    radialUniforms[1] = gl->GetUniformLocation(radialProgram, "size");
    radialUniforms[2] = gl->GetUniformLocation(radialProgram, "ramp");
    radialUniforms[3] = gl->GetUniformLocation(radialProgram, "rowX");
    radialUniforms[4] = gl->GetUniformLocation(radialProgram, "rowY");
    radialUniforms[5] = gl->GetUniformLocation(radialProgram, "center");
    radialUniforms[6] = gl->GetUniformLocation(radialProgram, "focus");
    radialUniforms[7] = gl->GetUniformLocation(radialProgram, "radius");
    return 1;
}

-(BOOL)gpuDrawShading:(O2Shading *)shading {
   static int gpuOff=-1;
   const struct O2GLESFunctions *gl;
   O2GState *gState=O2ContextCurrentGState(self);
   O2ClipStateType clipType=O2ClipStateGetType(O2GStateClipState(gState));
   O2Paint_axialGradient *paint;
   BOOL radial=![shading isAxial];
   O2Float radius=0;
   const GradientStop *stops;
   O2Point start,axis;
   O2Float oou;
   O2AffineTransform m;
   size_t count;
   long left,top,right,bottom;
   uint8_t *texels;

   if(gpuOff<0)
    gpuOff=getenv("PD_O2_NO_GPU_SHADING")!=NULL;
   if(exactBlend<0)
    exactBlend=getenv("PD_O2_EXACT")!=NULL;
   // the exact mode keeps the CPU's arithmetic, a ramp sampled by the GPU is not that
   if(gpuOff || exactBlend || _device==NULL || _clipContext!=nil || [_layerStack count]>0 || gState->_blendMode!=kO2BlendModeNormal || [self gpuForbidden])
    return NO;
   if(clipType!=O2ClipStateTypeNone && clipType!=O2ClipStateTypeOneRect)
    return NO;
   if(!O2GLESDeviceMakeCurrent(_device))
    return NO;
   gl=O2GLESDeviceFunctions(_device);
   if(!(radial?buildRadialProgram(gl):buildGradientProgram(gl)))
    return NO;
   if(radial)
    paint=[[O2Paint_radialGradient alloc] initWithShading:shading deviceTransform:gState->_deviceSpaceTransform];
   else
    paint=[[O2Paint_axialGradient alloc] initWithShading:shading deviceTransform:gState->_deviceSpaceTransform];
   if(paint==nil)
    return NO;
   if(radial)
    count=[(O2Paint_radialGradient *)paint rampStops:&stops focus:&start center:&axis radius:&radius matrix:&m];
   else
    count=[paint rampStops:&stops start:&start axis:&axis oneOverLengthSquared:&oou matrix:&m];
   if(count<2 || count>8192){
    O2PaintRelease(paint);
    return NO;
   }
   texels=malloc(count*4);
   for(size_t i=0;i<count;i++){
    texels[i*4+0]=stops[i].color8u.r;
    texels[i*4+1]=stops[i].color8u.g;
    texels[i*4+2]=stops[i].color8u.b;
    texels[i*4+3]=stops[i].color8u.a;
   }
   O2PaintRelease(paint);
   left=MAX(0,_vpx);
   top=MAX(0,_vpy);
   right=MIN((long)surfaceWidth(self),(long)_vpx+_vpwidth);
   bottom=MIN((long)surfaceHeight(self),(long)_vpy+_vpheight);
   if(right<=left || bottom<=top){
    free(texels);
    return YES;
   }
   [self gpuWillDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   gl->GetError();
   if(gradientRamp==0){
    gl->GenTextures(1,&gradientRamp);
    gl->BindTexture(O2GL_TEXTURE_2D,gradientRamp);
    gl->TexParameteri(O2GL_TEXTURE_2D,O2GL_TEXTURE_MIN_FILTER,0x2601);
    gl->TexParameteri(O2GL_TEXTURE_2D,O2GL_TEXTURE_MAG_FILTER,0x2601);
    gl->TexParameteri(O2GL_TEXTURE_2D,0x2802,0x812F);
    gl->TexParameteri(O2GL_TEXTURE_2D,0x2803,0x812F);
   }
   gl->ActiveTexture(O2GL_TEXTURE0);
   gl->BindTexture(O2GL_TEXTURE_2D,gradientRamp);
   gl->PixelStorei(O2GL_UNPACK_ALIGNMENT,4);
   gl->TexImage2D(O2GL_TEXTURE_2D,0,0x1908,(int)count,1,0,0x1908,O2GL_UNSIGNED_BYTE,texels);
   free(texels);
   if(gl->GetError()!=0)
    return NO;
   gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
   gl->Viewport(0,0,surfaceWidth(self),surfaceHeight(self));
   if(!radial){
    gl->UseProgram(gradientProgram);
    gl->Uniform1i(gradientUniforms[2],0);
    gl->Uniform2f(gradientUniforms[1],(float)surfaceWidth(self),(float)surfaceHeight(self));
    gl->Uniform4f(gradientUniforms[0],(float)left,(float)top,(float)right,(float)bottom);
    // the point under a fragment centre, in the paint's space: the matrix on (x,y,1)
    gl->Uniform3f(gradientUniforms[3],(float)m.a,(float)m.c,(float)m.tx);
    gl->Uniform3f(gradientUniforms[4],(float)m.b,(float)m.d,(float)m.ty);
    gl->Uniform4f(gradientUniforms[5],(float)axis.x,(float)axis.y,(float)oou,0);
    gl->Uniform2f(gradientUniforms[6],(float)start.x,(float)start.y);
   }
   else {
    gl->UseProgram(radialProgram);
    gl->Uniform1i(radialUniforms[2],0);
    gl->Uniform2f(radialUniforms[1],(float)surfaceWidth(self),(float)surfaceHeight(self));
    gl->Uniform4f(radialUniforms[0],(float)left,(float)top,(float)right,(float)bottom);
    gl->Uniform3f(radialUniforms[3],(float)m.a,(float)m.c,(float)m.tx);
    gl->Uniform3f(radialUniforms[4],(float)m.b,(float)m.d,(float)m.ty);
    gl->Uniform2f(radialUniforms[5],(float)axis.x,(float)axis.y);
    gl->Uniform2f(radialUniforms[6],(float)start.x,(float)start.y);
    gl->Uniform1f(radialUniforms[7],(float)radius);
   }
   gl->Enable(O2GL_BLEND);
   gl->BlendFunc(O2GL_ONE,O2GL_ONE_MINUS_SRC_ALPHA);
   gl->DrawArrays(O2GL_TRIANGLE_STRIP,0,4);
   gl->Disable(O2GL_BLEND);
   gl->UseProgram(0);
   [self gpuDidDrawInX:(int)left y:(int)top x1:(int)right y1:(int)bottom];
   return YES;
}

// an opaque fill covers whole tiles: what the CPU drew there is gone, so there is nothing to upload to them; the tiles it only partly covers still take theirs
-(void)gpuWillOverwriteInX:(int)x0 y:(int)y0 x1:(int)x1 y1:(int)y1 {
   int tx0=(x0+O2GLES_TILE-1)/O2GLES_TILE,ty0=(y0+O2GLES_TILE-1)/O2GLES_TILE;
   int tx1=MIN(x1,surfaceWidth(self))/O2GLES_TILE,ty1=MIN(y1,surfaceHeight(self))/O2GLES_TILE;

   if(x1==surfaceWidth(self))
    tx1=_tilesX;
   if(y1==surfaceHeight(self))
    ty1=_tilesY;
   for(int ty=ty0;ty<ty1;ty++)
    for(int tx=tx0;tx<tx1;tx++)
     _tiles[ty*_tilesX+tx]&=~kO2TileGPUStale;
   [self gpuWillDrawInX:x0 y:y0 x1:x1 y1:y1];
}

-(BOOL)gpuFillBoxes:(long (*)[4])box count:(unsigned)count pixel:(O2argb8u)pixel opaque:(BOOL)opaque {
   const struct O2GLESFunctions *gl=O2GLESDeviceFunctions(_device);
   long left=MAX(0,_vpx),top=MAX(0,_vpy);
   long right=MIN((long)surfaceWidth(self),(long)_vpx+_vpwidth);
   long bottom=MIN((long)surfaceHeight(self),(long)_vpy+_vpheight);
   unsigned i;

   if(!O2GLESDeviceMakeCurrent(_device))
    return NO;
   if(!opaque && (!buildFillProgram(gl) || !ensureScratch(self)))
    return NO;
   gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
   gl->Viewport(0,0,surfaceWidth(self),surfaceHeight(self));
   for(i=0;i<count;i++){
    long x0=MAX(box[i][0],left),y0=MAX(box[i][1],top),x1=MIN(box[i][2],right),y1=MIN(box[i][3],bottom);

    if(x1<=x0 || y1<=y0)
     continue;
    if(opaque)
     [self gpuWillOverwriteInX:(int)x0 y:(int)y0 x1:(int)x1 y1:(int)y1];
    else
     [self gpuWillDrawInX:(int)x0 y:(int)y0 x1:(int)x1 y1:(int)y1];
    if(opaque){
     gl->Enable(O2GL_SCISSOR_TEST);
     gl->Scissor((int)x0,(int)y0,(int)(x1-x0),(int)(y1-y0));
     gl->ClearColor(pixel.r/255.0f,pixel.g/255.0f,pixel.b/255.0f,pixel.a/255.0f);
     gl->Clear(O2GL_COLOR_BUFFER_BIT);
     gl->Disable(O2GL_SCISSOR_TEST);
    }
    else {
     gl->ActiveTexture(O2GL_TEXTURE0);
     gl->BindTexture(O2GL_TEXTURE_2D,_scratch);
     gl->CopyTexSubImage2D(O2GL_TEXTURE_2D,0,(int)x0,(int)y0,(int)x0,(int)y0,(int)(x1-x0),(int)(y1-y0));
     gl->UseProgram(fillProgram);
     gl->Uniform1i(fillUniforms[2],0);
     gl->Uniform4ui(fillUniforms[3],pixel.r,pixel.g,pixel.b,pixel.a);
     gl->Uniform2f(fillUniforms[1],(float)surfaceWidth(self),(float)surfaceHeight(self));
     gl->Uniform4f(fillUniforms[0],(float)x0,(float)y0,(float)x1,(float)y1);
     gl->DrawArrays(O2GL_TRIANGLE_STRIP,0,4);
     gl->UseProgram(0);
    }
    [self gpuDidDrawInX:(int)x0 y:(int)y0 x1:(int)x1 y1:(int)y1];
   }
   return YES;
}

static void freeBoxes(long (**boxes)[4])
{
    free(*boxes);
}

-(BOOL)fillIntegralRects:(const O2Rect *)rects count:(unsigned)count {
   O2_GL_OP;
   dropIfStale(self);
   static int gpuOff=-1;
   long small[16][4];
   long (*box)[4]=small;
   long (*heap)[4] __attribute__((cleanup(freeBoxes)))=NULL;
   O2argb8u pixel;
   BOOL     opaque;

   if(gpuOff<0)
    gpuOff=getenv("PD_O2_NO_GPU_FILL")!=NULL;
   if(_device==NULL)
    return [super fillIntegralRects:rects count:count];
   // a long rect list does not go on the stack of a secondary thread
   if(count>16){
    if((heap=malloc((size_t)count*sizeof(*heap)))==NULL)
     return NO;
    box=heap;
   }
   // what is not whole pixel rects of one colour is not drawn here, the CPU code returns NO and touches nothing, so nothing is read back for it
   if(![self integralBoxes:box forRects:rects count:count pixel:&pixel opaque:&opaque])
    return NO;
   if(!gpuOff && !_cpuOnly && [self gpuFillBoxes:box count:count pixel:pixel opaque:opaque]){
    gpuOps[0]++;
    return YES;
   }
   long bx0=1<<30,by0=1<<30,bx1=-1,by1=-1;

   for(unsigned i=0;i<count;i++){
    bx0=MIN(bx0,box[i][0]);
    by0=MIN(by0,box[i][1]);
    bx1=MAX(bx1,box[i][2]);
    by1=MAX(by1,box[i][3]);
   }
   [self cpuOpBeginBox:O2RectMake(bx0,by0,bx1-bx0,by1-by0)];
   BOOL done=[super fillIntegralRects:rects count:count];

   if(done)
    cpuOps[4]++;
   [self cpuOpEnd];
   return done;
}

// a scroll copies inside the texture: the source goes through the scratch texture, as one framebuffer cannot be read and drawn at once
-(void)copyBitsInRect:(O2Rect)rect toPoint:(O2Point)point gState:(int)gState {
   O2_GL_OP;
   dropIfStale(self);
   static int gpuOff=-1;
   long box[4],delta[2];

   if(gpuOff<0)
    gpuOff=getenv("PD_O2_NO_GPU_COPY")!=NULL;
   if(_device!=NULL && !gpuOff && !_cpuOnly){
    const struct O2GLESFunctions *gl=O2GLESDeviceFunctions(_device);
    int x0,y0,x1,y1,dx,dy;

    if(![self copyBox:box delta:delta forRect:rect toPoint:point])
     return;
    x0=(int)box[0];
    y0=(int)box[1];
    x1=(int)box[2];
    y1=(int)box[3];
    dx=(int)delta[0];
    dy=(int)delta[1];
    if(O2GLESDeviceMakeCurrent(_device) && ensureScratch(self) && ensureScratchFramebuffer(self)){
     int bx0=MIN(x0,x0+dx),by0=MIN(y0,y0+dy),bx1=MAX(x1,x1+dx),by1=MAX(y1,y1+dy);

     // both copies of the surface move, so the readback at the flush is only what is drawn after the copy: first the two sides agree here
     [self cpuWillTouchX:bx0 y:by0 x1:bx1 y1:by1];
     [self gpuWillDrawInX:bx0 y:by0 x1:bx1 y1:by1];
     [super copyBitsInRect:rect toPoint:point gState:gState];
     gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
     gl->BindTexture(O2GL_TEXTURE_2D,_scratch);
     gl->CopyTexSubImage2D(O2GL_TEXTURE_2D,0,x0,y0,x0,y0,x1-x0,y1-y0);
     gl->BindFramebuffer(O2GL_FRAMEBUFFER,_scratchFramebuffer);
     gl->BindTexture(O2GL_TEXTURE_2D,_texture);
     gl->CopyTexSubImage2D(O2GL_TEXTURE_2D,0,x0+dx,y0+dy,x0,y0,x1-x0,y1-y0);
     gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
     gpuOps[1]++;
     return;
    }
   }
   cpuOps[5]++;
   // a copy reads and writes anywhere in the surface
   [self cpuWillTouchX:0 y:0 x1:surfaceWidth(self) y1:surfaceHeight(self)];
   [super copyBitsInRect:rect toPoint:point gState:gState];
   [self cpuDidDrawX:0 y:0 x1:surfaceWidth(self) y1:surfaceHeight(self)];
}

-(NSData *)captureBitmapInRect:(NSRect)rect {
   O2_GL_OP;
   dropIfStale(self);
   [self cpuWillTouchX:0 y:0 x1:surfaceWidth(self) y1:surfaceHeight(self)];
   return [super captureBitmapInRect:rect];
}

// the window server reads the surface after a flush, so the GPU's drawing has to be in it by then
// PD_O2_VERIFY=1: tiles the bookkeeping calls identical on both sides are compared
-(void)verifyTiles {
   O2_GL_OP;
   dropIfStale(self);
   const struct O2GLESFunctions *gl;
   size_t stride=O2ImageGetBytesPerRow((O2ImageRef)_surface);
   uint8_t *bytes=[_surface pixelBytes],*tile=malloc(O2GLES_TILE*O2GLES_TILE*4);

   if(_device==NULL || !O2GLESDeviceMakeCurrent(_device)){
    free(tile);
    return;
   }
   gl=O2GLESDeviceFunctions(_device);
   gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
   gl->PixelStorei(O2GL_PACK_ALIGNMENT,4);
   for(int ty=0;ty<_tilesY;ty++)
    for(int tx=0;tx<_tilesX;tx++){
     int x=tx*O2GLES_TILE,y=ty*O2GLES_TILE,w=MIN(O2GLES_TILE,surfaceWidth(self)-x),h=MIN(O2GLES_TILE,surfaceHeight(self)-y);

     if(_tiles[ty*_tilesX+tx]!=0)
      continue;
     gl->ReadPixels(x,y,w,h,O2GL_BGRA_EXT,O2GL_UNSIGNED_BYTE,tile);
     for(int row=0;row<h;row++)
      if(memcmp(tile+row*w*4,bytes+(y+row)*stride+x*4,w*4)!=0){
       int col=0;

       while(col<w && memcmp(tile+row*w*4+col*4,bytes+(y+row)*stride+(x+col)*4,4)==0)
        col++;
       if(verifyReports++<12)
       fprintf(stderr,"verify: ctx %p size %dx%d tile %d,%d differs at %d,%d gpu %08x cpu %08x\n",(void *)self,surfaceWidth(self),surfaceHeight(self),tx,ty,x+col,y+row,*(uint32_t *)(tile+row*w*4+col*4),*(uint32_t *)(bytes+(y+row)*stride+(x+col)*4));
       break;
      }
    }
   free(tile);
}

-(void)flush {
   O2_GL_OP;
   dropIfStale(self);
   static int verify=-1;

   if(verify<0)
    verify=getenv("PD_O2_VERIFY")!=NULL;
   if(verify)
    [self verifyTiles];
   [self cpuWillTouchX:0 y:0 x1:surfaceWidth(self) y1:surfaceHeight(self)];
   [super flush];
}

// all of the surface is in the texture, and the texture is finished
-(BOOL)prepareDMABuf:(struct O2GLESDMABuf *)out id:(unsigned long long *)bufferID {
   O2_GL_OP;
   dropIfStale(self);
   static unsigned long long serial;
   static int off=-1;

   if(off<0)
    off=getenv("PD_O2_NO_DMABUF")!=NULL;
   // each present asks whether the GPU was reset, the drawing since the last one is redrawn if so
   if(_device!=NULL && O2GLESDeviceCheckReset(_device))
    dropIfStale(self);
   if(off || _cpuOnly || _dmabufRefusals>=2 || _device==NULL || !O2GLESDeviceMakeCurrent(_device))
    return NO;
   if(_dmabuf.fd<0){
    struct O2GLESDMABuf buf;

    if(!O2GLESDeviceExportTexture(_device,_texture,&buf))
     return NO;
    _dmabuf=buf;
    _dmabufID=++serial;
   }
   [self gpuWillDrawInX:0 y:0 x1:surfaceWidth(self) y1:surfaceHeight(self)];
   O2GLESDeviceFunctions(_device)->Finish();
   if(getenv("PD_O2_TRACE")!=NULL){
    const struct O2GLESFunctions *gl=O2GLESDeviceFunctions(_device);
    int w=surfaceWidth(self),h=surfaceHeight(self),nonzero=0;
    uint32_t *row=malloc((size_t)w*4);

    gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
    for(int y=0;y<h;y+=8){
     gl->ReadPixels(0,y,w,1,O2GL_BGRA_EXT,O2GL_UNSIGNED_BYTE,row);
     for(int x=0;x<w;x++)
      nonzero+=row[x]!=0;
    }
    fprintf(stderr,"Onyx2D: dma-buf window texture %dx%d, %d non-zero pixels in sampled rows, fd %d stride %d fourcc %.4s modifier %llx\n",w,h,nonzero,_dmabuf.fd,_dmabuf.stride,(char *)&_dmabuf.fourcc,_dmabuf.modifier);
    free(row);
   }
   *out=_dmabuf;
   *bufferID=_dmabufID;
   return YES;
}

// NO when every other buffer is still with the window server
-(BOOL)dmaBufferPresented:(int)windowID idle:(int (*)(int,unsigned long long))idle {
   O2_GL_OP;
   dropIfStale(self);
   const struct O2GLESFunctions *gl;
   int width=surfaceWidth(self),height=surfaceHeight(self),target=-1;

   if(_device==NULL || _dmabuf.fd<0 || !O2GLESDeviceMakeCurrent(_device))
    return YES;
   gl=O2GLESDeviceFunctions(_device);
   for(int i=0;i<O2_WINDOW_SPARES && target<0;i++)
    if(_spare[i].texture==0 || _spare[i].dmabuf.fd<0 || idle(windowID,_spare[i].id))
     target=i;
   if(target<0)
    return NO;
   if(_spare[target].texture==0){
    gl->GetError();
    gl->GenTextures(1,&_spare[target].texture);
    gl->BindTexture(O2GL_TEXTURE_2D,_spare[target].texture);
    gl->TexParameteri(O2GL_TEXTURE_2D,O2GL_TEXTURE_MIN_FILTER,O2GL_NEAREST);
    gl->TexParameteri(O2GL_TEXTURE_2D,O2GL_TEXTURE_MAG_FILTER,O2GL_NEAREST);
    gl->TexImage2D(O2GL_TEXTURE_2D,0,O2GL_BGRA_EXT,width,height,0,O2GL_BGRA_EXT,O2GL_UNSIGNED_BYTE,NULL);
    gl->GenFramebuffers(1,&_spare[target].framebuffer);
    gl->BindFramebuffer(O2GL_FRAMEBUFFER,_spare[target].framebuffer);
    gl->FramebufferTexture2D(O2GL_FRAMEBUFFER,O2GL_COLOR_ATTACHMENT0,O2GL_TEXTURE_2D,_spare[target].texture,0);
    if(gl->GetError()!=0 || gl->CheckFramebufferStatus(O2GL_FRAMEBUFFER)!=O2GL_FRAMEBUFFER_COMPLETE){
     gl->DeleteFramebuffers(1,&_spare[target].framebuffer);
     gl->DeleteTextures(1,&_spare[target].texture);
     _spare[target].texture=_spare[target].framebuffer=0;
     return NO;
    }
   }
   // the new buffer starts as the picture just presented
   gl->BindFramebuffer(O2GL_FRAMEBUFFER,_framebuffer);
   gl->BindTexture(O2GL_TEXTURE_2D,_spare[target].texture);
   gl->CopyTexSubImage2D(O2GL_TEXTURE_2D,0,0,0,0,0,width,height);
   gl->BindTexture(O2GL_TEXTURE_2D,0);
   {
    unsigned texture=_texture,framebuffer=_framebuffer;
    struct O2GLESDMABuf dmabuf=_dmabuf;
    unsigned long long id=_dmabufID;

    _texture=_spare[target].texture;
    _framebuffer=_spare[target].framebuffer;
    _dmabuf=_spare[target].dmabuf;
    _dmabufID=_spare[target].id;
    _spare[target].texture=texture;
    _spare[target].framebuffer=framebuffer;
    _spare[target].dmabuf=dmabuf;
    _spare[target].id=id;
   }
   return YES;
}

// read back the exported texture before replacing it with a private mirror
-(void)replaceExportedMirrorAfterRefusal:(BOOL)refused {
   O2_GL_OP;
   dropIfStale(self);
   const struct O2GLESFunctions *gl;

   if(_device==NULL || _cpuOnly || _dmabuf.fd<0)
    return;
   if(refused)
    _dmabufRefusals++;
   if(!O2GLESDeviceMakeCurrent(_device)){
    contextLost(self);
    return;
   }
   [self cpuWillTouchX:0 y:0 x1:surfaceWidth(self) y1:surfaceHeight(self)];
   if(group.owner==self)
    group.owner=nil;
   gl=O2GLESDeviceFunctions(_device);
   gl->BindFramebuffer(O2GL_FRAMEBUFFER,0);
   gl->DeleteFramebuffers(1,&_framebuffer);
   gl->DeleteTextures(1,&_texture);
   close(_dmabuf.fd);
   _dmabuf.fd=-1;
   _dmabufID=0;
   for(int i=0;i<O2_WINDOW_SPARES;i++){
    if(_spare[i].texture!=0){
     gl->DeleteFramebuffers(1,&_spare[i].framebuffer);
     gl->DeleteTextures(1,&_spare[i].texture);
    }
    if(_spare[i].dmabuf.fd>=0)
     close(_spare[i].dmabuf.fd);
    _spare[i].dmabuf.fd=-1;
    _spare[i].texture=_spare[i].framebuffer=0;
    _spare[i].id=0;
   }
   _texture=_framebuffer=0;
   free(_tiles);
   _tiles=NULL;
   _device=NULL;
   _cpuBoxSet=NO;
   // the surface holds every pixel now, the new mirror starts stale everywhere and is filled as the GPU draws
   createMirror(self);
   if(_device==NULL)
    _cpuOnly=YES;
   if(refused && getenv("PD_O2_TRACE")!=NULL)
    fprintf(stderr,"Onyx2D: the window server turned down a dma-buf (%d), the window texture was replaced%s\n",_dmabufRefusals,_dmabufRefusals>=2?", no more exports":"");
}

-(void)synchronize {
   O2_GL_OP;
   dropIfStale(self);
   [self cpuWillTouchX:0 y:0 x1:surfaceWidth(self) y1:surfaceHeight(self)];
   [super synchronize];
}

@end

O2ContextRef O2GLESContextCreate(void *bytes, int width, int height)
{
    O2_GL_OP;
    O2ColorSpaceRef space;
    O2Surface *surface;
    O2Context_gles *context;

    if (O2GLESDeviceShared() == NULL)
        return NULL;
    registerStats();
    space = O2ColorSpaceCreateDeviceRGB();
    surface = [[O2Surface alloc] initWithBytes:bytes width:width height:height bitsPerComponent:8 bytesPerRow:4 * width colorSpace:space
        bitmapInfo:kO2BitmapByteOrder32Little | kO2ImageAlphaPremultipliedFirst];
    context = [[O2Context_gles alloc] initWithSurface:surface flipped:NO];
    [surface release];
    O2ColorSpaceRelease(space);
    if (context->_device == NULL) {
        [context release];
        return NULL;
    }
    return (O2ContextRef)context;
}

void O2GLESContextTestFill(O2ContextRef context, int x, int y, int width, int height, float r, float g, float b, float a)
{
    O2Context_gles *self = (O2Context_gles *)context;
    const struct O2GLESFunctions *gl;

    if (self->_device == NULL)
        return;
    [self gpuWillDrawInX:x y:y x1:x + width y1:y + height];
    gl = O2GLESDeviceFunctions(self->_device);
    gl->BindFramebuffer(O2GL_FRAMEBUFFER, self->_framebuffer);
    gl->Viewport(0, 0, surfaceWidth(self), surfaceHeight(self));
    gl->Enable(O2GL_SCISSOR_TEST);
    gl->Scissor(x, y, width, height);
    gl->ClearColor(r, g, b, a);
    gl->Clear(O2GL_COLOR_BUFFER_BIT);
    gl->Disable(O2GL_SCISSOR_TEST);
    [self gpuDidDrawInX:x y:y x1:x + width y1:y + height];
}

int O2WindowContextPrepareDMABuf(O2ContextRef context, struct O2GLESDMABuf *out, unsigned long long *bufferID)
{
    O2_GL_OP;
    if (![(id)context isKindOfClass:[O2Context_gles class]])
        return 0;
    return [(O2Context_gles *)context prepareDMABuf:out id:bufferID];
}

void O2WindowContextDMABufPresented(O2ContextRef context, int windowID, int (*idle)(int windowID, unsigned long long bufferID))
{
    if (![(id)context isKindOfClass:[O2Context_gles class]])
        return;
    // the next picture is drawn in several steps, in the buffer on the screen each step could be seen. The wait is
    // short, the window server may keep them all while the window is covered, and other threads can draw meanwhile
    for (int tries = 0; tries < 40; tries++) {
        {
            O2_GL_OP;
            if ([(O2Context_gles *)context dmaBufferPresented:windowID idle:idle])
                return;
        }
        usleep(1000);
    }
    // The exported texture still belongs to the compositor.
    [(O2Context_gles *)context replaceExportedMirrorAfterRefusal:NO];
}

int O2ContextDrawGLESTexture(O2ContextRef context, unsigned texture, int width, int height, O2Rect rect)
{
    O2_GL_OP;
    BOOL drawn;

    if (texture == 0 || width <= 0 || height <= 0 || ![(id)context isKindOfClass:[O2Context_gles class]])
        return 0;
    dropIfStale((O2Context_gles *)context);
    // the texture comes from the same device, made before a reset it names nothing
    if (((O2Context_gles *)context)->_device == NULL)
        return 0;
    overrideTexture = texture;
    overrideWidth = width;
    overrideHeight = height;
    drawn = [(O2Context_gles *)context gpuDrawImage:nil inRect:rect];
    overrideTexture = 0;
    return drawn;
}

void O2WindowContextDMABufRefused(O2ContextRef context)
{
    O2_GL_OP;
    if ([(id)context isKindOfClass:[O2Context_gles class]])
        [(O2Context_gles *)context replaceExportedMirrorAfterRefusal:YES];
}

int O2WindowContextReadbackIsSlow(O2ContextRef context)
{
    O2Context_gles *self = (O2Context_gles *)context;

    return [(id)context isKindOfClass:[O2Context_gles class]] && !self->_cpuOnly && O2GLESDeviceReadbackIsSlow(self->_device);
}

void O2WindowContextAbandonGPU(O2ContextRef context)
{
    O2_GL_OP;
    O2Context_gles *self = (O2Context_gles *)context;

    if (![(id)context isKindOfClass:[O2Context_gles class]] || self->_cpuOnly)
        return;
    [self cpuWillTouchX:0 y:0 x1:surfaceWidth(self) y1:surfaceHeight(self)];
    self->_cpuOnly = YES;
    if (getenv("PD_O2_TRACE") != NULL)
        fprintf(stderr, "Onyx2D: a window left the GPU: it cannot be shown from its GPU buffer and reads are slow on this device\n");
}

// the process-wide GL objects of the lost context: names and the flags that remember a failed build are cleared, nothing is
// deleted (the names are gone with the context), each is made again on first use under the new one
static void forgetDeviceObjects(void)
{
    group.count = 0;
    group.owner = nil;
    fillProgram = 0;
    fillProgramFailed = 0;
    for (int i = 0; i < IMAGE_CACHE_ENTRIES; i++)
        memset(&imageCache[i], 0, sizeof(imageCache[i]));
    imageCacheBytes = 0;
    imageProgram = 0;
    imageProgramFailed = 0;
    scaledProgram = 0;
    scaledProgramFailed = 0;
    nativeEdgeProgram = nativeSolidProgram = nativeVertexBuffer = 0;
    nativeMSAAFramebuffer = nativeColorRB = nativeStencilRB = nativeResolveFramebuffer = nativeResolveTexture = 0;
    nativeWidth = nativeHeight = nativeSamples = nativeFailed = 0;
    opTexture = 0;
    opWidth = opHeight = 0;
    atlasReset();
    atlasTexture = 0;
    glyphProgram = glyphBuffer = 0;
    glyphProgramFailed = 0;
    glyphFastProgram = 0;
    glyphFastFailed = 0;
    gradientProgram = gradientRamp = 0;
    gradientProgramFailed = 0;
    radialProgram = 0;
    radialProgramFailed = 0;
}
