// SPDX-License-Identifier: MIT
// CATextLayer, a layer that holds a string and how to set it
#import <QuartzCore/CALayer.h>

extern NSString *const kCAAlignmentNatural;
extern NSString *const kCAAlignmentLeft;
extern NSString *const kCAAlignmentRight;
extern NSString *const kCAAlignmentCenter;
extern NSString *const kCAAlignmentJustified;
extern NSString *const kCATruncationNone;
extern NSString *const kCATruncationStart;
extern NSString *const kCATruncationEnd;
extern NSString *const kCATruncationMiddle;

@interface CATextLayer : CALayer {
    id _string;
    CFTypeRef _font;
    CGFloat _fontSize;
    CGColorRef _foregroundColor;
    BOOL _wrapped;
    NSString *_truncationMode;
    NSString *_alignmentMode;
    BOOL _allowsFontSubpixelQuantization;
}

@property(copy) id string;
@property CFTypeRef font;
@property CGFloat fontSize;
@property CGColorRef foregroundColor;
@property(getter=isWrapped) BOOL wrapped;
@property(copy) NSString *truncationMode;
@property(copy) NSString *alignmentMode;
@property BOOL allowsFontSubpixelQuantization;

@end
