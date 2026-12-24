/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSTextFieldCell.h>
#import <AppKit/PDControlDrawing.h>
#import <AppKit/NSAppearance.h>
#import <AppKit/NSControl.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSAttributedString.h>
#import <AppKit/NSStringDrawing.h>
#import <AppKit/NSGraphicsContext.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSGraphicsStyle.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSParagraphStyle.h>
#import <AppKit/NSStringDrawer.h>
#import <Foundation/NSKeyedArchiver.h>
#import <AppKit/NSObject+BindingSupport.h>
#import <AppKit/NSRaise.h>


// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
-(NSResponder *)firstResponder; // AppKit/NSWindow.m
-(BOOL)isKeyWindow; // AppKit/NSWindow.m
@end

@implementation NSTextFieldCell

-(void)encodeWithCoder:(NSCoder *)coder {
   NSUnimplementedMethod();
}

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];

   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;

    _drawsBackground=[keyed decodeBoolForKey:@"NSDrawsBackground"];
    _backgroundColor=[[keyed decodeObjectForKey:@"NSBackgroundColor"] retain];
    _textColor=[[keyed decodeObjectForKey:@"NSTextColor"] retain];
    _bezelStyle=[keyed decodeIntegerForKey:@"NSTextBezelStyle"];
    _placeholder=[[keyed decodeObjectForKey:@"NSPlaceholderString"] retain];
   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"%@ can not initWithCoder:%@",[self class],[coder class]];
   }

   return self;
}

-initTextCell:(NSString *)string {
  [super initTextCell:string];
  // default for _isBezeled=NO;
  return self;
}

// Override NSCell behavior of creating an image/null type cell
-init {
   return [self initTextCell:@""];
}

-(void)dealloc {
   [_backgroundColor release];
   [_textColor release];
   [super dealloc];
}

-copyWithZone:(NSZone *)zone {
    NSTextFieldCell *cell = [super copyWithZone:zone];

    cell->_backgroundColor=[_backgroundColor copy];
    cell->_textColor=[_textColor copy];

    return cell;
}

-(NSCellType)type {
   return NSTextCellType;
}

-(NSColor *)backgroundColor {
   return _backgroundColor;
}

-(NSColor *)textColor {
   return _textColor;
}

-(BOOL)drawsBackground {
   return _drawsBackground;
}

-(NSTextFieldBezelStyle)bezelStyle {
   return _bezelStyle;
}

-(NSString *)placeholderString {
   if([_placeholder isKindOfClass:[NSString class]])
    return _placeholder;

   return nil;
}

-(NSAttributedString *)placeholderAttributedString {
   if([_placeholder isKindOfClass:[NSAttributedString class]])
    return _placeholder;

   return nil;
}

-(void)setBackgroundColor:(NSColor *)color {
   color=[color retain];
   [_backgroundColor release];
   _backgroundColor=color;
}

-(void)setTextColor:(NSColor *)color {
   color=[color retain];
   [_textColor release];
   _textColor=color;
}

-(void)setDrawsBackground:(BOOL)flag {
   _drawsBackground=flag;
}

-(void)setBezelStyle:(NSTextFieldBezelStyle)value {
   _bezelStyle=value;
}

-(void)setPlaceholderString:(NSString *)value {
   value=[value copy];
   [_placeholder release];
   _placeholder=value;
}

-(void)setPlaceholderAttributedString:(NSAttributedString *)value {
   value=[value copy];
   [_placeholder release];
   _placeholder=value;
}

// the text rect macOS 15 gives a field, two points in from the sides and three below the top
-(NSRect)_valueRectForBounds:(NSRect)rect flipped:(BOOL)flipped {
   if([self isBezeled] && [self bezelStyle]==NSTextFieldRoundedBezel){
    CGFloat padX=MAX(6,floor(rect.size.height*0.35));

    rect=NSInsetRect(rect,padX,0);
   }
   else
    rect=NSInsetRect(rect,2,0);
   if(([self isBezeled] || [self isBordered]) && rect.size.height>5)
    rect=PDRectFromTop(rect,flipped,3,rect.size.height-5);
   return rect;
}

-(NSRect)_valueRectForBounds:(NSRect)rect {
   return [self _valueRectForBounds:rect flipped:PDLayoutFlipped([self controlView])];
}

-(NSRect)titleRectForBounds:(NSRect)rect {
   return [self _valueRectForBounds:rect];
}

-(NSRect)drawingRectForBounds:(NSRect)rect {
   return [self _valueRectForBounds:rect];
}

// on an emphasized background, such as a selected row, the system's own text colours turn light
-(NSColor *)_shownTextColor {
   NSColor *color=_textColor?:[NSColor textColor];
   NSString *name;

   if([self backgroundStyle]!=NSBackgroundStyleEmphasized || [self drawsBackground])
    return color;
   if(![[color colorSpaceName] isEqualToString:NSNamedColorSpace])
    return color;
   name=[color colorNameComponent];
   if([name isEqualToString:@"secondaryLabelColor"] || [name isEqualToString:@"tertiaryLabelColor"] || [name isEqualToString:@"disabledControlTextColor"])
    return [[NSColor alternateSelectedControlTextColor] colorWithAlphaComponent:0.7];
   if([name isEqualToString:@"textColor"] || [name isEqualToString:@"controlTextColor"] || [name isEqualToString:@"labelColor"] || [name isEqualToString:@"headerTextColor"])
    return [NSColor alternateSelectedControlTextColor];
   return color;
}

-(NSAttributedString *)attributedStringValue {
   if([_objectValue isKindOfClass:[NSAttributedString class]]){
    if(_textColor==nil)
     return _objectValue;
    else {
     NSMutableAttributedString *result=[[_objectValue mutableCopy] autorelease];

     [result addAttribute:NSForegroundColorAttributeName value:[self _shownTextColor] range:NSMakeRange(0,[result length])];

     return result;
    }
   }
   else {
    NSMutableDictionary *attributes=[NSMutableDictionary dictionary];
    NSMutableParagraphStyle *paraStyle=[[[NSParagraphStyle defaultParagraphStyle] mutableCopy] autorelease];
    NSFont              *font=[self font];

    if(font!=nil)
     [attributes setObject:font forKey:NSFontAttributeName];

    if([self isEnabled])
     [attributes setObject:[self _shownTextColor]
                    forKey:NSForegroundColorAttributeName];
    else {
     [attributes setObject:[NSColor disabledControlTextColor]
                     forKey:NSForegroundColorAttributeName];
    }

#if 0
    if([self drawsBackground]/* && ![self isBezeled]*/){
     NSColor *color=(_backgroundColor==nil)?[NSColor controlColor]:_backgroundColor;
     [attributes setObject:color
                    forKey:NSBackgroundColorAttributeName];
    }
#endif

    [paraStyle setLineBreakMode:_lineBreakMode];
    [paraStyle setAlignment:_textAlignment];
    [attributes setObject:paraStyle forKey:NSParagraphStyleAttributeName];

    return [[[NSAttributedString alloc] initWithString:[self stringValue] attributes:attributes] autorelease];
   }
}

-(NSSize)cellSize
{
    NSAttributedString *shown = [self attributedStringValue];
    NSSize size = [shown size];

    // an empty field is as high as a line of its font
    if([shown length] == 0 && [self font] != nil)
    {
        NSAttributedString *line = [[[NSAttributedString alloc] initWithString:@"Mg" attributes:[NSDictionary dictionaryWithObject:[self font] forKey:NSFontAttributeName]] autorelease];

        size.height = [line size].height;
    }
    size.width = ceil(size.width);
    size.height = ceil(size.height);

    if([self isBezeled])
    {
        size.width += 6;
        size.height += 5;
    }
    else if([self isBordered])
    {
        size.width += 4;
        size.height += 4;
    }
    else
    {
        size.width += 4;
    }
    return size;
}

// a text that wraps gets as high as it needs at the width of the bounds
-(NSSize)cellSizeForBounds:(NSRect)bounds {
   NSSize size=[self cellSize];
   NSAttributedString *shown;
   CGFloat borders;

   if(![self wraps] || size.width<=NSWidth(bounds) || NSWidth(bounds)<=8)
    return [super cellSizeForBounds:bounds];
   shown=[self attributedStringValue];
   borders=size.height-ceil([shown size].height);
   size.height=ceil(NSHeight([shown boundingRectWithSize:NSMakeSize(NSWidth(bounds)-(size.width-ceil([shown size].width)),1e6) options:NSStringDrawingUsesLineFragmentOrigin]))+borders;
   size.width=NSWidth(bounds);
   size.height=MIN(size.height,NSHeight(bounds));
   return size;
}

-(void)editWithFrame:(NSRect)frame inView:(NSView *)view editor:(NSText *)editor delegate:(id)delegate event:(NSEvent *)event {
   frame=[self titleRectForBounds:frame];
   [super editWithFrame:frame inView:view editor:editor delegate:delegate event:event];
}

-(void)selectWithFrame:(NSRect)frame inView:(NSView *)view editor:(NSText *)editor delegate:(id)delegate start:(NSInteger)location length:(NSInteger)length {
   frame=[self titleRectForBounds:frame];
   [super selectWithFrame:frame inView:view editor:editor delegate:delegate start:location length:length];
}

-(void)drawInteriorWithFrame:(NSRect)frame inView:(NSView *)control {
   int saved=PDBeginCellDrawing();
   NSRect titleRect=[self titleRectForBounds:frame];

   PDEndCellDrawing(saved);

   NSAttributedString *drawValue=[self attributedStringValue];

   // the field editor draws the text being edited, the cell only keeps the placeholder
   if([control isKindOfClass:[NSControl class]] && [(NSControl *)control currentEditor]!=nil && [drawValue length]>0)
    return;

   if([drawValue length]==0 && [_placeholder length]>0){
    if([_placeholder isKindOfClass:[NSAttributedString class]])
      drawValue=_placeholder;
    else if([_placeholder isKindOfClass:[NSString class]]){
     NSMutableDictionary *attributes=[NSMutableDictionary dictionary];
     NSMutableParagraphStyle *paraStyle=[[[NSParagraphStyle defaultParagraphStyle] mutableCopy] autorelease];

     if([self font]!=nil)
      [attributes setObject:[self font] forKey:NSFontAttributeName];
     [paraStyle setLineBreakMode:_lineBreakMode];
     [paraStyle setAlignment:_textAlignment];
     [attributes setObject:paraStyle forKey:NSParagraphStyleAttributeName];
     // translucent text overwrites the pixels under it here, so draw the solid grey macOS shows on the white field
     [attributes setObject:PDDisplayOption(PDDisplayIncreaseContrast) ? [NSColor placeholderTextColor] : [[NSAppearance currentDrawingAppearance] _isDark] ? [NSColor colorWithCalibratedWhite:0.45 alpha:1] : [NSColor colorWithCalibratedWhite:0.75 alpha:1] forKey:NSForegroundColorAttributeName];
     drawValue=[[[NSAttributedString alloc] initWithString:_placeholder attributes:attributes] autorelease];
    }
   }
   // the field editor adds a two point line fragment padding, the drawn value lines up with it
   if([self isBezeled] || [self isBordered])
    titleRect=NSInsetRect(titleRect,2,0);
   // a single line is drawn from the top of the rect in a line high box, a point lower to match macOS
   if(titleRect.size.height>1){
    NSFont *font=[self font]?:[NSFont systemFontOfSize:13];
    CGFloat line=ceil([font ascender]-[font descender]);
    BOOL flipped=PDContextIsFlipped();

    if(![self wraps] && line<titleRect.size.height)
     titleRect=PDRectFromTop(titleRect,flipped,1,line);
    else if(line>titleRect.size.height-1)
     titleRect=PDRectFromTop(titleRect,flipped,0,titleRect.size.height); // a field sized to its text is only a line high, a box a point shorter would clip the line away
    else if([self wraps] && [self cellSizeForBounds:NSMakeRect(0,0,frame.size.width,1e6)].height>frame.size.height-1)
     titleRect=PDRectFromTop(titleRect,flipped,0,titleRect.size.height); // the same for text that fills its lines
    else
     titleRect=PDRectFromTop(titleRect,flipped,1,titleRect.size.height-1);
   }
    [drawValue _clipAndDrawInRect:titleRect truncatingTail: _lineBreakMode > NSLineBreakByClipping];
}

// the field the window's field editor is working on draws the focus ring
static BOOL isFocused(NSView *control) {
   NSWindow *window=[control window];
   id responder=[window firstResponder];

   return [window isKeyWindow] && [responder isKindOfClass:[NSText class]] && [(NSText *)responder delegate]==(id)control;
}

-(void)drawWithFrame:(NSRect)frame inView:(NSView *)control {
   PD_TRACE(@"%@ bezelStyle=%d bezeled=%d bordered=%d drawsBackground=%d editable=%d value=\"%@\" frame=%@ flipped=%d %@ controlView=%@",[self class],(int)[self bezelStyle],[self isBezeled],[self isBordered],[self drawsBackground],[self isEditable],
            [self stringValue],NSStringFromRect(frame),PDContextIsFlipped(),PDTraceAppearance(control),control ? NSStringFromClass([control class]) : @"nil");
   NSRect backRect=[self drawingRectForBounds:frame];
   NSColor *background=[self drawsBackground]?(_backgroundColor?:[NSColor textBackgroundColor]):nil;

   _controlView=control;

   if([self isBezeled] || [self isBordered]){
    PDDrawContext c=PDCurrentDrawContext(control);
    CGFloat radius=([self isBezeled] && [self bezelStyle]==NSTextFieldRoundedBezel) ? floor(frame.size.height/2) : 0;

    PDDrawTextFieldBezel(c,frame,background,radius);
    if(isFocused(control))
     PDDrawFocusRing(c,frame,radius);
   }
   else if(background!=nil){
    [background setFill];
    NSRectFill(backRect);
   }

   [self drawInteriorWithFrame:frame inView:control];
}

@end

@implementation NSTextFieldCell (Bindings)

- (CGFloat) _fontSize {
    return [_font pointSize];
}
- (void) _setFontSize:(CGFloat)fontSize {
    NSString *fontName = [_font fontName];
    [self setFont:[NSFont fontWithName:fontName
                                  size:fontSize]];
}
- (NSString*) _fontFamilyName {
    return [_font familyName];
}
- (void) _setFontFamilyName:(NSString*)familyName {
    if (!familyName) {
        return;
    }

    NSLog(@"_setFontFamilyName: %@", familyName);

    CGFloat currentSize = [_font pointSize];
    [self setFont:[NSFont fontWithName:familyName
                                   size:currentSize]];
}

-(id)_replacementKeyPathForBinding:(id)binding {
    if([binding isEqual:@"value"])
        return @"stringValue";
    return [super _replacementKeyPathForBinding:binding];
}

@end
