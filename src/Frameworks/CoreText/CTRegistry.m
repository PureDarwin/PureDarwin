// CTRegistry.m - type IDs, shared FreeType faces and the registry of installed fonts
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#import "CTInternal.h"
#import <CoreFoundation/CFRuntime.h>
#include <fontconfig/fontconfig.h>
#include FT_SFNT_NAMES_H
#include FT_TRUETYPE_IDS_H
#include FT_TRUETYPE_TABLES_H
#include <hb-ft.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <sys/stat.h>
#include <fontconfig/fcfreetype.h>

CFTypeID CTRegisterTypeID(const char *name) {
    // CF keeps the class pointer, so each one lives as long as the process
    CFRuntimeClass *cls = calloc(1, sizeof(CFRuntimeClass));

    cls->version = 0;
    cls->className = strdup(name);
    return _CFRuntimeRegisterClass(cls);
}

FT_Library CTFreeTypeLibrary(void) {
    static FT_Library library;
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        if (FT_Init_FreeType(&library) != 0)
            library = NULL;
    });
    return library;
}

// FreeType library calls that create or free faces must not overlap
static pthread_mutex_t libraryLock = PTHREAD_MUTEX_INITIALIZER;

// the data behind each memory font path, kept for the life of the process like the faces made from it
static CFMutableDictionaryRef memoryFonts;
static pthread_mutex_t memoryFontsLock = PTHREAD_MUTEX_INITIALIZER;

char *CTMemoryFontAdd(CFDataRef data) {
    static unsigned long next;
    // a real copy: CFDataCreateCopy can hand back the caller's own object, whose bytes the app may free later
    CFDataRef copy = CFDataCreate(NULL, CFDataGetBytePtr(data), CFDataGetLength(data));
    char *path = NULL;
    CFStringRef key;

    pthread_mutex_lock(&memoryFontsLock);
    if (memoryFonts == NULL)
        memoryFonts = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    asprintf(&path, CT_MEMORY_FONT_PREFIX "%lu.font", ++next);
    key = CFStringCreateWithCString(NULL, path, kCFStringEncodingUTF8);
    CFDictionarySetValue(memoryFonts, key, copy);
    pthread_mutex_unlock(&memoryFontsLock);
    CFRelease(key);
    CFRelease(copy);
    return path;
}

CFDataRef CTMemoryFontGetData(const char *path) {
    CFDataRef data = NULL;
    CFStringRef key;

    if (strncmp(path, CT_MEMORY_FONT_PREFIX, sizeof(CT_MEMORY_FONT_PREFIX) - 1) != 0)
        return NULL;
    key = CFStringCreateWithCString(NULL, path, kCFStringEncodingUTF8);
    pthread_mutex_lock(&memoryFontsLock);
    if (memoryFonts != NULL && key != NULL)
        data = CFDictionaryGetValue(memoryFonts, key);
    pthread_mutex_unlock(&memoryFontsLock);
    if (key) CFRelease(key);
    return data;
}

bool CTFontPathExists(const char *path) {
    struct stat st;

    return CTMemoryFontGetData(path) != NULL || stat(path, &st) == 0;
}

FT_Error CTOpenFTFace(const char *path, long index, FT_Face *face) {
    CFDataRef data = CTMemoryFontGetData(path);

    if (data != NULL)
        return FT_New_Memory_Face(CTFreeTypeLibrary(), CFDataGetBytePtr(data), CFDataGetLength(data), index, face);
    return FT_New_Face(CTFreeTypeLibrary(), path, index, face);
}

// fontconfig reads application fonts from files, a memory font's faces are queried and added by hand
static bool addAppFont(FcConfig *cfg, const char *path) {
    FcFontSet *set;
    FT_Face ft;
    long faces;
    bool ok = false;

    if (CTMemoryFontGetData(path) == NULL)
        return FcConfigAppFontAddFile(cfg, (const FcChar8 *)path) == FcTrue;
    set = FcConfigGetFonts(cfg, FcSetApplication);
    if (set == NULL) {
        // adding a file makes the application set even when the file is missing, this one always is. Not a
        // folder: fontconfig would scan it and try to write a cache for it, which fails in a sandbox
        FcConfigAppFontAddFile(cfg, (const FcChar8 *)CT_MEMORY_FONT_PREFIX);
        set = FcConfigGetFonts(cfg, FcSetApplication);
    }
    if (set == NULL || CTOpenFTFace(path, -1, &ft) != 0)
        return false;
    faces = ft->num_faces;
    FT_Done_Face(ft);
    for (long i = 0; i < faces; i++) {
        FcPattern *pattern;

        if (CTOpenFTFace(path, i, &ft) != 0)
            continue;
        pattern = FcFreeTypeQueryFace(ft, (const FcChar8 *)path, (unsigned int)i, NULL);
        FT_Done_Face(ft);
        if (pattern != NULL && FcFontSetAdd(set, pattern))
            ok = true;
        else if (pattern != NULL)
            FcPatternDestroy(pattern);
    }
    return ok;
}

static CFStringRef copyFTString(const char *s) {
    return s ? CFStringCreateWithCString(NULL, s, kCFStringEncodingUTF8) : NULL;
}

static CTFace *faceFromFT(FT_Face ft, const char *path, long index) {
    CTFace *face = calloc(1, sizeof(CTFace));
    pthread_mutexattr_t attr;

    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&face->lock, &attr);
    pthread_mutexattr_destroy(&attr);
    face->refs = 1;
    face->ft = ft;
    face->path = path ? strdup(path) : NULL;
    face->index = index;
    face->unitsPerEm = ft->units_per_EM ? ft->units_per_EM : 1000;
    FT_Select_Charmap(ft, FT_ENCODING_UNICODE);
    face->hb = hb_ft_face_create_referenced(ft);
    face->postScriptName = copyFTString(FT_Get_Postscript_Name(ft));
    face->familyName = CTFaceCopyName(face, 16);
    if (face->familyName == NULL)
        face->familyName = copyFTString(ft->family_name);
    face->styleName = CTFaceCopyName(face, 17);
    if (face->styleName == NULL)
        face->styleName = copyFTString(ft->style_name);
    face->fullName = CTFaceCopyName(face, TT_NAME_ID_FULL_NAME);
    if (face->fullName == NULL && face->familyName)
        face->fullName = CFRetain(face->familyName);
    if (face->postScriptName == NULL && face->fullName)
        face->postScriptName = CFRetain(face->fullName);
    return face;
}

// faces are cached by file and index for the life of the process
static CFMutableDictionaryRef faceCache;
static pthread_mutex_t faceCacheLock = PTHREAD_MUTEX_INITIALIZER;

CTFace *CTFaceCreateWithPath(const char *path, long index) {
    FT_Face ft = NULL;
    CTFace *face;
    CFStringRef key;

    if (path == NULL || CTFreeTypeLibrary() == NULL)
        return NULL;
    key = CFStringCreateWithFormat(NULL, NULL, CFSTR("%s#%ld"), path, index);
    pthread_mutex_lock(&faceCacheLock);
    if (faceCache == NULL)
        faceCache = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, NULL);
    face = (CTFace *)CFDictionaryGetValue(faceCache, key);
    if (face != NULL) {
        CTFaceRetain(face);
        pthread_mutex_unlock(&faceCacheLock);
        CFRelease(key);
        return face;
    }
    pthread_mutex_lock(&libraryLock);
    if (CTOpenFTFace(path, index, &ft) != 0)
        ft = NULL;
    pthread_mutex_unlock(&libraryLock);
    if (ft == NULL) {
        pthread_mutex_unlock(&faceCacheLock);
        CFRelease(key);
        return NULL;
    }
    face = faceFromFT(ft, path, index);
    // the cache holds its own reference
    CTFaceRetain(face);
    CFDictionarySetValue(faceCache, key, face);
    pthread_mutex_unlock(&faceCacheLock);
    CFRelease(key);
    return face;
}

CTFace *CTFaceCreateWithFTFace(FT_Face ft) {
    const char *path = NULL;

    if (ft == NULL)
        return NULL;
    // a face opened from a file is reopened in our own library, memory faces are shared
    if (ft->stream != NULL && ft->stream->pathname.pointer != NULL)
        path = ft->stream->pathname.pointer;
    if (path != NULL) {
        CTFace *face = CTFaceCreateWithPath(path, ft->face_index);

        if (face != NULL)
            return face;
    }
    FT_Reference_Face(ft);
    return faceFromFT(ft, NULL, ft->face_index);
}

CTFace *CTFaceRetain(CTFace *face) {
    if (face != NULL)
        __atomic_add_fetch(&face->refs, 1, __ATOMIC_RELAXED);
    return face;
}

void CTFaceRelease(CTFace *face) {
    if (face == NULL || __atomic_sub_fetch(&face->refs, 1, __ATOMIC_ACQ_REL) != 0)
        return;
    hb_face_destroy(face->hb);
    pthread_mutex_lock(&libraryLock);
    FT_Done_Face(face->ft);
    pthread_mutex_unlock(&libraryLock);
    if (face->postScriptName) CFRelease(face->postScriptName);
    if (face->familyName) CFRelease(face->familyName);
    if (face->styleName) CFRelease(face->styleName);
    if (face->fullName) CFRelease(face->fullName);
    pthread_mutex_destroy(&face->lock);
    free(face->path);
    free(face);
}

// the English name with the given ID, Windows Unicode names first, then Mac Roman ones
CFStringRef CTFaceCopyName(CTFace *face, int nameID) {
    FT_UInt count;
    int best = -1, bestScore = 0;
    FT_SfntName name;
    CFStringRef result = NULL;

    pthread_mutex_lock(&face->lock);
    count = FT_Get_Sfnt_Name_Count(face->ft);
    for (FT_UInt i = 0; i < count; i++) {
        int score = 0;

        if (FT_Get_Sfnt_Name(face->ft, i, &name) != 0 || name.name_id != nameID)
            continue;
        if (name.platform_id == TT_PLATFORM_MICROSOFT && name.language_id == TT_MS_LANGID_ENGLISH_UNITED_STATES)
            score = 4;
        else if (name.platform_id == TT_PLATFORM_MICROSOFT)
            score = 3;
        else if (name.platform_id == TT_PLATFORM_MACINTOSH && name.encoding_id == TT_MAC_ID_ROMAN && name.language_id == 0)
            score = 2;
        else if (name.platform_id == TT_PLATFORM_APPLE_UNICODE)
            score = 1;
        if (score > bestScore) {
            bestScore = score;
            best = i;
        }
    }
    if (best >= 0 && FT_Get_Sfnt_Name(face->ft, best, &name) == 0) {
        if (name.platform_id == TT_PLATFORM_MACINTOSH)
            result = CFStringCreateWithBytes(NULL, name.string, name.string_len, kCFStringEncodingMacRoman, false);
        else
            result = CFStringCreateWithBytes(NULL, name.string, name.string_len, kCFStringEncodingUTF16BE, false);
    }
    pthread_mutex_unlock(&face->lock);
    return result;
}

// OS/2 weight classes to CoreText's weights, interpolated between the standard ones
CGFloat CTWeightFromOS2Class(int weightClass) {
    static const int classes[] = { 100, 200, 300, 400, 500, 600, 700, 800, 900 };
    static const CGFloat weights[] = { -0.8, -0.6, -0.4, 0.0, 0.23, 0.3, 0.4, 0.56, 0.62 };

    if (weightClass <= 100)
        return weights[0];
    if (weightClass >= 900)
        return weights[8];
    for (int i = 0; i < 8; i++) {
        if (weightClass <= classes[i + 1]) {
            CGFloat t = (CGFloat)(weightClass - classes[i]) / (classes[i + 1] - classes[i]);

            return weights[i] + t * (weights[i + 1] - weights[i]);
        }
    }
    return 0;
}

CFDictionaryRef CTCopyTraitsDictionary(uint32_t symbolic, CGFloat weight, CGFloat width, CGFloat slant) {
    CFNumberRef numbers[4];
    const void *keys[4] = { kCTFontSymbolicTrait, kCTFontWeightTrait, kCTFontWidthTrait, kCTFontSlantTrait };
    CFDictionaryRef dict;

    numbers[0] = CFNumberCreate(NULL, kCFNumberSInt32Type, &symbolic);
    numbers[1] = CFNumberCreate(NULL, kCFNumberCGFloatType, &weight);
    numbers[2] = CFNumberCreate(NULL, kCFNumberCGFloatType, &width);
    numbers[3] = CFNumberCreate(NULL, kCFNumberCGFloatType, &slant);
    dict = CFDictionaryCreate(NULL, keys, (const void **)numbers, 4, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    for (int i = 0; i < 4; i++)
        CFRelease(numbers[i]);
    return dict;
}

// the registry: every face fontconfig knows plus the font folders a Mac has
static pthread_mutex_t registryLock;
static pthread_once_t registryLockOnce = PTHREAD_ONCE_INIT;
static FcConfig *registryConfig;
static CTFontRecord *records;
static CFIndex recordCount;
// the installed faces, the stand-in faces after them carry the macOS family names
static CFIndex listedCount;
static bool registryBuilt;
static CFMutableDictionaryRef fallbackCache;

static void initRegistryLock(void) {
    pthread_mutexattr_t attr;

    pthread_mutexattr_init(&attr);
    pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&registryLock, &attr);
    pthread_mutexattr_destroy(&attr);
}

void CTRegistryLock(void) {
    pthread_once(&registryLockOnce, initRegistryLock);
    pthread_mutex_lock(&registryLock);
}

void CTRegistryUnlock(void) {
    pthread_mutex_unlock(&registryLock);
}

static FcConfig *config(void) {
    if (registryConfig == NULL) {
        const char *dirs[] = { "/System/Library/Fonts", "/Library/Fonts" };
        const char *home = getenv("HOME");

        registryConfig = FcInitLoadConfigAndFonts();
        if (registryConfig == NULL)
            registryConfig = FcConfigCreate();
        struct stat st;

        // only folders that exist: fontconfig writes a cache even for a missing one
        for (int i = 0; i < 2; i++)
            if (stat(dirs[i], &st) == 0)
                FcConfigAppFontAddDir(registryConfig, (const FcChar8 *)dirs[i]);
        if (home != NULL) {
            char user[1024];

            snprintf(user, sizeof(user), "%s/Library/Fonts", home);
            if (stat(user, &st) == 0)
                FcConfigAppFontAddDir(registryConfig, (const FcChar8 *)user);
        }
    }
    return registryConfig;
}

static CFStringRef copyFcString(FcPattern *p, const char *object) {
    FcChar8 *s = NULL;

    if (FcPatternGetString(p, object, 0, &s) != FcResultMatch || s == NULL)
        return NULL;
    return CFStringCreateWithCString(NULL, (const char *)s, kCFStringEncodingUTF8);
}

// records handed out stay valid, so a rebuild abandons the old array instead of freeing it
static bool equalCaseless(CFStringRef a, CFStringRef b);

static void freeRecords(void) {
    records = NULL;
    recordCount = 0;
    listedCount = 0;
}

static int compareRecords(const void *a, const void *b) {
    const CTFontRecord *x = a, *y = b;
    CFComparisonResult c = CFStringCompare(x->familyName ?: CFSTR(""), y->familyName ?: CFSTR(""), kCFCompareCaseInsensitive);

    if (c != kCFCompareEqualTo)
        return (int)c;
    if (x->weight != y->weight)
        return x->weight < y->weight ? -1 : 1;
    if (x->slant != y->slant)
        return x->slant < y->slant ? -1 : 1;
    return CFStringCompare(x->postScriptName ?: CFSTR(""), y->postScriptName ?: CFSTR(""), 0);
}

// macOS family names an application may ask for, each answered by a metric-compatible free family
// listings show the free family only
// the PostScript and style names are the ones macOS gives the faces
static const struct {
    const char *family, *standIn;
    struct { const char *postScript, *style; int bold, italic; } face[4];
} standIns[] = {
    { "Helvetica", "Liberation Sans", { { "Helvetica", "Regular", 0, 0 }, { "Helvetica-Bold", "Bold", 1, 0 },
        { "Helvetica-Oblique", "Oblique", 0, 1 }, { "Helvetica-BoldOblique", "Bold Oblique", 1, 1 } } },
    { "Helvetica Neue", "Liberation Sans", { { "HelveticaNeue", "Regular", 0, 0 }, { "HelveticaNeue-Bold", "Bold", 1, 0 },
        { "HelveticaNeue-Italic", "Italic", 0, 1 }, { "HelveticaNeue-BoldItalic", "Bold Italic", 1, 1 } } },
    { "Arial", "Liberation Sans", { { "ArialMT", "Regular", 0, 0 }, { "Arial-BoldMT", "Bold", 1, 0 },
        { "Arial-ItalicMT", "Italic", 0, 1 }, { "Arial-BoldItalicMT", "Bold Italic", 1, 1 } } },
    { "Times", "TeX Gyre Termes", { { "Times-Roman", "Roman", 0, 0 }, { "Times-Bold", "Bold", 1, 0 },
        { "Times-Italic", "Italic", 0, 1 }, { "Times-BoldItalic", "Bold Italic", 1, 1 } } },
    { "Times New Roman", "Liberation Serif", { { "TimesNewRomanPSMT", "Regular", 0, 0 }, { "TimesNewRomanPS-BoldMT", "Bold", 1, 0 },
        { "TimesNewRomanPS-ItalicMT", "Italic", 0, 1 }, { "TimesNewRomanPS-BoldItalicMT", "Bold Italic", 1, 1 } } },
    { "Courier", "Courier Prime", { { "Courier", "Regular", 0, 0 }, { "Courier-Bold", "Bold", 1, 0 },
        { "Courier-Oblique", "Oblique", 0, 1 }, { "Courier-BoldOblique", "Bold Oblique", 1, 1 } } },
    { "Courier New", "Liberation Mono", { { "CourierNewPSMT", "Regular", 0, 0 }, { "CourierNewPS-BoldMT", "Bold", 1, 0 },
        { "CourierNewPS-ItalicMT", "Italic", 0, 1 }, { "CourierNewPS-BoldItalicMT", "Bold Italic", 1, 1 } } },
    { "Menlo", "DejaVu Sans Mono", { { "Menlo-Regular", "Regular", 0, 0 }, { "Menlo-Bold", "Bold", 1, 0 },
        { "Menlo-Italic", "Italic", 0, 1 }, { "Menlo-BoldItalic", "Bold Italic", 1, 1 } } },
    { "Monaco", "DejaVu Sans Mono", { { "Monaco", "Regular", 0, 0 } } },
    { "Lucida Grande", "Inter", { { "LucidaGrande", "Regular", 0, 0 }, { "LucidaGrande-Bold", "Bold", 1, 0 } } },
    { "Geneva", "DejaVu Sans", { { "Geneva", "Regular", 0, 0 } } },
    { "Verdana", "DejaVu Sans", { { "Verdana", "Regular", 0, 0 }, { "Verdana-Bold", "Bold", 1, 0 },
        { "Verdana-Italic", "Italic", 0, 1 }, { "Verdana-BoldItalic", "Bold Italic", 1, 1 } } },
    { "Georgia", "DejaVu Serif", { { "Georgia", "Regular", 0, 0 }, { "Georgia-Bold", "Bold", 1, 0 },
        { "Georgia-Italic", "Italic", 0, 1 }, { "Georgia-BoldItalic", "Bold Italic", 1, 1 } } },
};

// the plain upright face of a family, or its bold or italic one, nothing condensed or expanded
static const CTFontRecord *standInSource(const char *family, int bold, int italic) {
    const CTFontRecord *best = NULL;
    double bestScore = 1e9;
    CFStringRef name = CFStringCreateWithCString(NULL, family, kCFStringEncodingUTF8);

    for (CFIndex i = 0; i < recordCount; i++) {
        const CTFontRecord *r = &records[i];
        double score;

        if (!equalCaseless(r->familyName, name) || (r->symbolicTraits & (kCTFontTraitCondensed | kCTFontTraitExpanded)))
            continue;
        score = fabs(r->weight - (bold ? 0.4 : 0.0)) + ((r->symbolicTraits & kCTFontTraitItalic) != 0 ? !italic : italic) * 2;
        if (score < bestScore) {
            bestScore = score;
            best = r;
        }
    }
    CFRelease(name);
    return best;
}

// appended after the sorted faces so a lookup by file still finds the installed name first
static void addStandInFamilies(void) {
    for (size_t f = 0; f < sizeof(standIns) / sizeof(standIns[0]); f++) {
        CFStringRef family = CFStringCreateWithCString(NULL, standIns[f].family, kCFStringEncodingUTF8);
        bool installed = false;

        for (CFIndex i = 0; i < recordCount && !installed; i++)
            installed = equalCaseless(records[i].familyName, family);
        for (int k = 0; k < 4 && !installed && standIns[f].face[k].postScript != NULL; k++) {
            const CTFontRecord *src = standInSource(standIns[f].standIn, standIns[f].face[k].bold, standIns[f].face[k].italic);
            CTFontRecord *r;

            if (src == NULL)
                continue;
            r = &records[recordCount++];
            *r = *src;
            r->path = strdup(src->path);
            r->postScriptName = CFStringCreateWithCString(NULL, standIns[f].face[k].postScript, kCFStringEncodingUTF8);
            r->familyName = CFRetain(family);
            r->styleName = CFStringCreateWithCString(NULL, standIns[f].face[k].style, kCFStringEncodingUTF8);
            r->fullName = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@ %@"), family, r->styleName);
            r->symbolicTraits = (src->symbolicTraits & ~(kCTFontTraitBold | kCTFontTraitItalic)) |
                                (standIns[f].face[k].bold ? kCTFontTraitBold : 0) | (standIns[f].face[k].italic ? kCTFontTraitItalic : 0);
        }
        CFRelease(family);
    }
}

static void buildRegistry(void) {
    FcPattern *pattern;
    FcObjectSet *objects;
    FcFontSet *set;
    CFIndex capacity;

    if (registryBuilt)
        return;
    registryBuilt = true;
    pattern = FcPatternCreate();
    objects = FcObjectSetBuild(FC_FILE, FC_INDEX, FC_POSTSCRIPT_NAME, FC_FAMILY, FC_STYLE, FC_FULLNAME, FC_WEIGHT,
                               FC_WIDTH, FC_SLANT, FC_SPACING, FC_COLOR, FC_VARIABLE, NULL);
    set = FcFontList(config(), pattern, objects);
    FcObjectSetDestroy(objects);
    FcPatternDestroy(pattern);
    if (set == NULL)
        return;
    capacity = set->nfont;
    // room after the installed faces for the macOS family names the stand-in families answer to
    records = calloc(capacity + 96, sizeof(CTFontRecord));
    for (int i = 0; i < set->nfont; i++) {
        FcPattern *p = set->fonts[i];
        FcChar8 *file = NULL;
        int index = 0, weight = FC_WEIGHT_REGULAR, width = FC_WIDTH_NORMAL, slant = FC_SLANT_ROMAN, spacing = FC_PROPORTIONAL;
        FcBool variable = FcFalse, color = FcFalse;
        CTFontRecord *r;
        bool duplicate = false;

        if (FcPatternGetString(p, FC_FILE, 0, &file) != FcResultMatch)
            continue;
        FcPatternGetInteger(p, FC_INDEX, 0, &index);
        FcPatternGetBool(p, FC_VARIABLE, 0, &variable);
        // a variable font is listed as itself and as each named instance, the instances are the faces
        if (variable)
            continue;
        for (CFIndex j = 0; j < recordCount && !duplicate; j++)
            duplicate = records[j].index == index && strcmp(records[j].path, (const char *)file) == 0;
        if (duplicate)
            continue;
        FcPatternGetInteger(p, FC_WEIGHT, 0, &weight);
        FcPatternGetInteger(p, FC_WIDTH, 0, &width);
        FcPatternGetInteger(p, FC_SLANT, 0, &slant);
        FcPatternGetInteger(p, FC_SPACING, 0, &spacing);
        FcPatternGetBool(p, FC_COLOR, 0, &color);
        r = &records[recordCount];
        r->path = strdup((const char *)file);
        r->index = index;
        r->postScriptName = copyFcString(p, FC_POSTSCRIPT_NAME);
        r->familyName = copyFcString(p, FC_FAMILY);
        r->styleName = copyFcString(p, FC_STYLE);
        r->fullName = copyFcString(p, FC_FULLNAME);
        if (r->familyName == NULL || r->postScriptName == NULL) {
            free(r->path);
            if (r->postScriptName) CFRelease(r->postScriptName);
            if (r->familyName) CFRelease(r->familyName);
            if (r->styleName) CFRelease(r->styleName);
            if (r->fullName) CFRelease(r->fullName);
            memset(r, 0, sizeof(*r));
            continue;
        }
        if (r->fullName == NULL)
            r->fullName = CFStringCreateWithFormat(NULL, NULL, CFSTR("%@ %@"), r->familyName, r->styleName ?: CFSTR("Regular"));
        r->weight = CTWeightFromOS2Class(FcWeightToOpenType(weight));
        // fontconfig widths are percentages, 100 is normal and 50 to 200 the range
        r->width = fmax(-1.0, fmin(1.0, (width - 100) / 100.0));
        r->slant = slant == FC_SLANT_ROMAN ? 0.0 : (slant == FC_SLANT_OBLIQUE ? 0.07 : 0.06);
        if (slant != FC_SLANT_ROMAN) r->symbolicTraits |= kCTFontTraitItalic;
        if (FcWeightToOpenType(weight) >= 600) r->symbolicTraits |= kCTFontTraitBold;
        if (width < FC_WIDTH_NORMAL) r->symbolicTraits |= kCTFontTraitCondensed;
        if (width > FC_WIDTH_NORMAL) r->symbolicTraits |= kCTFontTraitExpanded;
        if (spacing == FC_MONO || spacing == FC_CHARCELL) r->symbolicTraits |= kCTFontTraitMonoSpace;
        if (color) r->symbolicTraits |= kCTFontTraitColorGlyphs;
        recordCount++;
    }
    FcFontSetDestroy(set);
    qsort(records, recordCount, sizeof(CTFontRecord), compareRecords);
    listedCount = recordCount;
    addStandInFamilies();
}

// listings carry the stand-in families too, as macOS has them installed, Java's AWT looks for Lucida Grande
static CFIndex CTRegistryCountUnlocked(void) {
    buildRegistry();
    return recordCount;
}

static const CTFontRecord *CTRegistryRecordAtIndexUnlocked(CFIndex index) {
    buildRegistry();
    return index >= 0 && index < recordCount ? &records[index] : NULL;
}

static const CTFontRecord *CTRegistryRecordForPostScriptNameUnlocked(CFStringRef name) {
    buildRegistry();
    if (name == NULL)
        return NULL;
    for (CFIndex i = 0; i < recordCount; i++) {
        if (CFEqual(records[i].postScriptName, name))
            return &records[i];
    }
    return NULL;
}

static const CTFontRecord *CTRegistryRecordForPathUnlocked(const char *path, long index) {
    buildRegistry();
    if (path == NULL)
        return NULL;
    for (CFIndex i = 0; i < recordCount; i++) {
        if (records[i].index == index && strcmp(records[i].path, path) == 0)
            return &records[i];
    }
    return NULL;
}

static void CTRegistryInvalidateUnlocked(void) {
    freeRecords();
    registryBuilt = false;
    if (fallbackCache != NULL)
        CFDictionaryRemoveAllValues(fallbackCache);
}

static bool CTRegistryAddFileUnlocked(const char *path) {
    bool ok = addAppFont(config(), path);

    if (ok)
        CTRegistryInvalidateUnlocked();
    return ok;
}

static bool CTRegistryRemoveFileUnlocked(const char *path) {
    // a font folder can be in fontconfig's own configuration and among the application fonts, so both sets go
    // through. fontconfig can't drop one font, but the sets are plain arrays of patterns the caller may change
    const FcSetName names[] = { FcSetSystem, FcSetApplication };
    bool found = false;

    for (int s = 0; s < 2; s++) {
        FcFontSet *set = FcConfigGetFonts(config(), names[s]);
        int kept = 0;

        for (int i = 0; set != NULL && i < set->nfont; i++) {
            FcChar8 *file = NULL;

            if (FcPatternGetString(set->fonts[i], FC_FILE, 0, &file) == FcResultMatch && strcmp((const char *)file, path) == 0) {
                FcPatternDestroy(set->fonts[i]);
                found = true;
            } else {
                set->fonts[kept++] = set->fonts[i];
            }
        }
        if (set != NULL)
            set->nfont = kept;
    }
    if (found)
        CTRegistryInvalidateUnlocked();
    return found;
}

CFDictionaryRef CTRecordCopyAttributes(const CTFontRecord *record) {
    CFMutableDictionaryRef dict = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFDictionaryRef traits = CTCopyTraitsDictionary(record->symbolicTraits, record->weight, record->width, record->slant);
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)record->path, strlen(record->path), false);

    CFDictionarySetValue(dict, kCTFontNameAttribute, record->postScriptName);
    CFDictionarySetValue(dict, kCTFontFamilyNameAttribute, record->familyName);
    if (record->styleName)
        CFDictionarySetValue(dict, kCTFontStyleNameAttribute, record->styleName);
    CFDictionarySetValue(dict, kCTFontDisplayNameAttribute, record->fullName);
    CFDictionarySetValue(dict, kCTFontTraitsAttribute, traits);
    if (url != NULL) {
        CFDictionarySetValue(dict, kCTFontURLAttribute, url);
        CFRelease(url);
    }
    CFRelease(traits);
    return dict;
}

static bool equalCaseless(CFStringRef a, CFStringRef b) {
    return a != NULL && b != NULL && CFStringCompare(a, b, kCFCompareCaseInsensitive) == kCFCompareEqualTo;
}

static CGFloat numberValue(CFDictionaryRef dict, CFStringRef key, CGFloat fallback, bool *present) {
    CFNumberRef n = dict ? CFDictionaryGetValue(dict, key) : NULL;
    CGFloat v = fallback;

    if (n != NULL && CFGetTypeID(n) == CFNumberGetTypeID()) {
        CFNumberGetValue(n, kCFNumberCGFloatType, &v);
        if (present) *present = true;
    }
    return v;
}

typedef struct {
    const CTFontRecord *record;
    double score;
} Match;

static int compareMatches(const void *a, const void *b) {
    const Match *x = a, *y = b;

    if (x->score != y->score)
        return x->score < y->score ? -1 : 1;
    return x->record < y->record ? -1 : (x->record > y->record);
}

// a PostScript-style name split at the dash, its style words picked up as weight and slant
// the core macOS families map to the metric-compatible or closest free faces
static const char *const aliases[][2] = {
        { "Helvetica", "Liberation Sans" }, { "HelveticaNeue", "Liberation Sans" }, { "Helvetica Neue", "Liberation Sans" },
        { "Arial", "Liberation Sans" }, { "ArialMT", "Liberation Sans" }, { "Times", "TeX Gyre Termes" }, { "Times New Roman", "Liberation Serif" },
        { "TimesNewRomanPSMT", "Liberation Serif" }, { "Courier", "Courier Prime" }, { "Courier New", "Liberation Mono" },
        { "CourierNewPSMT", "Liberation Mono" }, { "Menlo", "DejaVu Sans Mono" }, { "Monaco", "DejaVu Sans Mono" },
        { "SF Mono", "DejaVu Sans Mono" }, { "Lucida Grande", "Inter" }, { "LucidaGrande", "Inter" }, { ".AppleSystemUIFont", "Inter" },
        { "SF Pro", "Inter" }, { "SF Pro Text", "Inter" }, { "SF NS", "Inter" }, { "system-ui", "Inter" }, { "Geneva", "DejaVu Sans" },
        { "Verdana", "DejaVu Sans" }, { "Georgia", "DejaVu Serif" }, { "Palatino", "TeX Gyre Pagella" }, { "Bookman", "TeX Gyre Bonum" },
        { "Century Schoolbook", "TeX Gyre Schola" }, { "New Century Schoolbook", "TeX Gyre Schola" },
        { "Avant Garde", "TeX Gyre Adventor" }, { "AvantGarde", "TeX Gyre Adventor" },
        { "Zapf Chancery", "TeX Gyre Chorus" }, { "ZapfChancery", "TeX Gyre Chorus" },
        { "Symbol", "DejaVu Sans" }, { "ZapfDingbats", "DejaVu Sans" }, { "Zapf Dingbats", "DejaVu Sans" },
        { "Apple Color Emoji", "Noto Emoji" }, { "AppleColorEmoji", "Noto Emoji" },
};

// the family a macOS family name stands for here, NULL when it has no alias
static CFStringRef copyAliasFamily(CFStringRef family) {
    char buffer[256];

    if (!CFStringGetCString(family, buffer, sizeof(buffer), kCFStringEncodingUTF8)) return NULL;
    for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); i++)
        if (strcasecmp(buffer, aliases[i][0]) == 0)
            return CFStringCreateWithCString(NULL, aliases[i][1], kCFStringEncodingUTF8);
    return NULL;
}

static const CTFontRecord *aliasRecordForName(CFStringRef name) {
    char buffer[256], *dash;
    FcPattern *pattern, *match;
    FcResult result;
    FcChar8 *file = NULL;
    int index = 0;
    const CTFontRecord *record = NULL;

    if (!CFStringGetCString(name, buffer, sizeof(buffer), kCFStringEncodingUTF8)) return NULL;
    dash = buffer[0] == '.' ? NULL : strchr(buffer, '-');
    if (dash) *dash++ = 0;
    pattern = FcPatternCreate();
    for (size_t i = 0; i < sizeof(aliases) / sizeof(aliases[0]); i++) {
        if (strcasecmp(buffer, aliases[i][0]) == 0) {
            FcPatternAddString(pattern, FC_FAMILY, (const FcChar8 *)aliases[i][1]);
            break;
        }
    }
    FcPatternAddString(pattern, FC_FAMILY, (const FcChar8 *)buffer);
    if (dash && (strstr(dash, "Bold") || strstr(dash, "Black") || strstr(dash, "Heavy")))
        FcPatternAddInteger(pattern, FC_WEIGHT, FC_WEIGHT_BOLD);
    if (dash && (strstr(dash, "Italic") || strstr(dash, "Oblique")))
        FcPatternAddInteger(pattern, FC_SLANT, FC_SLANT_ITALIC);
    FcConfigSubstitute(config(), pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);
    match = FcFontMatch(config(), pattern, &result);
    if (match && FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch) {
        FcPatternGetInteger(match, FC_INDEX, 0, &index);
        record = CTRegistryRecordForPathUnlocked((const char *)file, index & 0xffff);
    }
    if (match) FcPatternDestroy(match);
    FcPatternDestroy(pattern);
    return record;
}

static CFIndex CTRegistryCopyMatchesUnlocked(CFDictionaryRef attributes, const CTFontRecord ***result) {
    CFStringRef name = attributes ? CFDictionaryGetValue(attributes, kCTFontNameAttribute) : NULL;
    CFStringRef family = attributes ? CFDictionaryGetValue(attributes, kCTFontFamilyNameAttribute) : NULL;
    CFStringRef style = attributes ? CFDictionaryGetValue(attributes, kCTFontStyleNameAttribute) : NULL;
    CFStringRef display = attributes ? CFDictionaryGetValue(attributes, kCTFontDisplayNameAttribute) : NULL;
    CFURLRef url = attributes ? CFDictionaryGetValue(attributes, kCTFontURLAttribute) : NULL;
    CFDictionaryRef traits = attributes ? CFDictionaryGetValue(attributes, kCTFontTraitsAttribute) : NULL;
    bool hasWeight = false, hasWidth = false, hasSlant = false, hasSymbolic = false;
    CGFloat weight = numberValue(traits, kCTFontWeightTrait, 0, &hasWeight);
    CGFloat width = numberValue(traits, kCTFontWidthTrait, 0, &hasWidth);
    CGFloat slant = numberValue(traits, kCTFontSlantTrait, 0, &hasSlant);
    uint32_t symbolic = (uint32_t)numberValue(traits, kCTFontSymbolicTrait, 0, &hasSymbolic);
    char path[4096];
    bool hasPath = false;
    Match *matches;
    CFIndex count = 0;

    if (name != NULL && CFGetTypeID(name) != CFStringGetTypeID()) name = NULL;
    if (family != NULL && CFGetTypeID(family) != CFStringGetTypeID()) family = NULL;
    if (style != NULL && CFGetTypeID(style) != CFStringGetTypeID()) style = NULL;
    if (display != NULL && CFGetTypeID(display) != CFStringGetTypeID()) display = NULL;
    if (url != NULL && CFGetTypeID(url) == CFURLGetTypeID())
        hasPath = CFURLGetFileSystemRepresentation(url, true, (UInt8 *)path, sizeof(path));
    buildRegistry();
    // with a weight or bold asked for, a PostScript name only picks the family, as Apple matches it
    CFStringRef namedFamily = NULL;
    if ((name != NULL || hasPath) && (hasWeight || (hasSymbolic && (symbolic & kCTFontTraitBold)))) {
        const CTFontRecord *pathRec = NULL;
        if (hasPath) {
            for (CFIndex i = 0; i < recordCount; i++)
                if (strcmp(records[i].path, path) == 0) {
                    pathRec = &records[i];
                    break;
                }
        }
        bool pathMatchesTraits = pathRec != NULL &&
            (!hasWeight || fabs(pathRec->weight - weight) < 0.05) &&
            (!(hasSymbolic && (symbolic & kCTFontTraitBold)) || (pathRec->symbolicTraits & kCTFontTraitBold));
        if (!pathMatchesTraits) {
            for (CFIndex i = 0; i < recordCount; i++)
                if (hasPath ? strcmp(records[i].path, path) == 0 : CFEqual(records[i].postScriptName, name)) {
                    namedFamily = records[i].familyName;
                    break;
                }
            // a descriptor copied from a font carries its file, full name and style too, which would pin the regular face
            if (namedFamily != NULL) {
                hasPath = false;
                display = NULL;
                style = NULL;
            }
        }
    }
    matches = calloc(recordCount ? recordCount : 1, sizeof(Match));
    for (CFIndex i = 0; i < recordCount; i++) {
        const CTFontRecord *r = &records[i];
        double score = 0;

        if (hasPath && strcmp(r->path, path) != 0)
            continue;
        if (namedFamily != NULL) {
            if (!equalCaseless(r->familyName, namedFamily))
                continue;
            score -= (name != NULL && CFEqual(r->postScriptName, name)) ? 50.5 : 50;
        }
        else if (name != NULL) {
            // a name matches the PostScript name exactly, else the full name, else a family's regular face
            if (CFEqual(r->postScriptName, name))
                score -= 100;
            else if (equalCaseless(r->fullName, name))
                score -= 90;
            else if (equalCaseless(r->familyName, name))
                score -= 50 + (r->weight == 0 && r->slant == 0 ? 1 : 0);
            else
                continue;
        }
        if (family != NULL && !equalCaseless(r->familyName, family))
            continue;
        if (display != NULL && !equalCaseless(r->fullName, display))
            continue;
        if (style != NULL)
            score += equalCaseless(r->styleName, style) ? -10 : 5;
        if (hasSymbolic) {
            uint32_t wanted = symbolic & (kCTFontTraitItalic | kCTFontTraitBold | kCTFontTraitCondensed | kCTFontTraitExpanded | kCTFontTraitMonoSpace);

            if (wanted & kCTFontTraitMonoSpace && !(r->symbolicTraits & kCTFontTraitMonoSpace))
                continue;
            score += __builtin_popcount((r->symbolicTraits ^ wanted) & (kCTFontTraitItalic | kCTFontTraitBold)) * 3;
            if ((wanted & kCTFontTraitBold) == 0 && (r->symbolicTraits & kCTFontTraitBold) == 0)
                score += fabs(r->weight) * 2;
            // bold alone means the bold face, weight 0.4, ahead of a semibold or heavy one
            if ((wanted & kCTFontTraitBold) && !hasWeight)
                score += fabs(r->weight - 0.4) * 2;
        }
        if (hasWeight) score += fabs(r->weight - weight) * 4;
        if (hasWidth) score += fabs(r->width - width) * 2;
        if (hasSlant) score += fabs(r->slant - slant) * 2;
        if (!hasWeight && !hasSymbolic && name == NULL)
            score += fabs(r->weight) + r->slant;
        matches[count].record = r;
        matches[count].score = score;
        count++;
    }
    // a macOS family nobody installs, Menlo or Lucida Grande, matches as the family it stands for
    if (count == 0 && family != NULL && !hasPath) {
        CFStringRef alias = copyAliasFamily(family);

        if (alias != NULL) {
            CFMutableDictionaryRef retry = CFDictionaryCreateMutableCopy(NULL, 0, attributes);
            const CTFontRecord **found = NULL;
            CFIndex n;

            CFDictionarySetValue(retry, kCTFontFamilyNameAttribute, alias);
            CFRelease(alias);
            free(matches);
            n = CTRegistryCopyMatchesUnlocked(retry, &found);
            CFRelease(retry);
            *result = found;
            return n;
        }
    }
    // names no installed face carries go through fontconfig's aliases, the way fontconfig maps Helvetica to Liberation Sans
    if (count == 0 && name != NULL && family == NULL && !hasPath) {
        const CTFontRecord *alias = aliasRecordForName(name);

        if (alias != NULL) {
            matches[0].record = alias;
            matches[0].score = 0;
            count = 1;
        }
    }
    qsort(matches, count, sizeof(Match), compareMatches);
    *result = calloc(count ? count : 1, sizeof(CTFontRecord *));
    for (CFIndex i = 0; i < count; i++)
        (*result)[i] = matches[i].record;
    free(matches);
    return count;
}

static const CTFontRecord *CTRegistryDefaultRecordUnlocked(bool bold) {
    const CTFontRecord *r = CTRegistryRecordForPostScriptNameUnlocked(bold ? CFSTR("Inter-Bold") : CFSTR("Inter-Regular"));

    if (r == NULL)
        r = CTRegistryRecordForPostScriptNameUnlocked(bold ? CFSTR("LiberationSans-Bold") : CFSTR("LiberationSans"));
    if (r == NULL && recordCount > 0)
        r = &records[0];
    return r;
}

static const CTFontRecord *CTRegistryFallbackForCharacterUnlocked(UTF32Char c, CFStringRef language, const CTFontRecord *preferred) {
    FcPattern *pattern;
    FcCharSet *charset;
    FcResult result;
    FcFontSet *sorted;
    const CTFontRecord *found = NULL;
    CFStringRef key;

    buildRegistry();
    key = CFStringCreateWithFormat(NULL, NULL, CFSTR("%u|%@|%@"), (unsigned)c, language ?: CFSTR(""),
                                   preferred ? preferred->postScriptName : CFSTR(""));
    if (fallbackCache == NULL)
        fallbackCache = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, NULL);
    if (CFDictionaryGetValueIfPresent(fallbackCache, key, (const void **)&found)) {
        CFRelease(key);
        return found;
    }
    pattern = FcPatternCreate();
    charset = FcCharSetCreate();
    FcCharSetAddChar(charset, c);
    FcPatternAddCharSet(pattern, FC_CHARSET, charset);
    if (preferred != NULL) {
        char family[256];

        if (CFStringGetCString(preferred->familyName, family, sizeof(family), kCFStringEncodingUTF8))
            FcPatternAddString(pattern, FC_FAMILY, (const FcChar8 *)family);
        FcPatternAddInteger(pattern, FC_WEIGHT, FcWeightFromOpenType(preferred->symbolicTraits & kCTFontTraitBold ? 700 : 400));
        FcPatternAddInteger(pattern, FC_SLANT, preferred->symbolicTraits & kCTFontTraitItalic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
    }
    if (language != NULL) {
        char lang[64];

        if (CFStringGetCString(language, lang, sizeof(lang), kCFStringEncodingUTF8))
            FcPatternAddString(pattern, FC_LANG, (const FcChar8 *)lang);
    }
    FcConfigSubstitute(config(), pattern, FcMatchPattern);
    FcDefaultSubstitute(pattern);
    sorted = FcFontSort(config(), pattern, FcFalse, NULL, &result);
    if (sorted != NULL) {
        for (int i = 0; i < sorted->nfont && found == NULL; i++) {
            FcCharSet *fontSet = NULL;
            FcChar8 *file = NULL;
            int index = 0;

            if (FcPatternGetCharSet(sorted->fonts[i], FC_CHARSET, 0, &fontSet) != FcResultMatch || !FcCharSetHasChar(fontSet, c))
                continue;
            if (FcPatternGetString(sorted->fonts[i], FC_FILE, 0, &file) != FcResultMatch)
                continue;
            FcPatternGetInteger(sorted->fonts[i], FC_INDEX, 0, &index);
            found = CTRegistryRecordForPathUnlocked((const char *)file, index);
        }
        FcFontSetDestroy(sorted);
    }
    FcCharSetDestroy(charset);
    FcPatternDestroy(pattern);
    CFDictionarySetValue(fallbackCache, key, found);
    CFRelease(key);
    return found;
}

// locked entry points, the registry is shared by every thread
CFIndex CTRegistryCount(void) {
    CFIndex n;

    CTRegistryLock();
    n = CTRegistryCountUnlocked();
    CTRegistryUnlock();
    return n;
}

// whether a family is only a macOS name a free family answers for, the menus and panels a person sees leave those out
Boolean _CTFontFamilyIsStandIn(CFStringRef family) {
    Boolean standIn = false;

    if (family == NULL)
        return false;
    CTRegistryLock();
    buildRegistry();
    for (CFIndex i = 0; i < recordCount; i++) {
        if (records[i].familyName != NULL && CFStringCompare(records[i].familyName, family, 0) == kCFCompareEqualTo) {
            standIn = i >= listedCount;
            break;
        }
    }
    CTRegistryUnlock();
    return standIn;
}

const CTFontRecord *CTRegistryRecordAtIndex(CFIndex index) {
    const CTFontRecord *r;

    CTRegistryLock();
    r = CTRegistryRecordAtIndexUnlocked(index);
    CTRegistryUnlock();
    return r;
}

const CTFontRecord *CTRegistryRecordForPostScriptName(CFStringRef name) {
    const CTFontRecord *r;

    CTRegistryLock();
    r = CTRegistryRecordForPostScriptNameUnlocked(name);
    CTRegistryUnlock();
    return r;
}

const CTFontRecord *CTRegistryRecordForPath(const char *path, long index) {
    const CTFontRecord *r;

    CTRegistryLock();
    r = CTRegistryRecordForPathUnlocked(path, index);
    CTRegistryUnlock();
    return r;
}

void CTRegistryInvalidate(void) {
    CTRegistryLock();
    CTRegistryInvalidateUnlocked();
    CTRegistryUnlock();
}

bool CTRegistryAddFile(const char *path) {
    bool ok;

    CTRegistryLock();
    ok = CTRegistryAddFileUnlocked(path);
    CTRegistryUnlock();
    return ok;
}

bool CTRegistryRemoveFile(const char *path) {
    bool ok;

    CTRegistryLock();
    ok = CTRegistryRemoveFileUnlocked(path);
    CTRegistryUnlock();
    return ok;
}

CFIndex CTRegistryCopyMatches(CFDictionaryRef attributes, const CTFontRecord ***result) {
    CFIndex n;

    CTRegistryLock();
    n = CTRegistryCopyMatchesUnlocked(attributes, result);
    CTRegistryUnlock();
    return n;
}

const CTFontRecord *CTRegistryDefaultRecord(bool bold) {
    const CTFontRecord *r;

    CTRegistryLock();
    r = CTRegistryDefaultRecordUnlocked(bold);
    CTRegistryUnlock();
    return r;
}

const CTFontRecord *CTRegistryFallbackForCharacter(UTF32Char c, CFStringRef language, const CTFontRecord *preferred) {
    const CTFontRecord *r;

    CTRegistryLock();
    r = CTRegistryFallbackForCharacterUnlocked(c, language, preferred);
    CTRegistryUnlock();
    return r;
}
