// TextEncodings.c - Text Encoding Conversion over CoreFoundation's converters, the 1904 date types, OSType strings,
// file name extensions and a CSIdentity query that finds no identities
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A TextEncoding has the same bits as a CFStringEncoding: base in the low 16, variant at 16, format at 26.
// A converter decodes its input to a CFString and encodes that, so it keeps no state between calls.

#include <CoreFoundation/CoreFoundation.h>
#include <MacTypes.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>

typedef UInt32 TextEncoding, TextEncodingBase, TextEncodingVariant, TextEncodingFormat;
typedef SInt64 LongDateTime;
typedef struct __attribute__((packed, aligned(2))) {
    UInt16 highSeconds;
    UInt32 lowSeconds;
    UInt16 fraction;
} UTCDateTime;

enum {
    paramErr = -50,
    memFullErr = -108,
    kTextUnsupportedEncodingErr = -8738,
    kTECNoConversionPathErr = -8749,
    kTECOutputBufferFullStatus = -8785,
};

// seconds from 1 January 1904 to 1 January 2001
static const double k1904To2001 = 3061152000.0;

TextEncoding CreateTextEncoding(TextEncodingBase base, TextEncodingVariant variant, TextEncodingFormat format)
{
    return (base & 0xffff) | ((variant & 0x3ff) << 16) | ((format & 0x3f) << 26);
}

TextEncodingBase GetTextEncodingBase(TextEncoding encoding) { return encoding & 0xffff; }
TextEncodingVariant GetTextEncodingVariant(TextEncoding encoding) { return (encoding >> 16) & 0x3ff; }
TextEncodingFormat GetTextEncodingFormat(TextEncoding encoding) { return (encoding >> 26) & 0x3f; }

// the classic script codes are the Mac text encoding bases of the same number
OSStatus UpgradeScriptInfoToTextEncoding(SInt16 script, SInt16 language, SInt16 region, const unsigned char *fontName,
                                         TextEncoding *encoding)
{
    if (encoding == NULL)
        return paramErr;
    *encoding = script >= 0 && script < 33 ? (TextEncoding)script : kCFStringEncodingMacRoman;
    return noErr;
}

// a Pascal string (length byte first) of the IANA name
OSStatus TECGetTextEncodingInternetName(TextEncoding encoding, unsigned char *name)
{
    CFStringRef s = CFStringConvertEncodingToIANACharSetName(encoding);
    char buf[256];
    if (name == NULL)
        return paramErr;
    if (s == NULL || !CFStringGetCString(s, buf, sizeof(buf), kCFStringEncodingASCII))
        return kTextUnsupportedEncodingErr;
    size_t n = strlen(buf) > 255 ? 255 : strlen(buf);
    name[0] = (unsigned char)n;
    memcpy(name + 1, buf, n);
    return noErr;
}

OSStatus TECGetTextEncodingFromInternetName(TextEncoding *encoding, const unsigned char *name)
{
    if (encoding == NULL || name == NULL)
        return paramErr;
    CFStringRef s = CFStringCreateWithBytes(NULL, name + 1, name[0], kCFStringEncodingASCII, false);
    CFStringEncoding e = s ? CFStringConvertIANACharSetNameToEncoding(s) : kCFStringEncodingInvalidId;
    if (s)
        CFRelease(s);
    if (e == kCFStringEncodingInvalidId)
        return kTextUnsupportedEncodingErr;
    *encoding = e;
    return noErr;
}

struct TECObject {
    TextEncoding from, to;
};
typedef struct TECObject *TECObjectRef;

OSStatus TECCreateConverter(TECObjectRef *converter, TextEncoding inputEncoding, TextEncoding outputEncoding)
{
    if (converter == NULL)
        return paramErr;
    *converter = NULL;
    if (!CFStringIsEncodingAvailable(inputEncoding) || !CFStringIsEncodingAvailable(outputEncoding))
        return kTECNoConversionPathErr;
    *converter = calloc(1, sizeof(struct TECObject));
    if (*converter == NULL)
        return memFullErr;
    (*converter)->from = inputEncoding;
    (*converter)->to = outputEncoding;
    return noErr;
}

OSStatus TECDisposeConverter(TECObjectRef converter)
{
    free(converter);
    return noErr;
}

// the whole input or nothing, so a partial multibyte sequence at the end is reported as unconverted
static OSStatus convert(TextEncoding from, TextEncoding to, const UInt8 *in, ByteCount inLen, ByteCount *inRead, UInt8 *out,
                        ByteCount outLen, ByteCount *outLenActual)
{
    if (inRead)
        *inRead = 0;
    if (outLenActual)
        *outLenActual = 0;
    CFStringRef s = CFStringCreateWithBytes(NULL, in, (CFIndex)inLen, from, false);
    if (s == NULL)
        return kTECNoConversionPathErr;
    CFIndex used = 0, length = CFStringGetLength(s);
    CFIndex done = CFStringGetBytes(s, CFRangeMake(0, length), to, '?', false, out, (CFIndex)outLen, &used);
    CFRelease(s);
    if (outLenActual)
        *outLenActual = (ByteCount)used;
    if (done < length)
        return kTECOutputBufferFullStatus;
    if (inRead)
        *inRead = inLen;
    return noErr;
}

OSStatus TECConvertText(TECObjectRef converter, const UInt8 *inputBuffer, ByteCount inputBufferLength, ByteCount *actualInputLength,
                        UInt8 *outputBuffer, ByteCount outputBufferLength, ByteCount *actualOutputLength)
{
    if (converter == NULL)
        return paramErr;
    return convert(converter->from, converter->to, inputBuffer, inputBufferLength, actualInputLength, outputBuffer,
                   outputBufferLength, actualOutputLength);
}

// nothing is held back between calls, so there is nothing to flush
OSStatus TECFlushText(TECObjectRef converter, UInt8 *outputBuffer, ByteCount outputBufferLength, ByteCount *actualOutputLength)
{
    if (actualOutputLength)
        *actualOutputLength = 0;
    return converter ? noErr : paramErr;
}

// a sniffer counts how many bytes each candidate encoding fails to decode
struct TECSniffer {
    ItemCount count;
    TextEncoding encodings[];
};
typedef struct TECSniffer *TECSnifferObjectRef;

static const TextEncoding kSniffable[] = {
    kCFStringEncodingUTF8, kCFStringEncodingUTF16, kCFStringEncodingWindowsLatin1, kCFStringEncodingMacRoman,
    kCFStringEncodingShiftJIS, kCFStringEncodingEUC_JP, kCFStringEncodingGB_18030_2000, kCFStringEncodingBig5,
    kCFStringEncodingEUC_KR, kCFStringEncodingISOLatin1,
};

OSStatus TECCountAvailableSniffers(ItemCount *numberOfEncodings)
{
    if (numberOfEncodings == NULL)
        return paramErr;
    *numberOfEncodings = sizeof(kSniffable) / sizeof(kSniffable[0]);
    return noErr;
}

OSStatus TECGetAvailableSniffers(TextEncoding availableSniffers[], ItemCount maxAvailableSniffers, ItemCount *actualAvailableSniffers)
{
    ItemCount n = sizeof(kSniffable) / sizeof(kSniffable[0]);
    if (n > maxAvailableSniffers)
        n = maxAvailableSniffers;
    if (availableSniffers)
        memcpy(availableSniffers, kSniffable, n * sizeof(TextEncoding));
    if (actualAvailableSniffers)
        *actualAvailableSniffers = n;
    return noErr;
}

OSStatus TECCreateSniffer(TECSnifferObjectRef *sniffer, TextEncoding testEncodings[], ItemCount numTextEncodings)
{
    if (sniffer == NULL)
        return paramErr;
    *sniffer = malloc(sizeof(struct TECSniffer) + numTextEncodings * sizeof(TextEncoding));
    if (*sniffer == NULL)
        return memFullErr;
    (*sniffer)->count = numTextEncodings;
    if (numTextEncodings)
        memcpy((*sniffer)->encodings, testEncodings, numTextEncodings * sizeof(TextEncoding));
    return noErr;
}

OSStatus TECDisposeSniffer(TECSnifferObjectRef sniffer)
{
    free(sniffer);
    return noErr;
}

// an encoding that decodes the buffer has no errors, one that does not has the whole buffer as errors; the
// arrays are sorted together so the likeliest encoding comes first, as TEC does
OSStatus TECSniffTextEncoding(TECSnifferObjectRef sniffer, const UInt8 *inputBuffer, ByteCount inputBufferLength,
                              TextEncoding testEncodings[], ItemCount numTextEncodings, ItemCount numErrsArray[], ItemCount maxErrs,
                              ItemCount numFeaturesArray[], ItemCount maxFeatures)
{
    if (testEncodings == NULL || numErrsArray == NULL)
        return paramErr;
    for (ItemCount i = 0; i < numTextEncodings; i++) {
        CFStringRef s = CFStringCreateWithBytes(NULL, inputBuffer, (CFIndex)inputBufferLength, testEncodings[i], false);
        numErrsArray[i] = s ? 0 : (inputBufferLength < maxErrs || maxErrs == 0 ? inputBufferLength : maxErrs);
        if (numFeaturesArray)
            numFeaturesArray[i] = 0;
        if (s)
            CFRelease(s);
    }
    for (ItemCount i = 1; i < numTextEncodings; i++)
        for (ItemCount j = i; j > 0 && numErrsArray[j] < numErrsArray[j - 1]; j--) {
            ItemCount e = numErrsArray[j];
            TextEncoding t = testEncodings[j];
            numErrsArray[j] = numErrsArray[j - 1];
            testEncodings[j] = testEncodings[j - 1];
            numErrsArray[j - 1] = e;
            testEncodings[j - 1] = t;
        }
    return noErr;
}

typedef struct {
    TextEncoding unicodeEncoding;
    TextEncoding otherEncoding;
    TextEncoding mappingVersion;
} UnicodeMapping;

struct TextToUnicodeInfo {
    TextEncoding from;
};
typedef struct TextToUnicodeInfo *TextToUnicodeInfo;
typedef struct TextToUnicodeInfo *UnicodeToTextInfo;

OSStatus CreateTextToUnicodeInfo(const UnicodeMapping *mapping, TextToUnicodeInfo *info)
{
    if (mapping == NULL || info == NULL)
        return paramErr;
    if (!CFStringIsEncodingAvailable(mapping->otherEncoding))
        return kTECNoConversionPathErr;
    *info = calloc(1, sizeof(struct TextToUnicodeInfo));
    if (*info == NULL)
        return memFullErr;
    (*info)->from = mapping->otherEncoding;
    return noErr;
}

OSStatus DisposeTextToUnicodeInfo(TextToUnicodeInfo *info)
{
    if (info) {
        free(*info);
        *info = NULL;
    }
    return noErr;
}

OSStatus DisposeUnicodeToTextInfo(UnicodeToTextInfo *info)
{
    return DisposeTextToUnicodeInfo(info);
}

// to UTF-16 in host order, offsets are not mapped
OSStatus ConvertFromTextToUnicode(TextToUnicodeInfo info, ByteCount sourceLen, const void *source, OptionBits controlFlags,
                                  ItemCount offsetCount, ByteCount offsetArray[], ItemCount *offsetCountOut, ByteCount offsetArrayOut[],
                                  ByteCount outputBufLen, ByteCount *sourceRead, ByteCount *unicodeLen, UniChar *unicodeStr)
{
    if (info == NULL)
        return paramErr;
    if (offsetCountOut)
        *offsetCountOut = 0;
    return convert(info->from, kCFStringEncodingUTF16LE, source, sourceLen, sourceRead, (UInt8 *)unicodeStr, outputBufLen, unicodeLen);
}

OSStatus UCConvertCFAbsoluteTimeToLongDateTime(CFAbsoluteTime absoluteTime, LongDateTime *longDate)
{
    if (longDate == NULL)
        return paramErr;
    *longDate = (LongDateTime)(absoluteTime + k1904To2001);
    return noErr;
}

OSStatus UCConvertLongDateTimeToCFAbsoluteTime(LongDateTime longDate, CFAbsoluteTime *absoluteTime)
{
    if (absoluteTime == NULL)
        return paramErr;
    *absoluteTime = (CFAbsoluteTime)longDate - k1904To2001;
    return noErr;
}

// 48 bits of seconds since 1904 and a 16-bit fraction of a second
OSStatus UCConvertCFAbsoluteTimeToUTCDateTime(CFAbsoluteTime absoluteTime, UTCDateTime *utc)
{
    if (utc == NULL)
        return paramErr;
    double t = absoluteTime + k1904To2001;
    if (t < 0)
        return paramErr;
    UInt64 secs = (UInt64)t;
    utc->highSeconds = (UInt16)(secs >> 32);
    utc->lowSeconds = (UInt32)secs;
    utc->fraction = (UInt16)((t - (double)secs) * 65536.0);
    return noErr;
}

OSStatus UCConvertUTCDateTimeToCFAbsoluteTime(const UTCDateTime *utc, CFAbsoluteTime *absoluteTime)
{
    if (utc == NULL || absoluteTime == NULL)
        return paramErr;
    UInt64 secs = ((UInt64)utc->highSeconds << 32) | utc->lowSeconds;
    *absoluteTime = (double)secs + utc->fraction / 65536.0 - k1904To2001;
    return noErr;
}

// the four bytes as characters, as in a type declaration's OSType tags
CFStringRef UTCreateStringForOSType(OSType type)
{
    UInt8 b[4] = { (UInt8)(type >> 24), (UInt8)(type >> 16), (UInt8)(type >> 8), (UInt8)type };
    return CFStringCreateWithBytes(NULL, b, 4, kCFStringEncodingMacRoman, false);
}

OSType UTGetOSTypeFromString(CFStringRef string)
{
    UInt8 b[4] = { 0 };
    CFIndex used = 0;
    if (string == NULL || CFStringGetLength(string) != 4)
        return 0;
    CFStringGetBytes(string, CFRangeMake(0, 4), kCFStringEncodingMacRoman, 0, false, b, 4, &used);
    return used == 4 ? ((OSType)b[0] << 24) | ((OSType)b[1] << 16) | ((OSType)b[2] << 8) | b[3] : 0;
}

// the index just past the last dot when what follows it can be an extension
OSStatus LSGetExtensionInfo(UniCharCount nameLen, const UniChar nameBuffer[], UniCharCount *extStartIndex)
{
    if (nameBuffer == NULL || extStartIndex == NULL)
        return paramErr;
    *extStartIndex = ULONG_MAX;
    for (UniCharCount i = nameLen; i > 1; i--) {
        UniChar c = nameBuffer[i - 1];
        if (c == '.') {
            if (i < nameLen)
                *extStartIndex = i;
            break;
        }
        if (c == ' ' || c == '/' || c == ':')
            break;
    }
    return noErr;
}

// there is no identity directory, so a query runs and finds nobody
typedef const struct __CSIdentityQuery *CSIdentityQueryRef;
typedef const struct __CSIdentity *CSIdentityRef;

CSIdentityQueryRef CSIdentityQueryCreateForCurrentUser(CFAllocatorRef allocator)
{
    return (CSIdentityQueryRef)CFArrayCreate(allocator, NULL, 0, &kCFTypeArrayCallBacks);
}

Boolean CSIdentityQueryExecute(CSIdentityQueryRef query, UInt32 flags, CFErrorRef *error)
{
    if (error)
        *error = NULL;
    return query != NULL;
}

CFArrayRef CSIdentityQueryCopyResults(CSIdentityQueryRef query)
{
    return CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
}

CFUUIDRef CSIdentityGetUUID(CSIdentityRef identity)
{
    return NULL;
}
