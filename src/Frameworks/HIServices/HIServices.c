// HIServices.c - HIServices calls apps make outside AppKit
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0

// HIServices calls apps make outside AppKit: accessibility text markers, the process
// manager for the calling process, Pasteboard handles and the zoom state
#include <CoreFoundation/CoreFoundation.h>
#include <CoreFoundation/CFRuntime.h>
#include <MacTypes.h>
#include <objc/message.h>
#include <objc/runtime.h>
#include <dlfcn.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <mach-o/dyld.h>

typedef struct FSRef { UInt8 hidden[80]; } FSRef;
extern OSStatus FSPathMakeRef(const UInt8 *path, FSRef *ref, Boolean *isDirectory);

enum { paramErr = -50 };

enum {
    procNotFound = -600,
    badPasteboardFlavorErr = -25133,
    kCurrentProcess = 2,
    kProcessTransformToForegroundApplication = 1,
    kProcessTransformToBackgroundApplication = 2,
    kProcessTransformToUIElementApplication = 4,
};

// accessibility text markers: opaque byte blobs the app hands back to itself
typedef struct __AXTextMarker {
    CFRuntimeBase base;
    CFIndex length;
    UInt8 bytes[];
} *AXTextMarkerRef;

typedef struct __AXTextMarkerRange {
    CFRuntimeBase base;
    AXTextMarkerRef start, end;
} *AXTextMarkerRangeRef;

static CFTypeID sMarkerType, sRangeType;

static Boolean markerEqual(CFTypeRef a, CFTypeRef b)
{
    AXTextMarkerRef x = (AXTextMarkerRef)a, y = (AXTextMarkerRef)b;
    return x->length == y->length && memcmp(x->bytes, y->bytes, x->length) == 0;
}

static CFHashCode markerHash(CFTypeRef cf)
{
    AXTextMarkerRef m = (AXTextMarkerRef)cf;
    CFHashCode h = (CFHashCode)m->length;
    for (CFIndex i = 0; i < m->length; i++)
        h = h * 31 + m->bytes[i];
    return h;
}

static void rangeFinalize(CFTypeRef cf)
{
    AXTextMarkerRangeRef r = (AXTextMarkerRangeRef)cf;
    CFRelease(r->start);
    CFRelease(r->end);
}

static Boolean rangeEqual(CFTypeRef a, CFTypeRef b)
{
    AXTextMarkerRangeRef x = (AXTextMarkerRangeRef)a, y = (AXTextMarkerRangeRef)b;
    return CFEqual(x->start, y->start) && CFEqual(x->end, y->end);
}

static const CFRuntimeClass sMarkerClass = { 0, "AXTextMarker", NULL, NULL, NULL, markerEqual, markerHash, NULL, NULL };
static const CFRuntimeClass sRangeClass = { 0, "AXTextMarkerRange", NULL, NULL, rangeFinalize, rangeEqual, NULL, NULL, NULL };

static void registerClasses(void)
{
    sMarkerType = _CFRuntimeRegisterClass(&sMarkerClass);
    sRangeType = _CFRuntimeRegisterClass(&sRangeClass);
}

static pthread_once_t sRegisterOnce = PTHREAD_ONCE_INIT;

CFTypeID AXTextMarkerGetTypeID(void)
{
    pthread_once(&sRegisterOnce, registerClasses);
    return sMarkerType;
}

CFTypeID AXTextMarkerRangeGetTypeID(void)
{
    pthread_once(&sRegisterOnce, registerClasses);
    return sRangeType;
}

AXTextMarkerRef AXTextMarkerCreate(CFAllocatorRef allocator, const UInt8 *bytes, CFIndex length)
{
    if (length < 0 || (bytes == NULL && length > 0))
        return NULL;
    AXTextMarkerRef m = (AXTextMarkerRef)_CFRuntimeCreateInstance(allocator, AXTextMarkerGetTypeID(),
                                                                  sizeof(*m) - sizeof(CFRuntimeBase) + length, NULL);
    if (m == NULL)
        return NULL;
    m->length = length;
    if (length)
        memcpy(m->bytes, bytes, length);
    return m;
}

const UInt8 *AXTextMarkerGetBytePtr(AXTextMarkerRef marker)
{
    return marker ? marker->bytes : NULL;
}

CFIndex AXTextMarkerGetLength(AXTextMarkerRef marker)
{
    return marker ? marker->length : 0;
}

AXTextMarkerRangeRef AXTextMarkerRangeCreate(CFAllocatorRef allocator, AXTextMarkerRef startMarker, AXTextMarkerRef endMarker)
{
    if (startMarker == NULL || endMarker == NULL)
        return NULL;
    AXTextMarkerRangeRef r = (AXTextMarkerRangeRef)_CFRuntimeCreateInstance(allocator, AXTextMarkerRangeGetTypeID(),
                                                                            sizeof(*r) - sizeof(CFRuntimeBase), NULL);
    if (r == NULL)
        return NULL;
    r->start = (AXTextMarkerRef)CFRetain(startMarker);
    r->end = (AXTextMarkerRef)CFRetain(endMarker);
    return r;
}

AXTextMarkerRangeRef AXTextMarkerRangeCreateWithBytes(CFAllocatorRef allocator, const UInt8 *startBytes, CFIndex startLength,
                                                      const UInt8 *endBytes, CFIndex endLength)
{
    AXTextMarkerRef s = AXTextMarkerCreate(allocator, startBytes, startLength);
    AXTextMarkerRef e = AXTextMarkerCreate(allocator, endBytes, endLength);
    AXTextMarkerRangeRef r = s && e ? AXTextMarkerRangeCreate(allocator, s, e) : NULL;

    if (s)
        CFRelease(s);
    if (e)
        CFRelease(e);
    return r;
}

AXTextMarkerRef AXTextMarkerRangeCopyStartMarker(AXTextMarkerRangeRef range)
{
    return range ? (AXTextMarkerRef)CFRetain(range->start) : NULL;
}

AXTextMarkerRef AXTextMarkerRangeCopyEndMarker(AXTextMarkerRangeRef range)
{
    return range ? (AXTextMarkerRef)CFRetain(range->end) : NULL;
}

// the process manager, which on PureDarwin only knows the calling process
#pragma pack(push, 2)
typedef struct ProcessInfoRec {
    UInt32 processInfoLength;
    StringPtr processName;
    ProcessSerialNumber processNumber;
    UInt32 processType;
    OSType processSignature;
    UInt32 processMode;
    Ptr processLocation;
    UInt32 processSize;
    UInt32 processFreeMem;
    ProcessSerialNumber processLauncher;
    UInt32 processLaunchDate;
    UInt32 processActiveTime;
    FSRef *processAppRef;
} ProcessInfoRec;
#pragma pack(pop)

static Boolean isCurrent(const ProcessSerialNumber *psn)
{
    return psn && psn->highLongOfPSN == 0 && psn->lowLongOfPSN == kCurrentProcess;
}

OSErr GetCurrentProcess(ProcessSerialNumber *psn)
{
    if (psn == NULL)
        return paramErr;
    psn->highLongOfPSN = 0;
    psn->lowLongOfPSN = kCurrentProcess;
    return noErr;
}

OSStatus GetProcessPID(const ProcessSerialNumber *psn, pid_t *pid)
{
    if (psn == NULL || pid == NULL)
        return paramErr;
    if (!isCurrent(psn))
        return procNotFound;
    *pid = getpid();
    return noErr;
}

OSErr SameProcess(const ProcessSerialNumber *a, const ProcessSerialNumber *b, Boolean *result)
{
    if (a == NULL || b == NULL || result == NULL)
        return paramErr;
    *result = a->highLongOfPSN == b->highLongOfPSN && a->lowLongOfPSN == b->lowLongOfPSN;
    return noErr;
}

static char *executablePath(void)
{
    uint32_t size = 0;
    _NSGetExecutablePath(NULL, &size);
    char *path = malloc(size + 1);
    if (path && _NSGetExecutablePath(path, &size) != 0) {
        free(path);
        return NULL;
    }
    return path;
}

OSErr GetProcessInformation(const ProcessSerialNumber *psn, ProcessInfoRec *info)
{
    if (info == NULL || info->processInfoLength < sizeof(ProcessInfoRec) - sizeof(FSRef *))
        return paramErr;
    if (!isCurrent(psn))
        return procNotFound;

    StringPtr name = info->processName;
    FSRef *appRef = info->processAppRef;
    UInt32 length = info->processInfoLength;
    memset(info, 0, length < sizeof(*info) ? length : sizeof(*info));
    info->processInfoLength = length;
    info->processName = name;
    info->processAppRef = length >= sizeof(*info) ? appRef : NULL;
    GetCurrentProcess(&info->processNumber);
    info->processType = 'APPL';
    info->processSignature = 0x3F3F3F3F;

    char *path = executablePath();
    if (path && name) {
        const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
        size_t n = strlen(base) > 255 ? 255 : strlen(base);
        name[0] = (UInt8)n;
        memcpy(name + 1, base, n);
    }
    if (path && info->processAppRef) {
        // the app reference is the enclosing bundle when the executable sits in Contents/MacOS
        char *macos = strstr(path, "/Contents/MacOS/");
        if (macos)
            *macos = 0;
        FSPathMakeRef((const UInt8 *)path, info->processAppRef, NULL);
    }
    free(path);
    return noErr;
}

// the application object if one exists. Never +sharedApplication: that would make a plain NSApplication before
// an application has made its own subclass, as Firefox's GeckoNSApplication is made after TransformProcessType
static id sharedApp(void)
{
    id *app = (id *)dlsym(RTLD_DEFAULT, "NSApp");

    return app != NULL ? *app : nil;
}

OSErr GetFrontProcess(ProcessSerialNumber *psn)
{
    if (psn == NULL)
        return paramErr;
    *psn = (ProcessSerialNumber){0};
    id app = sharedApp();
    if (app == nil || !((BOOL (*)(id, SEL))objc_msgSend)(app, sel_registerName("isActive")))
        return procNotFound;
    return GetCurrentProcess(psn);
}

// TransformProcessType's activation policy, asked for before the application object exists: NSApplication's init
// takes it from here, -1 for none
long PDHIPendingActivationPolicy = -1;

OSStatus SetFrontProcess(const ProcessSerialNumber *psn)
{
    if (!isCurrent(psn))
        return procNotFound;
    // without AppKit there is no window to bring forward
    id app = sharedApp();
    if (app == nil)
        return procNotFound;
    ((void (*)(id, SEL, BOOL))objc_msgSend)(app, sel_registerName("activateIgnoringOtherApps:"), YES);
    return noErr;
}

OSStatus TransformProcessType(const ProcessSerialNumber *psn, UInt32 transformState)
{
    long policy;

    if (!isCurrent(psn))
        return procNotFound;
    switch (transformState) {
    case kProcessTransformToForegroundApplication: policy = 0; break;
    case kProcessTransformToUIElementApplication: policy = 1; break;
    case kProcessTransformToBackgroundApplication: policy = 2; break;
    default: return paramErr;
    }
    id app = sharedApp();
    if (app == nil) {
        PDHIPendingActivationPolicy = policy;
        return noErr;
    }
    BOOL ok = ((BOOL (*)(id, SEL, long))objc_msgSend)(app, sel_registerName("setActivationPolicy:"), policy);
    return ok ? noErr : paramErr;
}

// Pasteboard handles reach NSPasteboard's pasteboards, as on macOS, flavors are its UTI types
// and its one item is item 1
typedef CFMutableDictionaryRef PasteboardRef;
typedef OptionBits PasteboardSyncFlags;
typedef void *PasteboardItemID;
typedef CFStringRef PasteboardFlavorType;
typedef OptionBits PasteboardFlavorFlags;
typedef void (*PasteboardPromiseKeeperProcPtr)(PasteboardRef pasteboard, PasteboardItemID item,
                                               PasteboardFlavorType flavorType, void *context);

enum {
    noPasteboardPromiseKeeperErr = -25136,
    badPasteboardIndexErr = -25134,
    badPasteboardItemErr = -25135,
    kPasteboardFlavorNoFlags = 0,
};

#define kPDPasteboardItem ((PasteboardItemID)1)

static id nsPasteboard(PasteboardRef pb)
{
    Class cls = objc_getClass("NSPasteboard");
    CFStringRef name = pb ? CFDictionaryGetValue(pb, CFSTR("name")) : NULL;

    if (cls == nil || name == NULL)
        return nil;
    if (CFEqual(name, CFSTR("com.apple.pasteboard.clipboard")))
        return ((id (*)(id, SEL))objc_msgSend)((id)cls, sel_registerName("generalPasteboard"));
    return ((id (*)(id, SEL, id))objc_msgSend)((id)cls, sel_registerName("pasteboardWithName:"), (id)name);
}

static CFArrayRef copyTypes(id nspb)
{
    CFArrayRef types = nspb ? (CFArrayRef)((id (*)(id, SEL))objc_msgSend)(nspb, sel_registerName("types")) : NULL;

    return types ? CFRetain(types) : CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
}

OSStatus PasteboardCreate(CFStringRef inName, PasteboardRef *outPasteboard)
{
    if (outPasteboard == NULL)
        return paramErr;
    PasteboardRef pb = CFDictionaryCreateMutable(kCFAllocatorDefault, 0, &kCFTypeDictionaryKeyCallBacks,
                                                 &kCFTypeDictionaryValueCallBacks);
    CFStringRef name = inName ? CFRetain(inName) : CFStringCreateWithFormat(NULL, NULL, CFSTR("com.puredarwin.pasteboard.%p"), pb);
    CFDictionarySetValue(pb, CFSTR("name"), name);
    CFRelease(name);
    *outPasteboard = pb;
    return noErr;
}

OSStatus PasteboardCopyName(PasteboardRef inPasteboard, CFStringRef *outName)
{
    CFStringRef name = inPasteboard ? CFDictionaryGetValue(inPasteboard, CFSTR("name")) : NULL;

    if (name == NULL || outName == NULL)
        return paramErr;
    *outName = CFRetain(name);
    return noErr;
}

OSStatus PasteboardClear(PasteboardRef inPasteboard)
{
    id nspb = nsPasteboard(inPasteboard);

    if (nspb == nil)
        return paramErr;
    ((long (*)(id, SEL))objc_msgSend)(nspb, sel_registerName("clearContents"));
    return noErr;
}

OSStatus PasteboardGetItemCount(PasteboardRef inPasteboard, ItemCount *outItemCount)
{
    CFArrayRef types;

    if (inPasteboard == NULL || outItemCount == NULL)
        return paramErr;
    types = copyTypes(nsPasteboard(inPasteboard));
    *outItemCount = CFArrayGetCount(types) > 0 ? 1 : 0;
    CFRelease(types);
    return noErr;
}

OSStatus PasteboardGetItemIdentifier(PasteboardRef inPasteboard, CFIndex inIndex, PasteboardItemID *outItem)
{
    ItemCount count = 0;

    if (outItem == NULL || PasteboardGetItemCount(inPasteboard, &count) != noErr)
        return paramErr;
    if (inIndex < 1 || (ItemCount)inIndex > count)
        return badPasteboardIndexErr;
    *outItem = kPDPasteboardItem;
    return noErr;
}

OSStatus PasteboardCopyItemFlavors(PasteboardRef inPasteboard, PasteboardItemID inItem, CFArrayRef *outFlavorTypes)
{
    if (inPasteboard == NULL || outFlavorTypes == NULL)
        return paramErr;
    if (inItem != kPDPasteboardItem)
        return badPasteboardItemErr;
    *outFlavorTypes = copyTypes(nsPasteboard(inPasteboard));
    return noErr;
}

OSStatus PasteboardGetItemFlavorFlags(PasteboardRef inPasteboard, PasteboardItemID inItem, PasteboardFlavorType inFlavorType,
                                      PasteboardFlavorFlags *outFlags)
{
    CFArrayRef types;
    Boolean present;

    if (inPasteboard == NULL || inFlavorType == NULL)
        return paramErr;
    if (inItem != kPDPasteboardItem)
        return badPasteboardItemErr;
    types = copyTypes(nsPasteboard(inPasteboard));
    present = CFArrayContainsValue(types, CFRangeMake(0, CFArrayGetCount(types)), inFlavorType);
    CFRelease(types);
    if (!present)
        return badPasteboardFlavorErr;
    if (outFlags)
        *outFlags = kPasteboardFlavorNoFlags;
    return noErr;
}

OSStatus PasteboardCopyItemFlavorData(PasteboardRef inPasteboard, PasteboardItemID inItem, PasteboardFlavorType inFlavorType,
                                      CFDataRef *outData)
{
    id nspb = nsPasteboard(inPasteboard);
    CFDataRef data;

    if (nspb == nil || inFlavorType == NULL || outData == NULL)
        return paramErr;
    if (inItem != kPDPasteboardItem)
        return badPasteboardItemErr;
    data = (CFDataRef)((id (*)(id, SEL, id))objc_msgSend)(nspb, sel_registerName("dataForType:"), (id)inFlavorType);
    if (data == NULL)
        return badPasteboardFlavorErr;
    *outData = CFRetain(data);
    return noErr;
}

// a promise is kept at once, NSPasteboard here has no lazy providers to defer it to
OSStatus PasteboardPutItemFlavor(PasteboardRef inPasteboard, PasteboardItemID inItem, PasteboardFlavorType inFlavorType,
                                 CFDataRef inData, PasteboardFlavorFlags inFlags)
{
    id nspb = nsPasteboard(inPasteboard);
    CFArrayRef types;

    if (nspb == nil || inFlavorType == NULL)
        return paramErr;
    if (inData == NULL) {
        CFDataRef keeper = CFDictionaryGetValue(inPasteboard, CFSTR("promiseKeeper"));
        CFDataRef context = CFDictionaryGetValue(inPasteboard, CFSTR("promiseContext"));
        PasteboardPromiseKeeperProcPtr proc;
        void *ctx = NULL;

        if (keeper == NULL)
            return noPasteboardPromiseKeeperErr;
        memcpy(&proc, CFDataGetBytePtr(keeper), sizeof(proc));
        if (context)
            memcpy(&ctx, CFDataGetBytePtr(context), sizeof(ctx));
        proc(inPasteboard, inItem, inFlavorType, ctx);
        return noErr;
    }
    types = CFArrayCreate(NULL, (const void **)&inFlavorType, 1, &kCFTypeArrayCallBacks);
    ((long (*)(id, SEL, id, id))objc_msgSend)(nspb, sel_registerName("addTypes:owner:"), (id)types, nil);
    CFRelease(types);
    if (!((BOOL (*)(id, SEL, id, id))objc_msgSend)(nspb, sel_registerName("setData:forType:"), (id)inData, (id)inFlavorType))
        return badPasteboardFlavorErr;
    return noErr;
}

OSStatus PasteboardSetPromiseKeeper(PasteboardRef inPasteboard, PasteboardPromiseKeeperProcPtr inPromiseKeeper, void *inContext)
{
    CFDataRef keeper, context;

    if (inPasteboard == NULL)
        return paramErr;
    keeper = CFDataCreate(NULL, (const UInt8 *)&inPromiseKeeper, sizeof(inPromiseKeeper));
    context = CFDataCreate(NULL, (const UInt8 *)&inContext, sizeof(inContext));
    CFDictionarySetValue(inPasteboard, CFSTR("promiseKeeper"), keeper);
    CFDictionarySetValue(inPasteboard, CFSTR("promiseContext"), context);
    CFRelease(keeper);
    CFRelease(context);
    return noErr;
}

// promises are kept when made, so none are ever outstanding
OSStatus PasteboardResolvePromises(PasteboardRef inPasteboard)
{
    return inPasteboard ? noErr : paramErr;
}

PasteboardSyncFlags PasteboardSynchronize(PasteboardRef inPasteboard)
{
    (void)inPasteboard;
    return 0;
}

// the paste location is set by the Finder for promised-file drops, no such drop exists here
OSStatus PasteboardCopyPasteLocation(PasteboardRef inPasteboard, CFURLRef *outPasteLocation)
{
    if (inPasteboard == NULL || outPasteLocation == NULL)
        return paramErr;
    CFURLRef url = CFDictionaryGetValue(inPasteboard, CFSTR("pasteLocation"));
    *outPasteLocation = url ? CFRetain(url) : NULL;
    return url ? noErr : badPasteboardFlavorErr;
}

OSStatus PasteboardSetPasteLocation(PasteboardRef inPasteboard, CFURLRef inPasteLocation)
{
    if (inPasteboard == NULL || inPasteLocation == NULL)
        return paramErr;
    CFDictionarySetValue(inPasteboard, CFSTR("pasteLocation"), inPasteLocation);
    return noErr;
}

// GetIconRef hands out no icons, so any ref here is invalid
OSStatus PlotIconRefInContext(void *inContext, const void *inRect, SInt16 inAlign, SInt16 inTransform,
                              const void *inLabelColor, UInt32 inFlags, void *inIconRef)
{
    return -2580; // invalidIconRefErr
}

// screen zoom, which PureDarwin does not provide
Boolean UAZoomEnabled(void)
{
    return false;
}

OSStatus UAZoomChangeFocus(const void *inRect, const void *inHighlightRect, UInt32 inType)
{
    (void)inHighlightRect;
    (void)inType;
    return inRect ? noErr : paramErr;
}

// this process is the only one the Process Manager can name
OSErr GetNextProcess(ProcessSerialNumber *psn)
{
    if (psn == NULL)
        return paramErr;
    if (psn->highLongOfPSN == 0 && psn->lowLongOfPSN == 0)
        return GetCurrentProcess(psn);
    *psn = (ProcessSerialNumber){ 0, 0 };
    return procNotFound;
}

OSStatus GetProcessForPID(pid_t pid, ProcessSerialNumber *psn)
{
    if (psn == NULL)
        return paramErr;
    if (pid != getpid())
        return procNotFound;
    return GetCurrentProcess(psn);
}

CFDictionaryRef ProcessInformationCopyDictionary(const ProcessSerialNumber *psn, UInt32 infoToReturn)
{
    if (!isCurrent(psn))
        return NULL;
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    long long pid = getpid();
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberLongLongType, &pid);
    CFDictionarySetValue(d, CFSTR("pid"), n);
    CFRelease(n);
    CFBundleRef bundle = CFBundleGetMainBundle();
    CFStringRef ident = bundle ? CFBundleGetIdentifier(bundle) : NULL;
    if (ident)
        CFDictionarySetValue(d, kCFBundleIdentifierKey, ident);
    char *path = executablePath();
    if (path) {
        CFStringRef s = CFStringCreateWithCString(NULL, path, kCFStringEncodingUTF8);
        if (s) {
            CFDictionarySetValue(d, kCFBundleExecutableKey, s);
            CFRelease(s);
        }
        free(path);
    }
    return d;
}

// ATS fonts are gone, a font file handed to it is registered with CoreText for this process
extern CFURLRef CFURLCreateFromFSRef(CFAllocatorRef allocator, const struct FSRef *fsRef);
extern bool CTFontManagerRegisterFontsForURL(CFURLRef fontURL, uint32_t scope, CFErrorRef *error);

OSStatus ATSFontActivateFromFileReference(const FSRef *file, UInt32 context, UInt32 format, void *reserved, OptionBits options,
                                          UInt32 *container)
{
    CFURLRef url = file ? CFURLCreateFromFSRef(NULL, file) : NULL;
    CFErrorRef error = NULL;

    if (container)
        *container = 0;
    if (url == NULL)
        return paramErr;
    bool ok = CTFontManagerRegisterFontsForURL(url, 1, &error);
    // 105: the file is registered already
    if (!ok && error && CFErrorGetCode(error) == 105)
        ok = true;
    if (error)
        CFRelease(error);
    CFRelease(url);
    if (ok && container)
        *container = 1;
    return ok ? noErr : -985; // kATSInvalidFontContainerAccess
}

// no voices are installed, so no channel ever opens
typedef struct SpeechChannelRecord *SpeechChannel;
enum { noSynthFound = -240 };

OSErr NewSpeechChannel(void *voice, SpeechChannel *channel)
{
    if (channel)
        *channel = NULL;
    return noSynthFound;
}

OSErr DisposeSpeechChannel(SpeechChannel channel) { return noSynthFound; }
OSErr SpeakCFString(SpeechChannel channel, CFStringRef string, CFDictionaryRef options) { return noSynthFound; }
OSErr StopSpeechAt(SpeechChannel channel, SInt32 where) { return noSynthFound; }
SInt16 SpeechBusy(void) { return 0; }
