/* Copyright (c) 2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <AppKit/NSAppearance.h>
#import <AppKit/NSGraphicsStyle.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSInterfaceTheme.h>
#import <objc/runtime.h>
#import <AppKit/NSInterfacePartAttributedString.h>
#import <AppKit/NSInterfacePartDisabledAttributedString.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSGraphicsContextFunctions.h>
#import "NSInterfaceGraphics.h"
#import <AppKit/PDControlDrawing.h>


// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
-(NSDictionary *)itemAttributes; // AppKit/NSComboBoxView.m
@end

@implementation NSGraphicsStyle

static NSDictionary *sNormalMenuTextAttributes = nil;
static NSDictionary *sSelectedMenuTextAttributes = nil;
static NSDictionary *sDimmedMenuTextAttributes = nil;
static NSDictionary *sDimmedMenuTextShadowAttributes = nil;

+ (void)initialize
{
	if (sNormalMenuTextAttributes == nil)
	{
		NSFont *menuFont = [NSFont menuFontOfSize:15.0];

		/* A nil font would truncate every dictionaryWithObjectsAndKeys: below
		 * at its first argument, leaving the attributes empty - so menu items
		 * drew nothing at all while still measuring and highlighting normally.
		 * Fall back to a font that is known to resolve. */
		if (menuFont == nil) {
			menuFont = [NSFont systemFontOfSize:15.0];
		}
		if (menuFont == nil) {
			menuFont = [NSFont userFontOfSize:15.0];
		}
		sNormalMenuTextAttributes = [[NSDictionary dictionaryWithObjectsAndKeys:
									  menuFont,NSFontAttributeName,
									  [NSColor menuItemTextColor],NSForegroundColorAttributeName,
									  nil] retain];
		sSelectedMenuTextAttributes = [[NSDictionary dictionaryWithObjectsAndKeys:
									   menuFont,NSFontAttributeName,
									   [NSColor selectedMenuItemTextColor],NSForegroundColorAttributeName,
										nil] retain];
		
		sDimmedMenuTextAttributes = [[NSDictionary dictionaryWithObjectsAndKeys:
									  menuFont,NSFontAttributeName,
									  [NSColor grayColor],NSForegroundColorAttributeName,
									  nil] retain];

		sDimmedMenuTextShadowAttributes = [[NSDictionary dictionaryWithObjectsAndKeys:
											menuFont,NSFontAttributeName,
											[NSColor whiteColor],NSForegroundColorAttributeName,
											nil] retain];
	}
}

-initWithView:(NSView *)view {
   /* Not retained: the style is a draw-time helper and never outlives its
    * view, and the view now owns the style (see -graphicsStyle), so retaining
    * here would be a cycle and the view would never deallocate. */
   _view=view;
   return self;
}

-(void)dealloc {
   /* _view is not retained - see -initWithView:. */
   [super dealloc];
}

@end

@implementation NSGraphicsStyle (NSMenu)


#define TITLE_TOP_MARGIN 2
#define TITLE_BOTTOM_MARGIN 2
#define BRANCH_ARROW_LEFT_MARGIN 2
#define BRANCH_ARROW_RIGHT_MARGIN 2

-(NSInterfacePartAttributedString *)branchArrow
{
	static NSInterfacePartAttributedString *sBranchArrow = nil;

	if (sBranchArrow == nil)
		sBranchArrow = [[NSInterfacePartAttributedString alloc] initWithFACharacter:0xF054];
	return sBranchArrow;
}

- (NSInterfacePartAttributedString *)checkMark
{
	static NSInterfacePartAttributedString *sCheckMark = nil;
	
	if (sCheckMark == nil)
		sCheckMark = [[NSInterfacePartAttributedString alloc] initWithFACharacter:0xF00C];
	return sCheckMark;
}

-(NSSize)menuItemSeparatorSize {
	return NSMakeSize(0,7 /*9*/);
}

-(Margins)menuItemBranchArrowMargins {
	Margins result = [self menuItemTextMargins];
	
	result.left = BRANCH_ARROW_LEFT_MARGIN;
	result.right = BRANCH_ARROW_RIGHT_MARGIN;
	
	return result;
}

-(NSSize)menuItemBranchArrowSize {
   return NSMakeSize(5,22 /*9*/);
}

-(NSSize)menuItemCheckMarkSize {
	NSSize result = [[self checkMark] size];
	
	return result;
}

-(Margins)menuItemGutterMargins {
	Margins result;
	
	result.left = 0;
	result.right = 0;
	result.top = TITLE_TOP_MARGIN;
	result.bottom = TITLE_BOTTOM_MARGIN;

	return result;
}

-(NSSize)menuItemGutterSize {
	NSSize result = NSZeroSize;
	Margins margins = [self menuItemGutterMargins];
	
	result = [self menuItemCheckMarkSize];
	
	result.height += (margins.top + margins.bottom);
	result.width += (margins.left + margins.right);
	
	return result;
}

/* Delegate this back to view class because horizontal menu bar is different than
 * vertical drop downs
 */
-(Margins)menuItemTextMargins {
    return [_view menuItemTextMargins];
}

-(NSSize)menuItemTextSize:(NSString *)title {
	NSSize result = NSZeroSize;
	Margins margins = [self menuItemTextMargins];
	
	result = [title sizeWithAttributes:sNormalMenuTextAttributes];
	
	result.height += (margins.top + margins.bottom);
	result.width += (margins.left + margins.right);
	
	return result;
}

-(NSSize)menuItemAttributedTextSize:(NSAttributedString *)title {
	NSSize result = NSZeroSize;
	Margins margins = [self menuItemTextMargins];
	
	result = [title size];
	
	result.height += (margins.top + margins.bottom);
	result.width += (margins.left + margins.right);
	
	return result;
}

// this is the in-window bar which we dropped
-(CGFloat)menuBarHeight
{
    return 0.0;
}

-(CGFloat)menuItemGutterGap
{
	return 0;
}

-(void)drawMenuSeparatorInRect:(NSRect)rect 
{
	NSPoint point = NSMakePoint(rect.origin.x + 6, rect.origin.y + 3);
	float   width = rect.size.width - 6;
	
	[[NSColor grayColor] setFill];
	NSRectFill(NSMakeRect(point.x,point.y,width,1));
	//[[NSColor whiteColor] setFill];
	//NSRectFill(NSMakeRect(point.x,point.y+1,width,1));
}

-(void)drawMenuGutterInRect:(NSRect)rect
{
	// Nothing to do.
}

-(NSDictionary *)_menuTextAttributesEnabled:(BOOL)enabled selected:(BOOL)selected
{
	NSDictionary *fallback = enabled
		? (selected ? sSelectedMenuTextAttributes : sNormalMenuTextAttributes)
		: sDimmedMenuTextAttributes;

	if (![_view respondsToSelector:@selector(itemAttributes)]) {
		return fallback;
	}

	NSFont *font = [[(id)_view itemAttributes] objectForKey:NSFontAttributeName];

	if (font == nil) {
		return fallback;
	}

	NSColor *colour = enabled
		? (selected ? [NSColor selectedMenuItemTextColor] : [NSColor menuItemTextColor])
		: [NSColor grayColor];

	if (colour == nil) {
		return fallback;
	}
	return [NSDictionary dictionaryWithObjectsAndKeys:
	        font, NSFontAttributeName, colour, NSForegroundColorAttributeName, nil];
}

-(void)drawMenuItemText:(NSString *)string inRect:(NSRect)rect enabled:(BOOL)enabled selected:(BOOL)selected
{
    // Ensure we have enough width - fractional widths give float comparison trouble
    rect.size.width = ceilf(rect.size.width);
    
	Margins margins=[self menuItemTextMargins];
	
	rect.origin.x += margins.left;
	rect.origin.y += margins.top;
	rect.size.width -= (margins.left + margins.right);
	rect.size.height -= (margins.top + margins.bottom);
	
	[string drawInRect:rect
	    withAttributes:[self _menuTextAttributesEnabled:enabled selected:selected]];
}

-(void)drawAttributedMenuItemText:(NSAttributedString *)string inRect:(NSRect)rect enabled:(BOOL)enabled selected:(BOOL)selected
{
    // Ensure we have enough width - fractional widths give float comparison trouble
    rect.size.width = ceilf(rect.size.width);

	NSMutableAttributedString* mutableString = [string mutableCopy];
	
	Margins margins=[self menuItemTextMargins];
	
	rect.origin.x += margins.left;
	rect.origin.y += margins.top;
	rect.size.width -= (margins.left + margins.right);
	rect.size.height -= (margins.top + margins.bottom);
	
	NSRange range = NSMakeRange(0, [string length]);
	
	if (enabled)
	{
		if (!selected) {
			[mutableString addAttributes: [NSDictionary dictionaryWithObject: [NSColor menuItemTextColor] forKey: NSForegroundColorAttributeName] range: range];
		}
		[mutableString drawInRect:rect];
	}
	else
	{
#if 0
		if (!selected)
		{
			[mutableString addAttributes: [NSDictionary dictionaryWithObject: [NSColor grayColor] forKey: NSForegroundColorAttributeName] range: range];
			NSRect offsetRect = rect;
			offsetRect.origin.x += 1;
			offsetRect.origin.y += 1;
			[mutableString drawInRect:offsetRect];
		} 
#endif
                    [mutableString addAttributes: [NSDictionary dictionaryWithObject: [NSColor grayColor] forKey: NSForegroundColorAttributeName] range: range];
                    [mutableString drawInRect:rect];
	}
}

-(void)drawMenuCheckmarkInRect:(NSRect)rect enabled:(BOOL)enabled selected:(BOOL)selected {
	NSColor                         *color;
	NSInterfacePartAttributedString *checkMark;
	Margins                         margins=[self menuItemTextMargins];
	
	if (enabled)
		color = selected ? [NSColor selectedControlTextColor] : [NSColor menuItemTextColor];
	else
		color = [NSColor disabledControlTextColor];
	
	checkMark = [[NSInterfacePartAttributedString alloc] initWithCharacter:0xF00C
																  fontName:@"Font Awesome 5 Free-Solid"
																 pointSize:10
																	 color:color];
	rect.origin.x += margins.left;
	rect.origin.y += margins.top;

	[checkMark drawAtPoint:rect.origin];
}


-(void)drawMenuBranchArrowInRect:(NSRect)rect enabled:(BOOL)enabled selected:(BOOL)selected {
	CGContextRef context = [[NSGraphicsContext currentContext] graphicsPort];
	NSColor      *color;
	Margins      margins=[self menuItemBranchArrowMargins];
	NSRect       themeRect = rect;
	
	if (enabled)
		color = selected ? [NSColor selectedControlTextColor] : [NSColor menuItemTextColor];
	else
		color = [NSColor disabledControlTextColor];
	
	[color set];
	
	themeRect.origin.x += margins.left;
	themeRect.origin.y += margins.top;
	themeRect.size.width -= (margins.left + margins.right);
	themeRect.size.height -= (margins.top + margins.bottom);
	
	CGContextBeginPath(context);
	CGContextMoveToPoint(context,NSMinX(themeRect),NSMaxY(themeRect));
	CGContextAddLineToPoint(context,NSMaxX(themeRect),NSMidY(themeRect));
	CGContextAddLineToPoint(context,NSMinX(themeRect),NSMinY(themeRect));
	CGContextClosePath(context);
	CGContextFillPath(context);
}

-(void)drawMenuSelectionInRect:(NSRect)rect enabled:(BOOL)enabled
{
	if (enabled)
	{
		if ([[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemeMenuSelection
		                                            inRect:rect]) {
			return;
		}
		[[NSColor selectedMenuItemColor] setFill];
		NSRectFill(rect);
	}
}

-(void)drawMenuWindowBackgroundInRect:(NSRect)rect {
    if ([[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemeMenuWindowBackground
                                                inRect:rect]) {
        return;
    }
    [[NSColor menuBackgroundColor] setFill];
	NSRectFill(rect);
	[[NSColor windowFrameColor] set];
	NSFrameRect(rect);
}

-(void)drawMenuBarItemBorderInRect:(NSRect)rect hover:(BOOL)hovering selected:(BOOL)selected
{
	if (selected || hovering)
	{
		if ([[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemeMenuBarItemSelected
		                                            inRect:rect]) {
			return;
		}
		[[NSColor selectedMenuItemColor] setFill];
		NSRectFill(rect);
	}
}

-(void)drawMenuBarBackgroundInRect:(NSRect)rect {
	if ([[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemeMenuBarBackground
	                                            inRect:rect]) {
		return;
	}
	[[NSColor mainMenuBarColor] setFill];
	NSRectFill(rect);
}

@end

@implementation NSGraphicsStyle (NSButton)

-(void)drawUnborderedButtonInRect:(NSRect)rect defaulted:(BOOL)defaulted {
   if(defaulted){
    [[NSColor blackColor] setFill];
    NSRectFill(rect);
   }
}

static BOOL drawingDark(void) {
   return [[NSAppearance currentDrawingAppearance] _isDark];
}

// a capsule push button, a translucent fill under a hairline, the default one in the accent colour
static void drawModernButton(NSRect rect,NSColor *fill,BOOL outlined) {
   NSRect body=NSInsetRect(rect,0.5,0.5);
   CGFloat radius=body.size.height/2;
   NSBezierPath *shape=[NSBezierPath bezierPathWithRoundedRect:body xRadius:radius yRadius:radius];

   [fill setFill];
   [shape fill];
   if(outlined){
    BOOL contrast=PDDisplayOption(PDDisplayIncreaseContrast);

    [[NSColor colorWithCalibratedWhite:drawingDark() ? 1 : 0 alpha:contrast ? 0.75 : (drawingDark() ? 0.12 : 0.18)] setStroke];
    [shape setLineWidth:contrast ? 1 : 0.75];
    [shape stroke];
   }
}

// the fill lightens the window in light mode and is a soft white veil in dark mode
static NSColor *buttonFill(CGFloat light,CGFloat dark) {
   if(drawingDark())
    return [NSColor colorWithCalibratedWhite:1 alpha:dark];
   return [NSColor colorWithCalibratedWhite:light alpha:0.9];
}

-(void)drawPushButtonNormalInRect:(NSRect)rect defaulted:(BOOL)defaulted {
   if([[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemePushButtonNormal
                                              inRect:rect])
    return;

   if(defaulted)
    drawModernButton(rect,[NSColor controlAccentColor],NO);
   else
    drawModernButton(rect,buttonFill(1,0.14),YES);
}

-(void)drawPushButtonPressedInRect:(NSRect)rect {
   if([[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemePushButtonPressed
                                              inRect:rect])
    return;

   drawModernButton(rect,buttonFill(0.84,0.24),YES);
}

-(void)drawPushButtonHighlightedInRect:(NSRect)rect {
   if([[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemePushButtonHighlighted
                                              inRect:rect])
    return;

   drawModernButton(rect,buttonFill(0.9,0.20),YES);
}

-(NSSize)sizeOfButtonImage:(NSImage *)image enabled:(BOOL)enabled mixed:(BOOL)mixed {
   return [image size];
}

// checkbox and radio glyphs, an accent fill with a white mark when on, a hairline when off
static BOOL drawToggleGlyph(NSImage *image,NSRect rect,BOOL enabled,BOOL mixed) {
   NSString *name=[image name];
   BOOL radio=[name isEqualToString:@"NSRadioButton"] || [name isEqualToString:@"NSHighlightedRadioButton"];
   BOOL check=[name isEqualToString:@"NSSwitch"] || [name isEqualToString:@"NSHighlightedSwitch"];
   BOOL on=[name hasPrefix:@"NSHighlighted"] || mixed;
   CGContextRef ctx=[[NSGraphicsContext currentContext] graphicsPort];
   NSRect box=NSInsetRect(rect,0.5,0.5);
   NSBezierPath *shape;

   if(!radio && !check)
    return NO;

   shape=radio ? [NSBezierPath bezierPathWithOvalInRect:box] : [NSBezierPath bezierPathWithRoundedRect:box xRadius:3.5 yRadius:3.5];
   CGContextSaveGState(ctx);
   if(!enabled)
    CGContextSetAlpha(ctx,0.45);
   if(on){
    [[NSColor controlAccentColor] setFill];
    [shape fill];
   }
   else {
    [(drawingDark() ? [NSColor colorWithCalibratedWhite:1 alpha:0.10] : [NSColor whiteColor]) setFill];
    [shape fill];
    [[NSColor colorWithCalibratedWhite:drawingDark() ? 1 : 0 alpha:drawingDark() ? 0.30 : 0.28] setStroke];
    [shape setLineWidth:0.75];
    [shape stroke];
   }
   if(on){
    NSBezierPath *mark=[NSBezierPath bezierPath];

    [[NSColor whiteColor] set];
    if(radio)
     [[NSBezierPath bezierPathWithOvalInRect:NSInsetRect(box,4.25,4.25)] fill];
    else {
     // the context is unflipped here, so y grows upwards
     if(mixed){
      [mark moveToPoint:NSMakePoint(NSMinX(box)+3.5,NSMidY(box))];
      [mark lineToPoint:NSMakePoint(NSMaxX(box)-3.5,NSMidY(box))];
     }
     else {
      [mark moveToPoint:NSMakePoint(NSMinX(box)+3.2,NSMinY(box)+6.8)];
      [mark lineToPoint:NSMakePoint(NSMinX(box)+5.6,NSMinY(box)+4.2)];
      [mark lineToPoint:NSMakePoint(NSMaxX(box)-3,NSMaxY(box)-3.4)];
     }
     [mark setLineWidth:1.8];
     [mark setLineCapStyle:NSRoundLineCapStyle];
     [mark setLineJoinStyle:NSRoundLineJoinStyle];
     [mark stroke];
    }
   }
   CGContextRestoreGState(ctx);
   return YES;
}

-(void)drawButtonImage:(NSImage *)image inRect:(NSRect)rect enabled:(BOOL)enabled mixed:(BOOL)mixed {
   float fraction=enabled?1.0:0.5;

   if(drawToggleGlyph(image,rect,enabled,mixed))
    return;
   [image drawInRect:rect fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:fraction];
}

@end

@implementation NSGraphicsStyle (NSBrowser)

-(void)drawBrowserTitleBackgroundInRect:(NSRect)rect {
   NSInterfaceDrawBrowserHeader(rect,rect);
}

-(void)drawBrowserHorizontalScrollerWellInRect:(NSRect)rect clipRect:(NSRect)clipRect {
   NSDrawGrayBezel(rect,clipRect);
}

@end

@implementation NSGraphicsStyle (NSColorWell)

-(NSRect)drawColorWellBorderInRect:(NSRect)rect enabled:(BOOL)enabled bordered:(BOOL)bordered active:(BOOL)active {
   if(bordered){
    if(active)
     NSInterfaceDrawHighlightedButton(rect,rect);
    else
     NSInterfaceDrawButton(rect,rect);
    
    rect=NSInsetRect(rect,6,6);
     
    if(enabled)
     NSDrawGrayBezel(rect,rect);
   }
   else {
    if(enabled){
     NSDrawGrayBezel(rect,rect);
    }
   }
   
   return NSInsetRect(rect,2,2);
}

@end

@implementation NSGraphicsStyle (NSPopUpButton)

-(void)drawPopUpButtonWindowBackgroundInRect:(NSRect)rect {
	[[NSColor menuBackgroundColor] setFill];
	NSRectFill(rect);
	[[NSColor blackColor] setStroke];
	NSFrameRect(rect);
}

@end

@implementation NSGraphicsStyle (NSOutlineView)

-(void)drawOutlineViewGridInRect:(NSRect)rect {
   NSInterfaceDrawOutlineGrid(rect,NSCurrentGraphicsPort());
}

@end

@implementation NSGraphicsStyle (NSProgressIndicator)

-(NSRect)drawProgressIndicatorBackground:(NSRect)rect clipRect:(NSRect)clipRect bezeled:(BOOL)bezeled {
   if(bezeled){
    NSInterfaceDrawProgressIndicatorBezel(rect,clipRect);
    return NSInsetRect(rect,2,2);
   }
   else {
    [[[_view window] backgroundColor] setFill];
    NSRectFill(rect);
    return rect;
   }
}

-(void)drawProgressIndicatorChunk:(NSRect)rect {
   [[NSColor selectedControlColor] setFill];
   NSRectFill(rect);
}

// rough estimates
#define BLOCK_WIDTH	8.0
#define BLOCK_SPACING	2.0

-(void)drawProgressIndicatorIndeterminate:(NSRect)rect clipRect:(NSRect)clipRect bezeled:(BOOL)bezeled animation:(double)animation {
   if(bezeled)
    rect=[self drawProgressIndicatorBackground:rect clipRect:clipRect bezeled:bezeled];

    NSRect progressRect = rect;
    NSRect blockRect = progressRect;
    int numBlocks;

    numBlocks = (animation * progressRect.size.width)/(BLOCK_WIDTH + BLOCK_SPACING);

    if (numBlocks > 0)
        numBlocks++;

    while (numBlocks-->=0) {
        blockRect.size.width = BLOCK_WIDTH;

        if (NSMaxX(blockRect) > NSMaxX(progressRect))
            blockRect.size.width -= (NSMaxX(blockRect) - NSMaxX(progressRect));

        if (blockRect.size.width > 0) {
            if (numBlocks < 2) {
               [self drawProgressIndicatorChunk:blockRect];
            }
            blockRect.origin.x += BLOCK_WIDTH + BLOCK_SPACING;
        }
    }
}

-(void)drawProgressIndicatorDeterminate:(NSRect)rect clipRect:(NSRect)clipRect bezeled:(BOOL)bezeled value:(double)value {
   if(bezeled)
    rect=[self drawProgressIndicatorBackground:rect clipRect:clipRect bezeled:bezeled];

    NSRect progressRect = rect;
    NSRect blockRect = progressRect;
    int numBlocks;
                
    numBlocks = (value * progressRect.size.width)/(BLOCK_WIDTH + BLOCK_SPACING);
    
    if (numBlocks > 0)
        numBlocks++;

    while (numBlocks-->=0) {
        blockRect.size.width = BLOCK_WIDTH;

        if (NSMaxX(blockRect) > NSMaxX(progressRect))
            blockRect.size.width -= (NSMaxX(blockRect) - NSMaxX(progressRect));

        if (blockRect.size.width > 0) {
            [self drawProgressIndicatorChunk:blockRect];
            blockRect.origin.x += BLOCK_WIDTH + BLOCK_SPACING;
        }
    }
}

@end

@implementation NSGraphicsStyle (NSScroller)

-(void)drawScrollerButtonInRect:(NSRect)rect enabled:(BOOL)enabled pressed:(BOOL)pressed vertical:(BOOL)vertical upOrLeft:(BOOL)upOrLeft {
   unichar code=vertical?(upOrLeft?0xF0D8:0xF0D7):(upOrLeft?0xF0D9:0xF0DA);
   Class   class;
   NSInterfacePart *arrow;
   
   if(enabled)
    class=[NSInterfacePartAttributedString class];
   else
    class=[NSInterfacePartDisabledAttributedString class];

   arrow=[[[class alloc] initWithFACharacter:code] autorelease];
   
   if(!NSIsEmptyRect(rect)){
    NSSize arrowSize=[arrow size];

    if(pressed)
     NSInterfaceDrawDepressedScrollerButton(rect,rect);
    else
     NSInterfaceDrawScrollerButton(rect,rect);

    if(rect.size.height>8 && rect.size.width>8){
     NSPoint point=rect.origin;

     point.x+=floor((rect.size.width-arrowSize.width)/2);
     point.y+=floor((rect.size.height-arrowSize.height)/2);
     [arrow drawAtPoint:point];
    }
   }
}

// the theme's knob and track for the appearance being drawn, a .dark part first in dark mode
-(void)drawScrollerKnobInRect:(NSRect)rect vertical:(BOOL)vertical highlight:(BOOL)highlight {
   if([[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemeScrollerKnob state:nil inRect:rect flipped:NO dark:drawingDark()])
    return;
   if(drawingDark()){
    [[NSColor colorWithCalibratedWhite:highlight ? 0.62 : 0.42 alpha:1] setFill];
    NSRectFill(rect);
    return;
   }
   NSDrawButton(rect,rect);
}

-(void)drawScrollerTrackInRect:(NSRect)rect vertical:(BOOL)vertical upOrLeft:(BOOL)upOrLeft {
   if([[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemeScrollerTrack state:nil inRect:rect flipped:NO dark:drawingDark()])
    return;

   [[NSColor colorWithCalibratedWhite:drawingDark() ? 0.17 : 0.9 alpha:1] setFill];
   NSRectFill(rect);
}

-(void)drawScrollerTrackInRect:(NSRect)rect vertical:(BOOL)vertical {
   [self drawScrollerTrackInRect:rect vertical:vertical upOrLeft:NO];
}

@end

@implementation NSGraphicsStyle (NSSlider)

-(NSSize)sliderKnobSizeForControlSize:(NSControlSize)controlSize {

   switch(controlSize){
    default:
    case NSRegularControlSize: // aqua is 17x19
      return NSMakeSize(12,15); // this is Windows specific, uxtheme part size request was failing, hardcoded, sigh
     
    case NSSmallControlSize: // aqua is 13x15
      return NSMakeSize(9,13);
     
    case NSMiniControlSize: // aqua is 11x11
      return NSMakeSize(11,11);
   }
   
}

-(void)drawSliderKnobInRect:(NSRect)rect vertical:(BOOL)vertical highlighted:(BOOL)highlighted hasTickMarks:(BOOL)hasTickMarks tickMarkPosition:(NSTickMarkPosition)tickMarkPosition {
   NSDrawButton(rect,rect);

   if(highlighted) {
    [[NSColor whiteColor] setFill];
    NSRectFill(NSInsetRect(rect,1,1));
   }
}

-(void)drawSliderTrackInRect:(NSRect)rect vertical:(BOOL)vertical hasTickMarks:(BOOL)hasTickMarks {
   NSRect groove=rect;

   if(vertical){
    groove.size.width=4;
    groove.origin.x=floor(rect.origin.x+(rect.size.width-4)/2);
   }
   else {
    groove.size.height=4;
    groove.origin.y=floor(rect.origin.y+(rect.size.height-4)/2);
   }

   // a flat rounded groove, not the old sunken bezel
   [[NSColor colorWithCalibratedWhite:drawingDark() ? 1 : 0 alpha:drawingDark() ? 0.2 : 0.1] setFill];
   [[NSBezierPath bezierPathWithRoundedRect:groove xRadius:2 yRadius:2] fill];
}

-(void)drawSliderTickInRect:(NSRect)rect {
   [[NSColor blackColor] setFill];
   NSRectFill(rect);
}

@end

@implementation NSGraphicsStyle (NSStepper)

-(void)drawStepperButtonInRect:(NSRect)rect clipRect:(NSRect)clipRect enabled:(BOOL)enabled highlighted:(BOOL)highlighted upNotDown:(BOOL)upNotDown {
   unichar         code=upNotDown?0xF0D8:0xF0D7;
   NSInterfacePart *arrow;
     
   if(enabled)
    arrow=[[[NSInterfacePartAttributedString alloc] initWithFACharacter:code] autorelease];
   else
    arrow=[[[NSInterfacePartDisabledAttributedString alloc] initWithFACharacter:code] autorelease];
      
   // a rounded white half with a hairline, darker while pressed
   NSBezierPath *half=[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(rect,0.5,0.5) xRadius:4 yRadius:4];

   [[NSColor colorWithCalibratedWhite:drawingDark() ? (highlighted ? 0.5 : 0.36) : (highlighted ? 0.85 : 1) alpha:1] setFill];
   [half fill];
   [[NSColor colorWithCalibratedWhite:0 alpha:0.18] setStroke];
   [half setLineWidth:0.5];
   [half stroke];
      
   rect.origin.x += rect.size.width/2;
   rect.origin.x -= [arrow size].width/2;
   rect.origin.y += rect.size.height/2;
   rect.origin.y -= [arrow size].height/2;
   [arrow drawAtPoint:rect.origin];
}

@end

@implementation NSGraphicsStyle (NSTableView)

-(void)drawTableViewHeaderInRect:(NSRect)rect highlighted:(BOOL)highlighted {
   if(![[NSInterfaceTheme currentTheme] drawPartNamed:NSInterfaceThemeTableViewHeader
                                               inRect:rect])
    NSDrawButton(rect, rect);
    
   if(highlighted){
    [[NSColor darkGrayColor] setFill];
    NSRectFill(NSInsetRect(rect,2,2));
   }
}

// the corner above a vertical scroller continues the header, in light and dark
-(void)drawTableViewCornerInRect:(NSRect)rect {
   [self drawTableViewHeaderInRect:rect highlighted:NO];
}

@end

@implementation NSGraphicsStyle (NSBox)

// box borders are the separator hairline macOS 15 draws, whatever the border type
// stroked, NSFrameRect copies pixels and would print the translucent grey as near black
-(void)drawBoxWithLineInRect:(NSRect)rect {
   NSBezierPath *line=[NSBezierPath bezierPathWithRect:NSInsetRect(rect,0.5,0.5)];

   [[NSColor colorWithCalibratedWhite:drawingDark() ? 1 : 0 alpha:drawingDark() ? 0.16 : 0.12] setStroke];
   [line setLineWidth:1];
   [line stroke];
}

-(void)drawBoxWithBezelInRect:(NSRect)rect clipRect:(NSRect)clipRect {
   [self drawBoxWithLineInRect:rect];
}

-(void)drawBoxWithGrooveInRect:(NSRect)rect clipRect:(NSRect)clipRect {
   [self drawBoxWithLineInRect:rect];
}

@end

@implementation NSGraphicsStyle (NSComboBox)

-(void)drawComboBoxButtonInRect:(NSRect)rect enabled:(BOOL)enabled bordered:(BOOL)bordered pressed:(BOOL)pressed {
   NSImage *image=[NSImage imageNamed:@"NSComboBoxCellDown"];
   NSSize   imageSize=[image size];
   NSRect   imageRect;
   
   if(pressed)
    NSInterfaceDrawDepressedButton(rect,rect);
   else
    NSDrawButton(rect,rect);
    
   imageRect.origin.x=rect.origin.x+(rect.size.width-imageSize.width)/2+(pressed?1:0);
   imageRect.origin.y=rect.origin.y+(rect.size.height-imageSize.height)/2+(pressed?-1:0);
   imageRect.size=imageSize;
   
   [self drawButtonImage:image inRect:imageRect enabled:enabled mixed:NO];
}

@end

@implementation NSGraphicsStyle (NSTabView)

-(void)drawTabInRect:(NSRect)rect clipRect:(NSRect)clipRect color:(NSColor *)color selected:(BOOL)selected {
    NSRect originalRect=rect;
    NSRect rects[8];
    NSColor *colors[8];
    int i;

    if(selected){
       rect.origin.x-=2;
       rect.size.width+=3;
    }
    else {
     rect.size.height-=2;
    }

    for(i=0; i<8; i++)
        rects[i]=rect;

    colors[0]=[NSColor controlColor];
    if(selected){
     rects[0].origin.y-=1;
     rects[0].size.height+=1;
    }
    colors[1]=color;
    rects[1]=NSInsetRect(rect,1,1);
    colors[2]=[NSColor whiteColor];
    rects[2].size.width=1;
    rects[2].size.height-=2;
    if(selected){
     rects[2].origin.y-=1;
     rects[2].size.height+=1;
    }
    colors[3]=[NSColor whiteColor];
    rects[3].origin.x+=1;
    rects[3].origin.y+=rect.size.height-2;
    rects[3].size.width=1;
    rects[3].size.height=1;
    colors[4]=[NSColor whiteColor];
    rects[4].origin.x+=2;
    rects[4].origin.y+=rect.size.height-1;
    rects[4].size.width=rect.size.width-4;
    rects[4].size.height=1;
    colors[5]=[NSColor blackColor];
    rects[5].origin.x+=rect.size.width-2;
    rects[5].origin.y+=rect.size.height-2;
    rects[5].size.width=1;
    rects[5].size.height=1;
    colors[6]=[NSColor controlShadowColor];
    rects[6].origin.x+=rect.size.width-2;
    rects[6].size.width=1;
    rects[6].size.height-=2;
    colors[7]=[NSColor blackColor];
    rects[7].origin.x+=rect.size.width-1;
    rects[7].size.width=1;
    rects[7].size.height-=2;
    if(selected){
     rects[7].origin.y-=1;
     rects[7].size.height+=1;
    }

    for(i=0; i<8; i++) {
        [colors[i] setFill];
        NSRectFill(rects[i]);
    }
    
    if(selected){ // cleanup
     NSRect erase=originalRect;
     
     [[NSColor controlColor] setFill];
     erase.size.height=2;
     erase=NSInsetRect(erase,1,0);
     NSRectFill(erase);
    }
}

-(void)drawTabPaneInRect:(NSRect)rect {
   NSDrawButton(rect,rect);
}

-(void)drawTabViewBackgroundInRect:(NSRect)rect {
   // do nothing
}

@end

@implementation NSGraphicsStyle (NSTextField)

-(void)drawTextFieldBorderInRect:(NSRect)rect bezeledNotLine:(BOOL)bezeledNotLine {
   [self drawTextFieldBezelInRect:rect background:nil focused:NO capsule:NO];
}

// a rounded field with a hairline edge, focus adds the accent ring macOS draws around the active field
// without a background of its own the field is white, or a faint veil in dark mode
-(void)drawTextFieldBezelInRect:(NSRect)rect background:(NSColor *)background focused:(BOOL)focused capsule:(BOOL)capsule {
   NSRect body=NSInsetRect(rect,1.5,1.5);
   CGFloat radius=capsule?NSHeight(body)/2:6;
   NSBezierPath *shape=[NSBezierPath bezierPathWithRoundedRect:body xRadius:radius yRadius:radius];

   if(background==nil)
    background=drawingDark() ? [NSColor colorWithCalibratedWhite:1 alpha:0.07] : [NSColor whiteColor];
   [background setFill];
   [shape fill];
   [[NSColor colorWithCalibratedWhite:drawingDark() ? 1 : 0 alpha:drawingDark() ? 0.16 : 0.18] setStroke];
   [shape setLineWidth:0.75];
   [shape stroke];
   if(focused){
    NSBezierPath *ring=[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(rect,0.5,0.5) xRadius:radius+1 yRadius:radius+1];

    [[[NSColor controlAccentColor] colorWithAlphaComponent:0.4] setStroke];
    [ring setLineWidth:2.5];
    [ring stroke];
   }
}

-(void)drawTextViewInsertionPointInRect:(NSRect)rect color:(NSColor *)color {
   [color setFill];
   NSRectFill(rect);
}

@end

@implementation NSView(NSGraphicsStyle)

-(NSGraphicsStyle *)graphicsStyle {
   /* One per view, not one per draw call: -sizeOfItem: and -rectOfItemAtIndex:
    * ask for the style inside loops, so this used to allocate once per item on
    * every redraw. Kept on the view itself so no two views share an instance. */
   static const char kGraphicsStyleKey = 0;
   NSGraphicsStyle *style = objc_getAssociatedObject(self, &kGraphicsStyleKey);

   if (style == nil) {
      // the theme picks the class that draws the controls
      style = [[[[NSInterfaceTheme currentTheme] rendererClass] alloc] initWithView:self];
      objc_setAssociatedObject(self, &kGraphicsStyleKey, style,
                               OBJC_ASSOCIATION_RETAIN_NONATOMIC);
      [style release];
   }
   return style;
}

@end
