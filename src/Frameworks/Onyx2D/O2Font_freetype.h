#import <Onyx2D/O2Font.h>
#import "O2Defines_FreeType.h"

#ifdef FREETYPE_PRESENT

#include <ft2build.h>
#include FT_FREETYPE_H

@interface O2Font_freetype : O2Font {
    FT_Face _face;
    FT_Encoding _ftEncoding;
    O2Encoding *_macRomanEncoding;
    O2Encoding *_macExpertEncoding;
    O2Encoding *_winAnsiEncoding;
}

- initWithDataProvider:(O2DataProviderRef)provider;
- (FT_Face)face;

FT_Face O2FontFreeTypeFace(O2Font_freetype *self);

// FreeType faces and the library are not thread safe: apps draw text from several threads at once
void O2FreeTypeLock(void);
void O2FreeTypeUnlock(void);
void O2FreeTypeGuardEnd(int *unused);
#define O2FreeTypeGuard() int _o2FreeTypeGuard __attribute__((cleanup(O2FreeTypeGuardEnd), unused)) = (O2FreeTypeLock(), 0)

@end

#endif
