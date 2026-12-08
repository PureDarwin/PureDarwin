// JavaRuntimeSupport.m - the JRSUI control calls and JRSFont helpers Java's AWT draws and measures with
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A control is a mutable dictionary of string keys and values, a renderer draws one into a CGContext. The key table,
// the value each setter stores and the accepted ranges were measured on a Mac with a probe program that only called
// the framework from outside, see pd-jrs-observed-macos15.txt. Drawing is flat Aqua-style shapes made here: the
// Mac draws with its artwork catalog, which this system does not have. Scroll bar hit testing and part geometry
// are this file's own layout, their signatures are inferred and not fully confirmed.

#import <Foundation/Foundation.h>
#import <CoreGraphics/CoreGraphics.h>
#import <CoreText/CoreText.h>
#include <stdio.h>
#include <math.h>

static CFStringRef const kFlipped = CFSTR("is.flipped");

static CFStringRef const sKeys[] = {
    NULL, CFSTR("widget"), CFSTR("state"), CFSTR("size"), CFSTR("direction"), CFSTR("kCUIOrientationKey"),
    CFSTR("kCUIVerticalAlignmentKey"), CFSTR("kCUIHorizontalAlignmentKey"), CFSTR("kCUIPositionKey"), CFSTR("pressedpart"),
    CFSTR("kCUIVariantKey"), CFSTR("windowtype"), CFSTR("focus"), CFSTR("indiconly"), CFSTR("noindicator"),
    CFSTR("kCUINothingToScrollKey"), CFSTR("arrowsonly"), CFSTR("borders only"), CFSTR("kCUISegmentTrailingSeparatorKey"),
    CFSTR("max"), CFSTR("value"), CFSTR("animstart"), CFSTR("animend"), CFSTR("animframe"), CFSTR("kCUIThumbProportionKey"),
    CFSTR("JavaCUIThumbStartKey"), CFSTR("kCUIWindowFrameDrawClippedKey"), CFSTR("kCUIWindowFrameDrawTitleSeparatorKey"),
    CFSTR("kCUIWindowFrameUnifiedTitleBarHeightKey"), CFSTR("kCUISegmentLeadingSeparatorKey"),
    CFSTR("kCUIPresentationStateKey"), CFSTR("kCUIUserInterfaceLayoutDirectionKey"),
};

CFStringRef JRSUIGetKey(int index)
{
    return index >= 1 && index < (int)(sizeof sKeys / sizeof *sKeys) ? sKeys[index] : NULL;
}

// the value a setter stores for each accepted constant, index 0 is never accepted
#define T(...) (CFStringRef[]){ NULL, __VA_ARGS__ }
static CFStringRef const *const sWidget = T(
    CFSTR("widget.background"), CFSTR("bevelbutton"), CFSTR("bevelbuttoninset"), CFSTR("bevelbuttonround"), CFSTR("checkbox"),
    CFSTR("combobox"), CFSTR("kCUIWidgetButtonComboBoxInset"), CFSTR("disclosurebutton"), CFSTR("listheader"), CFSTR("littlearrows"),
    CFSTR("popdownbutton"), CFSTR("popdownbutton.inset"), CFSTR("popdownbutton"), CFSTR("popupbutton"), CFSTR("popupbutton.inset"),
    CFSTR("popupbutton"), CFSTR("pushbutton"), CFSTR("pushbutton.scopeselector"), CFSTR("kCUIWidgetButtonPushScope2"),
    CFSTR("kCUIWidgetButtonPushTextured"), CFSTR("pushbutton.inlay"), CFSTR("kCUIWidgetButtonPushInset2"), CFSTR("radiobutton"),
    CFSTR("roundbutton"), CFSTR("kCUIWidgetButtonRoundHelp"), CFSTR("roundbutton.inset"), CFSTR("kCUIWidgetButtonRoundInset2"),
    CFSTR("buttonsearchfieldcancel"), CFSTR("buttonsearchfieldfind"), CFSTR("segmentedbutton"), CFSTR("kCUIWidgetButtonSegmentedInset"),
    CFSTR("kCUIWidgetButtonSegmentedInset2"), CFSTR("kCUIWidgetButtonSegmentedSCurve"), CFSTR("kCUIWidgetButtonSegmentedTextured"),
    CFSTR("kCUIWidgetButtonSegmentedSCurve"), CFSTR("dial"), CFSTR("kCUIWidgetDisclosureTriangle"), CFSTR("grabber"),
    CFSTR("separator"), CFSTR("splitter"), CFSTR("widget.focus"), CFSTR("group"), CFSTR("groupsecondary"), CFSTR("listbox"),
    CFSTR("placard"), CFSTR("textfield"), CFSTR("textfieldround"), CFSTR("well"), CFSTR("growbox"), CFSTR("growboxtextured"),
    CFSTR("gradient"), CFSTR("kCUIWidgetMenu"), CFSTR("kCUIWidgetMenuItem"), CFSTR("kCUIWidgetMenuBar"), CFSTR("kCUIWidgetMenuTitle"),
    CFSTR("kCUIWidgetProgressBar"), CFSTR("kCUIWidgetIndeterminateBar"), CFSTR("relevance"), CFSTR("widget.progressSpinner"),
    CFSTR("scrollbar"), CFSTR("widget.scrollColumnSizer"), CFSTR("slider"), CFSTR("kCUIWidgetSliderThumb"),
    CFSTR("widget.Synchronization"), CFSTR("tab"), CFSTR("titlebarclose"), CFSTR("titlebarcollapse"), CFSTR("titlebarzoom"),
    CFSTR("titlebartoolbar"), CFSTR("kCUIWidgetToolbarItemWell"), CFSTR("kCUIWidgetWindowFrame"));
static CFStringRef const *const sSize = T(CFSTR("mini"), CFSTR("small"), CFSTR("regular"), CFSTR("large"));
static CFStringRef const *const sState = T(CFSTR("normal"), CFSTR("inactive"), CFSTR("disabled"), CFSTR("pressed"), CFSTR("pulsed"),
                                           CFSTR("rollover"), CFSTR("drag"));
static CFStringRef const *const sDirection = T(CFSTR("nodir"), CFSTR("up"), CFSTR("down"), CFSTR("left"), CFSTR("right"),
                                               CFSTR("up"), CFSTR("down"), CFSTR("right"), CFSTR("left"));
static CFStringRef const *const sOrientation = T(CFSTR("kCUIOrientHorizontal"), CFSTR("kCUIOrientVertical"));
static CFStringRef const *const sVariant = T(CFSTR("variant.withmenuglyph"), CFSTR("kCUIVariantMenuPopup"),
    CFSTR("kCUIVariantMenuPulldown"), CFSTR("kCUIVariantMenuHierarchical"), CFSTR("kCUIVariantGradientListBackgroundEven"),
    CFSTR("kCUIVariantGradientListBackgroundOdd"), CFSTR("kCUIVariantGradientSideBar"), CFSTR("kCUIVariantGradientSideBarSelection"),
    CFSTR("variant.gradient.FinderSideBar"));
static CFStringRef const *const sWindowType = T(CFSTR("regularwin"), CFSTR("utilwin.variant2"), CFSTR("utilwin.variant1"));
static CFStringRef const *const sAlignH = T(CFSTR("kCUIAlignmentMinimum"), CFSTR("kCUIAlignmentCenter"), CFSTR("kCUIAlignmentMaximum"));
static CFStringRef const *const sAlignV = T(CFSTR("kCUIAlignmentMaximum"), CFSTR("kCUIAlignmentCenter"), CFSTR("kCUIAlignmentMinimum"));
static CFStringRef const *const sPosition = T(CFSTR("kCUISegmentPositionFirst"), CFSTR("kCUISegmentPositionMiddle"),
                                              CFSTR("kCUISegmentPositionLast"), CFSTR("kCUISegmentPositionOnly"));
static const int sPressedPart[] = { -1, 0, 0, 1, 2, 3, 4, 5, 6 };

// a constant outside the accepted range is reported on stderr and changes nothing
static void put(CFMutableDictionaryRef c, CFStringRef key, CFStringRef const *table, int count, int v)
{
    if (c == NULL)
        return;
    if (v < 1 || v > count) {
        fprintf(stderr, "name: unknown constant: %d", v);
        return;
    }
    CFDictionarySetValue(c, key, table[v]);
}

typedef CFMutableDictionaryRef JRSUIControlRef;

JRSUIControlRef JRSUIControlCreate(int flipped)
{
    CFMutableDictionaryRef c = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    int f = flipped ? 1 : 0;
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &f);

    CFDictionarySetValue(c, kFlipped, n);
    CFRelease(n);
    return c;
}

void JRSUIControlRelease(JRSUIControlRef c) { if (c) CFRelease(c); }

void JRSUIControlSetWidget(JRSUIControlRef c, int v) { put(c, sKeys[1], sWidget, 71, v); }
void JRSUIControlSetState(JRSUIControlRef c, int v) { put(c, sKeys[2], sState, 7, v); }
void JRSUIControlSetSize(JRSUIControlRef c, int v) { put(c, sKeys[3], sSize, 4, v); }
void JRSUIControlSetDirection(JRSUIControlRef c, int v) { put(c, sKeys[4], sDirection, 9, v); }
void JRSUIControlSetOrientation(JRSUIControlRef c, int v) { put(c, sKeys[5], sOrientation, 2, v); }
void JRSUIControlSetAlignmentVertical(JRSUIControlRef c, int v) { put(c, sKeys[6], sAlignV, 3, v); }
void JRSUIControlSetAlignmentHorizontal(JRSUIControlRef c, int v) { put(c, sKeys[7], sAlignH, 3, v); }
void JRSUIControlSetSegmentPosition(JRSUIControlRef c, int v) { put(c, sKeys[8], sPosition, 4, v); }
void JRSUIControlSetVariant(JRSUIControlRef c, int v) { put(c, sKeys[10], sVariant, 9, v); }
void JRSUIControlSetWindowType(JRSUIControlRef c, int v) { put(c, sKeys[11], sWindowType, 3, v); }

void JRSUIControlSetScrollBarPart(JRSUIControlRef c, int v)
{
    if (c == NULL)
        return;
    if (v < 1 || v > 8) {
        fprintf(stderr, "name: unknown constant: %d", v);
        return;
    }
    int p = sPressedPart[v];
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &p);
    CFDictionarySetValue(c, sKeys[9], n);
    CFRelease(n);
}

// 0 stores the arrow width of 5 under "max", anything else stores 0, as measured
void JRSUIControlSetShowArrows(JRSUIControlRef c, int v)
{
    int m = v ? 0 : 5;
    CFNumberRef n = CFNumberCreate(NULL, kCFNumberIntType, &m);

    if (c)
        CFDictionarySetValue(c, sKeys[19], n);
    CFRelease(n);
}

// animating marks the start and end times, as strings of seconds since 2001
void JRSUIControlSetAnimating(JRSUIControlRef c, int v)
{
    static CFAbsoluteTime start;
    if (c == NULL || !v)
        return;
    if (start == 0)
        start = CFAbsoluteTimeGetCurrent();
    CFStringRef s = CFStringCreateWithFormat(NULL, NULL, CFSTR("%.16g"), start);
    CFStringRef e = CFStringCreateWithFormat(NULL, NULL, CFSTR("%.16g"), CFAbsoluteTimeGetCurrent());

    CFDictionarySetValue(c, sKeys[21], s);
    CFDictionarySetValue(c, sKeys[22], e);
    CFRelease(s);
    CFRelease(e);
}

// the value is kept as given, a NULL value is a programming error as it is on the Mac
void JRSUIControlSetValueByKey(JRSUIControlRef c, CFStringRef key, CFTypeRef value)
{
    if (c && key && value)
        CFDictionarySetValue(c, key, value);
}

// the system setting for jumping the thumb to the clicked spot reads as off
int JRSUIControlShouldScrollToClick(void) { return 0; }

// ---- drawing

@interface _JRSUIRenderer : NSObject
- (void)draw:(JRSUIControlRef)control inContext:(CGContextRef)ctx withBounds:(CGRect)bounds;
@end

static double numberFor(CFDictionaryRef c, CFStringRef key, double dflt)
{
    CFTypeRef v = CFDictionaryGetValue(c, key);
    double d = dflt;

    if (v && CFGetTypeID(v) == CFNumberGetTypeID())
        CFNumberGetValue(v, kCFNumberDoubleType, &d);
    else if (v && CFGetTypeID(v) == CFStringGetTypeID())
        d = CFStringGetDoubleValue(v);
    return d;
}

static BOOL is(CFDictionaryRef c, CFStringRef key, CFStringRef value)
{
    CFTypeRef v = CFDictionaryGetValue(c, key);
    return v && CFGetTypeID(v) == CFStringGetTypeID() && CFEqual(v, value);
}

static void roundRect(CGContextRef g, CGRect r, CGFloat rad)
{
    if (rad > r.size.width / 2) rad = r.size.width / 2;
    if (rad > r.size.height / 2) rad = r.size.height / 2;
    CGContextBeginPath(g);
    CGContextMoveToPoint(g, CGRectGetMinX(r) + rad, CGRectGetMinY(r));
    CGContextAddArcToPoint(g, CGRectGetMaxX(r), CGRectGetMinY(r), CGRectGetMaxX(r), CGRectGetMaxY(r), rad);
    CGContextAddArcToPoint(g, CGRectGetMaxX(r), CGRectGetMaxY(r), CGRectGetMinX(r), CGRectGetMaxY(r), rad);
    CGContextAddArcToPoint(g, CGRectGetMinX(r), CGRectGetMaxY(r), CGRectGetMinX(r), CGRectGetMinY(r), rad);
    CGContextAddArcToPoint(g, CGRectGetMinX(r), CGRectGetMinY(r), CGRectGetMaxX(r), CGRectGetMinY(r), rad);
    CGContextClosePath(g);
}

static void panel(CGContextRef g, CGRect r, CGFloat rad, CGFloat face, CGFloat border, CGFloat alpha)
{
    roundRect(g, CGRectInset(r, 0.5, 0.5), rad);
    CGContextSetGrayFillColor(g, face, alpha);
    CGContextFillPath(g);
    roundRect(g, CGRectInset(r, 0.5, 0.5), rad);
    CGContextSetGrayStrokeColor(g, border, alpha);
    CGContextSetLineWidth(g, 1);
    CGContextStrokePath(g);
}

static CGRect centered(CGRect b, CGFloat w, CGFloat h)
{
    return CGRectMake(CGRectGetMidX(b) - w / 2, CGRectGetMidY(b) - h / 2, w, h);
}

// scroll bar layout shared by drawing and the part queries: the track, the thumb in it
static void scrollGeometry(CFDictionaryRef c, CGRect b, CGRect *thumb)
{
    BOOL vertical = is(c, sKeys[5], CFSTR("kCUIOrientVertical"));
    double max = numberFor(c, sKeys[19], 100), value = numberFor(c, sKeys[20], 0), prop = numberFor(c, sKeys[24], 0.25);
    double span = vertical ? b.size.height : b.size.width, len = span * prop, start;

    if (max <= 0) max = 1;
    if (len < 18) len = 18;
    if (len > span) len = span;
    start = (value / max);
    if (start < 0) start = 0;
    if (start > 1) start = 1;
    start *= span - len;
    *thumb = vertical ? CGRectMake(b.origin.x, b.origin.y + start, b.size.width, len)
                      : CGRectMake(b.origin.x + start, b.origin.y, len, b.size.height);
}

@implementation _JRSUIRenderer
- (void)draw:(JRSUIControlRef)c inContext:(CGContextRef)g withBounds:(CGRect)b
{
    if (c == NULL || g == NULL)
        return;
    CFTypeRef wv = CFDictionaryGetValue(c, sKeys[1]);
    if (wv == NULL)
        return;
    NSString *w = (NSString *)wv;
    BOOL off = is(c, sKeys[2], CFSTR("disabled")) || is(c, sKeys[2], CFSTR("inactive"));
    BOOL down = is(c, sKeys[2], CFSTR("pressed"));
    CGFloat alpha = off ? 0.5 : 1, face = down ? 0.82 : 1, edge = 0.62;
    double value = numberFor(c, sKeys[20], 0);

    CGContextSaveGState(g);
    if ([w isEqual:@"checkbox"] || [w isEqual:@"radiobutton"]) {
        BOOL radio = [w isEqual:@"radiobutton"];
        CGRect box = centered(b, 14, 14);

        if (radio) {
            CGContextAddEllipseInRect(g, CGRectInset(box, 0.5, 0.5));
            CGContextSetGrayFillColor(g, face, alpha);
            CGContextFillPath(g);
            CGContextAddEllipseInRect(g, CGRectInset(box, 0.5, 0.5));
            CGContextSetGrayStrokeColor(g, edge, alpha);
            CGContextStrokePath(g);
            if (value > 0) {
                CGContextAddEllipseInRect(g, CGRectInset(box, 4, 4));
                CGContextSetRGBFillColor(g, 0, 0.48, 1, alpha);
                CGContextFillPath(g);
            }
        } else {
            panel(g, box, 3, value > 0 ? 0.0 : face, edge, alpha);
            if (value > 0) {
                roundRect(g, CGRectInset(box, 0.5, 0.5), 3);
                CGContextSetRGBFillColor(g, 0, 0.48, 1, alpha);
                CGContextFillPath(g);
                CGContextSetGrayStrokeColor(g, 1, alpha);
                CGContextSetLineWidth(g, 2);
                CGContextMoveToPoint(g, box.origin.x + 3, CGRectGetMidY(box));
                CGContextAddLineToPoint(g, box.origin.x + 6, CGRectGetMidY(box) + (value == 2 ? 0 : 3));
                CGContextAddLineToPoint(g, CGRectGetMaxX(box) - 3, CGRectGetMidY(box) - (value == 2 ? 0 : 3));
                CGContextStrokePath(g);
            }
        }
    } else if ([w hasPrefix:@"pushbutton"] || [w hasPrefix:@"bevelbutton"] || [w hasPrefix:@"popupbutton"] ||
               [w hasPrefix:@"popdownbutton"] || [w isEqual:@"combobox"] || [w hasPrefix:@"roundbutton"] ||
               [w hasPrefix:@"kCUIWidgetButton"]) {
        BOOL round = [w hasPrefix:@"roundbutton"];
        BOOL pulsed = is(c, sKeys[2], CFSTR("pulsed"));

        panel(g, b, round ? b.size.height / 2 : 5, pulsed ? 0.45 : face, edge, alpha);
        if (pulsed) {
            roundRect(g, CGRectInset(b, 0.5, 0.5), 5);
            CGContextSetRGBFillColor(g, 0, 0.48, 1, alpha);
            CGContextFillPath(g);
        }
    } else if ([w hasPrefix:@"textfield"] || [w isEqual:@"listbox"] || [w isEqual:@"well"]) {
        BOOL round = [w isEqual:@"textfieldround"];

        CGContextSetGrayFillColor(g, 1, alpha);
        if (round) {
            roundRect(g, CGRectInset(b, 0.5, 0.5), b.size.height / 2);
            CGContextFillPath(g);
            roundRect(g, CGRectInset(b, 0.5, 0.5), b.size.height / 2);
            CGContextSetGrayStrokeColor(g, edge, alpha);
            CGContextStrokePath(g);
        } else {
            CGContextFillRect(g, b);
            CGContextSetGrayStrokeColor(g, edge, alpha);
            CGContextStrokeRect(g, CGRectInset(b, 0.5, 0.5));
        }
    } else if ([w isEqual:@"scrollbar"]) {
        CGRect thumb;

        scrollGeometry(c, b, &thumb);
        CGContextSetGrayFillColor(g, 0.96, alpha);
        CGContextFillRect(g, b);
        if (!is(c, sKeys[15], CFSTR("1")) && numberFor(c, sKeys[15], 0) == 0) {
            roundRect(g, CGRectInset(thumb, 2, 2), 4);
            CGContextSetGrayFillColor(g, down ? 0.45 : 0.6, alpha);
            CGContextFillPath(g);
        }
    } else if ([w isEqual:@"slider"] || [w isEqual:@"kCUIWidgetSliderThumb"]) {
        double max = numberFor(c, sKeys[19], 100);
        BOOL vertical = is(c, sKeys[5], CFSTR("kCUIOrientVertical"));
        CGFloat knob = 14, frac = max > 0 ? fmin(fmax(value / max, 0), 1) : 0;

        if ([w isEqual:@"slider"]) {
            CGRect groove = vertical ? centered(b, 4, b.size.height) : centered(b, b.size.width, 4);

            roundRect(g, groove, 2);
            CGContextSetGrayFillColor(g, 0.8, alpha);
            CGContextFillPath(g);
        }
        CGRect k = vertical ? CGRectMake(CGRectGetMidX(b) - knob / 2, b.origin.y + frac * (b.size.height - knob), knob, knob)
                            : CGRectMake(b.origin.x + frac * (b.size.width - knob), CGRectGetMidY(b) - knob / 2, knob, knob);
        CGContextAddEllipseInRect(g, CGRectInset(k, 0.5, 0.5));
        CGContextSetGrayFillColor(g, face, alpha);
        CGContextFillPath(g);
        CGContextAddEllipseInRect(g, CGRectInset(k, 0.5, 0.5));
        CGContextSetGrayStrokeColor(g, edge, alpha);
        CGContextStrokePath(g);
    } else if ([w isEqual:@"kCUIWidgetProgressBar"] || [w isEqual:@"kCUIWidgetIndeterminateBar"] || [w isEqual:@"relevance"]) {
        double max = numberFor(c, sKeys[19], 1);
        CGRect bar = centered(b, b.size.width, MIN(b.size.height, 6));
        BOOL indet = [w isEqual:@"kCUIWidgetIndeterminateBar"];
        CGFloat frac = indet ? 0.3 : (max > 0 ? fmin(fmax(value / max, 0), 1) : 0);
        CGFloat start = indet ? fmod(numberFor(c, sKeys[23], 0) / 20, 1) * (1 - frac) : 0;

        roundRect(g, bar, 3);
        CGContextSetGrayFillColor(g, 0.88, alpha);
        CGContextFillPath(g);
        if (frac > 0) {
            roundRect(g, CGRectMake(bar.origin.x + start * bar.size.width, bar.origin.y, frac * bar.size.width, bar.size.height), 3);
            CGContextSetRGBFillColor(g, 0, 0.48, 1, alpha);
            CGContextFillPath(g);
        }
    } else if ([w isEqual:@"tab"] || [w isEqual:@"group"] || [w isEqual:@"groupsecondary"] || [w isEqual:@"placard"] ||
               [w isEqual:@"listheader"]) {
        panel(g, b, [w isEqual:@"tab"] ? 4 : ([w isEqual:@"group"] || [w isEqual:@"groupsecondary"] ? 5 : 0),
              [w isEqual:@"groupsecondary"] ? 0.97 : 0.94, 0.72, alpha);
    } else if ([w isEqual:@"separator"] || [w isEqual:@"splitter"]) {
        CGContextSetGrayStrokeColor(g, 0.75, alpha);
        if (b.size.width >= b.size.height) {
            CGContextMoveToPoint(g, CGRectGetMinX(b), CGRectGetMidY(b));
            CGContextAddLineToPoint(g, CGRectGetMaxX(b), CGRectGetMidY(b));
        } else {
            CGContextMoveToPoint(g, CGRectGetMidX(b), CGRectGetMinY(b));
            CGContextAddLineToPoint(g, CGRectGetMidX(b), CGRectGetMaxY(b));
        }
        CGContextStrokePath(g);
    } else if ([w isEqual:@"widget.focus"]) {
        roundRect(g, CGRectInset(b, 1, 1), 4);
        CGContextSetRGBStrokeColor(g, 0, 0.48, 1, 0.55);
        CGContextSetLineWidth(g, 3);
        CGContextStrokePath(g);
    } else if ([w hasPrefix:@"titlebar"]) {
        CGRect dot = centered(b, 12, 12);
        CGFloat r = 0.85, gr = 0.3, bl = 0.3;

        if ([w isEqual:@"titlebarcollapse"]) { r = 0.95; gr = 0.75; bl = 0.25; }
        if ([w isEqual:@"titlebarzoom"]) { r = 0.3; gr = 0.78; bl = 0.3; }
        CGContextAddEllipseInRect(g, dot);
        CGContextSetRGBFillColor(g, off ? 0.8 : r, off ? 0.8 : gr, off ? 0.8 : bl, 1);
        CGContextFillPath(g);
    } else if ([w isEqual:@"littlearrows"]) {
        CGContextSetGrayFillColor(g, 0.3, alpha);
        for (int i = 0; i < 2; i++) {
            CGFloat y = CGRectGetMidY(b) + (i ? 3 : -3), d = i ? -1 : 1;

            CGContextMoveToPoint(g, CGRectGetMidX(b) - 3, y);
            CGContextAddLineToPoint(g, CGRectGetMidX(b) + 3, y);
            CGContextAddLineToPoint(g, CGRectGetMidX(b), y + d * 3);
            CGContextFillPath(g);
        }
    }
    CGContextRestoreGState(g);
}
@end

void *JRSUIRendererCreate(void)
{
    return [[_JRSUIRenderer alloc] init];
}

// the bounds travel by value, as the Java runtime's calls show (four doubles on the stack: 0, 0, 591, 20 for a bar)
void JRSUIControlDraw(void *renderer, JRSUIControlRef control, CGContextRef ctx, CGRect bounds)
{
    if (renderer == NULL || control == NULL)
        return;
    [(_JRSUIRenderer *)renderer draw:control inContext:ctx withBounds:bounds];
}

// scroll bar parts as this file numbers them: 1 none, 2 thumb, 3 the track before the thumb, 4 the track after it
CGRect JRSUIControlGetScrollBarPartBounds(JRSUIControlRef c, CGRect bounds, int part)
{
    CGRect thumb;
    BOOL vertical;

    if (c == NULL)
        return CGRectZero;
    vertical = is(c, sKeys[5], CFSTR("kCUIOrientVertical"));
    scrollGeometry(c, bounds, &thumb);
    switch (part) {
    case 2: return thumb;
    case 3: return vertical ? CGRectMake(bounds.origin.x, bounds.origin.y, bounds.size.width, thumb.origin.y - bounds.origin.y)
                            : CGRectMake(bounds.origin.x, bounds.origin.y, thumb.origin.x - bounds.origin.x, bounds.size.height);
    case 4: return vertical ? CGRectMake(bounds.origin.x, CGRectGetMaxY(thumb), bounds.size.width, CGRectGetMaxY(bounds) - CGRectGetMaxY(thumb))
                            : CGRectMake(CGRectGetMaxX(thumb), bounds.origin.y, CGRectGetMaxX(bounds) - CGRectGetMaxX(thumb), bounds.size.height);
    }
    return CGRectZero;
}

int JRSUIControlGetHitPart(JRSUIControlRef c, CGRect bounds, CGPoint point)
{
    for (int part = 2; part <= 4; part++) {
        if (CGRectContainsPoint(JRSUIControlGetScrollBarPartBounds(c, bounds, part), point))
            return part;
    }
    return 1;
}

// where a point falls along the track as a fraction of the room the thumb can move in
double JRSUIControlGetScrollBarOffsetFor(JRSUIControlRef c, CGRect bounds, CGPoint point)
{
    CGRect thumb;
    BOOL vertical = c && is(c, sKeys[5], CFSTR("kCUIOrientVertical"));
    double room, pos;

    if (c == NULL)
        return 0;
    scrollGeometry(c, bounds, &thumb);
    room = (vertical ? bounds.size.height - thumb.size.height : bounds.size.width - thumb.size.width);
    pos = vertical ? point.y - bounds.origin.y - thumb.size.height / 2 : point.x - bounds.origin.x - thumb.size.width / 2;
    return room > 0 ? fmin(fmax(pos / room, 0), 1) : 0;
}

// ---- fonts: a style is a small bit set, 2 smooths glyphs, 4 positions them at fractional offsets

int JRSFontGetRenderingStyleForHints(int antialiasHint, int fractionalHint)
{
    if (fractionalHint == 1)
        return 0;
    return antialiasHint == 2 ? 7 : 3;
}

int JRSFontStyleUsesFractionalMetrics(int style) { return ((style >> 2) & 3) == 1; }
int JRSFontAlignStyleForFractionalMeasurement(int style) { return style | 3; }

extern void CGContextSetShouldSmoothFonts(CGContextRef, bool) __attribute__((weak_import));
extern void CGContextSetShouldSubpixelPositionFonts(CGContextRef, bool) __attribute__((weak_import));

void JRSFontSetRenderingStyleOnContext(CGContextRef ctx, int style)
{
    if (ctx == NULL)
        return;
    CGContextSetShouldAntialias(ctx, true);
    if (CGContextSetShouldSmoothFonts)
        CGContextSetShouldSmoothFonts(ctx, (style & 2) != 0);
    if (CGContextSetShouldSubpixelPositionFonts)
        CGContextSetShouldSubpixelPositionFonts(ctx, (style & 4) != 0);
}

// the font itself when it covers the characters, else a font that does, NULL when none does
CTFontRef JRSFontCreateFallbackFontForCharacters(CTFontRef font, const UniChar *chars, long count)
{
    CGGlyph glyphs[16];
    long n = count > 16 ? 16 : count;
    CTFontRef f = NULL;

    if (font == NULL || chars == NULL || n <= 0)
        return NULL;
    if (CTFontGetGlyphsForCharacters(font, chars, glyphs, n))
        return (CTFontRef)CFRetain(font);
    CFStringRef s = CFStringCreateWithCharacters(NULL, chars, n);
    f = CTFontCreateForString(font, s, CFRangeMake(0, n));
    CFRelease(s);
    if (f && !CTFontGetGlyphsForCharacters(f, chars, glyphs, n)) {
        CFRelease(f);
        f = NULL;
    }
    return f;
}

// the argument shapes were recorded from the Java runtime's own calls: the font, a pointer to the 2x3 matrix (size and
// flip), the style, the glyphs and their count, with a rectangle coming back through the caller's return slot (a fixed
// 176 bytes below the matrix whatever the count). It is one box around all of the glyphs, from the font scaled to one
// unit first so a font made at any size gives the same box, then carried through the matrix
CGRect JRSFontGetBoundingBoxesForGlyphsAndStyle(CTFontRef font, const CGAffineTransform *matrix, int style,
                                                const CGGlyph *glyphs, size_t count, CGRect *bboxes)
{
    CGRect total = CGRectNull;
    CGFloat size;
    CGRect *tmp;

    (void)style;
    if (font == NULL || glyphs == NULL || count == 0)
        return CGRectZero;
    size = CTFontGetSize(font);
    tmp = bboxes ? bboxes : (CGRect *)malloc(sizeof(CGRect) * count);
    if (tmp == NULL)
        return CGRectZero;
    CTFontGetBoundingRectsForGlyphs(font, kCTFontOrientationDefault, glyphs, tmp, (CFIndex)count);
    for (size_t i = 0; i < count; i++) {
        CGRect r = tmp[i];
        if (size > 0)
            r = CGRectApplyAffineTransform(r, CGAffineTransformMakeScale(1 / size, 1 / size));
        if (matrix != NULL)
            r = CGRectApplyAffineTransform(r, *matrix);
        if (bboxes)
            bboxes[i] = r;
        if (r.size.width > 0 || r.size.height > 0)
            total = CGRectIsNull(total) ? r : CGRectUnion(total, r);
    }
    if (!bboxes)
        free(tmp);
    return CGRectIsNull(total) ? CGRectZero : total;
}
