// PrintCore.c - PrintCore sessions, settings and page formats
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0

// PrintCore sessions, settings and page formats. There is no print system, so every
// session prints to a PDF file and a printer destination fails when the job is sent
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#include <MacTypes.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef CFMutableDictionaryRef PMPrintSession, PMPrintSettings, PMPageFormat, PMPrinter, PMPaper;
typedef UInt16 PMDestinationType;
typedef UInt16 PMOrientation;
typedef struct { double top, left, bottom, right; } PMRect;

enum { paramErr = -50 };

enum {
    kPMNoError = 0,
    kPMGeneralError = -30870,
    kPMOutOfScope = -30871,
    kPMInvalidParameter = paramErr,
    kPMNoDefaultPrinter = -30872,
    kPMInvalidPrinter = -30882,
    kPMInvalidPrintSettings = -30876,
    kPMInvalidPageFormat = -30877,
    kPMValueOutOfRange = -30878,
};

enum {
    kPMDestinationInvalid = 0,
    kPMDestinationPrinter = 1,
    kPMDestinationFile = 2,
    kPMDestinationFax = 3,
    kPMDestinationPreview = 4,
    kPMDestinationProcessPDF = 5,
};

enum {
    kPMPortrait = 1,
    kPMLandscape = 2,
    kPMReversePortrait = 3,
    kPMReverseLandscape = 4,
};

#define kPMPrintAllPages ((UInt32)-1)

// US Letter with the quarter-inch margins most printers report
static const double kPaperWidth = 612, kPaperHeight = 792, kMargin = 18;

static CFMutableDictionaryRef createObject(CFStringRef kind)
{
    CFMutableDictionaryRef o = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(o, CFSTR("kind"), kind);
    return o;
}

static Boolean isKind(CFTypeRef o, CFStringRef kind)
{
    CFTypeRef k = o && CFGetTypeID(o) == CFDictionaryGetTypeID() ? CFDictionaryGetValue(o, CFSTR("kind")) : NULL;
    return k != NULL && CFEqual(k, kind);
}

static void setInt(CFMutableDictionaryRef o, CFStringRef key, SInt64 value)
{
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt64Type, &value);
    CFDictionarySetValue(o, key, n);
    CFRelease(n);
}

static SInt64 getInt(CFDictionaryRef o, CFStringRef key, SInt64 fallback)
{
    CFNumberRef n = CFDictionaryGetValue(o, key);
    SInt64 value = fallback;
    if (n && CFGetTypeID(n) == CFNumberGetTypeID())
        CFNumberGetValue(n, kCFNumberSInt64Type, &value);
    return value;
}

OSStatus PMRetain(CFTypeRef object)
{
    if (object == NULL)
        return kPMInvalidParameter;
    CFRetain(object);
    return kPMNoError;
}

OSStatus PMRelease(CFTypeRef object)
{
    if (object)
        CFRelease(object);
    return kPMNoError;
}

OSStatus PMCreateSession(PMPrintSession *printSession)
{
    if (printSession == NULL)
        return kPMInvalidParameter;
    *printSession = createObject(CFSTR("session"));
    setInt(*printSession, CFSTR("destination"), kPMDestinationFile);
    return kPMNoError;
}

OSStatus PMCreatePrintSettings(PMPrintSettings *printSettings)
{
    if (printSettings == NULL)
        return kPMInvalidParameter;
    *printSettings = createObject(CFSTR("settings"));
    setInt(*printSettings, CFSTR("first"), 1);
    setInt(*printSettings, CFSTR("last"), kPMPrintAllPages);
    setInt(*printSettings, CFSTR("copies"), 1);
    return kPMNoError;
}

OSStatus PMCreatePageFormat(PMPageFormat *pageFormat)
{
    if (pageFormat == NULL)
        return kPMInvalidParameter;
    *pageFormat = createObject(CFSTR("format"));
    setInt(*pageFormat, CFSTR("orientation"), kPMPortrait);
    return kPMNoError;
}

OSStatus PMSessionDefaultPrintSettings(PMPrintSession session, PMPrintSettings settings)
{
    return isKind(session, CFSTR("session")) && isKind(settings, CFSTR("settings")) ? kPMNoError : kPMInvalidParameter;
}

OSStatus PMSessionDefaultPageFormat(PMPrintSession session, PMPageFormat format)
{
    return isKind(session, CFSTR("session")) && isKind(format, CFSTR("format")) ? kPMNoError : kPMInvalidParameter;
}

OSStatus PMSessionValidatePrintSettings(PMPrintSession session, PMPrintSettings settings, Boolean *changed)
{
    if (changed)
        *changed = false;
    return PMSessionDefaultPrintSettings(session, settings);
}

OSStatus PMSessionValidatePageFormat(PMPrintSession session, PMPageFormat format, Boolean *changed)
{
    if (changed)
        *changed = false;
    return PMSessionDefaultPageFormat(session, format);
}

OSStatus PMSessionError(PMPrintSession session)
{
    return isKind(session, CFSTR("session")) ? (OSStatus)getInt(session, CFSTR("error"), kPMNoError) : kPMInvalidParameter;
}

OSStatus PMSessionSetError(PMPrintSession session, OSStatus error)
{
    if (!isKind(session, CFSTR("session")))
        return kPMInvalidParameter;
    setInt(session, CFSTR("error"), error);
    return kPMNoError;
}

// libcups reports no queues, so there is never a current printer
OSStatus PMSessionGetCurrentPrinter(PMPrintSession session, PMPrinter *printer)
{
    if (!isKind(session, CFSTR("session")) || printer == NULL)
        return kPMInvalidParameter;
    *printer = NULL;
    return kPMNoDefaultPrinter;
}

OSStatus PMSessionGetDestinationType(PMPrintSession session, PMPrintSettings settings, PMDestinationType *type)
{
    (void)settings;
    if (!isKind(session, CFSTR("session")) || type == NULL)
        return kPMInvalidParameter;
    *type = (PMDestinationType)getInt(session, CFSTR("destination"), kPMDestinationFile);
    return kPMNoError;
}

OSStatus PMSessionSetDestination(PMPrintSession session, PMPrintSettings settings, PMDestinationType type,
                                 CFStringRef format, CFURLRef location)
{
    (void)settings;
    (void)format;
    if (!isKind(session, CFSTR("session")) || type == kPMDestinationInvalid || type > kPMDestinationProcessPDF)
        return kPMInvalidParameter;
    setInt(session, CFSTR("destination"), type);
    if (location)
        CFDictionarySetValue(session, CFSTR("location"), location);
    else
        CFDictionaryRemoveValue(session, CFSTR("location"));
    return kPMNoError;
}

OSStatus PMSessionCopyDestinationLocation(PMPrintSession session, PMPrintSettings settings, CFURLRef *location)
{
    (void)settings;
    if (!isKind(session, CFSTR("session")) || location == NULL)
        return kPMInvalidParameter;
    CFURLRef url = CFDictionaryGetValue(session, CFSTR("location"));
    *location = url ? CFRetain(url) : NULL;
    return kPMNoError;
}

// 1 is no duplex: the setting is read back as set, as the first value if it never was
OSStatus PMGetDuplex(PMPrintSettings settings, UInt32 *duplexSetting)
{
    if (!isKind(settings, CFSTR("settings")) || duplexSetting == NULL)
        return kPMInvalidParameter;
    *duplexSetting = (UInt32)getInt(settings, CFSTR("duplex"), 1);
    return kPMNoError;
}

OSStatus PMGetFirstPage(PMPrintSettings settings, UInt32 *first);
OSStatus PMGetLastPage(PMPrintSettings settings, UInt32 *last);

OSStatus PMGetPageRange(PMPrintSettings settings, UInt32 *minPage, UInt32 *maxPage)
{
    if (!isKind(settings, CFSTR("settings")) || minPage == NULL || maxPage == NULL)
        return kPMInvalidParameter;
    *minPage = (UInt32)getInt(settings, CFSTR("minimum"), 1);
    *maxPage = (UInt32)getInt(settings, CFSTR("maximum"), kPMPrintAllPages);
    return kPMNoError;
}

static Boolean pageInRange(PMPrintSettings settings, UInt32 page)
{
    UInt32 low = 1, high = kPMPrintAllPages;

    PMGetPageRange(settings, &low, &high);
    return page >= low && page <= high;
}

// a range set after the first and last page takes precedence and pulls both inside
OSStatus PMSetPageRange(PMPrintSettings settings, UInt32 minPage, UInt32 maxPage)
{
    UInt32 first, last;

    if (!isKind(settings, CFSTR("settings")) || minPage == 0 || maxPage < minPage)
        return kPMInvalidParameter;
    setInt(settings, CFSTR("minimum"), minPage);
    setInt(settings, CFSTR("maximum"), maxPage);
    PMGetFirstPage(settings, &first);
    PMGetLastPage(settings, &last);
    if (first < minPage || first > maxPage)
        setInt(settings, CFSTR("first"), first < minPage ? minPage : maxPage);
    if (last != kPMPrintAllPages && (last < minPage || last > maxPage))
        setInt(settings, CFSTR("last"), last < minPage ? minPage : maxPage);
    return kPMNoError;
}

OSStatus PMSetFirstPage(PMPrintSettings settings, UInt32 first, Boolean lock)
{
    (void)lock;
    if (!isKind(settings, CFSTR("settings")) || first == 0)
        return kPMInvalidParameter;
    if (!pageInRange(settings, first))
        return kPMValueOutOfRange;
    setInt(settings, CFSTR("first"), first);
    return kPMNoError;
}

OSStatus PMSetLastPage(PMPrintSettings settings, UInt32 last, Boolean lock)
{
    (void)lock;
    if (!isKind(settings, CFSTR("settings")) || last == 0)
        return kPMInvalidParameter;
    if (!pageInRange(settings, last))
        return kPMValueOutOfRange;
    setInt(settings, CFSTR("last"), last);
    return kPMNoError;
}

OSStatus PMGetFirstPage(PMPrintSettings settings, UInt32 *first)
{
    if (!isKind(settings, CFSTR("settings")) || first == NULL)
        return kPMInvalidParameter;
    *first = (UInt32)getInt(settings, CFSTR("first"), 1);
    return kPMNoError;
}

OSStatus PMGetLastPage(PMPrintSettings settings, UInt32 *last)
{
    if (!isKind(settings, CFSTR("settings")) || last == NULL)
        return kPMInvalidParameter;
    *last = (UInt32)getInt(settings, CFSTR("last"), kPMPrintAllPages);
    return kPMNoError;
}

OSStatus PMSetCopies(PMPrintSettings settings, UInt32 copies, Boolean lock)
{
    (void)lock;
    if (!isKind(settings, CFSTR("settings")) || copies == 0)
        return kPMInvalidParameter;
    setInt(settings, CFSTR("copies"), copies);
    return kPMNoError;
}

OSStatus PMGetCopies(PMPrintSettings settings, UInt32 *copies)
{
    if (!isKind(settings, CFSTR("settings")) || copies == NULL)
        return kPMInvalidParameter;
    *copies = (UInt32)getInt(settings, CFSTR("copies"), 1);
    return kPMNoError;
}

OSStatus PMPrintSettingsSetJobName(PMPrintSettings settings, CFStringRef name)
{
    if (!isKind(settings, CFSTR("settings")) || name == NULL)
        return kPMInvalidParameter;
    CFDictionarySetValue(settings, CFSTR("jobName"), name);
    return kPMNoError;
}

OSStatus PMPrintSettingsGetJobName(PMPrintSettings settings, CFStringRef *name)
{
    if (!isKind(settings, CFSTR("settings")) || name == NULL)
        return kPMInvalidParameter;
    *name = CFDictionaryGetValue(settings, CFSTR("jobName"));
    return kPMNoError;
}

OSStatus PMSetOrientation(PMPageFormat format, PMOrientation orientation, Boolean lock)
{
    (void)lock;
    if (!isKind(format, CFSTR("format")) || orientation < kPMPortrait || orientation > kPMReverseLandscape)
        return kPMInvalidParameter;
    setInt(format, CFSTR("orientation"), orientation);
    return kPMNoError;
}

OSStatus PMGetOrientation(PMPageFormat format, PMOrientation *orientation)
{
    if (!isKind(format, CFSTR("format")) || orientation == NULL)
        return kPMInvalidParameter;
    *orientation = (PMOrientation)getInt(format, CFSTR("orientation"), kPMPortrait);
    return kPMNoError;
}

static Boolean isLandscape(PMPageFormat format)
{
    SInt64 o = getInt(format, CFSTR("orientation"), kPMPortrait);
    return o == kPMLandscape || o == kPMReverseLandscape;
}

// the paper relative to the imageable area's origin, so its top left is negative
OSStatus PMGetAdjustedPaperRect(PMPageFormat format, PMRect *rect)
{
    if (!isKind(format, CFSTR("format")) || rect == NULL)
        return kPMInvalidParameter;
    double w = isLandscape(format) ? kPaperHeight : kPaperWidth, h = isLandscape(format) ? kPaperWidth : kPaperHeight;
    *rect = (PMRect){ -kMargin, -kMargin, h - kMargin, w - kMargin };
    return kPMNoError;
}

OSStatus PMGetAdjustedPageRect(PMPageFormat format, PMRect *rect)
{
    if (!isKind(format, CFSTR("format")) || rect == NULL)
        return kPMInvalidParameter;
    double w = isLandscape(format) ? kPaperHeight : kPaperWidth, h = isLandscape(format) ? kPaperWidth : kPaperHeight;
    *rect = (PMRect){ 0, 0, h - 2 * kMargin, w - 2 * kMargin };
    return kPMNoError;
}

OSStatus PMGetUnadjustedPaperRect(PMPageFormat format, PMRect *rect)
{
    if (!isKind(format, CFSTR("format")) || rect == NULL)
        return kPMInvalidParameter;
    double w = isLandscape(format) ? kPaperHeight : kPaperWidth, h = isLandscape(format) ? kPaperWidth : kPaperHeight;
    *rect = (PMRect){ 0, 0, h, w };
    return kPMNoError;
}

// a document is a PDF context on the destination file, or a temporary file a printer would take
OSStatus PMSessionBeginCGDocumentNoDialog(PMPrintSession session, PMPrintSettings settings, PMPageFormat format)
{
    if (!isKind(session, CFSTR("session")) || !isKind(settings, CFSTR("settings")) || !isKind(format, CFSTR("format")))
        return kPMInvalidParameter;
    if (CFDictionaryContainsKey(session, CFSTR("context")))
        return kPMOutOfScope;

    CFURLRef url = CFDictionaryGetValue(session, CFSTR("location"));
    if (url == NULL) {
        char path[] = "/tmp/pdprint.XXXXXX";
        int fd = mkstemp(path);
        if (fd < 0) {
            PMSessionSetError(session, kPMGeneralError);
            return kPMGeneralError;
        }
        close(fd);
        url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)path, strlen(path), false);
        CFDictionarySetValue(session, CFSTR("spool"), url);
        CFRelease(url);
    }

    PMRect paper;
    PMGetUnadjustedPaperRect(format, &paper);
    CGRect box = CGRectMake(0, 0, paper.right, paper.bottom);
    CFMutableDictionaryRef info = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFStringRef job = CFDictionaryGetValue(settings, CFSTR("jobName"));
    if (job)
        CFDictionarySetValue(info, kCGPDFContextTitle, job);
    CGDataConsumerRef consumer = CGDataConsumerCreateWithURL(url);
    CGContextRef ctx = consumer ? CGPDFContextCreate(consumer, &box, info) : NULL;
    CFRelease(info);
    if (consumer)
        CGDataConsumerRelease(consumer);
    if (ctx == NULL) {
        PMSessionSetError(session, kPMGeneralError);
        return kPMGeneralError;
    }
    CFDictionarySetValue(session, CFSTR("context"), ctx);
    CFDictionarySetValue(session, CFSTR("format"), format);
    CGContextRelease(ctx);
    PMSessionSetError(session, kPMNoError);
    return kPMNoError;
}

OSStatus PMSessionBeginPageNoDialog(PMPrintSession session, PMPageFormat format, const PMRect *pageFrame)
{
    (void)pageFrame;
    CGContextRef ctx = isKind(session, CFSTR("session")) ? (CGContextRef)CFDictionaryGetValue(session, CFSTR("context")) : NULL;

    if (ctx == NULL)
        return kPMOutOfScope;
    PMRect paper;
    PMGetUnadjustedPaperRect(format ? format : (PMPageFormat)CFDictionaryGetValue(session, CFSTR("format")), &paper);
    CGRect box = CGRectMake(0, 0, paper.right, paper.bottom);
    CGContextBeginPage(ctx, &box);
    return kPMNoError;
}

OSStatus PMSessionEndPageNoDialog(PMPrintSession session)
{
    CGContextRef ctx = isKind(session, CFSTR("session")) ? (CGContextRef)CFDictionaryGetValue(session, CFSTR("context")) : NULL;

    if (ctx == NULL)
        return kPMOutOfScope;
    CGContextEndPage(ctx);
    return kPMNoError;
}

OSStatus PMSessionGetCGGraphicsContext(PMPrintSession session, CGContextRef *context)
{
    if (!isKind(session, CFSTR("session")) || context == NULL)
        return kPMInvalidParameter;
    *context = (CGContextRef)CFDictionaryGetValue(session, CFSTR("context"));
    return *context ? kPMNoError : kPMOutOfScope;
}

OSStatus PMSessionEndDocumentNoDialog(PMPrintSession session)
{
    CGContextRef ctx = isKind(session, CFSTR("session")) ? (CGContextRef)CFDictionaryGetValue(session, CFSTR("context")) : NULL;

    if (ctx == NULL)
        return kPMOutOfScope;
    CGPDFContextClose(ctx);
    CFDictionaryRemoveValue(session, CFSTR("context"));

    // the PDF is written, a printer destination has nowhere to send it
    CFURLRef spool = CFDictionaryGetValue(session, CFSTR("spool"));
    if (spool) {
        UInt8 path[1024];
        if (CFURLGetFileSystemRepresentation(spool, true, path, sizeof(path)))
            unlink((const char *)path);
        CFDictionaryRemoveValue(session, CFSTR("spool"));
    }
    if (getInt(session, CFSTR("destination"), kPMDestinationFile) != kPMDestinationFile) {
        PMSessionSetError(session, kPMNoDefaultPrinter);
        return kPMNoDefaultPrinter;
    }
    return kPMNoError;
}

OSStatus PMPrinterPrintWithFile(PMPrinter printer, PMPrintSettings settings, PMPageFormat format, CFStringRef mimeType,
                                CFURLRef fileURL)
{
    (void)settings;
    (void)format;
    (void)mimeType;
    (void)fileURL;
    return printer ? kPMInvalidPrinter : kPMInvalidParameter;
}

OSStatus PMServerCreatePrinterList(void *server, CFArrayRef *printerList)
{
    (void)server;
    if (printerList == NULL)
        return kPMInvalidParameter;
    *printerList = CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
    return kPMNoError;
}

// a settings value by key, kept with the rest; the lock flag means nothing without a print dialog to honour it
OSStatus PMPrintSettingsSetValue(PMPrintSettings settings, CFStringRef key, CFTypeRef value, Boolean locked)
{
    (void)locked;
    if (!isKind(settings, CFSTR("settings")) || key == NULL)
        return kPMInvalidParameter;
    if (value != NULL)
        CFDictionarySetValue(settings, key, value);
    else
        CFDictionaryRemoveValue(settings, key);
    return kPMNoError;
}

OSStatus PMPrintSettingsGetValue(PMPrintSettings settings, CFStringRef key, CFTypeRef *value)
{
    if (!isKind(settings, CFSTR("settings")) || key == NULL || value == NULL)
        return kPMInvalidParameter;
    *value = CFDictionaryGetValue(settings, key);
    return *value != NULL ? kPMNoError : kPMInvalidParameter;
}

// a PDF handed to a PDF workflow item: there are no workflows here
OSStatus PMWorkflowSubmitPDFWithSettings(CFURLRef workflowItem, PMPrintSettings settings, CFURLRef pdfFile)
{
    (void)workflowItem; (void)settings; (void)pdfFile;
    return kPMInvalidParameter;
}

// papers are dictionaries too, sizes in points with their margins
static void setDouble(CFMutableDictionaryRef o, CFStringRef key, double value)
{
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberDoubleType, &value);
    CFDictionarySetValue(o, key, n);
    CFRelease(n);
}

static double getDouble(CFDictionaryRef o, CFStringRef key, double fallback)
{
    CFNumberRef n = CFDictionaryGetValue(o, key);
    double value = fallback;
    if (n && CFGetTypeID(n) == CFNumberGetTypeID())
        CFNumberGetValue(n, kCFNumberDoubleType, &value);
    return value;
}

OSStatus PMPaperCreateCustom(PMPrinter printer, CFStringRef paperID, CFStringRef name, double width, double height,
                             const PMRect *margins, PMPaper *paperOut)
{
    if (paperOut == NULL || width <= 0 || height <= 0)
        return kPMInvalidParameter;
    PMPaper p = createObject(CFSTR("paper"));
    if (paperID)
        CFDictionarySetValue(p, CFSTR("id"), paperID);
    if (name)
        CFDictionarySetValue(p, CFSTR("name"), name);
    setDouble(p, CFSTR("width"), width);
    setDouble(p, CFSTR("height"), height);
    PMRect m = margins ? *margins : (PMRect){ 0, 0, 0, 0 };
    setDouble(p, CFSTR("top"), m.top);
    setDouble(p, CFSTR("left"), m.left);
    setDouble(p, CFSTR("bottom"), m.bottom);
    setDouble(p, CFSTR("right"), m.right);
    *paperOut = p;
    return kPMNoError;
}

OSStatus PMPaperGetWidth(PMPaper paper, double *width)
{
    if (!isKind(paper, CFSTR("paper")) || width == NULL)
        return kPMInvalidParameter;
    *width = getDouble(paper, CFSTR("width"), kPaperWidth);
    return kPMNoError;
}

OSStatus PMPaperGetHeight(PMPaper paper, double *height)
{
    if (!isKind(paper, CFSTR("paper")) || height == NULL)
        return kPMInvalidParameter;
    *height = getDouble(paper, CFSTR("height"), kPaperHeight);
    return kPMNoError;
}

OSStatus PMPaperGetMargins(PMPaper paper, PMRect *margins)
{
    if (!isKind(paper, CFSTR("paper")) || margins == NULL)
        return kPMInvalidParameter;
    *margins = (PMRect){ getDouble(paper, CFSTR("top"), 0), getDouble(paper, CFSTR("left"), 0),
                         getDouble(paper, CFSTR("bottom"), 0), getDouble(paper, CFSTR("right"), 0) };
    return kPMNoError;
}

OSStatus PMPaperGetPPDPaperName(PMPaper paper, CFStringRef *name)
{
    if (!isKind(paper, CFSTR("paper")) || name == NULL)
        return kPMInvalidParameter;
    *name = CFDictionaryGetValue(paper, CFSTR("id"));
    return *name ? kPMNoError : kPMGeneralError;
}

OSStatus PMCreatePageFormatWithPMPaper(PMPageFormat *formatOut, PMPaper paper)
{
    if (formatOut == NULL || !isKind(paper, CFSTR("paper")))
        return kPMInvalidParameter;
    OSStatus err = PMCreatePageFormat(formatOut);
    if (err == kPMNoError)
        CFDictionarySetValue(*formatOut, CFSTR("paper"), paper);
    return err;
}

// a format without a paper of its own is on US Letter
OSStatus PMGetPageFormatPaper(PMPageFormat format, PMPaper *paperOut)
{
    if (!isKind(format, CFSTR("format")) || paperOut == NULL)
        return kPMInvalidParameter;
    PMPaper p = (PMPaper)CFDictionaryGetValue(format, CFSTR("paper"));
    if (p == NULL) {
        PMRect m = { kMargin, kMargin, kMargin, kMargin };
        PMPaperCreateCustom(NULL, CFSTR("na-letter"), CFSTR("US Letter"), kPaperWidth, kPaperHeight, &m, &p);
        CFDictionarySetValue(format, CFSTR("paper"), p);
        CFRelease(p);
    }
    *paperOut = p;
    return kPMNoError;
}

static OSStatus copyInto(CFDictionaryRef from, CFMutableDictionaryRef to)
{
    CFIndex n = CFDictionaryGetCount(from);
    const void **keys = malloc(2 * (n ? n : 1) * sizeof(void *)), **values = keys + (n ? n : 1);
    if (keys == NULL)
        return kPMGeneralError;
    CFDictionaryGetKeysAndValues(from, keys, values);
    for (CFIndex i = 0; i < n; i++)
        CFDictionarySetValue(to, keys[i], values[i]);
    free(keys);
    return kPMNoError;
}

OSStatus PMCopyPageFormat(PMPageFormat from, PMPageFormat to)
{
    if (!isKind(from, CFSTR("format")) || !isKind(to, CFSTR("format")))
        return kPMInvalidPageFormat;
    return copyInto(from, to);
}

OSStatus PMCopyPrintSettings(PMPrintSettings from, PMPrintSettings to)
{
    if (!isKind(from, CFSTR("settings")) || !isKind(to, CFSTR("settings")))
        return kPMInvalidPrintSettings;
    return copyInto(from, to);
}

// flattened as binary property lists
static OSStatus flatten(CFDictionaryRef o, CFDataRef *data)
{
    if (data == NULL)
        return kPMInvalidParameter;
    *data = CFPropertyListCreateData(NULL, o, kCFPropertyListBinaryFormat_v1_0, 0, NULL);
    return *data ? kPMNoError : kPMGeneralError;
}

static OSStatus unflatten(CFDataRef data, CFStringRef kind, CFMutableDictionaryRef *out)
{
    if (data == NULL || out == NULL)
        return kPMInvalidParameter;
    CFPropertyListRef p = CFPropertyListCreateWithData(NULL, data, kCFPropertyListMutableContainers, NULL, NULL);
    if (!isKind(p, kind)) {
        if (p)
            CFRelease(p);
        return kPMInvalidParameter;
    }
    *out = (CFMutableDictionaryRef)p;
    return kPMNoError;
}

OSStatus PMPageFormatCreateDataRepresentation(PMPageFormat format, CFDataRef *data, UInt32 dataFormat)
{
    return isKind(format, CFSTR("format")) ? flatten(format, data) : kPMInvalidPageFormat;
}

OSStatus PMPageFormatCreateWithDataRepresentation(CFDataRef data, PMPageFormat *format)
{
    return unflatten(data, CFSTR("format"), format);
}

OSStatus PMPrintSettingsCreateDataRepresentation(PMPrintSettings settings, CFDataRef *data, UInt32 dataFormat)
{
    return isKind(settings, CFSTR("settings")) ? flatten(settings, data) : kPMInvalidPrintSettings;
}

OSStatus PMPrintSettingsCreateWithDataRepresentation(CFDataRef data, PMPrintSettings *settings)
{
    return unflatten(data, CFSTR("settings"), settings);
}

OSStatus PMSetCollate(PMPrintSettings settings, Boolean collate)
{
    if (!isKind(settings, CFSTR("settings")))
        return kPMInvalidPrintSettings;
    setInt(settings, CFSTR("collate"), collate);
    return kPMNoError;
}

OSStatus PMGetCollate(PMPrintSettings settings, Boolean *collate)
{
    if (!isKind(settings, CFSTR("settings")) || collate == NULL)
        return kPMInvalidParameter;
    *collate = getInt(settings, CFSTR("collate"), 0) != 0;
    return kPMNoError;
}

OSStatus PMSetDuplex(PMPrintSettings settings, UInt32 duplexSetting)
{
    if (!isKind(settings, CFSTR("settings")))
        return kPMInvalidPrintSettings;
    setInt(settings, CFSTR("duplex"), duplexSetting);
    return kPMNoError;
}

// documents are PDF
OSStatus PMSessionCopyDestinationFormat(PMPrintSession session, PMPrintSettings settings, CFStringRef *format)
{
    if (!isKind(session, CFSTR("session")) || format == NULL)
        return kPMInvalidParameter;
    *format = CFRetain(CFSTR("application/pdf"));
    return kPMNoError;
}

// no printers: none can be looked up, chosen or asked about
OSStatus PMSessionSetCurrentPMPrinter(PMPrintSession session, PMPrinter printer)
{
    return kPMInvalidPrinter;
}

PMPrinter PMPrinterCreateFromPrinterID(CFStringRef printerID)
{
    return NULL;
}

CFStringRef PMPrinterGetID(PMPrinter printer)
{
    return NULL;
}

CFStringRef PMPrinterGetName(PMPrinter printer)
{
    return NULL;
}

CFStringRef PMPrinterGetLocation(PMPrinter printer)
{
    return NULL;
}

Boolean PMPrinterIsDefault(PMPrinter printer)
{
    return false;
}

OSStatus PMPrinterIsRemote(PMPrinter printer, Boolean *isRemote)
{
    if (isRemote)
        *isRemote = false;
    return kPMInvalidPrinter;
}

OSStatus PMPrinterGetState(PMPrinter printer, UInt16 *state)
{
    if (state)
        *state = 0;
    return kPMInvalidPrinter;
}

OSStatus PMPrinterGetMakeAndModelName(PMPrinter printer, CFStringRef *makeAndModel)
{
    if (makeAndModel)
        *makeAndModel = NULL;
    return kPMInvalidPrinter;
}

OSStatus PMPrinterCopyDescriptionURL(PMPrinter printer, CFStringRef descriptionType, CFURLRef *url)
{
    if (url)
        *url = NULL;
    return kPMInvalidPrinter;
}

OSStatus PMPrinterGetPaperList(PMPrinter printer, CFArrayRef *paperList)
{
    if (paperList)
        *paperList = NULL;
    return kPMInvalidPrinter;
}

// no printers exist, so no printer has document types it accepts
OSStatus PMPrinterGetMimeTypes(PMPrinter printer, PMPrintSettings settings, CFArrayRef *mimeTypes)
{
    if (mimeTypes)
        *mimeTypes = NULL;
    return printer ? kPMInvalidPrinter : kPMInvalidParameter;
}

OSStatus PMPrinterGetPrinterResolutionCount(PMPrinter printer, UInt32 *count)
{
    if (count)
        *count = 0;
    return kPMInvalidPrinter;
}

OSStatus PMPrinterGetIndexedPrinterResolution(PMPrinter printer, UInt32 index, void *resolution)
{
    return kPMInvalidPrinter;
}

OSStatus PMPrinterSetOutputResolution(PMPrinter printer, PMPrintSettings settings, const void *resolution)
{
    return kPMInvalidPrinter;
}

// the page as a percentage of its size, 100 until set
OSStatus PMGetScale(PMPageFormat format, double *scale)
{
    if (!isKind(format, CFSTR("format")) || scale == NULL)
        return kPMInvalidParameter;
    *scale = getDouble(format, CFSTR("scale"), 100);
    return kPMNoError;
}

OSStatus PMSetScale(PMPageFormat format, double scale)
{
    if (!isKind(format, CFSTR("format")) || scale <= 0)
        return kPMInvalidParameter;
    setDouble(format, CFSTR("scale"), scale);
    return kPMNoError;
}

// the imageable area in paper coordinates
OSStatus PMGetUnadjustedPageRect(PMPageFormat format, PMRect *rect)
{
    if (!isKind(format, CFSTR("format")) || rect == NULL)
        return kPMInvalidParameter;
    double w = isLandscape(format) ? kPaperHeight : kPaperWidth, h = isLandscape(format) ? kPaperWidth : kPaperHeight;
    *rect = (PMRect){ kMargin, kMargin, h - kMargin, w - kMargin };
    return kPMNoError;
}

// extended data is kept with the page format under its id
OSStatus PMSetPageFormatExtendedData(PMPageFormat format, OSType dataID, UInt32 size, void *data)
{
    if (!isKind(format, CFSTR("format")) || (data == NULL && size))
        return kPMInvalidParameter;
    CFStringRef key = CFStringCreateWithFormat(NULL, NULL, CFSTR("ext.%08x"), (unsigned)dataID);
    CFDataRef d = CFDataCreate(NULL, data, size);
    CFDictionarySetValue(format, key, d);
    CFRelease(d);
    CFRelease(key);
    return kPMNoError;
}

// a session offers the one default page format for any printer
OSStatus PMSessionCreatePageFormatList(PMPrintSession session, PMPrinter printer, CFArrayRef *pageFormatList)
{
    PMPageFormat format;
    if (!isKind(session, CFSTR("session")) || pageFormatList == NULL || PMCreatePageFormat(&format) != kPMNoError)
        return kPMInvalidParameter;
    *pageFormatList = CFArrayCreate(NULL, (const void **)&format, 1, &kCFTypeArrayCallBacks);
    CFRelease(format);
    return kPMNoError;
}

OSStatus PMPaperCreateLocalizedName(PMPaper paper, PMPrinter printer, CFStringRef *paperName)
{
    if (!isKind(paper, CFSTR("paper")) || paperName == NULL)
        return kPMInvalidParameter;
    CFStringRef name = CFDictionaryGetValue(paper, CFSTR("name"));
    if (name == NULL)
        name = CFDictionaryGetValue(paper, CFSTR("id"));
    *paperName = CFRetain(name ? name : CFSTR("US Letter"));
    return kPMNoError;
}

// custom papers belong to no printer
OSStatus PMPaperGetPrinterID(PMPaper paper, CFStringRef *printerID)
{
    if (!isKind(paper, CFSTR("paper")) || printerID == NULL)
        return kPMInvalidParameter;
    *printerID = NULL;
    return kPMNoError;
}

typedef struct {
    double hRes;
    double vRes;
} PMResolution;

OSStatus PMPrinterGetOutputResolution(PMPrinter printer, PMPrintSettings settings, PMResolution *resolution)
{
    if (resolution == NULL)
        return kPMInvalidParameter;
    *resolution = (PMResolution){ 300, 300 };
    return kPMNoError;
}
