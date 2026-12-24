/* Copyright (c) 2006-2007 Christopher J. W. Lloyd
                 2010 Markus Hitter <mah@jump-ing.de>
                 2024 Zoe Knox <zoe@ravynsoft.com>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

// Reviewed for API completeness against 10.6.

#import <AppKit/NSAppearance.h>
#import <AppKit/NSResponder.h>
#import <AppKit/AppKitExport.h>
#import <AppKit/NSView.h>
#import <AppKit/NSDisplay.h>
#import <ApplicationServices/ApplicationServices.h>

@class NSView, NSEvent, NSColor, NSColorSpace, NSCursor, NSImage, NSScreen, NSText, NSTextView, CGWindow, NSPasteboard, NSSheetContext, NSUndoManager, NSButton, NSButtonCell, NSDrawer, NSDockTile, NSToolbar, NSWindowAnimationContext, NSTrackingArea, NSThemeFrame, NSWindowController, NSMenuItem, CARenderer;

NS_ASSUME_NONNULL_BEGIN


typedef NS_OPTIONS(NSUInteger, NSWindowStyleMask) {
    NSWindowStyleMaskBorderless = 0,
    NSWindowStyleMaskTitled = 1 << 0,
    NSWindowStyleMaskClosable = 1 << 1,
    NSWindowStyleMaskMiniaturizable = 1 << 2,
    NSWindowStyleMaskResizable = 1 << 3,
    NSWindowStyleMaskUtilityWindow = 1 << 4,
    NSWindowStyleMaskDocModalWindow = 1 << 6,
    NSWindowStyleMaskNonactivatingPanel = 1 << 7,
    NSWindowStyleMaskTexturedBackground = 1 << 8,
    NSWindowStyleMaskUnifiedTitleAndToolbar = 1 << 12,
    NSWindowStyleMaskHUDWindow = 1 << 13,
    NSWindowStyleMaskFullScreen = 1 << 14,
    NSWindowStyleMaskFullSizeContentView = 1 << 15,
} NS_SWIFT_NAME(NSWindow.StyleMask);

// the spellings from before 10.12
#define NSBorderlessWindowMask NSWindowStyleMaskBorderless
#define NSTitledWindowMask NSWindowStyleMaskTitled
#define NSClosableWindowMask NSWindowStyleMaskClosable
#define NSMiniaturizableWindowMask NSWindowStyleMaskMiniaturizable
#define NSResizableWindowMask NSWindowStyleMaskResizable
#define NSTexturedBackgroundWindowMask NSWindowStyleMaskTexturedBackground
#define NSFullScreenWindowMask NSWindowStyleMaskFullScreen
#define NSFullSizeContentViewWindowMask NSWindowStyleMaskFullSizeContentView

typedef NS_ENUM(NSInteger, NSWindowToolbarStyle) {
    NSWindowToolbarStyleAutomatic = 0,
    NSWindowToolbarStyleExpanded = 1,
    NSWindowToolbarStylePreference = 2,
    NSWindowToolbarStyleUnified = 3,
    NSWindowToolbarStyleUnifiedCompact = 4,
};

typedef NS_ENUM(NSInteger, NSWindowTitleVisibility) {
    NSWindowTitleVisible = 0,
    NSWindowTitleHidden = 1,
};

typedef NS_ENUM(NSUInteger, NSBackingStoreType) {
    NSBackingStoreRetained = 0,
    NSBackingStoreNonretained = 1,
    NSBackingStoreBuffered = 2,
} NS_SWIFT_NAME(NSWindow.BackingStoreType);

typedef NS_ENUM(NSUInteger, NSWindowButton) {
    NSWindowCloseButton,
    NSWindowMiniaturizeButton,
    NSWindowZoomButton,
    NSWindowToolbarButton,
    NSWindowDocumentIconButton,
    NSWindowDocumentVersionsButton = 6,
    NSWindowFullScreenButton = 7,
} NS_SWIFT_NAME(NSWindow.ButtonType);

// whether any part of a window can be seen
typedef NS_OPTIONS(NSUInteger, NSWindowOcclusionState) {
    NSWindowOcclusionStateVisible = 1UL << 1,
};

enum {
    NSWindowNumberListAllApplications = 0x01,
    NSWindowNumberListAllSpaces = 0x10
};
typedef NSUInteger NSWindowNumberListOptions;

enum {
    NSWindowBackingLocationDefault = 0x00,
    NSWindowBackingLocationVideoMemory = 0x01,
    NSWindowBackingLocationMainMemory = 0x02
};
typedef NSUInteger NSWindowBackingLocation;

// the levels themselves, what CGWindowLevelForKey returns, so apps built against Apple's SDK agree with ours
typedef NSInteger NSWindowLevel NS_TYPED_EXTENSIBLE_ENUM NS_SWIFT_NAME(NSWindow.Level);
static const NSWindowLevel NSDesktopWindowLevel NS_SWIFT_NAME(NSWindow.Level.desktop) = INT32_MIN + 25;
static const NSWindowLevel NSBackstopMenuLevel NS_SWIFT_NAME(NSWindow.Level.backstopMenu) = -20;
static const NSWindowLevel NSNormalWindowLevel NS_SWIFT_NAME(NSWindow.Level.normal) = 0;
static const NSWindowLevel NSDockWindowLevel NS_SWIFT_NAME(NSWindow.Level.dock) = 20;
static const NSWindowLevel NSFloatingWindowLevel NS_SWIFT_NAME(NSWindow.Level.floating) = 3;
static const NSWindowLevel NSSubmenuWindowLevel NS_SWIFT_NAME(NSWindow.Level.submenu) = 3;
static const NSWindowLevel NSTornOffMenuWindowLevel NS_SWIFT_NAME(NSWindow.Level.tornOffMenu) = 3;
static const NSWindowLevel NSMainMenuWindowLevel NS_SWIFT_NAME(NSWindow.Level.mainMenu) = 24;
static const NSWindowLevel NSStatusWindowLevel NS_SWIFT_NAME(NSWindow.Level.statusBar) = 25;
static const NSWindowLevel NSModalPanelWindowLevel NS_SWIFT_NAME(NSWindow.Level.modalPanel) = 8;
static const NSWindowLevel NSPopUpMenuWindowLevel NS_SWIFT_NAME(NSWindow.Level.popUpMenu) = 101;
static const NSWindowLevel NSScreenSaverWindowLevel NS_SWIFT_NAME(NSWindow.Level.screenSaver) = 1000;

enum {
    NSWindowCollectionBehaviorDefault = 0x00,
    NSWindowCollectionBehaviorCanJoinAllSpaces = 0x01,
    NSWindowCollectionBehaviorMoveToActiveSpace = 0x02,
    NSWindowCollectionBehaviorManaged = 0x04,
    NSWindowCollectionBehaviorTransient = 0x08,
    NSWindowCollectionBehaviorStationary = 0x10,
    NSWindowCollectionBehaviorParticipatesInCycle = 0x20,
    NSWindowCollectionBehaviorIgnoresCycle = 0x40,
    NSWindowCollectionBehaviorFullScreenPrimary = 1 << 7,
    NSWindowCollectionBehaviorFullScreenAuxiliary = 1 << 8,
    NSWindowCollectionBehaviorFullScreenNone = 1 << 9,
    NSWindowCollectionBehaviorFullScreenAllowsTiling = 1 << 11,
    NSWindowCollectionBehaviorFullScreenDisallowsTiling = 1 << 12,
    NSWindowCollectionBehaviorPrimary = 1 << 16,
    NSWindowCollectionBehaviorAuxiliary = 1 << 17,
    NSWindowCollectionBehaviorCanJoinAllApplications = 1 << 18,
};
typedef NSUInteger NSWindowCollectionBehavior;

enum {
    NSWindowSharingNone = 0x00,
    NSWindowSharingReadOnly = 0x01,
    NSWindowSharingReadWrite = 0x02
};
typedef NSUInteger NSWindowSharingType;

typedef NSUInteger NSSelectionDirection;
enum {
    NSDirectSelection = 0,
    NSSelectingNext = 1,
    NSSelectingPrevious = 2
};

APPKIT_EXPORT NSString *const NSWindowDidBecomeKeyNotification;
APPKIT_EXPORT NSString *const NSWindowDidChangeBackingPropertiesNotification;
APPKIT_EXPORT NSString *const NSWindowDidChangeScreenNotification;
APPKIT_EXPORT NSString *const NSWindowDidEnterFullScreenNotification;
APPKIT_EXPORT NSString *const NSWindowDidExitFullScreenNotification;
APPKIT_EXPORT NSString *const NSWindowDidChangeOcclusionStateNotification;
APPKIT_EXPORT NSString *const NSWindowDidResignKeyNotification;
APPKIT_EXPORT NSString *const NSWindowDidBecomeMainNotification;
APPKIT_EXPORT NSString *const NSWindowDidResignMainNotification;
APPKIT_EXPORT NSString *const NSWindowWillMiniaturizeNotification;
APPKIT_EXPORT NSString *const NSWindowDidMiniaturizeNotification;
APPKIT_EXPORT NSString *const NSWindowDidDeminiaturizeNotification;
APPKIT_EXPORT NSString *const NSWindowWillMoveNotification;
APPKIT_EXPORT NSString *const NSWindowDidMoveNotification;
APPKIT_EXPORT NSString *const NSWindowDidResizeNotification;
APPKIT_EXPORT NSString *const NSWindowDidUpdateNotification;
APPKIT_EXPORT NSString *const NSWindowWillCloseNotification;
APPKIT_EXPORT NSString *const NSWindowWillStartLiveResizeNotification;
APPKIT_EXPORT NSString *const NSWindowDidEndLiveResizeNotification;

@protocol NSWindowDelegate <NSObject>
@optional
- (BOOL)windowShouldClose:(id)sender;
- (void)windowWillClose:(NSNotification *)notification;
- (void)windowDidBecomeKey:(NSNotification *)notification;
- (void)windowDidResignKey:(NSNotification *)notification;
- (void)windowDidBecomeMain:(NSNotification *)notification;
- (void)windowDidResignMain:(NSNotification *)notification;
- (void)windowDidResize:(NSNotification *)notification;
- (void)windowDidMove:(NSNotification *)notification;
- (void)windowDidMiniaturize:(NSNotification *)notification;
- (void)windowDidDeminiaturize:(NSNotification *)notification;
- (NSSize)windowWillResize:(NSWindow *)sender toSize:(NSSize)frameSize;
@end

@interface NSWindow : NSResponder {
    NSInteger _number;
    //CGLContextObj _cglContext;
    //CAWindowOpenGLContext *_caContext;
    NSDisplay *_display;
    O2Context *_context;

    NSMutableDictionary *_deviceDictionary;
    BOOL _isZoomed;
    BOOL _isMiniaturized;
    NSUInteger _miniaturizeCount;

    NSString *shmPath;
    NSString *bundleID;
    void *buffer;
    int bufsize;

    NSRect _frame;
    NSUInteger _styleMask;
    NSBackingStoreType _backingType;
    NSInteger _level;

    NSSize _minSize;
    NSSize _maxSize;
    NSSize _contentMinSize;
    NSSize _contentMaxSize;

    NSWindow *_parentWindow;
    NSMutableArray *_childWindows;

    NSString *_representedFilename;
    NSString *_title;
    NSString *_miniwindowTitle;
    NSDockTile *_dockTile;
    NSImage *_miniwindowImage;

    NSThemeFrame *_backgroundView;
    NSMenu *_menu;
    NSWindowCollectionBehavior _collectionBehavior;
    NSView *_menuView;
    NSView *_contentView;
    NSColor *_backgroundColor;

    id _delegate;
    NSResponder *_firstResponder;

    NSTextView *_sharedFieldEditor;
    NSTextView *_currentFieldEditor;
    NSArray *_draggedTypes;

    NSMutableArray *_trackingAreas;

    NSSheetContext *_sheetContext;

    NSSize _resizeInfo;

    NSInteger _cursorRectsDisabled;
    NSInteger _flushDisabled;

    BOOL _isOpaque;
    BOOL _isVisible;
    BOOL _lastOcclusionVisible;
    BOOL _isDocumentEdited;
    BOOL _makeSureIsOnAScreen;

    BOOL _acceptsMouseMovedEvents;
    BOOL _excludedFromWindowsMenu;
    BOOL _isDeferred;
    BOOL _dynamicDepthLimit;
    BOOL _canStoreColor;
    BOOL _isOneShot;
    BOOL _useOptimizedDrawing;
    BOOL _releaseWhenClosed;
    BOOL _hidesOnDeactivate;
    BOOL _hiddenForDeactivate;
    BOOL _isActive;
    BOOL _viewsNeedDisplay;
    BOOL _flushNeeded;
    BOOL _isFlushWindowDisabled;
    BOOL _isAutodisplay;
    BOOL _canHide;
    BOOL _displaysWhenScreenProfileChanges;

    CGFloat _alphaValue;
    BOOL _hasShadow;
    BOOL _showsResizeIndicator;
    BOOL _showsToolbarButton;
    BOOL _ignoresMouseEvents;
    BOOL _isMovableByWindowBackground;
    BOOL _isMovable;
    BOOL _allowsConcurrentViewDrawing;
    BOOL _preventsApplicationTerminationWhenModal;
    BOOL _canBecomeVisibleWithoutLogin;
    BOOL _autorecalculatesContentBorderThickness[4];
    CGFloat _contentBorderThickness[4];
    NSWindowDepth _depthLimit;
    NSWindowSharingType _sharingType;
    NSURL *_representedURL;
    NSColorSpace *_colorSpace;
    BOOL _titlebarAppearsTransparent;
    NSWindowTitleVisibility _titleVisibility;
    NSWindowToolbarStyle _toolbarStyle;
    BOOL _allowsToolTipsWhenApplicationIsInactive;
    BOOL _defaultButtonCellKeyEquivalentDisabled;
    BOOL _autorecalculatesKeyViewLoop;
    BOOL _hasBeenOnScreen;

    BOOL _isInLiveResize;
    BOOL _preservesContentDuringLiveResize;
    NSSize _resizeIncrements;
    NSSize _contentResizeIncrements;

    NSString *_autosaveFrameName;
    BOOL _frameWasSaved;

    NSMutableDictionary *_threadToContext;

    NSUndoManager *_undoManager;
    NSView *_initialFirstResponder;
    NSButtonCell *_defaultButtonCell;

    NSWindowController *_windowController;
    NSMutableArray *_drawers;
    NSToolbar *_toolbar;
    NSWindowAnimationContext *_animationContext;

    NSRect _savedFrame;
    NSPoint _mouseDownLocationInWindow;

    NSScreen *_preferredScreen;

    // what changed since the last flush, in window coordinates, sent with kWSWindowFlush
    NSRect _damage;
    BOOL _damageFull;
}

+ (NSWindowDepth)defaultDepthLimit;
@property(class) BOOL allowsAutomaticWindowTabbing;

+ (NSRect)frameRectForContentRect:(NSRect)contentRect styleMask:(NSWindowStyleMask)styleMask;
+ (NSRect)contentRectForFrameRect:(NSRect)frameRect styleMask:(NSWindowStyleMask)styleMask;
+ (CGFloat)minFrameWidthWithTitle:(NSString *)title styleMask:(NSWindowStyleMask)styleMask;
+ (NSInteger)windowNumberAtPoint:(NSPoint)point belowWindowWithWindowNumber:(NSInteger)window;
+ (NSArray *)windowNumbersWithOptions:(NSWindowNumberListOptions)options;
+ (void)removeFrameUsingName:(NSString *)name;

+ (NSButton *)standardWindowButton:(NSWindowButton)button forStyleMask:(NSWindowStyleMask)styleMask;
+ (void)menuChanged:(NSMenu *)menu;

- (instancetype)initWithContentRect:(NSRect)contentRect styleMask:(NSWindowStyleMask)styleMask backing:(NSBackingStoreType)backing defer:(BOOL)defer NS_DESIGNATED_INITIALIZER;
- (instancetype)initWithContentRect:(NSRect)contentRect styleMask:(NSWindowStyleMask)styleMask backing:(NSBackingStoreType)backing defer:(BOOL)defer screen:(nullable NSScreen *)screen NS_DESIGNATED_INITIALIZER;
- (NSWindow *)initWithWindowRef:(void *)carbonRef;

- (NSGraphicsContext *)graphicsContext;
- (NSDictionary *)deviceDescription;
- (void *)windowRef;
- (BOOL)allowsConcurrentViewDrawing;
- (void)setAllowsConcurrentViewDrawing:(BOOL)allows;

- (nullable NSView *)contentView;
- (nullable id)delegate;

- (NSString *)title;
- (NSString *)representedFilename;
- (nullable NSURL *)representedURL;

- (NSWindowLevel)level;
- (NSRect)frame;
- (NSWindowStyleMask)styleMask;
- (NSBackingStoreType)backingType;
- (NSWindowBackingLocation)preferredBackingLocation;
- (void)setPreferredBackingLocation:(NSWindowBackingLocation)location;
- (NSWindowBackingLocation)backingLocation;

- (NSSize)minSize;
- (NSSize)maxSize;
- (NSSize)contentMinSize;
- (NSSize)contentMaxSize;

- (BOOL)isOneShot;
- (BOOL)isOpaque;
- (BOOL)hasDynamicDepthLimit;
- (BOOL)isReleasedWhenClosed;
- (BOOL)preventsApplicationTerminationWhenModal;
- (void)setPreventsApplicationTerminationWhenModal:(BOOL)prevents;
- (BOOL)hidesOnDeactivate;
- (BOOL)worksWhenModal;
- (BOOL)isSheet;
- (BOOL)acceptsMouseMovedEvents;
- (BOOL)isExcludedFromWindowsMenu;
- (BOOL)isAutodisplay;
- (BOOL)isFlushWindowDisabled;
- (NSString *)frameAutosaveName;
- (BOOL)hasShadow;
- (BOOL)ignoresMouseEvents;
- (NSSize)aspectRatio;
- (NSSize)contentAspectRatio;
- (BOOL)autorecalculatesKeyViewLoop;
- (BOOL)canHide;
- (BOOL)canStoreColor;
- (BOOL)showsResizeIndicator;
- (BOOL)showsToolbarButton;
- (BOOL)displaysWhenScreenProfileChanges;
- (BOOL)isMovableByWindowBackground;
- (NSWindowTitleVisibility)titleVisibility;
- (BOOL)titlebarAppearsTransparent;
- (NSWindowToolbarStyle)toolbarStyle;
- (BOOL)allowsToolTipsWhenApplicationIsInactive;

- (BOOL)autorecalculatesContentBorderThicknessForEdge:(NSRectEdge)edge;
- (CGFloat)contentBorderThicknessForEdge:(NSRectEdge)edge;

- (nullable NSImage *)miniwindowImage;
- (NSString *)miniwindowTitle;
- (NSDockTile *)dockTile;
- (NSColor *)backgroundColor;
- (CGFloat)alphaValue;
- (NSWindowDepth)depthLimit;
- (NSSize)resizeIncrements;
- (NSSize)contentResizeIncrements;
- (BOOL)preservesContentDuringLiveResize;
- (nullable NSToolbar *)toolbar;
- (nullable NSView *)initialFirstResponder;

- (void)setDelegate:(id)delegate;
- (void)setFrame:(NSRect)frame display:(BOOL)display;
- (void)setFrame:(NSRect)frame display:(BOOL)display animate:(BOOL)flag;
- (void)setContentSize:(NSSize)contentSize;
- (void)setFrameOrigin:(NSPoint)point;
- (void)setFrameTopLeftPoint:(NSPoint)point;
- (void)setStyleMask:(NSWindowStyleMask)styleMask;
- (void)setMinSize:(NSSize)size;
- (void)setMaxSize:(NSSize)size;
- (void)setContentMinSize:(NSSize)value;
- (void)setContentMaxSize:(NSSize)value;
- (void)setContentBorderThickness:(CGFloat)thickness forEdge:(NSRectEdge)edge;
- (void)setMovable:(BOOL)movable;

- (void)setBackingType:(NSBackingStoreType)value;
- (void)setDynamicDepthLimit:(BOOL)value;
- (void)setOneShot:(BOOL)flag;
- (void)setReleasedWhenClosed:(BOOL)flag;
- (void)setHidesOnDeactivate:(BOOL)flag;
- (void)setAcceptsMouseMovedEvents:(BOOL)flag;
- (void)setExcludedFromWindowsMenu:(BOOL)value;
- (void)setAutodisplay:(BOOL)value;
- (void)setAutorecalculatesContentBorderThickness:(BOOL)automatic forEdge:(NSRectEdge)edge;
- (void)setTitle:(NSString *)title;
- (void)setTitleWithRepresentedFilename:(NSString *)filename;
- (void)setContentView:(NSView *)view;

- (void)setInitialFirstResponder:(NSView *)view;
- (void)setMiniwindowImage:(NSImage *)image;
- (void)setMiniwindowTitle:(NSString *)title;
- (void)setBackgroundColor:(NSColor *)color;
- (void)setAlphaValue:(CGFloat)value;
- (void)setToolbar:(NSToolbar *)toolbar;
- (void)setDefaultButtonCell:(NSButtonCell *)cell;
- (void)setWindowController:(NSWindowController *)value;
- (void)setDocumentEdited:(BOOL)flag;
- (void)setContentAspectRatio:(NSSize)value;
- (void)setHasShadow:(BOOL)value;
- (void)setIgnoresMouseEvents:(BOOL)value;
// keeps the pointer inside a rect in window coordinates while the window is key, NSZeroRect for none
- (NSRect)mouseConfinementRect;
- (void)setMouseConfinementRect:(NSRect)rect;
- (void)setAspectRatio:(NSSize)value;
- (void)setAutorecalculatesKeyViewLoop:(BOOL)value;
- (void)setCanHide:(BOOL)value;
- (void)setCanBecomeVisibleWithoutLogin:(BOOL)flag;
- (void)setCollectionBehavior:(NSWindowCollectionBehavior)behavior;
- (void)setLevel:(NSWindowLevel)value;
- (void)setOpaque:(BOOL)value;
- (void)setParentWindow:(NSWindow *)value;
- (void)setPreservesContentDuringLiveResize:(BOOL)value;
- (void)setRepresentedFilename:(NSString *)value;
- (void)setRepresentedURL:(NSURL *)newURL;
- (void)setResizeIncrements:(NSSize)value;
- (void)setShowsResizeIndicator:(BOOL)value;
- (void)setShowsToolbarButton:(BOOL)value;
- (void)setContentResizeIncrements:(NSSize)value;
- (void)setDepthLimit:(NSWindowDepth)value;
- (void)setDisplaysWhenScreenProfileChanges:(BOOL)value;
- (void)setMovableByWindowBackground:(BOOL)value;
- (void)setTitleVisibility:(NSWindowTitleVisibility)value;
- (void)setTitlebarAppearsTransparent:(BOOL)value;
- (void)setToolbarStyle:(NSWindowToolbarStyle)value;
- (void)performWindowDragWithEvent:(NSEvent *)event;
- (void)setAllowsToolTipsWhenApplicationIsInactive:(BOOL)value;

- (BOOL)setFrameUsingName:(NSString *)name;
- (BOOL)setFrameUsingName:(NSString *)name force:(BOOL)force;
- (BOOL)setFrameAutosaveName:(NSString *)name;
- (void)saveFrameUsingName:(NSString *)name;
- (void)setFrameFromString:(NSString *)value;
- (NSString *)stringWithSavedFrame;

- (NSEventModifierFlags)resizeFlags;
- (CGFloat)userSpaceScaleFactor;
- (CGFloat)backingScaleFactor;
- (nullable NSResponder *)firstResponder;

- (nullable NSButton *)standardWindowButton:(NSWindowButton)value;
- (nullable NSButtonCell *)defaultButtonCell;
- (nullable NSWindow *)attachedSheet;

- (nullable id)windowController;
- (NSArray *)drawers;

- (NSInteger)windowNumber;
- (NSInteger)gState;
- (nullable NSScreen *)screen;
- (nullable NSScreen *)deepestScreen;
- (NSColorSpace *)colorSpace;
- (void)setColorSpace:(NSColorSpace *)newColorSpace;
- (BOOL)isOnActiveSpace;
- (NSWindowSharingType)sharingType;
- (void)setSharingType:(NSWindowSharingType)type;

- (BOOL)isDocumentEdited;
- (BOOL)isZoomed;
- (BOOL)isVisible;
- (NSWindowOcclusionState)occlusionState;
- (BOOL)isKeyWindow;
- (BOOL)isMainWindow;
- (BOOL)isMiniaturized;
- (BOOL)isMovable;
- (BOOL)inLiveResize;
- (BOOL)canBecomeKeyWindow;
- (BOOL)canBecomeMainWindow;
- (BOOL)canBecomeVisibleWithoutLogin;
- (NSWindowCollectionBehavior)collectionBehavior;

- (NSPoint)convertBaseToScreen:(NSPoint)point;
- (NSPoint)convertScreenToBase:(NSPoint)point;
- (NSRect)convertRectToScreen:(NSRect)rect;
- (NSRect)convertRectFromScreen:(NSRect)rect;
- (NSPoint)convertPointToScreen:(NSPoint)point;
- (NSPoint)convertPointFromScreen:(NSPoint)point;
- (NSRect)convertRectToBacking:(NSRect)rect;
- (NSRect)convertRectFromBacking:(NSRect)rect;
- (NSPoint)convertPointToBacking:(NSPoint)point;
- (NSPoint)convertPointFromBacking:(NSPoint)point;

- (NSRect)frameRectForContentRect:(NSRect)rect;
- (NSRect)contentRectForFrameRect:(NSRect)rect;
- (NSRect)constrainFrameRect:(NSRect)rect toScreen:(NSScreen *)screen;

- (nullable NSWindow *)parentWindow;
- (nullable NSArray *)childWindows;
- (void)addChildWindow:(NSWindow *)child ordered:(NSWindowOrderingMode)ordered;
- (void)removeChildWindow:(NSWindow *)child;

- (BOOL)makeFirstResponder:(nullable NSResponder *)responder;

- (void)makeKeyWindow NS_SWIFT_NAME(makeKey());
- (void)makeMainWindow;

- (void)becomeKeyWindow NS_SWIFT_NAME(becomeKey());
- (void)resignKeyWindow;
- (void)becomeMainWindow;
- (void)resignMainWindow;

- (NSTimeInterval)animationResizeTime:(NSRect)frame;

- (void)selectNextKeyView:(id)sender;
- (void)selectPreviousKeyView:(id)sender;
- (void)selectKeyViewFollowingView:(NSView *)view;
- (void)selectKeyViewPrecedingView:(NSView *)view;
- (void)recalculateKeyViewLoop;
- (NSSelectionDirection)keyViewSelectionDirection;

- (void)disableKeyEquivalentForDefaultButtonCell;
- (void)enableKeyEquivalentForDefaultButtonCell;

- (nullable NSText *)fieldEditor:(BOOL)create forObject:(id)object;
- (void)endEditingFor:(id)object;

- (void)disableScreenUpdatesUntilFlush;
- (void)useOptimizedDrawing:(BOOL)flag;
- (BOOL)viewsNeedDisplay;
- (void)setViewsNeedDisplay:(BOOL)flag;
- (void)disableFlushWindow;
- (void)enableFlushWindow;
- (void)flushWindow;
- (void)flushWindowIfNeeded;
- (void)displayIfNeeded;
- (void)display;

- (void)invalidateShadow;

- (void)cacheImageInRect:(NSRect)rect;
- (void)restoreCachedImage;
- (void)discardCachedImage;

- (BOOL)areCursorRectsEnabled;
- (void)disableCursorRects;
- (void)enableCursorRects;
- (void)discardCursorRects;
- (void)resetCursorRects;
- (void)invalidateCursorRectsForView:(NSView *)view;

- (void)close;
- (void)center;
- (void)orderWindow:(NSWindowOrderingMode)place relativeTo:(NSInteger)relativeTo;
- (void)orderFrontRegardless;
- (NSInteger)orderedIndex;
- (void)setOrderedIndex:(NSInteger)index;

- (NSPoint)mouseLocationOutsideOfEventStream;

- (nullable NSEvent *)currentEvent;
- (nullable NSEvent *)nextEventMatchingMask:(NSEventMask)mask;
- (nullable NSEvent *)nextEventMatchingMask:(NSEventMask)mask untilDate:(NSDate *)untilDate inMode:(NSString *)mode dequeue:(BOOL)dequeue;
- (void)discardEventsMatchingMask:(NSEventMask)mask beforeEvent:(NSEvent *)event;

- (void)sendEvent:(NSEvent *)event;
- (void)postEvent:(NSEvent *)event atStart:(BOOL)atStart;

- (BOOL)tryToPerform:(SEL)selector with:(id)object;
- (void)keyDown:(NSEvent *)event;

- (NSPoint)cascadeTopLeftFromPoint:(NSPoint)topLeftPoint;

- (NSData *)dataWithEPSInsideRect:(NSRect)rect;
- (NSData *)dataWithPDFInsideRect:(NSRect)rect;

- (void)registerForDraggedTypes:(NSArray *)types;
- (void)unregisterDraggedTypes;

- (void)dragImage:(NSImage *)image at:(NSPoint)location offset:(NSSize)offset event:(NSEvent *)event pasteboard:(NSPasteboard *)pasteboard source:(id)source slideBack:(BOOL)slideBack;

- validRequestorForSendType:(NSString *)sendType returnType:(NSString *)returnType;

- (void)update;

- (void)makeKeyAndOrderFront:(nullable id)sender;
- (void)orderFront:(nullable id)sender;
- (void)orderBack:(id)sender;
- (void)orderOut:(id)sender;

- (void)performClose:(id)sender;
- (void)performMiniaturize:(id)sender;
- (void)performZoom:(id)sender;

- (void)zoom:(id)sender;
- (void)toggleFullScreen:(id)sender;
- (void)miniaturize:(id)sender;
- (void)deminiaturize:(id)sender;
- (void)print:(id)sender;

- (void)toggleToolbarShown:(id)sender;
- (void)runToolbarCustomizationPalette:(id)sender;


/* PureDarwin: the window server's view of a window; windowNumber 0 asks for
 * the active application window. Returns nil when there is none. */
+(NSDictionary *)_windowServerInfoForWindowNumber:(NSInteger)windowNumber;

@end

@interface NSObject (NSWindow_delegate)

- (void)windowWillBeginSheet:(NSNotification *)note;
- (void)windowDidEndSheet:(NSNotification *)note;
- (NSRect)window:(NSWindow *)window willPositionSheet:(NSWindow *)sheet usingRect:(NSRect)rect;

- (void)windowDidChangeScreen:(NSNotification *)note;
- (void)windowDidChangeScreenProfile:(NSNotification *)note;
- (void)windowDidExpose:(NSNotification *)note;
- (BOOL)windowShouldZoom:(NSWindow *)sender toFrame:(NSRect)frame;

- windowWillReturnFieldEditor:(NSWindow *)sender toObject:(id)object;

- (NSRect)windowWillUseStandardFrame:(NSWindow *)sender defaultFrame:(NSRect)frame;

- (NSUndoManager *)windowWillReturnUndoManager:(NSWindow *)window;
- (void)windowDidBecomeKey:(NSNotification *)note;
- (void)windowDidResignKey:(NSNotification *)note;
- (void)windowDidBecomeMain:(NSNotification *)note;
- (void)windowDidResignMain:(NSNotification *)note;
- (void)windowWillMiniaturize:(NSNotification *)note;
- (void)windowDidMiniaturize:(NSNotification *)note;
- (void)windowDidDeminiaturize:(NSNotification *)note;
- (void)windowWillMove:(NSNotification *)note;
- (void)windowDidMove:(NSNotification *)note;
- (NSSize)windowWillResize:(NSWindow *)sender toSize:(NSSize)size;
- (void)windowDidResize:(NSNotification *)note;
- (void)windowDidUpdate:(NSNotification *)note;
- (BOOL)windowShouldClose:(id)sender;
- (void)windowWillClose:(NSNotification *)note;

#ifdef APPKIT_INSIDE_BUILD
- (id)platformWindow;
#endif
- (void)addEntriesToDeviceDictionary:(NSDictionary *)entries;
@end

// the look this window and what it contains draw with, inherited when unset
@interface NSWindow (NSAppearance) <NSAppearanceCustomization>
@property(strong, nullable) NSAppearance *appearance;
@property(readonly, strong) NSAppearance *effectiveAppearance;
@end


//private
APPKIT_EXPORT NSString *const NSWindowWillAnimateNotification;
APPKIT_EXPORT NSString *const NSWindowAnimatingNotification;
APPKIT_EXPORT NSString *const NSWindowDidAnimateNotification;


NS_ASSUME_NONNULL_END
