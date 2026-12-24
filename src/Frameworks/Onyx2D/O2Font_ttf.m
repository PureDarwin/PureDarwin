/* Copyright (c) 2006-2009 Christopher J. W. Lloyd and the Cocotron contributors
   Copyright (c) 2026 The PureDarwin Project

Based on Cocotron's O2Font_ttf.m, changed by PureDarwin.

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Onyx2D/O2Font_ttf.h>
#import <Onyx2D/O2TTFDecoder.h>
#import <Onyx2D/O2DataProvider.h>
#import <Onyx2D/O2Font_freetype.h>

#include <fontconfig/fontconfig.h>
#include "O2NoFont.inc"


@implementation O2Font_ttf

-initWithDataProvider:(O2DataProviderRef)provider {
   O2TTFDecoderRef decoder=O2TTFDecoderCreate(provider);
   
   _nameToGlyph=O2TTFDecoderGetPostScriptNameMapTable(decoder,&_numberOfGlyphs);
   _glyphLocations=O2TTFDecoderGetGlyphLocations(decoder,_numberOfGlyphs);
   return self;
}

-(O2Glyph)glyphWithGlyphName:(NSString *)name {
   return (O2Glyph)(int)NSMapGet(_nameToGlyph,name);
}

static NSString *(*fontPathResolver)(NSString *name);

// a font library above this one (CoreText, through AppKit) that knows names fontconfig does not
void O2FontSetPathResolver(NSString *(*resolver)(NSString *name)) {
   fontPathResolver=resolver;
}

// the TrueType fallback, AppKit's FreeType fonts (O2Font_FT.m) take over wherever it is linked
__attribute__((weak)) O2FontRef O2FontCreateWithFontName_platform(NSString *name) {
#ifdef FREETYPE_PRESENT
   FcPattern *pattern=NULL;
   FcPattern *match=nil;
   FcChar8 *filename=nil;
   O2FontRef result=nil;
   NSString *path=fontPathResolver!=NULL?fontPathResolver(name):nil;

   if(path!=nil){
    O2DataProviderRef provider=O2DataProviderCreateWithFilename([path fileSystemRepresentation]);

    result=[[O2Font_freetype alloc] initWithDataProvider:provider];
    O2DataProviderRelease(provider);
    if(result!=nil)
     return result;
   }

   // a PostScript name such as DejaVuSansMono-Bold names one face, which the
   // family-style parse below would read as an unknown family and match loosely
   FcPattern *byName=FcPatternCreate();
   FcObjectSet *fileOnly=FcObjectSetBuild(FC_FILE, NULL);
   FcPatternAddString(byName, FC_POSTSCRIPT_NAME, (const FcChar8 *)[name UTF8String]);
   FcFontSet *exact=FcFontList(NULL, byName, fileOnly);
   if(exact!=NULL && exact->nfont>0)
    pattern=FcPatternDuplicate(byName);
   if(exact!=NULL)
    FcFontSetDestroy(exact);
   FcObjectSetDestroy(fileOnly);
   FcPatternDestroy(byName);

   if(pattern==NULL)
    pattern=FcNameParse((const FcChar8 *)[name UTF8String]);
   if(pattern==nil)
    return nil;

   FcConfigSubstitute(NULL,pattern,FcMatchPattern);
   FcDefaultSubstitute(pattern);

   FcResult matchResult;
   match=FcFontMatch(NULL,pattern,&matchResult);
   if(match!=nil &&
      FcPatternGetString(match,FC_FILE,0,&filename)==FcResultMatch){
    O2DataProviderRef provider=O2DataProviderCreateWithFilename((const char *)filename);

    result=[[O2Font_freetype alloc] initWithDataProvider:provider];
    O2DataProviderRelease(provider);
   }

   if(match!=nil)
    FcPatternDestroy(match);
   FcPatternDestroy(pattern);

   // callers expect some font for any name, so without a single font file they get one that draws nothing
   if(result==nil){
    static BOOL logged;
    O2DataProviderRef provider=O2DataProviderCreateWithData(NULL,noFont,sizeof(noFont),NULL);

    if(!logged)
     NSLog(@"no font could be opened, text is not drawn");
    logged=YES;
    result=[[O2Font_freetype alloc] initWithDataProvider:provider];
    O2DataProviderRelease(provider);
   }

   return result;
#else
   return nil;
#endif
}

__attribute__((weak)) O2FontRef O2FontCreateWithDataProvider_platform(O2DataProviderRef provider) {
#ifdef FREETYPE_PRESENT
   return [[O2Font_freetype alloc] initWithDataProvider:provider];
#else
   return nil;
#endif
}

@end
