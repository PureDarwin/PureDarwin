/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSColorWell.h>
#import <AppKit/NSAttributedString.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSStringDrawing.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSPanel.h>
#import <math.h>
#import <AppKit/NSGraphicsContext.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSColorPanel.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSPasteboard.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSDragging.h>
#import <Foundation/NSKeyedArchiver.h>
#import <AppKit/NSGraphicsStyle.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSGradient.h>
#import <AppKit/NSAppearance.h>
#import <AppKit/NSController.h>
#import <AppKit/NSObject+BindingSupport.h>
#import <Foundation/NSKeyValueObserving.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSInterfaceTheme.h>
#import <AppKit/NSAppearance.h>


// the minimal and expanded wells' popover: a grid of swatches over a Show Colors button
#define SW_COLS 12
#define SW_ROWS 6
#define SW_CELL 16.0
#define SW_PAD 10.0
#define SW_BUTTON 24.0

@interface PDColorSwatchView : NSView {
@public
    NSColorWell *_well;
    NSInteger _hover;
}
@end

static NSColor *swatchColor(NSInteger col, NSInteger row) {
    // the first column greys, the rest hues in shades from light to dark
    if (col == 0)
        return [NSColor colorWithCalibratedWhite:1.0 - (CGFloat)row / (SW_ROWS - 1) alpha:1];
    CGFloat h = 6.0 * (col - 1) / (SW_COLS - 1), f = h - floor(h), rgb[3];
    CGFloat light = 1.0 - (CGFloat)row / SW_ROWS, sat = row == 0 ? 0.35 : 1;

    switch ((int)h % 6) {
    case 0: rgb[0] = 1; rgb[1] = f; rgb[2] = 0; break;
    case 1: rgb[0] = 1 - f; rgb[1] = 1; rgb[2] = 0; break;
    case 2: rgb[0] = 0; rgb[1] = 1; rgb[2] = f; break;
    case 3: rgb[0] = 0; rgb[1] = 1 - f; rgb[2] = 1; break;
    case 4: rgb[0] = f; rgb[1] = 0; rgb[2] = 1; break;
    default: rgb[0] = 1; rgb[1] = 0; rgb[2] = 1 - f; break;
    }
    for (int i = 0; i < 3; i++)
        rgb[i] = (1 - sat + sat * rgb[i]) * (0.25 + 0.75 * light);
    return [NSColor colorWithCalibratedRed:rgb[0] green:rgb[1] blue:rgb[2] alpha:1];
}

@implementation PDColorSwatchView

- (BOOL)isFlipped {
    return YES;
}

- (NSRect)_cellAt:(NSInteger)col row:(NSInteger)row {
    return NSMakeRect(SW_PAD + col * SW_CELL, SW_PAD + row * SW_CELL, SW_CELL, SW_CELL);
}

- (NSRect)_buttonRect {
    return NSMakeRect(SW_PAD, SW_PAD + SW_ROWS * SW_CELL + 8, SW_COLS * SW_CELL, SW_BUTTON - 4);
}

- (void)drawRect:(NSRect)dirty {
    BOOL dark = [[NSAppearance currentDrawingAppearance] _isDark];
    NSBezierPath *panel = [NSBezierPath bezierPathWithRoundedRect:NSInsetRect([self bounds], 0.5, 0.5) xRadius:8 yRadius:8];

    [[NSColor clearColor] setFill];
    NSRectFill([self bounds]);
    [[NSColor colorWithCalibratedWhite:dark ? 0.17 : 0.98 alpha:1] setFill];
    [panel fill];
    [[NSColor colorWithCalibratedWhite:dark ? 1 : 0 alpha:0.15] setStroke];
    [panel stroke];
    for (NSInteger row = 0; row < SW_ROWS; row++)
        for (NSInteger col = 0; col < SW_COLS; col++) {
            [swatchColor(col, row) setFill];
            [NSBezierPath fillRect:NSInsetRect([self _cellAt:col row:row], 0.5, 0.5)];
        }
    if (_hover >= 0) {
        [[NSColor whiteColor] setStroke];
        [NSBezierPath setDefaultLineWidth:2];
        [NSBezierPath strokeRect:NSInsetRect([self _cellAt:_hover % SW_COLS row:_hover / SW_COLS], 1, 1)];
        [NSBezierPath setDefaultLineWidth:1];
    }
    NSRect button = [self _buttonRect];
    NSBezierPath *shape = [NSBezierPath bezierPathWithRoundedRect:button xRadius:5 yRadius:5];

    [[NSColor colorWithCalibratedWhite:dark ? 0.32 : 1 alpha:1] setFill];
    [shape fill];
    [[NSColor colorWithCalibratedWhite:0 alpha:0.18] setStroke];
    [shape stroke];
    NSString *title = @"Show Colors…";
    NSDictionary *attrs = @{ NSFontAttributeName : [NSFont systemFontOfSize:13], NSForegroundColorAttributeName : [NSColor controlTextColor] };
    NSSize size = [title sizeWithAttributes:attrs];

    [title drawAtPoint:NSMakePoint(NSMidX(button) - size.width / 2, NSMidY(button) - size.height / 2) withAttributes:attrs];
}

- (NSInteger)_indexAt:(NSPoint)p {
    for (NSInteger row = 0; row < SW_ROWS; row++)
        for (NSInteger col = 0; col < SW_COLS; col++)
            if (NSPointInRect(p, [self _cellAt:col row:row]))
                return row * SW_COLS + col;
    return -1;
}

- (void)mouseMoved:(NSEvent *)event {
    NSInteger index = [self _indexAt:[self convertPoint:[event locationInWindow] fromView:nil]];

    if (index != _hover) {
        _hover = index;
        [self setNeedsDisplay:YES];
    }
}

- (void)mouseDown:(NSEvent *)event {
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    NSInteger index = [self _indexAt:p];
    NSColorWell *well = _well;

    [[self window] orderOut:nil];
    if (index >= 0) {
        [well setColor:swatchColor(index % SW_COLS, index / SW_COLS)];
        [well sendAction:[well action] to:[well target]];
    }
    else if (NSPointInRect(p, [self _buttonRect])) {
        [well activate:YES];
        [[NSColorPanel sharedColorPanel] setColor:[well color]];
        [[NSColorPanel sharedColorPanel] orderFront:well];
    }
}

@end

@interface PDColorSwatchPanel : NSPanel
@end

@implementation PDColorSwatchPanel

- (BOOL)canBecomeKeyWindow {
    return YES;
}

// a click elsewhere closes it, as a popover does
- (void)resignKeyWindow {
    [super resignKeyWindow];
    [self orderOut:nil];
}

@end

@implementation NSColorWell

+(void)initialize
{
        [self setKeys:[NSArray arrayWithObjects:@"color", @"something", nil]
 triggerChangeNotificationsForDependentKey:@"value"];
}

-(id)_replacementKeyPathForBinding:(id)binding
{
        if([binding isEqual:@"value"])
                return @"color";
   return [super _replacementKeyPathForBinding:binding];
}

// private
NSString *_NSColorWellDidBecomeExclusiveNotification=@"_NSColorWellDidBecomeExclusiveNotification";

-(void)encodeWithCoder:(NSCoder *)coder {
   NSUnimplementedMethod();
}

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];

   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;

    _isEnabled=[keyed decodeBoolForKey:@"NSEnabled"];
    _isContinuous=![keyed decodeBoolForKey:@"NSIsNotContinuous"];
    _isBordered=[keyed decodeBoolForKey:@"NSIsBordered"];
    _color=[[keyed decodeObjectForKey:@"NSColor"] retain];
   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"-[%@ %s] is not implemented for coder %@",[self class],sel_getName(_cmd),coder];
   }
   return self;
}

-initWithFrame:(NSRect)frame {
    [super initWithFrame:frame];
    _isEnabled=YES;
    _isContinuous=YES;
    _isBordered=YES;
    _color=[[NSColor whiteColor] copy];

        [[NSNotificationCenter defaultCenter] addObserver:self
                                                 selector:@selector(colorPanelWillClose:)
                                                     name:NSWindowWillCloseNotification
                                                   object:[NSColorPanel sharedColorPanel]];
        [[NSNotificationCenter defaultCenter] addObserver:self
                                                 selector:@selector(colorWellDidBecomeExclusive:)
                                                     name:_NSColorWellDidBecomeExclusiveNotification
                                                   object:nil];

   [self registerForDraggedTypes:[NSArray arrayWithObject:NSColorPboardType]];

    return self;
}

-(void)awakeFromNib {
// this should be moved the nib initWithCoder:
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(colorPanelWillClose:)
                                                 name:NSWindowWillCloseNotification
                                               object:[NSColorPanel sharedColorPanel]];
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(colorWellDidBecomeExclusive:)
                                                 name:_NSColorWellDidBecomeExclusiveNotification
                                               object:nil];
   [self registerForDraggedTypes:[NSArray arrayWithObject:NSColorPboardType]];
}

-(void)dealloc {
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [_color release];
    [super dealloc];
}

-(void)colorWellDidBecomeExclusive:(NSNotification *)note {
    if ([note object] != self)
        [self deactivate];
}

-(void)colorPanelWillClose:(NSNotification *)note {
    if ([self isActive])
        [self deactivate];
}

-(id)target {
    return _target;
}

-(void)setTarget:(id)target {
    _target = target;
}

-(SEL)action {
    return _action;
}

-(void)setAction:(SEL)action {
    _action = action;
}

-(BOOL)isEnabled {
   return _isEnabled;
}

-(void)setEnabled:(BOOL)flag {
   _isEnabled=flag;
   [self setNeedsDisplay:YES];
}

-(NSColor *)color {
   return _color;
}

-(BOOL)isBordered {
   return _isBordered;
}

-(BOOL)isActive {
    return _isActive && [self isEnabled];
}

-(void)setColor:(NSColor *)color {
        if(NSIsControllerMarker(color))
                return [self setColor:[NSColor blackColor]];

        if ([_color isEqual: color]) {
                return;
        }

   color=[color retain];
   [_color release];
   _color=color;

        if ([self isActive] && color != nil) {
                // Pass it on
                _notifyingColorPanel = YES;
                [[NSColorPanel sharedColorPanel] setColor: color];
                _notifyingColorPanel = NO;
        }
   [self setNeedsDisplay:YES];
}

-(void)setBordered:(BOOL)flag {
   _isBordered = flag;
}

-(void)activate:(BOOL)exclusive {

    if (_isActive == YES) {
                return;
        }

        if (exclusive) {
                [[NSNotificationQueue defaultQueue] enqueueNotification:[NSNotification notificationWithName:_NSColorWellDidBecomeExclusiveNotification object:self] postingStyle:NSPostNow coalesceMask:NSNotificationCoalescingOnName forModes:nil];
        }
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(changeColorWhenActive:)
                                                                                                 name:NSColorPanelColorDidChangeNotification
                                                                                           object:[NSColorPanel sharedColorPanel]];

        // Update the color panel with our color
        [[NSColorPanel sharedColorPanel] setColor: [self color]];

        [NSApp orderFrontColorPanel: self];

    _isActive = YES;

        [self setNeedsDisplay:YES];
}

-(void)deactivate {
    if (_isActive == NO)
        return;

    _isActive = NO;
    [[NSNotificationCenter defaultCenter] removeObserver:self
                                                    name:NSColorPanelColorDidChangeNotification
                                                  object:[NSColorPanel sharedColorPanel]];
    [self setNeedsDisplay:YES];
}

-(void)changeColorWhenActive:(NSNotification *)note {
        if (_notifyingColorPanel == NO) {
           [self setColor:[[note object] color]];
           [self sendAction:_action to:_target];
        }
}

// the bezel has rounded corners
-(BOOL)isOpaque {
   return NO;
}

-(void)drawWellInside:(NSRect)rect {
    [_color drawSwatchInRect:rect];
}

-(void)drawRect:(NSRect)rect {
   rect=_bounds;

   // a theme's well, with the swatch inset inside it
   if([self isBordered] && PDThemeDrawPart(@"colorWell",![self isEnabled] ? @"disabled" : ([self isActive] ? @"active" : nil),rect,[self isFlipped],[[self effectiveAppearance] _isDark])){
    [self drawWellInside:NSInsetRect(rect,PDThemeMetric(@"colorWellInset") ?: 6,PDThemeMetric(@"colorWellInset") ?: 6)];
    return;
   }
   if(![self isBordered]){
    [self drawWellInside:rect];
    return;
   }
   [self _pdDrawModernWellInRect:rect];
}

-(void)_pdShowSwatches {
   static PDColorSwatchPanel *panel=nil;
   NSSize size=NSMakeSize(2*SW_PAD+SW_COLS*SW_CELL,2*SW_PAD+SW_ROWS*SW_CELL+8+SW_BUTTON);
   NSRect below=[[self window] convertRectToScreen:[self convertRect:_bounds toView:nil]];

   if(panel==nil){
    panel=[[PDColorSwatchPanel alloc] initWithContentRect:NSMakeRect(0,0,size.width,size.height) styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
    [panel setOpaque:NO];
    [panel setBackgroundColor:[NSColor clearColor]];
    [panel setLevel:NSPopUpMenuWindowLevel];
    [panel setAcceptsMouseMovedEvents:YES];
    [panel setContentView:[[[PDColorSwatchView alloc] initWithFrame:NSMakeRect(0,0,size.width,size.height)] autorelease]];
   }
   ((PDColorSwatchView *)[panel contentView])->_well=self;
   ((PDColorSwatchView *)[panel contentView])->_hover=-1;
   [panel setFrameOrigin:NSMakePoint(NSMinX(below),NSMinY(below)-size.height-4)];
   [panel makeKeyAndOrderFront:self];
}

+(instancetype)colorWellWithStyle:(NSColorWellStyle)style {
   NSColorWell *well=[[[self alloc] initWithFrame:NSMakeRect(0,0,style==NSColorWellStyleExpanded ? 64 : 44,28)] autorelease];

   [well setColorWellStyle:style];
   return well;
}

-(NSColorWellStyle)colorWellStyle {
   return _colorWellStyle;
}

-(void)setColorWellStyle:(NSColorWellStyle)style {
   _colorWellStyle=style;
   [self setNeedsDisplay:YES];
}

// a little hue wheel, the expanded well's colour panel button: thin hue wedges fading to white in the middle
static void drawHueWheel(NSRect box) {
   NSPoint c=NSMakePoint(NSMidX(box),NSMidY(box));
   CGFloat r=MIN(NSWidth(box),NSHeight(box))/2;
   const int steps=120;

   [NSGraphicsContext saveGraphicsState];
   [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(c.x-r,c.y-r,2*r,2*r)] addClip];
   for(int i=0;i<steps;i++){
    NSBezierPath *wedge=[NSBezierPath bezierPath];
    CGFloat a0=i*2*M_PI/steps, a1=(i+1.5)*2*M_PI/steps;

    [wedge moveToPoint:c];
    [wedge lineToPoint:NSMakePoint(c.x+1.2*r*cos(a0),c.y+1.2*r*sin(a0))];
    [wedge lineToPoint:NSMakePoint(c.x+1.2*r*cos(a1),c.y+1.2*r*sin(a1))];
    [wedge closePath];
    CGFloat h=6.0*i/steps, f=h-floor(h), rgb[3];

    switch((int)h%6){
     case 0: rgb[0]=1; rgb[1]=f; rgb[2]=0; break;
     case 1: rgb[0]=1-f; rgb[1]=1; rgb[2]=0; break;
     case 2: rgb[0]=0; rgb[1]=1; rgb[2]=f; break;
     case 3: rgb[0]=0; rgb[1]=1-f; rgb[2]=1; break;
     case 4: rgb[0]=f; rgb[1]=0; rgb[2]=1; break;
     default: rgb[0]=1; rgb[1]=0; rgb[2]=1-f; break;
    }
    [[NSColor colorWithCalibratedRed:rgb[0] green:rgb[1] blue:rgb[2] alpha:1] setFill];
    [wedge fill];
   }
   NSGradient *white=[[[NSGradient alloc] initWithStartingColor:[NSColor colorWithCalibratedWhite:1 alpha:1] endingColor:[NSColor colorWithCalibratedWhite:1 alpha:0]] autorelease];

   [white drawFromCenter:c radius:0 toCenter:c radius:r options:0];
   [NSGraphicsContext restoreGraphicsState];
   [[NSColor colorWithCalibratedWhite:0 alpha:0.15] setStroke];
   [[NSBezierPath bezierPathWithOvalInRect:NSMakeRect(c.x-r+0.25,c.y-r+0.25,2*r-0.5,2*r-0.5)] stroke];
}

// macOS 14's wells: a rounded white bezel round a framed swatch, a bare rounded swatch, or the bezel with a colour panel button
-(void)_pdDrawModernWellInRect:(NSRect)bounds {
   BOOL dark=[[self effectiveAppearance] _isDark];
   NSRect bezel=(NSWidth(bounds)>=20 && NSHeight(bounds)>=14) ? NSInsetRect(bounds,3,2) : bounds;
   NSColor *color=_color ?: [NSColor whiteColor];
   CGFloat alpha=[self isEnabled] ? 1 : 0.5;

   if(_colorWellStyle==NSColorWellStyleMinimal){
    NSBezierPath *shape=[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(bezel,0.5,0.5) xRadius:5 yRadius:5];

    [[color colorWithAlphaComponent:[color alphaComponent]*alpha] setFill];
    [shape fill];
    [([color blendedColorWithFraction:0.25 ofColor:[NSColor blackColor]] ?: [NSColor grayColor]) setStroke];
    [shape setLineWidth:1];
    [shape stroke];
    return;
   }

   NSBezierPath *shape=[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(bezel,0.5,0.5) xRadius:5 yRadius:5];

   // a faint drop under the bezel
   [[NSColor colorWithCalibratedWhite:0 alpha:dark ? 0.25 : 0.06] setFill];
   [[NSBezierPath bezierPathWithRoundedRect:NSOffsetRect(NSInsetRect(bezel,0.5,0.5),0,[self isFlipped] ? 1 : -1) xRadius:5 yRadius:5] fill];
   [[NSColor colorWithCalibratedWhite:dark ? 0.36 : 1 alpha:alpha] setFill];
   [shape fill];
   [[NSColor colorWithCalibratedWhite:0 alpha:dark ? 0.3 : 0.15] setStroke];
   [shape setLineWidth:0.5];
   [shape stroke];

   NSRect swatch=NSInsetRect(bezel,3,3);

   if(_colorWellStyle==NSColorWellStyleExpanded){
    NSRect button=NSMakeRect(NSMaxX(bezel)-20,NSMinY(bezel),20,NSHeight(bezel));

    swatch.size.width-=20;
    drawHueWheel(NSInsetRect(button,3,(NSHeight(button)-14)/2));
   }
   [color drawSwatchInRect:swatch];
   [[NSColor colorWithCalibratedWhite:dark ? 0.75 : 0.3 alpha:alpha] setFill];
   NSFrameRectWithWidth(swatch,1);

   if([self isActive]){
    [[NSColor controlAccentColor] setStroke];
    [shape setLineWidth:2];
    [shape stroke];
   }
}

-(void)takeColorFrom:sender {
   [self setColor:[sender color]];
}

-(void)mouseDown:(NSEvent *)event
{

        if(![self isEnabled]) {
                return;
        }
        // the expanded well's wheel opens the colour panel, the rest of it and the minimal well the swatches
        if (_colorWellStyle != NSColorWellStyleDefault) {
                NSPoint point = [self convertPoint:[event locationInWindow] fromView:nil];

                if (_colorWellStyle == NSColorWellStyleExpanded && point.x > NSMaxX(_bounds) - 23) {
                        [self activate:YES];
                        [[NSColorPanel sharedColorPanel] setColor:_color];
                        [[NSColorPanel sharedColorPanel] orderFront:self];
                }
                else
                        [self _pdShowSwatches];
                return;
        }

        if ([self isBordered]) {
                /*
                 * Bordered color wells have interesting logic:

                   o If the user clicks and drags in the swatch then they
                                can drag a color out - and the well becomes disabled

                   o If the user clicks on the border and drags then the control
                                activates or not depending on whether the mouse is within the
                                control or not

                   o If the user simply clicks in the swatch or the border
                                the well is toggled between active and inactive states
                 */
                BOOL    wasActive=[self isActive];
                NSPoint point=[self convertPoint:[event locationInWindow] fromView:nil];
                BOOL    mouseInBorder=!NSMouseInRect(point,NSInsetRect(_bounds,8,8),[self isFlipped]);
                BOOL canStartDrag = !mouseInBorder;
                if (mouseInBorder) {
                        // Toggle the initial state
                        if (wasActive)
                                [self deactivate];
                        else
                                [self activate: YES];
                        wasActive = !wasActive;
                }

                BOOL shouldStartDrag = NO;
                do {
                        event=[[self window] nextEventMatchingMask:NSLeftMouseUpMask|NSLeftMouseDraggedMask];
                        point=[self convertPoint:[event locationInWindow] fromView:nil];
                        BOOL mouseInBounds=NSMouseInRect(point,_bounds,[self isFlipped]);
                        if ([event type] == NSLeftMouseDragged) {
                                if (canStartDrag) {
                                        // Get dragging the color
                                        shouldStartDrag = YES;
                                } else{
                                        // Toggle the state based on where the cursor is
                                        if (mouseInBounds) {
                                                if (wasActive) {
                                                        [self activate: YES];
                                                } else {
                                                        [self deactivate];
                                                }
                                        } else {
                                                if (wasActive) {
                                                        [self deactivate];
                                                } else {
                                                        [self activate: YES];
                                                }
                                        }
                                }
                        } else if (mouseInBounds) {
                                // Just toggle the state
                                if (wasActive) {
                                        [self deactivate];
                                } else {
                                        [self activate: YES];
                                }
                        }
                } while ([event type] != NSLeftMouseUp && shouldStartDrag == NO);

                if (shouldStartDrag == NO) {
                        if ([self isActive] == YES) {
                                if (!([event modifierFlags] & NSShiftKeyMask)) {
                                        [self activate:YES];
                                }
                                [[NSColorPanel sharedColorPanel] setColor:[self color]];
                                [NSApp orderFrontColorPanel:self];
                        }
                        return;
                } else {
                        // We're going to drag a swatch so deactivate (like Cocoa)
                        [self deactivate];
                }
        }

        [NSColorPanel dragColor:_color withEvent:event fromView:self];
}

-(NSUInteger)draggingSourceOperationMaskForLocal:(BOOL)isLocal {
   return NSDragOperationCopy;
}

-(NSUInteger)draggingEntered:(id <NSDraggingInfo>)sender {
   return NSDragOperationCopy;
}

-(NSUInteger)draggingUpdated:(id <NSDraggingInfo>)sender {
   return NSDragOperationCopy;
}

-(BOOL)prepareForDragOperation:(id <NSDraggingInfo>)sender {
   return YES;
}

-(BOOL)performDragOperation:(id <NSDraggingInfo>)sender {
   NSPasteboard *pboard=[sender draggingPasteboard];
   NSColor      *color=[NSColor colorFromPasteboard:pboard];

   [self setColor:color];
   [self sendAction:_action to:_target];

   return YES;
}


@end
