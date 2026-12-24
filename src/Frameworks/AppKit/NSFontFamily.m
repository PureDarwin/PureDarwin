/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

// Original - Christopher Lloyd <cjwl@objc.net>
#import <AppKit/NSFontFamily.h>
#import <AppKit/NSFontTypeface.h>
#import <AppKit/NSFontDescriptor.h>
#import <AppKit/NSGraphicsContext.h>
#import <AppKit/NSDisplay.h>
#import <CoreText/CoreText.h>

@interface NSFontFamily ()
+(NSMutableArray *)fontFamilies;
+(void)buildFontFamilies;
+(NSFontFamily *)standInFamilyWithName:(NSString *)name;
+(NSFontFamily *)standInFamilyForTypefaceName:(NSString *)name;
+(NSFontTypeface *)_listedTypefaceWithName:(NSString *)name;
@end

@implementation NSFontFamily

+(NSMutableArray *)fontFamilies {
   static NSMutableArray *shared=nil;

   if(shared==nil) {
      shared=[NSMutableArray new];
      [self buildFontFamilies];
   }

   return shared;
}

+(NSArray *)allFontFamilyNames {
   NSMutableArray *result=[NSMutableArray new];
   NSArray        *families=[self fontFamilies];
   NSInteger             i,count=[families count];

   for(i=0;i<count;i++)
    [result addObject:[[families objectAtIndex:i] name]];

   [result sortUsingSelector:@selector(compare:)];

   return result;
}

+(void)addFontFamily:(NSFontFamily *)family {
   [[self fontFamilies] addObject:family];
}

+(void)buildFontFamilies {
   NSDisplay    *display=[NSDisplay currentDisplay];
   NSSet        *allNames=[display allFontFamilyNames];
   NSEnumerator *next=[allNames objectEnumerator];
   NSString     *name;
   NSArray      *families;
   NSInteger           i,count;

   while((name=[next nextObject])!=nil)
    [NSFontFamily addFontFamily:[[[NSFontFamily alloc] initWithName:name] autorelease]];

   families=[self fontFamilies];
   count=[families count];
   for(i=0;i<count;i++){
    NSFontFamily *family=[families objectAtIndex:i];
    NSArray      *typefaces=[display fontTypefacesForFamilyName:[family name]];

    [family addTypefaces:typefaces];
   }
}

// the names an application may ask for, Helvetica and the like, are answered by a stand-in family
// and are not listed, so they are found here and never in fontFamilies
+(NSFontFamily *)standInFamilyWithName:(NSString *)name {
   static NSMutableDictionary *cache=nil;
   NSFontFamily *family;

   if(name==nil)
    return nil;
   if(cache==nil)
    cache=[NSMutableDictionary new];
   family=[cache objectForKey:name];
   if(family==nil){
    NSArray *typefaces=[[NSDisplay currentDisplay] fontTypefacesForFamilyName:name];

    if([typefaces count]==0)
     return nil;
    family=[[[NSFontFamily alloc] initWithName:name] autorelease];
    [family addTypefaces:typefaces];
    [cache setObject:family forKey:name];
   }
   return family;
}

+(NSFontFamily *)fontFamilyWithName:(NSString *)name {
   NSArray *families=[self fontFamilies];
   NSInteger      i,count=[families count];

   for(i=0;i<count;i++){
    NSFontFamily *check=[families objectAtIndex:i];

    if([[check name] isEqualToString:name])
     return check;
   }
   return [self standInFamilyWithName:name];
}

+(NSFontFamily *)standInFamilyForTypefaceName:(NSString *)name {
   CTFontDescriptorRef descriptor=name!=nil?CTFontDescriptorCreateWithNameAndSize((CFStringRef)name,0):NULL;
   NSString *familyName=descriptor!=NULL?[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontFamilyNameAttribute) autorelease]:nil;
   NSFontFamily *family=[self standInFamilyWithName:familyName];

   if(descriptor!=NULL)
    CFRelease(descriptor);
   return [family typefaceWithName:name]!=nil?family:nil;
}

+(NSFontFamily *)fontFamilyWithTypefaceName:(NSString *)name {
   NSArray *families=[self fontFamilies];
   NSInteger      i,count=[families count];

   for(i=0;i<count;i++){
    NSFontFamily   *check=[families objectAtIndex:i];
    NSFontTypeface *typeface=[check typefaceWithName:name];

    if(typeface!=nil)
     return check;
   }

   return [self standInFamilyForTypefaceName:name];
}

+(NSFontTypeface *)fontTypefaceWithName:(NSString *)name {
   NSFontTypeface *found=[self _listedTypefaceWithName:name];

   return found!=nil?found:[[self standInFamilyForTypefaceName:name] typefaceWithName:name];
}

+(NSFontTypeface *)_listedTypefaceWithName:(NSString *)name {
   NSArray *families=[self fontFamilies];
   NSInteger      i,count=[families count];

   for(i=0;i<count;i++){
    NSFontFamily   *check=[families objectAtIndex:i];
    NSFontTypeface *typeface=[check typefaceWithName:name];

    if(typeface!=nil)
     return typeface;
   }

   return nil;
}

-initWithName:(NSString *)name {
   _name=[name copy];
   _typefaces=[NSMutableArray new];
   return self;
}

-(void)dealloc {
   [_name release];
   [_typefaces release];
   [super dealloc];
}

-(NSString *)name {
   return _name;
}

-(NSFontTypeface *)typefaceWithName:(NSString *)name {
   NSInteger i,count=[_typefaces count];

   for(i=0;i<count;i++){
    NSFontTypeface *typeface=[_typefaces objectAtIndex:i];

    if([[typeface name] isEqualToString:name])
     return typeface;
   }

   return nil;
}

-(NSFontTypeface *)typefaceWithTraits:(NSFontTraitMask)traits {
   return [self typefaceWithTraits:traits weight:(traits&NSBoldFontMask) ? NSFontWeightBold : NSFontWeightRegular];
}

// a family has many faces that are neither bold nor italic, thin to semibold, the nearest weight is the one meant
-(NSFontTypeface *)typefaceWithTraits:(NSFontTraitMask)traits weight:(CGFloat)weight {
   NSFontTypeface *best=nil;

   for(NSFontTypeface *typeface in _typefaces)
    if([typeface traits]==traits && (best==nil || fabs([typeface weight]-weight)<fabs([best weight]-weight)))
     best=typeface;
   return best;
}

-(void)addTypeface:(NSFontTypeface *)typeface {
   [_typefaces addObject:typeface];
}

-(void)addTypefaces:(NSArray *)typefaces {
   [_typefaces addObjectsFromArray:typefaces];
}

-(NSArray *)typefaces {
   return _typefaces;
}

-(NSString *)description {
   return [NSString stringWithFormat:@"<%@ 0x%x %@ %@>",[self class],self,_name,_typefaces];
}
@end
