/* Copyright (c) 2008 Johannes Fortmann
   Copyright (c) 2009 Christopher J. W. Lloyd - <cjwl@objc.net>

 Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

 The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

 THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import "O2Font_FT.h"
#import <Onyx2D/O2Font_freetype.h>
#import FT_TRUETYPE_TABLES_H
#include <stdlib.h>
#import <CoreText/CoreText.h>

/* CoreText knows the macOS names fontconfig does not, Helvetica-Bold standing on Liberation Sans Bold,
   and a face it resolves by name is the file to open. fontconfig is for when it has none */
static NSString *coreTextPath(NSString *name) {
   CTFontDescriptorRef descriptor;
   NSURL *url;

   if([name length]==0)
    return nil;
   descriptor=CTFontDescriptorCreateWithNameAndSize((CFStringRef)name,0);
   url=descriptor!=NULL?[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontURLAttribute) autorelease]:nil;
   if(descriptor!=NULL)
    CFRelease(descriptor);
   // a font made from data has no file, Onyx2D can't open it by path
   if(![url isFileURL] || [[url path] hasPrefix:@"/.CoreText/memory/"])
    return nil;
   return [url path];
}

// Onyx2D's own lookup by name, which CGFontCreateWithFontName reaches, asks CoreText first too
__attribute__((constructor)) static void registerFontPathResolver(void) {
   O2FontSetPathResolver(coreTextPath);
}

O2FontRef O2FontCreateWithFontName_platform(NSString *name) {
    O2FontRef result=[[O2Font_FT alloc] initWithFontName:name];
    return result;
}

O2FontRef O2FontCreateWithDataProvider_platform(O2DataProviderRef provider) {
#ifdef FREETYPE_PRESENT
    return [[O2Font_freetype alloc] initWithDataProvider:provider];
#else
    return nil;
#endif

}

@implementation O2Font(FreeType)

+allocWithZone:(NSZone *)zone {
   if(self==[O2Font class])
    return NSAllocateObject([O2Font_FT class],0,zone);

   return NSAllocateObject(self,0,zone);
}

@end

extern void O2GLESAtlasForgetFace(void *face) __attribute__((weak_import));

@implementation O2Font_FT

FT_Library O2FontSharedFreeTypeLibrary(){
   static FT_Library library=NULL;

   if(library==NULL){
    if(FT_Init_FreeType(&library)!=0)
     NSLog(@"FT_Init_FreeType failed");
   }

   return library;
}

FcConfig *O2FontSharedFontConfig() {
   static FcConfig *fontConfig=NULL;

   if(fontConfig==NULL){
    fontConfig=FcInitLoadConfigAndFonts();
   }

   return fontConfig;
}

+(NSString*)filenameForPattern:(NSString *)pattern {
   int i;
   FcPattern *pat=NULL;

   NSString *resolved=coreTextPath(pattern);

   if(resolved!=nil)
    return resolved;

   // a real PostScript name names exactly one face, otherwise read it as family-style
   if([pattern length]>0){
    pat=FcPatternCreate();
    FcPatternAddString(pat, FC_POSTSCRIPT_NAME, (const FcChar8 *)[pattern UTF8String]);
    FcFontSet *exact=FcFontList(O2FontSharedFontConfig(), pat, NULL);
    BOOL found=exact!=NULL && exact->nfont>0;

    if(exact!=NULL)
     FcFontSetDestroy(exact);
    if(!found){
     FcPatternDestroy(pat);
     pat=NULL;
    }
   }
   if(pat==NULL){
    pattern = [self nativeFontNameForPostscriptName:pattern];
    pat=FcNameParse((unsigned char*)[pattern UTF8String]);
   }

   FcObjectSet *props=FcObjectSetBuild(FC_FILE, FC_VARIABLE, NULL);

   FcFontSet *set = FcFontList (O2FontSharedFontConfig(), pat, props);
   NSString* ret=NULL;
   // only a file name goes back, and a variable font opened by name alone is its default
   // instance, so a static face with the same name wins (Inter-Bold would come out regular)
   for(int pass = 0; pass < 2 && !ret; pass++) {
    for(i = 0; i < set->nfont && !ret; i++) {
      FcChar8 *filename;
      FcBool variable = FcFalse;

      FcPatternGetBool(set->fonts[i], FC_VARIABLE, 0, &variable);
      if (pass == 0 && variable)
         continue;
      if (FcPatternGetString (set->fonts[i], FC_FILE, 0, &filename) == FcResultMatch) {
         ret=[NSString stringWithUTF8String:(char*)filename];
      }
    }
   }

   FcPatternDestroy(pat);
   FcObjectSetDestroy(props);
   FcFontSetDestroy(set);
   return ret;
}

-initWithFontName:(NSString *)name {
   self = [super initWithFontName:name];

   NSString *filename=[[self class] filenameForPattern:name];
   if(filename==nil) {
    filename=[[self class] filenameForPattern:@""];

    if(filename==nil) {
      filename=@"/System/Library/Fonts/Liberation/LiberationSans-Regular.ttf";
    }
   }

   FT_Error ret=FT_New_Face(O2FontSharedFreeTypeLibrary(),[filename fileSystemRepresentation],0,&_face);

   if(ret!=0) {
    NSLog(@"FT_New_Face returned %d",ret);
    [self release];
    return nil;
   }

   FT_Select_Charmap(_face, FT_ENCODING_UNICODE);
 //  FT_Set_Char_Size(_face,0,2048*64,72,72);

   if(!(_face->face_flags&FT_FACE_FLAG_SCALABLE))
    NSLog(@"FreeType font face is not scalable: %@", name);

   _unitsPerEm=(float)_face->units_per_EM;
   _ascent=_face->ascender;
   _descent=_face->descender;
   _leading=0;
   _capHeight=_face->height;
   _xHeight=_face->height;
   _italicAngle=0;
   _stemV=0;
   _bbox.origin.x=_face->bbox.xMin;
   _bbox.origin.y=_face->bbox.yMin;
   _bbox.size.width=_face->bbox.xMax-_face->bbox.xMin;
   _bbox.size.height=_face->bbox.yMax-_face->bbox.yMin;
   _numberOfGlyphs=_face->num_glyphs;
   _advances=NULL;

   return self;
}

-(void)dealloc {
   if(_face!=NULL){
    if(O2GLESAtlasForgetFace!=NULL)
     O2GLESAtlasForgetFace(_face);
    FT_Done_Face(_face);
   }
   [super dealloc];
}

-(FT_Face)face {
   return _face;
}

-(void)getGlyphsForCodePoints:(uint16_t *)codes:(O2Glyph *)glyphs:(int)length {
   for(int i=0;i<length;i++)
    glyphs[i]=FT_Get_Char_Index(_face,codes[i]);
}

-(O2Glyph)glyphWithGlyphName:(NSString *)name {
// FIXME: implement
   return 0;
}

-(void)fetchAdvances {
   O2Glyph glyph;

   FT_Set_Char_Size(_face,0,_unitsPerEm*64,72,72);

   _advances=NSZoneMalloc(NULL,sizeof(int)*_numberOfGlyphs);

   for(glyph=0;glyph<_numberOfGlyphs;glyph++){
    FT_Load_Glyph(_face, glyph, FT_LOAD_DEFAULT);

    _advances[glyph]=_face->glyph->advance.x/(float)(2<<5);
   }
}

-(NSData *)copyTableForTag:(uint32_t)tag {
   FT_ULong length=0;

   if(FT_Load_Sfnt_Table(_face,tag,0,NULL,&length)!=0 || length==0)
    return nil;

   NSMutableData *data=[[NSMutableData alloc] initWithLength:length];

   if(FT_Load_Sfnt_Table(_face,tag,0,[data mutableBytes],&length)!=0){
    [data release];
    return nil;
   }
   return data;
}

-(NSArray *)copyTableTags {
   NSMutableArray *result=[[NSMutableArray alloc] init];
   FT_ULong count=0;

   if(FT_Sfnt_Table_Info(_face,0,NULL,&count)!=0)
    return result;

   for(FT_UInt i=0;i<count;i++){
    FT_ULong tag=0,length=0;

    if(FT_Sfnt_Table_Info(_face,i,&tag,&length)==0)
     [result addObject:[NSNumber numberWithUnsignedInt:(uint32_t)tag]];
   }
   return result;
}

-(NSCharacterSet *)coveredCharacterSet {
    if(_coveredCharSet == nil) {
        NSMutableCharacterSet *set = [[NSMutableCharacterSet alloc] init];
        uint32_t code, first, last = 0, index;

        code = first = FT_Get_First_Char(_face, &index);
        while(index != 0) {
            last = code;
            code = FT_Get_Next_Char(_face, code, &index);
            if(code > (last+1)) {
                [set addCharactersInRange:NSMakeRange(first, last - first + 1)];
                first = code;
            }
        }
        if(last >= first) {
            [set addCharactersInRange:NSMakeRange(first, last - first + 1)];
        }
        _coveredCharSet = set;
    }
    return _coveredCharSet;
}

@end

@implementation O2Font(FT)

+ (NSString *)nativeFontNameForPostscriptName:(NSString *)name
{
    if([name rangeOfString:@"-"].length == NSNotFound)
        return [NSString stringWithFormat:@"%@:style=Regular", name];
    return [name stringByReplacingOccurrencesOfString:@"-" withString:@":style="];
}

+ (NSString *)postscriptNameForNativeName:(NSString *)name
{
   return [[name stringByReplacingOccurrencesOfString:@":style="
        withString:@"-"] stringByReplacingOccurrencesOfString:@"-Regular"
        withString:@""];
}

+ (NSString *)postscriptNameForDisplayName:(NSString *)name
{
   return name;
}

+ (NSString *)displayNameForPostscriptName:(NSString *)name
{
   return name;
}

// the PostScript name of the installed face fontconfig finds for one property, preferring
// the upright regular-weight member when several match (a family name matches them all)
static NSString *postscriptNameMatching(const char *property, NSString *value) {
   FcPattern *pat=FcPatternCreate();
   FcObjectSet *props=FcObjectSetBuild(FC_POSTSCRIPT_NAME, FC_WEIGHT, FC_SLANT, NULL);
   NSString *result=nil;
   int bestScore=0;

   FcPatternAddString(pat, property, (const FcChar8 *)[value UTF8String]);
   FcFontSet *set=FcFontList(O2FontSharedFontConfig(), pat, props);
   for(int i=0;set!=NULL && i<set->nfont;i++){
    FcChar8 *psName;
    int weight=FC_WEIGHT_REGULAR, slant=FC_SLANT_ROMAN;

    if(FcPatternGetString(set->fonts[i], FC_POSTSCRIPT_NAME, 0, &psName)!=FcResultMatch)
     continue;
    FcPatternGetInteger(set->fonts[i], FC_WEIGHT, 0, &weight);
    FcPatternGetInteger(set->fonts[i], FC_SLANT, 0, &slant);

    int score=1000-abs(weight-FC_WEIGHT_REGULAR)-slant;
    if(result==nil || score>bestScore){
     result=[NSString stringWithUTF8String:(char *)psName];
     bestScore=score;
    }
   }

   FcPatternDestroy(pat);
   FcObjectSetDestroy(props);
   if(set!=NULL)
    FcFontSetDestroy(set);
   return result;
}

// callers pass full and family names too, though NSFont keys everything on PostScript names
+ (NSString *)postscriptNameForFontName:(NSString *)name
{
   if(name==nil)
    return name;

   // fontconfig compares names ignoring case and blanks, so take its spelling
   NSString *result=postscriptNameMatching(FC_POSTSCRIPT_NAME, name);
   if(result==nil)
    result=postscriptNameMatching(FC_FULLNAME, name);
   if(result==nil)
    result=postscriptNameMatching(FC_FAMILY, name);
   return result!=nil ? result : name;
}

@end
