// SPDX-License-Identifier: MIT
// CATextLayer, a layer that holds a string and how to set it; the text is not drawn into the contents yet
#import <QuartzCore/CATextLayer.h>

NSString *const kCAAlignmentNatural = @"natural";
NSString *const kCAAlignmentLeft = @"left";
NSString *const kCAAlignmentRight = @"right";
NSString *const kCAAlignmentCenter = @"center";
NSString *const kCAAlignmentJustified = @"justified";
NSString *const kCATruncationNone = @"none";
NSString *const kCATruncationStart = @"start";
NSString *const kCATruncationEnd = @"end";
NSString *const kCATruncationMiddle = @"middle";

@implementation CATextLayer

-init {
   if ((self = [super init])) {
      _fontSize = 36;
      _truncationMode = [kCATruncationNone retain];
      _alignmentMode = [kCAAlignmentNatural retain];
   }
   return self;
}

-(void)dealloc {
   [_string release];
   if (_font) CFRelease(_font);
   CGColorRelease(_foregroundColor);
   [_truncationMode release];
   [_alignmentMode release];
   [super dealloc];
}

-string { return _string; }
-(void)setString:value {
   value=[value copy];
   [_string release];
   _string=value;
   [self setNeedsDisplay];
}

-(CFTypeRef)font { return _font; }
-(void)setFont:(CFTypeRef)value {
   if (value) CFRetain(value);
   if (_font) CFRelease(_font);
   _font=value;
   [self setNeedsDisplay];
}

-(CGFloat)fontSize { return _fontSize; }
-(void)setFontSize:(CGFloat)value { _fontSize=value; [self setNeedsDisplay]; }

-(CGColorRef)foregroundColor { return _foregroundColor; }
-(void)setForegroundColor:(CGColorRef)value {
   CGColorRetain(value);
   CGColorRelease(_foregroundColor);
   _foregroundColor=value;
   [self setNeedsDisplay];
}

-(BOOL)isWrapped { return _wrapped; }
-(void)setWrapped:(BOOL)value { _wrapped=value; [self setNeedsDisplay]; }

-(NSString *)truncationMode { return _truncationMode; }
-(void)setTruncationMode:(NSString *)value {
   value=[value copy];
   [_truncationMode release];
   _truncationMode=value;
}

-(NSString *)alignmentMode { return _alignmentMode; }
-(void)setAlignmentMode:(NSString *)value {
   value=[value copy];
   [_alignmentMode release];
   _alignmentMode=value;
}

-(BOOL)allowsFontSubpixelQuantization { return _allowsFontSubpixelQuantization; }
-(void)setAllowsFontSubpixelQuantization:(BOOL)value { _allowsFontSubpixelQuantization=value; }

@end
