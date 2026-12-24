/* Copyright (c) 2006-2007 Christopher J. W. Lloyd
                 2009 Markus Hitter <mah@jump-ing.de>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

// Original - Christopher Lloyd <cjwl@objc.net>
#import <AppKit/NSStringDrawing.h>
#import <AppKit/NSStringDrawer.h>
#import <AppKit/NSAttributedString.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSFontDescriptor.h>
#import <AppKit/NSGraphicsContext.h>

@interface NSStringDrawingContext ()
- (void)_usedScale:(CGFloat)scale bounds:(NSRect)bounds;
@end

@implementation NSStringDrawingContext

@synthesize minimumScaleFactor=_minimumScaleFactor, actualScaleFactor=_actualScaleFactor, totalBounds=_totalBounds;

- (void)_usedScale:(CGFloat)scale bounds:(NSRect)bounds {
   _actualScaleFactor=scale;
   _totalBounds=bounds;
}

@end

// a zero dimension is unbounded, and without line fragments the text is one line
static NSSize PDLayoutBox(NSSize size, NSStringDrawingOptions options) {
   BOOL lines=(options & NSStringDrawingUsesLineFragmentOrigin)!=0;

   return NSMakeSize(lines && size.width>0 ? size.width : NSStringDrawerLargeDimension,
                     lines && size.height>0 ? size.height : NSStringDrawerLargeDimension);
}

static NSAttributedString *PDScaled(NSAttributedString *string, CGFloat scale) {
   NSMutableAttributedString *result=[[string mutableCopy] autorelease];

   [string enumerateAttribute:NSFontAttributeName inRange:NSMakeRange(0,[string length]) options:0 usingBlock:^(id font, NSRange range, BOOL *stop) {
    if(font==nil)
     font=[NSFont userFontOfSize:12];
    [result addAttribute:NSFontAttributeName value:[NSFont fontWithDescriptor:[font fontDescriptor] size:[font pointSize]*scale] range:range];
   }];
   return result;
}

// the string at the largest size down to the context's minimum that fits
static NSAttributedString *PDFitted(NSAttributedString *string, NSSize size, NSStringDrawingOptions options, NSStringDrawingContext *context, NSSize *used) {
   NSStringDrawer *drawer=[NSStringDrawer sharedStringDrawer];
   NSSize box=PDLayoutBox(size,options), open=NSMakeSize(box.width,NSStringDrawerLargeDimension);
   NSAttributedString *shown=string;
   CGFloat scale=1, minimum=[context minimumScaleFactor];

   *used=[drawer sizeOfAttributedString:shown inSize:open];
   while(minimum>0 && scale>minimum && ((size.width>0 && used->width>size.width) || (size.height>0 && used->height>size.height))) {
    scale=MAX(scale-0.05,minimum);
    shown=PDScaled(string,scale);
    *used=[drawer sizeOfAttributedString:shown inSize:open];
   }
   *used=[drawer sizeOfAttributedString:shown inSize:box];
   [context _usedScale:scale bounds:NSMakeRect(0,0,used->width,used->height)];
   return shown;
}

@implementation NSString(NSStringDrawing)

-(void)drawAtPoint:(NSPoint)point withAttributes:(NSDictionary *)attributes {
   [[NSStringDrawer sharedStringDrawer] drawString:self withAttributes:attributes atPoint:point inSize:NSZeroSize];
}

-(void)drawInRect:(NSRect)rect withAttributes:(NSDictionary *)attributes {
   [[NSStringDrawer sharedStringDrawer] drawString:self withAttributes:attributes inRect:rect];
}

-(NSSize)sizeWithAttributes:(NSDictionary *)attributes {
   return [[NSStringDrawer sharedStringDrawer] sizeOfString:self withAttributes:attributes inSize:NSZeroSize];
}

- (NSRect)boundingRectWithSize:(NSSize)size options:(NSStringDrawingOptions)options attributes:(NSDictionary *)attributes {
   return [self boundingRectWithSize:size options:options attributes:attributes context:nil];
}

- (NSRect)boundingRectWithSize:(NSSize)size options:(NSStringDrawingOptions)options attributes:(NSDictionary *)attributes context:(NSStringDrawingContext *)context {
   NSAttributedString *string=[[[NSAttributedString alloc] initWithString:self attributes:attributes] autorelease];

   return [string boundingRectWithSize:size options:options context:context];
}

- (void)drawWithRect:(NSRect)rect options:(NSStringDrawingOptions)options attributes:(NSDictionary *)attributes {
   [self drawWithRect:rect options:options attributes:attributes context:nil];
}

- (void)drawWithRect:(NSRect)rect options:(NSStringDrawingOptions)options attributes:(NSDictionary *)attributes context:(NSStringDrawingContext *)context {
   NSAttributedString *string=[[[NSAttributedString alloc] initWithString:self attributes:attributes] autorelease];

   [string drawWithRect:rect options:options context:context];
}

@end

@implementation NSAttributedString(NSStringDrawing)

-(void)drawAtPoint:(NSPoint)point {
   [[NSStringDrawer sharedStringDrawer] drawAttributedString:self atPoint:point inSize:NSZeroSize];
}

-(void)drawInRect:(NSRect)rect {
   [[NSStringDrawer sharedStringDrawer] drawAttributedString:self inRect:rect];
}

-(NSSize)size {
   return [[NSStringDrawer sharedStringDrawer] sizeOfAttributedString:self inSize:NSZeroSize];
}

-(void)drawWithRect:(NSRect)rect options:(NSStringDrawingOptions)options {
   [self drawWithRect:rect options:options context:nil];
}

-(NSRect)boundingRectWithSize:(NSSize)size options:(NSStringDrawingOptions)options {
   return [self boundingRectWithSize:size options:options context:nil];
}

-(NSRect)boundingRectWithSize:(NSSize)size options:(NSStringDrawingOptions)options context:(NSStringDrawingContext *)context {
   NSSize used;

   PDFitted(self,size,options,context,&used);
   return NSMakeRect(0,0,used.width,used.height);
}

// with line fragments rect is the box, without them its origin is the baseline of one line
-(void)drawWithRect:(NSRect)rect options:(NSStringDrawingOptions)options context:(NSStringDrawingContext *)context {
   NSStringDrawer *drawer=[NSStringDrawer sharedStringDrawer];
   NSAttributedString *shown;
   NSSize used;

   if([self length]==0)
    return;
   shown=PDFitted(self,rect.size,options,context,&used);
   if(options & NSStringDrawingUsesLineFragmentOrigin)
    [drawer drawAttributedString:shown inRect:NSMakeRect(rect.origin.x,rect.origin.y,rect.size.width>0 ? rect.size.width : ceil(used.width),rect.size.height>0 ? rect.size.height : ceil(used.height))];
   else {
    NSFont *font=[shown attribute:NSFontAttributeName atIndex:0 effectiveRange:NULL] ?: [NSFont userFontOfSize:12];

    if([[NSGraphicsContext currentContext] isFlipped])
     rect.origin.y-=[font ascender];
    else
     rect.origin.y+=[font descender];
    [drawer drawAttributedString:shown atPoint:rect.origin inSize:NSZeroSize];
   }
}

@end
