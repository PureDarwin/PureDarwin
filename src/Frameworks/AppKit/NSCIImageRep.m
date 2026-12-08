#import <AppKit/NSCIImageRep.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSBitmapImageRep.h>
#import <AppKit/NSGraphicsContext.h>

@implementation CIImage(CIImageRepAdditions)

-initWithBitmapImageRep:(NSBitmapImageRep *)bitmapImageRep {
   return [self initWithCGImage:[bitmapImageRep CGImage]];
}

-(CGImageRef)_pdCGImage {
   return _cgImage;
}

@end

@implementation NSCIImageRep

+ (instancetype)imageRepWithCIImage:(CIImage *)image
{
    return [[[self alloc] initWithCIImage:image] autorelease];
}

- (instancetype)initWithCIImage:(CIImage *)image
{
    if ((self = [super init]) == nil)
        return nil;
    _ciImage = [image retain];
    [self setSize:[image extent].size];
    return self;
}

- (void)dealloc
{
    [_ciImage release];
    [super dealloc];
}

- (CIImage *)CIImage
{
    return _ciImage;
}

// the image is drawn through its bitmap, the only kind of CIImage here
- (BOOL)draw
{
    CGImageRef image = [_ciImage _pdCGImage];
    NSSize size = [self size];

    if (image == NULL)
        return NO;
    CGContextDrawImage([[NSGraphicsContext currentContext] CGContext], CGRectMake(0, 0, size.width, size.height), image);
    return YES;
}

@end
