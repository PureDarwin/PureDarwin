/*
 * Copyright (c) 2006-2007 Christopher J. W. Lloyd
 * Copyright (C) 2021-2024 Zoe Knox <zoe@ravynsoft.com>
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to
 * deal in the Software without restriction, including without limitation the
 * rights to use, copy, modify, merge, publish, distribute, sublicense, and/or
 * sell copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
 * FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS
 * IN THE SOFTWARE.
 */

#import <AppKit/NSAppearance.h>
#import <AppKit/NSModalResponse.h>
#import <AppKit/NSResponder.h>
#import <AppKit/AppKitExport.h>
#import <AppKit/NSGraphics.h>

@class NSRunningApplication, NSWindow, NSImage, NSMenu, NSPasteboard, NSDisplay, NSDockTile, DKConnection, DKMenu;

NS_ASSUME_NONNULL_BEGIN


APPKIT_EXPORT NSString *const NSModalPanelRunLoopMode;

// the AppKit release apps compare against to pick code paths, PD's AppKit follows the macOS 26 API
typedef double NSAppKitVersion;
APPKIT_EXPORT const NSAppKitVersion NSAppKitVersionNumber;
static const NSAppKitVersion NSAppKitVersionNumber10_9 = 1265;
static const NSAppKitVersion NSAppKitVersionNumber10_10 = 1343;
static const NSAppKitVersion NSAppKitVersionNumber10_11 = 1404;
static const NSAppKitVersion NSAppKitVersionNumber10_12 = 1504;
static const NSAppKitVersion NSAppKitVersionNumber10_13 = 1561;
static const NSAppKitVersion NSAppKitVersionNumber10_14 = 1671;
static const NSAppKitVersion NSAppKitVersionNumber10_15 = 1894;
static const NSAppKitVersion NSAppKitVersionNumber11_0 = 2022;
static const NSAppKitVersion NSAppKitVersionNumber12_0 = 2113;
static const NSAppKitVersion NSAppKitVersionNumber13_0 = 2299;
static const NSAppKitVersion NSAppKitVersionNumber14_0 = 2487;
APPKIT_EXPORT NSString *const NSEventTrackingRunLoopMode;

APPKIT_EXPORT NSString *const NSApplicationWillFinishLaunchingNotification;
APPKIT_EXPORT NSString *const NSApplicationDidFinishLaunchingNotification;

APPKIT_EXPORT NSString *const NSApplicationWillBecomeActiveNotification;
APPKIT_EXPORT NSString *const NSApplicationDidBecomeActiveNotification;
APPKIT_EXPORT NSString *const NSApplicationWillResignActiveNotification;
APPKIT_EXPORT NSString *const NSApplicationDidResignActiveNotification;

APPKIT_EXPORT NSString *const NSApplicationWillUpdateNotification;
APPKIT_EXPORT NSString *const NSApplicationDidUpdateNotification;

APPKIT_EXPORT NSString *const NSApplicationWillHideNotification;
APPKIT_EXPORT NSString *const NSApplicationDidHideNotification;
APPKIT_EXPORT NSString *const NSApplicationWillUnhideNotification;
APPKIT_EXPORT NSString *const NSApplicationDidUnhideNotification;

APPKIT_EXPORT NSString *const NSApplicationWillTerminateNotification;

APPKIT_EXPORT NSString *const NSApplicationDidChangeScreenParametersNotification;

@class NSApplication;
APPKIT_EXPORT NSApplication *NSApp;

#ifdef APPKIT_INSIDE_BUILD
typedef id NSModalSession;
#else
typedef struct _NSModalSession *NSModalSession;
#endif

enum {
    NSRunStoppedResponse = -1000,
    NSRunAbortedResponse = -1001,
    NSRunContinuesResponse = -1002
};


typedef enum : NSUInteger {
    NSTerminateCancel,
    NSTerminateNow,
    NSTerminateLater,
} NSApplicationTerminateReply;

typedef enum : NSUInteger {
    NSCriticalRequest,
    NSInformationalRequest,
} NSRequestUserAttentionType;

typedef enum : NSUInteger {
    NSApplicationDelegateReplySuccess,
    NSApplicationDelegateReplyCancel,
    NSApplicationDelegateReplyFailure,
} NSApplicationDelegateReply;

typedef enum : NSUInteger {
    NSPrintingCancelled,
    NSPrintingSuccess,
    NSPrintingReplyLater,
    NSPrintingFailure,
} NSApplicationPrintReply;

typedef NS_ENUM(NSInteger, NSApplicationActivationPolicy) {
    NSApplicationActivationPolicyRegular = 0,
    NSApplicationActivationPolicyAccessory = 1,
    NSApplicationActivationPolicyProhibited = 2,
};

@class NSMenuItem;

@class NSUserActivity;
@protocol NSUserActivityRestoring <NSObject>
- (void)restoreUserActivityState:(NSUserActivity *)userActivity;
@property (readonly, getter=isActive) BOOL active;
@end

@interface NSApplication : NSResponder {
    NSString *bundleID;
    NSDisplay *_display;
    id _delegate;
    NSMutableArray *_windows;
    NSWindow *_keyWindow;
    NSWindow *_mainWindow;
    NSMenu *_mainMenu;
    NSMenu *_windowsMenu;
    NSMenu *_servicesMenu;
    mach_port_t _wsReplyPort;
    mach_port_t _wsSvcPort;

    NSImage *_applicationIconImage;

    BOOL _isRunning;
    BOOL _isActive;
    BOOL _isHidden;
    BOOL _windowsNeedUpdate;
    NSEvent *_currentEvent;
    NSDockTile *_dockTile;

    NSMutableArray *_modalStack;
    void *_lock;
    NSMutableArray *_orderedWindows; // Window numbers, front to back.
    NSTimer *_attentionTimer;

    int _machEventPipe[2];
    NSSelectInputSource *_inputSource;
}

@property(strong, nullable) NSMenu *helpMenu;

+ (NSApplication *)sharedApplication;

+ (void)detachDrawingThread:(SEL)selector toTarget:(id)target withObject:(id)object;

- (instancetype)init;

- (NSGraphicsContext *)context;

- delegate;
- (NSArray<NSWindow *> *)windows;
- (nullable NSWindow *)windowWithWindowNumber:(NSInteger)number;

- (nullable NSMenu *)mainMenu;
- (nullable NSMenu *)windowsMenu;
- (nullable NSWindow *)mainWindow;
- (nullable NSWindow *)keyWindow;
- (NSImage *)applicationIconImage;
- (BOOL)isActive;
- (BOOL)isHidden;
- (BOOL)isRunning;

- (NSWindow *)makeWindowsPerform:(SEL)selector inOrder:(BOOL)inOrder;
- (void)miniaturizeAll:(id)sender;

- (NSArray *)orderedDocuments;
- (NSArray<NSWindow *> *)orderedWindows;
- (void)preventWindowOrdering;

- (void)setDelegate:(id)delegate;
- (void)setMainMenu:(NSMenu *)menu;
- (void)setApplicationIconImage:(NSImage *)image;

- (void)setWindowsMenu:(NSMenu *)menu;
- (void)addWindowsItem:(NSWindow *)window title:(NSString *)title filename:(BOOL)filename;
- (void)changeWindowsItem:(NSWindow *)window title:(NSString *)title filename:(BOOL)filename;
- (void)removeWindowsItem:(NSWindow *)window;
- (void)updateWindowsItem:(NSWindow *)window;

- (void)finishLaunching;
- (void)run;

- (void)sendEvent:(NSEvent *)event;

- (nullable NSEvent *)nextEventMatchingMask:(NSEventMask)mask untilDate:(NSDate *)untilDate inMode:(NSString *)mode dequeue:(BOOL)dequeue;
- (nullable NSEvent *)currentEvent;
- (void)discardEventsMatchingMask:(NSEventMask)mask beforeEvent:(NSEvent *)event;
- (void)postEvent:(NSEvent *)event atStart:(BOOL)atStart;

- targetForAction:(SEL)action;
- targetForAction:(SEL)action to:(id)target from:(id)sender;
- (BOOL)sendAction:(SEL)action to:(nullable id)target from:(nullable id)sender;
- (BOOL)tryToPerform:(SEL)selector with:(id)object;

- (void)setWindowsNeedUpdate:(BOOL)value;
- (void)updateWindows;

- (void)activateIgnoringOtherApps:(BOOL)flag NS_SWIFT_NAME(activate(ignoringOtherApps:));
- (void)activate;
- (void)yieldActivationToApplication:(NSRunningApplication *)application NS_SWIFT_NAME(yieldActivation(to:));
- (void)yieldActivationToApplicationWithBundleIdentifier:(NSString *)bundleIdentifier NS_SWIFT_NAME(yieldActivation(toApplicationWithBundleIdentifier:));
// recorded only: the compositor decides what a Dock or menu bar shows.
- (BOOL)setActivationPolicy:(NSApplicationActivationPolicy)policy;
- (NSApplicationActivationPolicy)activationPolicy;
- (void)deactivate;

- (nullable NSWindow *)modalWindow;
- (NSModalSession)beginModalSessionForWindow:(NSWindow *)window;
- (NSModalResponse)runModalSession:(NSModalSession)session;
- (void)endModalSession:(NSModalSession)session;
- (void)stopModalWithCode:(NSModalResponse)code;

- (NSModalResponse)runModalForWindow:(NSWindow *)window;
- (void)stopModal;
- (void)abortModal;

- (void)beginSheet:(NSWindow *)sheet modalForWindow:(NSWindow *)window modalDelegate:(id)modalDelegate didEndSelector:(SEL)didEndSelector contextInfo:(void *)contextInfo;
- (void)endSheet:(NSWindow *)sheet returnCode:(NSModalResponse)returnCode;
- (void)endSheet:(NSWindow *)sheet;

- (void)reportException:(NSException *)exception;

- (NSInteger)requestUserAttention:(NSRequestUserAttentionType)attentionType;
- (void)cancelUserAttentionRequest:(NSInteger)requestNumber;

- (void)runPageLayout:(id)sender;
- (void)orderFrontColorPanel:(id)sender;
- (void)orderFrontCharacterPalette:(id)sender;

- (void)hide:(id)sender;
- (void)hideOtherApplications:(id)sender;
- (void)unhide:(id)sender;
- (void)unhideAllApplications:(id)sender;
- (void)unhideWithoutActivation;
- (void)stop:(nullable id)sender;
- (void)terminate:(nullable id)sender;

- (void)replyToApplicationShouldTerminate:(BOOL)terminate;
- (void)replyToOpenOrPrint:(NSApplicationDelegateReply)reply;

- (void)arrangeInFront:(id)sender;

- (nullable NSMenu *)servicesMenu;
- (void)setServicesMenu:(NSMenu *)menu;
- servicesProvider;
- (void)setServicesProvider:(id)provider;
- (void)registerServicesMenuSendTypes:(NSArray *)sendTypes returnTypes:(NSArray *)returnTypes;
- validRequestorForSendType:(NSString *)sendType returnType:(NSString *)returnType;

- (void)orderFrontStandardAboutPanel:(id)sender;
- (void)orderFrontStandardAboutPanelWithOptions:(NSDictionary *)options;
- (void)activateContextHelpMode:(id)sender;
- (void)showHelp:(id)sender;

- (NSDockTile *)dockTile;

- (void)addRecentItem:(NSURL *)url;

// private
- (void)_addWindow:(NSWindow *)window;
- (NSMutableArray *)_orderedWindowNumbers;

- (void)_windowWillBecomeActive:(NSWindow *)window;
- (void)_windowDidBecomeActive:(NSWindow *)window;
- (void)_windowWillBecomeDeactive:(NSWindow *)window;
- (void)_windowDidBecomeDeactive:(NSWindow *)window;

- (mach_port_t)_wsServicePort;

- (BOOL)validateMenuItem:(NSMenuItem *)item;

@end

@interface NSObject (NSApplication_serviceRequest)
- (BOOL)writeSelectionToPasteboard:(NSPasteboard *)pasteboard types:(NSArray *)types;
@end

@protocol NSApplicationDelegate

@optional

- (BOOL)application:(NSApplication *)theApplication openFile:(NSString *)filename;
- (void)application:(NSApplication *)sender openFiles:(NSArray *)filenames;
- (BOOL)application:(id)sender openFileWithoutUI:(NSString *)filename;
- (BOOL)application:(NSApplication *)theApplication openTempFile:(NSString *)filename;
- (BOOL)application:(NSApplication *)theApplication printFile:(NSString *)filename;
- (NSApplicationPrintReply)application:(NSApplication *)application printFiles:(NSArray *)fileNames withSettings:(NSDictionary *)printSettings showPrintPanels:(BOOL)showPrintPanels;
- (NSError *)application:(NSApplication *)application willPresentError:(NSError *)error;
- (void)applicationDidBecomeActive:(NSNotification *)aNotification;
- (void)applicationDidChangeScreenParameters:(NSNotification *)aNotification;
- (void)applicationDidFinishLaunching:(NSNotification *)aNotification;
- (void)applicationDidHide:(NSNotification *)aNotification;
- (void)applicationDidResignActive:(NSNotification *)aNotification;
- (void)applicationDidUnhide:(NSNotification *)aNotification;
- (void)applicationDidUpdate:(NSNotification *)aNotification;
- (NSMenu *)applicationDockMenu:(NSApplication *)sender;
- (BOOL)applicationOpenUntitledFile:(NSApplication *)theApplication;
- (void)application:(NSApplication *)application openURLs:(NSArray *)urls;
- (BOOL)applicationShouldHandleReopen:(NSApplication *)theApplication hasVisibleWindows:(BOOL)flag;
- (BOOL)applicationShouldOpenUntitledFile:(NSApplication *)sender;
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication *)sender;
- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)theApplication NS_SWIFT_NAME(applicationShouldTerminateAfterLastWindowClosed(_:));
- (void)applicationWillBecomeActive:(NSNotification *)aNotification;
- (void)applicationWillFinishLaunching:(NSNotification *)aNotification;
- (void)applicationWillHide:(NSNotification *)aNotification;
- (void)applicationWillResignActive:(NSNotification *)aNotification;
- (void)applicationWillTerminate:(NSNotification *)aNotification;
- (void)applicationWillUnhide:(NSNotification *)aNotification;
- (void)applicationWillUpdate:(NSNotification *)aNotification;

- (BOOL)application:(NSApplication *)application delegateHandlesKey:(NSString *)key;
@end

// the look this app and what it contains draw with, inherited when unset
@interface NSApplication (NSAppearance) <NSAppearanceCustomization>
@property(strong, nullable) NSAppearance *appearance;
@property(readonly, strong) NSAppearance *effectiveAppearance;
@end

// finds an app's own help topics for a search in the Help menu
@protocol NSUserInterfaceItemSearching <NSObject>
@required
- (void)searchForItemsWithSearchString:(NSString *)searchString resultLimit:(NSInteger)resultLimit
                    matchedItemHandler:(void (^)(NSArray *items))handleMatchedItems;
- (NSArray *)localizedTitlesForItem:(id)item;
@optional
- (void)performActionForItem:(id)item;
- (void)showAllHelpTopicsForSearchString:(NSString *)searchString;
@end

// the handlers are kept, but the Help menu has no search field yet that would ask them
@interface NSApplication (NSUserInterfaceItemSearching)
- (void)registerUserInterfaceItemSearchHandler:(id<NSUserInterfaceItemSearching>)handler;
- (void)unregisterUserInterfaceItemSearchHandler:(id<NSUserInterfaceItemSearching>)handler;
- (BOOL)searchString:(NSString *)searchString inUserInterfaceItemString:(NSString *)stringToSearch
         searchRange:(NSRange)searchRange foundRange:(nullable NSRange *)foundRange;
@end

APPKIT_EXPORT int NSApplicationMain(int argc, const char *argv[]);
APPKIT_EXPORT BOOL NSApplicationLoad(void);

APPKIT_EXPORT void NSUpdateDynamicServices(void);
APPKIT_EXPORT BOOL NSPerformService(NSString *itemName, NSPasteboard *pasteboard);


NS_ASSUME_NONNULL_END

@class NSPasteboard;
@protocol NSServicesMenuRequestor <NSObject>
@optional
- (BOOL)writeSelectionToPasteboard:(NSPasteboard *)pboard types:(NSArray *)types;
- (BOOL)readSelectionFromPasteboard:(NSPasteboard *)pboard;
@end
