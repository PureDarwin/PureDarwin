/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <CoreGraphics/CGDirectDisplay.h>
#import <CoreGraphics/CGDirectDisplay_puredarwin.h>
#import <CoreGraphics/CGEvent.h>
#import <CoreGraphics/CGColorSpace.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <pwd.h>
#include <unistd.h>
#if __has_include(<mach/port.h>)
#include <mach/port.h>
#else
// Argon's and the browser build's mach shim carry the port types in mach.h
#include <mach/mach.h>
#endif
#include <dlfcn.h>
#include <pthread.h>
#import <CoreFoundation/CFNumber.h>
#import <CoreFoundation/CFRuntime.h>
#include <dispatch/dispatch.h>
#import <CoreGraphics/CGDirectDisplayMetal.h>

#define PUREDARWIN_MAIN_DISPLAY_ID ((CGDirectDisplayID)1)

/* A CGDisplayModeRef is opaque, so it can simply carry the size. */
// a CF object like Apple's, so CFRetain, CFRelease and CF collections work on modes
struct CGDisplayMode {
    CFRuntimeBase base;
    size_t width;
    size_t height;
    double refresh;
    int32_t modeID;
};

static CFTypeID displayModeTypeID = _kCFRuntimeNotATypeID;
static const CFRuntimeClass displayModeClass = { 0, "CGDisplayMode", NULL, NULL, NULL, NULL, NULL, NULL, NULL };

CFTypeID CGDisplayModeGetTypeID(void) {
    static dispatch_once_t once;

    dispatch_once(&once, ^{
        displayModeTypeID = _CFRuntimeRegisterClass(&displayModeClass);
    });
    return displayModeTypeID;
}

static const struct CGDirectDisplayModeProvider *modeProvider;

struct reconfigurationCallback {
    CGDisplayReconfigurationCallBack callback;
    void *userInfo;
};

static struct reconfigurationCallback reconfigurationCallbacks[16];
static int reconfigurationCallbackCount;

static CGRect mainDisplayBounds = { { 0, 0 }, { 0, 0 } };

// the displays past the main one in the order they came, the window server's thread writes them while
// the app's threads read
#define EXTRA_DISPLAY_CAPACITY 15
static struct {
    CGDirectDisplayID display;
    CGRect bounds;
} extraDisplays[EXTRA_DISPLAY_CAPACITY];
static int extraDisplayCount;
static pthread_mutex_t extraDisplayLock = PTHREAD_MUTEX_INITIALIZER;

// false for the main display and one the window server never named
static bool extraDisplayBounds(CGDirectDisplayID display, CGRect *bounds) {
    bool found = false;

    pthread_mutex_lock(&extraDisplayLock);
    for (int i = 0; i < extraDisplayCount; i++) {
        if (extraDisplays[i].display != display)
            continue;
        if (bounds != NULL)
            *bounds = extraDisplays[i].bounds;
        found = true;
        break;
    }
    pthread_mutex_unlock(&extraDisplayLock);
    return found;
}

// set once a caller got the guessed size, so the real one is announced as a change
static bool guessedSizeHandedOut;
static void (*discoverer)(void);
static bool discovering;

static bool hasDisplayBounds(void) {
    return mainDisplayBounds.size.width > 0 && mainDisplayBounds.size.height > 0;
}

static void discoverDisplayBounds(void) {
    // the window server finds it, a process that sizes its screens first (Qt) would keep a guess
    if (!hasDisplayBounds() && discoverer != NULL && !discovering) {
        discovering = true;
        discoverer();
        discovering = false;
    }
}

static CGRect currentBounds(void) {
    discoverDisplayBounds();
    if (hasDisplayBounds())
        return mainDisplayBounds;

    /* Nothing has told us the real size yet. PUREDARWIN_DISPLAY_SIZE lets a
     * headless run pick one; otherwise assume a common desktop mode so
     * geometry maths stays sane instead of dividing by zero. */
    const char *env = getenv("PUREDARWIN_DISPLAY_SIZE");
    if (env != NULL) {
        int w = 0, h = 0;

        if (sscanf(env, "%dx%d", &w, &h) == 2 && w > 0 && h > 0) {
            return CGRectMake(0, 0, w, h);
        }
    }
    guessedSizeHandedOut = true;
    return CGRectMake(0, 0, 1920, 1080);
}

#if !defined(__wasm__)
CFDictionaryRef CGSessionCopyCurrentDictionary(void) {
    discoverDisplayBounds();
    if (!hasDisplayBounds())
        return NULL;

    uid_t uid = getuid();
    int64_t userID = uid;
    CFNumberRef number = CFNumberCreate(NULL, kCFNumberSInt64Type, &userID);
    if (number == NULL)
        return NULL;

    struct passwd entry, *result = NULL;
    char buffer[4096];
    CFStringRef name = NULL;
    if (getpwuid_r(uid, &entry, buffer, sizeof(buffer), &result) == 0 && result != NULL)
        name = CFStringCreateWithCString(NULL, entry.pw_name, kCFStringEncodingUTF8);

    const void *keys[] = { kCGSessionUserIDKey, kCGSessionUserNameKey };
    const void *values[] = { number, name };
    CFDictionaryRef session = CFDictionaryCreate(NULL, keys, values, name ? 2 : 1,
        &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    if (name != NULL)
        CFRelease(name);
    CFRelease(number);
    return session;
}
#endif

static void notifyReconfiguration(CGDirectDisplayID display, CGDisplayChangeSummaryFlags flags) {
    // copied so a callback can remove itself while we walk the list
    struct reconfigurationCallback copy[16];
    int count = reconfigurationCallbackCount;

    memcpy(copy, reconfigurationCallbacks, sizeof(copy));
    for (int i = 0; i < count; i++) {
        copy[i].callback(display, flags, copy[i].userInfo);
    }
}

extern void O2DisplaySetSubpixelLayout(int layout, int scale);
extern int O2DisplayGetSubpixelLayout(void);

void CGDirectDisplaySetSubpixelLayout(int layout, int scale) {
    O2DisplaySetSubpixelLayout(layout, scale);
}

int CGDirectDisplayGetSubpixelLayout(void) {
    return O2DisplayGetSubpixelLayout();
}

void CGDirectDisplaySetMainDisplayBounds(CGRect bounds) {
    CGRect old = mainDisplayBounds;

    if (CGRectEqualToRect(old, bounds))
        return;

    // the first size is discovery, unless someone already acted on the guess, and every later
    // one is a mode change
    bool announce = old.size.width > 0 || guessedSizeHandedOut;

    if (announce)
        notifyReconfiguration(PUREDARWIN_MAIN_DISPLAY_ID, kCGDisplayBeginConfigurationFlag);
    mainDisplayBounds = bounds;
    if (announce)
        notifyReconfiguration(PUREDARWIN_MAIN_DISPLAY_ID, kCGDisplaySetModeFlag | kCGDisplayDesktopShapeChangedFlag);
}

void CGDirectDisplaySetDisplayBounds(uint32_t display, CGRect bounds) {
    CGDisplayChangeSummaryFlags flags = 0;
    int i;

    if (display == kCGNullDirectDisplay || display == PUREDARWIN_MAIN_DISPLAY_ID)
        return;
    pthread_mutex_lock(&extraDisplayLock);
    for (i = 0; i < extraDisplayCount; i++) {
        if (extraDisplays[i].display == display)
            break;
    }
    if (i == extraDisplayCount) {
        if (extraDisplayCount < EXTRA_DISPLAY_CAPACITY) {
            extraDisplays[extraDisplayCount].display = display;
            extraDisplays[extraDisplayCount].bounds = bounds;
            extraDisplayCount++;
            flags = kCGDisplayAddFlag | kCGDisplayDesktopShapeChangedFlag;
        }
    } else if (!CGRectEqualToRect(extraDisplays[i].bounds, bounds)) {
        if (!CGSizeEqualToSize(extraDisplays[i].bounds.size, bounds.size))
            flags |= kCGDisplaySetModeFlag;
        if (!CGPointEqualToPoint(extraDisplays[i].bounds.origin, bounds.origin))
            flags |= kCGDisplayMovedFlag;
        flags |= kCGDisplayDesktopShapeChangedFlag;
        extraDisplays[i].bounds = bounds;
    }
    pthread_mutex_unlock(&extraDisplayLock);
    if (flags == 0)
        return;
    notifyReconfiguration(display, kCGDisplayBeginConfigurationFlag);
    notifyReconfiguration(display, flags);
}

void CGDirectDisplayRemoveDisplay(uint32_t display) {
    bool removed = false;

    pthread_mutex_lock(&extraDisplayLock);
    for (int i = 0; i < extraDisplayCount; i++) {
        if (extraDisplays[i].display != display)
            continue;
        memmove(&extraDisplays[i], &extraDisplays[i + 1], (extraDisplayCount - i - 1) * sizeof(extraDisplays[0]));
        extraDisplayCount--;
        removed = true;
        break;
    }
    pthread_mutex_unlock(&extraDisplayLock);
    if (!removed)
        return;
    notifyReconfiguration(display, kCGDisplayBeginConfigurationFlag);
    notifyReconfiguration(display, kCGDisplayRemoveFlag | kCGDisplayDesktopShapeChangedFlag);
}

void CGDirectDisplaySetModeProvider(const struct CGDirectDisplayModeProvider *provider) {
    modeProvider = provider;
}

void CGDirectDisplaySetDiscoverer(void (*discover)(void)) {
    discoverer = discover;
}

CGError CGDisplayRegisterReconfigurationCallback(CGDisplayReconfigurationCallBack callback, void *userInfo) {
    if (callback == NULL)
        return kCGErrorIllegalArgument;
    if (reconfigurationCallbackCount >= 16)
        return kCGErrorRangeCheck;

    reconfigurationCallbacks[reconfigurationCallbackCount].callback = callback;
    reconfigurationCallbacks[reconfigurationCallbackCount].userInfo = userInfo;
    reconfigurationCallbackCount++;
    return kCGErrorSuccess;
}

CGError CGDisplayRemoveReconfigurationCallback(CGDisplayReconfigurationCallBack callback, void *userInfo) {
    for (int i = 0; i < reconfigurationCallbackCount; i++) {
        if (reconfigurationCallbacks[i].callback != callback || reconfigurationCallbacks[i].userInfo != userInfo)
            continue;

        memmove(&reconfigurationCallbacks[i], &reconfigurationCallbacks[i + 1],
                (reconfigurationCallbackCount - i - 1) * sizeof(struct reconfigurationCallback));
        reconfigurationCallbackCount--;
        return kCGErrorSuccess;
    }
    return kCGErrorIllegalArgument;
}

static const struct CGDirectDisplayPointerProvider *pointerProvider;

void CGDirectDisplaySetPointerProvider(const struct CGDirectDisplayPointerProvider *provider) {
    pointerProvider = provider;
}

// decouples the cursor from mouse motion for mouse-look, the window server locks the pointer
// and mouse events then carry only deltas
CGError CGAssociateMouseAndMouseCursorPosition(boolean_t connected) {
    if (pointerProvider == NULL)
        return kCGErrorCannotComplete;
    return pointerProvider->associate(connected != 0) ? kCGErrorSuccess : kCGErrorFailure;
}

CGDirectDisplayID CGMainDisplayID(void) {
    return PUREDARWIN_MAIN_DISPLAY_ID;
}

CGError CGGetActiveDisplayList(uint32_t maxDisplays, CGDirectDisplayID *activeDisplays,
                               uint32_t *displayCount) {
    uint32_t count = 1;

    // the main display first, as on macOS, then the others in the order they came
    if (activeDisplays != NULL && maxDisplays >= 1) {
        activeDisplays[0] = PUREDARWIN_MAIN_DISPLAY_ID;
    }
    pthread_mutex_lock(&extraDisplayLock);
    for (int i = 0; i < extraDisplayCount; i++) {
        if (activeDisplays != NULL && count < maxDisplays)
            activeDisplays[count] = extraDisplays[i].display;
        count++;
    }
    pthread_mutex_unlock(&extraDisplayLock);
    if (displayCount != NULL) {
        *displayCount = (activeDisplays != NULL && count > maxDisplays) ? maxDisplays : count;
    }
    return kCGErrorSuccess;
}

CGError CGGetOnlineDisplayList(uint32_t maxDisplays, CGDirectDisplayID *onlineDisplays,
                               uint32_t *displayCount) {
    return CGGetActiveDisplayList(maxDisplays, onlineDisplays, displayCount);
}

// every display the test takes, the main one first
static CGError displaysMatching(bool (*test)(CGRect bounds, const void *what), const void *what, uint32_t maxDisplays,
                                CGDirectDisplayID *displays, uint32_t *matchingDisplayCount) {
    uint32_t count = 0;

    if (test(currentBounds(), what)) {
        if (displays != NULL && count < maxDisplays)
            displays[count] = PUREDARWIN_MAIN_DISPLAY_ID;
        count++;
    }
    pthread_mutex_lock(&extraDisplayLock);
    for (int i = 0; i < extraDisplayCount; i++) {
        if (!test(extraDisplays[i].bounds, what))
            continue;
        if (displays != NULL && count < maxDisplays)
            displays[count] = extraDisplays[i].display;
        count++;
    }
    pthread_mutex_unlock(&extraDisplayLock);
    if (matchingDisplayCount != NULL) {
        *matchingDisplayCount = (displays != NULL && count > maxDisplays) ? maxDisplays : count;
    }
    return kCGErrorSuccess;
}

static bool boundsIntersectRect(CGRect bounds, const void *what) {
    return CGRectIntersectsRect(bounds, *(const CGRect *)what);
}

static bool boundsContainPoint(CGRect bounds, const void *what) {
    return CGRectContainsPoint(bounds, *(const CGPoint *)what);
}

CGError CGGetDisplaysWithRect(CGRect rect, uint32_t maxDisplays, CGDirectDisplayID *displays,
                               uint32_t *matchingDisplayCount) {
    return displaysMatching(boundsIntersectRect, &rect, maxDisplays, displays, matchingDisplayCount);
}

CGError CGGetDisplaysWithPoint(CGPoint point, uint32_t maxDisplays, CGDirectDisplayID *displays,
                               uint32_t *matchingDisplayCount) {
    return displaysMatching(boundsContainPoint, &point, maxDisplays, displays, matchingDisplayCount);
}

// an id no display has gets an empty rectangle, as on macOS
CGRect CGDisplayBounds(CGDirectDisplayID display) {
    CGRect bounds;

    if (display == PUREDARWIN_MAIN_DISPLAY_ID)
        return currentBounds();
    if (extraDisplayBounds(display, &bounds))
        return bounds;
    return CGRectZero;
}

size_t CGDisplayPixelsWide(CGDirectDisplayID display) {
    return (size_t)CGDisplayBounds(display).size.width;
}

size_t CGDisplayPixelsHigh(CGDirectDisplayID display) {
    return (size_t)CGDisplayBounds(display).size.height;
}

CGColorSpaceRef CGDisplayCopyColorSpace(CGDirectDisplayID display) {
    return CGColorSpaceCreateDeviceRGB();
}

size_t CGDisplayBitsPerPixel(CGDirectDisplayID display) {
    // The same 32-bit BGRA scanout as CGDisplayModeCopyPixelEncoding.
    return (display == PUREDARWIN_MAIN_DISPLAY_ID || extraDisplayBounds(display, NULL)) ? 32 : 0;
}

static CGDisplayModeRef newMode(size_t width, size_t height, double refresh, int32_t modeID) {
    struct CGDisplayMode *mode = (struct CGDisplayMode *)_CFRuntimeCreateInstance(kCFAllocatorDefault,
        CGDisplayModeGetTypeID(), sizeof(struct CGDisplayMode) - sizeof(CFRuntimeBase), NULL);

    if (mode == NULL)
        return NULL;
    mode->width = width;
    mode->height = height;
    mode->refresh = refresh;
    mode->modeID = modeID;
    return mode;
}

CGDisplayModeRef CGDisplayCopyDisplayMode(CGDirectDisplayID display) {
    struct CGDirectDisplayModeInfo modes[64];
    CGRect bounds;
    int count;

    // the window server lists and switches the main display's modes, another one has its current size
    if (display != PUREDARWIN_MAIN_DISPLAY_ID) {
        if (!extraDisplayBounds(display, &bounds))
            return NULL;
        return newMode((size_t)bounds.size.width, (size_t)bounds.size.height, 60.0, 0);
    }
    bounds = currentBounds();
    count = modeProvider != NULL ? modeProvider->copyModes(modes, 64) : 0;

    // wl_output reports the new size before the head marks its mode current, the size decides
    for (int i = 0; i < count; i++) {
        if (modes[i].width == (size_t)bounds.size.width && modes[i].height == (size_t)bounds.size.height)
            return newMode(modes[i].width, modes[i].height, modes[i].refresh, modes[i].modeID);
    }
    return newMode((size_t)bounds.size.width, (size_t)bounds.size.height, 60.0, 0);
}

static const void *modeArrayRetain(CFAllocatorRef allocator, const void *value) {
    return CGDisplayModeRetain((CGDisplayModeRef)value);
}

static void modeArrayRelease(CFAllocatorRef allocator, const void *value) {
    CGDisplayModeRelease((CGDisplayModeRef)value);
}

CFArrayRef CGDisplayCopyAllDisplayModes(CGDirectDisplayID display, CFDictionaryRef options) {
    CFArrayCallBacks callbacks = { 0, modeArrayRetain, modeArrayRelease, NULL, NULL };
    struct CGDirectDisplayModeInfo modes[64];
    int count = modeProvider != NULL && display == PUREDARWIN_MAIN_DISPLAY_ID ? modeProvider->copyModes(modes, 64) : 0;
    CFMutableArrayRef result = CFArrayCreateMutable(kCFAllocatorDefault, 0, &callbacks);

    // without a compositor that lists modes the current one is all there is
    if (count == 0) {
        CGDisplayModeRef mode = CGDisplayCopyDisplayMode(display);

        if (mode != NULL)
            CFArrayAppendValue(result, mode);
        CGDisplayModeRelease(mode);
    }
    for (int i = 0; i < count; i++) {
        CGDisplayModeRef mode = newMode(modes[i].width, modes[i].height, modes[i].refresh, modes[i].modeID);

        CFArrayAppendValue(result, mode);
        CGDisplayModeRelease(mode);
    }
    return result;
}

// the mode the display had before the first switch, for CGRestorePermanentDisplayConfiguration
static int32_t permanentModeID = -1;

CGError CGDisplaySetDisplayMode(CGDirectDisplayID display, CGDisplayModeRef mode, CFDictionaryRef options) {
    if (mode == NULL)
        return kCGErrorIllegalArgument;
    if (modeProvider == NULL || display != PUREDARWIN_MAIN_DISPLAY_ID)
        return kCGErrorNotImplemented;
    if (permanentModeID < 0) {
        CGDisplayModeRef current = CGDisplayCopyDisplayMode(display);

        permanentModeID = current->modeID;
        CGDisplayModeRelease(current);
    }
    return modeProvider->setMode(mode->modeID) ? kCGErrorSuccess : kCGErrorFailure;
}

void CGRestorePermanentDisplayConfiguration(void) {
    if (permanentModeID >= 0 && modeProvider != NULL)
        modeProvider->setMode(permanentModeID);
    permanentModeID = -1;
}

const CFStringRef kCGDisplayShowDuplicateLowResolutionModes = CFSTR("kCGDisplayShowDuplicateLowResolutionModes");

// every mode the window server lists is a valid, safe mode, the current one is also the default
uint32_t CGDisplayModeGetIOFlags(CGDisplayModeRef mode) {
    if (mode == NULL)
        return 0;

    uint32_t flags = kDisplayModeValidFlag | kDisplayModeSafeFlag;
    CGRect bounds = currentBounds();

    if (mode->width == (size_t)bounds.size.width && mode->height == (size_t)bounds.size.height)
        flags |= kDisplayModeDefaultFlag;
    return flags;
}

// the compositor scans out 32-bit BGRA
CFStringRef CGDisplayModeCopyPixelEncoding(CGDisplayModeRef mode) {
    if (mode == NULL)
        return NULL;
    return CFStringCreateWithCString(kCFAllocatorDefault, IO32BitDirectPixels, kCFStringEncodingASCII);
}

// every display the window server named is on, none is mirrored, no EDID to read numbers from
boolean_t CGDisplayIsMain(CGDirectDisplayID display) {
    return display == PUREDARWIN_MAIN_DISPLAY_ID;
}

boolean_t CGDisplayIsActive(CGDirectDisplayID display) {
    return display == PUREDARWIN_MAIN_DISPLAY_ID || extraDisplayBounds(display, NULL);
}

boolean_t CGDisplayIsOnline(CGDirectDisplayID display) {
    return CGDisplayIsActive(display);
}

boolean_t CGDisplayIsAsleep(CGDirectDisplayID display) {
    return false;
}

CGDirectDisplayID CGDisplayMirrorsDisplay(CGDirectDisplayID display) {
    return kCGNullDirectDisplay;
}

uint32_t CGDisplayVendorNumber(CGDirectDisplayID display) {
    return 0;
}

uint32_t CGDisplayModelNumber(CGDirectDisplayID display) {
    return 0;
}

uint32_t CGDisplaySerialNumber(CGDirectDisplayID display) {
    return 0;
}

uint32_t CGDisplayUnitNumber(CGDirectDisplayID display) {
    return 0;
}

double CGDisplayRotation(CGDirectDisplayID display) {
    return 0;
}

// the framebuffer the compositor scans out through, found in the registry at run time so CoreGraphics
// doesn't link IOKit. Callers walk up from it to the PCI display device
io_service_t CGDisplayIOServicePort(CGDirectDisplayID display) {
    static io_service_t framebuffer;
    static dispatch_once_t once;

    if (display != PUREDARWIN_MAIN_DISPLAY_ID)
        return MACH_PORT_NULL;
    dispatch_once(&once, ^{
        void *iokit = dlopen("/System/Library/Frameworks/IOKit.framework/IOKit", RTLD_LAZY);
        CFMutableDictionaryRef (*matching)(const char *) = iokit ? dlsym(iokit, "IOServiceMatching") : NULL;
        io_service_t (*lookup)(mach_port_t, CFDictionaryRef) = iokit ? dlsym(iokit, "IOServiceGetMatchingService") : NULL;

        if (matching != NULL && lookup != NULL)
            framebuffer = lookup(MACH_PORT_NULL, matching("IOFramebuffer"));
    });
    return framebuffer;
}

CGOpenGLDisplayMask CGDisplayIDToOpenGLDisplayMask(CGDirectDisplayID display) {
    return display == PUREDARWIN_MAIN_DISPLAY_ID ? 1 : 0;
}

CGDirectDisplayID CGOpenGLDisplayMaskToDisplayID(CGOpenGLDisplayMask mask) {
    return (mask & 1) ? PUREDARWIN_MAIN_DISPLAY_ID : kCGNullDirectDisplay;
}

// capturing only records the state, the compositor keeps drawing other clients
static bool displaysCaptured;

CGError CGDisplayCapture(CGDirectDisplayID display) {
    if (display != PUREDARWIN_MAIN_DISPLAY_ID)
        return kCGErrorIllegalArgument;
    displaysCaptured = true;
    return kCGErrorSuccess;
}

CGError CGDisplayCaptureWithOptions(CGDirectDisplayID display, CGCaptureOptions options) {
    return CGDisplayCapture(display);
}

CGError CGDisplayRelease(CGDirectDisplayID display) {
    displaysCaptured = false;
    return kCGErrorSuccess;
}

CGError CGCaptureAllDisplays(void) {
    displaysCaptured = true;
    return kCGErrorSuccess;
}

CGError CGCaptureAllDisplaysWithOptions(CGCaptureOptions options) {
    return CGCaptureAllDisplays();
}

CGError CGReleaseAllDisplays(void) {
    displaysCaptured = false;
    return kCGErrorSuccess;
}

boolean_t CGDisplayIsCaptured(CGDirectDisplayID display) {
    return displaysCaptured && display == PUREDARWIN_MAIN_DISPLAY_ID;
}

// the level macOS puts its capture shield at, above everything apps can use
CGWindowLevel CGShieldingWindowLevel(void) {
    return 2147483630;
}

// gamma tables are kept per process, the compositor has no gamma ramp to apply them to yet
#define GAMMA_CAPACITY 256
static CGGammaValue gammaTable[3][GAMMA_CAPACITY];
static uint32_t gammaSamples;

uint32_t CGDisplayGammaTableCapacity(CGDirectDisplayID display) {
    return GAMMA_CAPACITY;
}

CGError CGSetDisplayTransferByTable(CGDirectDisplayID display, uint32_t tableSize, const CGGammaValue *redTable,
                                    const CGGammaValue *greenTable, const CGGammaValue *blueTable) {
    if (display != PUREDARWIN_MAIN_DISPLAY_ID || tableSize > GAMMA_CAPACITY)
        return kCGErrorIllegalArgument;
    if (tableSize && (redTable == NULL || greenTable == NULL || blueTable == NULL))
        return kCGErrorIllegalArgument;
    memcpy(gammaTable[0], redTable, tableSize * sizeof(CGGammaValue));
    memcpy(gammaTable[1], greenTable, tableSize * sizeof(CGGammaValue));
    memcpy(gammaTable[2], blueTable, tableSize * sizeof(CGGammaValue));
    gammaSamples = tableSize;
    return kCGErrorSuccess;
}

CGError CGGetDisplayTransferByTable(CGDirectDisplayID display, uint32_t capacity, CGGammaValue *redTable,
                                    CGGammaValue *greenTable, CGGammaValue *blueTable, uint32_t *sampleCount) {
    if (display != PUREDARWIN_MAIN_DISPLAY_ID)
        return kCGErrorIllegalArgument;

    uint32_t n = gammaSamples ? gammaSamples : GAMMA_CAPACITY;

    if (n > capacity)
        n = capacity;
    for (uint32_t i = 0; i < n; i++) {
        // until a table is set the ramp is linear
        CGGammaValue linear = (CGGammaValue)i / (CGGammaValue)((gammaSamples ? gammaSamples : GAMMA_CAPACITY) - 1);

        if (redTable) redTable[i] = gammaSamples ? gammaTable[0][i] : linear;
        if (greenTable) greenTable[i] = gammaSamples ? gammaTable[1][i] : linear;
        if (blueTable) blueTable[i] = gammaSamples ? gammaTable[2][i] : linear;
    }
    if (sampleCount)
        *sampleCount = n;
    return kCGErrorSuccess;
}

void CGDisplayRestoreColorSyncSettings(void) {
    gammaSamples = 0;
}

// posted events are never suppressed locally, there is no event tap path for them to echo through
CGError CGSetLocalEventsSuppressionInterval(CFTimeInterval seconds) {
    return kCGErrorSuccess;
}

// screen recording has no consent store, so it reads as not granted, like a fresh macOS install
bool CGPreflightScreenCaptureAccess(void) {
    return false;
}

bool CGRequestScreenCaptureAccess(void) {
    return false;
}

int32_t CGDisplayModeGetIODisplayModeID(CGDisplayModeRef mode) {
    return mode != NULL ? mode->modeID : 0;
}

bool CGDisplayModeIsUsableForDesktopGUI(CGDisplayModeRef mode) {
    return mode != NULL && mode->width >= 800 && mode->height >= 600;
}

size_t CGDisplayModeGetPixelWidth(CGDisplayModeRef mode) {
    return CGDisplayModeGetWidth(mode);
}

size_t CGDisplayModeGetPixelHeight(CGDisplayModeRef mode) {
    return CGDisplayModeGetHeight(mode);
}

CGDisplayModeRef CGDisplayModeRetain(CGDisplayModeRef mode) {
    if (mode != NULL)
        CFRetain(mode);
    return mode;
}

void CGDisplayModeRelease(CGDisplayModeRef mode) {
    if (mode != NULL)
        CFRelease(mode);
}

size_t CGDisplayModeGetWidth(CGDisplayModeRef mode) {
    return (mode != NULL) ? mode->width : 0;
}

size_t CGDisplayModeGetHeight(CGDisplayModeRef mode) {
    return (mode != NULL) ? mode->height : 0;
}

double CGDisplayModeGetRefreshRate(CGDisplayModeRef mode) {
    return mode != NULL ? mode->refresh : 0;
}

/* AppKit asks the window server for the front-to-back window order. Nothing
 * tracks global stacking yet, so each app is its own Wayland client and the
 * compositor owns the order, and this reports none. */
CFArrayRef CGSOrderedWindowNumbers(void) {
    return CFArrayCreate(kCFAllocatorDefault, NULL, 0, &kCFTypeArrayCallBacks);
}

// the values Apple's CGWindowLevelForKey returns, measured on macOS Sonoma
CGWindowLevel CGWindowLevelForKey(CGWindowLevelKey key) {
    static const int32_t levels[kCGNumberOfWindowLevelKeys] = {
        INT32_MIN, INT32_MIN + 1, INT32_MIN + 25, -20, 0,
        3, 3, 20, 24, 25, 8, 101, 500, 1000,
        INT32_MAX - 16, 102, 200, 19, INT32_MIN + 45, INT32_MAX - 17, 1500
    };

    if (key < 0 || key >= kCGNumberOfWindowLevelKeys) {
        return INT32_MIN;
    }
    return levels[key];
}

boolean_t CGDisplayIsBuiltin(CGDirectDisplayID display) {
    return false;
}

// no EDID reaches CoreGraphics yet, so the size assumes 96 dpi
CGSize CGDisplayScreenSize(CGDirectDisplayID display) {
    CGRect bounds = CGDisplayBounds(display);

    return CGSizeMake(bounds.size.width * 25.4 / 96, bounds.size.height * 25.4 / 96);
}

// Wayland moves no pointer, but a locked one takes the point as where it comes back on unlock
CGError CGWarpMouseCursorPosition(CGPoint newCursorPosition) {
    if (pointerProvider == NULL || !pointerProvider->warp(newCursorPosition))
        return kCGErrorCannotComplete;
    return kCGErrorSuccess;
}

// one hide on the shared count, which [NSCursor hide] also adds to, every display shows the one cursor
CGError CGDisplayHideCursor(CGDirectDisplayID display) {
    if (pointerProvider == NULL || pointerProvider->hide == NULL)
        return kCGErrorCannotComplete;
    pointerProvider->hide(true);
    return kCGErrorSuccess;
}

CGError CGDisplayShowCursor(CGDirectDisplayID display) {
    if (pointerProvider == NULL || pointerProvider->hide == NULL)
        return kCGErrorCannotComplete;
    pointerProvider->hide(false);
    return kCGErrorSuccess;
}

CGError CGDisplayMoveCursorToPoint(CGDirectDisplayID display, CGPoint point) {
    CGRect bounds = CGDisplayBounds(display);

    return CGWarpMouseCursorPosition(CGPointMake(bounds.origin.x + point.x, bounds.origin.y + point.y));
}

// the compositor draws no fades: a reservation is granted and a fade completes at once, as apps that fade around a
// mode switch expect
CGError CGAcquireDisplayFadeReservation(CGDisplayReservationInterval seconds, CGDisplayFadeReservationToken *token) {
    static CGDisplayFadeReservationToken next;

    if (token == NULL)
        return kCGErrorIllegalArgument;
    *token = ++next;
    return kCGErrorSuccess;
}

CGError CGDisplayFade(CGDisplayFadeReservationToken token, CGDisplayFadeInterval duration, CGDisplayBlendFraction startBlend,
    CGDisplayBlendFraction endBlend, float redBlend, float greenBlend, float blueBlend, boolean_t synchronous) {
    return token == kCGDisplayFadeReservationInvalidToken ? kCGErrorIllegalArgument : kCGErrorSuccess;
}

CGError CGReleaseDisplayFadeReservation(CGDisplayFadeReservationToken token) {
    return token == kCGDisplayFadeReservationInvalidToken ? kCGErrorIllegalArgument : kCGErrorSuccess;
}

// capture needs the compositor, so it fails like macOS without screen recording consent
CGImageRef CGDisplayCreateImage(CGDirectDisplayID display) {
    return NULL;
}

CGImageRef CGDisplayCreateImageForRect(CGDirectDisplayID display, CGRect rect) {
    return NULL;
}

const CFStringRef kCGDisplayStreamSourceRect = CFSTR("kCGDisplayStreamSourceRect");
const CFStringRef kCGDisplayStreamDestinationRect = CFSTR("kCGDisplayStreamDestinationRect");
const CFStringRef kCGDisplayStreamPreserveAspectRatio = CFSTR("kCGDisplayStreamPreserveAspectRatio");
const CFStringRef kCGDisplayStreamColorSpace = CFSTR("kCGDisplayStreamColorSpace");
const CFStringRef kCGDisplayStreamMinimumFrameTime = CFSTR("kCGDisplayStreamMinimumFrameTime");
const CFStringRef kCGDisplayStreamShowCursor = CFSTR("kCGDisplayStreamShowCursor");
const CFStringRef kCGDisplayStreamQueueDepth = CFSTR("kCGDisplayStreamQueueDepth");
const CFStringRef kCGDisplayStreamYCbCrMatrix = CFSTR("kCGDisplayStreamYCbCrMatrix");
const CFStringRef kCGDisplayStreamYCbCrMatrix_ITU_R_709_2 = CFSTR("kCGDisplayStreamYCbCrMatrix_ITU_R_709_2");
const CFStringRef kCGDisplayStreamYCbCrMatrix_ITU_R_601_4 = CFSTR("kCGDisplayStreamYCbCrMatrix_ITU_R_601_4");
const CFStringRef kCGDisplayStreamYCbCrMatrix_SMPTE_240M_1995 = CFSTR("kCGDisplayStreamYCbCrMatrix_SMPTE_240M_1995");

// no stream can be created, so the stream calls only see NULL and answer as for a stopped stream
CGDisplayStreamRef CGDisplayStreamCreate(CGDirectDisplayID display, size_t outputWidth, size_t outputHeight,
    int32_t pixelFormat, CFDictionaryRef properties, CGDisplayStreamFrameAvailableHandler handler) {
    return NULL;
}

CGDisplayStreamRef CGDisplayStreamCreateWithDispatchQueue(CGDirectDisplayID display, size_t outputWidth,
    size_t outputHeight, int32_t pixelFormat, CFDictionaryRef properties, dispatch_queue_t queue,
    CGDisplayStreamFrameAvailableHandler handler) {
    return NULL;
}

CGError CGDisplayStreamStart(CGDisplayStreamRef displayStream) {
    return kCGErrorIllegalArgument;
}

CGError CGDisplayStreamStop(CGDisplayStreamRef displayStream) {
    return kCGErrorIllegalArgument;
}

CFRunLoopSourceRef CGDisplayStreamGetRunLoopSource(CGDisplayStreamRef displayStream) {
    return NULL;
}

const CGRect *CGDisplayStreamUpdateGetRects(CGDisplayStreamUpdateRef updateRef,
    CGDisplayStreamUpdateRectType rectType, size_t *rectCount) {
    if (rectCount != NULL) {
        *rectCount = 0;
    }
    return NULL;
}

// the one display is driven by the system default Metal device. Metal is looked up at run time so
// CoreGraphics doesn't pull the GPU stack into every process
id<MTLDevice> CGDirectDisplayCopyCurrentMetalDevice(CGDirectDisplayID display) {
    if (display != PUREDARWIN_MAIN_DISPLAY_ID)
        return nil;

    id (*create)(void) = (id (*)(void))dlsym(RTLD_DEFAULT, "MTLCreateSystemDefaultDevice");

    if (create == NULL) {
        void *metal = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_LAZY);

        if (metal != NULL)
            create = (id (*)(void))dlsym(metal, "MTLCreateSystemDefaultDevice");
    }
    return create != NULL ? create() : nil;
}

// a display configuration is only a token: a mode change is made when it is asked for, the rest of a
// configuration (mirroring, origins) has nothing to apply to, so completing one only decides whether it outlives the app
struct _CGDisplayConfig { int unused; };

CGError CGBeginDisplayConfiguration(CGDisplayConfigRef *config) {
    if (config == NULL)
        return kCGErrorIllegalArgument;
    *config = calloc(1, sizeof(struct _CGDisplayConfig));
    return *config ? kCGErrorSuccess : kCGErrorFailure;
}

CGError CGCancelDisplayConfiguration(CGDisplayConfigRef config) {
    free(config);
    return kCGErrorSuccess;
}

CGError CGCompleteDisplayConfiguration(CGDisplayConfigRef config, CGConfigureOption option) {
    if (config == NULL)
        return kCGErrorIllegalArgument;
    if (option != kCGConfigureForAppOnly && modeProvider != NULL)
        modeProvider->keepMode();
    free(config);
    return kCGErrorSuccess;
}

CGError CGConfigureDisplayWithDisplayMode(CGDisplayConfigRef config, CGDirectDisplayID display, CGDisplayModeRef mode,
                                          CFDictionaryRef options) {
    if (config == NULL || mode == NULL)
        return kCGErrorIllegalArgument;
    return CGDisplaySetDisplayMode(display, mode, options);
}

// the event source state is not kept here: combining and suppression filters are accepted and have no effect
CGError CGEnableEventStateCombining(boolean_t doCombineState) {
    return kCGErrorSuccess;
}

CGError CGSetLocalEventsFilterDuringSuppressionState(uint32_t filter, uint32_t state) {
    return kCGErrorSuccess;
}

CFUUIDRef CGDisplayCreateUUIDFromDisplayID(CGDirectDisplayID display) {
    CFUUIDBytes bytes = {
        0x50, 0x44, 0x44, 0x49, 0x53, 0x50, 0x4c, 0x59,
        0x00, 0x00, 0x00, 0x00,
        (uint8_t)(display >> 24), (uint8_t)(display >> 16),
        (uint8_t)(display >> 8), (uint8_t)display
    };
    return CFUUIDCreateFromUUIDBytes(kCFAllocatorDefault, bytes);
}

// what the pointer moved since the last call
void CGGetLastMouseDelta(int32_t *deltaX, int32_t *deltaY) {
    static CGPoint last;
    static bool known;
    CGEventRef event = CGEventCreate(NULL);
    CGPoint now = event != NULL ? CGEventGetLocation(event) : last;

    if (event != NULL)
        CFRelease(event);
    if (deltaX != NULL)
        *deltaX = known ? (int32_t)(now.x - last.x) : 0;
    if (deltaY != NULL)
        *deltaY = known ? (int32_t)(now.y - last.y) : 0;
    last = now;
    known = true;
}

// the older calls describe a mode as a dictionary. The caller does not own them, so the last answers are kept here
static CFDictionaryRef modeDictionary(CGDisplayModeRef mode) {
    int32_t width = (int32_t)mode->width, height = (int32_t)mode->height, bpp = 32, samples = 3, bits = 8, row = width * 4;
    CFMutableDictionaryRef d = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    const struct { CFStringRef key; const int32_t *value; } numbers[] = {
        { CFSTR("Width"), &width }, { CFSTR("Height"), &height }, { CFSTR("Mode"), &mode->modeID },
        { CFSTR("BitsPerPixel"), &bpp }, { CFSTR("SamplesPerPixel"), &samples }, { CFSTR("BitsPerSample"), &bits },
        { CFSTR("kCGDisplayBytesPerRow"), &row },
    };

    for (size_t i = 0; i < sizeof(numbers) / sizeof(numbers[0]); i++) {
        CFNumberRef n = CFNumberCreate(NULL, kCFNumberSInt32Type, numbers[i].value);

        CFDictionarySetValue(d, numbers[i].key, n);
        CFRelease(n);
    }
    CFNumberRef refresh = CFNumberCreate(NULL, kCFNumberDoubleType, &mode->refresh);
    CFDictionarySetValue(d, CFSTR("RefreshRate"), refresh);
    CFRelease(refresh);
    CFDictionarySetValue(d, CFSTR("UsableForDesktopGUI"), CGDisplayModeIsUsableForDesktopGUI(mode) ? kCFBooleanTrue : kCFBooleanFalse);
    return d;
}

CFArrayRef CGDisplayAvailableModes(CGDirectDisplayID display) {
    static CFArrayRef kept;
    static dispatch_once_t once;

    if (display != PUREDARWIN_MAIN_DISPLAY_ID)
        return NULL;
    dispatch_once(&once, ^{
        CFArrayRef modes = CGDisplayCopyAllDisplayModes(display, NULL);
        CFMutableArrayRef list = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);

        for (CFIndex i = 0; modes != NULL && i < CFArrayGetCount(modes); i++) {
            CFDictionaryRef d = modeDictionary((CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i));

            CFArrayAppendValue(list, d);
            CFRelease(d);
        }
        if (modes != NULL)
            CFRelease(modes);
        kept = list;
    });
    return kept;
}

CFDictionaryRef CGDisplayCurrentMode(CGDirectDisplayID display) {
    static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    static CFMutableArrayRef kept;
    CGDisplayModeRef mode = CGDisplayCopyDisplayMode(display);

    if (mode == NULL)
        return NULL;
    CFDictionaryRef d = modeDictionary(mode), result = NULL;
    CGDisplayModeRelease(mode);
    pthread_mutex_lock(&lock);
    if (kept == NULL)
        kept = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    // one entry per mode ever seen, so an answer given out before stays valid
    CFIndex at = CFArrayGetFirstIndexOfValue(kept, CFRangeMake(0, CFArrayGetCount(kept)), d);
    if (at == kCFNotFound) {
        at = CFArrayGetCount(kept);
        CFArrayAppendValue(kept, d);
    }
    result = CFArrayGetValueAtIndex(kept, at);
    pthread_mutex_unlock(&lock);
    CFRelease(d);
    return result;
}
