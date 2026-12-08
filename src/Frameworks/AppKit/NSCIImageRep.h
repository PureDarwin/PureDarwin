#import <AppKit/NSImageRep.h>
#import <QuartzCore/CIImage.h>

@class NSBitmapImageRep;

@interface CIImage (CIImageRepAdditions)
- initWithBitmapImageRep:(NSBitmapImageRep *)bitmapImageRep;
- (CGImageRef)_pdCGImage;
@end

// an image representation that draws a Core Image image
@interface NSCIImageRep : NSImageRep {
    CIImage *_ciImage;
}
+ (instancetype)imageRepWithCIImage:(CIImage *)image;
- (instancetype)initWithCIImage:(CIImage *)image;
@property (readonly, strong) CIImage *CIImage;
@end
