/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <sys/param.h>
#import <AppKit/NSBitmapImageRep-Private.h>
#import <AppKit/NSGraphicsContextFunctions.h>
#import <AppKit/NSView.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSPasteboard.h>

NSString* NSImageCompressionFactor = @"NSImageCompressionFactor";
NSString *const NSImageFrameCount = @"NSImageFrameCount";
NSString *const NSImageCurrentFrame = @"NSImageCurrentFrame";
NSString *const NSImageCurrentFrameDuration = @"NSImageCurrentFrameDuration";
NSString *const NSImageLoopCount = @"NSImageLoopCount";

static BOOL isAnimatedGIF(CGImageSourceRef source) {
   CFStringRef type=CGImageSourceGetType(source);

   return CGImageSourceGetCount(source)>1 && type!=NULL && CFEqual(type,CFSTR("com.compuserve.gif"));
}

// the keys are ImageIO's, which is above this framework
static id gifValue(CFDictionaryRef properties,NSString *key) {
   NSDictionary *gif=[(NSDictionary *)properties objectForKey:@"{GIF}"];

   return [[[gif objectForKey:key] retain] autorelease];
}

@implementation NSBitmapImageRep

+(NSArray *)imageUnfilteredFileTypes {
    return [NSArray arrayWithObjects:
            // Try to order them so the most used ones are at the top of the list
            @"png",
            @"tiff",
            @"tif",
            @"jpg",
            @"jpeg",
            @"icns",
            @"gif",
            @"bmp",
            @"PNG",
            @"TIFF",
            @"TIF",
            @"JPG",
            @"JPEG",
            @"ICNS",
            @"jpe",
            @"JPE",
            @"GIF",
            @"BMP",
            nil];
}

+(NSArray *)imageRepsWithContentsOfFile:(NSString *)path {
   NSData *data=[NSData dataWithContentsOfFile:path];

   if(data==nil)
    return nil;

   if([self canInitWithData:data])
    return [self imageRepsWithData:data];

   return nil;
}

+(void)getTIFFCompressionTypes:(const NSTIFFCompression **)types count:(NSInteger *)count {
   NSUnimplementedMethod();
}

+(NSString *)localizedNameForTIFFCompressionType:(NSTIFFCompression)type {
   NSUnimplementedMethod();
   return nil;
}

+(NSData *)TIFFRepresentationOfImageRepsInArray:(NSArray *)array {
   return [self TIFFRepresentationOfImageRepsInArray:array usingCompression:NSTIFFCompressionNone factor:0.0];
}

+(NSData *)TIFFRepresentationOfImageRepsInArray:(NSArray *)array usingCompression:(NSTIFFCompression)compression factor:(float)factor {
   NSMutableData        *result=[NSMutableData data];
   CGImageDestinationRef dest=CGImageDestinationCreateWithData((CFMutableDataRef)result,(CFStringRef)@"public.tiff",[array count],NULL);

   for(NSBitmapImageRep *bitmap in array){
    CGImageDestinationAddImage(dest,[bitmap CGImage],NULL);
   }

   CGImageDestinationFinalize(dest);
   CFRelease(dest);

   return result;
}

+(NSData *)representationOfImageRepsInArray:(NSArray *)array usingType:(NSBitmapImageFileType)type properties:(NSDictionary *)properties {
   NSUnimplementedMethod();
   return nil;
}

+(NSArray *)imageUnfilteredPasteboardTypes {
    return [NSArray arrayWithObjects:
            NSTIFFPboardType,
            nil];
}

+(BOOL)canInitWithData:(NSData *)data {
   CGImageSourceRef imageSource=CGImageSourceCreateWithData((CFDataRef)data,nil);

   if(imageSource==NULL)
    return NO;

   // A source is NULL for exactly the formats this method exists to say no to,
   // and releasing NULL is a crash.
   CGImageSourceRelease(imageSource);
   return YES;
}

+(NSArray *)imageRepsWithData:(NSData *)data {
   NSMutableArray *result=[NSMutableArray array];
   CGImageSourceRef imageSource=CGImageSourceCreateWithData((CFDataRef)data,nil);

   if(imageSource==nil)
    return nil;

   // an animated GIF is one representation with frames
   if(isAnimatedGIF(imageSource)){
    NSBitmapImageRep *animated=[[[self alloc] initWithData:data] autorelease];

    CGImageSourceRelease(imageSource);
    return animated!=nil?[NSArray arrayWithObject:animated]:result;
   }

   size_t i,count=CGImageSourceGetCount(imageSource);

   for(i=0;i<count;i++){
    CGImageRef cgImage=CGImageSourceCreateImageAtIndex(imageSource,i,nil);

    if(cgImage==nil)
     break;

    // A source need not carry properties at all, and both CFDictionaryGetValue
    // and CFRelease crash on NULL. Without resolution the natural size stands.
    CFDictionaryRef properties=CGImageSourceCopyPropertiesAtIndex(imageSource,i,nil);
    NSNumber        *xres=nil;
    NSNumber        *yres=nil;

    if(properties!=NULL){
     xres=[[(id)CFDictionaryGetValue(properties,kCGImagePropertyDPIWidth) copy] autorelease];
     yres=[[(id)CFDictionaryGetValue(properties,kCGImagePropertyDPIHeight) copy] autorelease];
     CFRelease(properties);
    }

    NSBitmapImageRep *imageRep=[[self alloc] initWithCGImage:cgImage];
    NSSize size={ CGImageGetWidth(cgImage),CGImageGetHeight(cgImage) };

    CGImageRelease(cgImage);

    if(xres!=nil && [xres doubleValue]>0)
     size.width*=72.0/[xres doubleValue];

    if(yres!=nil && [yres doubleValue]>0)
     size.height*=72.0/[yres doubleValue];

    [imageRep setSize:size];

    if(imageRep!=nil)
     [result addObject:imageRep];

       [imageRep release];
}

   CGImageSourceRelease(imageSource);

   return result;
}

+imageRepWithData:(NSData *)data {
   return [[[self alloc] initWithData:data] autorelease];
}

-initWithBitmapDataPlanes:(unsigned char **)planes pixelsWide:(NSInteger)width pixelsHigh:(NSInteger)height bitsPerSample:(NSInteger)bitsPerSample samplesPerPixel:(NSInteger)samplesPerPixel hasAlpha:(BOOL)hasAlpha isPlanar:(BOOL)isPlanar colorSpaceName:(NSString *)colorSpaceName bitmapFormat:(NSBitmapFormat)bitmapFormat bytesPerRow:(NSInteger)bytesPerRow bitsPerPixel:(NSInteger)bitsPerPixel {
   NSInteger i,numberOfPlanes=isPlanar?samplesPerPixel:1;

   _size=NSMakeSize(width,height);
   _colorSpaceName=[colorSpaceName copy];
   _bitsPerSample=bitsPerSample;
   _pixelsWide=width;
   _pixelsHigh=height;
   _hasAlpha=hasAlpha;

   _samplesPerPixel=samplesPerPixel;
   _isPlanar=isPlanar;
   _bitmapFormat=bitmapFormat;

   if(bitsPerPixel!=0)
    _bitsPerPixel=bitsPerPixel;
   else
    _bitsPerPixel=_bitsPerSample*_samplesPerPixel;

   if(bytesPerRow!=0)
    _bytesPerRow=bytesPerRow;
   else
    _bytesPerRow=(_bitsPerPixel*_pixelsWide+7)/8;

   _freeWhenDone=NO;
   if(planes==NULL)
    _freeWhenDone=YES;
   else {
    int i;

    for(i=0;i<numberOfPlanes;i++)
     if(planes[i]!=NULL)
      break;

    if(i==numberOfPlanes)
     _freeWhenDone=YES;
   }

   _bitmapPlanes=NSZoneCalloc(NULL,numberOfPlanes,sizeof(unsigned char *));
   for(i=0;i<numberOfPlanes;i++){
    if(!_freeWhenDone)
     _bitmapPlanes[i]=planes[i];
    else
     _bitmapPlanes[i]=NSZoneCalloc(NULL,_bytesPerRow*_pixelsHigh,1);
   }

   return self;
}

-initWithBitmapDataPlanes:(unsigned char **)planes pixelsWide:(NSInteger)width pixelsHigh:(NSInteger)height bitsPerSample:(NSInteger)bitsPerSample samplesPerPixel:(NSInteger)samplesPerPixel hasAlpha:(BOOL)hasAlpha isPlanar:(BOOL)isPlanar colorSpaceName:(NSString *)colorSpaceName bytesPerRow:(NSInteger)bytesPerRow bitsPerPixel:(NSInteger)bitsPerPixel {
   return [self initWithBitmapDataPlanes:planes pixelsWide:width pixelsHigh:height bitsPerSample:bitsPerSample samplesPerPixel:samplesPerPixel hasAlpha:hasAlpha isPlanar:isPlanar colorSpaceName:colorSpaceName bitmapFormat:0 bytesPerRow:bytesPerRow bitsPerPixel:bitsPerPixel];
}

-initForIncrementalLoad {
   NSUnimplementedMethod();
   return nil;
}

-initWithFocusedViewRect:(NSRect)rect {
   CGContextRef graphicsPort=NSCurrentGraphicsPort();

   if(graphicsPort==NULL){
    [self release];
    return nil;
   }

   [self initWithData:(NSData *)CGContextCaptureBitmap(graphicsPort,rect)];

   return self;
}


-initWithData:(NSData *)data {
   CGImageSourceRef imageSource=CGImageSourceCreateWithData((CFDataRef)data,nil);

   if(imageSource==nil){
    [self release];
    return nil;
   }

   CGImageRef       cgImage=CGImageSourceCreateImageAtIndex(imageSource,0,nil);

   if(cgImage==nil){
    CGImageSourceRelease(imageSource);
    [self release];
    return nil;
   }

   CFDictionaryRef properties=CGImageSourceCopyPropertiesAtIndex(imageSource,0,nil);
   NSNumber        *xres=nil;
   NSNumber        *yres=nil;

   if(properties!=NULL){
    xres=[[(id)CFDictionaryGetValue(properties,kCGImagePropertyDPIWidth) copy] autorelease];
    yres=[[(id)CFDictionaryGetValue(properties,kCGImagePropertyDPIHeight) copy] autorelease];
    CFRelease(properties);
   }

   if((self=[self initWithCGImage:cgImage])==nil){
    CGImageRelease(cgImage);
    CGImageSourceRelease(imageSource);
    return nil;
   }
   if(isAnimatedGIF(imageSource)){
    CFDictionaryRef first=CGImageSourceCopyPropertiesAtIndex(imageSource,0,nil);
    NSNumber       *loops=gifValue(first,@"LoopCount");

    _frames=CFRetain(imageSource);
    [self setProperty:NSImageFrameCount withValue:[NSNumber numberWithUnsignedLong:CGImageSourceGetCount(imageSource)]];
    [self setProperty:NSImageLoopCount withValue:loops!=nil?loops:[NSNumber numberWithInt:0]];
    [self _showFrame:0];
    if(first!=NULL)
     CFRelease(first);
   }
   CGImageSourceRelease(imageSource);

   CGImageRelease(cgImage);

   if(xres!=nil && [xres doubleValue]>0)
    _size.width*=72.0/[xres doubleValue];

   if(yres!=nil && [yres doubleValue]>0)
    _size.height*=72.0/[yres doubleValue];

   return self;
}

-initWithContentsOfFile:(NSString *)path {
   NSData *data=[NSData dataWithContentsOfFile:path];

   if(data==nil){
    [self release];
    return nil;
   }

   return [self initWithData:data];
}

-(void)createBitmapIfNeeded {
   if(_bitmapPlanes==NULL){
    _freeWhenDone=YES;
    _bitmapPlanes=NSZoneCalloc(NULL,1,sizeof(unsigned char *));
    _bitmapPlanes[0]=NSZoneCalloc(NULL,_bytesPerRow*_pixelsHigh,1);

    if(_cgImage!=NULL){
     CGBitmapInfo         bitmapInfo=CGImageGetBitmapInfo(_cgImage);
     CGDataProviderRef    provider=CGImageGetDataProvider(_cgImage);
// FIXME: inefficient but there is no API to get mutable bytes out of an image or image source
     CFDataRef            bitmapData=CGDataProviderCopyData(provider);
     const unsigned char *bytes=CFDataGetBytePtr(bitmapData);
     NSInteger                  i,length=_bytesPerRow*_pixelsHigh;

     // default order is component order, the same bytes as 32Big
     if(bitmapInfo==(kCGImageAlphaPremultipliedLast|kCGBitmapByteOrder32Big) || bitmapInfo==kCGImageAlphaPremultipliedLast){
     for(i=0;i<length;i++)
      _bitmapPlanes[0][i]=bytes[i];
     }
     else {
      for(i=0;i<length;i+=4){
       unsigned char b=bytes[i+0];
       unsigned char g=bytes[i+1];
       unsigned char r=bytes[i+2];
       unsigned char a=bytes[i+3];

       _bitmapPlanes[0][i+0]=r;
       _bitmapPlanes[0][i+1]=g;
       _bitmapPlanes[0][i+2]=b;
       _bitmapPlanes[0][i+3]=a;
      }
     }
     CFRelease(bitmapData);
    }
   }
}

-initWithCGImage:(CGImageRef)cgImage {
   _cgImage=CGImageRetain(cgImage);
   _size.width=CGImageGetWidth(_cgImage);
   _size.height=CGImageGetHeight(_cgImage);

   CGColorSpaceRef colorSpace=CGImageGetColorSpace(_cgImage);

   // FIXME:
   _colorSpaceName=NSDeviceRGBColorSpace;
   _bitsPerSample=CGImageGetBitsPerComponent(_cgImage);
   _pixelsWide=CGImageGetWidth(_cgImage);
   _pixelsHigh=CGImageGetHeight(_cgImage);

   switch(CGImageGetAlphaInfo(_cgImage)){
    case kCGImageAlphaPremultipliedLast:
    case kCGImageAlphaPremultipliedFirst:
    case kCGImageAlphaLast:
    case kCGImageAlphaFirst:
     _hasAlpha=YES;
     break;
    default:
     _hasAlpha=NO;
     break;
   }

   _samplesPerPixel=CGColorSpaceGetNumberOfComponents(colorSpace);
   if(_hasAlpha)
    _samplesPerPixel++;
   _isPlanar=NO;
   _bitmapFormat=0;
   if(CGImageGetBitmapInfo(_cgImage)&kCGBitmapFloatComponents){
    _bitmapFormat|=NSFloatingPointSamplesBitmapFormat;
   }
   switch(CGImageGetAlphaInfo(_cgImage)){
    case kCGImageAlphaNone:
     break;
    case kCGImageAlphaPremultipliedLast:
     break;
    case kCGImageAlphaPremultipliedFirst:
     _bitmapFormat|=NSAlphaFirstBitmapFormat;
     break;
    case kCGImageAlphaLast:
     _bitmapFormat|=NSAlphaNonpremultipliedBitmapFormat;
     break;
    case kCGImageAlphaFirst:
     _bitmapFormat|=NSAlphaFirstBitmapFormat;
     _bitmapFormat|=NSAlphaNonpremultipliedBitmapFormat;
     break;
    case kCGImageAlphaNoneSkipLast:
    case kCGImageAlphaNoneSkipFirst:
     break;
    case kCGImageAlphaOnly:
     break;
   }

   _bitsPerPixel=CGImageGetBitsPerPixel(_cgImage);
   _bytesPerRow=CGImageGetBytesPerRow(_cgImage);
   _freeWhenDone=NO;

//   [self createBitmapIfNeeded];

   return self;
}


-(void)_dropBitmap {
   if(_freeWhenDone){
    if(_bitmapPlanes!=NULL){
     NSInteger i,numberOfPlanes=[self numberOfPlanes];

     for(i=0;i<numberOfPlanes;i++)
      if(_bitmapPlanes[i]!=NULL)
       NSZoneFree(NULL,_bitmapPlanes[i]);

}
   }
    if(_bitmapPlanes!=NULL){
    NSZoneFree(NULL,_bitmapPlanes);
    }
   _bitmapPlanes=NULL;
   _freeWhenDone=NO;
}

-(void)dealloc {
   [self _dropBitmap];
   CGImageRelease(_cgImage);
   [_properties release];
   if(_frames!=NULL)
    CFRelease(_frames);
   [super dealloc];
}

// every frame of a GIF has the size of the whole image
-(void)_showFrame:(NSUInteger)index {
   CGImageSourceRef source=(CGImageSourceRef)_frames;
   CGImageRef       image=index<CGImageSourceGetCount(source)?CGImageSourceCreateImageAtIndex(source,index,nil):NULL;

   if(image==NULL)
    return;

   CFDictionaryRef properties=CGImageSourceCopyPropertiesAtIndex(source,index,nil);
   NSNumber       *delay=gifValue(properties,@"DelayTime");

   [self _dropBitmap];
   CGImageRelease(_cgImage);
   _cgImage=image;
   _bytesPerRow=CGImageGetBytesPerRow(image);
   [_properties setObject:[NSNumber numberWithUnsignedLong:index] forKey:NSImageCurrentFrame];
   [_properties setObject:delay!=nil?delay:[NSNumber numberWithFloat:0.1f] forKey:NSImageCurrentFrameDuration];
   if(properties!=NULL)
    CFRelease(properties);
}


-(NSInteger)incrementalLoadFromData:(NSData *)data complete:(BOOL)complete {
   NSUnimplementedMethod();
   return 0;
}


-(NSInteger)bitsPerPixel {
   return _bitsPerPixel;
}

-(NSInteger)samplesPerPixel {
   return _samplesPerPixel;
}

-(NSInteger)bytesPerRow {
   return _bytesPerRow;
}

-(BOOL)isPlanar {
   return _isPlanar;
}

-(NSInteger)numberOfPlanes {
   return _isPlanar?_samplesPerPixel:1;
}

-(NSInteger)bytesPerPlane {
   return _bytesPerPlane;
}

-(NSBitmapFormat)bitmapFormat {
   return _bitmapFormat;
}

-(unsigned char *)bitmapData {
   [self createBitmapIfNeeded];

   return _bitmapPlanes[0];
}

-(void)getBitmapDataPlanes:(unsigned char **)planes {
   [self createBitmapIfNeeded];

   NSInteger i,numberOfPlanes=[self numberOfPlanes];

   for(i=0;i<numberOfPlanes;i++)
    planes[i]=_bitmapPlanes[i];

   for(;i<5;i++)
    planes[i]=NULL;
}

// where sample s of the pixel starts, as a plane and a bit offset
-(unsigned char *)_pdPlaneForSample:(NSInteger)s atX:(NSInteger)x y:(NSInteger)y bit:(NSInteger *)bit {
   if(x<0 || x>=[self pixelsWide] || y<0 || y>=[self pixelsHigh])
    [NSException raise:NSRangeException format:@"pixel (%ld, %ld) is outside a bitmap of %ld by %ld",(long)x,(long)y,(long)[self pixelsWide],(long)[self pixelsHigh]];
   [self createBitmapIfNeeded];
   // the unused part of an RGBX pixel comes first when the format puts alpha first
   NSInteger padding=(!_isPlanar && !_hasAlpha && (_bitmapFormat&NSAlphaFirstBitmapFormat)) ? _bitsPerPixel-_samplesPerPixel*_bitsPerSample : 0;
   *bit=_isPlanar ? x*_bitsPerPixel : x*_bitsPerPixel+padding+s*_bitsPerSample;
   unsigned char *plane=_bitmapPlanes[_isPlanar ? s : 0];
   return plane==NULL ? NULL : plane+_bytesPerRow*y;
}

// samples narrower than a byte are packed from the high bit down, wider ones are in the machine's byte order
-(void)getPixel:(NSUInteger[])pixel atX:(NSInteger)x y:(NSInteger)y
{
   for(NSInteger s=0;s<_samplesPerPixel;s++){
    NSInteger bit;
    unsigned char *row=[self _pdPlaneForSample:s atX:x y:y bit:&bit];

    pixel[s]=0;
    if(row==NULL)
     continue;
    if(_bitsPerSample>=8)
     memcpy(&pixel[s],row+bit/8,MIN(_bitsPerSample/8,(NSInteger)sizeof(NSUInteger)));
    else
     pixel[s]=(row[bit/8]>>(8-_bitsPerSample-bit%8))&((1<<_bitsPerSample)-1);
   }
}

-(void)setPixel:(NSUInteger[])pixel atX:(NSInteger)x y:(NSInteger)y
{
   for(NSInteger s=0;s<_samplesPerPixel;s++){
    NSInteger bit;
    unsigned char *row=[self _pdPlaneForSample:s atX:x y:y bit:&bit];

    if(row==NULL)
     continue;
    if(_bitsPerSample>=8)
     memcpy(row+bit/8,&pixel[s],MIN(_bitsPerSample/8,(NSInteger)sizeof(NSUInteger)));
    else {
     NSInteger shift=8-_bitsPerSample-bit%8;
     unsigned char mask=((1<<_bitsPerSample)-1)<<shift;

     row[bit/8]=(row[bit/8]&~mask)|((pixel[s]<<shift)&mask);
    }
   }
}

-(NSColor *)colorAtX:(NSInteger)x y:(NSInteger)y {
   if(x<0 || x>=[self pixelsWide] || y<0 || y>=[self pixelsHigh])
    return nil;

   NSUInteger pixel[_samplesPerPixel];
   CGFloat    c[MAX(_samplesPerPixel,5)];
   NSInteger  i,n=_samplesPerPixel-(_hasAlpha ? 1 : 0);
   CGFloat    alpha=1;

   [self getPixel:pixel atX:x y:y];
   for(i=0;i<_samplesPerPixel;i++){
    if((_bitmapFormat&NSFloatingPointSamplesBitmapFormat) && _bitsPerSample==32){
     float f;
     memcpy(&f,&pixel[i],sizeof(f));
     c[i]=f;
    }
    else
     c[i]=(CGFloat)pixel[i]/(CGFloat)(_bitsPerSample>=64 ? NSUIntegerMax : (1UL<<_bitsPerSample)-1);
   }
   if(_hasAlpha){
    if(_bitmapFormat&NSAlphaFirstBitmapFormat){
     alpha=c[0];
     for(i=0;i<n;i++)
      c[i]=c[i+1];
    }
    else
     alpha=c[n];
    if(!(_bitmapFormat&NSAlphaNonpremultipliedBitmapFormat))
     for(i=0;i<n;i++)
      c[i]=alpha>0 ? MIN(1.0,c[i]/alpha) : 0;
   }

   NSString *space=[self colorSpaceName];
   if(n==1){
    // a black scale stores ink, zero is white
    if([space isEqual:NSCalibratedBlackColorSpace] || [space isEqual:NSDeviceBlackColorSpace])
     c[0]=1-c[0];
    if([space isEqual:NSDeviceWhiteColorSpace] || [space isEqual:NSDeviceBlackColorSpace])
     return [NSColor colorWithDeviceWhite:c[0] alpha:alpha];
    return [NSColor colorWithCalibratedWhite:c[0] alpha:alpha];
   }
   if(n==4)
    return [NSColor colorWithDeviceCyan:c[0] magenta:c[1] yellow:c[2] black:c[3] alpha:alpha];
   if(n!=3)
    return nil;
   if([space isEqual:NSDeviceRGBColorSpace])
    return [NSColor colorWithDeviceRed:c[0] green:c[1] blue:c[2] alpha:alpha];
   return [NSColor colorWithCalibratedRed:c[0] green:c[1] blue:c[2] alpha:alpha];
}

-(void)setColor:(NSColor *)color atX:(NSInteger)x y:(NSInteger)y
{
    // Convert the color to a compatible format
   color=[color colorUsingColorSpaceName:[self colorSpaceName]];

   NSInteger i,numberOfComponents=[color numberOfComponents];
   CGFloat   components[numberOfComponents];
   NSUInteger pixels[MAX(numberOfComponents,_samplesPerPixel)];

   memset(pixels,0,sizeof(pixels));

    // Extract the RGBA components
   [color getComponents:components];

    if(!_hasAlpha) {
        // No alpha - then drop the component count
        numberOfComponents--;
    } else {
        // Deal with the alpha component
        if((_bitmapFormat & NSAlphaNonpremultipliedBitmapFormat) == NO) { // premultiplied
            CGFloat alpha=components[numberOfComponents-1];

            // Multiply through the alpha
            for(i=0;i<numberOfComponents-1;i++) {
                components[i]*=alpha;
            }
        }

        if(_bitmapFormat&NSAlphaFirstBitmapFormat) {
            // Swap the location of the alpha component
            CGFloat alpha=components[numberOfComponents-1];

            for(i=numberOfComponents;--i>=1;) {
                components[i]=components[i-1];
            }
            components[0]=alpha;
        }
    }

    if(_bitmapFormat&NSFloatingPointSamplesBitmapFormat){
        for(i=0;i<numberOfComponents;i++) {
            float f=MAX(0.0f,MIN(1.0f,components[i])); // clamp just in case
            memcpy(&pixels[i],&f,sizeof(f));
        }
    } else {
        NSInteger maxValue=(1L<<[self bitsPerSample])-1;

        for(i=0;i<numberOfComponents;i++){
            pixels[i]=MAX(0,MIN(maxValue,(NSInteger)(components[i]*maxValue+0.5))); // clamp just in case
        }
   }

   [self setPixel:pixels atX:x y:y];
}

-valueForProperty:(NSString *)property {
   return [_properties objectForKey:property];
}

-(void)setProperty:(NSString *)property withValue:value {
   if(_frames!=NULL && [property isEqualToString:NSImageCurrentFrame]){
    [self _showFrame:[value unsignedIntegerValue]];
    return;
   }
   if(_properties==nil)
    _properties=[[NSMutableDictionary alloc] init];
   if(value!=nil)
    [_properties setObject:value forKey:property];
   else
    [_properties removeObjectForKey:property];
}

-(void)colorizeByMappingGray:(CGFloat)gray toColor:(NSColor *)color blackMapping:(NSColor *)blackMapping whiteMapping:(NSColor *)whiteMapping {
   NSUnimplementedMethod();
}

-(void)getCompression:(NSTIFFCompression *)compression factor:(float *)factor {
   NSUnimplementedMethod();
}

-(void)setCompression:(NSTIFFCompression)compression factor:(float)factor {
   NSUnimplementedMethod();
}

-(BOOL)canBeCompressedUsing:(NSTIFFCompression)compression {
   NSUnimplementedMethod();
   return NO;
}

-(NSData *)representationUsingType:(NSBitmapImageFileType)type properties:(NSDictionary *)properties {
   CFStringRef uti;

   switch(type){

    case NSTIFFFileType:
     uti=(CFStringRef)@"public.tiff";
     break;

    case NSBMPFileType:
     uti=(CFStringRef)@"com.microsoft.bmp";
     break;

    case NSGIFFileType:
     uti=(CFStringRef)@"com.compuserve.gif";
     break;

    case NSJPEGFileType:
     uti=(CFStringRef)@"public.jpeg";
     break;

    case NSPNGFileType:
     uti=(CFStringRef)@"public.png";
     break;

    case NSJPEG2000FileType:
     uti=(CFStringRef)@"public.jpeg-2000";
     break;

    default:
     return nil;
   }

    int dpi = 72;
    if (_size.width > 0) {
        dpi = ceilf(72 * _pixelsWide / _size.width);
    }
   NSMutableData        *result=[NSMutableData data];
    // Convert the NS options to CG options - just NSImageCompressionFactor for now
    NSDictionary *CGProperties = [NSMutableDictionary dictionary];

    [CGProperties setValue: [NSNumber numberWithInt: dpi] forKey: (id)kCGImageDestinationDPI];

    if ([properties count]) {
        id compressionFactor = [properties valueForKey:NSImageCompressionFactor];
        if (compressionFactor) {
            [CGProperties setValue:compressionFactor forKey:(id)kCGImageDestinationLossyCompressionQuality];
        }
    }
   CGImageDestinationRef dest=CGImageDestinationCreateWithData((CFMutableDataRef)result,uti,1,(CFDictionaryRef)CGProperties);

   CGImageDestinationAddImage(dest,[self CGImage],(CFDictionaryRef)CGProperties);

   CGImageDestinationFinalize(dest);
   CFRelease(dest);

   return result;
}

-(NSData *)TIFFRepresentation {
   return [self TIFFRepresentationUsingCompression:NSTIFFCompressionNone factor:0.0];
}

-(NSData *)TIFFRepresentationUsingCompression:(NSTIFFCompression)compression factor:(float)factor {
   return [[self class] TIFFRepresentationOfImageRepsInArray:[NSArray arrayWithObject:self]
                                            usingCompression:compression
                                                      factor:factor];
}

-(CGImageRef)createCGImageIfNeeded {
   if(_cgImage!=NULL)
    return CGImageRetain(_cgImage);

   if(_isPlanar)
    NSUnimplementedMethod();

  CGDataProviderRef provider=CGDataProviderCreateWithData(NULL,_bitmapPlanes[0],_bytesPerRow*_pixelsHigh,NULL);

  CGImageRef image=CGImageCreate(_pixelsWide,_pixelsHigh,_bitsPerSample,_bitsPerPixel,_bytesPerRow,[self CGColorSpace],
     [self CGBitmapInfo],provider,NULL,NO,kCGRenderingIntentDefault);

   CGDataProviderRelease(provider);

  return image;
}

-(CGImageRef)CGImage {
   if(_cgImage!=NULL)
    return _cgImage;

   return (CGImageRef)[(id)[self createCGImageIfNeeded] autorelease];
}

-(BOOL)draw {
   CGContextRef context=NSCurrentGraphicsPort();
   NSSize size=[self size];
   CGImageRef image=[self createCGImageIfNeeded];

   CGContextDrawImage(context,NSMakeRect(0,0,size.width,size.height),image);

   CGImageRelease(image);

   return YES;
}

// the colour space the samples are in, from the rep's colour space name
-(NSColorSpace *)colorSpace {
   if([_colorSpaceName isEqualToString:NSDeviceWhiteColorSpace] || [_colorSpaceName isEqualToString:NSDeviceBlackColorSpace])
    return [NSColorSpace deviceGrayColorSpace];
   if([_colorSpaceName isEqualToString:NSCalibratedWhiteColorSpace] || [_colorSpaceName isEqualToString:NSCalibratedBlackColorSpace])
    return [NSColorSpace genericGrayColorSpace];
   if([_colorSpaceName isEqualToString:NSCalibratedRGBColorSpace])
    return [NSColorSpace genericRGBColorSpace];
   return [NSColorSpace deviceRGBColorSpace];
}

-(CGColorSpaceRef)CGColorSpace {
   if([_colorSpaceName isEqualToString:NSDeviceRGBColorSpace])
    return (CGColorSpaceRef)[(id)CGColorSpaceCreateDeviceRGB() autorelease];
   if([_colorSpaceName isEqualToString:NSCalibratedRGBColorSpace])
    return (CGColorSpaceRef)[(id)CGColorSpaceCreateDeviceRGB() autorelease];

   return NULL;
}

-(CGBitmapInfo)CGBitmapInfo {
   CGBitmapInfo result=kCGBitmapByteOrderDefault;

   // a pixel wider than its samples carries a padding byte, as Wine's 3-sample 32-bit reps do
   if(![self hasAlpha])
    result|=([self bitsPerPixel]>[self samplesPerPixel]*[self bitsPerSample])?
     ((_bitmapFormat&NSAlphaFirstBitmapFormat)?kCGImageAlphaNoneSkipFirst:kCGImageAlphaNoneSkipLast):kCGImageAlphaNone;
   else {
    if(_bitmapFormat&NSAlphaFirstBitmapFormat){
     if(_bitmapFormat&NSAlphaNonpremultipliedBitmapFormat)
      result|=kCGImageAlphaFirst;
     else
      result|=kCGImageAlphaPremultipliedFirst;
    }
    else {
     if(_bitmapFormat&NSAlphaNonpremultipliedBitmapFormat)
      result|=kCGImageAlphaLast;
     else
      result|=kCGImageAlphaPremultipliedLast;
    }
   }
   if(_bitmapFormat&NSFloatingPointSamplesBitmapFormat)
    result|=kCGBitmapFloatComponents;

   return result;
}

@end
