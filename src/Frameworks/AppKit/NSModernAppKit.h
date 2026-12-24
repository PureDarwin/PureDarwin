// NSModernAppKit.h - newer API on existing AppKit classes that current applications use
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSTextView.h>
#import <AppKit/NSTextField.h>
#import <Foundation/Foundation.h>
#import <AppKit/AppKitExport.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSColorSpace.h>
#import <AppKit/NSGraphicsContext.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSView.h>
#import <AppKit/NSMenu.h>
#import <AppKit/NSPopUpButtonCell.h>
#import <AppKit/NSSavePanel.h>
#import <AppKit/NSButton.h>
#import <AppKit/NSTextField.h>
#import <AppKit/NSScreen.h>
#import <AppKit/NSSpellChecker.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSScroller.h>
#import <AppKit/NSScrollView.h>
#import <AppKit/NSCursor.h>
#import <AppKit/NSWorkspace.h>
#import <AppKit/NSMenuItem.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSCell.h>
#import <AppKit/NSLayoutConstraint.h>
#import <AppKit/NSStatusItem.h>
#import <AppKit/NSPopover.h>

#ifndef PD_NSEDGEINSETS_DEFINED
#define PD_NSEDGEINSETS_DEFINED 1
typedef struct NSEdgeInsets {
    CGFloat top;
    CGFloat left;
    CGFloat bottom;
    CGFloat right;
} NSEdgeInsets;

static inline NSEdgeInsets NSEdgeInsetsMake(CGFloat top, CGFloat left, CGFloat bottom, CGFloat right)
{
    NSEdgeInsets insets = { top, left, bottom, right };
    return insets;
}
#endif

typedef NS_ENUM(NSInteger, NSUserInterfaceLayoutDirection) {
    NSUserInterfaceLayoutDirectionLeftToRight = 0,
    NSUserInterfaceLayoutDirectionRightToLeft = 1,
};

typedef NS_OPTIONS(NSUInteger, NSApplicationPresentationOptions) {
    NSApplicationPresentationDefault = 0,
    NSApplicationPresentationAutoHideDock = 1 << 0,
    NSApplicationPresentationHideDock = 1 << 1,
    NSApplicationPresentationAutoHideMenuBar = 1 << 2,
    NSApplicationPresentationHideMenuBar = 1 << 3,
    NSApplicationPresentationDisableAppleMenu = 1 << 4,
    NSApplicationPresentationDisableProcessSwitching = 1 << 5,
    NSApplicationPresentationDisableForceQuit = 1 << 6,
    NSApplicationPresentationDisableSessionTermination = 1 << 7,
    NSApplicationPresentationDisableHideApplication = 1 << 8,
    NSApplicationPresentationDisableMenuBarTransparency = 1 << 9,
    NSApplicationPresentationFullScreen = 1 << 10,
    NSApplicationPresentationAutoHideToolbar = 1 << 11,
    NSApplicationPresentationDisableCursorLocationAssistance = 1 << 12,
};

typedef NS_ENUM(NSInteger, NSWindowAnimationBehavior) {
    NSWindowAnimationBehaviorDefault = 0,
    NSWindowAnimationBehaviorNone = 2,
    NSWindowAnimationBehaviorDocumentWindow = 3,
    NSWindowAnimationBehaviorUtilityWindow = 4,
    NSWindowAnimationBehaviorAlertPanel = 5,
};

typedef NS_ENUM(NSInteger, NSTitlebarSeparatorStyle) {
    NSTitlebarSeparatorStyleAutomatic = 0,
    NSTitlebarSeparatorStyleNone,
    NSTitlebarSeparatorStyleLine,
    NSTitlebarSeparatorStyleShadow,
};

APPKIT_EXPORT NSString *const NSImageHintCTM;
APPKIT_EXPORT NSString *const NSImageHintInterpolation;
APPKIT_EXPORT NSString *const NSImageHintUserInterfaceLayoutDirection;

APPKIT_EXPORT NSString *const NSTextContentTypeURL;
APPKIT_EXPORT NSString *const NSTextContentTypeAddressCity;
APPKIT_EXPORT NSString *const NSTextContentTypeAddressCityAndState;
APPKIT_EXPORT NSString *const NSTextContentTypeAddressState;
APPKIT_EXPORT NSString *const NSTextContentTypeBirthdate;
APPKIT_EXPORT NSString *const NSTextContentTypeBirthdateDay;
APPKIT_EXPORT NSString *const NSTextContentTypeBirthdateMonth;
APPKIT_EXPORT NSString *const NSTextContentTypeBirthdateYear;
APPKIT_EXPORT NSString *const NSTextContentTypeCountryName;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardExpiration;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardExpirationMonth;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardExpirationYear;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardFamilyName;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardGivenName;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardMiddleName;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardName;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardNumber;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardSecurityCode;
APPKIT_EXPORT NSString *const NSTextContentTypeCreditCardType;
APPKIT_EXPORT NSString *const NSTextContentTypeDateTime;
APPKIT_EXPORT NSString *const NSTextContentTypeEmailAddress;
APPKIT_EXPORT NSString *const NSTextContentTypeFamilyName;
APPKIT_EXPORT NSString *const NSTextContentTypeFlightNumber;
APPKIT_EXPORT NSString *const NSTextContentTypeFullStreetAddress;
APPKIT_EXPORT NSString *const NSTextContentTypeGivenName;
APPKIT_EXPORT NSString *const NSTextContentTypeJobTitle;
APPKIT_EXPORT NSString *const NSTextContentTypeLocation;
APPKIT_EXPORT NSString *const NSTextContentTypeMiddleName;
APPKIT_EXPORT NSString *const NSTextContentTypeName;
APPKIT_EXPORT NSString *const NSTextContentTypeNamePrefix;
APPKIT_EXPORT NSString *const NSTextContentTypeNameSuffix;
APPKIT_EXPORT NSString *const NSTextContentTypeNewPassword;
APPKIT_EXPORT NSString *const NSTextContentTypeNickname;
APPKIT_EXPORT NSString *const NSTextContentTypeOneTimeCode;
APPKIT_EXPORT NSString *const NSTextContentTypeOrganizationName;
APPKIT_EXPORT NSString *const NSTextContentTypePassword;
APPKIT_EXPORT NSString *const NSTextContentTypePostalCode;
APPKIT_EXPORT NSString *const NSTextContentTypeShipmentTrackingNumber;
APPKIT_EXPORT NSString *const NSTextContentTypeStreetAddressLine1;
APPKIT_EXPORT NSString *const NSTextContentTypeStreetAddressLine2;
APPKIT_EXPORT NSString *const NSTextContentTypeSublocality;
APPKIT_EXPORT NSString *const NSTextContentTypeTelephoneNumber;
APPKIT_EXPORT NSString *const NSTextContentTypeUsername;
APPKIT_EXPORT NSString *const NSContentObjectBinding;
APPKIT_EXPORT NSString *const NSTextEncodingNameDocumentOption;
APPKIT_EXPORT NSString *const NSPasteboardNameFont;
APPKIT_EXPORT NSString *const NSPasteboardNameRuler;
APPKIT_EXPORT NSString *const NSWorkspaceDidHideApplicationNotification;
APPKIT_EXPORT NSString *const NSWorkspaceDidUnhideApplicationNotification;
APPKIT_EXPORT NSString *const NSApplicationDidChangeOcclusionStateNotification;

@interface NSColor (ModernColorSpaces)
+ (NSColor *)colorWithSRGBRed:(CGFloat)red green:(CGFloat)green blue:(CGFloat)blue alpha:(CGFloat)alpha;
+ (NSColor *)colorWithDisplayP3Red:(CGFloat)red green:(CGFloat)green blue:(CGFloat)blue alpha:(CGFloat)alpha;
@end

@interface NSColorSpace (ModernColorSpaces)
+ (NSColorSpace *)sRGBColorSpace;
+ (NSColorSpace *)displayP3ColorSpace;
@end

@interface NSGraphicsContext (CGContext)
+ (NSGraphicsContext *)graphicsContextWithCGContext:(CGContextRef)context flipped:(BOOL)flipped;
@property(readonly) CGContextRef CGContext;
@end

@interface NSImage (ModernDrawing)
+ (NSImage *)imageWithSize:(NSSize)size flipped:(BOOL)flipped drawingHandler:(BOOL (^)(NSRect dstRect))drawingHandler;
- (CGImageRef)CGImageForProposedRect:(NSRect *)proposedDestRect context:(NSGraphicsContext *)context hints:(NSDictionary *)hints;
@end

@interface NSWindow (ModernWindow)
@property(readonly) NSRect contentLayoutRect;
@property NSTitlebarSeparatorStyle titlebarSeparatorStyle;
@property NSWindowAnimationBehavior animationBehavior;
@property(readonly) NSUserInterfaceLayoutDirection windowTitlebarLayoutDirection;
- (void)disableSnapshotRestoration;
- (void)enableSnapshotRestoration;
- (void)beginSheet:(NSWindow *)sheet completionHandler:(void (^)(NSModalResponse returnCode))handler;
- (void)beginCriticalSheet:(NSWindow *)sheet completionHandler:(void (^)(NSModalResponse returnCode))handler;
- (void)endSheet:(NSWindow *)sheet;
- (void)endSheet:(NSWindow *)sheet returnCode:(NSModalResponse)returnCode;
@property(readonly) NSWindow *sheetParent;
@property(readonly) NSArray *sheets;
@end

@interface NSView (ModernView)
@property(readonly) NSEdgeInsets safeAreaInsets;
@property(readonly) NSRect safeAreaRect;
@property(copy) NSString *accessibilityLabel;
@property NSUserInterfaceLayoutDirection userInterfaceLayoutDirection;
@end

@interface NSApplication (ModernApplication)
@property NSApplicationPresentationOptions presentationOptions;
@property(readonly) NSApplicationPresentationOptions currentSystemPresentationOptions;
@property(readonly, getter=isFullKeyboardAccessEnabled) BOOL fullKeyboardAccessEnabled;
@property(readonly) NSUserInterfaceLayoutDirection userInterfaceLayoutDirection;
- (BOOL)_isRunningModal;
- (BOOL)_isRunningAppModal;
@end

@interface NSMenu (ModernMenu)
@property BOOL allowsContextMenuPlugIns;
- (void)cancelTracking;
- (void)cancelTrackingWithoutAnimation;
- (void)performActionForItemAtIndex:(NSInteger)index;
@end

@interface NSPopUpButtonCell (ModernPopUp)
- (void)attachPopUpWithFrame:(NSRect)cellFrame inView:(NSView *)controlView;
- (void)dismissPopUp;
- (void)performClickWithFrame:(NSRect)frame inView:(NSView *)controlView;
@end

@interface NSSavePanel (ModernSavePanel)
@property(copy) NSString *nameFieldStringValue;
@property(copy) NSURL *directoryURL;
@property BOOL canSelectHiddenExtension;
@property(getter=isExtensionHidden) BOOL extensionHidden;
@property BOOL showsHiddenFiles;
- (void)beginWithCompletionHandler:(void (^)(NSInteger result))handler;
- (void)beginSheetModalForWindow:(NSWindow *)window completionHandler:(void (^)(NSInteger result))handler;
@end

@interface NSButton (ModernButton)
+ (instancetype)buttonWithTitle:(NSString *)title target:(id)target action:(SEL)action;
+ (instancetype)buttonWithImage:(NSImage *)image target:(id)target action:(SEL)action;
+ (instancetype)buttonWithTitle:(NSString *)title image:(NSImage *)image target:(id)target action:(SEL)action;
+ (instancetype)checkboxWithTitle:(NSString *)title target:(id)target action:(SEL)action;
+ (instancetype)radioButtonWithTitle:(NSString *)title target:(id)target action:(SEL)action;
@property(copy) NSColor *bezelColor;
@property BOOL imageHugsTitle;
@end

@interface NSTextField (ModernTextField)
@property CGFloat preferredMaxLayoutWidth;
+ (instancetype)textFieldWithString:(NSString *)stringValue;
+ (instancetype)labelWithString:(NSString *)stringValue;
+ (instancetype)wrappingLabelWithString:(NSString *)stringValue;
+ (instancetype)labelWithAttributedString:(NSAttributedString *)attributedStringValue;
@end

@interface NSScreen (ModernScreen)
@property(readonly) NSEdgeInsets safeAreaInsets;
@property(readonly) CGFloat maximumPotentialExtendedDynamicRangeColorComponentValue;
@end

@interface NSSpellChecker (ModernSubstitution)
+ (BOOL)isAutomaticDashSubstitutionEnabled;
+ (BOOL)isAutomaticQuoteSubstitutionEnabled;
+ (BOOL)isAutomaticTextCompletionEnabled;
@end

@interface NSBundle (ModernNibLoading)
- (BOOL)loadNibNamed:(NSString *)nibName owner:(id)owner topLevelObjects:(NSArray **)topLevelObjects;
@end

typedef NS_ENUM(NSInteger, NSImageResizingMode) {
    NSImageResizingModeTile = 0,
    NSImageResizingModeStretch,
};

typedef NS_ENUM(NSInteger, NSLayoutConstraintOrientation) {
    NSLayoutConstraintOrientationHorizontal = 0,
    NSLayoutConstraintOrientationVertical = 1,
};

@interface NSEvent (ModernPressure)
@property(readonly) NSInteger eventNumber;
@property(readonly) float pressure;
@end

@interface NSColor (SystemColors)
+ (NSColor *)systemRedColor;
+ (NSColor *)systemGreenColor;
+ (NSColor *)systemBlueColor;
+ (NSColor *)systemOrangeColor;
+ (NSColor *)systemYellowColor;
+ (NSColor *)systemPurpleColor;
+ (NSColor *)systemPinkColor;
+ (NSColor *)systemGrayColor;
@end

@interface NSCell (FocusRingMask)
- (void)drawFocusRingMaskWithFrame:(NSRect)cellFrame inView:(NSView *)controlView;
@end

@interface NSPopUpButtonCell (AltersState)
@property BOOL altersStateOfSelectedItem;
@end

@interface NSImage (Stretching)
@property NSEdgeInsets capInsets;
@property NSImageResizingMode resizingMode;
@end

@interface NSView (ContentHugging)
- (NSLayoutPriority)contentHuggingPriorityForOrientation:(NSLayoutConstraintOrientation)orientation;
- (void)setContentHuggingPriority:(NSLayoutPriority)priority forOrientation:(NSLayoutConstraintOrientation)orientation;
@end

@interface NSObject (AccessibilitySelectors)
- (BOOL)isAccessibilitySelectorAllowed:(SEL)selector;
@end

@class NSStatusItem;

// the button a status item shows, its image, title and action reach the item
@interface NSStatusBarButton : NSButton {
    NSStatusItem *_statusItem;
    BOOL _appearsDisabled;
}
@property BOOL appearsDisabled;
@end

@interface NSStatusItem (Button)
@property(readonly, strong) NSStatusBarButton *button;
@end

@interface NSImage (AlignmentRect)
@property NSRect alignmentRect;
@end

@interface NSPopover (Anchor)
@property BOOL shouldHideAnchor;
@end

@interface NSResponder (ParagraphSelection)
- (void)moveToBeginningOfParagraphAndModifySelection:(id)sender;
- (void)moveToEndOfParagraphAndModifySelection:(id)sender;
- (void)moveParagraphForwardAndModifySelection:(id)sender;
- (void)moveParagraphBackwardAndModifySelection:(id)sender;
- (void)startDictation:(id)sender;
@end

typedef NS_ENUM(NSInteger, NSWindowTabbingMode) {
    NSWindowTabbingModeAutomatic = 0,
    NSWindowTabbingModePreferred = 1,
    NSWindowTabbingModeDisallowed = 2,
};

@interface NSWindow (Tabbing)
@property NSWindowTabbingMode tabbingMode;
@property(copy) NSString *tabbingIdentifier;
@end

typedef NS_OPTIONS(NSUInteger, NSTouchTypeMask) {
    NSTouchTypeMaskDirect = 1 << 0,
    NSTouchTypeMaskIndirect = 1 << 1,
};

typedef NS_OPTIONS(NSUInteger, NSTouchPhase) {
    NSTouchPhaseBegan = 1 << 0,
    NSTouchPhaseMoved = 1 << 1,
    NSTouchPhaseStationary = 1 << 2,
    NSTouchPhaseEnded = 1 << 3,
    NSTouchPhaseCancelled = 1 << 4,
    NSTouchPhaseTouching = NSTouchPhaseBegan | NSTouchPhaseMoved | NSTouchPhaseStationary,
    NSTouchPhaseAny = NSUIntegerMax,
};

@interface NSView (AlignmentAndTouches)
- (NSRect)alignmentRectForFrame:(NSRect)frame;
- (NSRect)frameForAlignmentRect:(NSRect)alignmentRect;
@property NSTouchTypeMask allowedTouchTypes;
@end

typedef NS_ENUM(NSUInteger, NSPointingDeviceType) {
    NSPointingDeviceTypeUnknown = 0,
    NSPointingDeviceTypePen = 1,
    NSPointingDeviceTypeCursor = 2,
    NSPointingDeviceTypeEraser = 3,
};

@interface NSEvent (TabletAndTouches)
+ (NSTimeInterval)keyRepeatDelay;
+ (NSTimeInterval)keyRepeatInterval;
- (NSSet *)touchesMatchingPhase:(NSTouchPhase)phase inView:(NSView *)view;
@property(readonly) NSInteger absoluteZ;
@property(readonly) NSPointingDeviceType pointingDeviceType;
@property(readonly) NSUInteger vendorPointingDeviceType;
@property(readonly) NSUInteger buttonMask;
@property(readonly) NSUInteger capabilityMask;
@property(readonly) NSUInteger deviceID;
@property(readonly) unsigned long long uniqueID;
@end

@interface NSMenuItem (DestructiveAction)
@property BOOL hasDestructiveAction;
@end

@interface NSSavePanel (ContentTypes)
@property(copy) NSArray *allowedFileTypes;
@property(copy) NSArray *allowedContentTypes;
@property(copy) NSString *nameFieldLabel;
@property(getter=isAccessoryViewDisclosed) BOOL accessoryViewDisclosed;
// the Tags row of a save panel, its names are what the person left in the field
@property BOOL showsTagField;
@property(copy) NSArray *tagNames;
@end

@interface NSWorkspace (ContentTypeIcons)
- (NSImage *)iconForContentType:(id)contentType;
@end

@interface NSColorSpace (ICCProfiles)
- (instancetype)initWithICCProfileData:(NSData *)iccData;
@end

typedef NS_OPTIONS(NSUInteger, NSWindowListOptions) {
    NSWindowListOrderedFrontToBack = 1 << 0,
};

@interface NSApplication (WindowEnumeration)
- (void)enumerateWindowsWithOptions:(NSWindowListOptions)options usingBlock:(void (^)(NSWindow *window, BOOL *stop))block;
@end

@interface NSView (AutoLayoutState)
- (NSLayoutPriority)contentCompressionResistancePriorityForOrientation:(NSLayoutConstraintOrientation)orientation;
- (void)setContentCompressionResistancePriority:(NSLayoutPriority)priority forOrientation:(NSLayoutConstraintOrientation)orientation;
- (NSSize)intrinsicContentSize;
@property(readonly) NSEdgeInsets alignmentRectInsets;
- (NSRect)alignmentRectForFrame:(NSRect)frame;
- (NSRect)frameForAlignmentRect:(NSRect)alignmentRect;
@property(readonly) CGFloat baselineOffsetFromBottom;
@property(readonly) CGFloat firstBaselineOffsetFromTop;
- (void)invalidateIntrinsicContentSize;
- (BOOL)needsUpdateConstraints;
- (void)setNeedsUpdateConstraints:(BOOL)flag;
- (void)updateConstraints;
- (void)updateConstraintsForSubtreeIfNeeded;
- (NSSize)fittingSize;
@end

@interface NSObject (AccessibilityAttributes)
- (NSString *)accessibilityRole;
- (void)setAccessibilityRole:(NSString *)role;
- (NSString *)accessibilityRoleDescription;
- (void)setAccessibilityRoleDescription:(NSString *)description;
- (void)setAccessibilityDescription:(NSString *)description;
- (BOOL)isAccessibilityElement;
- (void)setAccessibilityElement:(BOOL)flag;
- (id)accessibilityTitleUIElement;
- (void)setAccessibilityTitleUIElement:(id)element;
- (NSArray *)accessibilitySharedFocusElements;
- (void)setAccessibilitySharedFocusElements:(NSArray *)elements;
- (BOOL)isAccessibilityFocused;
- (void)setAccessibilityFocused:(BOOL)flag;
@end

typedef NS_ENUM(NSInteger, NSScrollElasticity) {
    NSScrollElasticityAutomatic = 0,
    NSScrollElasticityNone = 1,
    NSScrollElasticityAllowed = 2,
};

@interface NSScrollView (ElasticityAndKnob)
- (NSScrollElasticity)verticalScrollElasticity;
- (void)setVerticalScrollElasticity:(NSScrollElasticity)elasticity;
- (NSScrollElasticity)horizontalScrollElasticity;
- (void)setHorizontalScrollElasticity:(NSScrollElasticity)elasticity;
@end

@interface NSCell (ActionMask)
- (NSInteger)sendActionOn:(NSEventMask)mask;
@end

@interface NSButton (ActionMask)
- (NSInteger)sendActionOn:(NSEventMask)mask;
@end

@interface NSPopUpButtonCell (MenuItemAndFlags)
- (BOOL)usesItemFromMenu;
- (void)setUsesItemFromMenu:(BOOL)flag;
- (NSMenuItem *)menuItem;
- (void)setMenuItem:(NSMenuItem *)item;
@end

@interface NSMenu (MenuFont)
- (NSFont *)font;
- (void)setFont:(NSFont *)font;
@end

// a menu can carry its own appearance like a window or view, nil follows the application's
@interface NSMenu (MenuAppearance) <NSAppearanceCustomization>
@property(retain) NSAppearance *appearance;
@property(readonly, retain) NSAppearance *effectiveAppearance;
@end

@interface NSBundle (ImageResources)
- (NSImage *)imageForResource:(NSString *)name;
@end

@interface NSCursor (JavaRuntimeCursors)
+ (NSCursor *)javaBusyButClickableCursor;
+ (NSCursor *)javaMoveCursor;
+ (NSCursor *)javaResizeNECursor;
+ (NSCursor *)javaResizeNWCursor;
+ (NSCursor *)javaResizeSECursor;
+ (NSCursor *)javaResizeSWCursor;
+ (void)javaSetAllowsCursorSetInBackground:(BOOL)flag;
@end

@interface NSMenu (JavaRuntimeMenus)
+ (NSMenu *)javaMenuWithTitle:(NSString *)title;
- (void)setJavaMenuDelegate:(id)delegate;
- (BOOL)isJavaMenu;
@end

@class NSUserNotification;
@class NSUserNotificationCenter;
@protocol NSUserNotificationCenterDelegate <NSObject>
@optional
- (void)userNotificationCenter:(NSUserNotificationCenter *)center didDeliverNotification:(NSUserNotification *)notification;
- (void)userNotificationCenter:(NSUserNotificationCenter *)center didActivateNotification:(NSUserNotification *)notification;
- (BOOL)userNotificationCenter:(NSUserNotificationCenter *)center shouldPresentNotification:(NSUserNotification *)notification;
@end

typedef NSInteger NSUnderlineStyle;

@interface NSTouch : NSObject <NSCopying>
@property (readonly, strong) id<NSObject, NSCopying> identity;
@property (readonly) NSUInteger phase;
@property (readonly) NSPoint normalizedPosition;
@property (readonly, getter=isResting) BOOL resting;
@property (readonly, strong, nullable) id device;
@property (readonly) NSSize deviceSize;
@end

typedef NSString *NSAccessibilityRole;
typedef NSString *NSAccessibilitySubrole;
typedef NSString *NSAccessibilityAttributeName;
typedef NSString *NSAccessibilityNotificationName;
typedef NSString *NSAccessibilityActionName;

@interface NSWindow (PDModernProperties)
@property (readonly, getter=isVisible) BOOL visible;
@property (readonly, getter=isKeyWindow) BOOL keyWindow;
@property (readonly, getter=isMainWindow) BOOL mainWindow;
@property (readonly, getter=isMiniaturized) BOOL miniaturized;
@property (readonly, getter=isZoomed) BOOL zoomed;
@property (getter=isRestorable) BOOL restorable;
@property (readonly, getter=isSheet) BOOL sheet;
@property (getter=isReleasedWhenClosed) BOOL releasedWhenClosed;
@property (getter=isExcludedFromWindowsMenu) BOOL excludedFromWindowsMenu;
@property (getter=isOpaque) BOOL opaque;
@property (readonly, nullable) NSWindow *sheetParent;
@end

@interface NSView (PDModernProperties)
@property (getter=isHidden) BOOL hidden;
@property (readonly, getter=isHiddenOrHasHiddenAncestor) BOOL hiddenOrHasHiddenAncestor;
@property (readonly, getter=isOpaque) BOOL opaque;
@property BOOL clipsToBounds;
@property BOOL wantsBestResolutionOpenGLSurface;
@end

@protocol NSViewContentSelectionInfo <NSObject>
@optional
@property (readonly) NSRect selectionAnchorRect;
@end

@class NSUserActivity;
@protocol NSUserActivityRestoring;
@interface NSObject (PDApplicationDelegateAdditions)
- (BOOL)application:(NSApplication *)application continueUserActivity:(NSUserActivity *)userActivity restorationHandler:(void (^)(NSArray *restorableObjects))restorationHandler;
- (BOOL)applicationSupportsSecureRestorableState:(NSApplication *)app;
@end

@interface NSApplication (PDModernProperties)
@property (readonly, getter=isActive) BOOL active;
@property (readonly, getter=isHidden) BOOL hidden;
@property (readonly, nullable) id accessibilityApplicationFocusedUIElement;
@end

@interface NSControl (PDModernProperties)
@property (getter=isEnabled) BOOL enabled;
@property NSControlSize controlSize;
@end

// what a text field or view is for, one of the NSTextContentType names
@interface NSTextField (NSTextContent)
@property(nullable, copy) NSString *contentType;
@end

@interface NSTextView (NSTextContent)
@property(nullable, copy) NSString *contentType;
@end

