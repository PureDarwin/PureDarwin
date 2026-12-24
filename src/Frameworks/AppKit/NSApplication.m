/* Copyright (c) 2006-2007 Christopher J. W. Lloyd
 * Copyright (C) 2022-2026 Zoe Knox

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#include <dispatch/dispatch.h>
#include <unistd.h>
#import <AppKit/NSModernAppKit.h>
#import <AppKit/NSRunningApplication.h>

extern NSString *const NSWorkspaceApplicationKey;
#import <sys/param.h>
#import <mach/mach.h>
#import <servers/bootstrap.h>
#import <Foundation/NSSocket_bsd.h>
#import <Foundation/NSSelectInputSource.h>
#import <Foundation/NSConnection.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSAttributedString.h>
#import <AppKit/NSLayoutManager.h>
#import <AppKit/NSTextContainer.h>
#import <AppKit/NSTextView.h>
#import <AppKit/NSLayoutConstraint.h>
#include <stdarg.h>
#import <QuartzCore/CALayer.h>
static void launchTrace(const char *format,...);
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#import <AppKit/NSWindow-Private.h>
#import "NSWindowMenuBar.h"
#import <AppKit/NSPanel.h>
#import <AppKit/NSMenu.h>

// in NSMenuView.m
@interface NSMenu (PDCancelTracking)
+ (void)_pdCancelTracking;
@end
#import <AppKit/NSMenuItem.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSModalSessionX.h>
#import <AppKit/NSNibLoading.h>
#import <AppKit/NSScreen.h>
#import <AppKit/NSColorPanel.h>
#import <AppKit/NSDisplay.h>
#import <AppKit/NSPageLayout.h>
#import <AppKit/NSDocumentController.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSImageView.h>
#import <AppKit/NSSheetContext.h>
#import <AppKit/NSSystemInfoPanel.h>
#import <AppKit/NSAlert.h>
#import <AppKit/NSWorkspace.h>
#import <CoreServices/AppleEvents.h>
#import <CoreServices/OpenItems.h>
#import <Foundation/NSAppleEventManager.h>
#import <AppKit/NSDockTile.h>
#import <CoreGraphics/CGWindow.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSSpellChecker.h>
#import <AppKit/NSStatusItem.h>
#import <AppKit/NSStatusBar.h>
#import <AppKit/NSStatusItem+Private.h>
#import <AppKit/NSStoryboard.h>
#import <AppKit/NSWindowController.h>
#import <objc/message.h>
#import <pthread.h>
#include <dispatch/dispatch.h>

/* libdispatch's Cocoa integration entry point. CFRunLoop normally calls this;
 * AppKit uses Foundation's select-driven NSRunLoop, so NSApplication must. */
extern void _dispatch_main_queue_callback_4CF(void *);

// the menu client requests' main-thread halves
// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
+(void)_setKeyCode:(unsigned short)keyCode down:(BOOL)down; // AppKit/NSEvent.subproj/NSEvent.m
+(NSGraphicsContext *)currentContext; // AppKit/NSGraphicsContext.m
+(NSEvent *)keyEventWithType:(NSEventType)type location:(NSPoint)location modifierFlags:(NSUInteger)modifierFlags window:(NSWindow *)window characters:(NSString *)characters charactersIgnoringModifiers:(NSString *)charactersIgnoringModifiers isARepeat:(BOOL)isARepeat keyCode:(unsigned short)keyCode; // AppKit/NSEvent.subproj/NSEvent.m
-(void)machServiceLoop:(id)object; // AppKit/NSApplication.m
-(void)processStateUpdate:(struct wsRPCWindow *)data; // AppKit/NSWindow.m
-(void)_showForActivation; // AppKit/NSWindow.m
-(NSUInteger)_miniaturizeCount; // AppKit/NSWindow.m
@end

@interface NSApplication (PDMenuClientMain)
- (void)_reopen;
- (void)_activateMenuItemAtPath:(NSArray *)indexPath forWindow:(NSNumber *)windowId;
@end

#include <sys/types.h>
#include <sys/un.h>
#include <sys/socket.h>
#include <sys/sysctl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

#import <WindowServer/message.h>
#import <WindowServer/rpc.h>
#import <AppKit/NSDraggingManager.h>

NSString * const NSModalPanelRunLoopMode=@"NSModalPanelRunLoopMode";
const NSAppKitVersion NSAppKitVersionNumber=2685;
NSString * const NSEventTrackingRunLoopMode=@"NSEventTrackingRunLoopMode";

NSString * const NSApplicationWillFinishLaunchingNotification=@"NSApplicationWillFinishLaunchingNotification";
NSString * const NSApplicationDidFinishLaunchingNotification=@"NSApplicationDidFinishLaunchingNotification";

NSString * const NSApplicationWillBecomeActiveNotification=@"NSApplicationWillBecomeActiveNotification";
NSString * const NSApplicationDidBecomeActiveNotification=@"NSApplicationDidBecomeActiveNotification";
NSString * const NSApplicationWillResignActiveNotification=@"NSApplicationWillResignActiveNotification";
NSString * const NSApplicationDidResignActiveNotification=@"NSApplicationDidResignActiveNotification";

NSString * const NSApplicationWillUpdateNotification=@"NSApplicationWillUpdateNotification";
NSString * const NSApplicationDidUpdateNotification=@"NSApplicationDidUpdateNotification";

NSString * const NSApplicationWillHideNotification=@"NSApplicationWillHideNotification";
NSString * const NSApplicationDidHideNotification=@"NSApplicationDidHideNotification";
NSString * const NSApplicationWillUnhideNotification=@"NSApplicationWillUnhideNotification";
NSString * const NSApplicationDidUnhideNotification=@"NSApplicationDidUnhideNotification";

NSString * const NSApplicationWillTerminateNotification=@"NSApplicationWillTerminateNotification";

NSString * const NSApplicationDidChangeScreenParametersNotification=@"NSApplicationDidChangeScreenParametersNotification";

@interface NSDocumentController(forward)
-(void)_updateRecentDocumentsMenu;
@end

@interface NSMenu(private)
-(NSMenu *)_menuWithName:(NSString *)name;
@end

@interface NSDockTile(private)
-initWithOwner:owner;
@end

#import "PDMenuServer.h"

extern NSImage *PDMissingApplicationIcon(void);

static NSConnection *pdMenuClientConnection;
static id pdMenuServerProxy;
static NSString *pdMenuClientName;
static BOOL pdMenuNeedsPublish = YES;
static BOOL pdMenuRetryPending;
static unsigned pdMenuRetryCount;
// a window that took focus while the menu bar could not be reached, sent to the bar once it answers
static uint32_t pdMenuPendingActivation;
static CFAbsoluteTime pdMenuRetryLogged;
#define PD_MENU_SERVER_RETRY 0.25

// the session runs a menu bar when the user has a MenuBar process, whether or not it answers yet
static BOOL pdSessionHasMenuBar(void)
{
#ifndef KERN_PROC_UID
    // the WebAssembly build has no process table
    return NO;
#else
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_UID, (int)getuid() };
    size_t size = 0;
    BOOL found = NO;

    if (sysctl(mib, 4, NULL, &size, NULL, 0) != 0 || size == 0)
        return NO;
    size += size / 4;
    struct kinfo_proc *procs = malloc(size);
    if (procs == NULL)
        return NO;
    if (sysctl(mib, 4, procs, &size, NULL, 0) == 0) {
        for (size_t i = 0; i < size / sizeof(struct kinfo_proc) && !found; i++)
            found = strcmp(procs[i].kp_proc.p_comm, "MenuBar") == 0;
    }
    free(procs);
    return found;
#endif
}
// the app made a status item, so a menu bar that restarts gets them again
static BOOL pdHasStatusItems;
static BOOL pdStatusPublishPending;
// what the menu bar last got, so an item refreshed to the same state is not sent again
static NSDictionary *pdMenuLastPublished;
static NSUInteger pdMenuLastWindowCount;
static NSTimeInterval pdMenuNextAttempt;
static NSTimeInterval pdMenuNextValidate;
static BOOL pdMenuLoggedWaitingForMenu;
static BOOL pdMenuLoggedWaitingForServer;

static NSDictionary *pdSerializeMenu(NSMenu *menu)
{
    NSMutableArray *serializedItems = [NSMutableArray array];

    for (NSMenuItem *item in [menu itemArray]) {
        NSMutableDictionary *serializedItem = [NSMutableDictionary dictionary];

        [serializedItem setObject:([item title] ?: @"") forKey:@"title"];
        [serializedItem setObject:[NSNumber numberWithBool:[item isSeparatorItem]]
                           forKey:@"isSeparator"];
        [serializedItem setObject:[NSNumber numberWithBool:[item isEnabled]] forKey:@"enabled"];
        [serializedItem setObject:[NSNumber numberWithInteger:[item state]] forKey:@"state"];
        [serializedItem setObject:([item keyEquivalent] ?: @"") forKey:@"keyEquivalent"];
        [serializedItem setObject:[NSNumber numberWithUnsignedInteger:[item keyEquivalentModifierMask]]
                           forKey:@"keyEquivalentModifierMask"];
        if ([item hasSubmenu]) {
            [serializedItem setObject:pdSerializeMenu([item submenu]) forKey:@"submenu"];
        }
        [serializedItems addObject:serializedItem];
    }

    return [NSDictionary dictionaryWithObjectsAndKeys:
            ([menu title] ?: @""), @"title", serializedItems, @"items", nil];
}

@interface NSEvent (LocalMonitors)
+(NSEvent *)_runLocalMonitors:(NSEvent *)event;
@end

// the zeroing-weak calls libobjc exports (objc-internal.h)
// libobjc2 declares its own in objc-arc.h
#if !ARGON_LIBOBJC2
OBJC_EXPORT id objc_storeWeak(id *location, id obj);
OBJC_EXPORT id objc_storeWeakOrNil(id *location, id obj);
#endif

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>

@interface NSApplication (Web)
-(void)_webTick;
@end

static void _NSApplicationWebTick(void *app) {
    [(NSApplication *)app _webTick];
}

// the window server queued input: handle it now, in the browser callback that brought it
static void _NSApplicationWebPump(void) {
    [NSApp machServiceLoop:nil];
}
#endif

@implementation NSApplication

NSApplication *NSApp=nil;

// what LaunchServices started this app with through a pipe. Read early, so that no child of the app inherits it
static NSArray *launchItems(void) {
   static NSArray *items;
   static dispatch_once_t once;

   dispatch_once(&once,^{ items=(NSArray *)_LSCopyLaunchItems(); });
   return items;
}

+(NSApplication *)sharedApplication {

   if(NSApp==nil){
      [[self alloc] init]; // NSApp must be nil inside init
   }

   return NSApp;
}

+(void)detachDrawingThread:(SEL)selector toTarget:target withObject:object {
   [NSThread detachNewThreadSelector:selector toTarget:target withObject:object];
}

-(void)_showSplashImage {
   NSImage *image=[NSImage imageNamed:@"splash"];

   if(image!=nil){
    NSSize    imageSize=[image size];
    NSWindow *splash=[[NSWindow alloc] initWithContentRect:NSMakeRect(0,0,imageSize.width,imageSize.height) styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
    [splash setLevel:NSFloatingWindowLevel];

    NSImageView *view=[[NSImageView alloc] initWithFrame:NSMakeRect(0,0,imageSize.width,imageSize.height)];

    [view setImage:image];
    [splash setContentView:view];
    [view release];
    [splash setReleasedWhenClosed:YES];
    [splash center];
    [splash orderFront:nil];
    [splash display];
   }
}

-(void)_closeSplashImage {
   int i;

   for(i=0;i<[_windows count];i++){
    NSWindow *check=[_windows objectAtIndex:i];
    NSView   *contentView=[check contentView];

    if([contentView isKindOfClass:[NSImageView class]])
     if([[[(NSImageView *)contentView image] name] isEqual:@"splash"]){
      [check close];
      return;
     }
   }
}

// the menu bar names items by their place in a walk of the menu, the order _numberMenuCopy numbers them in,
// so the app's own tags are left as it set them
static NSMenuItem *itemWithMenuNumber(NSMenu *root, int number, int *next) {
    NSArray *items = [root itemArray];
    for(int i = 0; i < [items count]; ++i) {
        NSMenuItem *item = [items objectAtIndex:i];
        if((*next)++ == number)
            return item;
        if([item hasSubmenu]) {
            NSMenuItem *found = itemWithMenuNumber([item submenu], number, next);
            if(found)
                return found;
        }
    }
    return nil;
}

// when the button moved and not when it was read, clicks read together after a stall are not a double click
static NSTimeInterval buttonTime(const struct mach_event *event) {
    struct timespec ts;

    if(event->time != 0)
        return event->time/1e3;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec/1e9;
}

-(void)machServiceLoop:(id)object {
    //NSLog(@"starting mach service loop");
#if defined(__EMSCRIPTEN__)
    // a page drains the queue once per input event, the click counting carries across those calls
    static NSTimeInterval lastClickTime = 0;
    static NSTimeInterval lastRightClickTime = 0;
    static unsigned clickCount = 0;
    static unsigned rightClickCount = 0;
#else
    NSTimeInterval lastClickTime = 0;
    NSTimeInterval lastRightClickTime = 0;
    unsigned clickCount = 0;
    unsigned rightClickCount = 0;
#endif

    while(1) {
        ReceiveMessage msg = {0};
        /* The window server runs in this process rather than behind a Mach
         * port, so the events come from its Wayland connection. Blocks until
         * one arrives; returns 0 when the display is gone. */
        if(_windowServerReceiveMessage(&msg) == 0) {
            break;
        }
        else {
            switch(msg.header.msgh_id) {
                case MSG_ID_INLINE:
                    switch(msg.code) {
                        case CODE_WINDOW_STATE: {
                            if(msg.len != sizeof(struct wsRPCWindow)) {
                                NSLog(@"Incorrect data size in window state change: %d vs %d",
                                        msg.len, sizeof(struct wsRPCWindow));
                                break;
                            }
                            struct wsRPCWindow *data = (struct wsRPCWindow *)msg.data;
                            int _id = data->windowID;

                            if([bundleID isEqualToString:@"com.ravynos.Dock"]) {
                                NSMutableDictionary *md = [NSMutableDictionary new];
                                [md setObject:[NSNumber numberWithInt:msg.pid] forKey:@"ProcessID"];
                                [md setObject:[NSString stringWithCString:msg.bundleID] forKey:@"BundleID"];
                                [md setObject:[NSNumber numberWithInt:_id] forKey:@"WindowID"];
                                [md setObject:[NSNumber numberWithInt:data->state] forKey:@"State"];

                                [[NSNotificationCenter defaultCenter]
                                    postNotificationName:@"WSWindowDidChangeState" object:nil
                                    userInfo:md];

                                // We're done here if this message wasn't about Dock.
                                if(strcmp(msg.bundleID, "com.ravynos.Dock"))
                                    break;
                            }

                            NSWindow *window = [self windowWithWindowNumber:_id];
                            if(window == nil) {
                                NSLog(@"WINDOW_STATE: ID %u, not found in window list!", _id);
                                break;
                            }
                            [window processStateUpdate:data];
                            break;
                        }
                        // and all of these should really use Quartz Event Services
                        case CODE_INPUT_EVENT: {
                            struct mach_event me;
                            if(msg.len != sizeof(me)) {
                                NSLog(@"Incorrect data size in input event: %d vs %d", msg.len, sizeof(me));
                                break;
                            }
                            memcpy(&me, msg.data, msg.len);
                            NSWindow *window = (me.windowID == 0)
                                ? [self mainWindow]
                                : [self windowWithWindowNumber:me.windowID];

                            /* Input locations arrive in the receiving
                             * window's Cocoa-local coordinate space.
                             * WS_EVENT_MOVED alone carries a compositor
                             * top-left screen position and is converted by
                             * -_serverDidMoveTo:. */
                            switch(me.code) {
                                case WS_EVENT_FOCUS_GAINED:
                                case WS_EVENT_FOCUS_LOST: {
                                    SEL which = (me.code == WS_EVENT_FOCUS_GAINED)
                                        ? @selector(_serverDidGiveKeyFocus)
                                        : @selector(_serverDidTakeKeyFocus);

                                    if(window != nil)
                                        [window performSelectorOnMainThread:which
                                                                 withObject:nil
                                                              waitUntilDone:NO];
                                    break;
                                }
                                case WS_EVENT_CONFIGURE:
                                    if(window != nil)
                                        [window performSelectorOnMainThread:@selector(_serverDidConfigureSize:)
                                                                 withObject:[NSValue valueWithSize:NSMakeSize(me.dx, me.dy)]
                                                              waitUntilDone:NO];
                                    break;
                                case WS_EVENT_MOVED:
                                    if(window != nil)
                                        [window performSelectorOnMainThread:@selector(_serverDidMoveTo:)
                                                                 withObject:[NSValue valueWithPoint:NSMakePoint(me.x, me.y)]
                                                              waitUntilDone:NO];
                                    break;
                                // the compositor dismissed a menu, the tracking loop sees the flag on its next wait
                                case WS_EVENT_POPUP_DONE:
                                    [NSMenu _pdCancelTracking];
                                    break;
                                // visibleFrame follows the compositor's usable area, as macOS follows the dock
                                case WS_EVENT_USABLE_AREA:
                                    [_display performSelectorOnMainThread:@selector(_screenParametersChanged)
                                                               withObject:nil
                                                            waitUntilDone:NO];
                                    break;
                                case WS_EVENT_CLOSE:
                                    if(window != nil)
                                        [window performSelectorOnMainThread:@selector(performClose:)
                                                                 withObject:nil
                                                              waitUntilDone:NO];
                                    break;
                                // a drag from another client, the dragging manager plays destination on the main thread
                                case WS_EVENT_DRAG_ENTER:
                                case WS_EVENT_DRAG_MOTION:
                                case WS_EVENT_DRAG_LEAVE:
                                case WS_EVENT_DRAG_DROP:
                                    [[NSDraggingManager draggingManager] performSelectorOnMainThread:@selector(_remoteDragEvent:)
                                        withObject:[NSArray arrayWithObjects:[NSNumber numberWithInt:me.code],
                                                       [NSNumber numberWithInt:me.windowID], [NSNumber numberWithDouble:me.x],
                                                       [NSNumber numberWithDouble:me.y], [NSNumber numberWithUnsignedInt:me.mods], nil]
                                     waitUntilDone:NO];
                                    break;
                                case NSKeyUp:
                                case NSKeyDown: {
                                    [NSEvent _setKeyCode:me.keycode down:me.code == NSKeyDown];
                                    NSEvent *e = [NSEvent keyEventWithType:me.code
                                                  location:NSMakePoint(me.x, me.y)
                                             modifierFlags:me.mods
                                                    window:window
                                                characters:[[NSString alloc] initWithUTF8String:me.chars]
                               charactersIgnoringModifiers:[[NSString alloc] initWithUTF8String:me.charsIg]
                                                 isARepeat:me.repeat
                                                   keyCode:me.keycode];
                                    [_display postEvent:e atStart:NO];
                                    break;
                                }
                                case NSMouseMoved:
                                case NSMouseEntered:
                                case NSMouseExited: {
                                    NSEvent *e = [NSEvent mouseEventWithType:me.code
                                                        location:NSMakePoint(me.x, me.y)
                                               modifierFlags:me.mods
                                                      window:window
                                                      clickCount:0
                                                      deltaX:me.dx
                                                      deltaY:me.dy];
                                    [_display _postMouseMotion:e];
                                    break;
                                }
                                case NSLeftMouseDown:
                                case NSLeftMouseUp: {
                                    // a press soon after the previous one continues the click sequence
                                    NSTimeInterval now = buttonTime(&me);
                                    if(me.code == NSLeftMouseDown) {
                                        clickCount = (now - lastClickTime > [_display doubleClickInterval]) ? 1 : clickCount + 1;
                                        lastClickTime = now;
                                    }

                                    NSEvent *e = [NSEvent mouseEventWithType:me.code
                                                    location:NSMakePoint(me.x, me.y)
                                               modifierFlags:me.mods
                                                      window:window
                                                  clickCount:clickCount
                                                      deltaX:me.dx
                                                      deltaY:me.dy];
                                    [_display postEvent:e atStart:NO];
                                    break;
                                }
                                case NSLeftMouseDragged: {
                                    NSEvent *e = [NSEvent mouseEventWithType:me.code
                                                    location:NSMakePoint(me.x, me.y)
                                               modifierFlags:me.mods
                                                      window:window
                                                  clickCount:0
                                                      deltaX:me.dx
                                                      deltaY:me.dy];
                                    [_display _postMouseMotion:e];
                                    break;
                                }
                                case NSRightMouseDown:
                                case NSRightMouseUp: {
                                    // a press soon after the previous one continues the click sequence
                                    NSTimeInterval now = buttonTime(&me);
                                    if(me.code == NSRightMouseDown) {
                                        rightClickCount = (now - lastRightClickTime > [_display doubleClickInterval]) ? 1 : rightClickCount + 1;
                                        lastRightClickTime = now;
                                    }

                                    NSEvent *e = [NSEvent mouseEventWithType:me.code
                                                    location:NSMakePoint(me.x, me.y)
                                               modifierFlags:me.mods
                                                      window:window
                                                  clickCount:rightClickCount
                                                      deltaX:me.dx
                                                      deltaY:me.dy];
                                    [_display postEvent:e atStart:NO];
                                    break;
                                }
                                case NSRightMouseDragged: {
                                    NSEvent *e = [NSEvent mouseEventWithType:me.code
                                                    location:NSMakePoint(me.x, me.y)
                                               modifierFlags:me.mods
                                                      window:window
                                                  clickCount:0
                                                      deltaX:me.dx
                                                      deltaY:me.dy];
                                    [_display _postMouseMotion:e];
                                    break;
                                }
                                case NSOtherMouseDown:
                                case NSOtherMouseUp:
                                case NSOtherMouseDragged: {
                                    NSEvent *e = [NSEvent mouseEventWithType:me.code
                                                    location:NSMakePoint(me.x, me.y)
                                               modifierFlags:me.mods
                                                      window:window
                                                  clickCount:me.code == NSOtherMouseDragged ? 0 : 1
                                                      deltaX:me.dx
                                                      deltaY:me.dy];
                                    [_display _postMouseMotion:e];
                                    break;
                                }
                                case NSScrollWheel: {
                                    NSEvent *e = [NSEvent mouseEventWithType:NSScrollWheel
                                                    location:NSMakePoint(me.x, me.y)
                                               modifierFlags:me.mods
                                                      window:window
                                                  clickCount:0
                                                      deltaX:me.dx
                                                      deltaY:me.dy];
                                    [_display postEvent:e atStart:NO];
                                    break;
                                }
                                default:
                                    NSLog(@"Unhandled input event type %d", me.code);
                                    break;
                            }
                            break;
                        }
                        case CODE_STATUS_ITEM_ADDED:
                        {
                uint32_t handle;
                if(msg.len != sizeof(handle)) {
                NSLog(@"weirdness detected! expected size %d, got %d", sizeof(handle), msg.len);
                break;
                }
                memcpy(&handle, msg.data, sizeof(handle));
                NSLog(@"ZMK DEBUG: status item added with handle %u", handle);
            }
                        case CODE_MENU_FOR_APP:
                        {
                            if([bundleID isEqualToString:@"com.ravynos.SystemUIServer"]) {
                                NSMutableData *data = [NSMutableData new];
                                [data appendBytes:msg.data length:msg.len];

                                NSObject *o = nil;
                                @try {
                                    o = [NSKeyedUnarchiver unarchiveObjectWithData:data];
                                }
                                @catch(NSException *localException) {
                                    NSLog(@"%@",localException);
                                }

                                if(o == nil || [o isKindOfClass:[NSDictionary class]] == NO) {
                                    NSLog(@"menuForApp: not a dictionary");
                                    break;
                                }
                                if([(NSDictionary *)o objectForKey:@"MainMenu"] == nil) {
                                    NSLog(@"menuForApp: missing MainMenu key");
                                    break;
                                }
                                if(![[(NSDictionary *)o objectForKey:@"MainMenu"] isKindOfClass:[NSMenu class]]) {
                                    NSLog(@"menuForApp: invalid menu class");
                                    break;
                                }

                                NSMutableDictionary *md = [NSMutableDictionary new];
                                [md setDictionary:(NSDictionary *)o];
                                [md setObject:[NSNumber numberWithInt:msg.pid] forKey:@"ProcessID"];
                                [md setObject:[NSString stringWithCString:msg.bundleID] forKey:@"BundleID"];

                                [[NSNotificationCenter defaultCenter]
                                    postNotificationName:@"NSMenuDidUpdate" object:nil
                                    userInfo:md];
                                [o release];
                            }
                            break;
                        }
                        case CODE_APP_EXITED:
                        {
                            if([bundleID isEqualToString:@"com.ravynos.SystemUIServer"] ||
                               [bundleID isEqualToString:@"com.ravynos.Dock"]) {
                                NSMutableDictionary *md = [NSMutableDictionary new];
                                [md setObject:[NSNumber numberWithInt:msg.pid] forKey:@"ProcessID"];
                                [md setObject:[NSString stringWithCString:msg.bundleID] forKey:@"BundleID"];
                                [md setObject:[NSString stringWithCString:msg.data] forKey:@"Path"];

                                [[NSNotificationCenter defaultCenter]
                                    postNotificationName:@"NSApplicationDidQuit" object:nil
                                    userInfo:md];
                            }
                            break;
                        }
                        case CODE_APP_LAUNCHED:
                        {
                            if([bundleID isEqualToString:@"com.ravynos.Dock"]) {
                                NSMutableDictionary *md = [NSMutableDictionary new];
                                [md setObject:[NSNumber numberWithInt:msg.pid] forKey:@"ProcessID"];
                                [md setObject:[NSString stringWithCString:msg.bundleID] forKey:@"BundleID"];
                                [md setObject:[NSString stringWithCString:msg.data] forKey:@"Path"];

                                [[NSNotificationCenter defaultCenter]
                                    postNotificationName:@"NSApplicationDidLaunch" object:nil
                                    userInfo:md];
                            }
                            break;
                        }
                        case CODE_ITEM_CLICKED:
                        {
                            int itemID;
                            if(msg.len != sizeof(itemID)) {
                                NSLog(@"weirdness detected! expected size %d, got %d", sizeof(itemID), msg.len);
                                break;
                            }
                            memcpy(&itemID, msg.data, sizeof(itemID));
                            int next = 1;
                            NSMenuItem *item = itemWithMenuNumber(_mainMenu, itemID, &next);
                            if(item != nil)
                                [self sendAction:[item action] to:[item target] from:item];
                            else
                                NSLog(@"Error: cannot find menu item number %d!", itemID);
                            break;
                        }
                        case CODE_ACTIVATION_STATE:
                        {
                            struct mach_activation_data data;
                            if(msg.len != sizeof(data)) {
                                NSLog(@"weirdness detected! expected size %d, got %d", sizeof(data), msg.len);
                                break;
                            }
                            memcpy(&data, msg.data, sizeof(data));
                            if(data.active == 1 && data.windowID != 0) {
                                NSWindow *win = [self windowWithWindowNumber:data.windowID];
                                if(win)
                                    [win showForActivation];
                            }
                            if(data.active && !_isActive)
                                [[NSNotificationCenter defaultCenter]
                                    postNotificationName:NSApplicationWillBecomeActiveNotification
                                                  object:self];
                            else if(!data.active && _isActive)
                                [[NSNotificationCenter defaultCenter]
                                    postNotificationName:NSApplicationWillResignActiveNotification
                                                  object:self];
                            _isActive = data.active;
                            [self _checkForAppActivation];

                            if([bundleID isEqualToString:@"com.ravynos.SystemUIServer"]) {
                                NSMutableDictionary *md = [NSMutableDictionary new];
                                [md setObject:[NSNumber numberWithInt:msg.pid] forKey:@"ProcessID"];
                                [md setObject:[NSString stringWithCString:msg.bundleID] forKey:@"BundleID"];

                                [[NSNotificationCenter defaultCenter]
                                    postNotificationName: (_isActive ? NSApplicationDidBecomeActiveNotification
                                                                     : NSApplicationDidResignActiveNotification)
                                                               object:nil
                                                             userInfo:md];
                            } else {
                                [[NSNotificationCenter defaultCenter]
                                    postNotificationName: (_isActive ? NSApplicationDidBecomeActiveNotification
                                                                     : NSApplicationDidResignActiveNotification)
                                                               object:self];
                            }
                            break;
                        }
                        case CODE_APP_HIDE:
                        {
                            [self hide:nil];
                            break;
                        }
                        default:
                            NSLog(@"Unknown message code %u from WS", msg.code);

                    }
                    break;
            }
            // we received _something_ so wake the main event loop in case we posted
            if([self _wakeUp] < 0)
                NSLog(@"Error waking runloop - write: %s", strerror(errno));
        }
    }
}

-(int)_drainPipe {
    char junk[512]; // every wake-up so far, the events themselves wait in the queue
    fd_set fds;
    struct timeval tv = {0};

    FD_ZERO(&fds);
    FD_SET(_machEventPipe[0], &fds);
    if(select(_machEventPipe[0] + 1, &fds, NULL, NULL, &tv) == 1)
        if(FD_ISSET(_machEventPipe[0], &fds))
            return read(_machEventPipe[0], junk, sizeof(junk));
    return 0;
}

-(int)_wakeUp {
    // a full pipe wakes the loop as well, and must not block the thread that would drain it
    if(write(_machEventPipe[1], "\n", 1) < 0 && errno != EAGAIN)
        return -1;
    return 0;
}

-init {
    if(NSApp)
        NSAssert(!NSApp, @"NSApplication is a singleton");
    NSApp=[self retain];
    launchItems();

    // TransformProcessType asked for a policy before this object existed, and does not make it itself
    {
        long *pending = (long *)dlsym(RTLD_DEFAULT, "PDHIPendingActivationPolicy");
        if (pending != NULL && *pending >= 0) {
            [self setActivationPolicy:(NSApplicationActivationPolicy)*pending];
            *pending = -1;
        }
    }

    if(pipe(_machEventPipe) != 0) {
        NSLog(@"pipe: %s", strerror(errno));
        exit(-1);
    }
    fcntl(_machEventPipe[1], F_SETFL, O_NONBLOCK);
    _inputSource = [[NSSelectInputSource socketInputSourceWithSocket:
            [[NSSocket_bsd socketWithDescriptor:_machEventPipe[0]] retain]] retain];
    [_inputSource setSelectEventMask:NSSelectReadEvent];

    //[NSRunLoop mainRunLoop];
    [NSRunLoop currentRunLoop];

    // Create a port with send/receive rights that communicates with WindowServer
    mach_port_t task = mach_task_self();
    if(mach_port_allocate(task, MACH_PORT_RIGHT_RECEIVE, &_wsReplyPort) != KERN_SUCCESS ||
        mach_port_insert_right(task, _wsReplyPort, _wsReplyPort, MACH_MSG_TYPE_MAKE_SEND) != KERN_SUCCESS) {
        NSLog(@"Failed to allocate mach_port _wsReplyPort");
        exit(1);
    }
    /* The in-process WindowServer supplies display geometry. Connect before
     * NSDisplay queries it, and before the receive thread can observe a
     * disconnected event queue. */
    if (!_windowServerConnect()) {
        NSLog(@"Failed to connect to the Wayland compositor");
        return nil;
    }

   _wsSvcPort = MACH_PORT_NULL;

   _display=[[NSDisplay currentDisplay] retain];

   _windows=[[NSMutableArray new] retain];
   _orderedWindows=[NSMutableArray new];
   _mainMenu=nil;

    NSBundle *mainBundle = [NSBundle mainBundle];

   bundleID = [[mainBundle bundleIdentifier] retain];
    if(bundleID == nil)
        bundleID = [[NSString alloc] initWithFormat:@"unix.%u", getpid()];

    /* Event delivery is owned by libWindowServer in this process. The old
     * bootstrap registration targeted a separate Mach service and left the
     * application half initialized when that service was absent. */

   _dockTile=[[NSDockTile alloc] initWithOwner:self];
   _modalStack=[NSMutableArray new];

   _lock=NSZoneMalloc(NULL,sizeof(pthread_mutex_t));

   pthread_mutex_init(_lock,NULL);

    [self _showSplashImage];
#if defined(__EMSCRIPTEN__)
    _windowServerWebSetPump(_NSApplicationWebPump);
#else
    [NSThread detachNewThreadSelector:@selector(machServiceLoop:) toTarget:self withObject:nil];
#endif

   return NSApp;
}

-(NSSelectInputSource *)inputSource {
    return _inputSource;
}

// private internal method (also used by Dock)
-(mach_port_t)_wsServicePort {
    return _wsSvcPort;
}

-(void)dealloc {
    objc_storeWeak(&_delegate, nil);
    [_orderedWindows release];
    mach_port_deallocate(mach_task_self(),_wsReplyPort);
    [super dealloc];
}

-(NSGraphicsContext *)context {
   return [NSGraphicsContext currentContext];
}

-delegate {
   return _delegate;
}

-(NSArray *)windows {
   return _windows;
}

-(NSWindow *)windowWithWindowNumber:(NSInteger)number {
   NSInteger i,count=[_windows count];

   for(i=0;i<count;i++){
    NSWindow *check=[_windows objectAtIndex:i];

    if((uint32_t)[check windowNumber]==(uint32_t)number)
     return check;
   }

   return nil;
}

-(NSMenu *)mainMenu {
   return _mainMenu;
}

-(NSMenu *)menu {
  return [self mainMenu];
}

-(NSMenu *)windowsMenu {
   if(_windowsMenu==nil) {
    _windowsMenu=[[NSApp mainMenu] _menuWithName:@"_NSWindowsMenu"];
    if (_windowsMenu && ![[[_windowsMenu itemArray] lastObject] isSeparatorItem])
     [_windowsMenu addItem:[NSMenuItem separatorItem]];
   }

   return _windowsMenu;
}

-(NSWindow *)mainWindow {
   return _mainWindow;
}

-(void)_setMainWindow:(NSWindow *)window {
   _mainWindow=window;
}

-(NSWindow *)keyWindow {
   return _keyWindow;
}

-(void)_setKeyWindow:(NSWindow *)window {
   _keyWindow=window;
}

-(NSImage *)applicationIconImage {
   // an application with no icon, or whose icon file is not there, gets the generic one
   return (_applicationIconImage!=nil)?_applicationIconImage:PDMissingApplicationIcon();
}

-(BOOL)isActiveExcludingWindow:(NSWindow *)exclude {
   NSInteger count=[_windows count];

   while(--count>=0){
    NSWindow *check=[_windows objectAtIndex:count];

    if(check==exclude)
     continue;

    if([check _isActive])
     return YES;
   }

   return _isActive;
}

-(BOOL)isActive {
   return [self isActiveExcludingWindow:nil];
}

-(BOOL)isHidden {
    return _isHidden;
}

-(BOOL)isRunning {
   return _isRunning;
}

// stops at the first window that answers with something other than nil
-(NSWindow *)makeWindowsPerform:(SEL)selector inOrder:(BOOL)inOrder {
   NSArray *windows=inOrder?[self orderedWindows]:[[_windows copy] autorelease];

   for(NSWindow *window in windows)
    if([window respondsToSelector:selector] && [window performSelector:selector]!=nil)
     return window;
   return nil;
}

-(void)miniaturizeAll:sender {
   NSInteger count=[_windows count];

   while(--count>=0)
    [[_windows objectAtIndex:count] miniaturize:sender];
}

-(NSArray *)orderedDocuments {
   NSMutableArray *result=[NSMutableArray array];
   NSArray        *orderedWindows=[self orderedWindows];

   for(NSWindow *checkWindow in orderedWindows){
    NSDocument *checkDocument=[[checkWindow windowController] document];

    if(checkDocument!=nil)
     [result addObject:checkDocument];
   }

   return result;
}

-(NSMutableArray *)_orderedWindowNumbers {
    return _orderedWindows;
}

-(NSArray *)orderedWindows {
  NSMutableArray *result=[NSMutableArray array];
  NSArray *numbers=[[_orderedWindows copy] autorelease];

  for(NSNumber *number in numbers){
   NSWindow *window=[self windowWithWindowNumber:[number integerValue]];

   if(window!=nil && ![window isKindOfClass:[NSPanel class]])
    [result addObject:window];
  }

  return result;
}

-(void)preventWindowOrdering {
   // a drag source keeps its window where it is, and windows only reorder on request here
}

-(void)unregisterDelegate {
    if([_delegate respondsToSelector:@selector(applicationWillFinishLaunching:)]){
        [[NSNotificationCenter defaultCenter] removeObserver:_delegate
                                                     name:NSApplicationWillFinishLaunchingNotification object:self];
    }
    if([_delegate respondsToSelector:@selector(applicationDidFinishLaunching:)]){
        [[NSNotificationCenter defaultCenter] removeObserver:_delegate
                                                     name:NSApplicationDidFinishLaunchingNotification object:self];
    }
    if([_delegate respondsToSelector:@selector(applicationDidBecomeActive:)]){
        [[NSNotificationCenter defaultCenter] removeObserver:_delegate
                                                     name: NSApplicationDidBecomeActiveNotification object:self];
    }
    if([_delegate respondsToSelector:@selector(applicationWillTerminate:)]){
        [[NSNotificationCenter defaultCenter] removeObserver:_delegate
                                                     name: NSApplicationWillTerminateNotification object:self];
    }
}

-(void)registerDelegate {
    if([_delegate respondsToSelector:@selector(applicationWillFinishLaunching:)]){
     [[NSNotificationCenter defaultCenter] addObserver:_delegate
       selector:@selector(applicationWillFinishLaunching:)
        name:NSApplicationWillFinishLaunchingNotification object:self];
    }
    if([_delegate respondsToSelector:@selector(applicationDidFinishLaunching:)]){
     [[NSNotificationCenter defaultCenter] addObserver:_delegate
       selector:@selector(applicationDidFinishLaunching:)
        name:NSApplicationDidFinishLaunchingNotification object:self];
    }
    if([_delegate respondsToSelector:@selector(applicationDidBecomeActive:)]){
     [[NSNotificationCenter defaultCenter] addObserver:_delegate
       selector:@selector(applicationDidBecomeActive:)
        name: NSApplicationDidBecomeActiveNotification object:self];
    }
   if([_delegate respondsToSelector:@selector(applicationWillTerminate:)]){
      [[NSNotificationCenter defaultCenter] addObserver:_delegate
                                               selector:@selector(applicationWillTerminate:)
                                                   name: NSApplicationWillTerminateNotification object:self];
   }

}

// the delegate is a zeroing weak reference as on macOS, so an ARC app whose delegate went away sees nil.
// a delegate that cannot be referenced weakly stays a plain pointer
-(void)setDelegate:delegate {
    if (delegate != _delegate) {
        [self unregisterDelegate];
        if (delegate == nil || objc_storeWeakOrNil(&_delegate, delegate) == nil) {
            objc_storeWeak(&_delegate, nil);
            _delegate=delegate;
        }
        // macOS also leaves the delegate in the current autorelease pool: apps that set it from a local and
        // never drain that pool (Sascha Willems' samples) keep it that way
        [[delegate retain] autorelease];
        [self registerDelegate];
    }
}

// numbers the copy sent to the menu bar through its tags, the app's menu keeps its own
static int _numberMenuCopy(NSMenu *menu, int tag) {
    NSArray *items = [menu itemArray];
    for(int i = 0; i < [items count]; ++i) {
        NSMenuItem *item = [items objectAtIndex:i];
        [item setTag:tag++];
        if([item hasSubmenu])
            tag = _numberMenuCopy([item submenu], tag);
    }

    return tag;
}

// what the menu bar calls this app: the name given to CPSSetProcessName, then the bundle's, then the executable's
static NSString *pdApplicationName(void)
{
    char **given = (char **)dlsym(RTLD_DEFAULT, "PDCGProcessName");
    NSString *name = given != NULL && *given != NULL ? [NSString stringWithUTF8String:*given]
                                                     : [[NSBundle mainBundle] objectForInfoDictionaryKey:@"CFBundleName"];

    if (![name isKindOfClass:[NSString class]] || [name length] == 0)
        name = [[NSProcessInfo processInfo] processName];
    return name;
}

-(void)setMainMenu:(NSMenu *)menu {
   NSInteger i,count=[_windows count];

   [_mainMenu autorelease];
   _mainMenu=[menu retain];

   // the first item is the app menu, as on macOS and in NSNib, an empty bar gets one made
   NSMenu *firstMenu=([_mainMenu numberOfItems]>0) ? [[_mainMenu itemAtIndex:0] submenu] : nil;

   if([_mainMenu _menuWithName:@"NSAppleMenu"] == nil && firstMenu != nil)
     [firstMenu setValue:@"NSAppleMenu" forKey:@"name"];
   if([_mainMenu _menuWithName:@"NSAppleMenu"] == nil) {
     NSString *appName = [[NSProcessInfo processInfo] processName];
     NSMenuItem *appleMenuItem = [[NSMenuItem new] retain];
     [appleMenuItem setTitle:appName];
     NSMenu *appleMenu = [[[NSMenu alloc] initApplicationMenu:appName] retain];
     [appleMenuItem setSubmenu:appleMenu];
     [_mainMenu insertItem:appleMenuItem atIndex:0];
   }
   // macOS shows the app menu under the application's name whatever the nib calls it, some nibs store a placeholder
   if([_mainMenu numberOfItems]>0) {
     NSString *appName=pdApplicationName();

     [[_mainMenu itemAtIndex:0] setTitle:appName];
     [[[_mainMenu itemAtIndex:0] submenu] setTitle:appName];
   }

   for(i=0;i<count;i++){
    NSWindow *window=[_windows objectAtIndex:i];

    if(![window isKindOfClass:[NSPanel class]])
     [window setMenu:_mainMenu];
   }

    [self sendMenusToWindowServer];
    pdMenuNeedsPublish = YES;
}

- (BOOL)_connectToMenuServer
{
    if (pdMenuClientConnection == nil) {
        pdMenuClientConnection = [[NSConnection alloc] init];
        [pdMenuClientConnection setRootObject:self];
        pdMenuClientName = [[NSString stringWithFormat:PDMenuClientNameFormat,
                                                       getpid()] retain];
        if (![pdMenuClientConnection registerName:pdMenuClientName]) {
            [pdMenuClientConnection release];
            pdMenuClientConnection = nil;
            [pdMenuClientName release];
            pdMenuClientName = nil;
            return NO;
        }
    }

    if (pdMenuServerProxy == nil) {
        NSConnection *connection = [NSConnection
            connectionWithRegisteredName:PDMenuServerName host:nil];
        if (connection == nil || ![connection isValid]) {
            return NO;
        }
        pdMenuServerProxy = [[connection rootProxy] retain];
        [pdMenuServerProxy setProtocolForProxy:@protocol(PDMenuServer)];
    }
    return pdMenuServerProxy != nil;
}

// agents such as the menu bar itself set LSUIElement and never publish
static BOOL pdIsMenuAgent(void)
{
    id flag = [[NSBundle mainBundle] objectForInfoDictionaryKey:@"LSUIElement"];

    return [flag respondsToSelector:@selector(boolValue)] && [flag boolValue];
}

// the window holding the compositor's keyboard focus, the app is active while it has one
static NSWindow *serverFocusWindow;

-(void)_setActiveFromServer:(BOOL)active {
   if(active==_isActive)
    return;
   [[NSNotificationCenter defaultCenter] postNotificationName:active ? NSApplicationWillBecomeActiveNotification
                                                                      : NSApplicationWillResignActiveNotification object:self];
   _isActive=active;
   [[NSNotificationCenter defaultCenter] postNotificationName:active ? NSApplicationDidBecomeActiveNotification
                                                                      : NSApplicationDidResignActiveNotification object:self];
   [self updateWindows];
}

-(void)_serverFocusSettled {
   if(serverFocusWindow==nil)
    [self _setActiveFromServer:NO];
}

// focus moving between this app's windows arrives as a loss then a gain, so a loss waits a moment
-(void)_serverFocusWindow:(NSWindow *)window gained:(BOOL)gained {
   if(gained){
    serverFocusWindow=window;
    [self _setActiveFromServer:YES];
    return;
   }
   if(serverFocusWindow==window)
    serverFocusWindow=nil;
   [self performSelector:@selector(_serverFocusSettled) withObject:nil afterDelay:0.1];
}

// called when one of our windows gains keyboard focus from the compositor
- (void)_menuBarActivateWindow:(NSWindow *)window
{
    if (pdIsMenuAgent() || [window isKindOfClass:[NSPanel class]] || [window windowNumber] == 0)
        return;
    if (pdMenuServerProxy == nil)
        pdMenuNeedsPublish = YES;
    // kept until the bar has it, a launch that missed the bar once left the previous app's menus up
    pdMenuPendingActivation = (uint32_t)[window windowNumber];
    if (pdMenuNeedsPublish)
        [self _publishMainMenu];
    [self _pdSendPendingActivation];
}

- (void)_pdSendPendingActivation
{
    if (pdMenuPendingActivation == 0)
        return;
    if (![self _connectToMenuServer]) {
        // a session without a menu bar has no one to tell
        if (pdSessionHasMenuBar())
            [self _pdScheduleMenuRetry];
        else
            pdMenuPendingActivation = 0;
        return;
    }
    NS_DURING
        [(id<PDMenuServer>)pdMenuServerProxy
            activateClient:pdMenuClientName
                 forWindow:[NSNumber numberWithUnsignedLong:(unsigned long)pdMenuPendingActivation]];
        pdMenuPendingActivation = 0;
    NS_HANDLER
        [pdMenuServerProxy release];
        pdMenuServerProxy = nil;
        [self _pdScheduleMenuRetry];
    NS_ENDHANDLER
}

- (void)_pdScheduleMenuRetry
{
    pdMenuNeedsPublish = YES;
    if (!pdMenuRetryPending) {
        pdMenuRetryPending = YES;
        [self performSelector:@selector(_pdRetryPublishMainMenu) withObject:nil afterDelay:PD_MENU_SERVER_RETRY];
    }
}

// without a menu bar service the main menu is a strip inside each ordinary window
- (void)_pdSetInWindowMenus:(BOOL)on
{
#if defined(__EMSCRIPTEN__)
    // a browser page keeps the window as it is, the strip and its resize stall the page loop
    on = NO;
#endif
    PDSetInWindowMenusActive(on);
    for (NSWindow *window in [[_windows copy] autorelease])
        [window _pdSetMenuStrip:on && [window _pdWantsMenuStrip]];
}

- (void)_publishMainMenu
{
    if (pdIsMenuAgent())
        return;
    if (_mainMenu == nil) {
        if (!pdMenuLoggedWaitingForMenu) {
            NSLog(@"NSApplication: waiting for a main menu to publish");
            pdMenuLoggedWaitingForMenu = YES;
        }
        return;
    }
    if (![self _connectToMenuServer]) {
        // with a menu bar in the session the app waits for it, only a session without one gets the strip
        if (pdSessionHasMenuBar()) {
            CFAbsoluteTime now = CFAbsoluteTimeGetCurrent();

            // a stuck menu bar shows in the log, once at the start and every 10 s after
            pdMenuRetryCount++;
            if (pdMenuRetryCount == 1 || now - pdMenuRetryLogged >= 10) {
                NSLog(@"NSApplication: %@ retrying the menu bar server, attempt %u", [[NSProcessInfo processInfo] processName], pdMenuRetryCount);
                pdMenuRetryLogged = now;
            }
            // a process with no window on screen or no menu of its own, a GPU helper say, waits for one to activate
            // the run loop stops asking too, a window taking focus asks again
            // a window that took focus meanwhile keeps it asking
            if (pdMenuPendingActivation == 0 &&
                ([self activationPolicy] != NSApplicationActivationPolicyRegular || ![self _pdHasVisibleWindow])) {
                pdMenuNeedsPublish = NO;
                return;
            }
            [self _pdScheduleMenuRetry];
            return;
        }
        if (!pdMenuLoggedWaitingForServer) {
            NSLog(@"NSApplication: waiting for the menu bar server");
            pdMenuLoggedWaitingForServer = YES;
        }
        [self _pdSetInWindowMenus:YES];
        return;
    }
    [self _pdSetInWindowMenus:NO];
    pdMenuRetryCount = 0;

    NSDictionary *menuData = pdSerializeMenu(_mainMenu);
    BOOL published = NO;

    // as on macOS the first menu is shown under the application's name whatever its title, Qt titles it "Apple"
    NSArray *topItems = [menuData objectForKey:@"items"];
    if ([topItems count] > 0) {
        NSString *name = pdApplicationName();
        NSMutableArray *items = [[topItems mutableCopy] autorelease];
        NSMutableDictionary *first = [[[items objectAtIndex:0] mutableCopy] autorelease];

        [first setObject:name forKey:@"title"];
        [items replaceObjectAtIndex:0 withObject:first];
        menuData = [NSDictionary dictionaryWithObjectsAndKeys:[menuData objectForKey:@"title"], @"title", items, @"items", nil];
    }

    if (pdMenuLastPublished != nil && [_windows count] == pdMenuLastWindowCount && [menuData isEqual:pdMenuLastPublished]) {
        pdMenuNeedsPublish = NO;
        return;
    }

    NS_DURING
        for (NSWindow *window in _windows) {
            if (![window isKindOfClass:[NSPanel class]] && [window windowNumber] != 0) {
                [(id<PDMenuServer>)pdMenuServerProxy
                    updateMenuForWindow:[NSNumber numberWithUnsignedLong:
                                         (unsigned long)(uint32_t)[window windowNumber]]
                                 menuData:menuData
                               clientName:pdMenuClientName];
                published = YES;
            }
        }
    NS_HANDLER
        [pdMenuServerProxy release];
        pdMenuServerProxy = nil;
        pdMenuLoggedWaitingForServer = NO;
    NS_ENDHANDLER

    if (published) {
        NSLog(@"NSApplication: published %lu menu items for %lu windows to the menu bar",
              (unsigned long)[_mainMenu numberOfItems],
              (unsigned long)[_windows count]);

        [pdMenuLastPublished release];
        pdMenuLastPublished = [menuData copy];
        pdMenuLastWindowCount = [_windows count];
        pdMenuNeedsPublish = NO;
        [self _pdSendPendingActivation];
    }
}

// CPSSetProcessName was called with the menu bar already up
- (void)_pdProcessNameChanged {
    if ([_mainMenu numberOfItems] > 0)
        [[_mainMenu itemAtIndex:0] setTitle:pdApplicationName()];
    pdMenuNeedsPublish = YES;
}

// an item title, state or enabled flag changed, the menu bar gets the menu again
-(void)_pdMenuItemChanged {
    pdMenuNeedsPublish = YES;
}

// changes to status items come in bursts, an image then a menu, so they go out together
- (void)_pdStatusItemsChanged
{
    pdHasStatusItems = YES;
    if (pdStatusPublishPending)
        return;
    pdStatusPublishPending = YES;
    [self performSelector:@selector(_pdPublishStatusItems) withObject:nil afterDelay:0];
}

static void pdRunOnMain(void (^work)(void));

static NSDictionary *pdSerializeStatusItem(NSStatusItem *item)
{
    NSMutableDictionary *d = [NSMutableDictionary dictionary];
    NSString *title = [item title];
    NSImage *image = [item image];

    if ([title length] == 0)
        title = [[item attributedTitle] string];
    [d setObject:[NSNumber numberWithUnsignedInt:[item _pdHandle]] forKey:@"id"];
    if ([title length] > 0)
        [d setObject:title forKey:@"title"];
    if (image != nil) {
        NSData *tiff = [image TIFFRepresentation];

        if (tiff != nil) {
            [d setObject:tiff forKey:@"image"];
            [d setObject:NSStringFromSize([image size]) forKey:@"imageSize"];
            [d setObject:[NSNumber numberWithBool:[image isTemplate]] forKey:@"template"];
        }
    }
    if ([[item toolTip] length] > 0)
        [d setObject:[item toolTip] forKey:@"toolTip"];
    [d setObject:[NSNumber numberWithBool:[item isEnabled]] forKey:@"enabled"];
    [d setObject:[NSNumber numberWithBool:[item isVisible]] forKey:@"visible"];
    [d setObject:[NSNumber numberWithDouble:[item length]] forKey:@"length"];
    if ([item menu] != nil)
        [d setObject:pdSerializeMenu([item menu]) forKey:@"menu"];
    return d;
}

- (void)_pdPublishStatusItems
{
    NSMutableArray *items = [NSMutableArray array];

    pdStatusPublishPending = NO;
    if (![self _connectToMenuServer]) {
        // the bar is starting, try again shortly, a session without one has nowhere to show them
        if (pdSessionHasMenuBar()) {
            pdStatusPublishPending = YES;
            [self performSelector:@selector(_pdPublishStatusItems) withObject:nil afterDelay:PD_MENU_SERVER_RETRY];
        }
        return;
    }
    for (NSStatusItem *item in [[NSStatusBar systemStatusBar] _pdStatusItems])
        [items addObject:pdSerializeStatusItem(item)];
    NS_DURING
        [(id<PDMenuServer>)pdMenuServerProxy updateStatusItems:items clientName:pdMenuClientName];
    NS_HANDLER
        [pdMenuServerProxy release];
        pdMenuServerProxy = nil;
    NS_ENDHANDLER
}

static NSStatusItem *pdStatusItemWithId(NSNumber *itemId)
{
    for (NSStatusItem *item in [[NSStatusBar systemStatusBar] _pdStatusItems])
        if ([item _pdHandle] == [itemId unsignedIntValue])
            return item;
    return nil;
}

- (oneway void)activateStatusItem:(NSNumber *)itemId menuPath:(NSArray *)indexPath
{
    pdRunOnMain(^{ [self _pdActivateStatusItem:itemId menuPath:indexPath]; });
}

- (void)_pdActivateStatusItem:(NSNumber *)itemId menuPath:(NSArray *)indexPath
{
    NSStatusItem *status = pdStatusItemWithId(itemId);
    NSMenu *menu = [status menu];
    NSMenuItem *item = nil;

    if (status == nil)
        return;
    // a click on an item without a menu, its sender is the button as on macOS
    if ([indexPath count] == 0) {
        if ([status action] != NULL)
            [self sendAction:[status action] to:[status target] from:[status button]];
        return;
    }
    for (NSNumber *indexNumber in indexPath) {
        NSInteger index = [indexNumber integerValue];

        if (menu == nil || index < 0 || index >= [menu numberOfItems])
            return;
        item = [menu itemAtIndex:index];
        menu = [item submenu];
    }
    if (item != nil && [item action] != NULL)
        [self sendAction:[item action] to:[item target] from:item];
}

- (id)_pdMenuForStatusItem:(NSNumber *)itemId
{
    NSMenu *menu = [pdStatusItemWithId(itemId) menu];
    id delegate = [menu delegate];

    if (menu == nil)
        return nil;
    if ([delegate respondsToSelector:@selector(menuNeedsUpdate:)])
        [delegate menuNeedsUpdate:menu];
    [menu update];
    return pdSerializeMenu(menu);
}

- (bycopy id)menuForStatusItem:(NSNumber *)itemId
{
    __block id menu = nil;

    if (pthread_main_np())
        return [self _pdMenuForStatusItem:itemId];
    dispatch_sync(dispatch_get_main_queue(), ^{ menu = [[self _pdMenuForStatusItem:itemId] retain]; });
    return [menu autorelease];
}

- (BOOL)_pdHasVisibleWindow
{
    for (NSWindow *window in _windows)
        if ([window isVisible])
            return YES;
    return NO;
}

- (void)_pdRetryPublishMainMenu
{
    pdMenuRetryPending = NO;
    pdMenuNeedsPublish = YES;
    [self _publishMainMenu];
    // the menus first, so the bar has them when the window becomes the active one
    [self _pdSendPendingActivation];
}

// the old connection points at a menu bar that is gone, the key window app is the active one
- (void)_menuServerStarted:(NSNotification *)note
{
    NSWindow *key = [self keyWindow];

    [pdMenuServerProxy release];
    pdMenuServerProxy = nil;
    pdMenuNeedsPublish = YES;
    [pdMenuLastPublished release];
    pdMenuLastPublished = nil;
    [self _publishMainMenu];
    if (key != nil)
        [self _menuBarActivateWindow:key];
    if (pdHasStatusItems)
        [self _pdStatusItemsChanged];
}

// distributed objects requests arrive on the connection's own queue, AppKit state lives on the main thread
static void pdRunOnMain(void (^work)(void))
{
    if (pthread_main_np())
        work();
    else
        dispatch_async(dispatch_get_main_queue(), work);
}

- (oneway void)requestMenuUpdateForWindow:(NSNumber *)windowId
{
    (void)windowId;
    pdRunOnMain(^{
        pdMenuNeedsPublish = YES;
        [self _publishMainMenu];
    });
}

- (oneway void)activateApplicationFromDock
{
    pdRunOnMain(^{ [self _reopen]; });
}

// a window the Dock brings back: not a panel, Finder's desktop below the others or a menu above them
static BOOL pdIsAppWindow(NSWindow *window)
{
    return ![window isKindOfClass:[NSPanel class]] && [window windowNumber] != 0 &&
           [window level] >= NSNormalWindowLevel && [window level] < NSMainMenuWindowLevel;
}

- (void)_raiseWindow:(NSWindow *)window
{
    [window orderFront:nil];
    if (!_windowServerActivateWindow((int)[window windowNumber]))
        NSLog(@"NSApplication: the compositor cannot bring window %ld forward", (long)[window windowNumber]);
}

// every window comes forward in the order it has in the app, the last used one that is not a panel ends up in front
// with the keyboard. Floating panels follow their app's windows in the compositor
- (BOOL)_raiseVisibleWindows
{
    NSWindow *front = nil, *last = nil;

    for (NSNumber *number in [[[_orderedWindows copy] autorelease] reverseObjectEnumerator]) {
        NSWindow *window = [self windowWithWindowNumber:[number integerValue]];
        BOOL panel = [window isKindOfClass:[NSPanel class]] && [window level] == NSNormalWindowLevel;

        if (![window isVisible] || (!panel && !pdIsAppWindow(window)))
            continue;
        [self _raiseWindow:window];
        last = window;
        if (!panel)
            front = window;
    }
    if (front != last && front != nil)
        [self _raiseWindow:front];
    return front != nil;
}

- (BOOL)_restoreLastMiniaturizedWindow
{
    NSWindow *last = nil;

    for (NSWindow *window in _windows)
        if (pdIsAppWindow(window) && [window isMiniaturized] && [window _miniaturizeCount] >= [last _miniaturizeCount])
            last = window;
    [last deminiaturize:nil];
    if (last != nil)
        [self _raiseWindow:last];
    return last != nil;
}

- (bycopy id)validateMenuStateForWindow:(NSNumber *)windowId
{
    __block id menu = nil;

    (void)windowId;
    if (pthread_main_np())
        return pdSerializeMenu(_mainMenu);
    dispatch_sync(dispatch_get_main_queue(), ^{ menu = [pdSerializeMenu(_mainMenu) retain]; });
    return [menu autorelease];
}

- (oneway void)activateMenuItemAtPath:(NSArray *)indexPath
                            forWindow:(NSNumber *)windowId
{
    pdRunOnMain(^{ [self _activateMenuItemAtPath:indexPath forWindow:windowId]; });
}

- (void)_activateMenuItemAtPath:(NSArray *)indexPath forWindow:(NSNumber *)windowId
{
    NSMenu *menu = _mainMenu;
    NSMenuItem *item = nil;

    /* Indices address the menu as published, which is now the menu as it
     * really is: the Mac-style grouping happens in the menu bar. */
    for (NSNumber *indexNumber in indexPath) {
        NSInteger index = [indexNumber integerValue];

        if (menu == nil || index < 0 || index >= [menu numberOfItems]) {
            return;
        }
        item = [menu itemAtIndex:index];
        menu = [item submenu];
    }
    if (item == nil || [item action] == NULL)
        return;
    // the menu bar holds keyboard focus while it is used, so this app has no key window and a
    // nil-targeted action would go nowhere, it starts from the window the menu was published for
    if ([item target] == nil && [self keyWindow] == nil) {
        NSWindow *window = [self windowWithWindowNumber:[windowId integerValue]];
        NSResponder *first = [window firstResponder];

        if (first != nil && [first tryToPerform:[item action] with:item])
            return;
    }
    [self sendAction:[item action] to:[item target] from:item];
}

/* Make a copy of the menus with nil delegates and targets before
 * sending the menu tree to WindowServer. Otherwise it may reject
 * the menus because of unknown classes.
 * This function is recursive.
 */

// The menu bar gets plain menus with what it draws. Copying an app's own subclasses is not safe: their -dealloc may
// rely on state that only the app's initializer sets up, as in GTK
static NSMenu *_plainMenu(NSMenu *menu) {
    NSMenu *plain = [[[NSMenu alloc] initWithTitle:[menu title]] autorelease];

    [plain setAutoenablesItems:[menu autoenablesItems]];
    [plain setValue:[menu valueForKey:@"name"] forKey:@"name"];
    for(NSMenuItem *item in [menu itemArray]) {
        if([item isSeparatorItem]) {
            [plain addItem:[NSMenuItem separatorItem]];
            continue;
        }
        NSMenuItem *copy = [[NSMenuItem alloc] initWithTitle:[item title] action:[item action] keyEquivalent:[item keyEquivalent]];

        [copy setKeyEquivalentModifierMask:[item keyEquivalentModifierMask]];
        [copy setImage:[item image]];
        [copy setHidden:[item isHidden]];
        if([item hasSubmenu])
            [copy setSubmenu:_plainMenu([item submenu])];
        [plain addItem:copy];
        [copy release];
    }
    return plain;
}

-(void)sendMenusToWindowServer {
    if(_mainMenu == nil)
        return;

    NSMenu *menuCopy = [_plainMenu(_mainMenu) retain];
    _numberMenuCopy(menuCopy, 1);

    NSDictionary *dict = [NSDictionary
        dictionaryWithObjects:@[menuCopy]
        forKeys:@[@"MainMenu"]];

    NSData *d = nil;
    NS_DURING
        d = [NSKeyedArchiver archivedDataWithRootObject:dict];
    NS_HANDLER
        /* Menu transport is optional until keyed archiving is available. */
        NSLog(@"Unable to serialize the application menu: %@", localException);
    NS_ENDHANDLER

    if(d == nil) {
        [menuCopy release];
        return;
    }

    if(_wsSvcPort == MACH_PORT_NULL) {
        /* The window server runs in this process; there is no menu transport
         * and nothing to render a menu bar yet. */
        [menuCopy release];
        return;
    }

    Message msg = {0};
    msg.header.msgh_remote_port = _wsSvcPort;
    msg.header.msgh_bits = MACH_MSGH_BITS_SET(MACH_MSG_TYPE_COPY_SEND, 0, 0, 0);
    msg.header.msgh_id = MSG_ID_INLINE;
    msg.header.msgh_size = sizeof(msg);
    msg.code = CODE_MENU_FOR_APP;
    msg.pid = getpid();
    strncpy(msg.bundleID, [bundleID UTF8String], sizeof(msg.bundleID));
    NSInteger len = MIN([d length], sizeof(msg.data));
    memcpy(msg.data, [d bytes], len);
    msg.len = len;

    if(mach_msg((mach_msg_header_t *)&msg, MACH_SEND_MSG|MACH_SEND_TIMEOUT, sizeof(msg), 0, MACH_PORT_NULL,
            1000 /* ms timeout */, MACH_PORT_NULL) != MACH_MSG_SUCCESS)
        NSLog(@"Failed to send menus to WS");

    [menuCopy release];
}

- (void)addRecentItem:(NSURL *)url {
    /* The window server runs in this process, so there is no service port and
     * nothing consumes menus or status items yet. Skip rather than fail a send
     * to MACH_PORT_NULL on every call. */
    if(_wsSvcPort == MACH_PORT_NULL)
        return;

    Message msg = {0};
    msg.header.msgh_remote_port = _wsSvcPort;
    msg.header.msgh_bits = MACH_MSGH_BITS_SET(MACH_MSG_TYPE_COPY_SEND, 0, 0, 0);
    msg.header.msgh_id = MSG_ID_INLINE;
    msg.header.msgh_size = sizeof(msg);
    msg.code = CODE_ADD_RECENT_ITEM;
    strncpy(msg.data, [[url absoluteString] UTF8String], sizeof(msg.data));
    msg.len = strlen(msg.data);

    if(mach_msg((mach_msg_header_t *)&msg, MACH_SEND_MSG|MACH_SEND_TIMEOUT,
        sizeof(msg), 0, MACH_PORT_NULL,
        1000 /* ms timeout */, MACH_PORT_NULL) != MACH_MSG_SUCCESS)
        NSLog(@"Failed to send recent item to WS");
}

- (void)_addStatusItem:(NSStatusItem *)item {
    /* The window server runs in this process, so there is no service port and
     * nothing consumes menus or status items yet. Skip rather than fail a send
     * to MACH_PORT_NULL on every call. */
    if(_wsSvcPort == MACH_PORT_NULL)
        return;

    Message msg = {0};
    msg.header.msgh_remote_port = _wsSvcPort;
    msg.header.msgh_bits = MACH_MSGH_BITS_SET(MACH_MSG_TYPE_COPY_SEND, 0, 0, 0);
    msg.header.msgh_id = MSG_ID_INLINE;
    msg.header.msgh_size = sizeof(msg);
    msg.code = CODE_ADD_STATUS_ITEM;

    NSNumber *pid = [NSNumber numberWithUnsignedInt:getpid()];
    NSDictionary *dict = [NSDictionary
        dictionaryWithObjects:@[item,pid]
        forKeys:@[@"StatusItem",@"ProcessID"]];
    NSData *d = [NSKeyedArchiver archivedDataWithRootObject:dict];
    NSObject *o = nil;
    @try {
    o = [NSKeyedUnarchiver unarchiveObjectWithData:d];
    }
    @catch(NSException *localException) {
    NSLog(@"%@",localException);
    }

    if([d length] > sizeof(msg.data)) {
    NSLog(@"Failed to send NSStatusItem to WS: overflow");
    return;
    }

    memcpy(msg.data, [d bytes], [d length]);
    msg.len = [d length];
    [dict release];

    if(mach_msg((mach_msg_header_t *)&msg, MACH_SEND_MSG|MACH_SEND_TIMEOUT,
        sizeof(msg), 0, MACH_PORT_NULL,
        2000 /* ms timeout */, MACH_PORT_NULL) != MACH_MSG_SUCCESS)
        NSLog(@"Failed to send NSStatusItem to WS");
}

-(void)setMenu:(NSMenu *)menu {
   [self setMainMenu:menu];
}

-(void)setApplicationIconImage:(NSImage *)image {
   image=[image retain];
   [_applicationIconImage release];
   _applicationIconImage=image;

    [image setName: @"NSApplicationIcon"];
}

-(void)setWindowsMenu:(NSMenu *)menu {
   [_windowsMenu autorelease];
   _windowsMenu=[menu retain];
    [self sendMenusToWindowServer];
}

// private on macOS but called by GLFW and SDL, the app menu is the one named NSAppleMenu
-(void)setAppleMenu:(NSMenu *)menu {
   [menu setValue:@"NSAppleMenu" forKey:@"name"];
}


-(void)addWindowsItem:(NSWindow *)window title:(NSString *)title filename:(BOOL)isFilename {
    NSMenuItem *item;

    if ([[self windowsMenu] indexOfItemWithTarget:window andAction:@selector(makeKeyAndOrderFront:)] != -1)
        return;

    if (isFilename)
        title = [NSString stringWithFormat:@"%@  --  %@", [title lastPathComponent],[title stringByDeletingLastPathComponent]];

    item = [[[NSMenuItem alloc] initWithTitle:title action:@selector(makeKeyAndOrderFront:) keyEquivalent:@""] autorelease];
    [item setTarget:window];

    [[self windowsMenu] addItem:item];
    [self sendMenusToWindowServer];
}

-(void)changeWindowsItem:(NSWindow *)window title:(NSString *)title filename:(BOOL)isFilename {

    if ([title length] == 0) {
    // Windows with no name aren't in the Windows menu
        [self removeWindowsItem:window];
    } else {
        NSInteger itemIndex = [[self windowsMenu] indexOfItemWithTarget:window andAction:@selector(makeKeyAndOrderFront:)];

        if (itemIndex != -1) {
            NSMenuItem *item = [[self windowsMenu] itemAtIndex:itemIndex];

            if (isFilename)
                title = [NSString stringWithFormat:@"%@  --  %@",[title lastPathComponent], [title stringByDeletingLastPathComponent]];

            [item setTitle:title];
            [[self windowsMenu] itemChanged:item];
        }
        else
            [self addWindowsItem:window title:title filename:isFilename];
    }
    [self sendMenusToWindowServer];
}

-(void)removeWindowsItem:(NSWindow *)window {
    NSInteger itemIndex = [[self windowsMenu] indexOfItemWithTarget:window andAction:@selector(makeKeyAndOrderFront:)];

    if (itemIndex != -1) {
        [[self windowsMenu] removeItemAtIndex:itemIndex];

        if ([[[[self windowsMenu] itemArray] lastObject] isSeparatorItem]){
            [[self windowsMenu] removeItem:[[[self windowsMenu] itemArray] lastObject]];
          }
    }
    [self sendMenusToWindowServer];
}

-(void)updateWindowsItem:(NSWindow *)window {
   NSMenu *menu=[self windowsMenu];
   NSInteger     itemIndex=[[self windowsMenu] indexOfItemWithTarget:window andAction:@selector(makeKeyAndOrderFront:)];

   if(itemIndex!=-1){
    NSMenuItem *item=[menu itemAtIndex:itemIndex];

   }
    [self sendMenusToWindowServer];
}

// an address of another scheme than file, a path is none
static NSURL *PDAddressFromItem(NSString *item) {
   NSURL *url=[item hasPrefix:@"/"]?nil:[NSURL URLWithString:item];

   return ([[url scheme] length]>1 && ![url isFileURL])?url:nil;
}

// can this app take the items while it runs, the way documented for a Mac: an event handler or a delegate method
-(BOOL)_takesItems:(NSArray *)items {
   NSAppleEventManager *events=[NSAppleEventManager sharedAppleEventManager];
   BOOL urls=[_delegate respondsToSelector:@selector(application:openURLs:)];
   BOOL files=urls || [events _handlesEventClass:kCoreEventClass andEventID:kAEOpenDocuments] ||
    [_delegate respondsToSelector:@selector(application:openFiles:)] || [_delegate respondsToSelector:@selector(application:openFile:)];

   // the document controller opens files for an app that names a document class, other types are only a list
   for(NSDictionary *type in [[[NSBundle mainBundle] infoDictionary] objectForKey:@"CFBundleDocumentTypes"])
    files=files || [[type objectForKey:@"NSDocumentClass"] length]>0;

   urls=urls || [events _handlesEventClass:kInternetEventClass andEventID:kAEGetURL];
   for(NSString *item in items)
    if(!(PDAddressFromItem(item)!=nil?urls:files))
     return NO;
   return [items count]>0;
}

// addresses go to the app's own handler for the event if it has set one, otherwise to application:openURLs:
-(BOOL)_openAddresses:(NSArray *)urls {
   NSAppleEventManager *events=[NSAppleEventManager sharedAppleEventManager];

   if([urls count]==0)
    return NO;
   if([events _handlesEventClass:kInternetEventClass andEventID:kAEGetURL]){
    for(NSURL *url in urls){
     NSAppleEventDescriptor *event=[NSAppleEventDescriptor appleEventWithEventClass:kInternetEventClass eventID:kAEGetURL
      targetDescriptor:[NSAppleEventDescriptor currentProcessDescriptor] returnID:-1 transactionID:0];

     [event setParamDescriptor:[NSAppleEventDescriptor descriptorWithString:[url absoluteString]] forKeyword:keyDirectObject];
     [events dispatchAppleEvent:event withReply:[NSAppleEventDescriptor nullDescriptor]];
    }
    return YES;
   }
   if([_delegate respondsToSelector:@selector(application:openURLs:)]){
    [_delegate application:self openURLs:urls];
    return YES;
   }
   return NO;
}

// files and addresses another program opens with this one while it runs
-(void)_openItems:(NSArray *)items {
   NSAppleEventManager *events=[NSAppleEventManager sharedAppleEventManager];
   NSMutableArray *addresses=[NSMutableArray array],*files=[NSMutableArray array];

   for(NSString *item in items){
    NSURL *url=PDAddressFromItem(item);

    if(url!=nil)
     [addresses addObject:url];
    else
     [files addObject:item];
   }
   if(_isHidden)
    [self unhide:nil];
   [self activateIgnoringOtherApps:YES];
   [self _raiseVisibleWindows];
   [self _openAddresses:addresses];
   if([files count]==0)
    return;
   if([events _handlesEventClass:kCoreEventClass andEventID:kAEOpenDocuments]){
    NSAppleEventDescriptor *list=[NSAppleEventDescriptor listDescriptor];
    NSAppleEventDescriptor *event=[NSAppleEventDescriptor appleEventWithEventClass:kCoreEventClass eventID:kAEOpenDocuments
     targetDescriptor:[NSAppleEventDescriptor currentProcessDescriptor] returnID:-1 transactionID:0];

    for(NSString *file in files)
     [list insertDescriptor:[NSAppleEventDescriptor descriptorWithFileURL:[NSURL fileURLWithPath:file]] atIndex:0];
    [event setParamDescriptor:list forKeyword:keyDirectObject];
    [events dispatchAppleEvent:event withReply:[NSAppleEventDescriptor nullDescriptor]];
   } else if([_delegate respondsToSelector:@selector(application:openURLs:)]){
    NSMutableArray *urls=[NSMutableArray array];

    for(NSString *file in files)
     [urls addObject:[NSURL fileURLWithPath:file]];
    [_delegate application:self openURLs:urls];
   } else {
    [[NSUserDefaults standardUserDefaults] setObject:files forKey:@"NSOpen"];
    [self openFiles];
   }
}

// addresses among the arguments, kept out of the defaults since those can reach the disk
static NSArray *argumentAddresses;

-(BOOL)openFiles
{
   static BOOL launched;
   BOOL opened = NO;
   NSArray *started = launched ? nil : launchItems(), *arguments = launched ? nil : argumentAddresses;
   launched = YES;
   if ([started count] > 0) {
      // a delegate that takes none of it gets nothing, the log does not say what the address was
      if ([self _takesItems:started]) {
         [self _openItems:started];
         opened = YES;
      } else {
         NSLog(@"This app has no handler for the address it was started with, it was not opened");
      }
   }
   // an app without a delegate still has its document controller
   id nsOpen = [[NSUserDefaults standardUserDefaults] objectForKey:@"NSOpen"];
   NSArray *openFiles = nil;
   if ([nsOpen isKindOfClass:[NSString class]] && [nsOpen length]) {
      openFiles = [NSArray arrayWithObject:nsOpen];
   } else if ([nsOpen isKindOfClass:[NSArray class]]) {
      openFiles = nsOpen;
   }
   if ([arguments count] > 0)
      openFiles = [arguments arrayByAddingObjectsFromArray:openFiles ?: [NSArray array]];
   // the addresses the app was started with, one that no handler takes stays in the list as before
   NSMutableArray *addresses = [NSMutableArray array], *others = [NSMutableArray array];
   for (NSString *item in openFiles) {
      NSURL *url = PDAddressFromItem(item);
      [url != nil ? addresses : others addObject:url != nil ? (id)url : item];
   }
   if ([self _openAddresses:addresses]) {
      opened = YES;
      openFiles = others;
   }
   if(getenv("PD_LAUNCH_TRACE"))
      launchTrace("PD-LAUNCH open files %lu delegate %s openFile %d openFiles %d\n",(unsigned long)[openFiles count],object_getClassName(_delegate),
       [_delegate respondsToSelector:@selector(application:openFile:)],[_delegate respondsToSelector:@selector(application:openFiles:)]);
   if ([openFiles count] > 0) {
      // a delegate that takes a list gets it for one file too, application:openFile: is for those that only take one
      if ([openFiles count] == 1 && ![_delegate respondsToSelector: @selector(application:openFiles:)] &&
          [_delegate respondsToSelector: @selector(application:openFile:)]) {

         if([_delegate application: self openFile: [openFiles lastObject]]) {
            opened = YES;
         }
      } else {
         if ([_delegate respondsToSelector: @selector(application:openFiles:)]) {
            [_delegate application: self openFiles: openFiles];
            opened = YES;

         } else if ([_delegate respondsToSelector: @selector(application:openFile:)]) {
            for (NSString *aFile in openFiles) {
               opened |= [_delegate application: self openFile: aFile];
            }
         }
      }
      // files the delegate does not take go to the document controller, as on macOS
      if (!opened && [[[[NSBundle mainBundle] infoDictionary] objectForKey:@"CFBundleDocumentTypes"] count] > 0) {
         NSDocumentController *controller = [NSDocumentController sharedDocumentController];
         for (NSString *aFile in openFiles) {
            NSError *error = nil;
            id doc = [controller openDocumentWithContentsOfURL:[NSURL fileURLWithPath:aFile] display:YES error:&error];
            if(getenv("PD_LAUNCH_TRACE"))
               launchTrace("PD-LAUNCH document controller opened %s: %s\n",[aFile fileSystemRepresentation],doc ? object_getClassName(doc) : [[error description] UTF8String] ?: "nil");
            opened |= doc != nil;
         }
      }
   }
   [[NSUserDefaults standardUserDefaults] removeObjectForKey:@"NSOpen"];
   return opened;
}

// PD_LAUNCH_TRACE: how launch opens files, to stderr and to /tmp/pd-launch.log for apps that redirect stderr
static void launchTrace(const char *format,...){
   va_list args;
   FILE   *file=fopen("/tmp/pd-launch.log","a");

   va_start(args,format);
   if(file!=NULL){
    vfprintf(file,format,args);
    fclose(file);
   }
   va_end(args);
   va_start(args,format);
   vfprintf(stderr,format,args);
   va_end(args);
}

// PD_VIEW_DUMP=1: every window view tree on stderr, PD_VIEW_DELAY (25) seconds after launch and 35 s later
static void dumpLayerTree(CALayer *layer,int depth){
   if(layer==nil)
    return;
   CGRect f=[layer frame];

   fprintf(stderr,"PD-VIEWS %*s layer %s frame %g,%g %gx%g hidden %d sublayers %lu\n",depth*2,"",object_getClassName(layer),f.origin.x,f.origin.y,f.size.width,f.size.height,
    [layer isHidden],(unsigned long)[[layer sublayers] count]);
   for(CALayer *sub in [layer sublayers])
    dumpLayerTree(sub,depth+1);
}

static void dumpViewTree(NSView *view,int depth){
   NSRect f=[view frame];

   fprintf(stderr,"PD-VIEWS %*s%s frame %g,%g %gx%g hidden %d subviews %lu constraints %lu needsDisplay %d\n",depth*2,"",object_getClassName(view),
    f.origin.x,f.origin.y,f.size.width,f.size.height,[view isHidden],(unsigned long)[[view subviews] count],
    (unsigned long)[[view constraints] count],[view needsDisplay]);
   if([view isKindOfClass:[NSTextView class]]){
    NSTextView *text=(NSTextView *)view;
    NSLayoutManager *layout=[text layoutManager];

    fprintf(stderr,"PD-VIEWS %*s  storage %p length %lu layout manager %p glyphs %lu container %gx%g\n",depth*2,"",[text textStorage],
     (unsigned long)[[text textStorage] length],layout,(unsigned long)[layout numberOfGlyphs],[[text textContainer] containerSize].width,[[text textContainer] containerSize].height);
    NSTextStorage *storage=[text textStorage];
    NSUInteger at=0;
    while(at<[storage length]){
     NSRange run;
     NSDictionary *attributes=[storage attributesAtIndex:at effectiveRange:&run];
     fprintf(stderr,"PD-VIEWS %*s  run %lu+%lu font %s %g %p keys %s\n",depth*2,"",(unsigned long)run.location,(unsigned long)run.length,
      [[[attributes objectForKey:NSFontAttributeName] fontName] UTF8String],[[attributes objectForKey:NSFontAttributeName] pointSize],
      [attributes objectForKey:NSFontAttributeName],[[[attributes allKeys] componentsJoinedByString:@","] UTF8String]);
     at=NSMaxRange(run);
    }
   }
   dumpLayerTree([view layer],depth+1);
   if(getenv("PD_VIEW_DUMP")[0]>='2')
    for(NSLayoutConstraint *c in [view constraints])
     fprintf(stderr,"PD-VIEWS %*s  constraint %s.%d %d %s.%d x%g +%g prio %g active %d\n",depth*2,"",c.firstItem?object_getClassName(c.firstItem):"-",(int)c.firstAttribute,
      (int)c.relation,c.secondItem?object_getClassName(c.secondItem):"-",(int)c.secondAttribute,c.multiplier,c.constant,c.priority,c.isActive);
   for(NSView *sub in [view subviews])
    dumpViewTree(sub,depth+1);
}

-(void)_pdDumpViews {
   static int calls;

   for(NSWindow *window in [self windows]){
    NSRect f=[window frame];

    fprintf(stderr,"PD-VIEWS window %s %s visible %d frame %g,%g %gx%g level %d\n",object_getClassName(window),[[window title] UTF8String],[window isVisible],
     f.origin.x,f.origin.y,f.size.width,f.size.height,(int)[window level]);
    if([window isVisible])
     dumpViewTree([window contentView],1);
   }
   // PD_VIEW_DUMP=3 also hides the windows of a document-less editor, to see what sits behind them
   if(calls==1 && getenv("PD_VIEW_DUMP")[0]=='3')
    for(NSWindow *window in [[[self windows] copy] autorelease])
     if([window isVisible] && [[window title] rangeOfString:@"no documents"].length>0)
      [window orderOut:nil];
   if(++calls<2)
    [self performSelector:@selector(_pdDumpViews) withObject:nil afterDelay:35.0];
}

-(void)finishLaunching {
   NSAutoreleasePool *pool=[NSAutoreleasePool new];
   BOOL               needsUntitled=YES;

   [self _listenForOtherApplications];
   if(getenv("PD_VIEW_DUMP"))
    [self performSelector:@selector(_pdDumpViews) withObject:nil afterDelay:getenv("PD_VIEW_DELAY")?atof(getenv("PD_VIEW_DELAY")):25.0];

   // a menu bar that restarts starts empty, so publish to it again
   [[NSDistributedNotificationCenter defaultCenter] addObserver:self selector:@selector(_menuServerStarted:)
                                                           name:PDMenuServerStartedNotification object:nil];

   NS_DURING
    [[NSNotificationCenter defaultCenter] postNotificationName: NSApplicationWillFinishLaunchingNotification object:self];
   NS_HANDLER
    [self reportException:localException];
   NS_ENDHANDLER

    // Load the application icon if we have one
    NSString* iconName = [[[NSBundle mainBundle] infoDictionary]
                          objectForKey:@"CFBundleIconFile"];
    if (iconName) {
        iconName = [iconName stringByAppendingPathExtension: @"icns"];
        NSImage* image = [NSImage imageNamed: iconName];
        [self setApplicationIconImage: image];
    }

    /* If there are no menus loaded (e.g. we have no nib), make sure we at least have
     * the application menu
     */
    if([self mainMenu] == nil)
        [self setMenu:[NSMenu new]];

// Give us a first event
   [NSTimer scheduledTimerWithTimeInterval:0.1 target:nil
     selector:NULL userInfo:nil repeats:NO];

   [self _closeSplashImage];

   NSDocumentController *controller = nil;
   id types=[[[NSBundle mainBundle]
         infoDictionary]
        objectForKey:@"CFBundleDocumentTypes"];
   if([types count] > 0)
       controller = [NSDocumentController sharedDocumentController];

   if ([self openFiles]) {
      needsUntitled = NO;
   }
   if(getenv("PD_LAUNCH_TRACE"))
    launchTrace("PD-LAUNCH launch needsUntitled %d\n",needsUntitled);

   if(needsUntitled)
    [self _openUntitledFile:controller];

   NS_DURING
    [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationDidFinishLaunchingNotification object:self];
   NS_HANDLER
    [self reportException:localException];
   NS_ENDHANDLER

   [pool release];
}

// what launch and a reopen with no windows do: ask the delegate, then fall back to a new document
-(void)_openUntitledFile:(NSDocumentController *)controller {
   BOOL needsUntitled=YES;

   if(getenv("PD_LAUNCH_TRACE"))
    launchTrace("PD-LAUNCH untitled file asked, delegate %s\n",object_getClassName(_delegate));
   if(needsUntitled && _delegate &&
      [_delegate respondsToSelector: @selector(applicationShouldOpenUntitledFile:)]) {
       needsUntitled = [_delegate applicationShouldOpenUntitledFile: self];
       if(getenv("PD_LAUNCH_TRACE"))
        launchTrace("PD-LAUNCH applicationShouldOpenUntitledFile %d\n",needsUntitled);
   }

   if(needsUntitled && _delegate && [_delegate respondsToSelector: @selector(applicationOpenUntitledFile:)]) {
     needsUntitled = ![_delegate applicationOpenUntitledFile: self];
     if(getenv("PD_LAUNCH_TRACE"))
      launchTrace("PD-LAUNCH applicationOpenUntitledFile opened %d\n",!needsUntitled);
   }

   if(needsUntitled && controller && ![controller documentClassForType:[controller defaultType]]) {
       if(getenv("PD_LAUNCH_TRACE"))
        launchTrace("PD-LAUNCH no document class for default type %s (controller %s)\n",[[controller defaultType] UTF8String] ?: "nil",object_getClassName(controller));
       needsUntitled = NO;
   }

   if(needsUntitled && controller) {
       [controller _updateRecentDocumentsMenu];
       [controller newDocument: self];
       if(getenv("PD_LAUNCH_TRACE"))
        launchTrace("PD-LAUNCH untitled: %lu documents, first %s with %lu window controllers\n",(unsigned long)[[controller documents] count],
         [[controller documents] count] ? object_getClassName([[controller documents] objectAtIndex:0]) : "none",
         [[controller documents] count] ? (unsigned long)[[[[controller documents] objectAtIndex:0] windowControllers] count] : 0UL);
   }
}

-(void)_checkForReleasedWindows {
   NSInteger  count=[_windows count];

   while(--count>=0){
    NSWindow *check=[_windows objectAtIndex:count];

    if([check retainCount]==1){

        // Use the setters here - give a chance to the observer to notice something happened
        if(check==_keyWindow) {
            [self _setKeyWindow:nil];
        }

        if(check==_mainWindow) {
            [self _setMainWindow:nil];
        }

     // held until the array is done with it, its dealloc removes it from _windows again
     [check retain];
     [_windows removeObjectAtIndex:count];
     [check release];
     count=MIN(count,(int)[_windows count]);
   }
}
}

-(void)_checkForTerminate {
   NSInteger  count=[_windows count];

   // as on macOS an app outlives its last window unless its delegate asks otherwise
   if(![_delegate respondsToSelector:@selector(applicationShouldTerminateAfterLastWindowClosed:)])
    return;

   while(--count>=0){
    NSWindow *check=[_windows objectAtIndex:count];

    if(![check isKindOfClass:[NSPanel class]] && [check isVisible]){
     return;
    }
   }

   if(![_delegate applicationShouldTerminateAfterLastWindowClosed:self])
    return;
   [self terminate:self];
}

-(void)_checkForAppActivation {
    if([self isActive])
        [_windows makeObjectsPerformSelector:@selector(_showForActivation)];
    else
        [_windows makeObjectsPerformSelector:@selector(_hideForDeactivation)];
}

#if defined(__EMSCRIPTEN__)
// a page cannot wait for events: the browser calls this once a frame, and it takes what is there
-(void)_webTick {
    NSAutoreleasePool *pool = [NSAutoreleasePool new];
    NSEvent *event;

    while((event = [self nextEventMatchingMask:NSAnyEventMask untilDate:[NSDate distantPast]
                                        inMode:NSDefaultRunLoopMode dequeue:YES]) != nil) {
        NS_DURING
         [self sendEvent:event];
        NS_HANDLER
         [self reportException:localException];
        NS_ENDHANDLER
    }
    [self _checkForReleasedWindows];
    [self _checkForTerminate];
    [pool release];
    if(!_isRunning)
        emscripten_cancel_main_loop();
}
#endif

-(void)run {

  static BOOL didlaunch = NO;
  NSAutoreleasePool *pool;

  _isRunning=YES;

  if (!didlaunch) {
    didlaunch = YES;
    NS_DURING
     [self finishLaunching];
    NS_HANDLER
     [self reportException:localException];
    NS_ENDHANDLER
  }

#if defined(__EMSCRIPTEN__)
  // never returns: the browser's frame loop drives -_webTick from here on
  emscripten_set_main_loop_arg(_NSApplicationWebTick, self, 0, 1);
  return;
#endif
   do {
    // There is another pool inside nextEventMatchingMask. Do we really need this one?
    pool = [NSAutoreleasePool new];
    NSEvent           *event;

    event=[self nextEventMatchingMask:NSAnyEventMask untilDate:[NSDate distantFuture] inMode:NSDefaultRunLoopMode dequeue:YES];

    NS_DURING
     [self sendEvent:event];

    NS_HANDLER
     [self reportException:localException];
    NS_ENDHANDLER

    [self _checkForReleasedWindows];
    [self _checkForTerminate];

    [pool release];
   }while(_isRunning);
}

-(BOOL)_performKeyEquivalent:(NSEvent *)event {
    if (event.charactersIgnoringModifiers.length > 0) {
    /* order is important here, views may want to handle the event before menu*/

        if([[self keyWindow] performKeyEquivalent:event])
            return YES;
        if([[self mainWindow] performKeyEquivalent:event])
            return YES;
        if([[self mainMenu] performKeyEquivalent:event])
            return YES;
    }
// documentation says to send it to all windows
   return NO;
}

-(void)sendEvent:(NSEvent *)event {
    if(event == nil)
        return;

   // PD_EVENT_TRACE=1: what reaches the application and which window it resolves to
   if(getenv("PD_EVENT_TRACE") && [event type]!=NSMouseMoved && [event type]!=NSAppKitDefined && [event type]!=NSPeriodic)
    fprintf(stderr,"PD-APPEVENT type %d windowNumber %ld window %s %p class %s\n",(int)[event type],(long)[event windowNumber],
     [event window] ? object_getClassName([event window]) : "nil",[event window],object_getClassName(event));

   // the menu bar runs in its own process and never sees a click or Escape in ours, so tell it
   // to close any open menu, which it does when a window of ours activates
   if([event type]==NSLeftMouseDown || [event type]==NSRightMouseDown ||
      ([event type]==NSKeyDown && [[event charactersIgnoringModifiers] isEqualToString:@"\e"]))
    [self _menuBarActivateWindow:[event window]];

   if([event type]==NSKeyDown){
    NSUInteger modifierFlags=[event modifierFlags];

    if(modifierFlags&(NSCommandKeyMask|NSAlternateKeyMask))
     if([self _performKeyEquivalent:event])
      return;
   }

   // an event whose window does not resolve has nowhere to go, so the trace reports it
   if([event window]==nil && getenv("PD_EVENT_TRACE") && [event type]!=NSAppKitDefined && [event type]!=NSApplicationDefined && [event type]!=NSPeriodic)
    fprintf(stderr,"PD-APPEVENT dropped type %d windowNumber %ld: no window\n",(int)[event type],(long)[event windowNumber]);
   [[event window] sendEvent:event];
}

// This method is used by NSWindow
// a pool per window: displays can run many times inside one event wait
-(void)_displayAllWindowsIfNeeded {
   for(NSWindow *window in [[[NSApp windows] copy] autorelease]){
    @autoreleasepool {
     [window displayIfNeeded];
    }
   }
}

-(NSEvent *)nextEventMatchingMask:(NSEventMask)mask untilDate:(NSDate *)untilDate inMode:(NSString *)mode dequeue:(BOOL)dequeue {
   NSEvent *nextEvent=nil;

   do {
   NSAutoreleasePool *pool=[NSAutoreleasePool new];

   if(pthread_main_np())
    _dispatch_main_queue_callback_4CF(NULL);

   NSTimeInterval now = [NSDate timeIntervalSinceReferenceDate];
   // the menu bar never asks, so enabled states are revalidated here a few times a second
   // and a change goes out with the next publish
   // a big menu can take seconds to validate, the wait grows with it so drawing and events still get their share
   if (_mainMenu != nil && [_modalStack count] == 0 && now >= pdMenuNextValidate) {
    [_mainMenu update];
    NSTimeInterval spent = [NSDate timeIntervalSinceReferenceDate] - now;
    pdMenuNextValidate = now + MIN(MAX(0.25, spent * 8), 30.0);
   }
   if (pdMenuNeedsPublish && now >= pdMenuNextAttempt) {
    pdMenuNextAttempt = now + 0.5;
    [self _publishMainMenu];
   }

   /* Left set from a previous iteration this would be a dangling pointer,
    * since that iteration's pool has already gone. */
   nextEvent=nil;

   NS_DURING
    //[NSClassFromString(@"Win32RunningCopyPipe") performSelector:@selector(createRunningCopyPipe)];

    // This should happen before _makeSureIsOnAScreen so we don't reposition done windows
    [self _checkForReleasedWindows];

    [[NSApp windows] makeObjectsPerformSelector:@selector(_makeSureIsOnAScreen)];

    [self _checkForAppActivation];
     [self _displayAllWindowsIfNeeded];

     // the run loop wait ends on main-queue work and blocks from other threads,
     // only a menu publish that is still to be retried bounds it
     NSDate *waitDate=untilDate;
     if(pdMenuNeedsPublish){
      NSDate *retryDate=[NSDate dateWithTimeIntervalSinceReferenceDate:pdMenuNextAttempt];
      if(waitDate==nil || [waitDate compare:retryDate]==NSOrderedDescending)
       waitDate=retryDate;
     }

     // without a display there are no events, the run loop still has to wait
     if(_display==nil)
      [[NSRunLoop currentRunLoop] runMode:mode beforeDate:waitDate];
     nextEvent=[_display nextEventMatchingMask:mask untilDate:waitDate inMode:mode dequeue:dequeue];

     if([nextEvent type]==NSAppKitSystem)
      nextEvent=nil;
     else {
      if(dequeue)
       nextEvent=[NSEvent _runLocalMonitors:nextEvent];
      [nextEvent retain];
     }

   NS_HANDLER
    [self reportException:localException];
   NS_ENDHANDLER

   [pool release];
   }while(nextEvent==nil && [untilDate timeIntervalSinceNow]>0);

   if(nextEvent!=nil){
    /* -currentEvent hands this out to other threads, so the ivar keeps a
     * reference of its own rather than borrowing the one being returned. */
    pthread_mutex_lock(_lock);
     [_currentEvent release];
     _currentEvent=[nextEvent retain];
    pthread_mutex_unlock(_lock);
   }

   return [nextEvent autorelease];
}

// NSApplicationOcclusionStateVisible while any window is visible
-(NSUInteger)occlusionState {
   for(NSWindow *window in _windows)
    if([window occlusionState]&NSWindowOcclusionStateVisible)
     return 1 << 1;
   return 0;
}

// a window became visible or stopped being so, which may change the state of the whole app
-(void)_pdUpdateOcclusionState {
   static NSUInteger last;
   NSUInteger state=[self occlusionState];

   if(state==last)
    return;
   last=state;
   [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationDidChangeOcclusionStateNotification object:self];
}

-(NSEvent *)currentEvent {
   /* Apps do use currentEvent from secondary threads and it doesn't crash on OS X, so we need to be safe here too. */
   NSEvent *result;

    pthread_mutex_lock(_lock);
     result=[_currentEvent retain];
    pthread_mutex_unlock(_lock);

   return [result autorelease];
}

-(void)discardEventsMatchingMask:(NSEventMask)mask beforeEvent:(NSEvent *)event {
   [_display discardEventsMatchingMask:mask beforeEvent:event];
}

-(void)postEvent:(NSEvent *)event atStart:(BOOL)atStart {
   [_display postEvent:event atStart:atStart];
}

-_searchForAction:(SEL)action responder:target {
   return [self _searchForAction:action responder:target sender:nil];
}

// a responder that does not implement the action can name another object that does
static id PDSupplementalTarget(id responder,SEL action,id sender) {
   if(![responder respondsToSelector:@selector(supplementalTargetForAction:sender:)])
    return nil;
   id other=[responder supplementalTargetForAction:action sender:sender];
   return [other respondsToSelector:action]?other:nil;
}

-_searchForAction:(SEL)action responder:target sender:sender {
  // Search a responder chain

   while (target != nil) {
    id supplemental;

    if ([target respondsToSelector:action])
     return target;

    if((supplemental=PDSupplementalTarget(target,action,sender))!=nil)
     return supplemental;

    if([target respondsToSelector:@selector(nextResponder)])
     target = [target nextResponder];
    else
     break;
   }

   return nil;
}

-_searchForAction:(SEL)action window:(NSWindow *)window {
   return [self _searchForAction:action window:window sender:nil];
}

-_searchForAction:(SEL)action window:(NSWindow *)window sender:sender {
 // Search a windows responder chain and window
 // The window check is done seperately from the responder chain
 // in case the responder chain is broken

// FIXME: should a windows delegate and windowController be checked if a window is found in a responder chain too ?
// Document based facts:
//  An NSWindow's next responder should be the window controller
//  An NSWindow's delegate should be the document
// - This probably means the windowController check is duplicative, but need to make the next responder is window controller

   id check=[self _searchForAction:action responder:[window firstResponder] sender:sender];

   if(check!=nil)
    return check;

   if ([[window delegate] respondsToSelector:action])
    return [window delegate];

   if ([[window windowController] respondsToSelector:action])
    return [window windowController];

   if((check=PDSupplementalTarget([window delegate],action,sender))!=nil)
    return check;

   return nil;
}

-targetForAction:(SEL)action {
  return [self targetForAction:action to:nil from:nil];
}

-targetForAction:(SEL)action to:target from:sender {
  if (target == nil)
    {
      target = [self _searchForAction:action window:[self keyWindow] sender:sender];
      if (target)
        return target;

      if ([self mainWindow] != [self keyWindow])
        {
          target = [self _searchForAction:action window:[self mainWindow] sender:sender];
          if (target)
            return target;
        }
    }
  else
    {
      target = [self _searchForAction:action responder:target sender:sender];
      if (target)
        return target;
    }

  NSDocumentController *documentController = [NSDocumentController sharedDocumentController];
  if ([[documentController currentDocument] respondsToSelector:action])
    return [documentController currentDocument];

  if([self respondsToSelector:action])
    return self;

  if([[self delegate] respondsToSelector:action])
    return [self delegate];

  if([documentController respondsToSelector:action])
    return documentController;

  id supplemental;
  if((supplemental=PDSupplementalTarget(self,action,sender))!=nil)
    return supplemental;
  if((supplemental=PDSupplementalTarget([self delegate],action,sender))!=nil)
    return supplemental;
  if((supplemental=PDSupplementalTarget(documentController,action,sender))!=nil)
    return supplemental;

  return nil;
}

-(BOOL)sendAction:(SEL)action to:target from:sender {
  if([target respondsToSelector:action])
    {
      [target performSelector:action withObject:sender];
      return YES;
    }

  target=[self targetForAction:action to:target from:sender];
  if (target != nil)
    {
      [target performSelector:action withObject:sender];
      return YES;
    }

  return NO;
}

-(BOOL)tryToPerform:(SEL)selector with:object {
  if ([self respondsToSelector:selector])
    {
      [self performSelector:selector withObject:object];
      return YES;
    }

  if ([[self delegate] respondsToSelector:selector])
    {
      [[self delegate] performSelector:selector withObject:object];
      return YES;
    }

  return NO;
}

-(void)setWindowsNeedUpdate:(BOOL)value {
   _windowsNeedUpdate=value;
   if(value)
    [self performSelector:@selector(updateWindows) withObject:nil afterDelay:0];
}

-(void)updateWindows {
   [_windows makeObjectsPerformSelector:@selector(update)];
}

/* A Wayland compositor has no concept of activating an application, so
 * activation here is the local half of it: mark the app active, show the
 * windows that were hidden on deactivation, and post the notifications
 * observers rely on. Raising above other applications is the compositor's
 * decision, which is why the flag has nothing to act on. */
-(void)activateIgnoringOtherApps:(BOOL)flag {
   if(_isActive)
    return;

   [[NSNotificationCenter defaultCenter]
       postNotificationName:NSApplicationWillBecomeActiveNotification
                     object:self];

   _isActive=YES;
   [self _checkForAppActivation];

   [[NSNotificationCenter defaultCenter]
       postNotificationName:NSApplicationDidBecomeActiveNotification
                     object:self];
}

-(void)activate {
   [self activateIgnoringOtherApps:NO];
}

// any app may activate itself here, so there is nothing to give up first
-(void)yieldActivationToApplication:(NSRunningApplication *)application {
}

-(void)yieldActivationToApplicationWithBundleIdentifier:(NSString *)bundleIdentifier {
}

static NSApplicationActivationPolicy activationPolicy = NSApplicationActivationPolicyRegular;

-(BOOL)setActivationPolicy:(NSApplicationActivationPolicy)policy {
   activationPolicy = policy;
   return YES;
}

-(NSApplicationActivationPolicy)activationPolicy {
   return activationPolicy;
}

-(void)deactivate {
   if(!_isActive)
    return;

   [[NSNotificationCenter defaultCenter]
       postNotificationName:NSApplicationWillResignActiveNotification
                     object:self];

   _isActive=NO;
   [self _checkForAppActivation];

   [[NSNotificationCenter defaultCenter]
       postNotificationName:NSApplicationDidResignActiveNotification
                     object:self];
}

-(NSWindow *)modalWindow {
   return [[_modalStack lastObject] modalWindow];
}

-(NSModalSession)beginModalSessionForWindow:(NSWindow *)window {
   NSModalSessionX *session=[NSModalSessionX sessionWithWindow:window];

   [_modalStack addObject:session];

   [window _hideMenuViewIfNeeded];
   if(![window isVisible]){
    [window center];
   }
   [window makeKeyAndOrderFront:self];

   return session;
}

-(NSModalResponse)runModalSession:(NSModalSession)session {
    // an ended session reports aborted, as on macOS
    if([_modalStack indexOfObjectIdenticalTo:session]==NSNotFound)
        return NSRunAbortedResponse;
    // an event below may end the session, the caller's pool keeps it alive until this returns
    [[session retain] autorelease];
    while([session stopCode]==NSRunContinuesResponse) {
        NSAutoreleasePool *pool=[NSAutoreleasePool new];
        NSEvent           *event=[self nextEventMatchingMask:NSAnyEventMask untilDate:[NSDate date] inMode:NSModalPanelRunLoopMode dequeue:YES];

        if(event==nil){
            [pool release];
            break;
        }

        NSWindow          *window=[event window];


        // in theory this could get weird, but all we want is the ESC-cancel keybinding, afaik NSApp doesn't respond to any other doCommandBySelectors...
        if([event type]==NSKeyDown && window == [session modalWindow])
            [self interpretKeyEvents:[NSArray arrayWithObject:event]];

        if(window==[session modalWindow] || [window worksWhenModal])
            [self sendEvent:event];
        else if([event type]==NSLeftMouseDown && ![[session modalWindow] isKeyWindow])
            [[session modalWindow] makeKeyAndOrderFront:self];
        else {
            // We need to preserve some events which are not processed in the modal loop and requeue them.
            // The particular case we need to handle is mouse down. run modal. then actually receive the mouse up when the modal is done.
            // So we know this works in Cocoa, save the mouse up here.
            // We don't want to save mouse moved or such.
            // There is kind of adhoc, probably a better way to do it, find out which combinations should work (e.g. mouse enter, do we get mouse exit?)
            if([[session unprocessedEvents] count]==0){

                switch([event type]){

                    case NSLeftMouseUp:
                    case NSRightMouseUp:
                        [session addUnprocessedEvent: event];
                        break;

                    default:
                        // don't save
                        break;
                }
            }
        }
        [pool release];
        // the dispatched event ended this session, Qt does that from nested loops
        if([_modalStack indexOfObjectIdenticalTo:session]==NSNotFound)
            return NSRunAbortedResponse;
    }


    return [session stopCode];
}

-(void)endModalSession:(NSModalSession)session {
    // nested sessions may end out of order, a session no longer on the stack is already over
    if([_modalStack indexOfObjectIdenticalTo:session]==NSNotFound)
        return;

    for(NSEvent *requeue in [session unprocessedEvents]){
        [self postEvent:requeue atStart:YES];
    }

    [[session modalWindow] _showMenuViewIfNeeded];
    // the caller may still hold the session for this pass of the run loop
    [[session retain] autorelease];
    [_modalStack removeObjectIdenticalTo:session];
}

-(void)stopModalWithCode:(NSModalResponse)code {
    // This should silently ignore any attempt to end a session when there is none.
   [[_modalStack lastObject] stopModalWithCode:code];
}

-(void)_mainThreadRunModalForWindow:(NSMutableDictionary *)values {
   NSWindow *window=[values objectForKey:@"NSWindow"];

   NSModalSession session=[self beginModalSessionForWindow:window];
   NSInteger result;

   /* waits for the next event with the window server's input in the mode too, a bare run of the
      mode would sleep until some timer fired, forever in a panel with no blinking caret. The bound
      lets a stop that came without an event (a timer, another thread) end the session */
   while((result=[NSApp runModalSession:session])==NSRunContinuesResponse)
    [self nextEventMatchingMask:NSAnyEventMask untilDate:[NSDate dateWithTimeIntervalSinceNow:0.5] inMode:NSModalPanelRunLoopMode dequeue:NO];

   [self endModalSession:session];

   [values setObject:[NSNumber numberWithInteger:result] forKey:@"result"];
}

-(NSModalResponse)runModalForWindow:(NSWindow *)window {
   NSMutableDictionary *values=[NSMutableDictionary dictionary];

   [values setObject:window forKey:@"NSWindow"];

   [self performSelectorOnMainThread:@selector(_mainThreadRunModalForWindow:) withObject:values waitUntilDone:YES modes:[NSArray arrayWithObjects:NSDefaultRunLoopMode,NSModalPanelRunLoopMode,nil]];

   NSNumber *result=[values objectForKey:@"result"];

   return [result integerValue];
}


-(void)stopModal {
   [self stopModalWithCode:NSRunStoppedResponse];
}

-(void)abortModal {
   [self stopModalWithCode:NSRunAbortedResponse];
}

// cancel modal windows
// Esc and command-period send this on macOS, the older cancel: still works
-(void)cancelOperation:(id)sender {
    [self cancel:sender];
}

-(void)cancel:sender {
    if ([self modalWindow] != nil)
        [self abortModal];
}

-(void)beginSheet:(NSWindow *)sheet modalForWindow:(NSWindow *)window modalDelegate:modalDelegate didEndSelector:(SEL)didEndSelector contextInfo:(void *)contextInfo {
    NSSheetContext *context=[NSSheetContext sheetContextWithSheet:sheet modalDelegate:modalDelegate didEndSelector:didEndSelector contextInfo:contextInfo frame:[sheet frame]];

    if ([[NSUserDefaults standardUserDefaults] boolForKey: @"NSRunAllSheetsAsModalPanel"]) {
        // Center the sheet on the window
        NSPoint windowCenter = NSMakePoint(NSMidX([window frame]), NSMidY([window frame]));
        NSPoint sheetCenter = NSMakePoint(NSMidX([sheet frame]), NSMidY([sheet frame]));
        NSPoint origin = [sheet frame].origin;
        origin.x += windowCenter.x - sheetCenter.x;
        origin.y += windowCenter.y - sheetCenter.y;
        [sheet setFrameOrigin:origin];

        [sheet _setSheetContext: context];
        [sheet setLevel: NSModalPanelWindowLevel];
        NSModalSession session = [self beginModalSessionForWindow: sheet];
        [context setModalSession: session];
        while([NSApp runModalSession:session] == NSRunContinuesResponse){
            [[NSRunLoop currentRunLoop] runMode:NSModalPanelRunLoopMode beforeDate:[NSDate distantFuture]];
        }
        [self endModalSession:session];
    } else {
        [window _attachSheetContextOrderFrontAndAnimate:context];
    }
}

typedef void (*endfunction_t)(id, SEL, id, NSInteger, void *);
-(void)endSheet:(NSWindow *)sheet returnCode:(NSModalResponse)returnCode {

    if ([[NSUserDefaults standardUserDefaults] boolForKey: @"NSRunAllSheetsAsModalPanel"]) {
        NSSheetContext* context = [sheet _sheetContext];
        NSModalSession session = [context modalSession];
        [session stopModalWithCode: NSRunStoppedResponse];
        IMP function=[[context modalDelegate] methodForSelector:[context didEndSelector]];

        if(function!=NULL) {
            ((endfunction_t)function)([context modalDelegate],[context didEndSelector],sheet,returnCode,[context contextInfo]);
        }
        [sheet _setSheetContext: nil];

    } else {

   NSInteger count=[_windows count];

   while(--count>=0){
    NSWindow       *check=[_windows objectAtIndex:count];
    NSSheetContext *context=[check _sheetContext];
    IMP             function;

    if([context sheet]==sheet){
     [[context retain] autorelease];

     [check _detachSheetContextAnimateAndOrderOut];

     function=[[context modalDelegate] methodForSelector:[context didEndSelector]];

     if(function!=NULL)
      ((endfunction_t)function)([context modalDelegate],[context didEndSelector],sheet,returnCode,[context contextInfo]);

     return;
    }
   }
    }
}

-(void)endSheet:(NSWindow *)sheet {
   [self endSheet:sheet returnCode:0];
}

-(void)reportException:(NSException *)exception {
   const char *name = [[[exception name] description] UTF8String];
   const char *reason = [[[exception reason] description] UTF8String];

   fprintf(stderr, "NSApplication got exception: %s: %s\n",
           name != NULL ? name : "(unknown)",
           reason != NULL ? reason : "(no reason)");
}

-(void)_attentionTimer:(NSTimer *)timer {
   [_windows makeObjectsPerformSelector:@selector(_flashWindow)];
}

-(NSInteger)requestUserAttention:(NSRequestUserAttentionType)attentionType {
   [_attentionTimer invalidate];
   _attentionTimer=[NSTimer scheduledTimerWithTimeInterval:3 target:self selector:@selector(_attentionTimer:) userInfo:nil repeats:YES];

   return 0;
}

-(void)cancelUserAttentionRequest:(NSInteger)requestNumber {
   // requests only bounce the Dock icon, which stops by itself
}

-(void)runPageLayout:sender {
   [[NSPageLayout pageLayout] runModal];
}

-(void)orderFrontColorPanel:(id)sender {
   [[NSColorPanel sharedColorPanel] orderFront:sender];
}

-(void)orderFrontCharacterPalette:sender {
   // there is no character viewer
   NSBeep();
}

// the windows as they were ordered when the app was hidden, hiding takes them out of _orderedWindows
static NSArray *orderBeforeHiding;

-(void)hide:sender {//deactivates the application and hides all windows
    if (!_isHidden)
    {
        [orderBeforeHiding release];
        orderBeforeHiding=[_orderedWindows copy];
        [[NSNotificationCenter defaultCenter]postNotificationName:NSApplicationWillHideNotification object:self];
        [_windows makeObjectsPerformSelector:@selector(_forcedHideForDeactivation)];//do no use orderOut here ist causes the application to quit if no window is visible
        [[NSNotificationCenter defaultCenter]postNotificationName:NSApplicationDidHideNotification object:self];
        [[[NSWorkspace sharedWorkspace] notificationCenter] postNotificationName:NSWorkspaceDidHideApplicationNotification object:[NSWorkspace sharedWorkspace]
            userInfo:@{ NSWorkspaceApplicationKey : [NSRunningApplication currentApplication] }];
    }
    _isHidden=YES;

}

// every app listens for this and hides unless it sent it
// libSystem exports notify(3), the sdk ships no header for it
extern uint32_t notify_register_dispatch(const char *name, int *out_token, dispatch_queue_t queue, void (^handler)(int token));
extern uint32_t notify_register_check(const char *name, int *out_token);
extern uint32_t notify_set_state(int token, uint64_t state64);
extern uint32_t notify_get_state(int token, uint64_t *state64);
extern uint32_t notify_post(const char *name);
extern uint32_t notify_cancel(int token);
#define NOTIFY_STATUS_OK 0

static const char *kHideOthersNotification="org.puredarwin.appkit.hide-others";
static const char *kUnhideAllNotification="org.puredarwin.appkit.unhide-all";
// the state is the pid the Dock asks to reopen
static const char *kReopenNotification="org.puredarwin.appkit.reopen";
// the state is the pid the Dock asks to quit, as if its Quit item was picked
static const char *kQuitNotification="org.puredarwin.appkit.quit";

// LaunchServices asks whether this app takes the items, then sends them. They are opened after the answer, so the sender
// does not wait for the app
static Boolean takesItems(CFArrayRef items) {
   NSAutoreleasePool *pool=[NSAutoreleasePool new];
   BOOL takes=[NSApp _takesItems:(NSArray *)items];

   [pool release];
   return takes;
}

static void openItems(CFArrayRef items) {
   NSArray *list=(NSArray *)items; // as an object, so the block keeps it

   dispatch_async(dispatch_get_main_queue(),^{ [NSApp _openItems:list]; });
}

-(void)_listenForOtherApplications {
   static BOOL listening;
   int token;

   if(listening)
    return;
   listening=YES;
   _LSListenForItems(takesItems,openItems,(CFStringRef)NSModalPanelRunLoopMode);
   notify_register_dispatch(kHideOthersNotification,&token,dispatch_get_main_queue(),^(int t){
    uint64_t sender=0;

    notify_get_state(t,&sender);
    if((pid_t)sender!=getpid())
     [NSApp hide:nil];
   });
   notify_register_dispatch(kUnhideAllNotification,&token,dispatch_get_main_queue(),^(int t){
    [NSApp unhideWithoutActivation];
   });
   notify_register_dispatch(kReopenNotification,&token,dispatch_get_main_queue(),^(int t){
    uint64_t target=0;

    notify_get_state(t,&target);
    if((pid_t)target==getpid())
     [NSApp _reopen];
   });
   notify_register_dispatch(kQuitNotification,&token,dispatch_get_main_queue(),^(int t){
    uint64_t target=0;

    notify_get_state(t,&target);
    if((pid_t)target==getpid())
     [NSApp terminate:nil];
   });
}

-(void)hideOtherApplications:sender {
   int token;

   if(notify_register_check(kHideOthersNotification,&token)!=NOTIFY_STATUS_OK)
    return;
   notify_set_state(token,(uint64_t)getpid());
   notify_post(kHideOthersNotification);
   notify_cancel(token);
}

-(void)unhide:sender
{
    [self unhideWithoutActivation];
}

-(void)unhideAllApplications:sender {
   [self unhide:sender];
   notify_post(kUnhideAllNotification);
}

-(void)unhideWithoutActivation {
    if (_isHidden)
    {

        [[NSNotificationCenter defaultCenter]postNotificationName:NSApplicationWillUnhideNotification object:self];
        for(NSNumber *number in [orderBeforeHiding reverseObjectEnumerator])
            [[self windowWithWindowNumber:[number integerValue]] _showForActivation];
        [orderBeforeHiding release];
        orderBeforeHiding=nil;
        [_windows makeObjectsPerformSelector:@selector(_showForActivation)];//only shows previously hidden windows
        [[NSNotificationCenter defaultCenter]postNotificationName:NSApplicationDidUnhideNotification object:self];
        [[[NSWorkspace sharedWorkspace] notificationCenter] postNotificationName:NSWorkspaceDidUnhideApplicationNotification object:[NSWorkspace sharedWorkspace]
            userInfo:@{ NSWorkspaceApplicationKey : [NSRunningApplication currentApplication] }];
    }
    _isHidden=NO;
}

-(void)stop:sender {
   if([_modalStack lastObject]!=nil){
    [self stopModal];
    return;
   }

   _isRunning=NO;
}

-(void)terminate:sender
{
  [[NSDocumentController sharedDocumentController] closeAllDocumentsWithDelegate:self
                                                             didCloseAllSelector:@selector(_documentController:didCloseAll:contextInfo:)
                                                                     contextInfo:NULL];
}

-(void)_documentController:(NSDocumentController *)docController didCloseAll:(BOOL)didCloseAll contextInfo:(void *)info
{
  // callback method for terminate:
  if (didCloseAll)
    {
      if ([_delegate respondsToSelector:@selector(applicationShouldTerminate:)])
        [self replyToApplicationShouldTerminate: [_delegate applicationShouldTerminate:self] == NSTerminateNow];
      else
        [self replyToApplicationShouldTerminate:YES];
    }
}

-(void)replyToApplicationShouldTerminate:(BOOL)terminate
{
  if (terminate == YES)
    {
      [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationWillTerminateNotification object:self];

      //[NSClassFromString(@"Win32RunningCopyPipe") performSelector:@selector(invalidateRunningCopyPipe)];

      exit(0);
    }
}

-(void)replyToOpenOrPrint:(NSApplicationDelegateReply)reply {
   // nobody waits on the reply, documents arrive through the delegate only
}

// the application's own menu actions, as macOS validates them: hiding needs a shown app,
// window commands need windows, and the other-application commands are always offered
-(BOOL)validateMenuItem:(NSMenuItem *)item {
   SEL action=[item action];

   if(action==@selector(hide:))
    return ![self isHidden];
   if(action==@selector(arrangeInFront:) || action==@selector(miniaturizeAll:))
    return [[self windows] count]>0;
   return YES;
}

-(void)arrangeInFront:sender {
#define CASCADE_DELTA   20      // ? isn't there a call for this?
    NSMutableArray *visibleWindows = [NSMutableArray new];
    NSRect rect=[[[NSScreen screens] objectAtIndex:0] frame], winRect;
    NSArray *windowsItems = [[self windowsMenu] itemArray];
    NSInteger i, count=[windowsItems count];

    for (i = 0 ; i < count; ++i) {
        id target = [[windowsItems objectAtIndex:i] target];

        if ([target isKindOfClass:[NSWindow class]])
            [visibleWindows addObject:target];
    }

    count = [visibleWindows count];
    if (count == 0)
        return;

    // find screen center.
    // subtract window w,h /2
    winRect = [[visibleWindows objectAtIndex:0] frame];
    rect.origin.x = (rect.size.width/2) - (winRect.size.width/2);
    rect.origin.x -= count*CASCADE_DELTA/2;
    rect.origin.x=floor(rect.origin.x);

    rect.origin.y = (rect.size.height/2) + (winRect.size.height/2);
    rect.origin.y += count*CASCADE_DELTA/2;
    rect.origin.y=floor(rect.origin.y);

    for (i = 0; i < count; ++i) {
        [[visibleWindows objectAtIndex:i] setFrameTopLeftPoint:rect.origin];
        [[visibleWindows objectAtIndex:i] orderFront:nil];

        rect.origin.x += CASCADE_DELTA;
        rect.origin.y -= CASCADE_DELTA;
    }
}

-(NSMenu *)servicesMenu {
   if(_servicesMenu!=nil)
    return _servicesMenu;

   return [[NSApp mainMenu] _menuWithName:@"_NSServicesMenu"];
}

-(void)setServicesMenu:(NSMenu *)menu {
   [_servicesMenu autorelease];
   _servicesMenu=[menu retain];
}

-servicesProvider {
   return nil;
}

-(void)setServicesProvider:provider {
}

-(void)registerServicesMenuSendTypes:(NSArray *)sendTypes returnTypes:(NSArray *)returnTypes {
   //tiredofthesewarnings NSUnsupportedMethod();
}

-validRequestorForSendType:(NSString *)sendType returnType:(NSString *)returnType {
   if([_delegate respondsToSelector:_cmd] && _delegate!=self)
    return [_delegate validRequestorForSendType:sendType returnType:returnType];
   return nil;
}


-(void)orderFrontStandardAboutPanel:sender {
   [self orderFrontStandardAboutPanelWithOptions:nil];
}

-(void)orderFrontStandardAboutPanelWithOptions:(NSDictionary *)options {
    NSSystemInfoPanel *standardAboutPanel = [[NSSystemInfoPanel
standardAboutPanel] retain];
   [standardAboutPanel showInfoPanel:self withOptions:options];

}

-(void)activateContextHelpMode:sender {
   // no context help
}

-(void)showGuessPanel:sender {
    [[[NSSpellChecker sharedSpellChecker] spellingPanel] makeKeyAndOrderFront: self];
}

-(void)showHelp:sender
{
    NSString *helpBookFolder = [[[NSBundle mainBundle] infoDictionary] objectForKey:@"CFBundleHelpBookFolder"];
    if(helpBookFolder != nil) {
        BOOL isDir;
        NSString *folder = [[NSBundle mainBundle] pathForResource:helpBookFolder ofType:nil];
        if(folder != nil && [[NSFileManager defaultManager] fileExistsAtPath:folder isDirectory:&isDir] && isDir) {
            NSBundle* helpBundle = [NSBundle bundleWithPath: folder];
            if (helpBundle) {
                NSString *helpBookName = [[helpBundle infoDictionary] objectForKey:@"CFBundleHelpTOCFile"];
                if(helpBookName != nil) {
                    NSString* helpFilePath = [helpBundle pathForResource: helpBookName ofType: nil];
                    if (helpFilePath) {
                        if([[NSWorkspace sharedWorkspace] openFile:helpFilePath withApplication:@"Help Viewer"]==YES) {
                            return;
                        }
                    }
                }
                // Perhaps there's an index.html file that'll be usable?
                NSString* helpFilePath = [helpBundle pathForResource: @"index" ofType: @"html"];
                if (helpFilePath) {
                    if([[NSWorkspace sharedWorkspace] openFile:helpFilePath withApplication:@"Help Viewer"]==YES) {
                        return;
                    }
                }
            }
        }
    }

   NSString *processName = [[NSProcessInfo processInfo] processName];
   NSAlert *alert = [[NSAlert alloc] init];
   [alert setMessageText: NSLocalizedStringFromTableInBundle(@"Help", nil, [NSBundle bundleForClass: [NSApplication class]], @"Help alert title")];
   [alert setInformativeText:[NSString stringWithFormat: NSLocalizedStringFromTableInBundle(@"Help isn't available for %@.", nil, [NSBundle bundleForClass: [NSApplication class]], @""), processName]];
   [alert runModal];
   [alert release];
}

-(NSDockTile *)dockTile {
   return _dockTile;
}

- (void)doCommandBySelector:(SEL)selector {
    if ([_delegate respondsToSelector:selector])
        [_delegate performSelector:selector withObject:nil];
    else
        [super doCommandBySelector:selector];
}

-(void)_addWindow:(NSWindow *)window {
   [_windows addObject:window];
   pdMenuNeedsPublish = YES;
}

-(void)_removeWindow:(NSWindow *)window {
   pdMenuNeedsPublish=YES;
    [_orderedWindows removeObject:@([window windowNumber])];
    [_windows removeObject:window];
}

-(void)_windowWillBecomeActive:(NSWindow *)window {
   pdMenuNeedsPublish = YES;
   [_attentionTimer invalidate];
   _attentionTimer=nil;

   if(![self isActive]){
    [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationWillBecomeActiveNotification object:self];
   }
}

-(void)_windowDidBecomeActive:(NSWindow *)window {
    if(![self isActiveExcludingWindow:window]){
        if(_wsSvcPort) {
            Message msg = {0};
            msg.header.msgh_remote_port = _wsSvcPort;
            msg.header.msgh_bits = MACH_MSGH_BITS_SET(MACH_MSG_TYPE_COPY_SEND, 0, 0, 0);
            msg.header.msgh_id = MSG_ID_INLINE;
            msg.header.msgh_size = sizeof(msg);
            msg.code = CODE_APP_BECAME_ACTIVE;

            unsigned int pid = getpid();
            msg.len = sizeof(pid);
            memcpy(msg.data, &pid, msg.len);

            if(mach_msg((mach_msg_header_t *)&msg, MACH_SEND_MSG|MACH_SEND_TIMEOUT,
                sizeof(msg), 0, MACH_PORT_NULL,
                1000 /* ms timeout */, MACH_PORT_NULL) != MACH_MSG_SUCCESS)
                NSLog(@"Failed to send activation state to WS");
        }
        [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationDidBecomeActiveNotification object:self];
   }
}

-(void)_windowWillBecomeDeactive:(NSWindow *)window {
   if(![self isActiveExcludingWindow:window]){
       [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationWillResignActiveNotification object:self];
   }
}

-(void)_windowDidBecomeDeactive:(NSWindow *)window {
    if(![self isActive]){
        if(_wsSvcPort) {
            Message msg = {0};
            msg.header.msgh_remote_port = _wsSvcPort;
            msg.header.msgh_bits = MACH_MSGH_BITS_SET(MACH_MSG_TYPE_COPY_SEND, 0, 0, 0);
            msg.header.msgh_id = MSG_ID_INLINE;
            msg.header.msgh_size = sizeof(msg);
            msg.code = CODE_APP_BECAME_INACTIVE;

            unsigned int pid = getpid();
            msg.len = sizeof(pid);
            memcpy(msg.data, &pid, msg.len);

            if(mach_msg((mach_msg_header_t *)&msg, MACH_SEND_MSG|MACH_SEND_TIMEOUT,
                sizeof(msg), 0, MACH_PORT_NULL,
                1000 /* ms timeout */, MACH_PORT_NULL) != MACH_MSG_SUCCESS)
                NSLog(@"Failed to send activation state to WS");
        }
        // Exposed menus are running tight event tracking loops and would remain visible when the app deactivates (making
        // the UI less than community minded) - unfortunately because they're in these tracking loops they're waiting
        // on events and even though they could receive the notification sent here they can't deal with it until an event is
        // received to let them proceed. This special event type was added to help them get unstuck and remove the menu on
        // deactivation
        NSEvent* appKitEvent = [NSEvent otherEventWithType: NSAppKitDefined location: NSZeroPoint modifierFlags: 0 timestamp: 0 windowNumber: 0 context: nil subtype: NSApplicationDeactivated data1: 0 data2: 0];
        [self postEvent: appKitEvent atStart: YES];

        [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationDidResignActiveNotification object:self];
    }
}

// a click on the Dock tile or a launch of the running app. Activating shows and raises its windows, the delegate
// decides about the rest
-(void)_reopen {
    BOOL visible;

    if(_isHidden)
        [self unhide:nil];
    [self activateIgnoringOtherApps:YES];
    visible=[self _raiseVisibleWindows];
    if([_delegate respondsToSelector:@selector(applicationShouldHandleReopen:hasVisibleWindows:)] &&
       ![_delegate applicationShouldHandleReopen:self hasVisibleWindows:visible])
        return;
    // the delegate may have opened a window itself
    if(visible || [self _raiseVisibleWindows] || [self _restoreLastMiniaturizedWindow])
        return;

    // no window at all, so the app gets the untitled window it opens at launch
    id types=[[[NSBundle mainBundle] infoDictionary] objectForKey:@"CFBundleDocumentTypes"];
    [self _openUntitledFile:[types count] > 0 ? [NSDocumentController sharedDocumentController] : nil];
}

@end


// code that uses Cocoa from outside NSApplicationMain calls this first, the shared application is all it needs
BOOL NSApplicationLoad(void) {
   [NSApplication sharedApplication];
   return YES;
}

int NSApplicationMain(int argc, const char *argv[]) {
    __NSInitializeProcess(argc, argv);

    NSAutoreleasePool *pool=[NSAutoreleasePool new];
    NSBundle *bundle=[[NSBundle mainBundle] retain];
    Class     class=[bundle principalClass];
    NSString *nibFile=[[bundle infoDictionary] objectForKey:@"NSMainNibFile"];

    if (argc > 1) {
        NSMutableArray *arguments = [NSMutableArray arrayWithCapacity:argc-1], *addresses = [NSMutableArray array];
        for (int i = 1; i < argc; i++)
            if (argv[i][0] != '-') {
                NSString *item = [NSString stringWithUTF8String:argv[i]];
                [PDAddressFromItem(item) != nil ? addresses : arguments addObject:item];
            } else if (argv[i][1] == '-' && argv[i][2] == '\0')
                break;
            else // (argv[i][0] == '-' && argv[i] != "--")
                if (*(int64_t *)argv[i] != *(int64_t *)"-NSOpen")
                    i++;

        argumentAddresses = [addresses copy];
        if (argc = [arguments count])
            [[NSUserDefaults standardUserDefaults] setObject:((argc == 1) ? [arguments lastObject] : arguments) forKey:@"NSOpen"];
    }

//     [NSClassFromString(@"Win32RunningCopyPipe") performSelector:@selector(startRunningCopyPipe)];

    if(class==Nil)
        class=[NSApplication class];

    [[class sharedApplication] retain];

    nibFile=[nibFile stringByDeletingPathExtension];

    // an app built from a storyboard: its initial controller, shown like the main nib's window would be
    if(nibFile==nil && [[bundle infoDictionary] objectForKey:@"NSMainStoryboardFile"]!=nil){
        id controller=[[[NSStoryboard mainStoryboard] instantiateInitialController] retain];

        if([controller isKindOfClass:[NSWindowController class]])
            [controller showWindow:nil];
        else if(controller==nil)
            NSLog(@"Unable to load main storyboard %@",[[bundle infoDictionary] objectForKey:@"NSMainStoryboardFile"]);
    }
    else if(![NSBundle loadNibNamed:nibFile owner:NSApp])
        NSLog(@"Unable to load main nib file %@",nibFile);

    [pool release];

    [NSApp run];

    [NSApp release];
    [bundle release];

    return 0;
}

void NSUpdateDynamicServices(void) {
    // no dynamic services registry yet
}

BOOL NSPerformService(NSString *itemName, NSPasteboard *pasteboard) {
    NSUnimplementedFunction();
    return NO;
}
