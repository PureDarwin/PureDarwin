/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#include <dispatch/dispatch.h>
#include <pthread.h>
#import <AppKit/PDControlDrawing.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSColorSpace.h>
#import <AppKit/NSDisplay.h>
#include <string.h>
#import <AppKit/NSColor_catalog.h>
#import <AppKit/NSColor_CGColor.h>
#import <AppKit/NSColorList.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSBezierPath.h>

#import <AppKit/NSGraphics.h>
#import <AppKit/NSGraphicsContext.h>
#import <AppKit/NSInterfaceTheme.h>

#import <AppKit/NSPasteboard.h>
#import <Foundation/NSKeyedArchiver.h>


// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
+(NSColor *)colorWithCatalogName:(NSString *)catalogName colorName:(NSString *)colorName color:(NSColor *)color; // AppKit/NSColor.subproj/NSColor_catalog.m
-(CGColorRef)CGColorRef; // AppKit/NSColor.subproj/NSColor_CGColor.m
-(NSColor *)color; // AppKit/NSColorPanel.m
@end

@interface NSColor(private)
-(NSString *)catalogName;
-(NSString *)colorName;
@end

@implementation NSColor

+(BOOL)supportsSecureCoding {
   return YES;
}

-(void)encodeWithCoder:(NSCoder *)coder {

   if([coder allowsKeyedCoding]){
    NSString *spaceName=[self colorSpaceName];

    if([spaceName isEqualToString:NSCalibratedRGBColorSpace]){
     CGFloat r,g,b,a;
     
     [self getRed:&r green:&g blue:&b alpha:&a];
     [coder encodeInt:1 forKey:@"NSColorSpace"];
     NSString *string=[NSString stringWithFormat:@"%f %f %f %f",r,g,b,a];
     NSData   *data=[string dataUsingEncoding:NSASCIIStringEncoding];
     [coder encodeBytes:[data bytes] length:[data length] forKey:@"NSRGB"];
    }
    else if([spaceName isEqualToString:NSDeviceRGBColorSpace]){
     CGFloat r,g,b,a;
     
     [self getRed:&r green:&g blue:&b alpha:&a];
     [coder encodeInt:2 forKey:@"NSColorSpace"];
     NSString *string=[NSString stringWithFormat:@"%f %f %f %f",r,g,b,a];
     NSData   *data=[string dataUsingEncoding:NSASCIIStringEncoding];
     [coder encodeBytes:[data bytes] length:[data length] forKey:@"NSRGB"];
    }
    else if([spaceName isEqualToString:NSCalibratedWhiteColorSpace]){
     CGFloat g,a;
     
     [self getWhite:&g alpha:&a];
     [coder encodeInt:3 forKey:@"NSColorSpace"];
     NSString *string=[NSString stringWithFormat:@"%f %f",g,a];
     NSData   *data=[string dataUsingEncoding:NSASCIIStringEncoding];
     [coder encodeBytes:[data bytes] length:[data length] forKey:@"NSWhite"];
    }
    else if([spaceName isEqualToString:NSDeviceWhiteColorSpace]){
     CGFloat g,a;
     
     [self getWhite:&g alpha:&a];
     [coder encodeInt:4 forKey:@"NSColorSpace"];
     NSString *string=[NSString stringWithFormat:@"%f %f",g,a];
     NSData   *data=[string dataUsingEncoding:NSASCIIStringEncoding];
     [coder encodeBytes:[data bytes] length:[data length] forKey:@"NSWhite"];
    }
    else if([spaceName isEqualToString:NSDeviceCMYKColorSpace]){
     CGFloat c,m,y,k,a;
     
     [self getCyan:&c magenta:&m yellow:&y black:&k alpha:&a];
     [coder encodeInt:5 forKey:@"NSColorSpace"];
     NSString *string=[NSString stringWithFormat:@"%f %f %f %f %f",c,m,y,k,a];
     NSData   *data=[string dataUsingEncoding:NSASCIIStringEncoding];
     [coder encodeBytes:[data bytes] length:[data length] forKey:@"NSCMYK"];
    }
    else if([spaceName isEqualToString:NSNamedColorSpace]){
     [coder encodeInt:6 forKey:@"NSColorSpace"];
     [coder encodeObject:[self catalogName] forKey:@"NSCatalogName"];
     [coder encodeObject:[self colorName] forKey:@"NSColorName"];
     [coder encodeObject:[self color] forKey:@"NSColor"];
    } else {
     NSLog(@"Unknown colorSpace %@",spaceName);
    }


   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"%@ can not encodeWithCoder:%@",[self class], [coder class]];
   }
}

-(Class)classForCoder {
	return objc_lookUpClass("NSColor");
}

-initWithCoder:(NSCoder *)coder {
   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;
    int                colorSpace=[keyed decodeIntForKey:@"NSColorSpace"];
    NSColor           *result;

    switch(colorSpace){
    
     case 1:{
// NSComponents data
// NSCustomColorSpace NSColorSpace
       NSUInteger    length;
       const uint8_t *rgb=[keyed decodeBytesForKey:@"NSRGB" returnedLength:&length];
       NSString   *string=[[[NSString alloc] initWithBytes:rgb length:length encoding:NSUTF8StringEncoding] autorelease];
       NSArray    *components=[string componentsSeparatedByString:@" "];
       CGFloat       values[4]={0,0,0,1};
       NSInteger         i,count=[components count];
       
       for(i=0;i<count && i<4;i++)
        values[i]=[[components objectAtIndex:i] floatValue];
       
       result=[NSColor colorWithCalibratedRed:values[0] green:values[1] blue:values[2] alpha:values[3]];
      }
      break;
      
     case 2:{
       NSUInteger    length;
       const uint8_t *rgb=[keyed decodeBytesForKey:@"NSRGB" returnedLength:&length];
       NSString   *string=[[[NSString alloc] initWithBytes:rgb length:length encoding:NSUTF8StringEncoding] autorelease];
       NSArray    *components=[string componentsSeparatedByString:@" "];
       CGFloat       values[4]={0,0,0,1};
       NSInteger         i,count=[components count];
       
       for(i=0;i<count && i<4;i++)
        values[i]=[[components objectAtIndex:i] floatValue];

       result=[NSColor colorWithDeviceRed:values[0] green:values[1] blue:values[2] alpha:values[3]];
      }
      break;
      
     case 3:{
       NSUInteger    length;
       const uint8_t *white=[keyed decodeBytesForKey:@"NSWhite" returnedLength:&length];
       NSString   *string=[[[NSString alloc] initWithBytes:white length:length encoding:NSUTF8StringEncoding] autorelease];
       NSArray    *components=[string componentsSeparatedByString:@" "];
       CGFloat       values[2]={0,1};
       NSInteger         i,count=[components count];
              
       for(i=0;i<count && i<2;i++)
        values[i]=[[components objectAtIndex:i] floatValue];

       result=[NSColor colorWithCalibratedWhite:values[0] alpha:values[1]];
      }
      break;
      
     case 4:{
       NSUInteger    length;
       const uint8_t *white=[keyed decodeBytesForKey:@"NSWhite" returnedLength:&length];
       NSString   *string=[[[NSString alloc] initWithBytes:white length:length encoding:NSUTF8StringEncoding] autorelease];
       NSArray    *components=[string componentsSeparatedByString:@" "];
       CGFloat       values[2]={0,1};
       NSInteger         i,count=[components count];
       
       for(i=0;i<count && i<2;i++)
        values[i]=[[components objectAtIndex:i] floatValue];

       result=[NSColor colorWithDeviceWhite:values[0] alpha:values[1]];
      }
      break;
      
     case 5:{
// NSComponents data
// NSCustomColorSpace NSColorSpace
       NSUInteger    length;
       const uint8_t *cmyk=[keyed decodeBytesForKey:@"NSCMYK" returnedLength:&length];
       NSString   *string=[[[NSString alloc] initWithBytes:cmyk length:length-1 encoding:NSUTF8StringEncoding] autorelease];
       NSArray    *components=[string componentsSeparatedByString:@" "];
       CGFloat       values[5]={0,0,0,0,1};
       NSInteger         i,count=[components count];
       
       for(i=0;i<count && i<5;i++)
        values[i]=[[components objectAtIndex:i] floatValue];

       result=[NSColor colorWithDeviceCyan:values[0] magenta:values[1] yellow:values[2] black:values[3] alpha:values[4]];
      }
      break;
      
     case 6:{
       NSString *catalogName=[keyed decodeObjectForKey:@"NSCatalogName"];
       NSString *colorName=[keyed decodeObjectForKey:@"NSColorName"];
       NSColor  *color=[keyed decodeObjectForKey:@"NSColor"];
       
       result=[NSColor_catalog colorWithCatalogName: catalogName colorName: colorName color:color];
      }
      break;

     default:
      NSLog(@"-[%@ %s] unknown color space %d",[self class], sel_getName(_cmd),colorSpace);
      result=[NSColor blackColor];
      break;
    }
    
    return [result retain];
   }

   
   else {
    [NSException raise:NSInvalidArgumentException format:@"%@ can not initWithCoder:%@",[self class], [coder class]];
    return nil;
   }
}

-copyWithZone:(NSZone *)zone {
   return [self retain];
}

// the AppleAccentColor numbers macOS keeps in the global domain, unset meaning blue
+(NSColor *)controlAccentColor {
    static const struct { int value; CGFloat r, g, b; } accents[] = {
        { -1, 0x8c, 0x8c, 0x8c }, { 0, 0xe5, 0x48, 0x3f }, { 1, 0xf0, 0x8a, 0x24 }, { 2, 0xf2, 0xc2, 0x30 },
        { 3, 0x4c, 0xae, 0x4f }, { 4, 0x00, 0x7a, 0xff }, { 5, 0x9b, 0x4f, 0xd1 }, { 6, 0xe0, 0x45, 0x7b },
    };
    CFPropertyListRef v;
    int value = 4;

    CFPreferencesAppSynchronize(kCFPreferencesAnyApplication);
    v = CFPreferencesCopyAppValue(CFSTR("AppleAccentColor"), kCFPreferencesAnyApplication);
    if (v != NULL) {
        value = [(id)v intValue];
        CFRelease(v);
    }
    static NSColor *shared[sizeof(accents) / sizeof(accents[0])];
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    unsigned index = 5; // blue

    // one shared color per accent, so a color kept unretained stays valid when the preference changes
    for (unsigned i = 0; i < sizeof(accents) / sizeof(accents[0]); i++) {
        if (accents[i].value == value)
            index = i;
    }
    pthread_mutex_lock(&lock);
    if (shared[index] == nil)
        shared[index] = [[NSColor colorWithCalibratedRed:accents[index].r / 255 green:accents[index].g / 255
                                                    blue:accents[index].b / 255 alpha:1] retain];
    pthread_mutex_unlock(&lock);
    return shared[index];
}

+(NSColor *)alternateSelectedControlColor {
    return [NSColor colorWithCatalogName:@"System" colorName:@"alternateSelectedControlColor"];
}

+(NSColor *)alternateSelectedControlTextColor {
    return [NSColor colorWithCatalogName:@"System" colorName:@"alternateSelectedControlTextColor"];
}

+ (NSColor *)keyboardFocusIndicatorColor {
    return [NSColor colorWithCatalogName:@"System" colorName:@"keyboardFocusIndicatorColor"];
}

+(NSColor *)highlightColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"highlightColor"];
}

+(NSColor *)shadowColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"shadowColor"];
}

+(NSColor *)gridColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"gridColor"];
}

+(NSColor *)controlColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"controlColor"];
}

+(NSColor *)selectedControlColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"selectedControlColor"];
}

+(NSColor *)secondarySelectedControlColor {
    return [NSColor colorWithCatalogName:@"System" colorName:@"secondarySelectedControlColor"];
}

+(NSColor *)controlTextColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"controlTextColor"];
}

+(NSColor *)selectedControlTextColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"selectedControlTextColor"];
}

+(NSColor *)disabledControlTextColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"disabledControlTextColor"];
}

+(NSColor *)controlBackgroundColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"controlBackgroundColor"];
}

+(NSColor *)controlDarkShadowColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"controlDarkShadowColor"];
}

+(NSColor *)controlHighlightColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"controlHighlightColor"];
}

+(NSColor *)controlLightHighlightColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"controlLightHighlightColor"];
}

+(NSColor *)controlShadowColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"controlShadowColor"];
}

// overwrite this, if you need a different set of alternating background colors
// NOTE: the list may contain more then two colors
+(NSArray *)controlAlternatingRowBackgroundColors {
   return [NSArray arrayWithObjects:
    [NSColor controlBackgroundColor],
    [NSColor colorWithCatalogName:@"System" colorName:@"controlAlternatingRowColor"],
    nil];
}

+(NSArray *)alternatingContentBackgroundColors {
   return [self controlAlternatingRowBackgroundColors];
}

+(NSColor *)textColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"textColor"];
}

+(NSColor *)textInsertionPointColor {
   return [NSColor controlAccentColor];
}

+(NSColor *)textBackgroundColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"textBackgroundColor"];
}

+(NSColor *)selectedTextColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"selectedTextColor"];
}

+(NSColor *)selectedTextBackgroundColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"selectedTextBackgroundColor"];
}

+(NSColor *)headerColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"headerColor"];
}

+(NSColor *)headerTextColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"headerTextColor"];
}

+(NSColor *)scrollBarColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"scrollBarColor"];
}

+(NSColor *)knobColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"knobColor"];
}

+(NSColor *)selectedKnobColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"selectedKnobColor"];
}

+(NSColor *)windowBackgroundColor {
   NSColor *color = [NSColor colorWithCatalogName:@"System"
                                        colorName:@"windowBackgroundColor"];
   return color != nil ? color : [NSColor colorWithCalibratedWhite:0.93 alpha:1.0];
}

+(NSColor *)labelColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"labelColor"];
}

+(NSColor *)secondaryLabelColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"secondaryLabelColor"];
}

+(NSColor *)tertiaryLabelColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"tertiaryLabelColor"];
}

+(NSColor *)quaternaryLabelColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"quaternaryLabelColor"];
}

// translucent grays that darken what is under them, as the system fills do
+(NSColor *)systemFillColor {
   return [NSColor colorWithCalibratedWhite:0.5 alpha:0.2];
}

+(NSColor *)secondarySystemFillColor {
   return [NSColor colorWithCalibratedWhite:0.5 alpha:0.16];
}

+(NSColor *)tertiarySystemFillColor {
   return [NSColor colorWithCalibratedWhite:0.5 alpha:0.12];
}

+(NSColor *)quaternarySystemFillColor {
   return [NSColor colorWithCalibratedWhite:0.5 alpha:0.08];
}

+(NSColor *)placeholderTextColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"placeholderTextColor"];
}

+(NSColor *)separatorColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"separatorColor"];
}

+(NSColor *)linkColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"linkColor"];
}

+(NSColor *)underPageBackgroundColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"underPageBackgroundColor"];
}

+(NSColor *)selectedContentBackgroundColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"selectedContentBackgroundColor"];
}

+(NSColor *)unemphasizedSelectedContentBackgroundColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"unemphasizedSelectedContentBackgroundColor"];
}

+(NSColor *)unemphasizedSelectedTextColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"unemphasizedSelectedTextColor"];
}

+(NSColor *)findHighlightColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"findHighlightColor"];
}

+(NSColor *)windowFrameColor {
    return [NSColor colorWithCatalogName:@"System" colorName:@"windowFrameColor"];
}

+(NSColor *)windowFrameTextColor {
    return [NSColor colorWithCatalogName:@"System" colorName:@"windowFrameTextColor"];
}

+ (NSColor *)selectedMenuItemColor {
    return [NSColor colorWithCatalogName:@"System" colorName:@"selectedMenuItemColor"];
}

+ (NSColor *)selectedMenuItemTextColor {
    return [NSColor colorWithCatalogName:@"System" colorName:@"selectedMenuItemTextColor"];
}

+(NSColor *)menuBackgroundColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"menuBackgroundColor"];
}

+(NSColor *)mainMenuBarColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"windowBackgroundColor"];
   //return [NSColor colorWithCatalogName:@"System" colorName:@"mainMenuBarColor"];
}

+(NSColor *)menuItemTextColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"menuItemTextColor"];
}

// the constant colors are shared and never freed, as on macOS
+(NSColor *)clearColor {
   static NSColor *color;
   static dispatch_once_t once;

   dispatch_once(&once, ^{ color = [[NSColor colorWithCalibratedRed:0 green:0 blue:0 alpha:0] retain]; });
   return color;
}

+(NSColor *)darkGrayColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemDarkGrayColor"];
}

+(NSColor *)grayColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemGrayColor"];
}

+(NSColor *)lightGrayColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemLightGrayColor"];
}

+(NSColor *)blackColor {
   static NSColor *color;
   static dispatch_once_t once;

   dispatch_once(&once, ^{ color = [[NSColor colorWithCalibratedWhite:0 alpha:1.0] retain]; });
   return color;
}

+(NSColor *)blueColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemBlueColor"];
}

+(NSColor *)brownColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemBrownColor"];
}

+(NSColor *)cyanColor {
   return [NSColor colorWithCatalogName:@"Basic" colorName:@"Cyan"];
}

+(NSColor *)tealColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemTealColor"];
}

+(NSColor *)indigoColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemIndigoColor"];
}

+(NSColor *)greenColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemGreenColor"];
}

+(NSColor *)magentaColor {
   return [NSColor colorWithCatalogName:@"Basic" colorName:@"Magenta"];
}

+(NSColor *)orangeColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemOrangeColor"];
}

+(NSColor *)pinkColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemPinkColor"];
}

+(NSColor *)purpleColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemPurpleColor"];
}

+(NSColor *)redColor {
   NSColor *color = [NSColor colorWithCatalogName:@"System"
                                        colorName:@"systemRedColor"];
   return color != nil ? color : [NSColor colorWithCalibratedRed:1.0
                                                            green:0.0
                                                             blue:0.0
                                                            alpha:1.0];
}

+(NSColor *)yellowColor {
   return [NSColor colorWithCatalogName:@"System" colorName:@"systemYellowColor"];
}

+(NSColor *)whiteColor {
   static NSColor *color;
   static dispatch_once_t once;

   dispatch_once(&once, ^{ color = [[NSColor colorWithCalibratedWhite:1 alpha:1.0] retain]; });
   return color;
}

+(NSColor *)colorWithDeviceWhite:(CGFloat)white alpha:(CGFloat)alpha {
   return [NSColor_CGColor colorWithGray:white alpha:alpha spaceName:NSDeviceWhiteColorSpace];
}

+(NSColor *)colorWithDeviceRed:(CGFloat)red green:(CGFloat)green blue:(CGFloat)blue alpha:(CGFloat)alpha {
   return [NSColor_CGColor colorWithRed:red green:green blue:blue alpha:alpha spaceName:NSDeviceRGBColorSpace];
}

+(NSColor *)colorWithDeviceHue:(CGFloat)hue saturation:(CGFloat)saturation brightness:(CGFloat)brightness alpha:(CGFloat)alpha {
   return [NSColor_CGColor colorWithHue:hue saturation:saturation brightness:brightness alpha:alpha spaceName:NSDeviceRGBColorSpace];
}

+(NSColor *)colorWithDeviceCyan:(CGFloat)cyan magenta:(CGFloat)magenta yellow:(CGFloat)yellow black:(CGFloat)black alpha:(CGFloat)alpha {
   return [NSColor_CGColor colorWithCyan:cyan magenta:magenta yellow:yellow black:black alpha:alpha spaceName:NSDeviceCMYKColorSpace];
}

+(NSColor *)colorWithWhite:(CGFloat)white alpha:(CGFloat)alpha {
   return [self colorWithCalibratedWhite:white alpha:alpha];
}

+(NSColor *)colorWithCalibratedWhite:(CGFloat)white alpha:(CGFloat)alpha {
   return [NSColor_CGColor colorWithGray:white alpha:alpha spaceName:NSCalibratedWhiteColorSpace];
}

+(NSColor *)colorWithCalibratedRed:(CGFloat)red green:(CGFloat)green blue:(CGFloat)blue alpha:(CGFloat)alpha {
   return [NSColor_CGColor colorWithRed:red green:green blue:blue alpha:alpha spaceName:NSCalibratedRGBColorSpace];
}

+(NSColor *)colorWithCalibratedHue:(CGFloat)hue saturation:(CGFloat)saturation brightness:(CGFloat)brightness alpha:(CGFloat)alpha {
   return [NSColor_CGColor colorWithHue:hue saturation:saturation brightness:brightness alpha:alpha spaceName:NSCalibratedRGBColorSpace];
}

static const struct { const char *name; CGFloat r, g, b, a; } _pdSystemColors[] = {
    /* Basic palette. */
    {"systemBlackColor",      0.00, 0.00, 0.00, 1.0},
    {"systemWhiteColor",      1.00, 1.00, 1.00, 1.0},
    {"systemGrayColor",       0.50, 0.50, 0.50, 1.0},
    {"systemLightGrayColor",  0.67, 0.67, 0.67, 1.0},
    {"systemDarkGrayColor",   0.33, 0.33, 0.33, 1.0},
    {"systemRedColor",        1.00, 0.23, 0.19, 1.0},
    {"systemGreenColor",      0.20, 0.78, 0.35, 1.0},
    {"systemBlueColor",       0.04, 0.52, 1.00, 1.0},
    {"systemYellowColor",     1.00, 0.80, 0.00, 1.0},
    {"systemOrangeColor",     1.00, 0.58, 0.00, 1.0},
    {"systemPurpleColor",     0.69, 0.32, 0.87, 1.0},
    {"systemPinkColor",       1.00, 0.18, 0.33, 1.0},
    {"systemBrownColor",      0.64, 0.52, 0.37, 1.0},
    {"systemTealColor",       0.35, 0.78, 0.98, 1.0},
    {"systemIndigoColor",     0.35, 0.34, 0.84, 1.0},
    {"systemCyanColor",       0.00, 1.00, 1.00, 1.0},
    {"systemMagentaColor",    1.00, 0.00, 1.00, 1.0},
    /* Interface colours, a light-grey appearance. */
    {"controlAccentBlueColor",         0x00 / 255.0, 0x7a / 255.0, 1.00, 1.0},
    {"controlColor",                  0.85, 0.85, 0.85, 1.0},
    {"controlBackgroundColor",        1.00, 1.00, 1.00, 1.0},
    {"controlAlternatingRowColor",    0.96, 0.96, 0.96, 1.0},
    {"keyboardFocusIndicatorColor",   0.04, 0.52, 1.00, 0.5},
    {"controlTextColor",              0.00, 0.00, 0.00, 1.0},
    {"disabledControlTextColor",      0.53, 0.53, 0.53, 1.0},
    {"selectedControlColor",          0.70, 0.79, 0.94, 1.0},
    {"secondarySelectedControlColor", 0.83, 0.83, 0.83, 1.0},
    {"selectedControlTextColor",      0.00, 0.00, 0.00, 1.0},
    {"alternateSelectedControlColor",     0.14, 0.44, 0.85, 1.0},
    {"alternateSelectedControlTextColor", 1.00, 1.00, 1.00, 1.0},
    {"controlHighlightColor",         1.00, 1.00, 1.00, 1.0},
    {"controlLightHighlightColor",    1.00, 1.00, 1.00, 1.0},
    {"controlShadowColor",            0.60, 0.60, 0.60, 1.0},
    {"controlDarkShadowColor",        0.40, 0.40, 0.40, 1.0},
    {"highlightColor",                1.00, 1.00, 1.00, 1.0},
    {"shadowColor",                   0.00, 0.00, 0.00, 1.0},
    {"gridColor",                     0.87, 0.87, 0.87, 1.0},
    {"textColor",                     0.00, 0.00, 0.00, 1.0},
    {"textBackgroundColor",           1.00, 1.00, 1.00, 1.0},
    {"selectedTextColor",             0.00, 0.00, 0.00, 1.0},
    {"selectedTextBackgroundColor",   0.70, 0.79, 0.94, 1.0},
    {"headerColor",                   0.85, 0.85, 0.85, 1.0},
    {"headerTextColor",               0.00, 0.00, 0.00, 1.0},
    {"scrollBarColor",                0.87, 0.87, 0.87, 1.0},
    {"knobColor",                     0.75, 0.75, 0.75, 1.0},
    {"selectedKnobColor",             0.60, 0.60, 0.60, 1.0},
    {"windowFrameColor",              0.85, 0.85, 0.85, 1.0},
    {"windowFrameTextColor",          0.00, 0.00, 0.00, 1.0},
    {"windowBackgroundColor",         0.93, 0.93, 0.93, 1.0},
    {"menuBackgroundColor",           0.93, 0.93, 0.93, 1.0},
    {"mainMenuBarColor",              0.90, 0.90, 0.90, 1.0},
    {"menuItemTextColor",             0.00, 0.00, 0.00, 1.0},
    {"selectedMenuItemColor",         0.14, 0.44, 0.85, 1.0},
    {"selectedMenuItemTextColor",     1.00, 1.00, 1.00, 1.0},
    {"labelColor",                    0.00, 0.00, 0.00, 0.85},
    {"secondaryLabelColor",           0.00, 0.00, 0.00, 0.50},
    {"tertiaryLabelColor",            0.00, 0.00, 0.00, 0.26},
    {"quaternaryLabelColor",          0.00, 0.00, 0.00, 0.10},
    {"placeholderTextColor",          0.00, 0.00, 0.00, 0.25},
    {"separatorColor",                0.00, 0.00, 0.00, 0.10},
    {"linkColor",                     0.00, 0.41, 0.85, 1.0},
    {"underPageBackgroundColor",      0.59, 0.59, 0.59, 1.0},
    {"selectedContentBackgroundColor",            0.00, 0.39, 0.88, 1.0},
    {"unemphasizedSelectedContentBackgroundColor", 0.86, 0.86, 0.86, 1.0},
    {"unemphasizedSelectedTextColor", 0.00, 0.00, 0.00, 1.0},
    {"findHighlightColor",            1.00, 1.00, 0.00, 1.0},
    {NULL, 0, 0, 0, 0}
};

// dark aqua, only the colours that change
static const struct { const char *name; CGFloat r, g, b, a; } _pdSystemDarkColors[] = {
    {"controlColor",                  0.25, 0.25, 0.25, 1.0},
    {"controlBackgroundColor",        0.12, 0.12, 0.12, 1.0},
    {"controlAlternatingRowColor",    0.16, 0.16, 0.16, 1.0},
    {"keyboardFocusIndicatorColor",   0.10, 0.60, 1.00, 0.5},
    {"controlTextColor",              1.00, 1.00, 1.00, 0.85},
    {"disabledControlTextColor",      1.00, 1.00, 1.00, 0.25},
    {"selectedControlColor",          0.25, 0.39, 0.55, 1.0},
    {"secondarySelectedControlColor", 0.27, 0.27, 0.27, 1.0},
    {"selectedControlTextColor",      1.00, 1.00, 1.00, 0.85},
    {"controlHighlightColor",         0.35, 0.35, 0.35, 1.0},
    {"controlLightHighlightColor",    0.45, 0.45, 0.45, 1.0},
    {"controlShadowColor",            0.08, 0.08, 0.08, 1.0},
    {"controlDarkShadowColor",        0.00, 0.00, 0.00, 1.0},
    {"highlightColor",                0.70, 0.70, 0.70, 1.0},
    {"gridColor",                     0.30, 0.30, 0.30, 1.0},
    {"textColor",                     1.00, 1.00, 1.00, 1.0},
    {"textBackgroundColor",           0.12, 0.12, 0.12, 1.0},
    {"selectedTextColor",             1.00, 1.00, 1.00, 1.0},
    {"selectedTextBackgroundColor",   0.25, 0.39, 0.55, 1.0},
    {"headerColor",                   0.20, 0.20, 0.20, 1.0},
    {"headerTextColor",               1.00, 1.00, 1.00, 0.85},
    {"scrollBarColor",                0.20, 0.20, 0.20, 1.0},
    {"knobColor",                     0.45, 0.45, 0.45, 1.0},
    {"selectedKnobColor",             0.60, 0.60, 0.60, 1.0},
    {"windowFrameColor",              0.25, 0.25, 0.25, 1.0},
    {"windowFrameTextColor",          1.00, 1.00, 1.00, 0.85},
    {"windowBackgroundColor",         0.20, 0.20, 0.20, 1.0},
    {"menuBackgroundColor",           0.17, 0.17, 0.18, 1.0},
    {"mainMenuBarColor",              0.17, 0.17, 0.18, 1.0},
    {"menuItemTextColor",             1.00, 1.00, 1.00, 0.85},
    {"labelColor",                    1.00, 1.00, 1.00, 0.85},
    {"secondaryLabelColor",           1.00, 1.00, 1.00, 0.55},
    {"tertiaryLabelColor",            1.00, 1.00, 1.00, 0.25},
    {"quaternaryLabelColor",          1.00, 1.00, 1.00, 0.10},
    {"placeholderTextColor",          1.00, 1.00, 1.00, 0.25},
    {"separatorColor",                1.00, 1.00, 1.00, 0.10},
    {"linkColor",                     0.25, 0.61, 1.00, 1.0},
    {"underPageBackgroundColor",      0.16, 0.16, 0.16, 1.0},
    {"unemphasizedSelectedContentBackgroundColor", 0.27, 0.27, 0.27, 1.0},
    {"unemphasizedSelectedTextColor", 1.00, 1.00, 1.00, 1.0},
    {"findHighlightColor",            0.84, 0.70, 0.00, 1.0},
    {NULL, 0, 0, 0, 0}
};

// with increased contrast, only the colours that are faint otherwise
static const struct { const char *name; CGFloat light, lightAlpha, dark, darkAlpha; } _pdContrastColors[] = {
    {"labelColor",                  0.00, 1.00, 1.00, 1.00},
    {"secondaryLabelColor",         0.00, 0.75, 1.00, 0.80},
    {"tertiaryLabelColor",          0.00, 0.55, 1.00, 0.60},
    {"quaternaryLabelColor",        0.00, 0.35, 1.00, 0.40},
    {"placeholderTextColor",        0.00, 0.60, 1.00, 0.65},
    {"separatorColor",              0.00, 0.50, 1.00, 0.55},
    {"gridColor",                   0.45, 1.00, 0.65, 1.00},
    {"controlTextColor",            0.00, 1.00, 1.00, 1.00},
    {"disabledControlTextColor",    0.38, 1.00, 1.00, 0.55},
    {"selectedControlTextColor",    0.00, 1.00, 1.00, 1.00},
    {"headerTextColor",             0.00, 1.00, 1.00, 1.00},
    {"windowFrameTextColor",        0.00, 1.00, 1.00, 1.00},
    {"menuItemTextColor",           0.00, 1.00, 1.00, 1.00},
    {"controlShadowColor",          0.35, 1.00, 0.60, 1.00},
    {"knobColor",                   0.45, 1.00, 0.70, 1.00},
    {NULL, 0, 0, 0, 0}
};

// a system colour as it looks in the light or the dark appearance
+(NSColor *)_systemColorNamed:(NSString *)colorName dark:(BOOL)dark {
    const char *wanted = [colorName UTF8String];

    if(wanted == NULL)
        return nil;
    // a theme may set any system colour by its name
    NSColor *themed = PDThemeSystemColor(colorName, dark);

    if(themed != nil)
        return themed;
    if(PDDisplayOption(PDDisplayIncreaseContrast)) {
        for(int i = 0; _pdContrastColors[i].name != NULL; i++) {
            if(strcmp(_pdContrastColors[i].name, wanted) == 0)
                return [NSColor colorWithCalibratedWhite:dark ? _pdContrastColors[i].dark : _pdContrastColors[i].light
                                                   alpha:dark ? _pdContrastColors[i].darkAlpha : _pdContrastColors[i].lightAlpha];
        }
    }
    if(dark) {
        for(int i = 0; _pdSystemDarkColors[i].name != NULL; i++) {
            if(strcmp(_pdSystemDarkColors[i].name, wanted) == 0)
                return [NSColor colorWithCalibratedRed:_pdSystemDarkColors[i].r
                                                 green:_pdSystemDarkColors[i].g
                                                  blue:_pdSystemDarkColors[i].b
                                                 alpha:_pdSystemDarkColors[i].a];
        }
    }
    return [self _fallbackColorNamed:colorName];
}

+(NSColorList *)_builtInSystemColorList {
    NSColorList *list = [[[NSColorList alloc] initWithName:@"System"] autorelease];

    for(int i = 0; _pdSystemColors[i].name != NULL; i++) {
        NSString *key = [NSString stringWithUTF8String:_pdSystemColors[i].name];

        if(key == nil)
            continue;

        [list setColor:[NSColor colorWithCalibratedRed:_pdSystemColors[i].r
                                                 green:_pdSystemColors[i].g
                                                  blue:_pdSystemColors[i].b
                                                 alpha:_pdSystemColors[i].a]
                forKey:key];
    }
    return list;
}

+(NSColor *)_fallbackColorNamed:(NSString *)colorName {
    /* The display's own table wins, so a backend can override the look. */
    NSColor *color = [[NSDisplay currentDisplay] colorWithName:colorName];

    if(color != nil)
        return color;

    const char *wanted = [colorName UTF8String];

    if(wanted == NULL)
        return nil;

    for(int i = 0; _pdSystemColors[i].name != NULL; i++) {
        if(strcmp(_pdSystemColors[i].name, wanted) == 0)
            return [NSColor colorWithCalibratedRed:_pdSystemColors[i].r
                                             green:_pdSystemColors[i].g
                                              blue:_pdSystemColors[i].b
                                             alpha:_pdSystemColors[i].a];
    }

    /* Unknown name: nil, so callers with their own hard-coded value still
     * get to use it. */
    return nil;
}

+(NSColor *)colorWithCatalogName:(NSString *)catalogName colorName:(NSString *)colorName {
   if(PDTraceOn()){
    static NSMutableSet *seen=nil;
    NSString *key=[NSString stringWithFormat:@"%@/%@",catalogName,colorName];

    if(seen==nil)
     seen=[[NSMutableSet alloc] init];
    if(![seen containsObject:key]){
     [seen addObject:key];
     PDTrace(@"NSColor named %@",key);
    }
   }
    // system colors are shared and never freed, as on macOS, where apps keep them unretained in static tables.
    // each resolves against the drawing appearance when used, so one instance per name serves every appearance
    if([catalogName isEqualToString:@"System"]) {
        static NSMutableDictionary *shared;
        static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
        NSColor *color;

        // resolving a color can ask for other system colors, so the lock covers only the table
        pthread_mutex_lock(&lock);
        if(shared == nil)
            shared = [NSMutableDictionary new];
        color = [[[shared objectForKey:colorName] retain] autorelease];
        pthread_mutex_unlock(&lock);
        if(color != nil)
            return color;

        NSColor *light = [self _systemColorNamed:colorName dark:NO];

        if(light == nil) {
            NSLog(@"*** no system color named %@", colorName);
            return nil;
        }
        color = [NSColor_catalog colorWithCatalogName:catalogName colorName:colorName color:light];
        pthread_mutex_lock(&lock);
        // another thread may have made it first, everyone keeps the first
        if([shared objectForKey:colorName] == nil)
            [shared setObject:color forKey:colorName];
        color = [[[shared objectForKey:colorName] retain] autorelease];
        pthread_mutex_unlock(&lock);
        return color;
    }
    NSColorList *list = [NSColorList colorListNamed:catalogName];
    if(!list) {
        static BOOL warned = NO;

        if(!warned) {
            NSLog(@"*** Unknown color catalog %@; using built-in colours",catalogName);
            warned = YES;
        }
        return [self _fallbackColorNamed:colorName];
    }

    NSColor *color = [list colorWithKey:colorName];
    if(!color) {
        return [self _fallbackColorNamed:colorName];
    }

    // handle aliases to other catalog colors
    while([color isKindOfClass:[NSColor_catalog class]]) {
        NSValue *value = [color color];
        if([value isKindOfClass:[NSColor_catalog class]])
            color = [NSColor colorWithCatalogName:catalogName colorName:[value colorName]];
        else
            return value;
    }

    return color;
}

+(NSColor *)colorFromPasteboard:(NSPasteboard *)pasteboard {
   NSData *data=[pasteboard dataForType:NSColorPboardType];

   return [NSKeyedUnarchiver unarchiveObjectWithData:data];
}

static void drawPattern(void *info,CGContextRef cgContext){
   NSImage *image=(NSImage *)info;
   NSSize   size=[image size];
   NSGraphicsContext *context=[NSGraphicsContext graphicsContextWithGraphicsPort:cgContext flipped:NO];
   
   [NSGraphicsContext saveGraphicsState];
   [NSGraphicsContext setCurrentContext:context];
   [image drawInRect:NSMakeRect(0,0,size.width,size.height) fromRect:NSZeroRect operation:NSCompositeCopy fraction:1.0];
   [NSGraphicsContext restoreGraphicsState];
}

static void releasePatternInfo(void *info){
   [(NSImage *)info release];
}

+(NSColor *)colorWithPatternImage:(NSImage *)image {
   NSSize       size=[image size];
   CGPatternCallbacks callbacks={0,drawPattern,releasePatternInfo};
   [image retain];
   CGPatternRef    pattern=CGPatternCreate(image,CGRectMake(0,0,size.width,size.height),CGAffineTransformIdentity,size.width,size.height,kCGPatternTilingNoDistortion,YES,&callbacks);
   CGColorSpaceRef colorSpace=CGColorSpaceCreateDeviceRGB();
   CGFloat         components[4]={1,1,1,1};
   CGColorRef      cgColor=CGColorCreateWithPattern(colorSpace,pattern,components);
   
   NSColor *result=[[[NSColor_CGColor alloc] initWithColorRef:cgColor spaceName:NSPatternColorSpace] autorelease];
   
   CGColorRelease(cgColor);
   CGColorSpaceRelease(colorSpace);
   CGPatternRelease(pattern);
   
   return result;
}

-(NSString *)colorSpaceName {
   NSInvalidAbstractInvocation();
   return nil;
}

-(NSInteger)numberOfComponents {
   NSInvalidAbstractInvocation();
   return 0;
}

-(void)getComponents:(CGFloat *)components {
   NSInvalidAbstractInvocation();
}

// the CGColor behind this color, valid while the color lives. Others convert through device RGB
-(CGColorRef)CGColor {
   NSColor *color=self;

   if(![color respondsToSelector:@selector(CGColorRef)])
      color=[self colorUsingColorSpaceName:NSDeviceRGBColorSpace];
   if(![color respondsToSelector:@selector(CGColorRef)])
      return NULL;
   return [(NSColor_CGColor *)color CGColorRef];
}

+(NSColor *)colorWithCGColor:(CGColorRef)cgColor {
   if(cgColor==NULL)
      return nil;
   return [NSColor_CGColor colorWithColorRef:cgColor spaceName:NSDeviceRGBColorSpace];
}

-(void)getWhite:(CGFloat *)white alpha:(CGFloat *)alpha {
    NSInvalidAbstractInvocation();
}

-(void)getRed:(CGFloat *)red green:(CGFloat *)green blue:(CGFloat *)blue alpha:(CGFloat *)alpha {
   NSInvalidAbstractInvocation();
}

-(void)getHue:(CGFloat *)hue saturation:(CGFloat *)saturation brightness:(CGFloat *)brightness alpha:(CGFloat *)alpha {
   NSInvalidAbstractInvocation();
}

-(void)getCyan:(CGFloat *)cyan magenta:(CGFloat *)magenta yellow:(CGFloat *)yellow black:(CGFloat *)black alpha:(CGFloat *)alpha {
    NSInvalidAbstractInvocation();
}

-(CGFloat)whiteComponent {
    CGFloat white;

    [self getWhite:&white alpha:NULL];
    return white;
}

-(CGFloat)redComponent {
   CGFloat red;

   [self getRed:&red green:NULL blue:NULL alpha:NULL];

   return red;
}

-(CGFloat)greenComponent {
   CGFloat green;

   [self getRed:NULL green:&green blue:NULL alpha:NULL];

   return green;
}

-(CGFloat)blueComponent {
   CGFloat blue;

   [self getRed:NULL green:NULL blue:&blue alpha:NULL];

   return blue;
}

-(CGFloat)hueComponent {
   CGFloat hue;

   [self getHue:&hue saturation:NULL brightness:NULL alpha:NULL];

   return hue;
}

-(CGFloat)saturationComponent {
   CGFloat saturation;

   [self getHue:NULL saturation:&saturation brightness:NULL alpha:NULL];

   return saturation;
}

-(CGFloat)brightnessComponent {
   CGFloat brightness;

   [self getHue:NULL saturation:NULL brightness:&brightness alpha:NULL];

   return brightness;
}

-(CGFloat)cyanComponent {
    CGFloat cyan;

    [self getCyan:&cyan magenta:NULL yellow:NULL black:NULL alpha:NULL];
    return cyan;
}

-(CGFloat)magentaComponent {
    CGFloat magenta;

    [self getCyan:NULL magenta:&magenta yellow:NULL black:NULL alpha:NULL];
    return magenta;
}

-(CGFloat)yellowComponent {
    CGFloat yellow;

    [self getCyan:NULL magenta:NULL yellow:&yellow black:NULL alpha:NULL];
    return yellow;
}

-(CGFloat)blackComponent {
    CGFloat black;

    [self getCyan:NULL magenta:NULL yellow:NULL black:&black alpha:NULL];
    return black;
}

-(CGFloat)alphaComponent {
    return 1.0;
}

-(NSColor *)colorWithAlphaComponent:(CGFloat)alpha {
   if (alpha >= 1.0)
    return self;

   /* Returning nil for any translucency made every alpha-blended colour nil,
    * and -set on nil silently keeps the previous colour. Convert instead. */
   NSColor *rgb = [self colorUsingColorSpaceName:NSCalibratedRGBColorSpace];

   if(rgb == nil || rgb == self)
    return self;

   return [NSColor colorWithCalibratedRed:[rgb redComponent]
                                    green:[rgb greenComponent]
                                     blue:[rgb blueComponent]
                                    alpha:alpha];
}

/* Cocoa blends toward white (highlight) or black (shadow) by the given
 * fraction, keeping alpha. Their absence left callers with a nil colour, and
 * -set on nil silently leaves the previous colour in place. */
-(NSColor *)highlightWithLevel:(CGFloat)level {
   if(level <= 0.0)
    return self;
   if(level > 1.0)
    level = 1.0;

   NSColor *rgb = [self colorUsingColorSpaceName:NSCalibratedRGBColorSpace];

   if(rgb == nil)
    rgb = self;

   CGFloat r = [rgb redComponent], g = [rgb greenComponent];
   CGFloat b = [rgb blueComponent], a = [rgb alphaComponent];

   return [NSColor colorWithCalibratedRed:r + (1.0 - r) * level
                                    green:g + (1.0 - g) * level
                                     blue:b + (1.0 - b) * level
                                    alpha:a];
}

-(NSColor *)shadowWithLevel:(CGFloat)level {
   if(level <= 0.0)
    return self;
   if(level > 1.0)
    level = 1.0;

   NSColor *rgb = [self colorUsingColorSpaceName:NSCalibratedRGBColorSpace];

   if(rgb == nil)
    rgb = self;

   CGFloat scale = 1.0 - level;

   return [NSColor colorWithCalibratedRed:[rgb redComponent] * scale
                                    green:[rgb greenComponent] * scale
                                     blue:[rgb blueComponent] * scale
                                    alpha:[rgb alphaComponent]];
}

// catalog and pattern colors say so by their space name, the rest have components
-(NSColorType)type {
   NSString *name=[self colorSpaceName];

   if([name isEqualToString:NSNamedColorSpace])
    return NSColorTypeCatalog;
   if([name isEqualToString:NSPatternColorSpace])
    return NSColorTypePattern;
   return NSColorTypeComponentBased;
}

-(NSColor *)colorUsingType:(NSColorType)type {
   if([self type]==type)
    return self;
   if(type==NSColorTypeComponentBased && [self type]==NSColorTypeCatalog)
    return [self colorUsingColorSpaceName:NSCalibratedRGBColorSpace];
   return nil;
}

-(NSColor *)colorUsingColorSpaceName:(NSString *)colorSpace {
    return [self colorUsingColorSpaceName:colorSpace device:nil];
}

-(NSColor *)colorUsingColorSpaceName:(NSString *)colorSpace device:(NSDictionary *)device {
   if([[self colorSpaceName] isEqualToString:colorSpace])
    return self;

   //NSLog(@"Warning, ignoring differences between color space %@ and %@", colorSpace, [self colorSpaceName]);
   return self;
}

// the named space of the same model does the conversion, device spaces have no CG name
static NSString *colorSpaceNameForSpace(NSColorSpace *space) {
   BOOL device=CGColorSpaceGetName([space CGColorSpace])==NULL;

   switch([space colorSpaceModel]){
    case NSColorSpaceModelRGB: return device ? NSDeviceRGBColorSpace : NSCalibratedRGBColorSpace;
    case NSColorSpaceModelGray: return device ? NSDeviceWhiteColorSpace : NSCalibratedWhiteColorSpace;
    case NSColorSpaceModelCMYK: return NSDeviceCMYKColorSpace;
    default: return nil;
   }
}

-(NSColor *)colorUsingColorSpace:(NSColorSpace *)space {
   NSString *name=colorSpaceNameForSpace(space);

   return name==nil ? nil : [self colorUsingColorSpaceName:name device:nil];
}

-(NSColorSpace *)colorSpace {
   NSString *name=[self colorSpaceName];

   if([name isEqualToString:NSDeviceRGBColorSpace])
    return [NSColorSpace deviceRGBColorSpace];
   if([name isEqualToString:NSCalibratedWhiteColorSpace])
    return [NSColorSpace genericGamma22GrayColorSpace];
   if([name isEqualToString:NSDeviceWhiteColorSpace])
    return [NSColorSpace deviceGrayColorSpace];
   if([name isEqualToString:NSDeviceCMYKColorSpace])
    return [NSColorSpace deviceCMYKColorSpace];
   return [NSColorSpace sRGBColorSpace];
}

-(NSColor *)blendedColorWithFraction:(CGFloat)fraction ofColor:(NSColor *)color {
   NSColor *primary=[color colorUsingColorSpaceName:NSCalibratedRGBColorSpace];
   NSColor *secondary=[self colorUsingColorSpaceName:NSCalibratedRGBColorSpace];

   if(primary==nil || secondary==nil)
    return nil;
   else {
    CGFloat pr,pg,pb,pa;
    CGFloat sr,sg,sb,sa;
    CGFloat rr,rg,rb,ra;

    [primary getRed:&pr green:&pg blue:&pb alpha:&pa];
    [secondary getRed:&sr green:&sg blue:&sb alpha:&sa];

    rr=pr*fraction+sr*(1-fraction);
    rg=pg*fraction+sg*(1-fraction);
    rb=pb*fraction+sb*(1-fraction);
    ra=pa*fraction+sa*(1-fraction);

    return [NSColor colorWithCalibratedRed:rr green:rg blue:rb alpha:ra];
   }
}

-(void)set {
    [self setStroke];
    [self setFill];
}

-(void)setFill {
    NSInvalidAbstractInvocation();
}

-(void)setStroke {
    NSInvalidAbstractInvocation();
}

-(void)drawSwatchInRect:(NSRect)rect {
    // Draw some B&W triangle background so we can see the color alpha component
    [[NSColor whiteColor] setFill];
    NSRectFill(rect);
    [[NSColor blackColor] setFill];
    NSBezierPath *path = [NSBezierPath bezierPath];
    [path moveToPoint:NSMakePoint(NSMinX(rect), NSMaxY(rect))];
    [path lineToPoint:NSMakePoint(NSMaxX(rect), NSMaxY(rect))];
    [path lineToPoint:NSMakePoint(NSMinX(rect), NSMinY(rect))];
    [path closePath];
    [path fill];

    [self setFill];
    NSRectFillUsingOperation(rect, NSCompositeSourceOver);
}

-(void)writeToPasteboard:(NSPasteboard *)pasteboard {
   NSData *data=[NSKeyedArchiver archivedDataWithRootObject:self];

   [pasteboard setData:data forType:NSColorPboardType];
}


+ (NSUInteger)currentControlTint {
    return 1; // NSBlueControlTint
}

+ (NSColor *)colorForControlTint:(NSUInteger)controlTint {
    (void)controlTint;
    return [self selectedControlColor];
}

@end
