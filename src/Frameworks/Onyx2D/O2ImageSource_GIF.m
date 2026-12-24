/* Copyright (c) 2009 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Onyx2D/O2ImageSource_GIF.h>
#import <Onyx2D/O2DataProvider.h>
#import <Onyx2D/O2ColorSpace.h>
#import <Onyx2D/O2Image.h>

@implementation O2ImageSource_GIF

+(BOOL)isPresentInDataProvider:(O2DataProvider *)provider {
   enum { signatureLength=4 };
   unsigned char signature[signatureLength] = { 'G','I','F','8' };
   unsigned char check[signatureLength];
   NSInteger     i,size=[provider getBytes:check range:NSMakeRange(0,signatureLength)];
   
   if(size!=signatureLength)
    return NO;
    
   for(i=0;i<signatureLength;i++)
    if(signature[i]!=check[i])
     return NO;
     
   return YES;
}

-initWithDataProvider:(O2DataProvider *)provider options:(NSDictionary *)options {
   [super initWithDataProvider:provider options:options];

   NSInputStream *stream=[_provider inputStream];
   if((_gif=DGifOpen(stream))==NULL){
    [self dealloc];
    return nil;
   }
   
   DGifSlurp(_gif);
   return self;
}

-(void)dealloc {
   if(_gif!=NULL)
    DGifCloseFile(_gif);
   free(_canvas);

   [super dealloc];
}

- (CFStringRef)type
{
    return (CFStringRef)@"com.compuserve.gif";
}

-(unsigned)count {
   return _gif->ImageCount;
}

// GIF89a's graphic control block: how long the frame stays, what happens to it after, and its transparent color
static void graphicControl(SavedImage *frame,int *delay,int *disposal,int *transparent) {
   int i;

   *delay=0,*disposal=0,*transparent=-1;
   for(i=0;i<frame->ExtensionBlockCount;i++){
    ExtensionBlock      *block=frame->ExtensionBlocks+i;
    const unsigned char *bytes=(const unsigned char *)block->Bytes;

    if(block->Function!=0xF9 || block->ByteCount<4)
     continue;
    *delay=bytes[1]|bytes[2]<<8;
    *disposal=(bytes[0]>>2)&7;
    if(bytes[0]&1)
     *transparent=bytes[3];
   }
}

// the repeat count of the Netscape application block, -1 without one
static int loopCount(SavedImage *frame) {
   int i;

   for(i=0;i+1<frame->ExtensionBlockCount;i++){
    ExtensionBlock      *block=frame->ExtensionBlocks+i;
    const unsigned char *bytes=(const unsigned char *)block[1].Bytes;

    if(block->Function==0xFF && block->ByteCount==11 && memcmp(block->Bytes,"NETSCAPE2.0",11)==0 && block[1].ByteCount>=3 && bytes[0]==1)
     return bytes[1]|bytes[2]<<8;
   }
   return -1;
}

// the keys are ImageIO's, which is above this framework
-(CFDictionaryRef)copyPropertiesAtIndex:(unsigned)index options:(CFDictionaryRef)options {
   int                  delay,disposal,transparent,loops;
   NSMutableDictionary *gif;

   if(index>=_gif->ImageCount)
    return nil;
   graphicControl(_gif->SavedImages+index,&delay,&disposal,&transparent);
   gif=[NSMutableDictionary dictionaryWithObjectsAndKeys:[NSNumber numberWithDouble:MAX(delay,10)/100.0],@"DelayTime",
     [NSNumber numberWithDouble:delay/100.0],@"UnclampedDelayTime",nil];
   if((loops=loopCount(_gif->SavedImages))>=0)
    [gif setObject:[NSNumber numberWithInt:loops] forKey:@"LoopCount"];
   return (CFDictionaryRef)[[NSDictionary alloc] initWithObjectsAndKeys:gif,@"{GIF}",[NSNumber numberWithInt:_gif->SWidth],kO2ImagePropertyPixelWidth,
     [NSNumber numberWithInt:_gif->SHeight],kO2ImagePropertyPixelHeight,nil];
}

-(void)_drawFrame:(SavedImage *)frame transparent:(int)transparent {
   static const int start[4]={ 0,4,2,1 },step[4]={ 8,8,4,2 };
   GifImageDesc   *d=&frame->ImageDesc;
   ColorMapObject *map=d->ColorMap!=NULL?d->ColorMap:_gif->SColorMap;
   int             r,c,pass=0,y=0;

   if(map==NULL || frame->RasterBits==NULL)
    return;
   for(r=0;r<d->Height;r++){
    const unsigned char *raster=frame->RasterBits+(size_t)r*d->Width;

    if(!d->Interlace)
     y=r;
    if(d->Top+y<_gif->SHeight)
     for(c=0;c<d->Width && d->Left+c<_gif->SWidth;c++)
      if(raster[c]!=transparent && raster[c]<map->ColorCount){
       GifColorType *color=map->Colors+raster[c];
       O2rgba8u_BE  *pixel=_canvas+(size_t)(d->Top+y)*_gif->SWidth+d->Left+c;

       pixel->r=color->Red,pixel->g=color->Green,pixel->b=color->Blue,pixel->a=255;
      }
    if(d->Interlace)
     for(y+=step[pass];y>=d->Height && pass<3;)
      y=start[++pass];
   }
}

// a copy of the canvas after a frame, to be freed. The caller holds the lock
-(O2rgba8u_BE *)_canvasAfterFrame:(unsigned)index length:(size_t)length {
   O2rgba8u_BE *result=NULL;

   if(_canvas==NULL || index<_next){
    free(_canvas);
    _next=0;
    if((_canvas=calloc(1,length))==NULL)
     return NULL;
   }
   for(;_next<=index;_next++){
    SavedImage *frame=_gif->SavedImages+_next;
    int         delay,disposal,transparent,y;

    graphicControl(frame,&delay,&disposal,&transparent);
    // 3 puts back what was there before the frame, 2 clears its rectangle, anything else leaves it
    if(_next==index || disposal==3){
     if((result=malloc(length))==NULL)
      return NULL;
     memcpy(result,_canvas,length);
    }
    [self _drawFrame:frame transparent:transparent];
    if(disposal==3){
     O2rgba8u_BE *drawn=_canvas;

     _canvas=result;
     result=drawn;
    }
    else if(_next==index)
     memcpy(result,_canvas,length);
    if(disposal==2)
     for(y=frame->ImageDesc.Top;y<frame->ImageDesc.Top+frame->ImageDesc.Height && y<_gif->SHeight;y++)
      if(frame->ImageDesc.Left<_gif->SWidth)
       memset(_canvas+(size_t)y*_gif->SWidth+frame->ImageDesc.Left,0,
         MIN(frame->ImageDesc.Width,_gif->SWidth-frame->ImageDesc.Left)*sizeof(O2rgba8u_BE));
    if(_next!=index){
     free(result);
     result=NULL;
    }
   }
   return result;
}

// a frame draws over what the ones before it left, so an image is the whole canvas after its frame
-(O2Image *)createImageAtIndex:(unsigned)index options:(NSDictionary *)options {
   size_t       length=(size_t)_gif->SWidth*_gif->SHeight*sizeof(O2rgba8u_BE);
   O2rgba8u_BE *result;

   if(index>=_gif->ImageCount || length==0)
    return nil;
   // an image source may be used from several threads
   @synchronized(self) {
    result=[self _canvasAfterFrame:index length:length];
   }
   if(result==NULL)
    return nil;

   NSData         *bitmap=[[NSData alloc] initWithBytesNoCopy:result length:length];
   O2DataProvider *provider=O2DataProviderCreateWithCFData((CFDataRef)bitmap);
   O2ColorSpaceRef colorSpace=O2ColorSpaceCreateDeviceRGB();
   O2Image        *image=[[O2Image alloc] initWithWidth:_gif->SWidth height:_gif->SHeight bitsPerComponent:8 bitsPerPixel:32
     bytesPerRow:_gif->SWidth*sizeof(O2rgba8u_BE) colorSpace:colorSpace bitmapInfo:kO2BitmapByteOrder32Big|kO2ImageAlphaPremultipliedLast
     decoder:NULL provider:provider decode:NULL interpolate:NO renderingIntent:kO2RenderingIntentDefault];

   [colorSpace release];
   [provider release];
   [bitmap release];

   return image;
}

@end
