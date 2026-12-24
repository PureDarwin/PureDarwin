// CGExtras.m - CoreGraphics calls Chromium makes beyond the drawing core: color matching, glyph runs at positions,
// display queries and the private window-server connection calls, which PD's window server does not offer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <CoreGraphics/CoreGraphics.h>
#include <CoreFoundation/CFLogUtilities.h>
#include <objc/runtime.h>
#include <mach/mach.h>
#include <dlfcn.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/param.h>
#include <sys/sysctl.h>

enum { kCGErrorFailureCode = 1000, kCGErrorNotImplementedCode = 1004 };

CFStringRef CGColorSpaceCopyName(CGColorSpaceRef space)
{
    CFStringRef name = space ? CGColorSpaceGetName(space) : NULL;
    return name ? CFRetain(name) : NULL;
}

// profiles are not parsed, the space is the alternate or the device one with that many components
CGColorSpaceRef CGColorSpaceCreateICCBased(size_t nComponents, const CGFloat *range, CGDataProviderRef profile,
                                           CGColorSpaceRef alternate)
{
    if (alternate)
        return CGColorSpaceRetain(alternate);
    switch (nComponents) {
    case 1:
        return CGColorSpaceCreateDeviceGray();
    case 3:
        return CGColorSpaceCreateDeviceRGB();
    case 4:
        return CGColorSpaceCreateDeviceCMYK();
    }
    return NULL;
}

// a profile is checked for its header and data space, then the device space with that many components stands in for
// it: the profile's curves and primaries are not applied
CGColorSpaceRef CGColorSpaceCreateWithICCData(CFTypeRef data)
{
    if (data == NULL || CFGetTypeID(data) != CFDataGetTypeID())
        return NULL;
    const UInt8 *p = CFDataGetBytePtr((CFDataRef)data);
    if (CFDataGetLength((CFDataRef)data) < 128 || memcmp(p + 36, "acsp", 4) != 0)
        return NULL;
    if (memcmp(p + 16, "RGB ", 4) == 0)
        return CGColorSpaceCreateDeviceRGB();
    if (memcmp(p + 16, "GRAY", 4) == 0)
        return CGColorSpaceCreateDeviceGray();
    if (memcmp(p + 16, "CMYK", 4) == 0)
        return CGColorSpaceCreateDeviceCMYK();
    return NULL;
}

// components carry over unchanged, gray widens to RGB, anything else can not be matched
CGColorRef CGColorCreateCopyByMatchingToColorSpace(CGColorSpaceRef space, CGColorRenderingIntent intent, CGColorRef color,
                                                   CFDictionaryRef options)
{
    if (space == NULL || color == NULL)
        return NULL;
    size_t from = CGColorGetNumberOfComponents(color), to = CGColorSpaceGetNumberOfComponents(space) + 1;
    const CGFloat *c = CGColorGetComponents(color);
    if (from == to)
        return CGColorCreate(space, c);
    if (from == 2 && to == 4) {
        CGFloat rgba[4] = { c[0], c[0], c[0], c[1] };
        return CGColorCreate(space, rgba);
    }
    return NULL;
}

void CGContextShowGlyphsAtPositions(CGContextRef context, const CGGlyph *glyphs, const CGPoint *positions, size_t count)
{
    // positions are in text space, the text matrix with its translation maps them to user space
    CGAffineTransform matrix = CGContextGetTextMatrix(context);

    for (size_t i = 0; i < count; i++) {
        CGPoint origin = CGPointApplyAffineTransform(positions[i], matrix);

        CGContextShowGlyphsAtPoint(context, origin.x, origin.y, &glyphs[i], 1);
    }
    CGContextSetTextMatrix(context, matrix);
}

int CGPDFPageGetRotationAngle(CGPDFPageRef page)
{
    return 0;
}

boolean_t CGDisplayIsInMirrorSet(CGDirectDisplayID display)
{
    return 0;
}

boolean_t CGDisplayUsesForceToGray(void)
{
    return 0;
}

bool CGFontRenderingGetFontSmoothingDisabled(void)
{
    return false;
}

// no queued window server events to take one from
CGEventRef CGEventCreateNextEvent(int connection)
{
    return NULL;
}

// a region is its bounding rectangle, kept as data so it can be released like other CF objects
CFTypeRef CGRegionCreateWithRect(CGRect rect)
{
    return CFDataCreate(NULL, (const UInt8 *)&rect, sizeof(rect));
}

int CGSMainConnectionID(void)
{
    return 1;
}

// one connection serves every thread
int CGSDefaultConnectionForThread(void)
{
    return CGSMainConnectionID();
}

// the compositor cannot blur what is behind a window. The arguments are those of WezTerm's declaration
int CGSSetWindowBackgroundBlurRadius(int connection, NSInteger window, int64_t radius)
{
    return kCGErrorNotImplementedCode;
}

int CGSGetEventPort(int connection, mach_port_t *port)
{
    if (port)
        *port = MACH_PORT_NULL;
    return kCGErrorFailureCode;
}

int CGSSetWindowAlpha(int connection, int window, float alpha)
{
    return kCGErrorNotImplementedCode;
}

int CGSSetWindowWarp(int connection, int window, int width, int height, const void *mesh)
{
    return kCGErrorNotImplementedCode;
}

int CGSSetWindowCaptureExcludeShape(int connection, int window, CFTypeRef region)
{
    return kCGErrorNotImplementedCode;
}

// there are no system-wide symbolic hot keys (Mission Control, Spotlight), so none is enabled or has a value
bool CGSIsSymbolicHotKeyEnabled(int hotKey)
{
    return false;
}

int CGSSetSymbolicHotKeyEnabled(int hotKey, bool enabled)
{
    return kCGErrorNotImplementedCode;
}

int CGSGetSymbolicHotKeyValue(int hotKey, uint16_t *keyEquivalent, uint16_t *virtualKeyCode, uint64_t *modifiers)
{
    if (keyEquivalent)
        *keyEquivalent = 0;
    if (virtualKeyCode)
        *virtualKeyCode = 0;
    if (modifiers)
        *modifiers = 0;
    return kCGErrorFailureCode;
}

// global hot keys are always delivered, the only mode there is
int CGSGetGlobalHotKeyOperatingMode(int connection, int *mode)
{
    if (mode)
        *mode = 0;
    return 0;
}

int CGSSetGlobalHotKeyOperatingMode(int connection, int mode)
{
    return mode == 0 ? 0 : kCGErrorNotImplementedCode;
}

// the window server sends no notifications, so a registered procedure is never called
int CGSRegisterNotifyProc(void *proc, int type, void *context)
{
    return 0;
}

int CGSRemoveNotifyProc(void *proc, int type, void *context)
{
    return 0;
}

// drawing straight into an IOSurface is not offered, callers fall back to a bitmap context
CGContextRef CGIOSurfaceContextCreate(void *surface, size_t width, size_t height, size_t bitsPerComponent, size_t bitsPerPixel,
                                      CGColorSpaceRef space, CGBitmapInfo bitmapInfo)
{
    return NULL;
}

// the older names of the ICC calls, a profile is its data
CGColorSpaceRef CGColorSpaceCreateWithICCProfile(CFDataRef data)
{
    return CGColorSpaceCreateWithICCData(data);
}

CFDataRef CGColorSpaceCopyICCProfile(CGColorSpaceRef space)
{
    return CGColorSpaceCopyICCData(space);
}

// the compositor draws the cursor as an overlay of its own, shown unless an app hides it over its window
boolean_t CGCursorIsVisible(void)
{
    return 1;
}

boolean_t CGCursorIsDrawnInFramebuffer(void)
{
    return 0;
}

boolean_t CGDisplayUsesOpenGLAcceleration(CGDirectDisplayID display)
{
    (void)display;
    return 1;
}

// the window server reports no refreshed rectangles, so a registered callback is kept but never called
CGError CGRegisterScreenRefreshCallback(CGScreenRefreshCallback callback, void *userInfo)
{
    (void)callback;
    (void)userInfo;
    return kCGErrorSuccess;
}

void CGUnregisterScreenRefreshCallback(CGScreenRefreshCallback callback, void *userInfo)
{
    (void)callback;
    (void)userInfo;
}

// a rect with its origin moved so width and height are not negative
CGRect CGRectStandardize(CGRect rect)
{
    if (rect.size.width < 0) {
        rect.origin.x += rect.size.width;
        rect.size.width = -rect.size.width;
    }
    if (rect.size.height < 0) {
        rect.origin.y += rect.size.height;
        rect.size.height = -rect.size.height;
    }
    return rect;
}

bool CGAffineTransformEqualToTransform(CGAffineTransform t1, CGAffineTransform t2)
{
    return t1.a == t2.a && t1.b == t2.b && t1.c == t2.c && t1.d == t2.d && t1.tx == t2.tx && t1.ty == t2.ty;
}

CGPathRef CGPathCreateWithEllipseInRect(CGRect rect, const CGAffineTransform *transform)
{
    CGMutablePathRef path = CGPathCreateMutable();
    CGPathAddEllipseInRect(path, transform, rect);
    return path;
}

CGPathRef CGPathCreateCopyByTransformingPath(CGPathRef path, const CGAffineTransform *transform)
{
    if (path == NULL)
        return NULL;
    CGMutablePathRef copy = CGPathCreateMutable();
    CGPathAddPath(copy, transform, path);
    return copy;
}

CGDataConsumerRef CGDataConsumerRetain(CGDataConsumerRef consumer)
{
    return consumer ? (CGDataConsumerRef)[(id)consumer retain] : NULL;
}

CGDataProviderRef CGDataProviderCreateWithFilename(const char *filename)
{
    if (filename == NULL)
        return NULL;
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(NULL, (const UInt8 *)filename, (CFIndex)strlen(filename), false);
    CGDataProviderRef provider = url ? CGDataProviderCreateWithURL(url) : NULL;
    if (url)
        CFRelease(url);
    return provider;
}

typedef struct {
    unsigned int version;
    const void *(*getBytePointer)(void *info);
    void (*releaseBytePointer)(void *info, const void *pointer);
    size_t (*getBytesAtPosition)(void *info, void *buffer, off_t pos, size_t cnt);
    void (*releaseInfo)(void *info);
} PDDataProviderDirectCallbacks;

// the bytes are read once into a data object, after which the callbacks are no longer needed
CGDataProviderRef CGDataProviderCreateDirect(void *info, off_t size, const PDDataProviderDirectCallbacks *callbacks)
{
    if (callbacks == NULL || size < 0)
        return NULL;
    CFMutableDataRef data = CFDataCreateMutable(NULL, 0);
    CFDataSetLength(data, (CFIndex)size);
    UInt8 *bytes = CFDataGetMutableBytePtr(data);
    const void *direct = callbacks->getBytePointer ? callbacks->getBytePointer(info) : NULL;
    if (direct) {
        memcpy(bytes, direct, (size_t)size);
        if (callbacks->releaseBytePointer)
            callbacks->releaseBytePointer(info, direct);
    } else if (callbacks->getBytesAtPosition) {
        off_t pos = 0;
        while (pos < size) {
            size_t n = callbacks->getBytesAtPosition(info, bytes + pos, pos, (size_t)(size - pos));
            if (n == 0)
                break;
            pos += (off_t)n;
        }
        CFDataSetLength(data, (CFIndex)pos);
    }
    if (callbacks->releaseInfo)
        callbacks->releaseInfo(info);
    CGDataProviderRef provider = CGDataProviderCreateWithCFData(data);
    CFRelease(data);
    return provider;
}

// the image repeated from the rect's origin across the clip, in user space
void CGContextDrawTiledImage(CGContextRef c, CGRect rect, CGImageRef image)
{
    if (c == NULL || image == NULL || rect.size.width <= 0 || rect.size.height <= 0)
        return;
    CGRect clip = CGContextGetClipBoundingBox(c);
    double x0 = rect.origin.x + floor((CGRectGetMinX(clip) - rect.origin.x) / rect.size.width) * rect.size.width;
    double y0 = rect.origin.y + floor((CGRectGetMinY(clip) - rect.origin.y) / rect.size.height) * rect.size.height;
    for (double y = y0; y < CGRectGetMaxY(clip); y += rect.size.height)
        for (double x = x0; x < CGRectGetMaxX(clip); x += rect.size.width)
            CGContextDrawImage(c, CGRectMake(x, y, rect.size.width, rect.size.height), image);
}

// a PDF context writing to the file at url
CGContextRef CGPDFContextCreateWithURL(CFURLRef url, const CGRect *mediaBox, CFDictionaryRef auxiliaryInfo)
{
    CGDataConsumerRef consumer = url ? CGDataConsumerCreateWithURL(url) : NULL;
    if (consumer == NULL)
        return NULL;
    CGContextRef context = CGPDFContextCreate(consumer, mediaBox, auxiliaryInfo);
    CGDataConsumerRelease(consumer);
    return context;
}

// single desktop space for apps (e.g. kitty) querying which Spaces hold a window
CFArrayRef CGSCopySpacesForWindows(int connection, int mask, CFArrayRef windowIDs)
{
    (void)connection;
    (void)mask;
    (void)windowIDs;
    int64_t space = 1;
    CFNumberRef num = CFNumberCreate(kCFAllocatorDefault, kCFNumberSInt64Type, &space);
    CFArrayRef arr = CFArrayCreate(kCFAllocatorDefault, (const void **)&num, 1, &kCFTypeArrayCallBacks);
    CFRelease(num);
    return arr;
}

// that space is always the active one, and every window is on it already
uint64_t CGSGetActiveSpace(int connection)
{
    (void)connection;
    return 1;
}

static int allOnlySpace(CFArrayRef spaces)
{
    for (CFIndex i = 0; spaces && i < CFArrayGetCount(spaces); i++) {
        CFTypeRef number = CFArrayGetValueAtIndex(spaces, i);
        int64_t space = 0;

        if (CFGetTypeID(number) != CFNumberGetTypeID() || !CFNumberGetValue(number, kCFNumberSInt64Type, &space) || space != 1)
            return 0;
    }
    return 1;
}

void CGSAddWindowsToSpaces(int connection, CFArrayRef windows, CFArrayRef spaces)
{
    (void)connection;
    (void)windows;
    if (!allOnlySpace(spaces))
        CFLog(kCFLogLevelWarning, CFSTR("CGSAddWindowsToSpaces: there is one space, windows stay on it"));
}

// a window cannot leave the only space
void CGSRemoveWindowsFromSpaces(int connection, CFArrayRef windows, CFArrayRef spaces)
{
    (void)connection;
    (void)windows;
    (void)spaces;
}

// the name CPSSetProcessName gave, NULL for none: AppKit shows it in the menu bar
char *PDCGProcessName;

// private, known from Eclipse SWT's public sources: OS.java declares int CPSSetProcessName(int[] psn, long name), and
// Display.java passes the current process and the app's name in UTF-8 before NSApplication exists
int CPSSetProcessName(const uint32_t *psn, const char *name)
{
    enum { parameterError = -50, noMemory = -108, noProcess = -600, currentProcess = 2 };

    if (name == NULL || *name == 0 || [NSString stringWithUTF8String:name] == nil)
        return parameterError;
    if (psn == NULL || psn[0] != 0 || psn[1] != currentProcess)
        return noProcess;
    char *copy = strdup(name);
    if (copy == NULL)
        return noMemory;
    free(PDCGProcessName);
    PDCGProcessName = copy;

    // the kernel keeps the name for other processes, the Dock and Activity read it there. It takes 31 bytes
    char shown[2 * MAXCOMLEN];
    size_t n = strlen(name);
    if (n >= sizeof(shown))
        for (n = sizeof(shown) - 1; n > 0 && (name[n] & 0xC0) == 0x80; n--) {}
    memcpy(shown, name, n);
    shown[n] = 0;
    sysctlbyname("kern.procname", NULL, NULL, shown, n + 1);

    // only when there is one, sharedApplication would make it before the app makes its own subclass
    id *app = (id *)dlsym(RTLD_DEFAULT, "NSApp");
    if (app != NULL && [*app respondsToSelector:@selector(_pdProcessNameChanged)])
        [*app performSelector:@selector(_pdProcessNameChanged)];
    return 0;
}

// the bounds of one of this process's own windows, asked of AppKit, which CoreGraphics does not link. The window
// server tells nothing about others
@interface NSObject (PDWindowBounds)
+ (id)sharedApplication;
- (id)windowWithWindowNumber:(NSInteger)number;
- (id)contentView;
- (CGRect)frame;
@end

static id ownWindow(int window)
{
    Class application = objc_lookUpClass("NSApplication");

    return application && window > 0 ? [[application sharedApplication] windowWithWindowNumber:window] : nil;
}

int CGSGetWindowBounds(int connection, int window, CGRect *bounds)
{
    id found = ownWindow(window);

    if (!bounds || !found)
        return kCGErrorIllegalArgument;
    // from the top left of the main display, AppKit counts from its bottom left
    *bounds = [found frame];
    bounds->origin.y = CGDisplayBounds(CGMainDisplayID()).size.height - CGRectGetMaxY(*bounds);
    return kCGErrorSuccess;
}

// a window has the one surface, its content view
int CGSGetSurfaceBounds(int connection, int window, int surface, CGRect *bounds)
{
    id found = ownWindow(window);

    if (!bounds || !found)
        return kCGErrorIllegalArgument;
    bounds->origin = CGPointZero;
    bounds->size = [[found contentView] frame].size;
    return kCGErrorSuccess;
}

int CGSForceShowCursor(int connection)
{
    return CGDisplayShowCursor(CGMainDisplayID());
}

// QuickDraw's cursor calls
void HideCursor(void)
{
    CGDisplayHideCursor(CGMainDisplayID());
}

void ShowCursor(void)
{
    CGDisplayShowCursor(CGMainDisplayID());
}

// the arrow is what the pointer starts as
void InitCursor(void)
{
}
