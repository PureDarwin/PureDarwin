/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSTextBlock.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSGraphics.h>
#import <Foundation/NSArray.h>
#import <AppKit/NSRaise.h>

@implementation NSTextBlock

// no border colours until one is set, a null stands in for each edge
-init {
   int i;

   self=[super init];
   if(self==nil)
    return nil;
   _borderColors=[[NSMutableArray alloc] initWithCapacity:NSMaxYEdge+1];
   for(i=0;i<=NSMaxYEdge;i++)
    [_borderColors addObject:[NSNull null]];
   return self;
}

-(void)dealloc {
   [_backgroundColor release];
   [_borderColors release];
   [super dealloc];
}

-(NSColor *)backgroundColor {
   return _backgroundColor;
}

-(NSColor *)borderColorForEdge:(NSRectEdge)edge {
   id color=[_borderColors objectAtIndex:edge];

   return color==[NSNull null]?nil:color;
}

-(NSTextBlockVerticalAlignment)verticalAlignment {
   return _verticalAlignment;
}

-(CGFloat)contentWidth {
   return _contentWidth;
}

-(NSTextBlockValueType)contentWidthValueType {
   return _contentWidthValueType;
}

-(CGFloat)valueForDimension:(NSTextBlockDimension)dimension {
   return _dimensionValues[dimension];
}

-(NSTextBlockValueType)valueTypeForDimension:(NSTextBlockDimension)dimension {
   return (NSTextBlockValueType)_dimensionValueTypes[dimension];
}

-(CGFloat)widthForLayer:(NSTextBlockLayer)layer edge:(NSRectEdge)edge {
   return _layerWidths[layer][edge];
}

-(NSTextBlockValueType)widthValueTypeForLayer:(NSTextBlockLayer)layer edge:(NSRectEdge)edge {
   return _layerValueTypes[layer][edge];
}

-(void)setBackgroundColor:(NSColor *)color {
   color=[color copy];
   [_backgroundColor release];
   _backgroundColor=color;
}

-(void)setBorderColor:(NSColor *)color {
   NSInteger i,count=[_borderColors count];
   
   for(i=0;i<count;i++)
    [_borderColors replaceObjectAtIndex:i withObject:color?(id)color:(id)[NSNull null]];
}

-(void)setBorderColor:(NSColor *)color forEdge:(NSRectEdge)edge {
   [_borderColors replaceObjectAtIndex:edge withObject:color?(id)color:(id)[NSNull null]];
}

-(void)setVerticalAlignment:(NSTextBlockVerticalAlignment)alignment {
   _verticalAlignment=alignment;
}

-(void)setContentWidth:(CGFloat)width type:(NSTextBlockValueType)type {
   _contentWidth=width;
   _contentWidthValueType=type;
}

-(void)setValue:(CGFloat)value type:(NSTextBlockValueType)type forDimension:(NSTextBlockDimension)dimension {
   _dimensionValues[dimension]=value;
   _dimensionValueTypes[dimension]=type;
}

-(void)setWidth:(CGFloat)value type:(NSTextBlockValueType)type forLayer:(NSTextBlockLayer)layer {
   int i;
   
   for(i=0;i<=NSMaxYEdge;i++){
    _layerWidths[layer][i]=value;
    _layerValueTypes[layer][i]=type;
   }
}

-(void)setWidth:(CGFloat)value type:(NSTextBlockValueType)type forLayer:(NSTextBlockLayer)layer edge:(NSRectEdge)edge {
   _layerWidths[layer][edge]=value;
   _layerValueTypes[layer][edge]=type;
}

// the widths of padding, border and margin on one edge, summed
static CGFloat totalWidth(NSTextBlock *block,NSRectEdge edge) {
   return [block widthForLayer:NSTextBlockPadding edge:edge]+[block widthForLayer:NSTextBlockBorder edge:edge]+[block widthForLayer:NSTextBlockMargin edge:edge];
}

// where the content goes: inside the layers on every side, as wide as the container allows, the height left open
-(NSRect)rectForLayoutAtPoint:(NSPoint)point inRect:(NSRect)rect textContainer:(NSTextContainer *)textContainer characterRange:(NSRange)range {
   CGFloat left=totalWidth(self,NSMinXEdge),right=totalWidth(self,NSMaxXEdge);
   CGFloat width=rect.size.width-left-right;

   if(_contentWidthValueType==NSTextBlockPercentageValueType)
    width=(rect.size.width-left-right)*_contentWidth/100.0;
   else if(_contentWidth>0)
    width=_contentWidth;
   return NSMakeRect(point.x+left,point.y+totalWidth(self,NSMinYEdge),width>0?width:0,0);
}

// the content grown out by every layer
-(NSRect)boundsRectForContentRect:(NSRect)contentRect inRect:(NSRect)rect textContainer:(NSTextContainer *)textContainer characterRange:(NSRange)range {
   CGFloat left=totalWidth(self,NSMinXEdge),right=totalWidth(self,NSMaxXEdge);
   CGFloat top=totalWidth(self,NSMinYEdge),bottom=totalWidth(self,NSMaxYEdge);

   return NSMakeRect(contentRect.origin.x-left,contentRect.origin.y-top,contentRect.size.width+left+right,contentRect.size.height+top+bottom);
}

-(void)drawBackgroundWithFrame:(NSRect)frame inView:(NSView *)view characterRange:(NSRange)range layoutManager:(NSLayoutManager *)layoutManager {
   if(_backgroundColor==nil)
    return;
   [_backgroundColor set];
   NSRectFill(frame);
}

@end
