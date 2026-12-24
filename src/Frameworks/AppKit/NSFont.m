/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>
   Copyright (c) 2022-2024 Zoe Knox <zoe@ravynsoft.com>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#include <math.h>
#import <sys/param.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSFontManager.h>
#import <AppKit/NSAttributedString.h>
#import <AppKit/NSStringDrawing.h>
#import <AppKit/NSFontDescriptor.h>
#import <AppKit/NSFontFamily.h>
#import <AppKit/NSFontTypeface.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSGraphicsContextFunctions.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Foundation/NSKeyedArchiver.h>
#import <AppKit/NSRaise.h>

#import <Onyx2D/O2Font.h>
#import <AppKit/NSInterfaceTheme.h>

// CoreText private, the gap a text view puts above each line
CGFloat CTFontGetLineGapInternal(CTFontRef font);

FOUNDATION_EXPORT char *NSUnicodeToSymbol(const unichar *characters,unsigned length,
  BOOL lossy,unsigned *resultLength,NSZone *zone);

static const CGFloat identityMatrix[6] = { 1, 0, 0, 1, 0, 0 };
const CGFloat *NSFontIdentityMatrix = identityMatrix;

@implementation NSNibFontNameTranslator
// It seems the default mapping should really go to some platform specific place
-(NSString *)translateToNibFontName:(NSString *)name {
        NSString *displayName = [O2Font displayNameForPostscriptName:name];
        if([displayName isEqual:@"Inter-Regular"])
                return[O2Font postscriptNameForDisplayName:@"Helvetica"];
        if([displayName isEqual:@"Inter-Bold"])
                return @"Helvetica-Bold";
        if([displayName isEqual:@"Inter-Italic"])
                return @"Helvetica-Oblique";
        if([displayName isEqual:@"Inter-Bold Italic"])
                return @"Helvetica-BoldOblique";

        if([displayName isEqual:@"TeX Gyre Termes-Regular"])
                return @"Times-Roman";
        if([displayName isEqual:@"Source Code Pro-Regular"])
                return @"Courier";

        return name;
}

-(NSString *)translateFromNibFontName:(NSString *)name {
        NSString *displayName = [O2Font displayNameForPostscriptName:name];

        if ([name isEqual:@"Helvetica"] || [name isEqual:@".AppleSystemUIFont"])
                return [O2Font postscriptNameForDisplayName:@"Inter-Regular"];
        if([name isEqual:@"Helvetica-Bold"] || [name isEqual:@".AppleSystemUIFontBold"])
                return [O2Font postscriptNameForDisplayName:@"Inter-Bold"];
        if([name isEqual:@"Helvetica-Oblique"])
                return [O2Font postscriptNameForDisplayName:@"Inter-Italic"];
        if([name isEqual:@"Helvetica-BoldOblique"])
                return [O2Font postscriptNameForDisplayName:@"Inter-Bold Italic"];

        if([name isEqual:@"Times-Roman"])
                return [O2Font postscriptNameForDisplayName:@"TeX Gyre Termes-Regular"];
        if([name isEqual:@"Ohlfs"])
                return [O2Font postscriptNameForDisplayName:@"Liberation Mono-Regular"];
        if([name isEqual:@"Courier"])
                return [O2Font postscriptNameForDisplayName:@"Source Code Pro-Regular"];

        if([name isEqual:@"LucidaGrande"])
                return [O2Font postscriptNameForDisplayName:@"TeX Gyre Bonum-Regular"];
        if([name isEqual:@"LucidaGrande-Bold"])
                return [O2Font postscriptNameForDisplayName:@"TeX Gyre Bonum-Bold"];

    // Special fonts used by Xcode 5 when compiling some xibs
        if([name isEqual:@".LucidaGrandeUI"])
                return [O2Font postscriptNameForDisplayName:@"TeX Gyre Bonum-Regular"];
        if([name isEqual:@".LucidaGrandeUI-Bold"])
                return [O2Font postscriptNameForDisplayName:@"TeX Gyre Bonum-Bold"];

        if([name isEqual:@"HelveticaNeue-CondensedBold"])
                return [O2Font postscriptNameForDisplayName:@"Inter-Bold"];
        if([name isEqual:@"HelveticaNeue-Bold"])
                return [O2Font postscriptNameForDisplayName:@"Inter-Bold"];
        if([name isEqual:@"HelveticaNeue-Regular"])
                return [O2Font postscriptNameForDisplayName:@"Inter-Regular"];

        return name;
}

@end

// the struct-returning messages CoreText sends the font object behind a CTFontRef
@protocol PDCoreTextFont
-(CGAffineTransform)_ctMatrix;
-(CGRect)boundingRect;
@end

@implementation NSFont

static NSNibFontNameTranslator* _nibFontTranslator = nil;

static unsigned _fontCacheCapacity=0;
static unsigned _fontCacheSize=0;
static NSFont **_fontCache=NULL;

static NSLock *_cacheLock=nil;

+(void)initialize {
   if(self==[NSFont class]){
    _fontCacheCapacity=4;
    _fontCacheSize=0;
    _fontCache=NSZoneMalloc([self zone],sizeof(NSFont *)*_fontCacheCapacity);
           _nibFontTranslator = [[NSNibFontNameTranslator alloc] init];
       _cacheLock = [[NSLock alloc] init];
   }
}

+(unsigned long)_cacheIndexOfFontWithName:(NSString *)name size:(CGFloat)size {
   unsigned long i;

   for(i=0;i<_fontCacheSize;i++){
    NSFont *check=_fontCache[i];

    if(check!=nil && [[check fontName] isEqualToString:name] && [check pointSize]==size)
     return i;
   }

   return NSNotFound;
}

+(NSFont *)cachedFontWithName:(NSString *)name size:(CGFloat)size {

    NSFont *font = nil;
    [_cacheLock lock];
    unsigned long i=[self _cacheIndexOfFontWithName:name size:size];

    font = (i==NSNotFound)?(NSFont *)nil:_fontCache[i];
    [_cacheLock unlock];
    return font;
}

+(void)addFontToCache:(NSFont *)font {

        if (font == nil) {
                return;
        }
   unsigned long i;

    [_cacheLock lock];
   for(i=0;i<_fontCacheSize;i++){
    if(_fontCache[i]==nil){
     _fontCache[i]=font;
        [_cacheLock unlock];
     return;
    }
   }

   if(_fontCacheSize>=_fontCacheCapacity){
    _fontCacheCapacity*=2;
    _fontCache=NSZoneRealloc([self zone],_fontCache,sizeof(NSFont *)*_fontCacheCapacity);
   }
   _fontCache[_fontCacheSize++]=font;
    [_cacheLock unlock];
}

// by identity: another font of the same name and size, or one that failed to load, must keep its slot
+(void)removeFontFromCache:(NSFont *)font {
   unsigned long i;

    [_cacheLock lock];
   for(i=0;i<_fontCacheSize;i++){
    if(_fontCache[i]==font)
     _fontCache[i]=nil;
   }
    [_cacheLock unlock];
}

// the sizes macOS uses
+(CGFloat)systemFontSize {
   return 13.0;
}

+(CGFloat)smallSystemFontSize {
   return 11.0;
}

+(CGFloat)labelFontSize {
   return 10.0;
}

+(CGFloat)systemFontSizeForControlSize:(NSControlSize)size {
   switch(size){
    default:
    case NSRegularControlSize:
     return 13.0;

    case NSSmallControlSize:
     return 11.0;

    case NSMiniControlSize:
     return 9.0;
   }
}

+(NSFont *)_uiFontOfType:(CTFontUIFontType)type size:(CGFloat)size fallbackName:(NSString *)fallbackName
{
    NSFont *result = nil;
    CGFloat fontScale = PDThemeMetric(@"fontScale");

    // a theme may scale every interface font
    if (fontScale > 0)
        size *= fontScale;
    // a theme may name its own faces for menus and for everything else
    NSString *themed = (type == kCTFontMenuItemFontType || type == kCTFontMenuTitleFontType) ? PDThemeFontName(@"menu") : nil;

    if (themed == nil)
        themed = PDThemeFontName(@"system");
    if (themed != nil && (result = [NSFont fontWithName:themed size:size]) != nil)
        return result;
    CTFontRef ctFont=CTFontCreateUIFontForLanguage(type,size,nil);
    if (ctFont) {
        NSString *name=(NSString *)CTFontCopyFullName(ctFont);
        size=CTFontGetSize(ctFont);
        /* +fontWithName: raises on a nil name, which would abort the fallback
         * chain below before it ever ran. */
        if(name != nil)
            result=[NSFont fontWithName:name size:size];

        [ctFont release];
        [name release];
    }
    if(result == nil) {
        NSString *postscript=[O2Font postscriptNameForDisplayName:fallbackName];

        if(postscript != nil)
            result = [NSFont fontWithName:postscript size:size];
    }
    if(result == nil) {
        BOOL bold = type == kCTFontEmphasizedSystemFontType ||
            type == kCTFontSmallEmphasizedSystemFontType ||
            type == kCTFontMiniEmphasizedSystemFontType ||
            type == kCTFontMenuTitleFontType ||
            type == kCTFontWindowTitleFontType ||
            type == kCTFontUtilityWindowTitleFontType ||
            type == kCTFontAlertHeaderFontType ||
            type == kCTFontEmphasizedSystemDetailFontType;
        result = [NSFont fontWithName:(bold ? @"DejaVu Sans-Bold" : @"DejaVu Sans")
                                 size:size];
    }
    if(result == nil) {
        /* Callers put this straight into attribute dictionaries, so returning
         * nil turns a missing font into an exception somewhere unrelated. Take
         * whatever is installed rather than nothing. */
        NSArray *available = [[NSFontManager sharedFontManager] availableFonts];

        if([available count] > 0)
            result = [NSFont fontWithName:[available objectAtIndex:0] size:size];
    }
    O2FontLog(@"asked for type: %d got font: %@", type, result);
    return result;
}

+(NSFont *)boldSystemFontOfSize:(CGFloat)size {
    NSString *themed = PDThemeFontName(@"systemBold");
    NSFont *font = (themed != nil) ? [NSFont fontWithName:themed size:((size==0)?13.0:size)*(PDThemeMetric(@"fontScale") ?: 1)] : nil;

    if (font != nil)
        return font;
    font = [self systemFontOfSize:size];
    // semibold on purpose, 8 on NSFontManager's scale: the look of PureDarwin's own apps
    return [[NSFontManager sharedFontManager] fontWithFamily:[font familyName] traits:0 weight:8 size:[font pointSize]];
}

+(NSFont *)controlContentFontOfSize:(CGFloat)size {
    return [self _uiFontOfType:kCTFontControlContentFontType size:(size==0)?12.0:size fallbackName:@"Inter-Regular"];
}

+(NSFont *)labelFontOfSize:(CGFloat)size {
    return [self _uiFontOfType:kCTFontLabelFontType size:(size==0)?10.0:size fallbackName:@"Inter-Regular"];
}

/* size==0 means "the default size" - every other +...FontOfSize: substitutes
 * one, and without it the fallback path builds a 0-point font, which measures
 * as zero-width and draws nothing. */
+(NSFont *)menuFontOfSize:(CGFloat)size {
    return [self _uiFontOfType:kCTFontMenuItemFontType size:(size==0)?14.0:size fallbackName:@"Inter-Regular"];
}

+(NSFont *)menuBarFontOfSize:(CGFloat)size {
    return [self _uiFontOfType:kCTFontMenuTitleFontType size:(size==0)?14.0:size fallbackName:@"Inter-Regular"];
}

+(NSFont *)messageFontOfSize:(CGFloat)size {
    return [self _uiFontOfType:kCTFontSystemFontType size:(size==0)?13.0:size fallbackName:@"Inter-Regular"];
}

+(NSFont *)paletteFontOfSize:(CGFloat)size {
    return [self _uiFontOfType:kCTFontPaletteFontType size:(size==0)?10.0:size fallbackName:@"Inter-Regular"];
}

+(NSFont *)systemFontOfSize:(CGFloat)size {
   return [self messageFontOfSize:size];
}

// the weights macOS names, medium 0.23, semibold 0.3 and bold 0.4, picked from the installed Inter faces
+(NSFont *)monospacedDigitSystemFontOfSize:(CGFloat)size weight:(CGFloat)weight {
   return [self systemFontOfSize:size weight:weight];
}

+(NSFont *)systemFontOfSize:(CGFloat)size weight:(CGFloat)weight {
   NSString *face=nil;
   NSFont *font;

   if(weight>=0.35)
    return [self boldSystemFontOfSize:size];
   if(weight>=0.265)
    face=@"Inter-SemiBold";
   else if(weight>=0.115)
    face=@"Inter-Medium";
   if(face==nil)
    return [self systemFontOfSize:size];
   font=[self fontWithName:face size:(size==0)?[self systemFontSize]:size];
   return font?:[self boldSystemFontOfSize:size];
}

+(NSFont *)monospacedSystemFontOfSize:(CGFloat)size weight:(CGFloat)weight {
   return [self userFixedPitchFontOfSize:size];
}

+(NSFont *)titleBarFontOfSize:(CGFloat)size {
    NSString *themed = PDThemeFontName(@"title");
    NSFont *font = themed != nil ? [self fontWithName:themed size:(size==0)?13.0:size] : nil;

    // a theme's title face first
    if(font!=nil)
        return font;
    font = [self fontWithName:@"Inter-Bold" size:(size==0)?13.0:size];

    // macOS draws titles bold, the window title type alone resolves to the regular face
    if(font!=nil)
        return font;
    font = [self _uiFontOfType:kCTFontWindowTitleFontType size:(size==0)?13.0:size fallbackName:@"Inter-Bold"];
    return [[NSFontManager sharedFontManager] convertFont:font toHaveTrait:NSBoldFontMask];
}

+(NSFont *)toolTipsFontOfSize:(CGFloat)size {
    return [self _uiFontOfType:kCTFontToolTipFontType size:(size==0)?9.:size fallbackName:@"Inter-Regular"];
}

/* Through the UI-font path so the fallback chain applies: a bare
 * +fontWithName: returns nil when that one family is not installed, and
 * callers store the result straight into attribute dictionaries. */
+(NSFont *)userFontOfSize:(CGFloat)size {
   // the user font is the Helvetica stand-in, the UI font only stands in when it is not installed
   NSFont *standIn=[self fontWithName:@"Helvetica" size:(size==0)?12.0:size];

   if(standIn!=nil)
    return standIn;
   return [self _uiFontOfType:kCTFontApplicationFontType size:(size==0)?12.0:size
                 fallbackName:@"Inter-Regular"];
}

// the application font is proportional, so asking for it here gave text views a non-monospace face
+(NSFont *)userFixedPitchFontOfSize:(CGFloat)size {
   return [self _uiFontOfType:kCTFontUserFixedPitchFontType
                         size:(size==0)?12.0:size
                 fallbackName:@"DejaVu Sans Mono"];
}

+(void)setUserFont:(NSFont *)value {
   NSUnimplementedMethod();
}

+(void)setUserFixedPitchFont:(NSFont *)value {
   NSUnimplementedMethod();
}

+(NSArray *)preferredFontNames
{
    return [O2Font preferredFontNames];
}

+(void)setPreferredFontNames:(NSArray *)fontNames
{
    [O2Font setPreferredFontNames:fontNames];
}


+(BOOL)supportsSecureCoding {
   return YES;
}

-(void)encodeWithCoder:(NSCoder *)coder {
   if([coder allowsKeyedCoding]){
     [coder encodeObject:[[NSFont nibFontTranslator] translateToNibFontName:_name] forKey:@"NSName"];
     [coder encodeFloat:_pointSize forKey:@"NSSize"];
   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"%@ can not encodeWithCoder:%@",[self class],[coder class]];
   }
}

-initWithCoder:(NSCoder *)coder {
   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;
       NSString *fontName = [keyed decodeObjectForKey:@"NSName"];
    NSString          *name=[[NSFont nibFontTranslator] translateFromNibFontName: fontName];
    CGFloat              size=[keyed decodeFloatForKey:@"NSSize"];
    // int                flags=[keyed decodeIntForKey:@"NSfFlags"]; // ?

    [self release];

    NSFont *realFont = [[NSFont fontWithName:name size:size] retain];
       O2FontLog(@"coded font name: %@ translated font name: %@ rendered font: %@", fontName, name, realFont);
       return realFont;
   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"%@ can not initWithCoder:%@",[self class],[coder class]];
   }
   return nil;
}


-initWithName:(NSString *)name size:(CGFloat)size {
   _name=[name copy];
   _pointSize=size;
   _matrix[0]=_pointSize;
   _matrix[1]=0;
   _matrix[2]=0;
   _matrix[3]=_pointSize;
   _matrix[4]=0;
   _matrix[5]=0;

   if([_name isEqualToString:@"Symbol"])
    _encoding=NSSymbolStringEncoding;
   else
    _encoding=NSUnicodeStringEncoding;

        _cgFont=CGFontCreateWithFontName((CFStringRef)_name);
        if (_cgFont) {
                _ctFont=CTFontCreateWithGraphicsFont(_cgFont,_pointSize,NULL,NULL);
                [[self class] addFontToCache:self];
        O2FontLog(@"name: %@ _cgFont: %@ _ctFont: %@", name, _cgFont, _ctFont);
        } else {
                [self release];
                self = nil;
        }
        return self;
}

-(void)dealloc {
   [[self class] removeFontFromCache:self];

   [_name release];
   CGFontRelease(_cgFont);
   [_ctFont release];
   [super dealloc];
}

// struct returns cannot be forwarded, so CoreText's ones are passed on here
-(CGAffineTransform)_ctMatrix {
   return [(id<PDCoreTextFont>)_ctFont _ctMatrix];
}

-(CGRect)boundingRect {
   return [(id<PDCoreTextFont>)_ctFont boundingRect];
}

// an NSFont is a CTFontRef on macOS: CoreText's own messages go to the font it wraps
-(id)forwardingTargetForSelector:(SEL)selector {
   if(_ctFont!=NULL && [(id)_ctFont respondsToSelector:selector])
    return (id)_ctFont;
   return [super forwardingTargetForSelector:selector];
}

+(NSFont *)fontWithName:(NSString *)name size:(CGFloat)size {
   NSFont *result;

   if(name==nil)
    return nil;

        // Name can be PS name or a display name - internally we want a PS name - that's what Cocoa is doing
        name = [O2Font postscriptNameForFontName:name];

   result=[self cachedFontWithName:name size:size];

    if(result==nil) {
        result=[[[NSFont alloc] initWithName:name size:size] autorelease];
    }

   return result;
}

+(NSFont *)fontWithName:(NSString *)name matrix:(const CGFloat *)matrix {
   return [self fontWithName:name size:matrix[0]];
}

+(NSFont *)fontWithDescriptor:(NSFontDescriptor *)descriptor size:(CGFloat)size {

        NSDictionary* attributes = [descriptor fontAttributes];
        NSString* fontName = [attributes objectForKey: NSFontNameAttribute];
        if (fontName) {
                return [NSFont fontWithName: fontName size: size];
        }

        NSString* fontFamily = [attributes objectForKey: NSFontFamilyAttribute];

        if (fontFamily) {
                NSFontManager* fontMgr = [NSFontManager sharedFontManager];

                NSArray* matchingFonts = [fontMgr availableMembersOfFontFamily: fontFamily];

                if ([matchingFonts count] == 1) {
                        // won't find anything better than this
                        NSArray* members = [matchingFonts objectAtIndex: 0];
                        return [NSFont fontWithName: [members objectAtIndex: 0] size: size];
                } else {
                        // Let's hope that we've got more to go on.
                        NSString* fontFace = [attributes objectForKey: NSFontFaceAttribute];
                        if (fontFace != nil) {
                                int i = 0;
                                for (i = 0; i < [matchingFonts count]; i++) {
                                        NSArray* members = [matchingFonts objectAtIndex: i];
                                        NSString* candidateFace = [members objectAtIndex: 1];
                                        if ([candidateFace isEqualToString: fontFace]) {
                                                return [NSFont fontWithName: [members objectAtIndex: 0] size: size];
                                        }
                                }
                        } else {
                                return [fontMgr fontWithFamily: fontFamily traits: 0 weight: 5 size: size];
                        }

                }
        }
        NSLog(@"unable to match font descriptor: %@", descriptor);
        return nil;
}

+(NSFont *)fontWithDescriptor:(NSFontDescriptor *)descriptor size:(CGFloat)size textTransform:(NSAffineTransform *)transform {
   NSUnimplementedMethod();
   return 0;
}

-copyWithZone:(NSZone *)zone {
   return [self retain];
}

-(CGFloat)pointSize {
   return _pointSize;
}

-(NSString *)fontName {
   return _name;
}

-(const CGFloat *)matrix {
   return _matrix;
}

-(NSAffineTransform *)textTransform {
   NSAffineTransform      *result=[NSAffineTransform transform];
   NSAffineTransformStruct fields={
    _matrix[0],_matrix[1],_matrix[2],
    _matrix[3],_matrix[4],_matrix[5],
   };

   [result setTransformStruct:fields];

   return result;
}

-(NSFontRenderingMode)renderingMode {
   return NSFontDefaultRenderingMode;
}

-(NSCharacterSet *)coveredCharacterSet {
   return O2FontGetCoveredCharacterSet(_cgFont);
}

-(NSStringEncoding)mostCompatibleStringEncoding {
   return _encoding;
}

-(NSString *)familyName {
   NSString *familyName = [[NSFontFamily fontFamilyWithTypefaceName:_name]
name];
   if (familyName == nil)
   {
      NSString *blank = @" ";
      NSMutableArray *nameComponents = [NSMutableArray
arrayWithArray:[_name componentsSeparatedByString:blank]];
      while ([nameComponents count] > 1 && familyName == nil)
      {
         [nameComponents removeLastObject];
         familyName = [[NSFontFamily fontFamilyWithName:
[nameComponents componentsJoinedByString:blank]] name];
      }
   }

        // Fall back to using the font name - nil is not an option
        if (familyName == nil) {
                familyName = _name;
        }
   // the caller may outlive this font, which owns _name
   return [[familyName retain] autorelease];
}

-(NSString *)displayName {
        NSFontTypeface *typeFace = [NSFontFamily fontTypefaceWithName:_name];
   return [typeFace displayName];
}

- (NSDictionary*)_fontTraitsAsDictionary
{
        NSMutableDictionary* traitsDictionary = [NSMutableDictionary dictionaryWithCapacity: 4];
        NSFontFamily   *family=[NSFontFamily fontFamilyWithTypefaceName:[self fontName]];
        NSFontTypeface *typeface=[family typefaceWithName:[self fontName]];
        NSFontTraitMask symbolicTraits=[typeface traits];
        [traitsDictionary setObject: [NSNumber numberWithInteger: symbolicTraits] forKey: NSFontSymbolicTrait];
        [traitsDictionary setObject: [NSNumber numberWithDouble: [typeface weight]] forKey: NSFontWeightTrait];
//      [traitsDictionary setObject: [NSNumber numberWithInt: ??] forKey: NSFontWidthTrait]; // not sure what's put here
        [traitsDictionary setObject: [NSNumber numberWithFloat: [self italicAngle]] forKey: NSFontSlantTrait];
        return traitsDictionary;
}

-(NSFontDescriptor *)fontDescriptor {

        NSFontFamily   *fontFamily=[NSFontFamily fontFamilyWithName: [self familyName]];
        NSFontTypeface *typeface=[fontFamily typefaceWithName:[self fontName]];

        NSDictionary* attributes = [NSDictionary dictionaryWithObjectsAndKeys:
                                                                [self fontName],        NSFontNameAttribute,
                                                                [self familyName],      NSFontFamilyAttribute,
                                                                [[NSNumber numberWithFloat: [self pointSize]] stringValue], NSFontSizeAttribute,
//                                                              [self matrix], NSFontMatrixAttribute, // currently returns nil
                                                                [self coveredCharacterSet], NSFontCharacterSetAttribute,
                                                                [self _fontTraitsAsDictionary], NSFontTraitsAttribute,
                                                                [typeface traitName], NSFontFaceAttribute,
                                                                [NSNumber numberWithFloat: [self maximumAdvancement].width], NSFontFixedAdvanceAttribute,
                                                                [self displayName], NSFontVisibleNameAttribute,
                                                                nil];

        NSFontDescriptor* descriptor = [NSFontDescriptor fontDescriptorWithFontAttributes: attributes];
        return descriptor;
}

// outlines are used everywhere, so the printer and screen fonts are the font itself
-(NSFont *)printerFont {
   return self;
}

-(NSFont *)screenFont {
   return self;
}

-(NSFont *)screenFontWithRenderingMode:(NSFontRenderingMode)mode {
   return self;
}

-(NSRect)boundingRectForFont {
   return CTFontGetBoundingBox(_ctFont);
}

-(NSRect)boundingRectForGlyph:(NSGlyph)glyph {
   CGGlyph cgGlyph=glyph;
   CGRect  rect;

   CTFontGetBoundingRectsForGlyphs((CTFontRef)_ctFont,kCTFontOrientationDefault,&cgGlyph,&rect,1);
   return NSMakeRect(rect.origin.x,rect.origin.y,rect.size.width,rect.size.height);
}

-(NSMultibyteGlyphPacking)glyphPacking {
   return NSNativeShortGlyphPacking;
}

-(NSUInteger)numberOfGlyphs {
   return CTFontGetGlyphCount(_ctFont);
}

-(NSGlyph)glyphWithName:(NSString *)name {
   return CTFontGetGlyphWithName((CTFontRef)_ctFont,(CFStringRef)name);
}

-(BOOL)glyphIsEncoded:(NSGlyph)glyph {
   return (glyph<CTFontGetGlyphCount(_ctFont))?YES:NO;
}

-(NSSize)advancementForGlyph:(NSGlyph)glyph {
   CGSize  cgSize;
   CGGlyph cgGlyphs[1]={glyph};

   CTFontGetAdvancesForGlyphs(_ctFont,0,cgGlyphs,&cgSize,1);

   return NSMakeSize(cgSize.width,cgSize.height);
}

-(NSSize)maximumAdvancement {
   CGSize  max=CGSizeZero;
   NSInteger     glyph,glyphCount=CTFontGetGlyphCount(_ctFont);
   CGGlyph glyphs[glyphCount];
   CGSize  advances[glyphCount];

   for(glyph=0;glyph<glyphCount;glyph++)
    glyphs[glyph]=glyph;

   CTFontGetAdvancesForGlyphs(_ctFont,0,glyphs,advances,glyphCount);

   for(glyph=0;glyph<glyphCount;glyph++){
    max.width=MAX(max.width,advances[glyph].width);
    max.height=MAX(max.height,advances[glyph].height);
   }

   return max;
}

-(CGFloat)underlinePosition {
   return CTFontGetUnderlinePosition(_ctFont);
}

-(CGFloat)underlineThickness {
   return CTFontGetUnderlineThickness(_ctFont);
}

-(CGFloat)ascender {
   return CTFontGetAscent(_ctFont);
}

// CT & NS descender value have opposite value on Cocoa
-(CGFloat)descender {
   return -CTFontGetDescent(_ctFont);
}

-(CGFloat)leading {
   return CTFontGetLeading(_ctFont);
}

// each part rounded on its own, which is how Apple's text system reaches its line heights
-(CGFloat)defaultLineHeightForFont {
   return round(CTFontGetAscent(_ctFont)) + round(fabs(CTFontGetDescent(_ctFont))) + round(CTFontGetLineGapInternal(_ctFont));
}

-(BOOL)isFixedPitch {
   CGSize  current;
   NSInteger     glyph,glyphCount=CTFontGetGlyphCount(_ctFont);
   CGGlyph glyphs[glyphCount];
   CGSize  advances[glyphCount];

   for(glyph=0;glyph<glyphCount;glyph++)
    glyphs[glyph]=glyph;

   CTFontGetAdvancesForGlyphs(_ctFont,0,glyphs,advances,glyphCount);
   current=advances[0];

   for(glyph=1;glyph<glyphCount;glyph++){
    if(advances[glyph].width!=current.width || advances[glyph].height!=current.height)
     return NO;
   }

   return YES;
}

-(CGFloat)italicAngle {
   return CTFontGetSlantAngle(_ctFont);
}

-(CGFloat)xHeight {
   return CTFontGetXHeight(_ctFont);
}

-(CGFloat)capHeight {
   return CTFontGetCapHeight(_ctFont);
}

-(void)setInContext:(NSGraphicsContext *)context {
   CGContextRef cgContext=[context graphicsPort];

   CGContextSetFont(cgContext,_cgFont);
   CGContextSetFontSize(cgContext,_pointSize);

   CGAffineTransform textMatrix;

// FIX, should check the focusView in the context instead of NSView's
   if([[NSGraphicsContext currentContext] isFlipped])
    textMatrix=(CGAffineTransform){1,0,0,-1,0,0};
   else
    textMatrix=CGAffineTransformIdentity;

   CGContextSetTextMatrix(cgContext,textMatrix);
}

-(void)set {
   [self setInContext:[NSGraphicsContext currentContext]];
}

-(NSPoint)positionOfGlyph:(NSGlyph)current precededByGlyph:(NSGlyph)previous isNominal:(BOOL *)isNominalp {
   return [_ctFont positionOfGlyph:current precededByGlyph:previous isNominal:isNominalp];
}

-(void)getAdvancements:(NSSize *)advancements forGlyphs:(const NSGlyph *)glyphs count:(NSUInteger)count {
   CGGlyph cgGlyphs[count];
   int     i;

   for(i=0;i<count;i++)
    cgGlyphs[i]=glyphs[i];

   CTFontGetAdvancesForGlyphs(_ctFont,0,cgGlyphs,advancements,count);
}

-(void)getAdvancements:(NSSize *)advancements forPackedGlyphs:(const void *)packed length:(NSUInteger)length {
   CTFontGetAdvancesForGlyphs(_ctFont,0,packed,advancements,length);
}

-(void)getBoundingRects:(NSRect *)rects forGlyphs:(const NSGlyph *)glyphs count:(NSUInteger)count {
   CGGlyph cgGlyphs[count];
   CGRect  cgRects[count];

   for(unsigned i=0;i<count;i++)
    cgGlyphs[i]=glyphs[i];
   CTFontGetBoundingRectsForGlyphs((CTFontRef)_ctFont,kCTFontOrientationDefault,cgGlyphs,cgRects,count);
   for(unsigned i=0;i<count;i++)
    rects[i]=NSMakeRect(cgRects[i].origin.x,cgRects[i].origin.y,cgRects[i].size.width,cgRects[i].size.height);
}

-(NSUInteger)getGlyphs:(NSGlyph *)glyphs forCharacters:(unichar *)characters length:(NSUInteger)length {
   CGGlyph  cgGlyphs[length];
   int      i;
   CTFontGetGlyphsForCharacters(_ctFont,characters,cgGlyphs,length);

   for(i=0;i<length;i++){
    unichar check=characters[i];

    if(check<' ' || (check>=0x7F && check<=0x9F) || check==0x200B || check==0x2028 || check==0x2029)
     glyphs[i]=NSControlGlyph;
    else
     glyphs[i]=cgGlyphs[i];
   }

   return length;
}

-(NSString *)description {
   return [NSString stringWithFormat:@"<%@ %@ %f>",[self class],_name,_pointSize];
}

int NSConvertGlyphsToPackedGlyphs(NSGlyph *glyphs,int length,NSMultibyteGlyphPacking packing,char *outputX) {
   int      i,result=0;
   CGGlyph *output=(CGGlyph *)outputX;

   for(i=0;i<length;i++){
    NSGlyph check=glyphs[i];

    if(check!=NSNullGlyph && check!=NSControlGlyph)
     output[result++]=check;
   }

   return result*2;
}


/* Advance width of the string in this font, which is what the older layout
 * code asks for. */
-(CGFloat)widthOfString:(NSString *)string {
   if(string==nil)
    return 0.0;

   NSDictionary *attributes=[NSDictionary dictionaryWithObject:self
                                                       forKey:NSFontAttributeName];

   return [string sizeWithAttributes:attributes].width;
}

@end

@implementation NSFont (PortatibilityAdditions)

+ (void)setNibFontTranslator:(NSNibFontNameTranslator*)fontTranslator
{
        [fontTranslator retain];
        [_nibFontTranslator release];
        _nibFontTranslator = fontTranslator;
}

+ (NSNibFontNameTranslator*)nibFontTranslator
{
        return _nibFontTranslator;
}

@end
