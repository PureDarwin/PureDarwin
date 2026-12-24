/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSFontManager.h>
#import <AppKit/NSFontPanel.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSFontFamily.h>
#import <AppKit/NSFontTypeface.h>
#import <AppKit/NSFontDescriptor.h>
#import <AppKit/NSNibLoading.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSMenuItem.h>
#import <AppKit/NSMenu.h>
#import <AppKit/NSRaise.h>
#import <ApplicationServices/ApplicationServices.h>

@implementation NSFontManager

static Class _fontManagerFactory;
static Class _fontPanelFactory;

+(NSFontManager *)sharedFontManager {
   NSString *name=@"NSFontManager";
   
   if(_fontManagerFactory!=Nil)
    name=NSStringFromClass(_fontManagerFactory);
   
   return NSThreadSharedInstance(name);
}

+(void)setFontManagerFactory:(Class)value {
   _fontManagerFactory=value;
}

+(void)setFontPanelFactory:(Class)value {
   _fontPanelFactory=value;
}

-init {
   _panel=nil;
   _action=@selector(changeFont:);
   _selectedFont=[[NSFont userFontOfSize:0] retain];
   _isMultiple=NO;
   return self;
}

-delegate {
   return _delegate;
}

-(SEL)action {
   return _action;
}

// the menu a nib's Font item holds, kept and handed back, its items are not populated here
-(NSMenu *)fontMenu:(BOOL)create {
   return _fontMenu;
}

-(void)setFontMenu:(NSMenu *)menu {
   menu=[menu retain];
   [_fontMenu release];
   _fontMenu=menu;
}

-(void)setDelegate:delegate {
   _delegate=delegate;
}

-(void)setAction:(SEL)value {
   _action=value;
}

- (NSFontAction)currentFontAction
{
    return _currentFontAction;
}

-(NSArray *)collectionNames {
   NSUnimplementedMethod();
   return nil;
}

-(BOOL)addCollection:(NSString *)name options:(NSInteger)options {
   NSUnimplementedMethod();
   return 0;
}

-(void)addFontDescriptors:(NSArray *)descriptors toCollection:(NSString *)name {
   NSUnimplementedMethod();
}

-(BOOL)removeCollection:(NSString *)name {
   NSUnimplementedMethod();
   return 0;
}

-(NSArray *)fontDescriptorsInCollection:(NSString *)name {
   NSUnimplementedMethod();
   return nil;
}

-(NSArray *)availableFonts {
   NSMutableArray *result=[NSMutableArray array];
   NSArray        *families=[NSFontFamily allFontFamilyNames];
   NSInteger             i,count=[families count];

   for(i=0;i<count;i++){
    NSString     *familyName=[families objectAtIndex:i];
    NSFontFamily *family=[NSFontFamily fontFamilyWithName:familyName];
    NSArray      *typefaces=[family typefaces];
    NSInteger           t,tcount=[typefaces count];

    for(t=0;t<tcount;t++){
     NSFontTypeface *typeface=[typefaces objectAtIndex:t];
     NSString       *name=[typeface name];

     [result addObject:name];
    }
   }

   return result;
}

-(NSArray *)availableFontFamilies {
   NSArray *families=[NSFontFamily allFontFamilyNames];

   if(![_delegate respondsToSelector:@selector(fontManager:willIncludeFont:)])
    return families;
   else {
    NSMutableArray *result=[NSMutableArray array];
    NSInteger             i,count=[families count];

    for(i=0;i<count;i++){
     NSString     *familyName=[families objectAtIndex:i];
     NSFontFamily *family=[NSFontFamily fontFamilyWithName:familyName];
     NSArray      *typefaces=[family typefaces];
     NSInteger           t,tcount=[typefaces count];

     for(t=0;t<tcount;t++){
      NSFontTypeface *typeface=[typefaces objectAtIndex:t];
      NSString       *name=[typeface name];

      if([_delegate fontManager:self willIncludeFont:name]){
       [result addObject:familyName];
       break;
      }
     }
    }

    return result;
   }
}

// the installed family a macOS family name such as Times stands for, nil when CoreText has none
static NSString *aliasFamily(NSString *familyName) {
   NSDictionary *attributes=[NSDictionary dictionaryWithObject:familyName forKey:(NSString *)kCTFontFamilyNameAttribute];
   CTFontDescriptorRef descriptor=CTFontDescriptorCreateWithAttributes((CFDictionaryRef)attributes);
   CFArrayRef matches=CTFontDescriptorCreateMatchingFontDescriptors(descriptor,NULL);
   NSString *result=nil;

   if(matches!=NULL && CFArrayGetCount(matches)>0)
    result=[(NSString *)CTFontDescriptorCopyAttribute(CFArrayGetValueAtIndex(matches,0),kCTFontFamilyNameAttribute) autorelease];
   if(matches!=NULL)
    CFRelease(matches);
   CFRelease(descriptor);
   if([result caseInsensitiveCompare:familyName]==NSOrderedSame)
    return nil;
   return result;
}

-(NSArray *)availableMembersOfFontFamily:(NSString *)familyName {
   NSMutableArray *result=[NSMutableArray array];
   NSFontFamily   *family=[NSFontFamily fontFamilyWithName:familyName];
   NSArray        *typefaces=[family typefaces];
   NSInteger             i,count=[typefaces count];

   if(count==0 && familyName!=nil){
    NSString *alias=aliasFamily(familyName);

    if(alias!=nil){
     typefaces=[[NSFontFamily fontFamilyWithName:alias] typefaces];
     count=[typefaces count];
    }
   }

   for(i=0;i<count;i++){
    NSFontTypeface *typeface=[typefaces objectAtIndex:i];
    NSString       *name=[typeface name];
    NSString       *traitName=[typeface traitName];

	   // Callers expect an array of four objects
    [result addObject:[NSArray arrayWithObjects:name,traitName, [NSNumber numberWithInteger:[self weightOfFont:[NSFont fontWithName:name size:12]]], [NSNumber numberWithUnsignedInteger:[typeface traits]], nil]];
   }

   return result;
}

-(NSArray *)availableFontNamesMatchingFontDescriptor:(NSFontDescriptor *)descriptor {
   NSUnimplementedMethod();
   return nil;
}

-(NSArray *)availableFontNamesWithTraits:(NSFontTraitMask)traits {
   NSMutableArray *result=[NSMutableArray array];

   for(NSString *name in [self availableFonts]){
    NSFont *font=[NSFont fontWithName:name size:12];

    if(font!=nil && ([self traitsOfFont:font]&traits)==traits)
     [result addObject:name];
   }
   return result;
}

-(BOOL)fontNamed:(NSString *)name hasTraits:(NSFontTraitMask)traits {
	NSFont* font = [NSFont fontWithName: name size: 12];
	NSFontTraitMask fontTraits=[self traitsOfFont:font];
	return (traits & fontTraits) == traits;
}

// NSFontManager's weights, 5 for regular and 9 for bold, against CoreText's
static const struct { NSInteger scale; CGFloat weight; } fontWeights[]={
 {2,-0.8},{3,-0.6},{4,-0.4},{5,0},{6,0.23},{8,0.3},{9,0.4},{10,0.56},{11,0.62},
};
#define FONT_WEIGHTS (sizeof(fontWeights)/sizeof(fontWeights[0]))

static CGFloat weightFromScale(NSInteger scale) {
   for(size_t i=0;i<FONT_WEIGHTS;i++)
    if(scale<=fontWeights[i].scale)
     return fontWeights[i].weight;
   return fontWeights[FONT_WEIGHTS-1].weight;
}

-(NSFont *)fontWithFamily:(NSString *)familyName traits:(NSFontTraitMask)traits weight:(NSInteger)weight size:(CGFloat)size {
	NSArray      *typefaces=[[NSFontFamily fontFamilyWithName:familyName] typefaces];
	NSString     *fontName=nil;
	// the weight does not count when the bold trait is asked for
	BOOL          bold=(traits&NSBoldFontMask)!=0;
	CGFloat       wanted=bold ? NSFontWeightBold : weightFromScale(weight),nearest=0;

	for(NSFontTypeface *typeface in typefaces){
		CGFloat distance=fabs([typeface weight]-wanted);

		if((traits&NSItalicFontMask)!=([typeface traits]&NSItalicFontMask) || (bold && !([typeface traits]&NSBoldFontMask)))
			continue;
		if(fontName==nil || distance<nearest){
			fontName=[typeface name];
			nearest=distance;
		}
	}
	
	if (fontName == nil) {
		// match something!
		if ([typefaces count] > 0) {
			NSFontTypeface *typeface=[typefaces objectAtIndex:0];
			fontName = [typeface name];
		}
	}
	
	NSFont *font = nil;
	if (fontName != nil) {
		font = [NSFont fontWithName:fontName size:size];
	} else {
		NSLog(@"unable to match any font in faces '%@' of family '%@' with traits mask: %lu", typefaces, familyName, traits);
	}
	
	return font;
}

-(NSInteger)weightOfFont:(NSFont *)font {
	CGFloat weight=[[NSFontFamily fontTypefaceWithName:[font fontName]] weight];
	size_t  nearest=0;

	for(size_t i=1;i<FONT_WEIGHTS;i++)
		if(fabs(fontWeights[i].weight-weight)<fabs(fontWeights[nearest].weight-weight))
			nearest=i;
	return fontWeights[nearest].scale;
}

-(NSFontTraitMask)traitsOfFont:(NSFont *)font {
   NSFontTypeface *typeface=[NSFontFamily fontTypefaceWithName:[font fontName]];

   return [typeface traits];
}

-(NSString *)localizedNameForFamily:(NSString *)family face:(NSString *)face {
	if (face == nil) {
		return family;
	}
	return [NSString stringWithFormat: @"%@ %@", family, face];
}

-(void)setFontPanel:(NSFontPanel *)panel {
   panel=[panel retain];
   [_panel release];
   _panel=panel;
}

-(NSFontPanel *)fontPanel:(BOOL)create {
   if(_panel==nil && create){
    [NSBundle loadNibNamed:@"NSFontPanel" owner:self];
   }

	if(![_panel setFrameUsingName:@"NSFontPanel"]) {
		[_panel center];
	}
    [_panel setFrameAutosaveName:@"NSFontPanel"];
	
	
   [_panel setPanelFont:_selectedFont isMultiple:_isMultiple];
   return _panel;
}

-(BOOL)sendAction {
   return [NSApp sendAction:_action to:nil from:[NSFontManager sharedFontManager]];
}

-(BOOL)isEnabled {
   NSUnimplementedMethod();
   return 0;
}

-(BOOL)isMultiple {
   return _isMultiple;
}

-(NSFont *)selectedFont {
   return _selectedFont;
}

-(void)_configureMenu:(NSMenu *)menu forFont:(NSFont *)font {
   NSArray *items=[menu itemArray];
   NSInteger      i,count=[items count];

   for(i=0;i<count;i++){
    NSMenuItem *item=[items objectAtIndex:i];

    if([item hasSubmenu])
     [self _configureMenu:[item submenu] forFont:font];
    else if(sel_isEqual([item action],@selector(addFontTrait:)) && [item target]==self){
     NSUInteger        tag=[item tag];
     NSFontTraitMask traits=[self traitsOfFont:font];

     if(tag&(NSItalicFontMask|NSUnitalicFontMask)){
      if(traits&NSItalicFontMask){
       [item setTag:NSUnitalicFontMask];
       [item setTitle: NSLocalizedStringFromTableInBundle(@"Unitalic", nil, [NSBundle bundleForClass: [NSFontManager class]], @"Remove the italic font trait")];
      }
      else {
       [item setTag:NSItalicFontMask];
       [item setTitle: NSLocalizedStringFromTableInBundle(@"Italic", nil, [NSBundle bundleForClass: [NSFontManager class]], @"Add the italic font trait")];
      }
     }
     if(tag&(NSBoldFontMask|NSUnboldFontMask)){
      if(traits& NSBoldFontMask){
       [item setTag:NSUnboldFontMask];
       [item setTitle: NSLocalizedStringFromTableInBundle(@"Unbold", nil, [NSBundle bundleForClass: [NSFontManager class]], @"Remove the bold font trait")];
      }
      else {
       [item setTag:NSBoldFontMask];
		[item setTitle: NSLocalizedStringFromTableInBundle(@"Bold", nil, [NSBundle bundleForClass: [NSFontManager class]], @"Add the bold font trait")];
      }
     }
    }
   }
}

-(void)setSelectedFont:(NSFont *)font isMultiple:(BOOL)flag {
   [_selectedFont autorelease];
   _selectedFont=[font retain];
   _isMultiple=flag;

   [[self fontPanel:NO] setPanelFont:font isMultiple:flag];
   [self _configureMenu:[NSApp mainMenu] forFont:font];
}

- (void)_udpdateSelectedFont
{
    if (_selectedFont) {
        NSFont *font = [self convertFont:_selectedFont];
        if (font && font != _selectedFont) {
            [self setSelectedFont:font isMultiple:_isMultiple];
        }
    }
}

-(NSFont *)convertFont:(NSFont *)font {
    
    if (font == nil) {
        return nil;
    }
    switch(_currentFontAction){
            
        case NSNoFontChangeAction:
            break;
            
        case NSViaPanelFontAction:
            font=[_panel panelConvertFont:font];
            break;
            
        case NSAddTraitFontAction:
            font=[self convertFont:font toHaveTrait:_currentTrait];
            break;
            
        case NSSizeUpFontAction:
            font=[self convertFont:font toSize:[font pointSize]+1];
            break;
            
        case NSSizeDownFontAction:{
            CGFloat ps=[font pointSize];
            if(ps>1) {
                ps-=1;
            }
            font=[self convertFont:font toSize:ps];
        }
            break;
            
        case NSHeavierFontAction:
            font=[self convertWeight:YES ofFont:font];
            break;
            
        case NSLighterFontAction:
            font=[self convertWeight:NO ofFont:font];
            break;
            
        case NSRemoveTraitFontAction:
            font=[self convertFont:font toNotHaveTrait:_currentTrait];
            break;
    }
    
    return font;
}


-(NSFont *)convertFont:(NSFont *)font toSize:(CGFloat)size {
   if(size==[font pointSize])
    return font;

   return [NSFont fontWithName:[font fontName] size:size];
}

- (BOOL)_canConvertFont:(NSFont*)font toHaveTrait: (NSFontTraitMask)addTraits
{
	NSFontFamily   *family = [NSFontFamily fontFamilyWithTypefaceName: [font fontName]];
	NSFontTypeface *typeface = [family typefaceWithName: [font fontName]];
	NSFontTraitMask traits = [typeface traits];
	
	if(addTraits & NSItalicFontMask) {
		traits |= NSItalicFontMask;
	}
	
	if(addTraits & NSBoldFontMask) {
		traits |= NSBoldFontMask;
	}
	
	if(addTraits & NSUnboldFontMask) {
		traits &= ~NSBoldFontMask;
	}
	
	if(addTraits & NSUnitalicFontMask) {
		traits &= ~NSItalicFontMask;
	}
	
	NSFontTypeface* newface = [family typefaceWithTraits:traits];
	return newface != nil;
}

// the face of the font's family with these traits. It keeps the font's weight unless boldness is what changes
-(NSFont *)_font:(NSFont *)font withTraits:(NSFontTraitMask)traits {
   NSFontFamily   *family=[NSFontFamily fontFamilyWithTypefaceName:[font fontName]];
   NSFontTypeface *typeface=[family typefaceWithName:[font fontName]],*newface;
   NSFontTraitMask changed=[typeface traits]^traits;

   if(changed==0)
    return font;
   newface=(changed&NSBoldFontMask) ? [family typefaceWithTraits:traits] : [family typefaceWithTraits:traits weight:[typeface weight]];
   /* A family with no such face is ordinary, and drawing code calls this per
      glyph run: return the original font as Cocoa does, without logging. */
   return newface!=nil ? [NSFont fontWithName:[newface name] size:[font pointSize]] : font;
}

-(NSFont *)convertFont:(NSFont *)font toHaveTrait:(NSFontTraitMask)addTraits {
   NSFontTraitMask traits=[self traitsOfFont:font];

   if(addTraits&NSItalicFontMask)
    traits|=NSItalicFontMask;
   if(addTraits&NSBoldFontMask)
    traits|=NSBoldFontMask;
   if(addTraits&NSUnboldFontMask)
    traits&=~NSBoldFontMask;
   if(addTraits&NSUnitalicFontMask)
    traits&=~NSItalicFontMask;
   return [self _font:font withTraits:traits];
}

-(NSFont *)convertFont:(NSFont *)font toNotHaveTrait:(NSFontTraitMask)trait {
   return [self _font:font withTraits:[self traitsOfFont:font]&~trait];
}

-(NSFont *)convertFont:(NSFont *)font toFace:(NSString *)typeface {
    if (font == nil) {
        return nil;
    }

	NSFont *convertedFont = [NSFont fontWithName: typeface size: [font pointSize]];
    if (convertedFont) {
        return convertedFont;
    }
    
    // Return the original font if the conversion fails - same as Apple
    return font;
}

-(NSFont *)convertFont:(NSFont *)font toFamily:(NSString *)family {
    if (font == nil) {
        return nil;
    }

	// Get the current traits so we try and match them...
	NSFontFamily   *fontFamily=[NSFontFamily fontFamilyWithName: [font familyName]];
	NSFontTypeface *typeface=[fontFamily typefaceWithName:[font fontName]];
	NSFontTraitMask traits=[typeface traits];
	return [self fontWithFamily: family traits: traits weight: [self weightOfFont:font] size: [font pointSize]];
}

-(NSFont *)convertWeight:(BOOL)heavierNotLighter ofFont:(NSFont *)font {
    if (font == nil) {
        return nil;
    }

	NSLog(@"convertWeight: %d ofFont: %@ ignored", heavierNotLighter, font);
	return font;
}

-(NSDictionary *)convertAttributes:(NSDictionary *)attributes {
   NSUnimplementedMethod();
   return nil;
}

-(void)addFontTrait:sender {
    _currentTrait = [sender tag];
    _currentFontAction = NSAddTraitFontAction;

    [self sendAction];
    
    [self _udpdateSelectedFont];
}

-(void)modifyFont:sender {
    _currentFontAction=[sender tag];
   
    [self sendAction];
    
    [self _udpdateSelectedFont];
}

-(void)modifyFontViaPanel:sender {
    _currentFontAction = NSViaPanelFontAction;
    
    [self sendAction];
    
    [self _udpdateSelectedFont];
}

-(void)removeFontTrait:sender {
    _currentTrait = [sender tag];
    _currentFontAction = NSRemoveTraitFontAction;
    
    [self sendAction];
    
    [self _udpdateSelectedFont];
}

-(void)orderFrontFontPanel:sender {
   [[NSFontPanel sharedFontPanel] orderFront:sender];
}

-(void)orderFrontStylesPanel:sender {
   NSUnimplementedMethod();
}

#pragma mark -
#pragma mark Font Menu Support

- (BOOL)validateMenuItem:(NSMenuItem*)item
{
	BOOL valid = YES;
	SEL action = [item action];
	if (action == @selector(addFontTrait:)) {
		NSInteger tag = [item tag];
		valid = [self _canConvertFont: [self selectedFont] toHaveTrait: tag];
	}
	return valid;
}

@end
