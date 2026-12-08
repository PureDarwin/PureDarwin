/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <AppKit/AppKit.h>
#import <AppKit/NSGraphicsStyle.h>
#import <AppKit/NSRaise.h>
#import <AppKit/PDControlDrawing.h>


// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
-(void)_clipAndDrawInRect:(NSRect)rect truncatingTail:(BOOL)truncateTail; // AppKit/NSStringDrawer.m
@end

#import <AppKit/NSBezierPath.h>
#import <AppKit/NSColor.h>

@implementation NSTableHeaderCell

// the chevron sits at the right of the header, as since macOS 11
- (NSRect)sortIndicatorRectForBounds:(NSRect)bounds {
   return NSMakeRect(NSMaxX(bounds)-17,NSMidY(bounds)-4,9,8);
}

- (void)drawSortIndicatorWithFrame:(NSRect)frame inView:(NSView *)controlView ascending:(BOOL)ascending priority:(NSInteger)priority {
   NSRect box=[self sortIndicatorRectForBounds:frame];
   BOOL up=ascending==![controlView isFlipped];
   NSBezierPath *mark=[NSBezierPath bezierPath];

   // only the main sort key shows its direction
   if(priority!=0)
    return;
   [mark moveToPoint:NSMakePoint(NSMinX(box),up ? NSMinY(box)+1.5 : NSMaxY(box)-1.5)];
   [mark lineToPoint:NSMakePoint(NSMidX(box),up ? NSMaxY(box)-2 : NSMinY(box)+2)];
   [mark lineToPoint:NSMakePoint(NSMaxX(box),up ? NSMinY(box)+1.5 : NSMaxY(box)-1.5)];
   [mark setLineWidth:1.5];
   [mark setLineCapStyle:NSRoundLineCapStyle];
   [mark setLineJoinStyle:NSRoundLineJoinStyle];
   [[NSColor secondaryLabelColor] setStroke];
   [mark stroke];
}

- (NSRect)titleRectForBounds:(NSRect)rect {
   rect.origin.x   += 3.0;
   rect.origin.y   += 2.5;
   rect.size.width -= 6.0;
   return rect;
}

- (void)drawWithFrame:(NSRect)cellFrame inView:(NSView *)controlView {
   PD_TRACE(@"NSTableHeaderCell title=\"%@\" frame=%@ highlighted=%d flipped=%d %@ controlView=%@",[self stringValue],NSStringFromRect(cellFrame),[self isHighlighted],PDContextIsFlipped(),PDTraceAppearance(controlView),controlView ? NSStringFromClass([controlView class]) : @"nil");
   PDDrawContext c=PDCurrentDrawContext(controlView);
   NSRect titleRect=PDRectFromTop(NSInsetRect(cellFrame,6,0),c.flipped,MAX(0,floor((cellFrame.size.height-16)/2)),MIN(16,cellFrame.size.height));

   _controlView=controlView;
   PDDrawTableHeader(c,cellFrame,[self isHighlighted]);
   [[self attributedStringValue] _clipAndDrawInRect:titleRect truncatingTail:(_lineBreakMode > NSLineBreakByClipping)];
}

@end
