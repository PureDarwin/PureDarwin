// SPDX-License-Identifier: MIT
#import <QuartzCore/CAGradientLayer.h>
#import <CoreGraphics/CGGradient.h>
#include <math.h>
#include <stdlib.h>

CAGradientLayerType const kCAGradientLayerAxial = @"axial";
CAGradientLayerType const kCAGradientLayerRadial = @"radial";
CAGradientLayerType const kCAGradientLayerConic = @"conic";

@implementation CAGradientLayer
@synthesize colors = _colors, locations = _locations;
@synthesize startPoint = _startPoint, endPoint = _endPoint, type = _type;

- (instancetype)init {
    self = [super init];
    if (self) {
        _startPoint = CGPointMake(0.5, 0);
        _endPoint = CGPointMake(0.5, 1);
        _type = [kCAGradientLayerAxial copy];
    }
    return self;
}

- (void)dealloc {
    [_colors release];
    [_locations release];
    [_type release];
    [super dealloc];
}

- (void)drawInContext:(CGContextRef)context {
    NSUInteger count = [_colors count];
    if (count < 2 || count > 4096 || [_type isEqualToString:kCAGradientLayerConic])
        return;

    CGFloat *locations = NULL;
    if ([_locations count] == count) {
        locations = calloc(count, sizeof(*locations));
        if (!locations)
            return;
        for (NSUInteger i = 0; i < count; i++)
            locations[i] = [[_locations objectAtIndex:i] doubleValue];
    }

    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGGradientRef gradient = CGGradientCreateWithColors(space, (CFArrayRef)_colors, locations);
    free(locations);
    CGColorSpaceRelease(space);
    if (!gradient)
        return;

    CGRect bounds = [self bounds];
    CGPoint start = CGPointMake(bounds.origin.x + _startPoint.x * bounds.size.width,
                                bounds.origin.y + _startPoint.y * bounds.size.height);
    CGPoint end = CGPointMake(bounds.origin.x + _endPoint.x * bounds.size.width,
                              bounds.origin.y + _endPoint.y * bounds.size.height);
    CGGradientDrawingOptions options = kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation;
    if ([_type isEqualToString:kCAGradientLayerRadial])
        CGContextDrawRadialGradient(context, gradient, start, 0, start, hypot(end.x - start.x, end.y - start.y), options);
    else
        CGContextDrawLinearGradient(context, gradient, start, end, options);
    CGGradientRelease(gradient);
}

- (void)display {
    CGRect bounds = [self bounds];
    CGFloat scale = [self contentsScale];
    if (!isfinite(scale) || scale <= 0)
        scale = 1;
    CGFloat width = ceil(bounds.size.width * scale);
    CGFloat height = ceil(bounds.size.height * scale);
    if (width <= 0 || height <= 0 || width > 8192 || height > 8192 ||
        !isfinite(width) || !isfinite(height) || [_colors count] < 2) {
        [self setContents:nil];
        return;
    }
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef bitmap = CGBitmapContextCreate(NULL, (size_t)width, (size_t)height, 8, (size_t)width * 4, space,
        kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little);
    CGColorSpaceRelease(space);
    if (!bitmap)
        return;
    CGContextScaleCTM(bitmap, scale, scale);
    CGContextTranslateCTM(bitmap, -bounds.origin.x, -bounds.origin.y);
    [self drawInContext:bitmap];
    CGImageRef image = CGBitmapContextCreateImage(bitmap);
    CGContextRelease(bitmap);
    if (image) {
        [self setContents:(id)image];
        CGImageRelease(image);
    }
}

- (void)setColors:(NSArray *)value { value = [value copy]; [_colors release]; _colors = value; [self display]; }
- (void)setLocations:(NSArray *)value { value = [value copy]; [_locations release]; _locations = value; [self display]; }
- (void)setStartPoint:(CGPoint)value { _startPoint = value; [self display]; }
- (void)setEndPoint:(CGPoint)value { _endPoint = value; [self display]; }
- (void)setType:(CAGradientLayerType)value { value = [value copy]; [_type release]; _type = value; [self display]; }
- (void)setBounds:(CGRect)value { [super setBounds:value]; [self display]; }
- (void)setContentsScale:(CGFloat)value { [super setContentsScale:value]; [self display]; }
@end
