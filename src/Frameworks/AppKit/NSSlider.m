/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSSlider.h>

@implementation NSSlider

// the convenience constructors macOS 10.12 added, a horizontal slider from 0 to 1 unless given a range
+(instancetype)sliderWithValue:(double)value minValue:(double)minValue maxValue:(double)maxValue target:(id)target action:(SEL)action {
   NSSlider *slider=[[[self alloc] initWithFrame:NSMakeRect(0,0,96,21)] autorelease];

   [slider setMinValue:minValue];
   [slider setMaxValue:maxValue];
   [slider setDoubleValue:value];
   [slider setTarget:target];
   [slider setAction:action];
   return slider;
}

+(instancetype)sliderWithTarget:(id)target action:(SEL)action {
   return [self sliderWithValue:0 minValue:0 maxValue:1 target:target action:action];
}

+(Class)cellClass {
   return [NSSliderCell class];
}

-(double)minValue {
   return [[self selectedCell] minValue];
}

-(double)maxValue {
   return [[self selectedCell] maxValue];
}

-(double)altIncrementValue {
   return [[self selectedCell] altIncrementValue];
}

-(NSInteger)numberOfTickMarks {
    return [[self selectedCell] numberOfTickMarks];
}

-(NSTickMarkPosition)tickMarkPosition {
   return [[self selectedCell] tickMarkPosition];
}

-(BOOL)allowsTickMarkValuesOnly {
   return [[self selectedCell] allowsTickMarkValuesOnly];
}

-(CGFloat)knobThickness {
   return [[self selectedCell] knobThickness];
}

-(void)setMinValue:(double)value {
   [[self selectedCell] setMinValue:value];
   [self setNeedsDisplay:YES];
}

-(void)setMaxValue:(double)value {
   [[self selectedCell] setMaxValue:value];
   [self setNeedsDisplay:YES];
}

-(void)setAltIncrementValue:(double)value {
   [[self selectedCell] setAltIncrementValue:value];
}

-(void)setNumberOfTickMarks:(NSInteger)value {
   [[self selectedCell] setNumberOfTickMarks:value];
   [self setNeedsDisplay:YES];
}

-(void)setTickMarkPosition:(NSTickMarkPosition)position {
   [[self selectedCell] setTickMarkPosition:position];
   [self setNeedsDisplay:YES];
}

-(void)setAllowsTickMarkValuesOnly:(BOOL)valuesOnly {
   [[self selectedCell] setAllowsTickMarkValuesOnly:valuesOnly];
}

-(void)setKnobThickness:(CGFloat)thickness {
   [[self selectedCell] setKnobThickness:thickness];
   [self setNeedsDisplay:YES];
}

-(BOOL)isVertical {
   // a slider that was never drawn has a cell that does not know its view, and so not its shape
   [[self selectedCell] setControlView:self];
   return [[self selectedCell] isVertical];
}

-(NSInteger)indexOfTickMarkAtPoint:(NSPoint)point {
   return [[self selectedCell] indexOfTickMarkAtPoint:point];
}

-(double)tickMarkValueAtIndex:(NSInteger)index {
   return [[self selectedCell] tickMarkValueAtIndex:index];
}

-(double)closestTickMarkValueToValue:(double)value {
   return [[self selectedCell] closestTickMarkValueToValue:value];
}

-(NSRect)rectOfTickMarkAtIndex:(NSInteger)index {
   return [[self selectedCell] rectOfTickMarkAtIndex:index];
}

-(BOOL)acceptsFirstMouse:(NSEvent *)event {
   return YES;
}

- (void)keyDown:(NSEvent *)event {
    [self interpretKeyEvents:[NSArray arrayWithObject:event]];
}

- (void)moveUp:(id)sender {
    [[self selectedCell] moveUp:sender];
    [self sendAction:[self action] to:[self target]];
    [self setNeedsDisplay:YES];
}

- (void)moveDown:(id)sender {
    [[self selectedCell] moveDown:sender];
    [self sendAction:[self action] to:[self target]];
    [self setNeedsDisplay:YES];
}

- (void)moveLeft:(id)sender {
    [[self selectedCell] moveLeft:sender];
    [self sendAction:[self action] to:[self target]];
    [self setNeedsDisplay:YES];
}

- (void)moveRight:(id)sender {
    [[self selectedCell] moveRight:sender];
    [self sendAction:[self action] to:[self target]];
    [self setNeedsDisplay:YES];
}

@end
