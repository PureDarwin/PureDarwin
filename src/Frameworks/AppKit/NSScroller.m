/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <AppKit/NSScroller.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSDisplay.h>
#import <AppKit/NSGraphicsStyle.h>
#import <Foundation/NSKeyedArchiver.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSTrackingArea.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSInterfaceTheme.h>
#import <AppKit/NSAppearance.h>

@implementation NSScroller

+(CGFloat)scrollerWidth {
   return [[NSDisplay currentDisplay] scrollerWidth];
}

/* OS X has a global default "AppleScrollBarVariant" with the values: Single, DoubleMin, DoubleMax, and DoubleBoth
 This controls the default position of the scroller. This should be controlling the positioning.
 */

typedef enum {
    NSAppleScrollBarVariantSingle,
    NSAppleScrollBarVariantDoubleMin,
    NSAppleScrollBarVariantDoubleMax,
    NSAppleScrollBarVariantDoubleBoth,
} NSAppleScrollBarVariant;

static NSAppleScrollBarVariant appleScrollBarVariant(NSScroller *self){
    return NSAppleScrollBarVariantSingle;
}

-(void)encodeWithCoder:(NSCoder *)coder {
   NSUnimplementedMethod();
}

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];

   if([coder allowsKeyedCoding]){
    sFlags.isHoriz=(_bounds.size.width<_bounds.size.height)?NO:YES;
    _floatValue=0;
    _knobProportion=0;
    [self checkSpaceForParts];
    [self _observePreferredStyle];
   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"-[%@ %s] is not implemented for coder %@",[self class], sel_getName(_cmd),coder];
   }
   return self;
}

-initWithFrame:(NSRect)frame {
   [super initWithFrame:frame];
   sFlags.isHoriz=(_bounds.size.width<_bounds.size.height)?NO:YES;
   _floatValue=0;
   _knobProportion=0;
   [self checkSpaceForParts];
   [self _observePreferredStyle];
   return self;
}

-(void)_observePreferredStyle {
   [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(_preferredStyleChanged:) name:NSPreferredScrollerStyleDidChangeNotification object:[NSScroller class]];
}

-(BOOL)isFlipped {
   return YES;
}

-(BOOL)refusesFirstResponder {
   return YES;
}

-(BOOL)acceptsFirstResponder {
   return NO;
}

-(void)setFrame:(NSRect)frame {
   [super setFrame:frame];
   [self checkSpaceForParts];
}

-(id)target {
   return _target;
}

-(void)setTarget:(id)target {
   _target=target;
}

-(SEL)action {
   return _action;
}

-(void)setAction:(SEL)action {
   _action=action;
}

-(BOOL)isEnabled {
   return _isEnabled;
}

-(void)setEnabled:(BOOL)flag {
   _isEnabled=flag;
   [self setNeedsDisplay:YES];
}

-(void)_setVertical:(BOOL)vertical {
   sFlags.isHoriz=vertical?NO:YES;
}

-(BOOL)isVertical {
   return sFlags.isHoriz?NO:YES;
}

-(CGFloat)floatValue {
   return _floatValue;
}

-(CGFloat)knobProportion {
   return _knobProportion;
}

-(NSScrollArrowPosition)arrowsPosition {
   return _arrowsPosition;
}

- (NSControlSize)controlSize {
    return _controlSize; }

-(void)setFloatValue:(CGFloat)zeroToOneValue knobProportion:(CGFloat)zeroToOneKnob {
    if(zeroToOneValue>1)
        zeroToOneValue=1;
    if(zeroToOneValue<0)
        zeroToOneValue=0;
    if(zeroToOneKnob>1)
        zeroToOneKnob=1;
    if(zeroToOneKnob<0)
        zeroToOneKnob=0;

    BOOL moved=_valueSet && fabs(_floatValue-zeroToOneValue)>0.000001;

    _floatValue=zeroToOneValue;
   _knobProportion=zeroToOneKnob;
   if(_knobProportion>1)
    _knobProportion=1;
   _valueSet=YES;
   // a scroller that is shown only while scrolling shows when its value moves
   if(moved)
    [self flashScroller];

   [self setNeedsDisplay:YES];
}

-(double)doubleValue {
    return _floatValue;
}

-(void)setDoubleValue:(double)zeroToOneValue {
    if(zeroToOneValue>1)
        zeroToOneValue=1;
    if(zeroToOneValue<0)
        zeroToOneValue=0;
    
    _floatValue=zeroToOneValue;
    
   [self setNeedsDisplay:YES];
}

-(void)setArrowsPosition:(NSScrollArrowPosition)position {
   _arrowsPosition=position;
}

-(void)setControlSize:(NSControlSize)value {
   _controlSize=value;
   [self setNeedsDisplay:YES];
}

-(NSRect)frameOfDecrementPage {
   NSRect knobSlot=[self rectForPart:NSScrollerKnobSlot];
   NSRect knob=[self rectForPart:NSScrollerKnob];
   NSRect result=knobSlot;

   if(NSIsEmptyRect(knob))
    return NSZeroRect;

   if([self isVertical]){
    result.size.height=(knob.origin.y-knobSlot.origin.y);
    if(result.size.height<=0)
     result=NSZeroRect;
   }
   else {
    result.size.width=(knob.origin.x-knobSlot.origin.x);
    if(result.size.width<=0)
     result=NSZeroRect;
   }

   return result;
}

-(NSRect)frameOfIncrementPage {
   NSRect knobSlot=[self rectForPart:NSScrollerKnobSlot];
   NSRect knob=[self rectForPart:NSScrollerKnob];
   NSRect result=knobSlot;

   if(NSIsEmptyRect(knob))
    return NSZeroRect;

   if([self isVertical]){
    result.origin.y=knob.origin.y+knob.size.height;
    result.size.height=((knobSlot.origin.y+knobSlot.size.height)
        -result.origin.y);
    if(result.size.height<=0)
     result=NSZeroRect;
   }
   else {
    result.origin.x=knob.origin.x+knob.size.width;
    result.size.width=((knobSlot.origin.x+knobSlot.size.width)
        -result.origin.x);
    if(result.size.width<=0)
     result=NSZeroRect;
   }

   return result;
}

static inline float roundFloat(float value){
   value+=0.5;

   return (int)value;
}

// the metrics are those of a Mac's scrollers measured in points: regular 15 (legacy) and 16 (overlay), small and mini 11 and 14
+(CGFloat)scrollerWidthForControlSize:(NSControlSize)controlSize scrollerStyle:(NSScrollerStyle)scrollerStyle {
   // a theme may set the width of regular legacy scroll bars
   if(scrollerStyle==NSScrollerStyleLegacy && controlSize==NSRegularControlSize && PDThemeMetric(@"scrollerWidth")>0)
    return PDThemeMetric(@"scrollerWidth");
   if(scrollerStyle==NSScrollerStyleOverlay)
    return controlSize==NSRegularControlSize?16.0:14.0;

   return controlSize==NSRegularControlSize?15.0:11.0;
}

+(CGFloat)scrollerWidthForControlSize:(NSControlSize)controlSize {
   return [self scrollerWidthForControlSize:controlSize scrollerStyle:[self preferredScrollerStyle]];
}

static NSScrollerStyle preferredStyle=-1;

// overlay unless the user asks for scroll bars that are always there (AppleShowScrollBars = Always) or PD_SCROLLER_STYLE says legacy
+(NSScrollerStyle)preferredScrollerStyle {
   if(preferredStyle<0){
    const char *env=getenv("PD_SCROLLER_STYLE");
    NSString   *setting=[[NSUserDefaults standardUserDefaults] stringForKey:@"AppleShowScrollBars"];

    if(env!=NULL)
     preferredStyle=(strcmp(env,"legacy")==0)?NSScrollerStyleLegacy:NSScrollerStyleOverlay;
    else if(setting==nil && PDThemeMetric(@"legacyScrollers")>0)
     preferredStyle=NSScrollerStyleLegacy;   // a theme may ask for scroll bars that stay
    else
     preferredStyle=[setting isEqualToString:@"Always"]?NSScrollerStyleLegacy:NSScrollerStyleOverlay;
   }
   return preferredStyle;
}

// what Settings does when the user changes the scroll bar setting: every scroller and scroll view that follows the preference updates
// a new theme may want scroll bars that stay, unless the user chose
+(void)_pdThemeChanged {
   if(getenv("PD_SCROLLER_STYLE")==NULL && [[NSUserDefaults standardUserDefaults] stringForKey:@"AppleShowScrollBars"]==nil)
    [self _setPreferredScrollerStyle:PDThemeMetric(@"legacyScrollers")>0?NSScrollerStyleLegacy:NSScrollerStyleOverlay];
}

+(void)_setPreferredScrollerStyle:(NSScrollerStyle)style {
   NSScrollerStyle was=[self preferredScrollerStyle];

   if(was!=style){
    preferredStyle=style;
    [[NSNotificationCenter defaultCenter] postNotificationName:NSPreferredScrollerStyleDidChangeNotification object:[NSScroller class]];
   }
}

-(NSScrollerStyle)scrollerStyle {
   return _scrollerStyleExplicit?_scrollerStyle:[[self class] preferredScrollerStyle];
}

-(void)setScrollerStyle:(NSScrollerStyle)style {
   _scrollerStyleExplicit=YES;
   _scrollerStyle=style;
   [self _stopFading];
   _overlayAlpha=(style==NSScrollerStyleOverlay)?0:1;
   _expansion=0;
   [self setNeedsDisplay:YES];
}

-(void)_preferredStyleChanged:(NSNotification *)note {
   if(!_scrollerStyleExplicit){
    [self _stopFading];
    _overlayAlpha=([self scrollerStyle]==NSScrollerStyleOverlay)?0:1;
    _expansion=0;
    [self setNeedsDisplay:YES];
   }
}

-(NSScrollerKnobStyle)knobStyle {
   return _knobStyle;
}

-(void)setKnobStyle:(NSScrollerKnobStyle)style {
   _knobStyle=style;
   [self setNeedsDisplay:YES];
}

-(void)setKnobProportion:(CGFloat)proportion {
   [self setFloatValue:_floatValue knobProportion:proportion];
}

-(BOOL)_isOverlay {
   return [self scrollerStyle]==NSScrollerStyleOverlay;
}

// scrollers have no arrows (as on a Mac since 10.7), the line parts are empty
-(NSRect)rectForPart:(NSScrollerPart)part {
   NSRect  bounds=[self bounds];
   BOOL    vertical=[self isVertical];
   BOOL    overlay=[self _isOverlay];
   NSRect  slot=bounds;
   NSRect  knob;
   CGFloat slotLength,knobLength,minimum;
   NSRect  result=NSZeroRect;

   // an overlay scroller rides in a strip of 16 points at the edge away from the content, wide enough to grab on a trackpad
   if(overlay){
    if(vertical){
     slot.size.width=MIN(bounds.size.width,16);
     slot.origin.x=bounds.size.width-slot.size.width;
    }
    else {
     slot.size.height=MIN(bounds.size.height,16);
     slot.origin.y=bounds.size.height-slot.size.height;
    }
   }

   slotLength=vertical?slot.size.height:slot.size.width;
   minimum=overlay?26:20;
   knobLength=roundFloat(slotLength*_knobProportion);
   if(knobLength<minimum)
    knobLength=minimum;

   knob=slot;
   if(vertical){
    knob.size.height=knobLength;
    knob.origin.y+=floor((slotLength-knobLength)*_floatValue);
   }
   else {
    knob.size.width=knobLength;
    knob.origin.x+=floor((slotLength-knobLength)*_floatValue);
   }
   if(floor(knobLength)>=floor(slotLength))
    knob=NSZeroRect;

   switch(part){
    case NSScrollerNoPart:
    case NSScrollerIncrementLine:
    case NSScrollerDecrementLine:
     result=NSZeroRect;
     break;

    case NSScrollerKnob:
     result=[self isEnabled]?knob:NSZeroRect;
     break;

    case NSScrollerKnobSlot:
     result=slot;
     break;

    case NSScrollerIncrementPage:
     result=[self frameOfIncrementPage];
     break;

    case NSScrollerDecrementPage:
     result=[self frameOfDecrementPage];
     break;
   }

   return [self centerScanRect:result];
}

-(void)checkSpaceForParts {
   sFlags.partsUsable=NSAllScrollerParts;
}

-(NSUsableScrollerParts)usableParts {
   return sFlags.partsUsable;
}

-(void)highlight:(BOOL)flag {
   if(_isHighlighted!=flag){
    _isHighlighted=flag;
    [self setNeedsDisplay:YES];
   }
}

-(void)drawKnobSlotInRect:(NSRect)rect highlight:(BOOL)flag {
}

-(void)drawParts {
   // do nothing
}

static void fillCapsule(NSRect rect,NSColor *color,CGFloat inset){
   NSRect r=NSInsetRect(rect,inset,inset);
   CGFloat radius=MIN(r.size.width,r.size.height)/2;

   if(r.size.width<=0 || r.size.height<=0)
    return;
   [color setFill];
   [[NSBezierPath bezierPathWithRoundedRect:r xRadius:radius yRadius:radius] fill];
}

// the outline of a capsule, one point wide, in its own colour
static void strokeCapsuleOutline(NSRect rect,NSColor *color){
   NSRect  inner=NSInsetRect(rect,1,1);
   CGFloat outerRadius=MIN(rect.size.width,rect.size.height)/2;
   CGFloat innerRadius=MIN(inner.size.width,inner.size.height)/2;
   NSBezierPath *path=[NSBezierPath bezierPathWithRoundedRect:rect xRadius:outerRadius yRadius:outerRadius];

   [path appendBezierPath:[NSBezierPath bezierPathWithRoundedRect:inner xRadius:innerRadius yRadius:innerRadius]];
   [path setWindingRule:NSEvenOddWindingRule];
   [color setFill];
   [path fill];
}

-(void)drawArrow:(NSScrollerArrow)arrow highlight:(BOOL)highlight {
}

// the knob of a legacy scroller: a grey capsule across the middle of the track
-(void)_drawLegacyKnob {
   NSRect  knob=[self rectForPart:NSScrollerKnob];
   BOOL    vertical=[self isVertical];
   CGFloat thickness=vertical?[self bounds].size.width:[self bounds].size.height;
   CGFloat width=roundFloat(thickness*8/15);
   CGFloat far=roundFloat(thickness*3/15);
   NSRect  drawn;

   if(NSIsEmptyRect(knob))
    return;
   if(PDThemeDrawPart(@"scrollBarKnob",[NSString stringWithFormat:@"%@%@",vertical?@"vertical":@"horizontal",(_isHighlighted||_dragging)?@".pressed":@""],knob,[self isFlipped],[[self effectiveAppearance] _isDark]))
    return;
   if(vertical)
    drawn=NSMakeRect(thickness-width-far,knob.origin.y+1,width,knob.size.height-2);
   else
    drawn=NSMakeRect(knob.origin.x+1,thickness-width-far,knob.size.width-2,width);
   if([[self effectiveAppearance] _isDark])
    fillCapsule(drawn,[NSColor colorWithCalibratedWhite:(_isHighlighted||_dragging)?0.62:0.42 alpha:1],0);
   else
    fillCapsule(drawn,[NSColor colorWithCalibratedWhite:(_isHighlighted||_dragging)?0.52:0.76 alpha:1],0);
}

-(void)drawKnob {
   if([self _isOverlay])
    [self _drawOverlayKnob];
   else
    [self _drawLegacyKnob];
}

// a flat light track with a light line along the edge next to the content, as legacy scrollers draw it
-(void)_drawLegacyTrack {
   NSRect  bounds=[self bounds];
   BOOL    vertical=[self isVertical];
   BOOL    dark=[[self effectiveAppearance] _isDark];
   CGFloat lightTones[3]={232.0/255,248.0/255,249.0/255};
   CGFloat darkTones[3]={22.0/255,40.0/255,42.0/255};
   CGFloat *tones=dark?darkTones:lightTones;

   if(PDThemeDrawPart(@"scrollBarTrack",vertical?@"vertical":@"horizontal",bounds,[self isFlipped],dark))
    return;

   [[NSColor colorWithCalibratedWhite:dark?43.0/255:250.0/255 alpha:1] setFill];
   NSRectFill(bounds);
   for(int i=0;i<3;i++){
    [[NSColor colorWithCalibratedWhite:tones[i] alpha:1] setFill];
    if(vertical)
     NSRectFill(NSMakeRect(bounds.origin.x+i,bounds.origin.y,1,bounds.size.height));
    else
     NSRectFill(NSMakeRect(bounds.origin.x,bounds.origin.y+i,bounds.size.width,1));
   }
   [[NSColor colorWithCalibratedWhite:dark?34.0/255:237.0/255 alpha:1] setFill];
   if(vertical)
    NSRectFill(NSMakeRect(NSMaxX(bounds)-1,bounds.origin.y,1,bounds.size.height));
   else
    NSRectFill(NSMakeRect(bounds.origin.x,NSMaxY(bounds)-1,bounds.size.width,1));
}

// the knob in the colours a Mac's overlay scroller has: dark with a faint light outline, or light with a faint dark one
-(BOOL)_knobIsLight {
   if(_knobStyle==NSScrollerKnobStyleLight)
    return YES;
   if(_knobStyle==NSScrollerKnobStyleDark)
    return NO;
   // the default knob follows what is behind it
   NSView *view=[self superview];

   while(view!=nil){
    if([view respondsToSelector:@selector(backgroundColor)] && [view respondsToSelector:@selector(drawsBackground)] && [(id)view drawsBackground]){
     NSColor *color=[[(id)view backgroundColor] colorUsingColorSpaceName:NSCalibratedWhiteColorSpace];

     if(color!=nil)
      return [color whiteComponent]<0.4;
     break;
    }
    view=[view superview];
   }
   return NO;
}

-(void)_drawOverlayKnob {
   NSRect  knob=[self rectForPart:NSScrollerKnob];
   BOOL    vertical=[self isVertical];
   CGFloat thickness=vertical?[self bounds].size.width:[self bounds].size.height;
   CGFloat outer=MIN(thickness,9+3*_expansion);
   CGFloat near=thickness-outer-(1-_expansion);
   BOOL    light=[self _knobIsLight];
   CGFloat alpha=_overlayAlpha;
   NSRect  drawn;

   if(NSIsEmptyRect(knob) || alpha<=0.004)
    return;
   if(vertical)
    drawn=NSMakeRect(near,knob.origin.y,outer,knob.size.height);
   else
    drawn=NSMakeRect(knob.origin.x,near,knob.size.width,outer);
   // a theme's overlay knob fades in and out like PD's
   if(PDThemeDrawPartWithAlpha(@"overlayScrollerKnob",[NSString stringWithFormat:@"%@%@",vertical?@"vertical":@"horizontal",light?@".light":@""],drawn,[self isFlipped],[[self effectiveAppearance] _isDark],alpha))
    return;
   CGFloat coreAlpha=((_isHighlighted||_dragging)?0.6:0.5)*alpha;
   NSColor *core=[NSColor colorWithCalibratedWhite:light?1:0 alpha:coreAlpha];
   NSColor *ring=[NSColor colorWithCalibratedWhite:light?0:1 alpha:(light?0.18:0.15)*alpha];

   fillCapsule(drawn,core,1);
   strokeCapsuleOutline(drawn,ring);
}

// the track an overlay scroller shows while it is widened: a faint strip with a line along its content side
-(void)_drawOverlayTrack {
   NSRect  slot=[self rectForPart:NSScrollerKnobSlot];
   BOOL    vertical=[self isVertical];
   CGFloat e=_expansion*_overlayAlpha;

   if(e<=0.004)
    return;
   if(PDThemeDrawPartWithAlpha(@"overlayScrollerTrack",vertical?@"vertical":@"horizontal",slot,[self isFlipped],[[self effectiveAppearance] _isDark],e))
    return;
   [[NSColor colorWithCalibratedWhite:0 alpha:0.05*e] setFill];
   NSRectFillUsingOperation(slot,NSCompositeSourceOver);
   [[NSColor colorWithCalibratedWhite:0 alpha:0.1*e] setFill];
   if(vertical)
    NSRectFillUsingOperation(NSMakeRect(slot.origin.x,slot.origin.y,1,slot.size.height),NSCompositeSourceOver);
   else
    NSRectFillUsingOperation(NSMakeRect(slot.origin.x,slot.origin.y,slot.size.width,1),NSCompositeSourceOver);
}

-(BOOL)isOpaque {
   return ![self _isOverlay];
}

-(void)drawRect:(NSRect)rect {
   if([self _isOverlay]){
    if(![self isEnabled] || _overlayAlpha<=0.004)
     return;
    [self _drawOverlayTrack];
    [self _drawOverlayKnob];
    return;
   }
   [self _drawLegacyTrack];
   if([self isEnabled])
    [self _drawLegacyKnob];
}

// overlay scrollers show while the content scrolls, stay for a second, then fade; the pointer over one keeps it and widens it
-(void)_startFading {
   if(_fadeTimer==nil){
    _fadeStamp=[NSDate timeIntervalSinceReferenceDate];
    _fadeTimer=[[NSTimer timerWithTimeInterval:1.0/60 target:self selector:@selector(_fadeTick:) userInfo:nil repeats:YES] retain];
    [[NSRunLoop currentRunLoop] addTimer:_fadeTimer forMode:NSRunLoopCommonModes];
   }
}

-(void)_stopFading {
   [_fadeTimer invalidate];
   [_fadeTimer release];
   _fadeTimer=nil;
}

-(void)_fadeTick:(NSTimer *)timer {
   NSTimeInterval now=[NSDate timeIntervalSinceReferenceDate];
   CGFloat        dt=now-_fadeStamp;
   BOOL           holding=_hovering || _dragging || now<_hideDeadline;
   CGFloat        was=_overlayAlpha,wasExpansion=_expansion;
   CGFloat        wantExpansion=(_hovering || _dragging)?1:0;

   _fadeStamp=now;
   if(holding)
    _overlayAlpha=MIN(1,_overlayAlpha+dt/0.12);
   else
    _overlayAlpha=MAX(0,_overlayAlpha-dt/0.25);
   if(_expansion<wantExpansion)
    _expansion=MIN(wantExpansion,_expansion+dt/0.1);
   else if(_expansion>wantExpansion)
    _expansion=MAX(wantExpansion,_expansion-dt/0.1);
   if(was!=_overlayAlpha || wasExpansion!=_expansion)
    [self setNeedsDisplay:YES];
   if(!holding && _overlayAlpha<=0 && _expansion==wantExpansion)
    [self _stopFading];
}

-(void)flashScroller {
   if(![self _isOverlay] || ![self isEnabled])
    return;
   _hideDeadline=[NSDate timeIntervalSinceReferenceDate]+1.0;
   [self _startFading];
}

-(void)updateTrackingAreas {
   [super updateTrackingAreas];
   if(_trackingArea==nil){
    _trackingArea=[[NSTrackingArea alloc] initWithRect:[self bounds] options:NSTrackingMouseEnteredAndExited|NSTrackingActiveInActiveApp|NSTrackingInVisibleRect owner:self userInfo:nil];
    [self addTrackingArea:_trackingArea];
   }
}

-(void)mouseEntered:(NSEvent *)event {
   if(![self _isOverlay] || ![self isEnabled])
    return;
   _hovering=YES;
   [self _startFading];
}

-(void)mouseExited:(NSEvent *)event {
   _hovering=NO;
   if([self _isOverlay]){
    _hideDeadline=[NSDate timeIntervalSinceReferenceDate]+1.0;
    [self _startFading];
   }
}

-(void)viewDidMoveToWindow {
   [super viewDidMoveToWindow];
   if([self window]==nil)
    [self _stopFading];
}

-(void)dealloc {
   [[NSNotificationCenter defaultCenter] removeObserver:self];
   [self _stopFading];
   [_trackingArea release];
   [super dealloc];
}

-(NSScrollerPart)hitPart {
   return _hitPart;
}

-(NSScrollerPart)testPart:(NSPoint)point {
   int part;

   _hitPart=NSScrollerNoPart;

   for(part=NSScrollerIncrementLine;part<=NSScrollerKnobSlot;part++){
    NSRect rect=[self rectForPart:part];

    if(NSMouseInRect(point,rect,[self isFlipped])){
     _hitPart=part;
     break;
    }
   }

   return _hitPart;
}

-(void)trackKnob:(NSEvent *)event {
   NSPoint firstPoint=[self convertPoint:[event locationInWindow] fromView:nil];
   NSRect  slotRect=[self rectForPart:NSScrollerKnobSlot];
   NSRect  knobRect=[self rectForPart:NSScrollerKnob];
   float   totalSize;
   float   startFloatValue=_floatValue;

   _dragging=YES;
   [self _startFading];
   if([self isVertical])
    totalSize=slotRect.size.height-knobRect.size.height;
   else
    totalSize=slotRect.size.width-knobRect.size.width;

   do{
    NSPoint point;
    float   delta;

    event=[[self window] nextEventMatchingMask:NSLeftMouseUpMask|NSLeftMouseDraggedMask];

    point=[self convertPoint:[event locationInWindow] fromView:nil];

    if([self isVertical])
     delta=point.y-firstPoint.y;
    else
     delta=point.x-firstPoint.x;

    if(totalSize==0)
     _floatValue=0;
    else
     _floatValue=startFloatValue+(delta/totalSize);
    if(_floatValue<0)
     _floatValue=0;
    else if(_floatValue>1.0)
     _floatValue=1.0;

    [self setNeedsDisplay:YES];

    [self sendAction:_action to:_target];

   }while([event type]!=NSLeftMouseUp);
   _dragging=NO;
   _hideDeadline=[NSDate timeIntervalSinceReferenceDate]+1.0;
   [self setNeedsDisplay:YES];
}

-(void)trackScrollButtons:(NSEvent *)event {
   NSRect  rect=[self rectForPart:[self hitPart]];
   NSPoint point=[self convertPoint:[event locationInWindow] fromView:nil];

   // fixup to make paging behavior available via the Alt key, like NEXTSTEP
   if (([event modifierFlags] & NSAlternateKeyMask) && (_hitPart == NSScrollerIncrementLine))
       _hitPart=NSScrollerIncrementPage;
   else if (([event modifierFlags] & NSAlternateKeyMask) && (_hitPart == NSScrollerDecrementLine))
       _hitPart=NSScrollerDecrementPage;

   // scroll every 1/2 second...
   [NSEvent startPeriodicEventsAfterDelay:0.0 withPeriod:0.05];

   do{
       if([event type] != NSPeriodic)	// periodic events have location of 0,0
           point=[self convertPoint:[event locationInWindow] fromView:nil];

       [self highlight:NSMouseInRect(point,rect,[self isFlipped])];
       if (NSMouseInRect(point,rect,[self isFlipped]))
           [self sendAction:_action to:_target];

       event=[[self window] nextEventMatchingMask:NSPeriodicMask|NSLeftMouseUpMask|NSLeftMouseDraggedMask];
   }while([event type]!=NSLeftMouseUp);

   [NSEvent stopPeriodicEvents];

   [self highlight:NO];
}

-(void)trackPageSlots:(NSEvent *)event {
   do{
    NSPoint point=[self convertPoint:[event locationInWindow] fromView:nil];
    NSRect  knobRect=[self rectForPart:NSScrollerKnob];
    NSRect knobSlotRect=[self rectForPart:NSScrollerKnobSlot];
    float   roundingThreshold;

    // rounding to edges when distance from edge < size of knob
    if ([self isVertical])
        roundingThreshold=knobRect.size.height/knobSlotRect.size.height;
    else
        roundingThreshold=knobRect.size.width/knobSlotRect.size.width;

    if (NSMouseInRect(point,knobSlotRect,[self isFlipped]) && !NSMouseInRect(point,knobRect,[self isFlipped])) {
        // correct for knobSlot origin
        point.x -= knobSlotRect.origin.x;
        point.y -= knobSlotRect.origin.y;
        
        if ([self isVertical])
            _floatValue = point.y/knobSlotRect.size.height;
        else
            _floatValue = point.x/knobSlotRect.size.width;

        if (_floatValue < roundingThreshold)
            _floatValue = 0;
        else if (_floatValue > 1.0 - roundingThreshold)
            _floatValue = 1.0;

        // knobRect may now be different
        knobRect=[self rectForPart:NSScrollerKnob];
        _hitPart=NSScrollerKnobSlot;			// for scroll-to-click

        [self highlight:YES];
        [self sendAction:_action to:_target];
    }

    event=[[self window] nextEventMatchingMask:NSLeftMouseUpMask|NSLeftMouseDraggedMask];

   }while([event type]!=NSLeftMouseUp);

   [self highlight:NO];
}

-(void)mouseDown:(NSEvent *)event {
   NSPoint        point=[self convertPoint:[event locationInWindow] fromView:nil];
   NSScrollerPart part=[self testPart:point];

   if(![self isEnabled])
    return;

   switch(part){
    case NSScrollerNoPart:
     return;

    case NSScrollerKnob:
     [self trackKnob:event];
     break;

    case NSScrollerKnobSlot:
     break;

    case NSScrollerIncrementLine:
    case NSScrollerDecrementLine:
     [self trackScrollButtons:event];
     break;
     
    case NSScrollerIncrementPage:
    case NSScrollerDecrementPage:
     [self trackPageSlots:event];
     break;
   }

}

-(void)scrollWheel:(NSEvent *)event {
    NSRect  slotRect=[self rectForPart:NSScrollerKnobSlot];
    NSRect  knobRect=[self rectForPart:NSScrollerKnob];
        
    if([self isVertical]) {
        float delta=[event deltaY];
        float totalSize=slotRect.size.height-knobRect.size.height;
        
        if(totalSize==0)
            _floatValue=0;
        else
            _floatValue=_floatValue-(delta/totalSize);
        
        if(_floatValue<0)
            _floatValue=0;
        else if(_floatValue>1.0)
            _floatValue=1.0;

        [self setNeedsDisplay:YES];
        [self sendAction:_action to:_target];
    }
}

@end

NSString * const NSPreferredScrollerStyleDidChangeNotification=@"NSPreferredScrollerStyleDidChangeNotification";
