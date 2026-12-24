// NSModernAppKit.m - newer API on existing AppKit classes that current applications use
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSModernAppKit.h>
#import <AppKit/NSClipView.h>
#import <AppKit/NSBitmapImageRep.h>
#import <AppKit/NSMenuItem.h>
#import <AppKit/NSMenuView.h>
#import <AppKit/NSNib.h>
#import <AppKit/NSOpenPanel.h>
#import <AppKit/NSFilePanelController.h>
#import <AppKit/NSAccessibility.h>
#import <AppKit/NSWindow-Private.h>
#import <AppKit/PDAssetCatalog.h>
#import <AppKit/PDControlDrawing.h>
#import "NSWindowMenuBar.h"
#import <objc/runtime.h>
#import <math.h>



// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
+ (instancetype)typeWithFilenameExtension:(NSString *)filenameExtension; // UniformTypeIdentifiers/UTType.m
+ (instancetype)typeWithIdentifier:(NSString *)identifier; // UniformTypeIdentifiers/UTType.m
@end

@interface NSMenu (PDPrivate)
+ (void)_pdCancelTracking;
@end

// names newer apps bind directly, valued as on macOS
NSString *const NSPasteboardNameGeneral = @"NSGeneralPboard";
NSString *const NSWorkspaceScreensDidSleepNotification = @"NSWorkspaceScreensDidSleepNotification";
NSString *const NSWorkspaceScreensDidWakeNotification = @"NSWorkspaceScreensDidWakeNotification";
NSString *const NSApplicationLaunchUserNotificationKey = @"NSApplicationLaunchUserNotificationKey";
NSString *const NSWritingDirectionAttributeName = @"NSWritingDirection";
NSString *const NSAccessibilityRequiredAttribute = @"AXRequired";
NSString *const NSAccessibilityChildrenInNavigationOrderAttribute = @"AXChildrenInNavigationOrder";
NSString *const NSAccessibilityLayoutChangedNotification = @"AXLayoutChanged";

NSString *const NSImageHintCTM = @"ctm";
NSString *const NSImageHintInterpolation = @"interpolation";

#import "NSLayoutPrivate.h"

static id PDGet(id object, const void *key)
{
    return objc_getAssociatedObject(object, key);
}

static void PDSet(id object, const void *key, id value)
{
    objc_setAssociatedObject(object, key, value, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

static NSInteger PDGetInteger(id object, const void *key, NSInteger fallback)
{
    NSNumber *value = PDGet(object, key);

    return value ? [value integerValue] : fallback;
}

static void PDSetInteger(id object, const void *key, NSInteger value)
{
    PDSet(object, key, [NSNumber numberWithInteger:value]);
}

static CGFloat PDLinear(CGFloat c)
{
    return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

static CGFloat PDEncoded(CGFloat c)
{
    c = c <= 0.0031308 ? c * 12.92 : 1.055 * pow(c, 1 / 2.4) - 0.055;
    return c < 0 ? 0 : c > 1 ? 1 : c;
}

@implementation NSColor (ModernColorSpaces)

+ (NSColor *)colorWithSRGBRed:(CGFloat)red green:(CGFloat)green blue:(CGFloat)blue alpha:(CGFloat)alpha
{
    return [self colorWithCalibratedRed:red green:green blue:blue alpha:alpha];
}

// the 10.7 generic constructor: components in sRGB
+ (NSColor *)colorWithRed:(CGFloat)red green:(CGFloat)green blue:(CGFloat)blue alpha:(CGFloat)alpha
{
    return [self colorWithSRGBRed:red green:green blue:blue alpha:alpha];
}

+ (NSColor *)colorWithWhite:(CGFloat)white alpha:(CGFloat)alpha
{
    return [self colorWithCalibratedWhite:white alpha:alpha];
}

+ (NSColor *)colorWithHue:(CGFloat)hue saturation:(CGFloat)saturation brightness:(CGFloat)brightness alpha:(CGFloat)alpha
{
    return [self colorWithCalibratedHue:hue saturation:saturation brightness:brightness alpha:alpha];
}

// display p3 shares sRGB's transfer curve, so only the primaries need converting, in linear light
+ (NSColor *)colorWithDisplayP3Red:(CGFloat)red green:(CGFloat)green blue:(CGFloat)blue alpha:(CGFloat)alpha
{
    CGFloat r = PDLinear(red), g = PDLinear(green), b = PDLinear(blue);
    CGFloat sr = 1.2249401 * r - 0.2249404 * g + 0.0000000 * b;
    CGFloat sg = -0.0420569 * r + 1.0420571 * g + 0.0000000 * b;
    CGFloat sb = -0.0196376 * r - 0.0786361 * g + 1.0982735 * b;

    return [self colorWithCalibratedRed:PDEncoded(sr) green:PDEncoded(sg) blue:PDEncoded(sb) alpha:alpha];
}

@end

@implementation NSColorSpace (ModernColorSpaces)

+ (NSColorSpace *)sRGBColorSpace
{
    static NSColorSpace *space;

    if (space == nil) {
        CGColorSpaceRef cg = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        space = [[NSColorSpace alloc] initWithCGColorSpace:cg];
        CGColorSpaceRelease(cg);
    }
    return space;
}

+ (NSColorSpace *)displayP3ColorSpace
{
    static NSColorSpace *space;

    if (space == nil) {
        CGColorSpaceRef cg = CGColorSpaceCreateWithName(kCGColorSpaceDisplayP3);
        space = cg ? [[NSColorSpace alloc] initWithCGColorSpace:cg] : [[self sRGBColorSpace] retain];
        CGColorSpaceRelease(cg);
    }
    return space;
}

@end

@implementation NSGraphicsContext (CGContext)

+ (NSGraphicsContext *)graphicsContextWithCGContext:(CGContextRef)context flipped:(BOOL)flipped
{
    return [self graphicsContextWithGraphicsPort:context flipped:flipped];
}

- (CGContextRef)CGContext
{
    return [self graphicsPort];
}

@end

@implementation NSImage (ModernDrawing)

// drawn once at creation into an offscreen bitmap at the screen's scale, the handler is not kept for later redraws
+ (NSImage *)imageWithSize:(NSSize)size flipped:(BOOL)flipped drawingHandler:(BOOL (^)(NSRect dstRect))drawingHandler
{
    NSImage *image = [[[self alloc] initWithSize:size] autorelease];
    NSRect rect = NSMakeRect(0, 0, size.width, size.height);
    CGFloat scale = [[NSScreen mainScreen] backingScaleFactor];
    NSBitmapImageRep *bitmap;
    NSGraphicsContext *context;

    if (size.width <= 0 || size.height <= 0 || drawingHandler == nil)
        return image;
    if (scale < 1)
        scale = 1;
    bitmap = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:(int)ceil(size.width * scale)
                                                      pixelsHigh:(int)ceil(size.height * scale) bitsPerSample:8 samplesPerPixel:4
                                                        hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace
                                                     bytesPerRow:0 bitsPerPixel:32] autorelease];
    [bitmap setSize:size];
    context = [NSGraphicsContext graphicsContextWithBitmapImageRep:bitmap];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:context];
    CGContextScaleCTM([context graphicsPort], scale, scale);
    if (flipped) {
        CGContextTranslateCTM([context graphicsPort], 0, size.height);
        CGContextScaleCTM([context graphicsPort], 1, -1);
    }
    drawingHandler(rect);
    [context flushGraphics];
    [NSGraphicsContext restoreGraphicsState];
    [image addRepresentation:bitmap];
    return image;
}

- (CGImageRef)CGImageForProposedRect:(NSRect *)proposedDestRect context:(NSGraphicsContext *)context hints:(NSDictionary *)hints
{
    NSBitmapImageRep *bitmap = nil;
    NSData *tiff;

    for (NSImageRep *rep in [self representations]) {
        if ([rep isKindOfClass:[NSBitmapImageRep class]] && [(NSBitmapImageRep *)rep CGImage] != NULL) {
            bitmap = (NSBitmapImageRep *)rep;
            break;
        }
    }
    // other representations are rendered to a bitmap first
    if (bitmap == nil && (tiff = [self TIFFRepresentation]) != nil)
        bitmap = [[[NSBitmapImageRep alloc] initWithData:tiff] autorelease];
    if (bitmap == nil)
        return NULL;
    if (proposedDestRect != NULL && NSIsEmptyRect(*proposedDestRect))
        *proposedDestRect = NSMakeRect(0, 0, [self size].width, [self size].height);
    return [bitmap CGImage];
}

@end

static char PDSeparatorStyleKey, PDAnimationBehaviorKey;

// carries a sheet's completion block through the delegate-and-selector form
@interface PDSheetHandler : NSObject {
    void (^_handler)(NSModalResponse);
}
@end

@implementation PDSheetHandler

- (instancetype)initWithHandler:(void (^)(NSModalResponse))handler
{
    self = [super init];
    _handler = [handler copy];
    return self;
}

- (void)sheetDidEnd:(NSWindow *)sheet returnCode:(NSInteger)returnCode contextInfo:(void *)info
{
    if (_handler != nil)
        _handler(returnCode);
    [self release];
}

- (void)dealloc
{
    [_handler release];
    [super dealloc];
}

@end

static char PDClipsToBoundsKey, PDViewIdentifierKey, PDWindowIdentifierKey;

@implementation NSWindow (ModernWindow)

- (NSString *)identifier
{
    return PDGet(self, &PDWindowIdentifierKey);
}

- (void)setIdentifier:(NSString *)identifier
{
    PDSet(self, &PDWindowIdentifierKey, [[identifier copy] autorelease]);
}

// the part of the window below the title bar and the toolbar, PD's in-window menu strip comes off too
- (NSRect)contentLayoutRect
{
    NSRect frame = [self frame];
    CGFloat height = ([self styleMask] & NSFullSizeContentViewWindowMask)
        ? NSHeight(frame) - [self _pdChromeHeight] - ([self _pdMenuStrip] != nil ? [self _pdMenuStripExtra] : 0) - [self _pdBottomAccessoryHeight]
        : NSMaxY([[self contentView] frame]);

    return NSMakeRect(0, 0, NSWidth(frame), MAX(0, height));
}

- (NSTitlebarSeparatorStyle)titlebarSeparatorStyle
{
    return PDGetInteger(self, &PDSeparatorStyleKey, NSTitlebarSeparatorStyleAutomatic);
}

- (void)setTitlebarSeparatorStyle:(NSTitlebarSeparatorStyle)style
{
    PDSetInteger(self, &PDSeparatorStyleKey, style);
    [[self _backgroundView] setNeedsDisplay:YES];
}

- (NSWindowAnimationBehavior)animationBehavior
{
    return PDGetInteger(self, &PDAnimationBehaviorKey, NSWindowAnimationBehaviorDefault);
}

- (void)setAnimationBehavior:(NSWindowAnimationBehavior)behavior
{
    PDSetInteger(self, &PDAnimationBehaviorKey, behavior);
}

- (NSUserInterfaceLayoutDirection)windowTitlebarLayoutDirection
{
    return NSUserInterfaceLayoutDirectionLeftToRight;
}

// windows are never restored from snapshots, so there is nothing to turn off
- (void)disableSnapshotRestoration
{
}

- (void)enableSnapshotRestoration
{
}

- (void)beginSheet:(NSWindow *)sheet completionHandler:(void (^)(NSModalResponse returnCode))handler
{
    PDSheetHandler *target = [[PDSheetHandler alloc] initWithHandler:handler];

    [NSApp beginSheet:sheet modalForWindow:self modalDelegate:target didEndSelector:@selector(sheetDidEnd:returnCode:contextInfo:) contextInfo:NULL];
}

- (void)beginCriticalSheet:(NSWindow *)sheet completionHandler:(void (^)(NSModalResponse returnCode))handler
{
    [self beginSheet:sheet completionHandler:handler];
}

- (void)endSheet:(NSWindow *)sheet
{
    [NSApp endSheet:sheet returnCode:NSModalResponseStop];
}

- (void)endSheet:(NSWindow *)sheet returnCode:(NSModalResponse)returnCode
{
    [NSApp endSheet:sheet returnCode:returnCode];
}

- (NSWindow *)sheetParent
{
    for (NSWindow *window in [NSApp windows])
        if ([window attachedSheet] == self)
            return window;
    return nil;
}

- (NSArray *)sheets
{
    NSWindow *sheet = [self attachedSheet];

    return sheet != nil ? [NSArray arrayWithObject:sheet] : [NSArray array];
}

@end

static char PDAccessibilityLabelKey, PDLayoutDirectionKey;

@implementation NSView (ModernView)

- (NSString *)identifier
{
    return PDGet(self, &PDViewIdentifierKey);
}

- (void)setIdentifier:(NSString *)identifier
{
    PDSet(self, &PDViewIdentifierKey, [[identifier copy] autorelease]);
}

// stored only: views are drawn clipped to their bounds whatever this says
+ (BOOL)clipsToBounds
{
    return NO;
}

- (BOOL)clipsToBounds
{
    return PDGetInteger(self, &PDClipsToBoundsKey, NO);
}

- (void)setClipsToBounds:(BOOL)clips
{
    PDSetInteger(self, &PDClipsToBoundsKey, clips);
}

// a content view that reaches under the title bar keeps clear of it
- (NSEdgeInsets)safeAreaInsets
{
    NSWindow *window = [self window];
    NSRect clear;

    if (window == nil || [window contentView] != self || !([window styleMask] & NSFullSizeContentViewWindowMask))
        return NSEdgeInsetsMake(0, 0, 0, 0);
    clear = [self convertRect:[window contentLayoutRect] fromView:nil];
    return NSEdgeInsetsMake(MAX(0, [self isFlipped] ? NSMinY(clear) - NSMinY([self bounds]) : NSMaxY([self bounds]) - NSMaxY(clear)), 0, 0, 0);
}

- (NSRect)safeAreaRect
{
    NSRect b = [self bounds];
    NSEdgeInsets i = [self safeAreaInsets];
    b.origin.x += i.left;
    b.origin.y += [self isFlipped] ? i.top : i.bottom;
    b.size.width = b.size.width > i.left + i.right ? b.size.width - i.left - i.right : 0;
    b.size.height = b.size.height > i.top + i.bottom ? b.size.height - i.top - i.bottom : 0;
    return b;
}

- (NSEdgeInsets)additionalSafeAreaInsets
{
    return NSEdgeInsetsMake(0, 0, 0, 0);
}

- (void)setAdditionalSafeAreaInsets:(NSEdgeInsets)insets
{
    (void)insets;
}

- (BOOL)allowsExpansionToolTips
{
    return NO;
}

- (void)setAllowsExpansionToolTips:(BOOL)flag
{
    (void)flag;
}

- (void)noteFocusRingMaskChanged
{
}

- (NSRect)backingAlignedRect:(NSRect)aRect options:(NSUInteger)options
{
    (void)options;
    NSRect r = aRect;
    r.origin.x = floor(r.origin.x);
    r.origin.y = floor(r.origin.y);
    r.size.width = ceil(r.size.width);
    r.size.height = ceil(r.size.height);
    return r;
}

- (NSPoint)convertPointToLayer:(NSPoint)point { return point; }
- (NSPoint)convertPointFromLayer:(NSPoint)point { return point; }
- (NSSize)convertSizeToLayer:(NSSize)size { return size; }
- (NSSize)convertSizeFromLayer:(NSSize)size { return size; }
- (NSRect)convertRectToLayer:(NSRect)rect { return rect; }
- (NSRect)convertRectFromLayer:(NSRect)rect { return rect; }

- (NSEdgeInsets)alignmentRectInsets
{
    return NSEdgeInsetsMake(0, 0, 0, 0);
}

- (NSRect)alignmentRectForFrame:(NSRect)frame
{
    NSEdgeInsets i = [self alignmentRectInsets];
    return NSMakeRect(frame.origin.x + i.left,
                      frame.origin.y + i.bottom,
                      frame.size.width - i.left - i.right,
                      frame.size.height - i.top - i.bottom);
}

- (NSRect)frameForAlignmentRect:(NSRect)alignmentRect
{
    NSEdgeInsets i = [self alignmentRectInsets];
    return NSMakeRect(alignmentRect.origin.x - i.left,
                      alignmentRect.origin.y - i.bottom,
                      alignmentRect.size.width + i.left + i.right,
                      alignmentRect.size.height + i.top + i.bottom);
}

- (NSString *)accessibilityLabel
{
    return PDGet(self, &PDAccessibilityLabelKey);
}

- (void)setAccessibilityLabel:(NSString *)label
{
    PDSet(self, &PDAccessibilityLabelKey, [[label copy] autorelease]);
}

- (NSUserInterfaceLayoutDirection)userInterfaceLayoutDirection
{
    return PDGetInteger(self, &PDLayoutDirectionKey, [NSApp userInterfaceLayoutDirection]);
}

- (void)setUserInterfaceLayoutDirection:(NSUserInterfaceLayoutDirection)direction
{
    PDSetInteger(self, &PDLayoutDirectionKey, direction);
}

@end

static NSApplicationPresentationOptions PDPresentationOptions;

@implementation NSApplication (ModernApplication)

// there is no push notification service, so registering never succeeds and the delegate hears why
- (void)registerForRemoteNotifications
{
    id delegate = [self delegate];
    if ([delegate respondsToSelector:@selector(application:didFailToRegisterForRemoteNotificationsWithError:)]) {
        NSError *error = [NSError errorWithDomain:NSCocoaErrorDomain code:3010
                                         userInfo:@{NSLocalizedDescriptionKey: @"Remote notifications are not supported."}];
        [delegate performSelector:@selector(application:didFailToRegisterForRemoteNotificationsWithError:) withObject:self withObject:error];
    }
}

- (void)unregisterForRemoteNotifications
{
}

- (BOOL)isRegisteredForRemoteNotifications
{
    return NO;
}

// the Edit menu's Speech items: there is no speech output here, so nothing is ever being spoken
- (BOOL)isSpeaking
{
    return NO;
}

- (void)startSpeaking:(id)sender
{
    (void)sender;
}

- (void)stopSpeaking:(id)sender
{
    (void)sender;
}

- (NSApplicationPresentationOptions)presentationOptions
{
    return PDPresentationOptions;
}

// the options are kept for the app to read back, the shell has no dock or menu bar to hide
- (void)setPresentationOptions:(NSApplicationPresentationOptions)options
{
    PDPresentationOptions = options;
}

- (NSApplicationPresentationOptions)currentSystemPresentationOptions
{
    return PDPresentationOptions;
}

// bit 1 of AppleKeyboardUIMode is the keyboard navigation setting, as on macOS
- (BOOL)isFullKeyboardAccessEnabled
{
    return PDDisplayOption(PDKeyboardNavigation);
}

- (NSUserInterfaceLayoutDirection)userInterfaceLayoutDirection
{
    NSString *language = [[[NSLocale preferredLanguages] firstObject] lowercaseString];

    for (NSString *rtl in @[ @"ar", @"he", @"fa", @"ur", @"yi", @"ps", @"ckb" ]) {
        if ([language isEqualToString:rtl] || [language hasPrefix:[rtl stringByAppendingString:@"-"]])
            return NSUserInterfaceLayoutDirectionRightToLeft;
    }
    return NSUserInterfaceLayoutDirectionLeftToRight;
}

- (BOOL)_isRunningModal
{
    return [self modalWindow] != nil;
}

- (BOOL)_isRunningAppModal
{
    return [self modalWindow] != nil;
}

@end

static char PDContextMenuPlugInsKey;

@implementation NSMenu (ModernMenu)

- (BOOL)allowsContextMenuPlugIns
{
    return PDGetInteger(self, &PDContextMenuPlugInsKey, YES);
}

- (void)setAllowsContextMenuPlugIns:(BOOL)allows
{
    PDSetInteger(self, &PDContextMenuPlugInsKey, allows);
}

// ends the tracking loop of whichever menu is open, it returns with no pick
- (void)cancelTracking
{
    [NSMenu _pdCancelTracking];
}

- (void)cancelTrackingWithoutAnimation
{
    [NSMenu _pdCancelTracking];
}

- (void)performActionForItemAtIndex:(NSInteger)index
{
    NSMenuItem *item;

    if (index < 0 || index >= [self numberOfItems])
        return;
    item = [self itemAtIndex:index];
    if (![item isEnabled] || [item action] == NULL)
        return;
    [[NSNotificationCenter defaultCenter] postNotificationName:NSMenuWillSendActionNotification object:self
                                                      userInfo:@{ @"MenuItem" : item }];
    [NSApp sendAction:[item action] to:[item target] from:item];
}

@end

// the identifier a window or view gives itself for accessibility clients and UI tests
static char PDAXIdentifierKey;

@implementation NSWindow (AccessibilityIdentifier)
- (NSString *)accessibilityIdentifier { return PDGet(self, &PDAXIdentifierKey); }
- (void)setAccessibilityIdentifier:(NSString *)identifier { PDSet(self, &PDAXIdentifierKey, [[identifier copy] autorelease]); }
@end

@implementation NSView (AccessibilityIdentifier)
- (NSString *)accessibilityIdentifier { return PDGet(self, &PDAXIdentifierKey); }
- (void)setAccessibilityIdentifier:(NSString *)identifier { PDSet(self, &PDAXIdentifierKey, [[identifier copy] autorelease]); }
@end

@implementation NSCell (AccessibilityIdentifier)
- (NSString *)accessibilityIdentifier { return PDGet(self, &PDAXIdentifierKey); }
- (void)setAccessibilityIdentifier:(NSString *)identifier { PDSet(self, &PDAXIdentifierKey, [[identifier copy] autorelease]); }
@end

// the element an accessibility client sees above a view: its superview unless set, held weakly like the superview
static char PDAXParentKey;

@implementation NSView (AccessibilityParent)
- (id)accessibilityParent {
    NSValue *v = PDGet(self, &PDAXParentKey);
    return v ? [v nonretainedObjectValue] : [self superview];
}
- (void)setAccessibilityParent:(id)parent { PDSet(self, &PDAXParentKey, parent ? [NSValue valueWithNonretainedObject:parent] : nil); }
@end

static char PDSectionHeaderKey, PDSubtitleKey, PDKeyWhenHiddenKey, PDKeyLocalizationKey, PDKeyMirroringKey;

@implementation NSMenuItem (ModernMenuItem)

static char PDMenuItemAXIdentifierKey;

- (NSString *)accessibilityIdentifier
{
    return PDGet(self, &PDMenuItemAXIdentifierKey);
}

- (void)setAccessibilityIdentifier:(NSString *)identifier
{
    PDSet(self, &PDMenuItemAXIdentifierKey, [[identifier copy] autorelease]);
}

// a disabled title that heads the items after it
+ (NSMenuItem *)sectionHeaderWithTitle:(NSString *)title
{
    NSMenuItem *item = [[[NSMenuItem alloc] initWithTitle:title action:NULL keyEquivalent:@""] autorelease];

    [item setEnabled:NO];
    PDSetInteger(item, &PDSectionHeaderKey, YES);
    return item;
}

- (BOOL)isSectionHeader
{
    return PDGetInteger(self, &PDSectionHeaderKey, NO);
}

- (NSString *)subtitle
{
    return PDGet(self, &PDSubtitleKey);
}

- (void)setSubtitle:(NSString *)subtitle
{
    PDSet(self, &PDSubtitleKey, [[subtitle copy] autorelease]);
}

- (BOOL)allowsKeyEquivalentWhenHidden
{
    return PDGetInteger(self, &PDKeyWhenHiddenKey, NO);
}

- (void)setAllowsKeyEquivalentWhenHidden:(BOOL)allows
{
    PDSetInteger(self, &PDKeyWhenHiddenKey, allows);
}

- (BOOL)allowsAutomaticKeyEquivalentLocalization
{
    return PDGetInteger(self, &PDKeyLocalizationKey, YES);
}

- (void)setAllowsAutomaticKeyEquivalentLocalization:(BOOL)allows
{
    PDSetInteger(self, &PDKeyLocalizationKey, allows);
}

- (BOOL)allowsAutomaticKeyEquivalentMirroring
{
    return PDGetInteger(self, &PDKeyMirroringKey, YES);
}

- (void)setAllowsAutomaticKeyEquivalentMirroring:(BOOL)allows
{
    PDSetInteger(self, &PDKeyMirroringKey, allows);
}

@end

@implementation NSPopUpButtonCell (ModernPopUp)

// the menu opens from trackMouse:, attaching only shows the cell pressed
- (void)attachPopUpWithFrame:(NSRect)cellFrame inView:(NSView *)controlView
{
    [self setHighlighted:YES];
    [controlView setNeedsDisplay:YES];
}

- (void)dismissPopUp
{
    [NSMenu _pdCancelTracking];
    [self setHighlighted:NO];
}

- (void)performClickWithFrame:(NSRect)frame inView:(NSView *)controlView
{
    if ([self trackMouse:[NSApp currentEvent] inRect:frame ofView:controlView untilMouseUp:YES] && [self action] != NULL)
        [NSApp sendAction:[self action] to:[self target] from:controlView];
    [self setHighlighted:NO];
}

@end

static char PDCanSelectHiddenExtensionKey, PDExtensionHiddenKey, PDShowsHiddenFilesKey;

@implementation NSSavePanel (ModernSavePanel)

- (NSString *)nameFieldStringValue
{
    return [self _liveNameFieldValue];
}

- (void)setNameFieldStringValue:(NSString *)name
{
    [self _setNameFieldValue:name];
}

- (NSURL *)directoryURL
{
    return [self directory] ? [NSURL fileURLWithPath:[self directory] isDirectory:YES] : nil;
}

- (void)setDirectoryURL:(NSURL *)url
{
    if ([url isFileURL])
        [self setDirectory:[url path]];
}

- (BOOL)canSelectHiddenExtension
{
    return PDGetInteger(self, &PDCanSelectHiddenExtensionKey, NO);
}

- (void)setCanSelectHiddenExtension:(BOOL)flag
{
    PDSetInteger(self, &PDCanSelectHiddenExtensionKey, flag);
}

// macOS hides extensions in a save panel until told otherwise
- (BOOL)isExtensionHidden
{
    return PDGetInteger(self, &PDExtensionHiddenKey, ![self isKindOfClass:[NSOpenPanel class]]);
}

- (void)setExtensionHidden:(BOOL)flag
{
    PDSetInteger(self, &PDExtensionHiddenKey, flag);
}

- (BOOL)showsHiddenFiles
{
    return PDGetInteger(self, &PDShowsHiddenFilesKey, NO);
}

- (void)setShowsHiddenFiles:(BOOL)flag
{
    PDSetInteger(self, &PDShowsHiddenFilesKey, flag);
}

// both return at once, the handler runs when the person confirms or cancels
- (void)beginWithCompletionHandler:(void (^)(NSInteger result))handler
{
    [self _beginFilePanelForWindow:nil handler:handler];
}

- (void)beginSheetModalForWindow:(NSWindow *)window completionHandler:(void (^)(NSInteger result))handler
{
    [self _beginFilePanelForWindow:window handler:handler];
}

@end

static char PDBezelColorKey, PDImageHugsTitleKey;

@implementation NSButton (ModernButton)

static char PDContentTintKey;

// the colour of the title and template image, nil for the default
- (NSColor *)contentTintColor
{
    return PDGet(self, &PDContentTintKey);
}

- (void)setContentTintColor:(NSColor *)color
{
    PDSet(self, &PDContentTintKey, color);
    [self setNeedsDisplay:YES];
}

+ (instancetype)buttonWithTitle:(NSString *)title target:(id)target action:(SEL)action
{
    NSButton *button = [[[self alloc] initWithFrame:NSMakeRect(0, 0, 80, 32)] autorelease];

    [button setTitle:title];
    [button setTarget:target];
    [button setAction:action];
    [button setButtonType:NSMomentaryPushInButton];
    [button setBezelStyle:NSRoundedBezelStyle];
    [button sizeToFit];
    return button;
}

// a push button showing only the image
+ (instancetype)buttonWithImage:(NSImage *)image target:(id)target action:(SEL)action
{
    NSButton *button = [[[self alloc] initWithFrame:NSMakeRect(0, 0, 48, 32)] autorelease];

    [button setButtonType:NSMomentaryPushInButton];
    [button setBezelStyle:NSRoundedBezelStyle];
    // macOS keeps the default title, hidden by the image only position, and scales a tall image down
    [button setTitle:@"Button"];
    [button setImage:image];
    [button setImagePosition:NSImageOnly];
    [[button cell] setImageScaling:NSImageScaleProportionallyDown];
    [button setTarget:target];
    [button setAction:action];
    [button sizeToFit];
    return button;
}

// a push button with the image before the title
+ (instancetype)buttonWithTitle:(NSString *)title image:(NSImage *)image target:(id)target action:(SEL)action
{
    NSButton *button = [self buttonWithTitle:title target:target action:action];

    [button setImage:image];
    // left to right text puts the leading edge on the left
    [button setImagePosition:NSImageLeft];
    [button sizeToFit];
    return button;
}

+ (instancetype)checkboxWithTitle:(NSString *)title target:(id)target action:(SEL)action
{
    NSButton *button = [[[self alloc] initWithFrame:NSMakeRect(0, 0, 80, 18)] autorelease];

    [button setButtonType:NSSwitchButton];
    [button setTitle:title];
    [button setTarget:target];
    [button setAction:action];
    [button sizeToFit];
    return button;
}

+ (instancetype)radioButtonWithTitle:(NSString *)title target:(id)target action:(SEL)action
{
    NSButton *button = [[[self alloc] initWithFrame:NSMakeRect(0, 0, 80, 18)] autorelease];

    [button setButtonType:NSRadioButton];
    [button setTitle:title];
    [button setTarget:target];
    [button setAction:action];
    [button sizeToFit];
    return button;
}

- (NSColor *)bezelColor
{
    return PDGet(self, &PDBezelColorKey);
}

- (void)setBezelColor:(NSColor *)color
{
    PDSet(self, &PDBezelColorKey, color);
    [self setNeedsDisplay:YES];
}

- (BOOL)imageHugsTitle
{
    return PDGetInteger(self, &PDImageHugsTitleKey, NO);
}

- (void)setImageHugsTitle:(BOOL)flag
{
    PDSetInteger(self, &PDImageHugsTitleKey, flag);
}

@end

@implementation NSTextField (ModernTextField)

+ (instancetype)labelWithString:(NSString *)stringValue
{
    NSTextField *label = [[[self alloc] initWithFrame:NSZeroRect] autorelease];

    [label setStringValue:stringValue ?: @""];
    [label setEditable:NO];
    [label setSelectable:NO];
    [label setBezeled:NO];
    [label setBordered:NO];
    [label setDrawsBackground:NO];
    [label sizeToFit];
    return label;
}

+ (instancetype)textFieldWithString:(NSString *)stringValue
{
    NSTextField *field = [[[self alloc] initWithFrame:NSZeroRect] autorelease];

    [field setStringValue:stringValue ?: @""];
    [field sizeToFit];
    return field;
}

// a label that wraps its text at word boundaries and can be selected, as crash reporters and alerts use
+ (instancetype)wrappingLabelWithString:(NSString *)stringValue
{
    NSTextField *label = [self labelWithString:stringValue];

    [label setSelectable:YES];
    [[label cell] setWraps:YES];
    [[label cell] setLineBreakMode:NSLineBreakByWordWrapping];
    return label;
}

+ (instancetype)labelWithAttributedString:(NSAttributedString *)attributedStringValue
{
    NSTextField *label = [self labelWithString:@""];

    if (attributedStringValue != nil)
        [label setAttributedStringValue:attributedStringValue];
    [label sizeToFit];
    return label;
}

@end

@implementation NSScreen (ModernScreen)

// every screen here refreshes at a fixed 60 Hz
- (NSInteger)maximumFramesPerSecond
{
    return 60;
}

- (NSTimeInterval)minimumRefreshInterval
{
    return 1.0 / 60.0;
}

- (NSTimeInterval)maximumRefreshInterval
{
    return 1.0 / 60.0;
}

- (NSTimeInterval)displayUpdateGranularity
{
    return 1.0 / 60.0;
}

- (NSTimeInterval)lastDisplayUpdateTimestamp
{
    return 0;
}

- (NSEdgeInsets)safeAreaInsets
{
    return NSEdgeInsetsMake(0, 0, 0, 0);
}

// screens are standard dynamic range, as maximumExtendedDynamicRangeColorComponentValue says
- (CGFloat)maximumPotentialExtendedDynamicRangeColorComponentValue
{
    return 1.0;
}

@end

static BOOL PDSubstitutionDefault(NSString *key, BOOL fallback)
{
    id value = [[NSUserDefaults standardUserDefaults] objectForKey:key];

    return value ? [value boolValue] : fallback;
}

@implementation NSSpellChecker (ModernSubstitution)

+ (BOOL)isAutomaticDashSubstitutionEnabled
{
    return PDSubstitutionDefault(@"NSAutomaticDashSubstitutionEnabled", YES);
}

+ (BOOL)isAutomaticQuoteSubstitutionEnabled
{
    return PDSubstitutionDefault(@"NSAutomaticQuoteSubstitutionEnabled", YES);
}

+ (BOOL)isAutomaticTextCompletionEnabled
{
    return PDSubstitutionDefault(@"NSAutomaticTextCompletionEnabled", YES);
}

+ (BOOL)isAutomaticCapitalizationEnabled
{
    return PDSubstitutionDefault(@"NSAutomaticCapitalizationEnabled", YES);
}

+ (BOOL)isAutomaticPeriodSubstitutionEnabled
{
    return PDSubstitutionDefault(@"NSAutomaticPeriodSubstitutionEnabled", YES);
}

+ (BOOL)isAutomaticInlinePredictionEnabled
{
    return PDSubstitutionDefault(@"NSAutomaticInlinePredictionEnabled", NO);
}

@end

@implementation NSBundle (ModernNibLoading)

- (BOOL)loadNibNamed:(NSString *)nibName owner:(id)owner topLevelObjects:(NSArray **)topLevelObjects
{
    NSNib *nib = [[[NSNib alloc] initWithNibNamed:nibName bundle:self] autorelease];

    if (nib == nil)
        return NO;
    return [nib instantiateNibWithOwner:owner topLevelObjects:topLevelObjects];
}

@end

@implementation NSEvent (ModernPressure)

// events are not numbered by the display, so every event shares number 0
- (NSInteger)eventNumber
{
    return 0;
}

// a mouse without pressure sensing reports full pressure while a button is down, as on macOS
- (float)pressure
{
    switch ([self type]) {
    case NSLeftMouseDown:
    case NSLeftMouseDragged:
    case NSRightMouseDown:
    case NSRightMouseDragged:
    case NSOtherMouseDown:
    case NSOtherMouseDragged:
        return 1.0f;
    default:
        return 0.0f;
    }
}

@end

// the same values the System colour list holds
@implementation NSColor (SystemColors)

// the background of large content areas such as tables and documents
+ (NSColor *)contentBackgroundColor
{
    return [self controlBackgroundColor];
}


+ (NSColor *)systemRedColor
{
    return [self colorWithCatalogName:@"System" colorName:@"systemRedColor"];
}

+ (NSColor *)systemGreenColor
{
    return [self colorWithCatalogName:@"System" colorName:@"systemGreenColor"];
}

+ (NSColor *)systemBlueColor
{
    return [self colorWithCatalogName:@"System" colorName:@"systemBlueColor"];
}

+ (NSColor *)systemOrangeColor
{
    return [self colorWithCatalogName:@"System" colorName:@"systemOrangeColor"];
}

+ (NSColor *)systemYellowColor
{
    return [self colorWithCatalogName:@"System" colorName:@"systemYellowColor"];
}

+ (NSColor *)systemPurpleColor
{
    return [self colorWithCatalogName:@"System" colorName:@"systemPurpleColor"];
}

+ (NSColor *)systemPinkColor
{
    return [self colorWithCatalogName:@"System" colorName:@"systemPinkColor"];
}

+ (NSColor *)systemGrayColor
{
    return [self colorWithCatalogName:@"System" colorName:@"systemGrayColor"];
}

@end

@implementation NSCell (FocusRingMask)

// the cell's own drawing is its focus ring shape
- (void)drawFocusRingMaskWithFrame:(NSRect)cellFrame inView:(NSView *)controlView
{
    [self drawWithFrame:cellFrame inView:controlView];
}

@end

static char PDAltersStateKey;

@implementation NSPopUpButtonCell (AltersState)

- (BOOL)altersStateOfSelectedItem
{
    return PDGetInteger(self, &PDAltersStateKey, YES);
}

- (void)setAltersStateOfSelectedItem:(BOOL)flag
{
    PDSetInteger(self, &PDAltersStateKey, flag);
}

@end

static char PDCapInsetsKey, PDResizingModeKey;

@implementation NSImage (Stretching)

- (NSEdgeInsets)capInsets
{
    NSValue *value = PDGet(self, &PDCapInsetsKey);
    NSEdgeInsets insets = NSEdgeInsetsMake(0, 0, 0, 0);

    if (value != nil)
        [value getValue:&insets];
    return insets;
}

- (void)setCapInsets:(NSEdgeInsets)insets
{
    PDSet(self, &PDCapInsetsKey, [NSValue valueWithBytes:&insets objCType:@encode(NSEdgeInsets)]);
}

- (NSImageResizingMode)resizingMode
{
    return PDGetInteger(self, &PDResizingModeKey, NSImageResizingModeTile);
}

- (void)setResizingMode:(NSImageResizingMode)mode
{
    PDSetInteger(self, &PDResizingModeKey, mode);
}

@end

static char PDHuggingKey[2];

@implementation NSView (ContentHugging)

- (NSLayoutPriority)contentHuggingPriorityForOrientation:(NSLayoutConstraintOrientation)orientation
{
    NSNumber *value = PDGet(self, &PDHuggingKey[orientation ? 1 : 0]);

    if (value != nil)
        return [value floatValue];
    // a nib leaves these out for text fields and buttons whose source says 250 across and 750 down
    if (orientation == NSLayoutConstraintOrientationVertical && ([self isKindOfClass:[NSTextField class]] || [self isKindOfClass:[NSButton class]]))
        return 750;
    return NSLayoutPriorityDefaultLow;
}

- (void)setContentHuggingPriority:(NSLayoutPriority)priority forOrientation:(NSLayoutConstraintOrientation)orientation
{
    PDSet(self, &PDHuggingKey[orientation ? 1 : 0], [NSNumber numberWithFloat:priority]);
    PDLayoutMark(self, YES);
}

@end

@implementation NSObject (AccessibilitySelectors)

- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector
{
    return YES;
}

@end

@implementation NSStatusBarButton

- (instancetype)_initWithStatusItem:(NSStatusItem *)item
{
    if ((self = [super initWithFrame:NSMakeRect(0, 0, 22, 22)]) == nil)
        return nil;
    _statusItem = item;
    [self setBordered:NO];
    [self setButtonType:NSMomentaryChangeButton];
    return self;
}

- (BOOL)appearsDisabled
{
    return _appearsDisabled;
}

- (void)setAppearsDisabled:(BOOL)flag
{
    _appearsDisabled = flag;
    [_statusItem setEnabled:!flag];
}

- (void)setImage:(NSImage *)image
{
    [super setImage:image];
    [_statusItem setImage:image];
}

- (void)setAlternateImage:(NSImage *)image
{
    [super setAlternateImage:image];
    [_statusItem setAlternateImage:image];
}

- (void)setTitle:(NSString *)title
{
    [super setTitle:title];
    [_statusItem setTitle:title];
}

- (void)setAttributedTitle:(NSAttributedString *)title
{
    [super setAttributedTitle:title];
    [_statusItem setAttributedTitle:title];
}

- (void)setToolTip:(NSString *)toolTip
{
    [super setToolTip:toolTip];
    [_statusItem setToolTip:toolTip];
}

- (void)setTarget:(id)target
{
    [super setTarget:target];
    [_statusItem setTarget:target];
}

- (void)setAction:(SEL)action
{
    [super setAction:action];
    [_statusItem setAction:action];
}

- (NSInteger)sendActionOn:(NSEventMask)mask
{
    return [_statusItem sendActionOn:mask];
}

@end

static char PDStatusButtonKey;

@implementation NSStatusItem (Button)

- (NSStatusBarButton *)button
{
    NSStatusBarButton *button = objc_getAssociatedObject(self, &PDStatusButtonKey);

    if (button == nil) {
        button = [[[NSStatusBarButton alloc] _initWithStatusItem:self] autorelease];
        objc_setAssociatedObject(self, &PDStatusButtonKey, button, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    return button;
}

@end

static char PDAlignmentRectKey;

@implementation NSImage (AlignmentRect)

// the whole image unless set, as on macOS
- (NSRect)alignmentRect
{
    NSValue *value = PDGet(self, &PDAlignmentRectKey);

    return value ? [value rectValue] : NSMakeRect(0, 0, [self size].width, [self size].height);
}

- (void)setAlignmentRect:(NSRect)rect
{
    PDSet(self, &PDAlignmentRectKey, [NSValue valueWithRect:rect]);
}

@end

static char PDHideAnchorKey;

@implementation NSPopover (Anchor)

// the popover never draws an arrow here, so the setting is kept for the getter
- (BOOL)shouldHideAnchor
{
    return PDGetInteger(self, &PDHideAnchorKey, NO);
}

- (void)setShouldHideAnchor:(BOOL)flag
{
    PDSetInteger(self, &PDHideAnchorKey, flag);
}

@end

@implementation NSResponder (ParagraphSelection)

// the standard key binding actions go up the responder chain until a text view takes them
- (void)moveToBeginningOfParagraphAndModifySelection:(id)sender
{
    [[self nextResponder] tryToPerform:_cmd with:sender];
}

- (void)moveToEndOfParagraphAndModifySelection:(id)sender
{
    [[self nextResponder] tryToPerform:_cmd with:sender];
}

- (void)moveParagraphForwardAndModifySelection:(id)sender
{
    [[self nextResponder] tryToPerform:_cmd with:sender];
}

- (void)moveParagraphBackwardAndModifySelection:(id)sender
{
    [[self nextResponder] tryToPerform:_cmd with:sender];
}

// dictation needs a speech service, which this system does not run
- (void)startDictation:(id)sender
{
    NSBeep();
}

@end

static char PDTabbingModeKey, PDTabbingIdentifierKey;

// windows are never merged into tabs here, the mode and identifier are kept for the app to read back
@implementation NSWindow (Tabbing)

- (NSWindowTabbingMode)tabbingMode
{
    return PDGetInteger(self, &PDTabbingModeKey, NSWindowTabbingModeAutomatic);
}

- (void)setTabbingMode:(NSWindowTabbingMode)mode
{
    PDSetInteger(self, &PDTabbingModeKey, mode);
}

- (NSString *)tabbingIdentifier
{
    return PDGet(self, &PDTabbingIdentifierKey) ?: [[self class] description];
}

- (void)setTabbingIdentifier:(NSString *)identifier
{
    PDSet(self, &PDTabbingIdentifierKey, [[identifier copy] autorelease]);
}

@end

static char PDAllowedTouchTypesKey;

// views here have no alignment insets, so the alignment rect is the frame
@implementation NSView (AlignmentAndTouches)

- (NSRect)alignmentRectForFrame:(NSRect)frame
{
    return frame;
}

- (NSRect)frameForAlignmentRect:(NSRect)alignmentRect
{
    return alignmentRect;
}

- (NSTouchTypeMask)allowedTouchTypes
{
    return PDGetInteger(self, &PDAllowedTouchTypesKey, NSTouchTypeMaskIndirect);
}

- (void)setAllowedTouchTypes:(NSTouchTypeMask)types
{
    PDSetInteger(self, &PDAllowedTouchTypesKey, types);
}

@end

// the global domain keeps both in 15 ms ticks, the defaults are macOS's
static NSTimeInterval PDKeyRepeatPreference(CFStringRef key, NSInteger fallback)
{
    CFPropertyListRef value;
    NSInteger ticks = fallback;

    CFPreferencesAppSynchronize(kCFPreferencesAnyApplication);
    value = CFPreferencesCopyAppValue(key, kCFPreferencesAnyApplication);
    if (value != NULL) {
        if ([(id)value respondsToSelector:@selector(integerValue)])
            ticks = [(id)value integerValue];
        CFRelease(value);
    }
    return ticks * 0.015;
}

// pointer events come from mice, which carry no tablet data and no touches
@implementation NSEvent (TabletAndTouches)

+ (NSTimeInterval)keyRepeatDelay
{
    return PDKeyRepeatPreference(CFSTR("InitialKeyRepeat"), 15);
}

+ (NSTimeInterval)keyRepeatInterval
{
    return PDKeyRepeatPreference(CFSTR("KeyRepeat"), 2);
}

- (NSSet *)touchesMatchingPhase:(NSTouchPhase)phase inView:(NSView *)view
{
    return [NSSet set];
}

- (NSInteger)absoluteZ
{
    return 0;
}

- (NSPointingDeviceType)pointingDeviceType
{
    return NSPointingDeviceTypeUnknown;
}

- (NSUInteger)vendorPointingDeviceType
{
    return 0;
}

- (NSUInteger)buttonMask
{
    return 0;
}

- (NSUInteger)capabilityMask
{
    return 0;
}

- (NSUInteger)deviceID
{
    return 0;
}

- (unsigned long long)uniqueID
{
    return 0;
}

@end

static char PDDestructiveActionKey;

@implementation NSMenuItem (DestructiveAction)

- (BOOL)hasDestructiveAction
{
    return PDGetInteger(self, &PDDestructiveActionKey, NO);
}

- (void)setHasDestructiveAction:(BOOL)flag
{
    PDSetInteger(self, &PDDestructiveActionKey, flag);
}

@end

static char PDAllowedFileTypesKey, PDAllowedContentTypesKey, PDNameFieldLabelKey, PDAccessoryDisclosedKey, PDShowsTagFieldKey, PDTagNamesKey;

// allowed types are extensions or type identifiers, macOS reports content types as their identifiers
@implementation NSSavePanel (ContentTypes)

- (NSArray *)allowedFileTypes
{
    return PDGet(self, &PDAllowedFileTypesKey);
}

- (void)setAllowedFileTypes:(NSArray *)types
{
    PDSet(self, &PDAllowedFileTypesKey, [[types copy] autorelease]);
    PDSet(self, &PDAllowedContentTypesKey, nil);
}

- (NSArray *)allowedContentTypes
{
    NSArray *types = PDGet(self, &PDAllowedContentTypesKey);
    Class utType = NSClassFromString(@"UTType");

    if (types != nil || utType == nil)
        return types ?: [NSArray array];

    NSMutableArray *derived = [NSMutableArray array];
    for (NSString *type in [self allowedFileTypes]) {
        id ut = [type rangeOfString:@"."].location != NSNotFound ? [utType typeWithIdentifier:type] : [utType typeWithFilenameExtension:type];

        if (ut != nil)
            [derived addObject:ut];
    }
    return derived;
}

- (void)setAllowedContentTypes:(NSArray *)types
{
    NSMutableArray *identifiers = [NSMutableArray array];

    for (id type in types) {
        NSString *identifier = [type respondsToSelector:@selector(identifier)] ? [type performSelector:@selector(identifier)] : nil;

        if ([identifier length])
            [identifiers addObject:identifier];
    }
    PDSet(self, &PDAllowedFileTypesKey, [identifiers count] ? identifiers : nil);
    PDSet(self, &PDAllowedContentTypesKey, [[types copy] autorelease]);
}

- (NSString *)nameFieldLabel
{
    NSString *label = PDGet(self, &PDNameFieldLabelKey);

    if (label == nil && ![self isKindOfClass:[NSOpenPanel class]])
        return @"Save As:";
    return label;
}

- (void)setNameFieldLabel:(NSString *)label
{
    PDSet(self, &PDNameFieldLabelKey, [[label copy] autorelease]);
}

- (BOOL)showsTagField
{
    return PDGetInteger(self, &PDShowsTagFieldKey, YES);
}

- (void)setShowsTagField:(BOOL)flag
{
    PDSetInteger(self, &PDShowsTagFieldKey, flag);
}

- (NSArray *)tagNames
{
    return PDGet(self, &PDTagNamesKey);
}

- (void)setTagNames:(NSArray *)names
{
    PDSet(self, &PDTagNamesKey, [[names copy] autorelease]);
}

- (BOOL)isAccessoryViewDisclosed
{
    return PDGetInteger(self, &PDAccessoryDisclosedKey, NO);
}

- (void)setAccessoryViewDisclosed:(BOOL)flag
{
    PDSetInteger(self, &PDAccessoryDisclosedKey, flag);
}

@end

@implementation NSWorkspace (ContentTypeIcons)

- (NSImage *)iconForContentType:(id)contentType
{
    NSString *extension = [contentType respondsToSelector:@selector(preferredFilenameExtension)] ?
        [contentType performSelector:@selector(preferredFilenameExtension)] : nil;

    return [self iconForFileType:extension ?: @""];
}

@end

// ICC profiles cannot be read here, so no space is made from one, which callers check for
@implementation NSColorSpace (ICCProfiles)

- (instancetype)initWithICCProfileData:(NSData *)iccData
{
    [self release];
    return nil;
}

@end

@implementation NSApplication (WindowEnumeration)

- (void)enumerateWindowsWithOptions:(NSWindowListOptions)options usingBlock:(void (^)(NSWindow *window, BOOL *stop))block
{
    NSArray *windows = (options & NSWindowListOrderedFrontToBack) ? [self orderedWindows] : [self windows];
    BOOL stop = NO;

    for (NSWindow *window in [[windows copy] autorelease]) {
        block(window, &stop);
        if (stop)
            break;
    }
}

@end

static char PDCompressionKey[2], PDNeedsUpdateConstraintsKey;

@implementation NSWindow (AutoLayoutPass)

// the constraints of the whole content view tree, updated where they are marked as needing it
- (void)updateConstraintsIfNeeded
{
    [[self contentView] updateConstraintsForSubtreeIfNeeded];
}

- (void)layoutIfNeeded
{
    [[self contentView] layoutSubtreeIfNeeded];
    // the title bar's accessories are laid out on their own
    for (NSView *view in [[[self contentView] superview] subviews])
        if (view != [self contentView])
            [view layoutSubtreeIfNeeded];
}

@end

NSViewController *PDViewControllerForView(NSView *view);

@implementation NSView (AutoLayoutState)

- (void)_pdSendLayout
{
    NSViewController *controller = PDViewControllerForView(self);

    [controller viewWillLayout];
    [self layout];
    [controller viewDidLayout];
}

- (NSLayoutPriority)contentCompressionResistancePriorityForOrientation:(NSLayoutConstraintOrientation)orientation
{
    NSNumber *value = PDGet(self, &PDCompressionKey[orientation ? 1 : 0]);

    return value ? [value floatValue] : 750;
}

- (void)setContentCompressionResistancePriority:(NSLayoutPriority)priority forOrientation:(NSLayoutConstraintOrientation)orientation
{
    PDSet(self, &PDCompressionKey[orientation ? 1 : 0], [NSNumber numberWithFloat:priority]);
    PDLayoutMark(self, YES);
}

// no natural size on either axis, as for a plain view
- (NSSize)intrinsicContentSize
{
    return NSMakeSize(-1, -1);
}

- (void)invalidateIntrinsicContentSize
{
    if (PDLayoutInUse)
        PDLayoutMark(self, YES);
}

// the distances of text from the alignment rectangle, none for a plain view
- (CGFloat)baselineOffsetFromBottom
{
    return 0;
}

- (CGFloat)firstBaselineOffsetFromTop
{
    return 0;
}

- (BOOL)needsUpdateConstraints
{
    return PDGetInteger(self, &PDNeedsUpdateConstraintsKey, YES);
}

- (void)setNeedsUpdateConstraints:(BOOL)flag
{
    PDSetInteger(self, &PDNeedsUpdateConstraintsKey, flag);
    if (flag)
        PDLayoutMark(self, YES);
}

- (void)updateConstraints
{
    PDSetInteger(self, &PDNeedsUpdateConstraintsKey, NO);
}

- (void)updateConstraintsForSubtreeIfNeeded
{
    for (NSView *subview in [NSArray arrayWithArray:[self subviews]])
        [subview updateConstraintsForSubtreeIfNeeded];
    if ([self needsUpdateConstraints]) {
        NSViewController *controller = PDViewControllerForView(self);

        if (controller != nil)
            [controller updateViewConstraints];
        else
            [self updateConstraints];
    }
}

// the least size its constraints allow. Without any the intrinsic size, or else the extent of its subviews
- (NSSize)fittingSize
{
    NSSize size;

    if (PDLayoutFit(self, -1, &size))
        return size;
    size = [self intrinsicContentSize];

    if (size.width >= 0 && size.height >= 0)
        return size;
    NSSize extent = NSZeroSize;
    for (NSView *subview in [self subviews]) {
        NSRect frame = [subview frame];
        extent.width = MAX(extent.width, NSMaxX(frame));
        extent.height = MAX(extent.height, NSMaxY(frame));
    }
    return NSMakeSize(size.width >= 0 ? size.width : extent.width, size.height >= 0 ? size.height : extent.height);
}

@end

static char PDAXTitleKey, PDAXRoleKey, PDAXRoleDescriptionKey, PDAXDescriptionKey, PDAXElementKey, PDAXTitleUIKey, PDAXSharedFocusKey, PDAXFocusedKey;

// accessibility attributes an application sets on its own views and cells, kept for reading back
@implementation NSObject (AccessibilityAttributes)

- (NSString *)accessibilityRole
{
    return PDGet(self, &PDAXRoleKey);
}

- (void)setAccessibilityRole:(NSString *)role
{
    PDSet(self, &PDAXRoleKey, [[role copy] autorelease]);
}

- (NSString *)accessibilityRoleDescription
{
    return PDGet(self, &PDAXRoleDescriptionKey);
}

- (void)setAccessibilityRoleDescription:(NSString *)description
{
    PDSet(self, &PDAXRoleDescriptionKey, [[description copy] autorelease]);
}

- (void)setAccessibilityDescription:(NSString *)description
{
    PDSet(self, &PDAXDescriptionKey, [[description copy] autorelease]);
}

- (BOOL)isAccessibilityElement
{
    return PDGetInteger(self, &PDAXElementKey, NO);
}

- (void)setAccessibilityElement:(BOOL)flag
{
    PDSetInteger(self, &PDAXElementKey, flag);
}

- (NSString *)accessibilityTitle
{
    return PDGet(self, &PDAXTitleKey);
}

- (void)setAccessibilityTitle:(NSString *)title
{
    PDSet(self, &PDAXTitleKey, [[title copy] autorelease]);
}

- (id)accessibilityTitleUIElement
{
    return PDGet(self, &PDAXTitleUIKey);
}

- (void)setAccessibilityTitleUIElement:(id)element
{
    PDSet(self, &PDAXTitleUIKey, element);
}

- (NSArray *)accessibilitySharedFocusElements
{
    return PDGet(self, &PDAXSharedFocusKey);
}

- (void)setAccessibilitySharedFocusElements:(NSArray *)elements
{
    PDSet(self, &PDAXSharedFocusKey, [[elements copy] autorelease]);
}

- (BOOL)isAccessibilityFocused
{
    return PDGetInteger(self, &PDAXFocusedKey, NO);
}

- (void)setAccessibilityFocused:(BOOL)flag
{
    PDSetInteger(self, &PDAXFocusedKey, flag);
}

@end

static char PDVerticalElasticityKey, PDHorizontalElasticityKey;
static char PDContentInsetsKey, PDScrollerInsetsKey, PDAutoContentInsetsKey;

@implementation NSClipView (PDContentInsets)

- (NSEdgeInsets)contentInsets
{
    NSValue *val = PDGet(self, &PDContentInsetsKey);
    NSEdgeInsets insets = NSEdgeInsetsMake(0, 0, 0, 0);
    if (val != nil) {
        [val getValue:&insets];
    }
    return insets;
}

- (void)setContentInsets:(NSEdgeInsets)insets
{
    PDSet(self, &PDContentInsetsKey, [NSValue valueWithBytes:&insets objCType:@encode(NSEdgeInsets)]);
}

- (BOOL)automaticallyAdjustsContentInsets
{
    return PDGetInteger(self, &PDAutoContentInsetsKey, 1) != 0;
}

- (void)setAutomaticallyAdjustsContentInsets:(BOOL)flag
{
    PDSetInteger(self, &PDAutoContentInsetsKey, flag ? 1 : 0);
}

@end

@implementation NSScrollView (ElasticityAndKnob)

- (NSEdgeInsets)contentInsets
{
    NSValue *val = PDGet(self, &PDContentInsetsKey);
    NSEdgeInsets insets = NSEdgeInsetsMake(0, 0, 0, 0);
    if (val != nil) {
        [val getValue:&insets];
    }
    return insets;
}

- (void)setContentInsets:(NSEdgeInsets)insets
{
    PDSet(self, &PDContentInsetsKey, [NSValue valueWithBytes:&insets objCType:@encode(NSEdgeInsets)]);
    NSClipView *cv = [self contentView];
    if (cv != nil) {
        [cv setContentInsets:insets];
    }
}

- (NSEdgeInsets)scrollerInsets
{
    NSValue *val = PDGet(self, &PDScrollerInsetsKey);
    NSEdgeInsets insets = NSEdgeInsetsMake(0, 0, 0, 0);
    if (val != nil) {
        [val getValue:&insets];
    }
    return insets;
}

- (void)setScrollerInsets:(NSEdgeInsets)insets
{
    PDSet(self, &PDScrollerInsetsKey, [NSValue valueWithBytes:&insets objCType:@encode(NSEdgeInsets)]);
}

- (BOOL)automaticallyAdjustsContentInsets
{
    return PDGetInteger(self, &PDAutoContentInsetsKey, 1) != 0;
}

- (void)setAutomaticallyAdjustsContentInsets:(BOOL)flag
{
    PDSetInteger(self, &PDAutoContentInsetsKey, flag ? 1 : 0);
    NSClipView *cv = [self contentView];
    if (cv != nil) {
        [cv setAutomaticallyAdjustsContentInsets:flag];
    }
}

- (NSScrollElasticity)verticalScrollElasticity
{
    return PDGetInteger(self, &PDVerticalElasticityKey, NSScrollElasticityAutomatic);
}

- (void)setVerticalScrollElasticity:(NSScrollElasticity)elasticity
{
    PDSetInteger(self, &PDVerticalElasticityKey, elasticity);
}

- (NSScrollElasticity)horizontalScrollElasticity
{
    return PDGetInteger(self, &PDHorizontalElasticityKey, NSScrollElasticityAutomatic);
}

- (void)setHorizontalScrollElasticity:(NSScrollElasticity)elasticity
{
    PDSetInteger(self, &PDHorizontalElasticityKey, elasticity);
}

@end

static char PDActionMaskKey, PDMenuItemKey, PDMenuFontKey;

static char PDCellMenuKey, PDMenuShowsStateColumnKey;

@implementation NSCell (ActionMask)

// the events that send the action, kept and returned as the previous mask
- (NSInteger)sendActionOn:(NSEventMask)mask
{
    NSInteger previous = PDGetInteger(self, &PDActionMaskKey, NSLeftMouseUpMask);

    PDSetInteger(self, &PDActionMaskKey, mask);
    return previous;
}

- (NSMenu *)menu
{
    return PDGet(self, &PDCellMenuKey);
}

- (void)setMenu:(NSMenu *)menu
{
    PDSet(self, &PDCellMenuKey, menu);
}

static char PDUsesSingleLineModeKey;

- (BOOL)usesSingleLineMode
{
    return PDGetInteger(self, &PDUsesSingleLineModeKey, 0) != 0;
}

- (void)setUsesSingleLineMode:(BOOL)flag
{
    PDSetInteger(self, &PDUsesSingleLineModeKey, flag ? 1 : 0);
}

@end

static char PDMaxLinesKey, PDPrefMaxLayoutWidthKey, PDAllowsTighteningKey, PDLineBreakStrategyKey;

@implementation NSControl (PDCellForwarding)

- (BOOL)usesSingleLineMode
{
    return [[self cell] usesSingleLineMode];
}

- (void)setUsesSingleLineMode:(BOOL)flag
{
    [[self cell] setUsesSingleLineMode:flag];
}

- (NSLineBreakMode)lineBreakMode
{
    return [[self cell] lineBreakMode];
}

- (void)setLineBreakMode:(NSLineBreakMode)mode
{
    [[self cell] setLineBreakMode:mode];
}

@end

@implementation NSTextField (PDModernTextField)

- (NSInteger)maximumNumberOfLines
{
    return PDGetInteger(self, &PDMaxLinesKey, 0);
}

- (void)setMaximumNumberOfLines:(NSInteger)lines
{
    PDSetInteger(self, &PDMaxLinesKey, lines);
}

- (CGFloat)preferredMaxLayoutWidth
{
    NSNumber *n = PDGet(self, &PDPrefMaxLayoutWidthKey);
    return n != nil ? [n doubleValue] : 0.0;
}

- (void)setPreferredMaxLayoutWidth:(CGFloat)width
{
    PDSet(self, &PDPrefMaxLayoutWidthKey, [NSNumber numberWithDouble:width]);
    [self invalidateIntrinsicContentSize];
}

- (BOOL)allowsDefaultTighteningForTruncation
{
    return PDGetInteger(self, &PDAllowsTighteningKey, 0) != 0;
}

- (void)setAllowsDefaultTighteningForTruncation:(BOOL)flag
{
    PDSetInteger(self, &PDAllowsTighteningKey, flag ? 1 : 0);
}

- (NSUInteger)lineBreakStrategy
{
    return (NSUInteger)PDGetInteger(self, &PDLineBreakStrategyKey, 0);
}

- (void)setLineBreakStrategy:(NSUInteger)strategy
{
    PDSetInteger(self, &PDLineBreakStrategyKey, (NSInteger)strategy);
}

@end

@implementation NSMenu (PDShowsStateColumn)

- (BOOL)showsStateColumn
{
    return PDGetInteger(self, &PDMenuShowsStateColumnKey, 1) != 0;
}

- (void)setShowsStateColumn:(BOOL)flag
{
    PDSetInteger(self, &PDMenuShowsStateColumnKey, flag ? 1 : 0);
}

@end

@implementation NSWindow (PDKeyAppearance)

- (BOOL)hasKeyAppearance
{
    return [self isKeyWindow];
}

@end

@implementation NSButton (ActionMask)

- (NSInteger)sendActionOn:(NSEventMask)mask
{
    return [[self cell] sendActionOn:mask];
}

@end

@implementation NSPopUpButtonCell (MenuItemAndFlags)

- (BOOL)usesItemFromMenu
{
    return _usesItemFromMenu;
}

- (void)setUsesItemFromMenu:(BOOL)flag
{
    _usesItemFromMenu = flag;
}

// the item standing in for the selection when the title is not taken from the menu
- (NSMenuItem *)menuItem
{
    return PDGet(self, &PDMenuItemKey);
}

- (void)setMenuItem:(NSMenuItem *)item
{
    PDSet(self, &PDMenuItemKey, item);
}

@end

@implementation NSMenu (MenuFont)

- (NSFont *)font
{
    NSFont *font = PDGet(self, &PDMenuFontKey);

    return font ? font : [NSFont menuFontOfSize:0];
}

- (void)setFont:(NSFont *)font
{
    PDSet(self, &PDMenuFontKey, font);
}

@end

static char PDMenuAppearanceKey;

@implementation NSMenu (MenuAppearance)

- (NSAppearance *)appearance
{
    return PDGet(self, &PDMenuAppearanceKey);
}

- (void)setAppearance:(NSAppearance *)appearance
{
    PDSet(self, &PDMenuAppearanceKey, appearance);
}

- (NSAppearance *)effectiveAppearance
{
    NSAppearance *appearance = [self appearance];

    if (appearance == nil)
        appearance = [NSApp effectiveAppearance];
    return appearance ? appearance : [NSAppearance currentAppearance];
}

@end

@implementation NSBundle (ImageResources)

// a named image from the bundle's asset catalog or its resources, nil when none matches
- (NSImage *)imageForResource:(NSString *)name
{
    NSImage *image = PDAssetCatalogImageNamed(self, name);
    if (image)
        return image;
    NSString *path = [self pathForImageResource:name];

    return path ? [[[NSImage alloc] initByReferencingFile:path] autorelease] : nil;
}

@end

// what the Java runtime library adds to AppKit on macOS: cursors by their Java names, menus whose items Java enables
@implementation NSCursor (JavaRuntimeCursors)

+ (NSCursor *)javaBusyButClickableCursor
{
    return [self busyButClickableCursor];
}

// the hand is the nearest of the shapes here to a move cursor
+ (NSCursor *)javaMoveCursor
{
    return [self openHandCursor];
}

+ (NSCursor *)javaResizeNECursor
{
    return [self frameResizeCursorFromPosition:NSCursorFrameResizePositionTopRight inDirections:NSCursorFrameResizeDirectionsInward | NSCursorFrameResizeDirectionsOutward];
}

+ (NSCursor *)javaResizeNWCursor
{
    return [self frameResizeCursorFromPosition:NSCursorFrameResizePositionTopLeft inDirections:NSCursorFrameResizeDirectionsInward | NSCursorFrameResizeDirectionsOutward];
}

+ (NSCursor *)javaResizeSECursor
{
    return [self frameResizeCursorFromPosition:NSCursorFrameResizePositionBottomRight inDirections:NSCursorFrameResizeDirectionsInward | NSCursorFrameResizeDirectionsOutward];
}

+ (NSCursor *)javaResizeSWCursor
{
    return [self frameResizeCursorFromPosition:NSCursorFrameResizePositionBottomLeft inDirections:NSCursorFrameResizeDirectionsInward | NSCursorFrameResizeDirectionsOutward];
}

static BOOL PDJavaCursorInBackground;

+ (void)javaSetAllowsCursorSetInBackground:(BOOL)flag
{
    PDJavaCursorInBackground = flag;
}

@end

@implementation NSMenu (JavaRuntimeMenus)

// Java sets each item's enabled state itself, so the menu does not ask targets to validate
static char PDJavaMenuKey;

+ (NSMenu *)javaMenuWithTitle:(NSString *)title
{
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:title ? title : @""] autorelease];

    [menu setAutoenablesItems:NO];
    PDSetInteger(menu, &PDJavaMenuKey, YES);
    return menu;
}

// whether the menu came from +javaMenuWithTitle:
- (BOOL)isJavaMenu
{
    return PDGetInteger(self, &PDJavaMenuKey, NO);
}

- (void)setJavaMenuDelegate:(id)delegate
{
    [self setDelegate:delegate];
}

@end

BOOL NSSolariumEnabled(void) {
    return NO;
}

@implementation NSMenuItem (PDModernMenuItem)

// the text a menu shows for the item's shortcut in place of the one built from its key equivalent
static char PDKeyEquivalentDisplayOverrideKey;

- (void)_setKeyEquivalentDisplayOverride:(NSString *)display
{
    objc_setAssociatedObject(self, &PDKeyEquivalentDisplayOverrideKey, display, OBJC_ASSOCIATION_COPY_NONATOMIC);
}

- (NSString *)_keyEquivalentDisplayOverride
{
    return objc_getAssociatedObject(self, &PDKeyEquivalentDisplayOverrideKey);
}
+ (NSString *)_systemImageNameForAction:(SEL)action tag:(NSInteger)tag {
    (void)action; (void)tag;
    return nil;
}
@end

@implementation NSFont (PDModernMonospacedDigit)
+ (NSFont *)monospacedDigitSystemFontOfSize:(CGFloat)fontSize weight:(CGFloat)weight {
    return [self systemFontOfSize:fontSize weight:weight];
}
@end

@implementation NSColor (PDModernColorSpace)
+ (NSColor *)colorWithColorSpace:(NSColorSpace *)space components:(const CGFloat *)components count:(NSInteger)numberOfComponents {
    (void)space;
    if (components == NULL || numberOfComponents <= 0)
        return [NSColor blackColor];
    if (numberOfComponents == 2)
        return [NSColor colorWithCalibratedWhite:components[0] alpha:components[1]];
    if (numberOfComponents >= 4)
        return [NSColor colorWithCalibratedRed:components[0] green:components[1] blue:components[2] alpha:components[3]];
    if (numberOfComponents == 3)
        return [NSColor colorWithCalibratedRed:components[0] green:components[1] blue:components[2] alpha:1.0];
    return [NSColor colorWithCalibratedWhite:components[0] alpha:1.0];
}
@end

const CGFloat NSSplitViewItemUnspecifiedDimension = -1.0;
NSString *const NSAppearanceNameControlStrip = @"NSAppearanceNameControlStrip";

static char PDTextContentTypeKey;

@implementation NSTextField (NSTextContent)

- (NSString *)contentType
{
    return objc_getAssociatedObject(self, &PDTextContentTypeKey);
}

- (void)setContentType:(NSString *)type
{
    objc_setAssociatedObject(self, &PDTextContentTypeKey, type, OBJC_ASSOCIATION_COPY);
}

@end

@implementation NSTextView (NSTextContent)

- (NSString *)contentType
{
    return objc_getAssociatedObject(self, &PDTextContentTypeKey);
}

- (void)setContentType:(NSString *)type
{
    objc_setAssociatedObject(self, &PDTextContentTypeKey, type, OBJC_ASSOCIATION_COPY);
}

@end
