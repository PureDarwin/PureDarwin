/*
 * Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>
 *               2009 Markus Hitter <mah@jump-ing.de>
 * Copyright (C) 2024 Zoe Knox <zoe@ravynsoft.com>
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

#import "NSWindowMenuBar.h"
#include <fcntl.h>
#include <errno.h>
#include <unistd.h>
#include <sys/param.h>
#include <sys/types.h>
#include <sys/mman.h>

#import <AppKit/NSDockTile.h>
#import <CoreGraphics/CGDirectDisplay.h>
#import <Onyx2D/O2Surface.h>
#import <Onyx2D/O2Context_gles.h>
#import <Onyx2D/O2GraphicsState.h>
#import <AppKit/NSWindow.h>
#import <AppKit/PDControlDrawing.h>
#import <AppKit/NSScroller.h>
#import <AppKit/NSColorSpace.h>
#import <AppKit/NSTextField.h>
#import <AppKit/NSTableView.h>
#import <objc/runtime.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#import <AppKit/NSWindow-Private.h>
#import <AppKit/NSThemeFrame.h>
#import <AppKit/NSSheetContext.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSScreen.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSEvent_CoreGraphics.h>
#import <AppKit/NSColor.h>
#import <ApplicationServices/ApplicationServices.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSMenu.h>
#import <AppKit/NSMenuItem.h>
#import <AppKit/NSPanel.h>
#import <AppKit/NSView.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSDraggingManager.h>
#import <AppKit/NSCursor.h>
#import <AppKit/NSTextView.h>
#import <AppKit/NSTrackingArea.h>
#import <AppKit/NSToolbar.h>
#import <AppKit/NSWindowAnimationContext.h>
#import <AppKit/NSToolTipWindow.h>
#import <AppKit/NSDisplay.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSControl.h>
#import <AppKit/NSOpenGLView.h>
#import <AppKit/NSDocument.h>
#import <WindowServer/message.h>
#import <WindowServer/rpc.h>

// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
+(NSGraphicsContext *)graphicsContextWithGraphicsPort:(CGContextRef)context flipped:(BOOL)flipped; // AppKit/NSGraphicsContext.m
+(NSGraphicsContext *)graphicsContextWithWindow:(NSWindow *)window; // AppKit/NSGraphicsContext.m
+ (BOOL)quartzDebuggingIsEnabled; // AppKit/NSGraphicsContext.m
+(void)setCurrentContext:(NSGraphicsContext *)context; // AppKit/NSGraphicsContext.m
+ (void)setQuartzDebugMode:(BOOL)mode; // AppKit/NSGraphicsContext.m
-(void)_removeWindow:(NSWindow *)window; // AppKit/NSApplication.m
@end

@interface NSCursor (NSWindowResize)
+(NSCursor *)_windowResizeCursorForEdges:(NSInteger)edges;
@end

// set while the pointer is over the resize band, so leaving it hands the cursor back
static char resizeBandKey;
#import "O2Context_builtin_FT.h"
#import <AppKit/NSInterfaceTheme.h>

// the title bar and toolbar height of a full size window, NSThemeFrame.m
@interface NSThemeFrame (PDSheetPlacement)
-(CGFloat)_titlebarHeight;
@end

// the window buttons, NSThemeFrame.m
@interface NSThemeFrame (PDStandardButtons)
-(NSButton *)_pdStandardButton:(NSUInteger)kind;
+(NSButton *)_pdStandaloneButton:(NSUInteger)kind styleMask:(NSUInteger)styleMask;
@end


NSString * const NSWindowDidBecomeKeyNotification=@"NSWindowDidBecomeKeyNotification";
NSString * const NSWindowDidChangeBackingPropertiesNotification=@"NSWindowDidChangeBackingPropertiesNotification";
NSString * const NSWindowDidChangeScreenNotification=@"NSWindowDidChangeScreenNotification";
NSString * const NSWindowDidEnterFullScreenNotification=@"NSWindowDidEnterFullScreenNotification";
NSString * const NSWindowDidExitFullScreenNotification=@"NSWindowDidExitFullScreenNotification";
NSString * const NSWindowWillEnterFullScreenNotification=@"NSWindowWillEnterFullScreenNotification";
NSString * const NSWindowWillExitFullScreenNotification=@"NSWindowWillExitFullScreenNotification";
NSString * const NSWindowDidExposeNotification=@"NSWindowDidExposeNotification";
NSString * const NSWindowDidChangeScreenProfileNotification=@"NSWindowDidChangeScreenProfileNotification";
NSString * const NSBackingPropertyOldScaleFactorKey=@"NSBackingPropertyOldScaleFactorKey";
NSString * const NSBackingPropertyOldColorSpaceKey=@"NSBackingPropertyOldColorSpaceKey";
@interface NSApplication (PDOcclusion)
- (void)_pdUpdateOcclusionState;
@end

NSString * const NSWindowDidChangeOcclusionStateNotification=@"NSWindowDidChangeOcclusionStateNotification";
NSString * const NSWindowDidResignKeyNotification=@"NSWindowDidResignKeyNotification";
NSString * const NSWindowDidBecomeMainNotification=@"NSWindowDidBecomeMainNotification";
NSString * const NSWindowDidResignMainNotification=@"NSWindowDidResignMainNotification";
NSString * const NSWindowWillMiniaturizeNotification=@"NSWindowWillMiniaturizeNotification";
NSString * const NSWindowDidMiniaturizeNotification=@"NSWindowDidMiniaturizeNotification";
NSString * const NSWindowDidDeminiaturizeNotification=@"NSWindowDidDeminiaturizeNotification";
NSString * const NSWindowDidMoveNotification=@"NSWindowDidMoveNotification";
NSString * const NSWindowDidResizeNotification=@"NSWindowDidResizeNotification";
NSString * const NSWindowDidUpdateNotification=@"NSWindowDidUpdateNotification";
NSString * const NSWindowWillCloseNotification=@"NSWindowWillCloseNotification";
NSString * const NSWindowWillMoveNotification=@"NSWindowWillMoveNotification";
NSString * const NSWindowWillStartLiveResizeNotification=@"NSWindowWillStartLiveResizeNotification";
NSString * const NSWindowDidEndLiveResizeNotification=@"NSWindowDidEndLiveResizeNotification";

NSString * const NSWindowWillAnimateNotification=@"NSWindowWillAnimateNotification";
NSString * const NSWindowAnimatingNotification=@"NSWindowAnimatingNotification";
NSString * const NSWindowDidAnimateNotification=@"NSWindowDidAnimateNotification";

// All measurements in pixel. Keep in sync with WSWindowRecord!!
const float WSWindowTitleHeight = 28;
const float WSWindowEdgePad = 2;

@interface NSToolbar (NSToolbar_privateForWindow)
- (void)_setWindow:(NSWindow *)window;
- (NSView *)_view;
-(CGFloat)visibleHeight;
-(void)layoutFrameSizeWithWidth:(CGFloat)width;
@end

@interface NSWindow ()

- (NSRect) zoomedFrame;

@end

@interface NSApplication(private)
-(void)_setMainWindow:(NSWindow *)window;
-(void)_setKeyWindow:(NSWindow *)window;
-(void)_menuBarActivateWindow:(NSWindow *)window;
-(void)_serverFocusWindow:(NSWindow *)window gained:(BOOL)gained;
-(void)_displayAllWindowsIfNeeded;
@end

@interface _NSKeyViewPosition : NSObject {
    NSView *_view;
    NSRect  _rect;
}

+(NSArray *)sortedKeyViewPositionsWithView:(NSView *)view;

-initWithView:(NSView *)view;

-(NSView *)view;

-(NSComparisonResult)compareKeyViewPosition:(_NSKeyViewPosition *)other;

@end

@implementation _NSKeyViewPosition

+(void)addKeyViewPositionsWithView:(NSView *)view toArray:(NSMutableArray *)array {
    [array addObject:[[[_NSKeyViewPosition alloc] initWithView:view] autorelease]];

    for(NSView *child in [view subviews])
        [self addKeyViewPositionsWithView:child toArray:array];
}

+(NSArray *)sortedKeyViewPositionsWithView:(NSView *)view {
    NSMutableArray *result=[NSMutableArray array];

    [self addKeyViewPositionsWithView:view toArray:result];
    [result sortUsingSelector:@selector(compareKeyViewPosition:)];

    return result;
}

-initWithView:(NSView *)view {
    _view=view;
    _rect=[[_view superview] convertRect:[_view frame] toView:nil];
    return self;
}

-(NSView *)view {
    return _view;
}

-(NSComparisonResult)compareKeyViewPosition:(_NSKeyViewPosition *)other {

    // Sort by larger Y (cartesian coordinates)
    if(NSMaxY(_rect)<NSMaxY(other->_rect))
        return NSOrderedDescending;
    else {
        // Then sort by smaller X
        if(NSMinX(_rect)<NSMinX(other->_rect))
            return NSOrderedAscending;
        else
            return NSOrderedDescending;
    }
}

@end

@interface NSView (PDMetalLayers)
-(void)_pdUpdateMetalLayers;
@end

// after a GPU reset what only the GPU had drawn is gone: every window draws itself whole again, on the main thread
static void NSWindowGPUWasReset(void)
{
    [NSWindow performSelectorOnMainThread:@selector(_redrawAfterGPUReset) withObject:nil waitUntilDone:NO];
}

@implementation NSWindow

+(void)_redrawAfterGPUReset {
    NSArray *windows=[NSApp windows];

    for(NSUInteger i=0;i<[windows count];i++){
        NSWindow *window=[windows objectAtIndex:i];
        NSView *view=[window contentView];

        while([view superview]!=nil)
            view=[view superview];
        window->_damageFull=YES;
        [view setNeedsDisplay:YES];
    }
}

+(NSWindowDepth)defaultDepthLimit {
   return 0;
}

// a full-size content view runs under the title bar, so frame and content are the same rect
// a sheet has no title bar, so it is the same
NSRect PDFrameRectForContentRectBorder(NSRect contentRect,NSWindowStyleMask styleMask) {
   if(styleMask & (NSFullSizeContentViewWindowMask|NSDocModalWindowMask))
    return contentRect;
   return CGOutsetRectForNativeWindowBorder(contentRect,styleMask);
}

NSRect PDContentRectForFrameRectBorder(NSRect frameRect,NSWindowStyleMask styleMask) {
   if(styleMask & (NSFullSizeContentViewWindowMask|NSDocModalWindowMask))
    return frameRect;
   return CGInsetRectForNativeWindowBorder(frameRect,styleMask);
}

// a window of this class and style gets the in-window menu strip, so its content sits below it
+(NSRect)frameRectForContentRect:(NSRect)contentRect styleMask:(NSWindowStyleMask)styleMask {
   NSRect result=PDFrameRectForContentRectBorder(contentRect,styleMask);

   result.size.height+=PDMenuStripExtraForStyle(self,styleMask,PDThemeMetric(@"windowTitleBarHeight"));
   return result;
}

+(NSRect)contentRectForFrameRect:(NSRect)frameRect styleMask:(NSWindowStyleMask)styleMask {
   NSRect result=PDContentRectForFrameRectBorder(frameRect,styleMask);

   result.size.height-=PDMenuStripExtraForStyle(self,styleMask,PDThemeMetric(@"windowTitleBarHeight"));
   return result;
}

+(CGFloat)minFrameWidthWithTitle:(NSString *)title styleMask:(NSWindowStyleMask)styleMask {
   CGFloat border=PDFrameRectForContentRectBorder(NSZeroRect,styleMask).size.width;

   return (styleMask&NSTitledWindowMask) ? MAX(border,PDThemeFrameWidthForTitle(title)) : border;
}

+(NSInteger)windowNumberAtPoint:(NSPoint)point belowWindowWithWindowNumber:(NSInteger)window {
   BOOL below=(window==0);

   // front to back, starting past the given window
   for(NSWindow *candidate in [NSApp orderedWindows]){
    if(!below){
     below=([candidate windowNumber]==window);
     continue;
    }
    if([candidate isVisible] && NSPointInRect(point,[candidate frame]))
     return [candidate windowNumber];
   }
   return 0;
}

+(NSArray *)windowNumbersWithOptions:(NSWindowNumberListOptions)options {
   NSMutableArray *numbers=[NSMutableArray array];

   for(NSWindow *window in [NSApp orderedWindows])
    if([window isVisible])
     [numbers addObject:[NSNumber numberWithInteger:[window windowNumber]]];
   return numbers;
}

// windows here never merge into tabs, the setting is kept for the getter only
static BOOL _allowsAutomaticWindowTabbing=YES;

+(BOOL)allowsAutomaticWindowTabbing {
   return _allowsAutomaticWindowTabbing;
}

+(void)setAllowsAutomaticWindowTabbing:(BOOL)value {
   _allowsAutomaticWindowTabbing=value;
}

+(void)removeFrameUsingName:(NSString *)name {
   NSUnimplementedMethod();
}

// a free-standing close, minimize or zoom button for the style mask, as the title bar's are drawn
+(NSButton *)standardWindowButton:(NSWindowButton)button forStyleMask:(NSWindowStyleMask)styleMask {
   return [NSThemeFrame _pdStandaloneButton:button styleMask:styleMask];
}

+(void)menuChanged:(NSMenu *)menu {
   NSUnimplementedMethod();
}

-(void)encodeWithCoder:(NSCoder *)coder {
   NSUnimplementedMethod();
}

// This is Apple private API
+(Class)frameViewClassForStyleMask:(NSUInteger)styleMask {
   return [NSThemeFrame class];
}

-init {
    return [self initWithContentRect:NSMakeRect(100,100,100,100) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO];
}

-initWithCoder:(NSCoder *)coder {
  [NSException raise:NSInvalidArgumentException format:@"-[%@ %s] is not implemented for coder %@",[self class],sel_getName(_cmd),coder];
   return self;
}

// the screen a frame covers most, the main one when it is on none of them
static NSScreen *PDScreenForFrame(NSRect frame) {
   NSScreen *result=nil;
   CGFloat   most=0;

   for(NSScreen *check in [NSScreen screens]){
    NSRect intersect=NSIntersectionRect([check frame],frame);

    if(intersect.size.width*intersect.size.height>most){
     most=intersect.size.width*intersect.size.height;
     result=check;
    }
   }
   return result!=nil ? result : [NSScreen mainScreen];
}

// a process id has 17 bits, the 14 below count this process's windows: positive, and no other process has the same
static int PDNewWindowNumber(void) {
   static int last;
   int number;

   do {
    last=last%0x3fff+1;
    number=(int)getpid()<<14 | last;
   } while([NSApp windowWithWindowNumber:number]!=nil);
   return number;
}

// where a new window goes. An app's own constrainFrameRect:toScreen: is first asked when the window is shown, before
// that its subclass has nothing set up yet
static NSRect PDPlaceNewWindow(NSRect rect,NSScreen *screen,NSWindowStyleMask styleMask) {
   NSRect visible=[screen visibleFrame];

   // like macOS only titled windows are kept clear of the menu bar, so popup menus can sit right under it
   if(screen==nil || !(styleMask & NSTitledWindowMask))
    return rect;
   rect.origin.x=MAX(MIN(NSMinX(rect),NSMaxX(visible)-NSWidth(rect)),NSMinX(visible));
   // a window taller than the screen keeps its title bar under the menu bar, as on macOS
   rect.origin.y=MIN(MAX(NSMinY(rect),NSMinY(visible)),NSMaxY(visible)-NSHeight(rect));
   return rect;
}

// a theme with windowTitleStripAlways gives every titled window a real title bar, the content starts under it
static NSUInteger PDThemeStyleMask(NSUInteger mask) {
   if((mask & NSTitledWindowMask) && PDThemeMetric(@"windowTitleStripAlways") > 0)
    mask &= ~NSFullSizeContentViewWindowMask;
   return mask;
}

-initWithContentRect:(NSRect)contentRect styleMask:(NSWindowStyleMask)styleMask backing:(NSBackingStoreType)backing defer:(BOOL)defer screen:(NSScreen *)screen {
    NSRect backgroundFrame;
    NSRect contentViewFrame;

    _number = PDNewWindowNumber();
    _styleMask=PDThemeStyleMask(styleMask);
    // as on macOS a given screen's rectangle is relative to that screen's bottom left
    if(screen!=nil)
     contentRect=NSOffsetRect(contentRect,NSMinX([screen frame]),NSMinY([screen frame]));
    _frame=[self frameRectForContentRect:contentRect];
    _frame=PDPlaceNewWindow(_frame,screen!=nil ? screen : PDScreenForFrame(_frame),styleMask);
    _level=NSNormalWindowLevel;
    struct wsRPCWindow data = {
        { kWSWindowCreate, sizeof(struct wsRPCWindow) - sizeof(struct wsRPCBase) },
        _number, _frame.origin.x, _frame.origin.y,
        _frame.size.width, _frame.size.height, _styleMask, 0, {'\0'}, _level
    };
    struct wsRPCSimple reply = {0};
    int len = sizeof(reply);
    kern_return_t ret = _windowServerRPC(&data, sizeof(data), &reply, &len);
    if(ret != KERN_SUCCESS)
        return nil;

    _preferredScreen = screen;

   backgroundFrame.origin=NSMakePoint(0,0);
   backgroundFrame.size=_frame.size;
   contentViewFrame=[self contentRectForFrameRect:backgroundFrame];

   _savedFrame = _frame;

   _backingType=backing;
   _minSize=NSMakeSize(0,0);
   _isMovable=YES;
   _sharingType=NSWindowSharingReadOnly;
    // "The default maximum size of a window is {FLT_MAX, FLT_MAX}"
   _maxSize=NSMakeSize(FLT_MAX,FLT_MAX);

   _title=@"";
   _miniwindowTitle=@"";

   _menu=nil;

   _backgroundView=[[[[self class] frameViewClassForStyleMask:styleMask] alloc] initWithFrame:backgroundFrame];
   [_backgroundView setAutoresizesSubviews:YES];
   [_backgroundView setAutoresizingMask:NSViewWidthSizable|NSViewHeightSizable];
   [_backgroundView _setWindow:self];
   [_backgroundView setNextResponder:self];


   _backgroundColor=[[NSColor windowBackgroundColor] copy];
   _alphaValue=1.0;
   _isOpaque=YES;

   _delegate=nil;
   _firstResponder=self;
   _sharedFieldEditor=nil;
   _currentFieldEditor=nil;
   _draggedTypes=nil;

   _trackingAreas=nil;
   _allowsToolTipsWhenApplicationIsInactive=NO;

   _sheetContext=nil;

   _isVisible=NO;
   _isDocumentEdited=NO;

   _makeSureIsOnAScreen=YES;

   _acceptsMouseMovedEvents=NO;
   _excludedFromWindowsMenu=NO;
   _isDeferred=defer;
   _isOneShot=NO;
   _useOptimizedDrawing=NO;
   _releaseWhenClosed=YES;
   _hidesOnDeactivate=NO;
   _viewsNeedDisplay=YES;
   _flushNeeded=YES;

   _isInLiveResize=NO;

   _resizeIncrements=NSMakeSize(1,1);
   _contentResizeIncrements=NSMakeSize(1,1);

   _autosaveFrameName=nil;

    _threadToContext=[[NSMutableDictionary alloc] init];

    // through the setter, a subclass that wraps its content view gets this one too
    [self setContentView:[[[NSView alloc] initWithFrame:contentViewFrame] autorelease]];
    [_backgroundView setNeedsDisplay:YES];
    if (!(_styleMask & NSAppKitPrivateWindow)) {
        [[NSApplication sharedApplication] _addWindow:self];
    }

    _deviceDictionary = [NSMutableDictionary new];
    //_cglContext = NULL;
    //_caContext = NULL;
    _display = [NSDisplay currentDisplay];
    _isZoomed = NO;
    _isMiniaturized = NO;

    buffer = NULL;
    bundleID = [[[NSBundle mainBundle] bundleIdentifier] retain];
    if(bundleID == nil)
        bundleID = [[NSString alloc] initWithFormat:@"unix.%u", getpid()];
    /* Must match what the window server opens; see wsWindowShmPath. */
    {
        char shmName[64];

        wsWindowShmPath([bundleID cString], (unsigned)getpid(),
                        (unsigned)_number, shmName, sizeof(shmName));
        // kept for the life of the window, -createCGContextIfNeeded and -dealloc open it again
        shmPath = [[NSString alloc] initWithUTF8String:shmName];
    }

    _context = [self cgContext];
    return self;
}

// FIX, relocate contentRect
-initWithContentRect:(NSRect)contentRect styleMask:(NSWindowStyleMask)styleMask backing:(NSBackingStoreType)backing defer:(BOOL)defer {
   return [self initWithContentRect:contentRect styleMask:styleMask backing:backing defer:defer screen:nil];
}

-(NSWindow *)initWithWindowRef:(void *)carbonRef {
   NSUnimplementedMethod();
   return nil;
}

-(void)dealloc {
    /* The window number is this object's address, so the next window allocated here gets the same
     * number. A window freed without -close, such as a menu popup, has to leave the server here, or
     * that next window would be handed this one's server window, with its size and old pixels. The
     * server ignores a destroy for a window -close already ended. */
    struct wsRPCWindow gone = {
        { kWSWindowDestroy, sizeof(struct wsRPCWindow) - sizeof(struct wsRPCBase) },
        _number, _frame.origin.x, _frame.origin.y,
        _frame.size.width, _frame.size.height, _styleMask, 0, {'\0'}, _level
    };
    _windowServerRPC(&gone, sizeof(gone), NULL, NULL);
   [_representedURL release];
   [_colorSpace release];
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    if(_context)
        [_context release];
#if !defined(__EMSCRIPTEN__)
    if(buffer && bufsize)
        munmap(buffer, bufsize);
    shm_unlink([shmPath cString]);
#endif
    [shmPath release];
    [bundleID release];
    //if(_cglContext)
    //    [_cglContext release];
    //if(_caContext)
    //    [_caContext release];
    [_deviceDictionary release];
    [_childWindows release];
    [_title release];
    [_miniwindowTitle release];
    [_miniwindowImage release];
    [_backgroundView _setWindow:nil];
    [_backgroundView release];
    [_menu release];
    [_contentView release];
    [_backgroundColor release];
    [_sharedFieldEditor release];
    [_draggedTypes release];
    [_trackingAreas release];
    [_autosaveFrameName release];
    [_threadToContext release];
    [_undoManager release];
    [NSApp _removeWindow:self];

    [super dealloc];
}

-(O2Context *) createCGContextIfNeeded
{
    if(_context == nil) {
#if !defined(__EMSCRIPTEN__)
        if(buffer != NULL && bufsize > 0)
            munmap(buffer, bufsize);
#endif

        int depth = [_display depth] / 8;
        // whole pixels, truncated as the window server does, or a fractional width shears every row
        int pixelsWide = (int)_frame.size.width, pixelsHigh = (int)_frame.size.height;
        bufsize = (size_t)depth * pixelsWide * pixelsHigh;
#if defined(__EMSCRIPTEN__)
        // in a page the window server is this process, its buffer is drawn into directly
        size_t served = 0;
        buffer = _windowServerWindowBuffer((int)_number, &served);
        if(buffer == NULL || served < bufsize) {
            buffer = NULL;
            return nil;
        }
        int shmfd = 0;
#else
        int shmfd = shm_open([shmPath cString], O_RDWR, 0600);

        if(shmfd >= 0) {
            /* The window server sizes this object from its own idea of the
             * window; drawing past the end of it corrupts unrelated heap. */
            struct stat shmInfo;

            if(fstat(shmfd, &shmInfo) == 0 && (size_t)shmInfo.st_size < (size_t)bufsize) {
                fprintf(stderr, "AppKit: window %d backing store too small: "
                        "shm %lld bytes, surface needs %zu (%gx%g)\n",
                        (int)_number, (long long)shmInfo.st_size, (size_t)bufsize,
                        _frame.size.width, _frame.size.height);
                fflush(stderr);
            }

            buffer = mmap(NULL, bufsize, PROT_WRITE|PROT_READ, MAP_SHARED, shmfd, 0);
            close(shmfd);
        }
        if(shmfd < 0 || buffer == MAP_FAILED) {
            buffer = NULL;
            return nil;
        }
#endif

        O2ColorSpaceRef colorSpace = O2ColorSpaceCreateDeviceRGB();
        O2Surface *surface = [[O2Surface alloc] initWithBytes:buffer
                width:pixelsWide height:pixelsHigh
                bitsPerComponent:8 bytesPerRow:4*pixelsWide colorSpace:colorSpace
                bitmapInfo:kO2BitmapByteOrder32Little|kCGImageAlphaPremultipliedFirst];
        _context = [[O2WindowContextClass([O2Context_builtin_FT class]) alloc] initWithSurface:surface flipped:NO];
        {
            static BOOL resetHandlerSet;

            if(!resetHandlerSet && [(id)_context isKindOfClass:[O2Context_gles class]]){
                resetHandlerSet=YES;
                O2GLESDeviceSetResetHandler(O2GLESDeviceShared(),NSWindowGPUWasReset);
            }
        }
        // a new backing store holds nothing the window server has seen
        _damageFull = YES;
        // the context keeps its own references, without these every window leaked its surface
        [surface release];
        O2ColorSpaceRelease(colorSpace);

        /* +currentContext is not owned by us; releasing it frees a context
         * that is still held by the autorelease pool, which then faults on a
         * zeroed isa when it drains. */
        NSGraphicsContext *gc =
            [NSGraphicsContext graphicsContextWithGraphicsPort:_context flipped:NO];
        /* Only when nothing is current: a window made while another one draws, such as the cache behind an
         * NSImage lockFocus inside a drawRect:, otherwise took over the rest of that drawing. */
        if([NSGraphicsContext currentContext] == nil)
            [NSGraphicsContext setCurrentContext:gc];
        NSValue *key = [NSValue valueWithPointer:[NSThread currentThread]];
        [_threadToContext setObject:gc forKey:key];
    }
    return _context;
}

-(CGContextRef)cgContext {
    return [self createCGContextIfNeeded];
}

-(void)setStyleMask:(NSUInteger)mask {
    NSUInteger oldMask=_styleMask;
    _styleMask=PDThemeStyleMask(mask);
    mask=_styleMask;
    if(((oldMask ^ mask) & NSFullScreenWindowMask) && !_inServerConfigure)
     [self _updateWSState];
    // a borderless window has no menu strip, left in it would add its height to the full screen size
    [self _pdSetMenuStrip:PDInWindowMenusActive() && [self _pdWantsMenuStrip]];
    [_backgroundView resizeSubviewsWithOldSize:[_backgroundView frame].size];
    [_backgroundView setNeedsDisplay:YES];
}

-(void)postNotificationName:(NSString *)name {
   [[NSNotificationCenter defaultCenter] postNotificationName:name
     object:self];
}

/* FIXME: I have no idea why this is using a different store for the context
 * than is used in NSGraphicsContext.m. _threadToContext only seems to be
 * used here. Leave it for now but also set the other one, because NSThemeFrame
 * and others use that.
 */
-(NSGraphicsContext *)graphicsContext {
   NSValue           *key=[NSValue valueWithPointer:[NSThread currentThread]];
   NSGraphicsContext *result=[_threadToContext objectForKey:key];

   if(result==nil){
    result=[NSGraphicsContext graphicsContextWithWindow:self];
    [_threadToContext setObject:result forKey:key];

    /* Deliberately not made current here. Asking one window for its context
     * used to repoint the process-wide current context, which is not ideal. */
   }

   return result;
}

-(NSDictionary *)deviceDescription {
   NSValue *resolution=[NSValue valueWithSize:NSMakeSize(96.0,96.0)];
   NSValue *size=[NSValue valueWithSize:[self frame].size];

   return [NSDictionary dictionaryWithObjectsAndKeys:
    resolution,NSDeviceResolution,
    NSDeviceRGBColorSpace,NSDeviceColorSpaceName,
    [NSNumber numberWithInt:8],NSDeviceBitsPerSample,
    [NSNumber numberWithBool:YES],NSDeviceIsScreen,
    size,NSDeviceSize,
    nil];
}

-(void *)windowRef {
   NSUnimplementedMethod();
   return NULL;
}

-(BOOL)allowsConcurrentViewDrawing {
   return _allowsConcurrentViewDrawing;
}

-(void)setAllowsConcurrentViewDrawing:(BOOL)allows {
   _allowsConcurrentViewDrawing=allows;
}

-(NSView *)contentView {
   return _contentView;
}

// the view that fills the window: an app may override contentView to answer one inside it
-(NSView *)_pdContentView {
   return _contentView;
}

-(id)delegate {
   return _delegate;
}

-(NSString *)title {
   return _title;
}

-(NSString *)representedFilename {
   return _representedFilename;
}

-(NSURL *)representedURL {
   return _representedURL;
}

-(NSInteger)level {
   return _level;
}
-(void)setLevel:(NSInteger)value {
    if(_level==value)
     return;

    _level = value;
    [self _updateWSState];

    /* A level change can move the window between a layer-shell surface and an
     * xdg_toplevel, and the surface's role is rebuilt to do it. The buffer
     * survives but nothing has drawn into it since, so ask for a redisplay -
     * otherwise the window is present, correctly placed, and blank. */
    if([self isVisible]){
     [_backgroundView setNeedsDisplay:YES];
     [self displayIfNeeded];
     [self flushWindow];
    }
}

-(NSRect)frame {
   return _frame;
}

-(NSWindowStyleMask)styleMask {
   return _styleMask;
}

-(NSBackingStoreType)backingType {
   return _backingType;
}

-(NSWindowBackingLocation)preferredBackingLocation {
   NSUnimplementedMethod();
   return 0;
}

-(void)setPreferredBackingLocation:(NSWindowBackingLocation)location {
   NSUnimplementedMethod();
}

-(NSWindowBackingLocation)backingLocation {
   NSUnimplementedMethod();
   return 0;
}

-(NSSize)minSize {
   return _minSize;
}

-(NSSize)maxSize {
   return _maxSize;
}

-(NSSize)contentMinSize {
   return _contentMinSize;
}

-(NSSize)contentMaxSize {
   return _contentMaxSize;
}

-(BOOL)isOneShot {
   return _isOneShot;
}

-(BOOL)isOpaque {
   return _isOpaque;
}

-(BOOL)hasDynamicDepthLimit {
   return _dynamicDepthLimit;
}

-(BOOL)isReleasedWhenClosed {
   return _releaseWhenClosed;
}

-(BOOL)preventsApplicationTerminationWhenModal {
   return _preventsApplicationTerminationWhenModal;
}

-(void)setPreventsApplicationTerminationWhenModal:(BOOL)prevents {
   _preventsApplicationTerminationWhenModal=prevents;
}

-(BOOL)hidesOnDeactivate {
   return _hidesOnDeactivate;
}

-(BOOL)worksWhenModal {
    // We do work when we're running a modal session
    return (_sheetContext && [_sheetContext modalSession] != nil);
}

-(BOOL)isSheet {
  return (_styleMask&NSDocModalWindowMask)?YES:NO;
}

-(BOOL)acceptsMouseMovedEvents {
   return _acceptsMouseMovedEvents;
}

-(BOOL)isExcludedFromWindowsMenu {
   return _excludedFromWindowsMenu;
}

-(BOOL)isAutodisplay {
   return _isAutodisplay;
}

-(BOOL)isFlushWindowDisabled {
   return _isFlushWindowDisabled;
}

-(NSString *)frameAutosaveName {
   return _autosaveFrameName;
}

-(BOOL)hasShadow {
   return _hasShadow;
}

-(BOOL)ignoresMouseEvents {
   return _ignoresMouseEvents;
}

-(NSSize)aspectRatio {
   return NSMakeSize(1.0,_resizeIncrements.height/_resizeIncrements.width);
}

-(NSSize)contentAspectRatio {
   return NSMakeSize(1.0,_contentResizeIncrements.height/_contentResizeIncrements.width);
}

-(BOOL)autorecalculatesKeyViewLoop {
    return _autorecalculatesKeyViewLoop;
}

-(BOOL)canHide {
   return _canHide;
}

-(BOOL)canStoreColor {
   return _canStoreColor;
}

-(BOOL)showsResizeIndicator {
   return _showsResizeIndicator;
}

-(BOOL)showsToolbarButton {
   return _showsToolbarButton;
}

-(BOOL)displaysWhenScreenProfileChanges {
   return _displaysWhenScreenProfileChanges;
}

-(BOOL)isMovableByWindowBackground {
   return _isMovableByWindowBackground;
}

-(NSWindowTitleVisibility)titleVisibility {
   return _titleVisibility;
}

-(BOOL)titlebarAppearsTransparent {
   return _titlebarAppearsTransparent;
}

-(NSWindowToolbarStyle)toolbarStyle {
   return _toolbarStyle;
}

-(BOOL)allowsToolTipsWhenApplicationIsInactive {
   return _allowsToolTipsWhenApplicationIsInactive;
}

-(NSImage *)miniwindowImage {
   return _miniwindowImage;
}

-(NSString *)miniwindowTitle {
   return _miniwindowTitle;
}

// each window keeps its own tile, made on first use (Wine's winemac asks every window for one)
static char dockTileKey;

-(NSDockTile *)dockTile {
   NSDockTile *tile=objc_getAssociatedObject(self,&dockTileKey);

   if(tile==nil){
      tile=[[[NSDockTile alloc] initWithOwner:self] autorelease];
      objc_setAssociatedObject(self,&dockTileKey,tile,OBJC_ASSOCIATION_RETAIN);
   }
   return tile;
}

-(NSColor *)backgroundColor {
   return _backgroundColor;
}

-(CGFloat)alphaValue {
   return _alphaValue;
}

-(NSWindowDepth)depthLimit {
   return 0;
}

-(NSSize)resizeIncrements {
   return _resizeIncrements;
}

-(NSSize)contentResizeIncrements {
   return _contentResizeIncrements;
}

-(BOOL)preservesContentDuringLiveResize {
   return NO;
}

-(NSToolbar *)toolbar {
    return _toolbar;
}

-(NSView *)initialFirstResponder {
   return _initialFirstResponder;
}

-(void)removeObserver:(NSString *)name selector:(SEL)selector {
    if([_delegate respondsToSelector:selector]){
     [[NSNotificationCenter defaultCenter] removeObserver:_delegate
       name:name object:self];
    }
}

-(void)addObserver:(NSString *)name selector:(SEL)selector {
    if([_delegate respondsToSelector:selector]){
     [[NSNotificationCenter defaultCenter] addObserver:_delegate
       selector:selector name:name object:self];
    }
}

-(void)setDelegate:delegate {
   struct {
    NSString *name;
    SEL       selector;
   } notes[]={
    { NSWindowDidBecomeKeyNotification,@selector(windowDidBecomeKey:) },
    { NSWindowDidBecomeMainNotification,@selector(windowDidBecomeMain:) },
    { NSWindowDidDeminiaturizeNotification,@selector(windowDidDeminiaturize:) },
    { NSWindowDidMiniaturizeNotification,@selector(windowDidMiniaturize:) },
    { NSWindowDidMoveNotification,@selector(windowDidMove:) },
    { NSWindowDidResignKeyNotification,@selector(windowDidResignKey:) },
    { NSWindowDidResignMainNotification,@selector(windowDidResignMain:) },
    { NSWindowDidResizeNotification,@selector(windowDidResize:) },
    { NSWindowWillStartLiveResizeNotification,@selector(windowWillStartLiveResize:) },
    { NSWindowDidEndLiveResizeNotification,@selector(windowDidEndLiveResize:) },
    { NSWindowDidUpdateNotification,@selector(windowDidUpdate:) },
    { NSWindowWillCloseNotification,@selector(windowWillClose:) },
    { NSWindowWillMiniaturizeNotification,@selector(windowWillMiniaturize:) },
    { NSWindowWillMoveNotification,@selector(windowWillMove:) },
    // SDL waits in a loop until its delegate hears that full screen is reached
    { NSWindowWillEnterFullScreenNotification,@selector(windowWillEnterFullScreen:) },
    { NSWindowDidEnterFullScreenNotification,@selector(windowDidEnterFullScreen:) },
    { NSWindowWillExitFullScreenNotification,@selector(windowWillExitFullScreen:) },
    { NSWindowDidExitFullScreenNotification,@selector(windowDidExitFullScreen:) },
    { nil, NULL }
   };
   int i;

   if(_delegate!=nil)
    for(i=0;notes[i].name!=nil;i++)
     [self removeObserver:notes[i].name selector:notes[i].selector];

   _delegate=delegate;

   for(i=0;notes[i].name!=nil;i++)
    [self addObserver:notes[i].name selector:notes[i].selector];
}

-(void)_makeSureIsOnAScreen {
   if(_makeSureIsOnAScreen && [self isVisible] && ![self isMiniaturized]){
    if(!(_styleMask & NSTitledWindowMask) || _level > NSNormalWindowLevel){
     _makeSureIsOnAScreen=NO;
     return;
    }

    NSRect   frame=_frame;
    NSArray *screens=[NSScreen screens];
    NSInteger      i,count=[screens count];
    BOOL     changed=NO;

    BOOL     tooFarLeft=YES,tooFarRight=YES,tooFarUp=YES,tooFarDown=YES;
    float    leastX=0,maxX=0,leastY=0,maxY=0;

    for(i=0;i<count;i++){
     NSRect check=[[screens objectAtIndex:i] frame];

     if(NSMaxX(frame)>check.origin.x+20)
      tooFarLeft=NO;
     if(frame.origin.x<NSMaxX(check)-20)
      tooFarRight=NO;
     if(frame.origin.y<NSMaxY(check)-20)
      tooFarUp=NO;
     if(NSMaxY(frame)>check.origin.y+20)
      tooFarDown=NO;

     if(check.origin.x<leastX)
      leastX=check.origin.x;
     if(check.origin.y<leastY)
      leastY=check.origin.y;
     if(NSMaxX(check)>maxX)
      maxX=NSMaxX(check);
     if(NSMaxY(check)>maxY)
      maxY=NSMaxY(check);
    }

    if(tooFarLeft){
     frame.origin.x=(leastX+20)-frame.size.width;
     changed=YES;
    }
    if(tooFarRight){
     frame.origin.x=maxX-20;
     changed=YES;
    }
    if(tooFarUp){
     frame.origin.y=(maxY-20)-frame.size.height;
     changed=YES;
    }
    if(tooFarDown){
     changed=YES;
     frame.origin.y=(leastY+20)-frame.size.height;
    }

       if(changed){
        [self setFrame:frame display:YES];
       }

    _makeSureIsOnAScreen=NO;
   }
}

-(void)setFrame:(NSRect)frame display:(BOOL)display {
   [self setFrame:frame display:display animate:NO];
}

- (void)_animateWithContext:(NSWindowAnimationContext *)context
{
    NSRect frame = [self frame];
    NSDictionary *userInfo = [NSDictionary dictionaryWithObjectsAndKeys:context, @"NSWindowAnimationContext", nil];

    if (_animationContext == nil)
        _animationContext = [context retain];

    if (_animationContext != context)
        [NSException raise:NSInvalidArgumentException
                    format:@"-[%@ %@]: attempt to animate frame while animation still in progress",
            [self class], NSStringFromSelector(_cmd)];

    [[NSNotificationCenter defaultCenter] postNotificationName:NSWindowWillAnimateNotification object:self userInfo:userInfo];

    [context decrement];

    if ([context stepCount] > 0) {
        frame.origin.x += [context stepRect].origin.x;
        frame.origin.y += [context stepRect].origin.y;
        frame.size.width += [context stepRect].size.width;
        frame.size.height += [context stepRect].size.height;
    }
    else
        frame = [context targetRect];

    [self setFrame:frame display:[context display]];

    [[NSNotificationCenter defaultCenter] postNotificationName:NSWindowAnimatingNotification object:self userInfo:userInfo];

    if ([context stepCount] > 0) {
        [self performSelector:_cmd withObject:context afterDelay:[context stepInterval]];
    }
    else {
        [[NSNotificationCenter defaultCenter] postNotificationName:NSWindowDidAnimateNotification object:self userInfo:userInfo];

        [_animationContext release];
        _animationContext = nil;
#if 0
        if ([_backgroundView cachesImageForAnimation])
            [_backgroundView invalidateCachedImage];
#endif
    }
}

- (NSWindowAnimationContext *)_animationContext
{
    return _animationContext;
}

-(void)invalidateContextsWithNewSize:(NSSize)size forceRebuild:(BOOL)forceRebuild {
#if 0
    O2Image *snapshot = nil;
    if(_context)
        snapshot = O2BitmapContextCreateImage(_context);
    NSSize oldSize = _frame.size;
#endif

    if(!NSEqualSizes(_frame.size,size) || forceRebuild) {
        _frame.size = size;
        [self _updateWSState];

        [_threadToContext removeAllObjects];

        [_context release];
        _context = nil;
        [self cgContext];
        //[_caContext release];
        //_caContext = NULL;
        //CGLReleaseContext(_cglContext);
        //_cglContext = NULL;
        //[self createCGLContextObjIfNeeded];
    }

    [self cgContext];

#if 0
    if(snapshot) {
        [_context drawImage:snapshot inRect:NSMakeRect(0,0,oldSize.width,oldSize.height)];
        [snapshot release];
    }
#endif

    //CGLSurfaceResize(_cglContext, size.width, size.height);
}

-(void)invalidateContextsWithNewSize:(NSSize)size {
    [self invalidateContextsWithNewSize:size forceRebuild:NO];
}

-(void)invalidate {
    [_threadToContext removeAllObjects];
}


-(void)setFrame:(NSRect)newFrame display:(BOOL)display animate:(BOOL)animate  {
    [self setFrame:newFrame display:display animate:animate tellWS:YES];
}

// set while a compositor configure resizes the window, main thread only
static BOOL _inServerConfigure;

-(void)setFrame:(NSRect)newFrame display:(BOOL)display animate:(BOOL)animate tellWS:(BOOL)tellWS {
    // an app frame other than the zoomed one leaves zoom, as on macOS, so the compositor stops maximising
    if (tellWS && _isZoomed && !_inServerConfigure && !NSEqualRects(newFrame, [self zoomedFrame])) {
       if (getenv("PD_EVENT_TRACE"))
          fprintf(stderr,"PD-EVENT unzoom %p for app frame\n",self);
       _isZoomed = NO;
       [self _updateWSState];
    }
    if (getenv("PD_EVENT_TRACE"))
       fprintf(stderr,"PD-EVENT setFrame %s %p {%g,%g %gx%g} visible {%g,%g %gx%g}\n",object_getClassName(self),self,newFrame.origin.x,newFrame.origin.y,newFrame.size.width,newFrame.size.height,
        NSMinX([[NSScreen mainScreen] visibleFrame]),NSMinY([[NSScreen mainScreen] visibleFrame]),NSWidth([[NSScreen mainScreen] visibleFrame]),NSHeight([[NSScreen mainScreen] visibleFrame]));
    if (NSEqualSizes([self minSize], NSMakeSize(0, 0)) == NO) {
       newFrame.size.width = MAX(NSWidth(newFrame), [self minSize].width);
       newFrame.size.height = MAX(NSHeight(newFrame), [self minSize].height);
    }

    if (getenv("PD_EVENT_TRACE"))
       fprintf(stderr,"PD-EVENT setFrame limits min %gx%g max %gx%g\n",[self minSize].width,[self minSize].height,[self maxSize].width,[self maxSize].height);
    // a limit of zero or less is no limit
    if (NSEqualSizes([self maxSize], NSMakeSize(FLT_MAX, FLT_MAX)) == NO) {
       if ([self maxSize].width > 0)
          newFrame.size.width = MIN(NSWidth(newFrame), [self maxSize].width);
       if ([self maxSize].height > 0)
          newFrame.size.height = MIN(NSHeight(newFrame), [self maxSize].height);
    }

    BOOL didSize=NSEqualSizes(newFrame.size,_frame.size)?NO:YES;
    BOOL didMove=NSEqualPoints(newFrame.origin,_frame.origin)?NO:YES;

    _frame=newFrame;
    _makeSureIsOnAScreen=YES;

    if(didSize) {
        NSSize oldSize = [_backgroundView frame].size;
        [_backgroundView setFrameSize:_frame.size];
        [_backgroundView resizeSubviewsWithOldSize:oldSize];
        [self invalidateContextsWithNewSize:_frame.size forceRebuild:YES];
        [self resetCursorRects];
        [self saveFrameUsingName:_autosaveFrameName];
        [self postNotificationName:NSWindowDidResizeNotification];
    }

    if(didMove) {
        [self saveFrameUsingName:_autosaveFrameName];
        [self postNotificationName:NSWindowDidMoveNotification];
    }

    // Sync WS to our new geometry & position before redisplaying
    if(tellWS){
        [self _pdRememberSentSize:_frame.size];
        [self _updateWSState];
    }

    // If you setFrame:display:YES before rearranging views with only setFrame:
    // calls (which do not mark the view for display) Cocoa will properly
    // redisplay the views So, doing a hard display right here is not the right
    // thing to do, delay it

    if(display)
        [_backgroundView setNeedsDisplay:YES];

    if(animate && !PDDisplayOption(PDDisplayReduceMotion)) {
        NSWindowAnimationContext *context;

        context = [NSWindowAnimationContext contextToTransformWindow:self startRect:[self frame] targetRect:newFrame resizeTime:    [self animationResizeTime:newFrame] display:display];

        [self _animateWithContext:context];
    }

    [self _setSheetOriginAndFront];
    [_childWindows makeObjectsPerformSelector:@selector(_parentWindowDidChangeFrame:) withObject:self];
    [_drawers makeObjectsPerformSelector:@selector(parentWindowDidChangeFrame:) withObject:self];
}

-(void)setContentSize:(NSSize)size {
   NSRect frame,content=[self contentRectForFrameRect:[self frame]];

   content.size=size;

   frame=[self frameRectForContentRect:content];

   [self setFrame:frame display:YES];
}

-(void)setFrameOrigin:(NSPoint)point {
   NSRect frame=[self frame];

   frame.origin=point;
   [self setFrame:frame display:NO];
}

-(void)setFrameTopLeftPoint:(NSPoint)point {
   NSRect frame=[self frame];

   frame.origin.x=point.x;
   frame.origin.y=point.y-frame.size.height;

   [self setFrame:frame display:NO];
}

-(void)setMinSize:(NSSize)size {
   _minSize=size;
}

-(void)setMaxSize:(NSSize)size {
   _maxSize=size;
}

-(void)setContentMinSize:(NSSize)value {
   NSRect frame=[self frameRectForContentRect:NSMakeRect(0,0,value.width,value.height)];

   _contentMinSize=value;
   _minSize=frame.size;
}

-(void)setContentMaxSize:(NSSize)value {
   _contentMaxSize=value;
}

-(void)setContentBorderThickness:(CGFloat)thickness forEdge:(NSRectEdge)edge {
   if(edge>=0 && edge<4)
    _contentBorderThickness[edge]=thickness;
}

-(void)setMovable:(BOOL)movable {
   _isMovable=movable;
}

-(void)setBackingType:(NSBackingStoreType)value {
   _backingType=value;
}

-(void)setDynamicDepthLimit:(BOOL)value {
   _dynamicDepthLimit=value;
}

-(void)setOneShot:(BOOL)flag {
   _isOneShot=flag;
}

-(void)setReleasedWhenClosed:(BOOL)flag {
   _releaseWhenClosed=flag;
}

-(void)setHidesOnDeactivate:(BOOL)flag {
   _hidesOnDeactivate=flag;
}

-(void)setAcceptsMouseMovedEvents:(BOOL)flag {
   _acceptsMouseMovedEvents=flag;
}

-(void)setExcludedFromWindowsMenu:(BOOL)value {
   _excludedFromWindowsMenu=value;
}

-(void)setAutodisplay:(BOOL)value {
   _isAutodisplay=value;
}

-(void)setAutorecalculatesContentBorderThickness:(BOOL)automatic forEdge:(NSRectEdge)edge {
   if(edge>=0 && edge<4)
    _autorecalculatesContentBorderThickness[edge]=automatic;
}

-(BOOL)_isApplicationWindow {
   return (![self isKindOfClass:[NSPanel class]] && [self isVisible] && ![self isExcludedFromWindowsMenu])?YES:NO;
}

-(void)setTitle:(NSString *)title {
    // PD_WINDOW_TRACE: who titles a window, to find what creates a window nobody asked for
    if(getenv("PD_WINDOW_TRACE")){
     FILE *file=fopen("/tmp/pd-window.log","a");

     if(file!=NULL){
      fprintf(file,"PD-WINDOW %p %s title %s\n",self,object_getClassName(self),[title UTF8String]);
      for(NSString *frame in [NSThread callStackSymbols])
       fprintf(file,"    %s\n",[frame UTF8String]);
      fclose(file);
     }
    }
    title=[title copy];
    [_title release];
    _title=title;

    [_miniwindowTitle release];
    _miniwindowTitle=[title copy];

    NSString *winTitle;
    if(_isDocumentEdited)
        winTitle=[@"* " stringByAppendingString:_title];
    else
        winTitle = _title;

    [self _updateWSState];
    // the title bar is ours to draw, so a later title change has to repaint it
    [_backgroundView setNeedsDisplay:YES];

    if ([self _isApplicationWindow])
        [NSApp changeWindowsItem:self title:title filename:NO];
}

// the compositor's title and the title bar we draw, after the title or the edited state changed
-(void)_updatePlatformWindowTitle {
    [self _updateWSState];
    [_backgroundView setNeedsDisplay:YES];
}

-(void)setTitleWithRepresentedFilename:(NSString *)filename {
   [self setTitle:[NSString stringWithFormat:@"%@  --  %@",
      [filename lastPathComponent],
      [filename stringByDeletingLastPathComponent]]];

   if ([self _isApplicationWindow])
        [NSApp changeWindowsItem:self title:filename filename:YES];
}

-(void)setContentView:(NSView *)view {
   view=[view retain];
   if(_contentView!=nil)
    [view setFrame:[_contentView frame]];
   else
    [view setFrame:[self contentRectForFrameRect:[_backgroundView frame]]];
   // the content view always fills the window, whatever mask it was archived with
   [view setAutoresizingMask:NSViewWidthSizable|NSViewHeightSizable];

   [_contentView removeFromSuperview];
   [_contentView release];

   _contentView=view;

   [_backgroundView addSubview:_contentView];
}

-(void)setInitialFirstResponder:(NSView *)view {
    _initialFirstResponder = view;
}

-(void)setMiniwindowImage:(NSImage *)image {
   image=[image retain];
   [_miniwindowImage release];
   _miniwindowImage=image;
}

-(void)setMiniwindowTitle:(NSString *)title {
   title=[title copy];
   [_miniwindowTitle release];
   _miniwindowTitle=title;

   [self _updatePlatformWindowTitle];
}

/* Two colours are the same paint if their RGBA matches. NSColor has no
 * -isEqual:, and constructors like +clearColor return a fresh object each
 * call, so pointer comparison alone never matches. Falls back to "different"
 * if either colour cannot be expressed as RGBA, which keeps the old
 * behaviour rather than skipping a real change. */
static BOOL pdWindowColorsEqual(NSColor *a,NSColor *b) {
   if(a==b)
    return YES;
   if(a==nil || b==nil)
    return NO;

   NSColor *ra=[a colorUsingColorSpaceName:NSCalibratedRGBColorSpace];
   NSColor *rb=[b colorUsingColorSpaceName:NSCalibratedRGBColorSpace];

   if(ra==nil || rb==nil)
    return NO;

   CGFloat ar,ag,ab,aa,br,bg,bb,ba;

   [ra getRed:&ar green:&ag blue:&ab alpha:&aa];
   [rb getRed:&br green:&bg blue:&bb alpha:&ba];

   return ar==br && ag==bg && ab==bb && aa==ba;
}

-(void)setBackgroundColor:(NSColor *)color {
   if (color==nil) color = [NSColor windowBackgroundColor];

   // setting the colour it already has must not invalidate, or a draw that sets it loops for ever
   if(pdWindowColorsEqual(color,_backgroundColor))
    return;

   color=[color copy];
   [_backgroundColor release];
   _backgroundColor=color;
   [_backgroundView setNeedsDisplay:YES];
}

-(void)setAlphaValue:(CGFloat)value {
   if (!(value >= 0))
    value=0;
   else if (value > 1)
    value=1;
   _alphaValue=value;

   struct wsRPCWindowAlpha data = {
       { kWSWindowSetAlpha, sizeof(struct wsRPCWindowAlpha) - sizeof(struct wsRPCBase) },
       (int)_number, (uint32_t)(value * UINT32_MAX + 0.5)
   };
   _windowServerRPC(&data, sizeof(data), NULL, NULL);
}

-(void)_toolbarSizeDidChangeFromOldHeight:(CGFloat)oldHeight {
   CGFloat    newHeight,contentHeightDelta;
   NSView    *toolbarView=[_toolbar _view];
   NSUInteger mask=[[self contentView] autoresizingMask];
   NSRect     frame=[self frame];

   [_toolbar layoutFrameSizeWithWidth:NSWidth([[self _backgroundView] bounds])];
   newHeight=(_toolbar==nil)?0:[_toolbar visibleHeight];
   contentHeightDelta=newHeight-oldHeight;

   frame.size.height+=contentHeightDelta;
   frame.origin.y-=contentHeightDelta;

   NSPoint toolbarOrigin;
   NSRect backgroundBounds=[self _backgroundView].bounds;
   toolbarOrigin.x=backgroundBounds.origin.x;
   toolbarOrigin.y=NSMaxY([[self contentView] frame])-contentHeightDelta;
   [toolbarView setFrameOrigin:toolbarOrigin];

   [[self contentView] setAutoresizingMask:NSViewNotSizable];
   [self setFrame:frame display:NO animate:NO];

   [[self contentView] setAutoresizingMask:mask];
}

-(void)setToolbar:(NSToolbar *)toolbar {
   if(toolbar!=_toolbar){
    CGFloat oldHeight=0;

    toolbar=[toolbar retain];

    if(_toolbar!=nil){
     oldHeight=[_toolbar visibleHeight];
     [_toolbar _setWindow:nil];
     [[_toolbar _view] removeFromSuperview];
     [_toolbar release];
     [[self _backgroundView] setNeedsDisplay:YES];
    }

    _toolbar = toolbar;

    if(_toolbar!=nil){
     [_toolbar _setWindow:self];
     [[self _backgroundView] addSubview:[_toolbar _view]];
     [[self _backgroundView] setNeedsDisplay:YES];
    }
    // as on macOS 15 a new toolbar grows the frame by its whole band, the title bar's share included
    // for the unified styles, and the content keeps the rest
    // a saved frame has the toolbar's band in it, an app that sets the toolbar after its window came back would
    // make the window higher at every launch
    if(_toolbar!=nil && oldHeight==0 && [_toolbar isVisible] && _frameWasSaved && ![self isVisible]){
     [_toolbar layoutFrameSizeWithWidth:NSWidth([[self _backgroundView] bounds])];
     [[self _backgroundView] resizeSubviewsWithOldSize:[[self _backgroundView] frame].size];
    }
    else if(_toolbar!=nil && oldHeight==0 && [_toolbar isVisible] && !(_styleMask&NSFullSizeContentViewWindowMask)){
     CGFloat title=PDThemeMetric(@"windowTitleBarHeight");
     CGFloat grow=[self _pdToolbarInTitlebar] ? [self _pdChromeHeight] : [self _pdChromeHeight]-title;
     NSRect frame=[self frame];

     [_toolbar layoutFrameSizeWithWidth:NSWidth([[self _backgroundView] bounds])];
     frame.size.height+=grow;
     frame.origin.y-=grow;
     [self setFrame:frame display:NO animate:NO];
    }
    else
     [self _toolbarSizeDidChangeFromOldHeight:oldHeight];
   }
}

- (void)setDefaultButtonCell:(NSButtonCell *)buttonCell {
    [_defaultButtonCell autorelease];
    _defaultButtonCell = [buttonCell retain];
    [_defaultButtonCell setKeyEquivalent:@"\r"];
    [[_defaultButtonCell controlView] setNeedsDisplay:YES];
}

-(void)setWindowController:(NSWindowController *)value {
   _windowController=value;
/*
   Cocoa does not setReleasedWhenClosed:NO when setWindowController: is called.
   The NSWindowController class does setReleasedWhenClosed:NO in conjunction with setWindowController:

   However, there is one application (AC), which calls setWindowController: standalone and does
   _something else_ which also does setReleasedWhenClosed:NO. Perhaps some byproduct of NSDOcument, NSWindowController or NSWindow.
   THis hasn't been figured out yet. So, in the meantime we do setReleasedWhenClosed:NO since all cases which do call setWindowCOntroller: also
   want setReleasedWhenClosed:NO.
 */
   [self setReleasedWhenClosed:NO];
}

-(void)setDocumentEdited:(BOOL)flag {
   _isDocumentEdited=flag;
   [self _updatePlatformWindowTitle];
}

-(void)setContentAspectRatio:(NSSize)value {
   _resizeIncrements.width=1.0;
   _resizeIncrements.height=value.height/value.width;
}

-(void)setHasShadow:(BOOL)value {
   _hasShadow=value;
}

-(void)setIgnoresMouseEvents:(BOOL)value {
   struct wsRPCSimple data = {
       { kWSWindowSetIgnoresMouse, sizeof(struct wsRPCSimple) - sizeof(struct wsRPCBase) },
       (int)_number, value ? 1 : 0
   };

   if(getenv("PD_EVENT_TRACE"))
    fprintf(stderr,"PD-EVENT setIgnoresMouseEvents %d window %s %p number %ld\n",value,object_getClassName(self),self,(long)_number);
   _ignoresMouseEvents=value;
   _windowServerRPC(&data, sizeof(data), NULL, NULL);
}

static char mouseConfinementRectKey;

-(NSRect)mouseConfinementRect {
   NSValue *value=objc_getAssociatedObject(self,&mouseConfinementRectKey);

   return value!=nil ? [value rectValue] : NSZeroRect;
}

// the window server confines the pointer to the rect while the window has keyboard focus
-(void)setMouseConfinementRect:(NSRect)rect {
   struct wsRPCWindow data;

   memset(&data,0,sizeof(data));
   data.base.code=kWSWindowSetConfinement;
   data.base.len=sizeof(data)-sizeof(struct wsRPCBase);
   data.windowID=(int)_number;
   data.x=rect.origin.x;
   data.y=rect.origin.y;
   data.w=rect.size.width;
   data.h=rect.size.height;
   objc_setAssociatedObject(self,&mouseConfinementRectKey,[NSValue valueWithRect:rect],OBJC_ASSOCIATION_RETAIN);
   _windowServerRPC(&data,sizeof(data),NULL,NULL);
}

-(void)setAspectRatio:(NSSize)value {
   _resizeIncrements.width=1.0;
   _resizeIncrements.height=value.height/value.width;
}

-(void)setAutorecalculatesKeyViewLoop:(BOOL)value {
    _autorecalculatesKeyViewLoop=value;
}

-(void)setCanHide:(BOOL)value {
   _canHide=value;
}

-(void)setCanBecomeVisibleWithoutLogin:(BOOL)flag {
   _canBecomeVisibleWithoutLogin=flag;
}

/* Collection behaviour describes how a window relates to Spaces and to
 * app hiding. There are no Spaces under this window server, so the value is
 * recorded and reported back rather than acted on - a caller setting it is
 * expressing an intent that simply has nothing to apply to here. */
-(void)setCollectionBehavior:(NSWindowCollectionBehavior)behavior {
   _collectionBehavior=behavior;
}

-(void)setOpaque:(BOOL)value {
   _isOpaque=value;
}

-(void)setParentWindow:(NSWindow *)value {
   _parentWindow=value;
}

-(void)setPreservesContentDuringLiveResize:(BOOL)value {
  // _preservesContentDuringLiveResize=value;
}

-(void)setRepresentedFilename:(NSString *)value {
   value=[value copy];
   [_representedFilename release];
   _representedFilename=value;
}

-(void)setRepresentedURL:(NSURL *)newURL {
   newURL=[newURL copy];
   [_representedURL release];
   _representedURL=newURL;
}

-(void)setResizeIncrements:(NSSize)value {
   _resizeIncrements=value;
}

-(void)setShowsResizeIndicator:(BOOL)value {
   _showsResizeIndicator=value;
}

-(void)setShowsToolbarButton:(BOOL)value {
   _showsToolbarButton=value;
}

-(void)setContentResizeIncrements:(NSSize)value {
   _contentResizeIncrements=value;
}

-(void)setDepthLimit:(NSWindowDepth)value {
   _depthLimit=value;
}

-(void)setDisplaysWhenScreenProfileChanges:(BOOL)value {
   _displaysWhenScreenProfileChanges=value;
}

-(void)setMovableByWindowBackground:(BOOL)value {
   _isMovableByWindowBackground=value;
}

-(void)setTitleVisibility:(NSWindowTitleVisibility)value {
   _titleVisibility=value;
   // the automatic toolbar style is compact without a title
   [_backgroundView resizeSubviewsWithOldSize:[_backgroundView bounds].size];
   [_backgroundView setNeedsDisplay:YES];
}

// the title bar and the toolbar together, as tall as macOS 15 makes them for each toolbar style
-(CGFloat)_pdChromeHeight {
   CGFloat title=PDThemeMetric(@"windowTitleBarHeight");

   if(_toolbar==nil || ![_toolbar isVisible])
    return title;
   // under a theme's own title bar every toolbar is an expanded one
   switch(PDThemeMetric(@"windowTitleStripAlways") > 0 && _toolbarStyle!=NSWindowToolbarStylePreference ? NSWindowToolbarStyleExpanded : _toolbarStyle){
    case NSWindowToolbarStyleExpanded:
     // labels under the icons make the expanded toolbar taller
     return title+PDThemeMetric([_toolbar displayMode]==NSToolbarDisplayModeIconOnly ? @"toolbarExpandedHeight" : @"toolbarExpandedLabelHeight");
    case NSWindowToolbarStylePreference:
     return title+PDThemeMetric(@"toolbarPreferenceHeight");
    case NSWindowToolbarStyleUnified:
     return PDThemeMetric(@"windowUnifiedTitleBarHeight");
    case NSWindowToolbarStyleUnifiedCompact:
     return PDThemeMetric(@"windowCompactTitleBarHeight");
    default:
     return PDThemeMetric(_titleVisibility==NSWindowTitleHidden ? @"windowCompactTitleBarHeight" : @"windowUnifiedTitleBarHeight");
   }
}

static char titlebarBandKey;

// the band a full size window without a toolbar draws its own toolbar in, the lights centre in it, 0 when unset
-(CGFloat)_pdTitlebarBandHeight {
   return [objc_getAssociatedObject(self,&titlebarBandKey) doubleValue];
}

-(void)_pdSetTitlebarBandHeight:(CGFloat)height {
   objc_setAssociatedObject(self,&titlebarBandKey,height>0?@(height):nil,OBJC_ASSOCIATION_RETAIN);
   // the overlay that takes the button clicks is as tall as the band, so it is retiled with the buttons
   if([[self _backgroundView] respondsToSelector:@selector(_tileTitlebarAndRedisplay:)])
    [(NSThemeFrame *)[self _backgroundView] _tileTitlebarAndRedisplay:YES];
   else
    [[self _backgroundView] setNeedsDisplay:YES];
}

// the unified styles put the toolbar in the title bar's band, the others below it
-(BOOL)_pdToolbarInTitlebar {
   return _toolbar!=nil && [_toolbar isVisible] && _toolbarStyle!=NSWindowToolbarStyleExpanded && _toolbarStyle!=NSWindowToolbarStylePreference &&
    !(PDThemeMetric(@"windowTitleStripAlways") > 0);
}

// what the toolbar adds above the content, nothing when the content runs under the title bar
-(CGFloat)_pdToolbarConsumedHeight {
   if(_toolbar==nil || ![_toolbar isVisible] || (_styleMask&NSFullSizeContentViewWindowMask))
    return 0;
   return [self _pdChromeHeight]-PDThemeMetric(@"windowTitleBarHeight");
}

-(void)setTitlebarAppearsTransparent:(BOOL)value {
   _titlebarAppearsTransparent=value;
   [_backgroundView setNeedsDisplay:YES];
}

// the unified styles make the title bar as tall as a toolbar, with the lights centred in it
-(void)setToolbarStyle:(NSWindowToolbarStyle)value {
   _toolbarStyle=value;
   [_backgroundView resizeSubviewsWithOldSize:[_backgroundView bounds].size];
   [_backgroundView setNeedsDisplay:YES];
}

// a view drawn where the title bar would be starts the same compositor move the title bar does
// the compositor has no pointer confinement yet, so the rect is kept for callers to read back and the pointer stays free
// a double click there is a double click on the title bar, the frame view acts on AppleActionOnDoubleClick
-(void)performWindowDragWithEvent:(NSEvent *)event {
   if([event type]==NSLeftMouseDown && [event clickCount]==2 && [_backgroundView respondsToSelector:@selector(_titlebarDoubleClicked)])
    [_backgroundView performSelector:@selector(_titlebarDoubleClicked)];
   else
    [self requestMove:event];
}

-(void)setAllowsToolTipsWhenApplicationIsInactive:(BOOL)value {
   _allowsToolTipsWhenApplicationIsInactive=value;
}

-(BOOL)autorecalculatesContentBorderThicknessForEdge:(NSRectEdge)edge {
   return (edge>=0 && edge<4) ? _autorecalculatesContentBorderThickness[edge] : NO;
}

-(CGFloat)contentBorderThicknessForEdge:(NSRectEdge)edge {
   return (edge>=0 && edge<4) ? _contentBorderThickness[edge] : 0.;
}

-(NSString *)_autosaveFrameKeyWithName:(NSString *)name {
   return [NSString stringWithFormat:@"NSWindow frame %@ %@",name, NSStringFromRect([[self screen] frame])];
}

-(BOOL)setFrameUsingName:(NSString *)name {
   return [self setFrameUsingName:name force:NO];
}

-(BOOL)setFrameUsingName:(NSString *)name force:(BOOL)force {
   NSString *key=[self _autosaveFrameKeyWithName:name];
   NSString *value=[[NSUserDefaults standardUserDefaults] objectForKey:key];

   if([value length]==0)
    return NO;

   [self setFrameFromString:value];
   _frameWasSaved=YES;

   return YES;
}

-(void)_setFrameAutosaveNameNoIO:(NSString *)name {
   name=[name copy];
   [_autosaveFrameName release];
   _autosaveFrameName=name;
}

-(BOOL)setFrameAutosaveName:(NSString *)name {
   [self _setFrameAutosaveNameNoIO:name];

   [self setFrameUsingName:_autosaveFrameName];
   [self saveFrameUsingName:_autosaveFrameName];
   return YES;
}

-(void)postAwakeFromNib {
/*
  We  do this after awakeFromNib because a saved frame is also post awakeFromNib. If awakeFromNib modifies
  the windows adornments we need to wait until here to actually set it.
 */
   if([_autosaveFrameName length]>0){
    [self setFrameUsingName:_autosaveFrameName];
    [self saveFrameUsingName:_autosaveFrameName];
   }
}

-(void)saveFrameUsingName:(NSString *)name {
   if([name length]>0){
    NSString *key=[self _autosaveFrameKeyWithName:name];
    NSString *value=[self stringWithSavedFrame];

    [[NSUserDefaults standardUserDefaults] setObject:value forKey:key];
   }
}

-(void)setFrameFromString:(NSString *)value {
   NSRect rect=NSRectFromString(value);

   if(!NSIsEmptyRect(rect)){
    [self setFrame:rect display:YES];
   }
}

-(NSString *)stringWithSavedFrame {
   return NSStringFromRect([self frame]);
}

-(NSEventModifierFlags)resizeFlags {
   NSUnimplementedMethod();
   return 0;
}

-(CGFloat)userSpaceScaleFactor {
   return 1.0;
}

// device pixels per point: the screen's, or 1 off screen
-(CGFloat)backingScaleFactor {
   NSScreen *screen=[self screen];

   return screen!=nil ? [screen backingScaleFactor] : 1.0;
}

-(NSResponder *)firstResponder {
   if ([_firstResponder isKindOfClass:[NSDrawer class]])
    return [_firstResponder nextResponder];
   else
    return _firstResponder;
}

// the title bar's own close, minimize and zoom buttons, apps hide and move them for their own title bars
-(NSButton *)standardWindowButton:(NSWindowButton)value {
   NSView *frame = [self _backgroundView];

   if(![frame isKindOfClass:[NSThemeFrame class]])
      return nil;
   return [(NSThemeFrame *)frame _pdStandardButton:value];
}

-(NSButtonCell *)defaultButtonCell {
    return _defaultButtonCell;
}

-(NSWindow *)attachedSheet {
   return [_sheetContext sheet];
}

-(id)windowController {
   return _windowController;
}

-(NSArray *)drawers {
    return _drawers;
}

-(NSInteger)windowNumber {
    return _number;
}

-(NSInteger)gState {
   NSUnimplementedMethod();
   return 0;
}

-(NSScreen *)screen {
   NSArray  *screens=[NSScreen screens];
   NSInteger       i,count=[screens count];
   NSRect    mostRect=NSZeroRect;
   NSScreen *mostScreen=nil;

   for(i=0;i<count;i++){
    NSScreen *check=[screens objectAtIndex:i];
    NSRect    intersect=NSIntersectionRect([check frame],_frame);

    if(intersect.size.width*intersect.size.height>mostRect.size.width*mostRect.size.height){
     mostRect=intersect;
     mostScreen=check;
    }
   }

   return mostScreen;
}

-(NSScreen *)deepestScreen {
   return [self screen];
}

-(NSColorSpace *)colorSpace {
   return _colorSpace!=nil ? _colorSpace : [NSColorSpace sRGBColorSpace];
}

-(void)setColorSpace:(NSColorSpace *)newColorSpace {
   [newColorSpace retain];
   [_colorSpace release];
   _colorSpace=newColorSpace;
}

-(BOOL)isOnActiveSpace {
   // a single space
   return YES;
}

-(NSWindowSharingType)sharingType {
   return _sharingType;
}

-(void)setSharingType:(NSWindowSharingType)type {
   _sharingType=type;
}

-(BOOL)isDocumentEdited {
   return _isDocumentEdited;
}

-(BOOL)isZoomed {
    NSRect zoomedFrame = [self zoomedFrame];
    return NSEqualRects( _frame, zoomedFrame );
}

-(BOOL)isVisible {
   return _isVisible;
}

-(BOOL)isKeyWindow {
   return ([NSApp keyWindow]==self)?YES:NO;
}

-(BOOL)isMainWindow {
   return ([NSApp mainWindow]==self)?YES:NO;
}

-(BOOL)isMiniaturized {
    return _isMiniaturized;
}

-(void)setIsMiniaturized:(BOOL)miniaturized {
    if (miniaturized == _isMiniaturized)
        return;
    if (miniaturized)
        [self miniaturize:nil];
    else
        [self deminiaturize:nil];
}

-(BOOL)isMovable {
   return _isMovable;
}

-(BOOL)inLiveResize {
   return _isInLiveResize;
}

-(BOOL)canBecomeKeyWindow {
    // The NSWindow implementation returns YES if the window has a title bar, resize bar, or is a sheet
    return (_styleMask & (NSTitledWindowMask|NSResizableWindowMask|NSDocModalWindowMask)) != 0;
}

-(BOOL)canBecomeMainWindow {
    // The NSWindow implementation returns YES if the window is visible and has a title bar or a resize mechanism. Otherwise it returns NO
    return [self isVisible] && (_styleMask & (NSTitledWindowMask|NSResizableWindowMask));
}

-(BOOL)canBecomeVisibleWithoutLogin {
   return _canBecomeVisibleWithoutLogin;
}

-(NSWindowCollectionBehavior)collectionBehavior {
   return _collectionBehavior;
}

// None of these calls another: an app may replace one with a call to its counterpart, as FLTK does for old and new
// systems, and would then go round in circles
-(NSPoint)convertBaseToScreen:(NSPoint)point {
   return NSOffsetRect((NSRect){ point, NSZeroSize },[self frame].origin.x,[self frame].origin.y).origin;
}

-(NSPoint)convertScreenToBase:(NSPoint)point {
   return NSOffsetRect((NSRect){ point, NSZeroSize },-[self frame].origin.x,-[self frame].origin.y).origin;
}

-(NSRect)convertRectToScreen:(NSRect)rect {
   return NSOffsetRect(rect,[self frame].origin.x,[self frame].origin.y);
}

-(NSRect)convertRectFromScreen:(NSRect)rect {
   return NSOffsetRect(rect,-[self frame].origin.x,-[self frame].origin.y);
}

-(NSPoint)convertPointToScreen:(NSPoint)point {
   return NSOffsetRect((NSRect){ point, NSZeroSize },[self frame].origin.x,[self frame].origin.y).origin;
}

-(NSPoint)convertPointFromScreen:(NSPoint)point {
   return NSOffsetRect((NSRect){ point, NSZeroSize },-[self frame].origin.x,-[self frame].origin.y).origin;
}

// the window's own coordinates in pixels and back
-(NSRect)convertRectToBacking:(NSRect)rect {
   CGFloat scale=[self backingScaleFactor];

   return NSMakeRect(rect.origin.x*scale,rect.origin.y*scale,rect.size.width*scale,rect.size.height*scale);
}

-(NSRect)convertRectFromBacking:(NSRect)rect {
   CGFloat scale=[self backingScaleFactor];

   return NSMakeRect(rect.origin.x/scale,rect.origin.y/scale,rect.size.width/scale,rect.size.height/scale);
}

-(NSPoint)convertPointToBacking:(NSPoint)point {
   return [self convertRectToBacking:NSMakeRect(point.x,point.y,0,0)].origin;
}

-(NSPoint)convertPointFromBacking:(NSPoint)point {
   return [self convertRectFromBacking:NSMakeRect(point.x,point.y,0,0)].origin;
}

-(NSRect)frameRectForContentRect:(NSRect)contentRect {
   NSRect result=PDFrameRectForContentRectBorder(contentRect,[self styleMask]);

   if([_toolbar _view]!=nil && ![[_toolbar _view] isHidden])
    result.size.height+=[[_toolbar _view] frame].size.height;
   result.size.height+=[self _pdMenuStripExtra];
   if(!([self styleMask]&NSFullSizeContentViewWindowMask))
    result.size.height+=[self _pdBottomAccessoryHeight];

    return result;
}

-(NSRect)contentRectForFrameRect:(NSRect)frameRect {
   NSRect result=PDContentRectForFrameRectBorder(frameRect,[self styleMask]);

   if([_toolbar _view]!=nil && ![[_toolbar _view] isHidden])
    result.size.height-=[[_toolbar _view] frame].size.height;
   result.size.height-=[self _pdMenuStripExtra];
   if(!([self styleMask]&NSFullSizeContentViewWindowMask))
    result.size.height-=[self _pdBottomAccessoryHeight];

   return result;
}

-(NSRect)frameRectForContentRect:(NSRect)contentRect styleMask:(NSWindowStyleMask)styleMask {
   return [[self class] frameRectForContentRect:contentRect styleMask:styleMask];
}

-(NSRect)contentRectForFrameRect:(NSRect)frameRect styleMask:(NSWindowStyleMask)styleMask {
   return [[self class] contentRectForFrameRect:frameRect styleMask:styleMask];
}

// as documented this is about the top edge and the height only
-(NSRect)constrainFrameRect:(NSRect)rect toScreen:(NSScreen *)screen {
   NSRect visible=[screen visibleFrame];

   if(screen==nil || !(_styleMask & NSTitledWindowMask))
    return rect;
   if((_styleMask & NSResizableWindowMask) && NSHeight(rect)>NSHeight(visible)){
    rect.origin.y=NSMinY(visible);
    rect.size.height=NSHeight(visible);
   }
   if(NSMaxY(rect)>NSMaxY(visible))
    rect.origin.y=NSMaxY(visible)-NSHeight(rect);
   return rect;
}

-(NSWindow *)parentWindow {
   return _parentWindow;
}

-(NSArray *)childWindows {
   return _childWindows;
}

-(void)addChildWindow:(NSWindow *)child ordered:(NSWindowOrderingMode)ordered {
   if(_childWindows==nil)
    _childWindows=[NSMutableArray new];

   if(![_childWindows containsObject:child])
    [_childWindows addObject:child];
   [child setParentWindow:self];
   if(_isVisible)
    [child orderWindow:ordered relativeTo:[self windowNumber]];
}

-(void)removeChildWindow:(NSWindow *)child {
   [child orderOut:nil];
   [child setParentWindow:nil];
   [_childWindows removeObjectIdenticalTo:child];
}

-(void)_parentWindowDidClose:(NSWindow *)parent {
   [self orderOut:nil];
}

-(void)_parentWindowDidActivate:(NSWindow *)parent {
   [self orderWindow:NSWindowAbove relativeTo:[_parentWindow windowNumber]];
}

-(void)_parentWindowDidDeactivate:(NSWindow *)parent {
   [self orderWindow:NSWindowAbove relativeTo:[_parentWindow windowNumber]];
}

-(void)_parentWindowDidMiniaturize:(NSWindow *)parent {
   [self orderOut:nil];
}

-(void)_parentWindowDidChangeFrame:(NSWindow *)parent {
}

-(void)_parentWindowDidExitMove:(NSWindow *)parent {
   [self orderWindow:NSWindowAbove relativeTo:[_parentWindow windowNumber]];
}

-(BOOL)acceptsFirstResponder {
   return YES;
}

// the focus ring is drawn by the control, a field being edited has its editor as the first responder
static void redrawKeyboardFocus(id responder) {
   if([responder isKindOfClass:[NSText class]] && [[(NSText *)responder delegate] isKindOfClass:[NSControl class]])
    [(NSView *)[(NSText *)responder delegate] setNeedsDisplay:YES];
   else if([responder isKindOfClass:[NSControl class]])
    [(NSView *)responder setNeedsDisplay:YES];
}

-(BOOL)makeFirstResponder:(NSResponder *)responder {

   if([responder isKindOfClass:[NSControl class]] && [(NSControl *)responder currentEditor]!=nil &&
      _firstResponder==[(NSControl *)responder currentEditor])
    return YES;
   // endEditingFor: leaves a text field first responder with no editor, asking again starts editing
   if(_firstResponder==responder){
    if([responder isKindOfClass:[NSTextField class]] && [(NSControl *)responder currentEditor]==nil)
     [responder becomeFirstResponder];
    return YES;
   }

   if(PDDisplayOption(PDKeyboardNavigation))
    redrawKeyboardFocus(_firstResponder);
   if(![_firstResponder resignFirstResponder])
    return NO;

   _firstResponder=responder;

   if([_firstResponder becomeFirstResponder]){
    if(PDDisplayOption(PDKeyboardNavigation))
     redrawKeyboardFocus(_firstResponder);
    return YES;
   }

   _firstResponder=self;

   return NO;
}

/* Establishes the key view loop the first time the window is shown. */
-(void)_prepareInitialFirstResponder {
    if(!_hasBeenOnScreen){
        _hasBeenOnScreen=YES;

        // Ref. http://www.cocoadev.com/index.pl?KeyViewLoopGuidelines

        // If there is an initial first responder there is a manual key view loop and we don't calculate one
        if([self initialFirstResponder]!=nil)
            [self makeFirstResponder:[self initialFirstResponder]];
        else {
            // otherwise calculate one and set the first responder
            if ([self autorecalculatesKeyViewLoop]) {
                [self recalculateKeyViewLoop];
            }
            if([self firstResponder]==self)
                [self makeFirstResponder:[_contentView nextValidKeyView]];
        }
    }
}

/* Makes the receiver the key window, as the name says: the previous key window
   resigns and -becomeKeyWindow is invoked as a notification hook. This pair
   used to be the other way round, which left -makeKeyWindow merely preparing
   a responder chain and no window ever actually key. */
-(void)makeKeyWindow {
   // as on macOS a window off screen does not take key, it gets it when ordered in
   if([self isKeyWindow] || !_isVisible)
    return;

   NSWindow *previous=[NSApp keyWindow];

   [self _prepareInitialFirstResponder];

// Become key window before the previous key window resigns so that the new key window is valid
// before NSWindowDidResignKeyNotification is sent.
   [NSApp _setKeyWindow:self];

   [previous resignKeyWindow];
   [self becomeKeyWindow];
}

-(void)makeMainWindow {
   [self becomeMainWindow];
}

/* The compositor decides which surface holds keyboard focus, so follow it:
   these are driven from the window-server receive loop, hopped to the main
   thread because key state is not safe to touch from that thread. */
// asks the compositor to blur what is behind the window, inside its edges less inset and rounded by radius
-(void)_setBackgroundBlurInset:(CGFloat)inset radius:(CGFloat)radius {
   struct wsRPCSimple data = {
       { kWSWindowSetBlur, sizeof(struct wsRPCSimple) - sizeof(struct wsRPCBase) },
       (int)_number, 1, (int)inset, (int)radius
   };

   _windowServerRPC(&data, sizeof(data), NULL, NULL);
}

-(void)_serverDidGiveKeyFocus {
   // the compositor raises the window it focuses
   [self _orderRelativeToWindow:0 above:YES];
   if([self canBecomeKeyWindow] && ![self isKeyWindow])
    [self makeKeyWindow];
   [NSApp _menuBarActivateWindow:self];
   [NSApp _serverFocusWindow:self gained:YES];
   // this arrives as a queued call, not an event, so nothing else would repaint the lights
   [self displayIfNeeded];
}

-(void)_serverDidTakeKeyFocus {
   if([self isKeyWindow]){
    [NSApp _setKeyWindow:nil];
    [self resignKeyWindow];
   }
   [NSApp _serverFocusWindow:self gained:NO];
   [self displayIfNeeded];
}

static char sentSizesKey;

// the last sizes this window gave the compositor, its configures can arrive after the window has moved on
-(void)_pdRememberSentSize:(NSSize)size {
   NSMutableArray *sizes=objc_getAssociatedObject(self,&sentSizesKey);

   if(sizes==nil){
    sizes=[NSMutableArray array];
    objc_setAssociatedObject(self,&sentSizesKey,sizes,OBJC_ASSOCIATION_RETAIN);
   }
   [sizes addObject:[NSValue valueWithSize:size]];
   if([sizes count]>8)
    [sizes removeObjectAtIndex:0];
}

// a configure that repeats a size the window had before and no longer has is the compositor catching up
// a zoomed window asked the compositor for its size, so zooming a second time takes the size it left before
-(BOOL)_pdIsStaleConfigureSize:(NSSize)size {
   if(NSEqualSizes(size,_frame.size) || _isZoomed)
    return NO;
   for(NSValue *sent in objc_getAssociatedObject(self,&sentSizesKey))
    if(NSEqualSizes([sent sizeValue],size))
     return YES;
   return NO;
}

// a tiling compositor picks the size, the top edge stays put in Cocoa's bottom-left coordinates
-(void)_serverDidConfigureSize:(NSValue *)value {
   NSSize size=[value sizeValue];
   NSRect frame=[self frame];

   // as on macOS a window off screen keeps the size the app gave it, and a stale echo is not a new size
   if(!_isVisible || [self _pdIsStaleConfigureSize:size])
    return;

   // clamped before the top edge is kept, -setFrame: would clamp after and move the top instead
   size.width=MAX(size.width,[self minSize].width);
   size.height=MAX(size.height,[self minSize].height);
   if([self maxSize].width>0)
    size.width=MIN(size.width,[self maxSize].width);
   if([self maxSize].height>0)
    size.height=MIN(size.height,[self maxSize].height);
   // a compositor that leaves a side to the window sends zero for it
   if(size.width<=0)
    size.width=frame.size.width;
   if(size.height<=0)
    size.height=frame.size.height;
   // a fullscreen window takes the compositor size whatever its style
   if(!(_styleMask&(NSResizableWindowMask|NSFullScreenWindowMask)) || NSEqualSizes(size,frame.size))
    return;

   frame.origin.y+=frame.size.height-size.height;
   frame.size=size;
   // a maximised window fills the usable area, which is the zoomed frame
   if(_isZoomed && NSEqualSizes(size,[self zoomedFrame].size))
    frame=[self zoomedFrame];
   _inServerConfigure=YES;
   [self setFrame:frame display:YES];
   _inServerConfigure=NO;
}

// the compositor placed the window, value is its top left in screen coordinates counted from the top
// only the local frame changes, telling the server would move it again
-(void)_serverDidMoveTo:(NSValue *)value {
   NSPoint topLeft=[value pointValue];
   // counted from the top of the display at 0,0, whichever screen the window is on
   NSRect screen=[[[NSScreen screens] objectAtIndex:0] frame];
   NSPoint origin=NSMakePoint(topLeft.x,NSMaxY(screen)-topLeft.y-_frame.size.height);

   if(NSEqualPoints(origin,_frame.origin))
    return;
   _frame.origin=origin;
   [self postNotificationName:NSWindowDidMoveNotification];
}

/* Invoked once the window has become key; call -makeKeyWindow to make it so. */
-(void)becomeKeyWindow {
   if(_firstResponder!=self && [_firstResponder respondsToSelector:_cmd])
    [_firstResponder performSelector:_cmd];

   // cursor rects are only live in the key window, so they are built as it becomes key
   [self resetCursorRects];

   // the frame greys its traffic lights and title while the window is not key
   [self _redrawForKeyChange];
   [self postNotificationName:NSWindowDidBecomeKeyNotification];
}

-(void)resignKeyWindow {
   if(_firstResponder!=self && [_firstResponder respondsToSelector:_cmd])
    [_firstResponder performSelector:_cmd];

   [self _redrawForKeyChange];
   [self postNotificationName:NSWindowDidResignKeyNotification];
}

// a full-size content view and the lights above it cover the frame, so they repaint with it
-(void)_redrawForKeyChange {
   [_backgroundView setNeedsDisplay:YES];
   for(NSView *view in [_backgroundView subviews])
    [view setNeedsDisplay:YES];
}

-(void)becomeMainWindow {
    if([self isMainWindow])
        return;

    NSWindow *mainWindow=[NSApp mainWindow];
    [NSApp _setMainWindow:self];
    [mainWindow resignMainWindow];

    [self postNotificationName:NSWindowDidBecomeMainNotification];
}

-(void)resignMainWindow {
    [self postNotificationName:NSWindowDidResignMainNotification];
}

- (NSTimeInterval)animationResizeTime:(NSRect)frame {
    return 0.20;
}

// the direction of the key view change in progress, which the new first responder may ask for
static NSSelectionDirection pdKeyViewDirection=NSDirectSelection;

// a window built in code has no key view loop until someone presses Tab. It is made anew each time, as nothing tells
// when its views come and go
static char madeKeyViewLoopKey;

-(BOOL)_pdMakesKeyViewLoop {
   if(objc_getAssociatedObject(self,&madeKeyViewLoopKey)!=nil)
    return YES;
   if(_autorecalculatesKeyViewLoop || _initialFirstResponder!=nil)
    return NO;
   for(_NSKeyViewPosition *position in [_NSKeyViewPosition sortedKeyViewPositionsWithView:_contentView])
    if([[position view] nextKeyView]!=nil)
     return NO;
   objc_setAssociatedObject(self,&madeKeyViewLoopKey,@YES,OBJC_ASSOCIATION_RETAIN);
   return YES;
}

-(BOOL)_pdSelectKeyViewFrom:(NSView *)view backwards:(BOOL)backwards {
   BOOL all=PDDisplayOption(PDKeyboardNavigation), made=[self _pdMakesKeyViewLoop];
   NSView *next=view;
   int left=10000; // a loop made by hand need not come back to where it started

   if(!all && !made)
    return NO;
   if(made)
    [self recalculateKeyViewLoop];
   while((next=backwards ? [next previousKeyView] : [next nextKeyView])!=nil && next!=view && left-->0){
    if(![next canBecomeKeyView] || [next window]!=self || ([next isKindOfClass:[NSText class]] && [(NSText *)next isFieldEditor]))
     continue;
    // without keyboard navigation Tab stops where something is typed, as nothing else shows it has the keyboard
    if([next isKindOfClass:[NSControl class]] && (![(NSControl *)next isEnabled] ||
       (!all && ![next isKindOfClass:[NSTextField class]] && ![next isKindOfClass:[NSTableView class]])))
     continue;
    break;
   }
   if(left<0)
    next=nil;
   pdKeyViewDirection=backwards ? NSSelectingPrevious : NSSelectingNext;
   [self makeFirstResponder:next!=nil ? next : view];
   pdKeyViewDirection=NSDirectSelection;
   if(all && next!=nil)
    [next scrollRectToVisible:[next bounds]];
   return YES;
}

-(void)selectNextKeyView:sender {
   if([_firstResponder isKindOfClass:[NSView class]]){
    NSView *view=(NSView *)_firstResponder;

    [self selectKeyViewFollowingView:view];
   }
   else
    [self _pdSelectKeyViewFrom:_contentView backwards:NO];
}

-(void)selectPreviousKeyView:sender {
   if([_firstResponder isKindOfClass:[NSView class]]){
    NSView *view=(NSView *)_firstResponder;

    [self selectKeyViewPrecedingView:view];
   }
   else
    [self _pdSelectKeyViewFrom:_contentView backwards:YES];
}

-(void)selectKeyViewFollowingView:(NSView *)view {
   if([self _pdSelectKeyViewFrom:view backwards:NO])
    return;

   NSView *next=[view nextValidKeyView];

   pdKeyViewDirection=NSSelectingNext;
   [self makeFirstResponder:next];
   pdKeyViewDirection=NSDirectSelection;
}

-(void)selectKeyViewPrecedingView:(NSView *)view {
   if([self _pdSelectKeyViewFrom:view backwards:YES])
    return;

   NSView *next=[view previousValidKeyView];

   pdKeyViewDirection=NSSelectingPrevious;
   [self makeFirstResponder:next];
   pdKeyViewDirection=NSDirectSelection;
}

-(void)recalculateKeyViewLoopIfNeeded {
    if(YES){
      //  _needsKeyViewLoop=NO;

        NSArray *sorted=[_NSKeyViewPosition sortedKeyViewPositionsWithView:_contentView];
        NSUInteger i,count=[sorted count];

        for(i=0;i<count;i++){
            _NSKeyViewPosition *position=[sorted objectAtIndex:i];

            if(i+1<count){
                [[position view] setNextKeyView:[[sorted objectAtIndex:i+1] view]];
            }
            else {
                [[position view] setNextKeyView:[[sorted objectAtIndex:0] view]];
            }
        }
    }
}

-(void)recalculateKeyViewLoop {
    //_needsKeyViewLoop=YES;
    // This should be deferred
    [self recalculateKeyViewLoopIfNeeded];
}

-(NSSelectionDirection)keyViewSelectionDirection {
   return pdKeyViewDirection;
}

- (void)disableKeyEquivalentForDefaultButtonCell {
    _defaultButtonCellKeyEquivalentDisabled = YES;
}

- (void)enableKeyEquivalentForDefaultButtonCell {
    _defaultButtonCellKeyEquivalentDisabled = NO;
}

-(NSText *)fieldEditor:(BOOL)create forObject:object {
   NSTextView *newFieldEditor = nil;
   if([_delegate respondsToSelector:@selector(windowWillReturnFieldEditor:toObject:)])
      newFieldEditor = [_delegate windowWillReturnFieldEditor:self toObject:object];

   if(create && newFieldEditor == nil && _sharedFieldEditor == nil)
      newFieldEditor = _sharedFieldEditor = [[NSTextView alloc] init];

   if (newFieldEditor)
      _currentFieldEditor = newFieldEditor;
   else
      _currentFieldEditor = _sharedFieldEditor;

   if (_currentFieldEditor) {
      [_currentFieldEditor setHorizontallyResizable:NO];
      [_currentFieldEditor setVerticallyResizable:NO];
      [_currentFieldEditor setFieldEditor:YES];
      [_currentFieldEditor setAutoresizingMask:NSViewWidthSizable|NSViewHeightSizable];
   }

   return _currentFieldEditor;
}

-(void)endEditingFor:object {
   if (_currentFieldEditor) {
      if ((NSResponder *)_currentFieldEditor == _firstResponder) {
         _firstResponder = object;
         [_currentFieldEditor resignFirstResponder];
      }
      [_currentFieldEditor setDelegate:nil];
      [_currentFieldEditor removeFromSuperview];
      [_currentFieldEditor setString:@""];
      _currentFieldEditor = nil;
   }
}

-(void)disableScreenUpdatesUntilFlush {
   // the compositor already shows only flushed frames
}

-(void)useOptimizedDrawing:(BOOL)flag {
   // do nothing
}

-(BOOL)viewsNeedDisplay {
   return _viewsNeedDisplay;
}

-(void)setViewsNeedDisplay:(BOOL)flag {
   static BOOL displayScheduled;
   _viewsNeedDisplay=flag;
   if(!flag || displayScheduled)
    return;

   // clients that drive CFRunLoop directly also need their repaints
   displayScheduled=YES;
   CFRunLoopRef mainLoop=CFRunLoopGetMain();
   CFRunLoopPerformBlock(mainLoop,kCFRunLoopCommonModes,^{
    displayScheduled=NO;
    [NSApp _displayAllWindowsIfNeeded];
   });
   CFRunLoopWakeUp(mainLoop);
}

-(void)disableFlushWindow {
   _flushDisabled++;
}

-(void)enableFlushWindow {
   _flushDisabled--;
}

-(void)_addDamage:(NSRect)rect {
   if(_damageFull || NSIsEmptyRect(rect))
    return;
   _damage=NSIsEmptyRect(_damage)?rect:NSUnionRect(_damage,rect);
}

-(void)_addFullDamage {
   _damageFull=YES;
}

-(BOOL)_isBackingContext:(CGContextRef)port {
   return port!=NULL && port==(CGContextRef)_context;
}

// buffer rows run top down, window coordinates bottom up, one pixel of slack for antialiasing
-(void)_fillFlushDamage:(struct wsRPCWindow *)flush {
   static int fullOnly=-1;
   int width=(int)_frame.size.width,height=(int)_frame.size.height;

   if(fullOnly<0)
    fullOnly=getenv("ARGON_DAMAGE_FULL")!=NULL;
   flush->damageValid=1;
   if(_damageFull || fullOnly){
    flush->damageX=0;
    flush->damageY=0;
    flush->damageW=width;
    flush->damageH=height;
   }
   else if(NSIsEmptyRect(_damage))
    flush->damageW=flush->damageH=0;
   else {
    int x0=MAX(0,(int)floor(NSMinX(_damage))-1);
    int x1=MIN(width,(int)ceil(NSMaxX(_damage))+1);
    int y0=MAX(0,height-(int)ceil(NSMaxY(_damage))-1);
    int y1=MIN(height,height-(int)floor(NSMinY(_damage))+1);

    flush->damageX=x0;
    flush->damageY=y0;
    flush->damageW=MAX(0,x1-x0);
    flush->damageH=MAX(0,y1-y0);
   }
   _damage=NSZeroRect;
   _damageFull=NO;
}

static int windowServerDMABufIdle(int windowID,unsigned long long bufferID){
    return _windowServerDMABufIdle(windowID,bufferID);
}

-(void)flushWindow {
    if(_flushDisabled > 0)
        _flushNeeded=YES;
    else {
        _flushNeeded=NO;

        // a GL view's frames are part of the window too, a full screen game has nothing else to show
        {
            struct wsRPCWindow flush = {
                { kWSWindowFlush, sizeof(struct wsRPCWindow) - sizeof(struct wsRPCBase) },
                _number, _frame.origin.x, _frame.origin.y,
                _frame.size.width, _frame.size.height, _styleMask, 0, {'\0'}, _level
            };
            struct O2GLESDMABuf buffer;
            unsigned long long bufferID;
            BOOL attempted;
            static int flushStats=-1,flushCount;
            static double flushMs;
            struct timespec flushStart,flushEnd;

            if(flushStats<0)
                flushStats=getenv("PD_WS_STATS")!=NULL;
            if(flushStats)
                clock_gettime(CLOCK_MONOTONIC,&flushStart);

            [self _fillFlushDamage:&flush];
            // a window drawn on the GPU is shown from its GPU buffer, nothing is read back
            attempted=O2WindowContextPrepareDMABuf((O2ContextRef)_context,&buffer,&bufferID);
            // The window server imports this path with a zero plane offset.
            BOOL zeroCopy=attempted && buffer.offset==0 && _windowServerPresentDMABuf(_number,buffer.fd,(int)_frame.size.width,(int)_frame.size.height,buffer.stride,
                  buffer.fourcc,buffer.modifier,bufferID,flush.damageX,flush.damageY,flush.damageW,flush.damageH);

            // a window that cannot go to the compositor from the GPU, where reading back is slow, is drawn by the CPU from now on
            if(!zeroCopy && O2WindowContextReadbackIsSlow((O2ContextRef)_context))
                O2WindowContextAbandonGPU((O2ContextRef)_context);
            // an exported texture the window server did not take is not drawn on again, see O2WindowContextDMABufRefused
            else if(attempted && !zeroCopy)
                O2WindowContextDMABufRefused((O2ContextRef)_context);
            if(!zeroCopy)
                O2ContextFlush(_context);
            if(zeroCopy){
                O2WindowContextDMABufPresented((O2ContextRef)_context,_number,windowServerDMABufIdle);
                goto flushed;
            }
            if(attempted){
                // the window server may have shown a GPU buffer before, it gets the whole window now
                flush.damageX=flush.damageY=0;
                flush.damageW=(int)_frame.size.width;
                flush.damageH=(int)_frame.size.height;
            }

            /* The drawing landed in the shared buffer; the window server has to
             * be told before the compositor will show it. */
            _windowServerRPC(&flush, sizeof(flush), NULL, NULL);
            flushed:
            if(flushStats){
                clock_gettime(CLOCK_MONOTONIC,&flushEnd);
                flushMs+=(flushEnd.tv_sec-flushStart.tv_sec)*1000.0+(flushEnd.tv_nsec-flushStart.tv_nsec)/1e6;
                if(++flushCount==50){
                    fprintf(stderr,"AppKit: %d flushes, %.3f ms each, %s\n",flushCount,flushMs/flushCount,zeroCopy?"GPU buffer":"shared memory");
                    flushCount=0;
                    flushMs=0;
                }
            }
        }
    }
}

-(void)flushWindowIfNeeded {
   if(_flushNeeded)
    [self flushWindow];
}

// windows being displayed now. A display pass for one of them that starts inside its own only marks it, and the outer
// pass runs again once it is done, so drawing code that runs the event loop (a layer update that resizes its own
// window) ends with a pass at the final state and not with an older state drawn over a newer one as the calls unwind
static NSWindow *displayingWindows[16];
static BOOL displayPending[16];
static int displayingCount;

// views get their places before they are drawn
-(void)_pdLayoutBeforeDisplay {
   if(_backgroundView!=nil && (_backgroundView->_layoutState&4))
    [self layoutIfNeeded];
}

-(void)displayIfNeeded {
   for(int k=0;k<displayingCount;k++)
    if(displayingWindows[k]==self){
     displayPending[k]=YES;
     return;
    }

   if([self isVisible] && ![self isMiniaturized])
    [self _pdLayoutBeforeDisplay];
   if([self isVisible] && ![self isMiniaturized] && [self viewsNeedDisplay]){
    NSAutoreleasePool *pool=[NSAutoreleasePool new];
    int slot=displayingCount<16 ? displayingCount++ : -1;

    if(slot>=0){
     displayingWindows[slot]=self;
     displayPending[slot]=NO;
    }

    if ([NSGraphicsContext quartzDebuggingIsEnabled] == YES) {

        // Show all the views getting redrawn
       [NSGraphicsContext setQuartzDebugMode: YES];
       [self disableFlushWindow];
       [_backgroundView displayIfNeeded];
       [self enableFlushWindow];
       [self flushWindowIfNeeded];
    }
    [NSGraphicsContext setQuartzDebugMode: NO];
    for(int pass=0;pass<4;pass++){
     // cleared first, so a view invalidated while it draws leaves the window marked
     [self setViewsNeedDisplay:NO];
     [self disableFlushWindow];
     [_backgroundView displayIfNeeded];
     [self enableFlushWindow];
     [self flushWindowIfNeeded];
     if(slot<0 || (!displayPending[slot] && ![self viewsNeedDisplay]))
      break;
     displayPending[slot]=NO;
    }
    if(slot>=0)
     displayingCount--;
    [pool release];
   }
}

-(void)display {
/* FIXME: See Issue #405, display when the window is not visible causes layout problems (maybe the underlying Win32 window doesnt exist and we're not getting resize feedback messages?), so there is a problem. The fix is to not display when we aren't visible, displayIfNeeded does this already so it makes sense. The underlying problem should be fixed too though.
 */
   if([self isVisible]){
    NSAutoreleasePool *pool=[NSAutoreleasePool new];

    [self _pdLayoutBeforeDisplay];
    if ([NSGraphicsContext quartzDebuggingIsEnabled] == YES) {

        // Show all the views getting redrawn
       [NSGraphicsContext setQuartzDebugMode: YES];
       [self disableFlushWindow];
       [_backgroundView display];
       [self enableFlushWindow];
       [self flushWindowIfNeeded];
    }

    [NSGraphicsContext setQuartzDebugMode: NO];

    [self disableFlushWindow];
    [_backgroundView display];
    [self enableFlushWindow];
    [self flushWindowIfNeeded];
    [pool release];
   }
   else {
    // If we were asked to display and weren't visible, mark it for display
    [_backgroundView setNeedsDisplay:YES];
}
}

-(void)invalidateShadow {
   // Do nothing
}

-(void)cacheImageInRect:(NSRect)rect {
   NSUnimplementedMethod();
}

-(void)restoreCachedImage {
   NSUnimplementedMethod();
}

-(void)discardCachedImage {
   NSUnimplementedMethod();
}

-(BOOL)areCursorRectsEnabled {
   return (_cursorRectsDisabled<=0)?YES:NO;
}

-(void)disableCursorRects {
   _cursorRectsDisabled++;
   if(_cursorRectsDisabled==1)
    [self _invalidateTrackingAreas];
}

-(void)enableCursorRects {
   _cursorRectsDisabled--;
   if(_cursorRectsDisabled==0)
    [self _invalidateTrackingAreas];
}

-(void)discardCursorRects {
   [[self _backgroundView] discardCursorRects];
   [self _invalidateTrackingAreas];
}

// Apple docs say: "sends -resetCursorRects to every NSView object in the [...] hierarchy",
// and it means that. No [[self _backgroundView] resetCursorRects] and trusting in
// recursion through the view hierarchy.
-(void)_resetCursorRectsInView:(NSView *)view {
   NSArray *subviews=[view subviews];
   NSInteger      i,count=[subviews count];

   for(i=0;i<count;i++)
    [self _resetCursorRectsInView:[subviews objectAtIndex:i]];

   [view resetCursorRects];
}

-(void)resetCursorRects {
   [self discardCursorRects];
   [self _resetCursorRectsInView:_backgroundView];
   [self _invalidateTrackingAreas];
}

-(void)invalidateCursorRectsForView:(NSView *)view {
   [view discardCursorRects];
   [self _resetCursorRectsInView:view];
   [self _invalidateTrackingAreas];
}

// This shall be received in case of
// - -[NSWindows areCursorRectsEnabled] changes
// - -[NSApplication isActive] changes
// - the number or TrackingAreas has changed
// - a property of one of the TrackingAreas has changed
// - a frame of this window or one the relevant views has changed.
-(void)_invalidateTrackingAreas {
   // Rebuild it on demand.
   [_trackingAreas release];
   _trackingAreas=nil;
}

// Never send this directly, except you actually need _trackingAreas.
-(void)_resetTrackingAreas {
   if(_trackingAreas==nil){
    NSInteger count;
    BOOL toolTipsAllowed=[[NSApplication sharedApplication] isActive] ||
                         [self allowsToolTipsWhenApplicationIsInactive];

    NSMutableArray *collectedAreas=[[NSMutableArray alloc] init];
    [[self _backgroundView] _collectTrackingAreasForWindowInto:collectedAreas];
    _trackingAreas=collectedAreas;

    count=[_trackingAreas count];
    while(--count>=0){
     NSTrackingArea *area=[_trackingAreas objectAtIndex:count];

     if((_cursorRectsDisabled>0 && [area options]&NSTrackingCursorUpdate) ||
        ([area _isToolTip] && !toolTipsAllowed))
      [_trackingAreas removeObjectAtIndex:count];
    }

    if(!toolTipsAllowed){
     // We have to do this here as Area handling won't even recignize ToolTips now.
     NSToolTipWindow *toolTipWindow=[NSToolTipWindow sharedToolTipWindow];

     [NSObject cancelPreviousPerformRequestsWithTarget:toolTipWindow selector:@selector(orderFront:) object:nil];
     [toolTipWindow orderOut:nil];
    }
   }
}

-(void)close {
    [self orderOut:nil];

    [_childWindows makeObjectsPerformSelector:@selector(_parentWindowDidClose:) withObject:self];
        [_drawers makeObjectsPerformSelector:@selector(parentWindowDidClose:) withObject:self];

    [self postNotificationName:NSWindowWillCloseNotification];

    struct wsRPCWindow data = {
        { kWSWindowDestroy, sizeof(struct wsRPCWindow) - sizeof(struct wsRPCBase) },
        _number, _frame.origin.x, _frame.origin.y,
        _frame.size.width, _frame.size.height, _styleMask, 0, {'\0'}, _level
    };
    _windowServerRPC(&data, sizeof(data), NULL, NULL);

    if(_releaseWhenClosed)
        [self autorelease];
}

-(void)center {
   NSRect    frame=[self frame];
   NSScreen *screen=[self screen];
   NSRect    screenFrame;

   if(screen==nil)
    screen=[[NSScreen screens] objectAtIndex:0];

   screenFrame=[screen frame];

   frame.origin.x=floor(screenFrame.origin.x+screenFrame.size.width/2-frame.size.width/2);
   frame.origin.y=floor(screenFrame.origin.y+screenFrame.size.height/2-frame.size.height/2);

   [self setFrame:frame display:YES];
}

-(void)_orderRelativeToWindow:(NSInteger)relativeTo above:(BOOL)above {
    NSMutableArray *ordered = [NSApp _orderedWindowNumbers];
    NSNumber *number = @(_number);
    if (![ordered containsObject:number] || relativeTo == _number)
        return;
    [ordered removeObject:number];
    NSUInteger index = [ordered indexOfObject:@(relativeTo)];
    if (index == NSNotFound)
        index = above ? 0 : [ordered count];
    else if (!above)
        index++;
    [ordered insertObject:number atIndex:index];
}

void PDViewControllersAppear(NSView *view, BOOL appear, BOOL recurse);

-(void)orderWindow:(NSWindowOrderingMode)place relativeTo:(NSInteger)relativeTo {
   BOOL wasVisible=_isVisible;
   BOOL trace=getenv("PD_WS_TRACE")!=NULL;

   if(trace)
    fprintf(stderr,"AppKit: window %ld order %ld relative to %ld, visible %d\n",
            _number,(long)place,relativeTo,wasVisible);

// The move notifications are sent under unknown conditions around orderFront: in the Apple AppKit, we do them all the time here until it's figured out. I suspect it is a side effect of off-screen windows being at off-screen coordinates (as opposed to just being hidden)
   [self postNotificationName:NSWindowWillMoveNotification];

   if(!wasVisible && place!=NSWindowOut)
    [self _pdLayoutBeforeDisplay];

   // macOS moves a titled window being shown so its title bar is below the menu bar
   if(!wasVisible && place!=NSWindowOut && (_styleMask & NSTitledWindowMask)){
    NSScreen *screen=[self screen] ? [self screen] : [NSScreen mainScreen];
    NSRect    frame=[self constrainFrameRect:_frame toScreen:screen];

    if(!NSEqualRects(frame,_frame))
     [self setFrame:frame display:NO];
   }

   switch(place){
    case NSWindowAbove:
     [self update];

     /* Showing a window invalidates its backing store. Let the scheduled
      * display pass draw after ordering and its caller have returned. */
     if(!wasVisible)
      [_backgroundView setNeedsDisplay:YES];

     _isVisible=YES;
     [self _updateWSState];
     [self _orderRelativeToWindow:relativeTo above:YES];
     if(!wasVisible)
      [_backgroundView _pdUpdateMetalLayers];
     // this is here since it would seem that doing this any earlier will not work.
     if(![self isKindOfClass:[NSPanel class]] && ![self isExcludedFromWindowsMenu]) {
         [NSApp changeWindowsItem:self title:_title filename:NO];
     }

     break;

    case NSWindowBelow:
     [self update];

     if(!wasVisible)
      [_backgroundView setNeedsDisplay:YES];

     _isVisible=YES;
     [self _updateWSState];
     [self _orderRelativeToWindow:relativeTo above:NO];
     if(!wasVisible)
      [_backgroundView _pdUpdateMetalLayers];
     // this is here since it would seem that doing this any earlier will not work.
     if(![self isKindOfClass:[NSPanel class]] && ![self isExcludedFromWindowsMenu]) {
       [NSApp changeWindowsItem:self title:_title filename:NO];
     }
     break;

    case NSWindowOut:
     _isVisible=NO;
     [self _updateWSState];
     if (![self isKindOfClass:[NSPanel class]]) {
       [NSApp removeWindowsItem:self];
     }
     break;
   }

   if(_isVisible!=wasVisible)
    PDViewControllersAppear(_backgroundView,_isVisible,YES);

   [self postNotificationName:NSWindowDidMoveNotification];
   if(trace)
    fprintf(stderr,"AppKit: window %ld finished order %ld\n",_number,(long)place);
}

-(void)orderFrontRegardless {
   [self orderFront:nil];
}

-(NSPoint)mouseLocationOutsideOfEventStream {
    struct wsRPCSimple data = { {kCGGetMouseLocation, 0}, 0, 0, 0, 0};
    int len = sizeof(data);
    kern_return_t ret = _windowServerRPC(&data, sizeof(data), &data, &len);

    if(ret == KERN_SUCCESS)
        return [self convertScreenToBase:NSMakePoint(data.val1, data.val2)];

   return NSZeroPoint;
}

-(NSEvent *)currentEvent {
    return [NSApp currentEvent];
}

-(NSEvent *)nextEventMatchingMask:(NSEventMask)mask {
   return [self nextEventMatchingMask:mask untilDate:[NSDate distantFuture]
      inMode:NSEventTrackingRunLoopMode dequeue:YES];
}

-(void) captureEvents {
}

-(NSEvent *)nextEventMatchingMask:(NSEventMask)mask untilDate:(NSDate *)untilDate inMode:(NSString *)mode dequeue:(BOOL)dequeue {
   NSEvent *event;

// this should get migrated down into event queue

   [self captureEvents]; // what does this do?

   do {
    event=[NSApp nextEventMatchingMask:mask untilDate:untilDate inMode:mode dequeue:dequeue];

   // no event means the date has passed
   }while(event!=nil && !(mask&NSEventMaskFromType([event type])));

   return event;
}

-(void)discardEventsMatchingMask:(NSEventMask)mask beforeEvent:(NSEvent *)event {
   NSUnimplementedMethod();
}

-(void)sendEvent:(NSEvent *)event {

    // Some events can cause our window to be destroyed
    // So make sure self lives at least through this current run loop...
    [[self retain] autorelease];

    // PD_EVENT_TRACE=1: where mouse and key events go, for apps that ignore clicks
    if(getenv("PD_EVENT_TRACE") && [event type]!=NSMouseMoved && [event type]!=NSAppKitDefined && [event type]!=NSPeriodic){
     NSView *hit=[_backgroundView hitTest:[event locationInWindow]];

     fprintf(stderr,"PD-EVENT type %d window %s %p key %d main %d active %d clicks %ld dy %g sheet %d at %g,%g hit %s first %s\n",(int)[event type],object_getClassName(self),self,[self isKeyWindow],[self isMainWindow],[NSApp isActive],(long)[event clickCount],[event type]==NSScrollWheel ? [event deltaY] : 0.0,
      _sheetContext!=nil,[event locationInWindow].x,[event locationInWindow].y,hit ? object_getClassName(hit) : "nil",object_getClassName([self firstResponder]));
    }

    if (_sheetContext != nil) {
        NSView *view = [_backgroundView hitTest:[event locationInWindow]];

        // Pretend that the event goes to the toolbar's view, no matter where it really is.
        // Could cause problems if custom views wanted to do something while the palette is running;
        // however they shouldn't be doing that!
        if ([[self toolbar] customizationPaletteIsRunning] &&
            (view == [[self toolbar] _view] || [[[[self toolbar] _view] subviews] containsObject:view])) {
            switch ([event type]) {
                case NSLeftMouseDown:
                    [[[self toolbar] _view] mouseDown:event];
                    break;

                case NSLeftMouseUp:
                    [[[self toolbar] _view] mouseUp:event];
                    break;

                case NSLeftMouseDragged:
                    [[[self toolbar] _view] mouseDragged:event];
                    break;

                default:
                    break;
            }
            return;
        }
        else if ([event type] == NSPlatformSpecific){
            //[self _setSheetOriginAndFront];
            return;
        }
    }

    BOOL shouldValidateToolbarItems = YES;
    // OK let's see if anyone else wants it
   switch([event type]){

    case NSLeftMouseDown:{
        // the frame's resize band takes the press before any view, as on macOS
        if([self _resizeEdgesAtPoint:[event locationInWindow]] != 0) {
            [self requestResize:event];
            break;
        }

        NSView *view=[_backgroundView hitTest:[event locationInWindow]];

        if(getenv("PD_INPUT_TRACE") != NULL)
            NSLog(@"Input trace: window=%ld point=(%.1f,%.1f) frame=%@ hit=%@ content=%@",
                  _number, [event locationInWindow].x, [event locationInWindow].y,
                  NSStringFromRect(_frame), view != nil ? NSStringFromClass([view class]) : @"nil",
                  _contentView != nil ? NSStringFromClass([_contentView class]) : @"nil");

        if([view acceptsFirstResponder]){
            if([view needsPanelToBecomeKey]) {
                [self makeFirstResponder:view];
            }
        }

        // the gesture recognizers of the view and its superviews see the press first
        if([view respondsToSelector:@selector(_pdSendGestureEvent:selector:)])
         [view _pdSendGestureEvent:event selector:@selector(mouseDown:)];

        // Event goes to view, not first responder
        [view mouseDown:event];
        _mouseDownLocationInWindow=[event locationInWindow];
     }
     break;

    case NSLeftMouseUp:{
     NSView *pressed=[_backgroundView hitTest:_mouseDownLocationInWindow];

     if([pressed respondsToSelector:@selector(_pdSendGestureEvent:selector:)])
      [pressed _pdSendGestureEvent:event selector:@selector(mouseUp:)];
     [pressed mouseUp:event];
     _mouseDownLocationInWindow=NSMakePoint(NAN,NAN);
     }
     break;

    case NSRightMouseDown:
      _mouseDownLocationInWindow=[event locationInWindow];
     [[_backgroundView hitTest:[event locationInWindow]] rightMouseDown:event];
     break;

    case NSRightMouseUp:
     [[_backgroundView hitTest:_mouseDownLocationInWindow] rightMouseUp:event];
     _mouseDownLocationInWindow=NSMakePoint(NAN,NAN);
     break;

    case NSMouseMoved:{
      [NSCursor _pdPointerMoved];
      NSInteger edges=[self _resizeEdgesAtPoint:[event locationInWindow]];

      // over the resize band the edge shape shows, leaving it, cursor rects decide again
      if(edges != 0) {
        [[NSCursor _windowResizeCursorForEdges:edges] set];
        objc_setAssociatedObject(self,&resizeBandKey,[NSNumber numberWithBool:YES],OBJC_ASSOCIATION_RETAIN);
        break;
      }
      if(objc_getAssociatedObject(self,&resizeBandKey)!=nil) {
        objc_setAssociatedObject(self,&resizeBandKey,nil,OBJC_ASSOCIATION_RETAIN);
        [[NSCursor arrowCursor] set];
        [self _invalidateTrackingAreas];
      }
      [self platformWindowSetCursorEvent:nil];

      NSView *hit=[_backgroundView hitTest:[event locationInWindow]];

      if(hit==nil)
       [self mouseMoved:event];
      else
       [hit mouseMoved:event];
     }
     break;

    case NSLeftMouseDragged:
     [NSCursor _pdPointerMoved];
     [[_backgroundView hitTest:_mouseDownLocationInWindow] mouseDragged:event];
     break;

    case NSRightMouseDragged:
     [[_backgroundView hitTest:_mouseDownLocationInWindow] rightMouseDragged:event];
     break;

    case NSOtherMouseDown:
     _mouseDownLocationInWindow=[event locationInWindow];
     [[_backgroundView hitTest:[event locationInWindow]] otherMouseDown:event];
     break;

    case NSOtherMouseUp:
     [[_backgroundView hitTest:_mouseDownLocationInWindow] otherMouseUp:event];
     _mouseDownLocationInWindow=NSMakePoint(NAN,NAN);
     break;

    case NSOtherMouseDragged:
     [[_backgroundView hitTest:_mouseDownLocationInWindow] otherMouseDragged:event];
     break;

    case NSMouseEntered:
     [[_backgroundView hitTest:[event locationInWindow]] mouseEntered:event];
     break;

    case NSMouseExited:
     [[_backgroundView hitTest:[event locationInWindow]] mouseExited:event];
     break;

    case NSKeyDown:
     // Return, Enter and Escape press the window's default and Cancel buttons before the first responder sees
     // them, as on macOS, so a field being edited in an alert or a sheet does not swallow them
     if([self _performDialogKey:event])
      break;
     // with no view to take it, Tab finds the first one
     if(_firstResponder==self && [[event charactersIgnoringModifiers] length]==1 &&
        !([event modifierFlags]&(NSCommandKeyMask|NSAlternateKeyMask|NSControlKeyMask))){
      unichar c=[[event charactersIgnoringModifiers] characterAtIndex:0];

      if((c=='\t' || c==NSBackTabCharacter) && [self _pdSelectKeyViewFrom:_contentView
          backwards:c==NSBackTabCharacter || ([event modifierFlags]&NSShiftKeyMask)])
       break;
     }
     [_firstResponder keyDown:event];
     break;

    case NSKeyUp:
     [_firstResponder keyUp:event];
     break;

    case NSFlagsChanged:
     [_firstResponder flagsChanged:event];
     break;

    case NSPlatformSpecific:
     break;

    case NSScrollWheel:
     [[_backgroundView hitTest:[event locationInWindow]] scrollWheel:event];
     break;

    case NSAppKitDefined:
     // Nothing special to do
     break;

    case NSCursorUpdate:
     [[_backgroundView hitTest:[event locationInWindow]] cursorUpdate:event];
     break;

    // gestures and tablet events go to the view under the pointer, as clicks do
    case NSEventTypeMagnify:
     [[_backgroundView hitTest:[event locationInWindow]] magnifyWithEvent:event];
     break;

    case NSEventTypeSmartMagnify:
     [[_backgroundView hitTest:[event locationInWindow]] smartMagnifyWithEvent:event];
     break;

    case NSEventTypeRotate:
     [[_backgroundView hitTest:[event locationInWindow]] rotateWithEvent:event];
     break;

    case NSEventTypeSwipe:
     [[_backgroundView hitTest:[event locationInWindow]] swipeWithEvent:event];
     break;

    case NSEventTypeBeginGesture:
     [[_backgroundView hitTest:[event locationInWindow]] beginGestureWithEvent:event];
     break;

    case NSEventTypeEndGesture:
     [[_backgroundView hitTest:[event locationInWindow]] endGestureWithEvent:event];
     break;

    case NSEventTypePressure:
     [[_backgroundView hitTest:[event locationInWindow]] pressureChangeWithEvent:event];
     break;

    case NSEventTypeQuickLook:
     [[_backgroundView hitTest:[event locationInWindow]] quickLookWithEvent:event];
     break;

    case NSTabletPoint:
     [[_backgroundView hitTest:[event locationInWindow]] tabletPoint:event];
     break;

    case NSTabletProximity:
     [[_backgroundView hitTest:[event locationInWindow]] tabletProximity:event];
     break;

    // application, system and periodic events belong to the application itself
    default:
     shouldValidateToolbarItems = NO;
     break;
   }
    if (shouldValidateToolbarItems && [self toolbar]) {
        [NSObject cancelPreviousPerformRequestsWithTarget:[self toolbar] selector:@selector(validateVisibleItems) object:nil];
        [[self toolbar] performSelector:@selector(validateVisibleItems) withObject:nil afterDelay:.5];

    }
}

-(void)postEvent:(NSEvent *)event atStart:(BOOL)atStart {
   [NSApp postEvent:event atStart:atStart];
}

-(BOOL)tryToPerform:(SEL)selector with:object {
   if([super tryToPerform:selector with:object])
    return YES;

   if([_delegate respondsToSelector:selector]){
    [_delegate performSelector:selector withObject:object];
    return YES;
   }

   return NO;
}

-(NSPoint)cascadeTopLeftFromPoint:(NSPoint)topLeftPoint {
   BOOL    reposition = NO;
   NSSize  screenSize = [[self screen] frame].size;
   NSRect  frame = [self frame];

   if (frame.origin.x < 0.0 || screenSize.width  <= frame.origin.x + frame.size.width)
   {
      frame.origin.x = 2.0;
      reposition = YES;
   }

   if (frame.origin.y < 0.0 || screenSize.height <= frame.origin.y + frame.size.height)
   {
      frame.origin.y = 2.0;
      reposition = YES;
   }

   if (topLeftPoint.x != 0.0 && topLeftPoint.x + frame.size.width + 20.0 < screenSize.width)
   {
      topLeftPoint.x += 18.0;
      frame.origin.x = topLeftPoint.x;
      reposition = YES;
   }
   else
      topLeftPoint.x = frame.origin.x;

   if (topLeftPoint.y != 0.0 && topLeftPoint.y - frame.size.height - 23.0 >= 0.0)
   {
      topLeftPoint.y -= 21.0;
      frame.origin.y = topLeftPoint.y - frame.size.height;
      reposition = YES;
   }
   else
      topLeftPoint.y = frame.origin.y + frame.size.height;

   if (reposition)
      [self setFrame:frame display:YES];

   return topLeftPoint;
}

-(NSData *)dataWithEPSInsideRect:(NSRect)rect {
   return [_backgroundView dataWithEPSInsideRect:rect];
}

-(NSData *)dataWithPDFInsideRect:(NSRect)rect {
   return [_backgroundView dataWithPDFInsideRect:rect];
}

-(void)registerForDraggedTypes:(NSArray *)types {
   _draggedTypes=[types copy];
}

-(void)unregisterDraggedTypes {
   [_draggedTypes release];
   _draggedTypes=nil;
}

-(void)dragImage:(NSImage *)image at:(NSPoint)location offset:(NSSize)offset event:(NSEvent *)event pasteboard:(NSPasteboard *)pasteboard source:source slideBack:(BOOL)slideBack {
   [[NSDraggingManager draggingManager] dragImage:image at:location offset:offset event:event pasteboard:pasteboard source:source slideBack:slideBack];
}

-validRequestorForSendType:(NSString *)sendType returnType:(NSString *)returnType {
   NSUnimplementedMethod();
   return nil;
}

-(void)update {
    [[self toolbar] validateVisibleItems];
   [[NSNotificationCenter defaultCenter]
       postNotificationName:NSWindowDidUpdateNotification
                     object:self];
}

-(void)makeKeyAndOrderFront:sender {
    if ([self isMiniaturized]) {
        [self deminiaturize:self];
    }

// Order window before making it key, per doc.s and behavior

   [self orderWindow:NSWindowAbove relativeTo:0];

    if([self canBecomeKeyWindow])
        [self makeKeyWindow];

   if([self canBecomeMainWindow])
    [self makeMainWindow];
}

-(void)orderFront:sender {
   [self orderWindow:NSWindowAbove relativeTo:0];
}

-(void)orderBack:sender {
   [self orderWindow:NSWindowBelow relativeTo:0];
}

-(void)setIsVisible:(BOOL)flag {
   if(flag)
    [self orderFront:nil];
   else
    [self orderOut:nil];
}

-(void)orderOut:sender {
   [self orderWindow:NSWindowOut relativeTo:0];
}

-(void)performClose:sender
{
  if([_delegate respondsToSelector:@selector(windowShouldClose:)])
    {
      if(![_delegate windowShouldClose:self])
        return;
    }
  else if ([self respondsToSelector:@selector(windowShouldClose:)])
    {
      if (![self windowShouldClose:self])
        return;
    }

  NSDocument * document = [_windowController document];
  if (document)
    {
      [document shouldCloseWindowController:_windowController
                                   delegate:self
                        shouldCloseSelector:@selector(_document:shouldClose:contextInfo:)
                                contextInfo:NULL];
    }
  else
    {
    // Clicking the close button on a Window generates a performClose:, in a non-modal case we just close the window. If the window is a modal window, we abort the session, but do not close the window. So far it looks like we should not close the window too.

        if([NSApp modalWindow]==self)
            [NSApp abortModal];
        else
           [self close];
    }
}

-(void)_document:(NSDocument *)document shouldClose:(BOOL)shouldClose contextInfo:(void *)context
{
  // Callback used by performClose:
  if (shouldClose)
    {
      [self close];
    }
}

-(void)performMiniaturize:sender {
   [self miniaturize:sender];
}

-(void)performZoom:sender {
    [self zoom: sender];
}

- (NSRect) zoomedFrame;
{
    NSScreen *screen = [self screen];
    NSRect zoomedFrame = [screen visibleFrame];

    if (_delegate && [_delegate respondsToSelector: @selector(windowWillUseStandardFrame:defaultFrame:)]) {
        zoomedFrame = [_delegate windowWillUseStandardFrame: self defaultFrame: zoomedFrame];
    } else if ([self respondsToSelector: @selector( windowWillUseStandardFrame:defaultFrame: )]) {
        zoomedFrame = [self windowWillUseStandardFrame: self defaultFrame: zoomedFrame];
    }
    // a zoomed titled window stays below the menu bar whatever its delegate asks for
    if ((_styleMask & NSTitledWindowMask) && screen != nil)
        zoomedFrame = NSIntersectionRect(zoomedFrame, [screen visibleFrame]);

    return zoomedFrame;
}

// the NSWindowOcclusionStateVisible state applies while on screen, and nothing here tracks being covered by other windows
-(NSWindowOcclusionState)occlusionState {
   return [self isVisible] && ![self isMiniaturized] ? NSWindowOcclusionStateVisible : 0;
}

static char restorableKey, fullScreenFrameKey, restorationClassKey;

-(BOOL)isRestorable {
   NSNumber *value=objc_getAssociatedObject(self,&restorableKey);

   return value ? [value boolValue] : YES;
}

// stored only: no state restoration on PD
-(void)setRestorable:(BOOL)value {
   objc_setAssociatedObject(self,&restorableKey,[NSNumber numberWithBool:value],OBJC_ASSOCIATION_RETAIN);
}

// the class asked to recreate the window at the next launch, stored only like restorable
-(Class)restorationClass {
   return objc_getAssociatedObject(self,&restorationClassKey);
}

-(void)setRestorationClass:(Class)value {
   objc_setAssociatedObject(self,&restorationClassKey,value,OBJC_ASSOCIATION_ASSIGN);
}

// full screen is the screen's whole frame with the size it had before kept to come back to
-(void)toggleFullScreen:sender {
   NSValue *saved=objc_getAssociatedObject(self,&fullScreenFrameKey);
   NSNotificationCenter *center=[NSNotificationCenter defaultCenter];

   if(saved==nil){
    [center postNotificationName:NSWindowWillEnterFullScreenNotification object:self];
    objc_setAssociatedObject(self,&fullScreenFrameKey,[NSValue valueWithRect:[self frame]],OBJC_ASSOCIATION_RETAIN);
    _styleMask|=NSFullScreenWindowMask;
    [self _updateWSState];
    [self setFrame:[[self screen] frame] display:YES];
    [_backgroundView resizeSubviewsWithOldSize:[_backgroundView frame].size];
    [center postNotificationName:@"NSWindowDidEnterFullScreenNotification" object:self];
    [_backgroundView setNeedsDisplay:YES];
    [self displayIfNeeded];
    [self flushWindow];
   }
   else {
    [center postNotificationName:NSWindowWillExitFullScreenNotification object:self];
    _styleMask&=~(NSUInteger)NSFullScreenWindowMask;
    [self _updateWSState];
    [self setFrame:[saved rectValue] display:YES];
    [_backgroundView resizeSubviewsWithOldSize:[_backgroundView frame].size];
    objc_setAssociatedObject(self,&fullScreenFrameKey,nil,OBJC_ASSOCIATION_RETAIN);
    [center postNotificationName:@"NSWindowDidExitFullScreenNotification" object:self];
    [_backgroundView setNeedsDisplay:YES];
    [self displayIfNeeded];
    [self flushWindow];
   }
}

-(void)zoom:sender {
    BOOL zooming = !_isZoomed;
    NSRect zoomedFrame = zooming ? [self zoomedFrame] : _savedFrame;

    // Make sure we obey our minimums
    NSSize minSize = [self minSize];
    if (NSWidth(zoomedFrame) < minSize.width) {
        zoomedFrame.size.width = minSize.width;
    }
    if (NSHeight(zoomedFrame) < minSize.height) {
        zoomedFrame.size.height = minSize.height;
    }

    BOOL shouldZoom = YES;
    if (_delegate && [_delegate respondsToSelector: @selector( windowShouldZoom:toFrame: )]) {
        shouldZoom = [_delegate windowShouldZoom: self toFrame: zoomedFrame];
    } else if ([self respondsToSelector: @selector( windowShouldZoom:toFrame: )]) {
        shouldZoom = [self windowShouldZoom: self toFrame: zoomedFrame];
    }

    if (getenv("PD_EVENT_TRACE"))
       fprintf(stderr,"PD-EVENT zoom %p zooming %d should %d\n",self,zooming,shouldZoom);
    if (shouldZoom) {
        if(zooming)
            _savedFrame = [self frame];
        _isZoomed = zooming;

        // with no delegate frame to honour, maximising is the compositor's: its configure sizes the window
        BOOL custom = (_delegate && [_delegate respondsToSelector: @selector(windowWillUseStandardFrame:defaultFrame:)]) ||
                      [self respondsToSelector: @selector(windowWillUseStandardFrame:defaultFrame:)];
        if(zooming && !custom)
            [self _updateWSState];
        else
            [self setFrame: zoomedFrame display: YES];
    }
}

-(void)miniaturize:sender {
    static NSUInteger count;

    _miniaturizeCount = ++count;
    _isMiniaturized = YES;
    _isZoomed = NO;
    [self _updateWSState];
}

// the higher, the later the window was minimized
-(NSUInteger)_miniaturizeCount {
    return _miniaturizeCount;
}

-(void)deminiaturize:sender {
    _isMiniaturized = NO;
    [self _updateWSState];
    [self display];
}

-(void)print:sender {
   [_backgroundView print:sender];
}

-(void)toggleToolbarShown:sender {
    [_toolbar setVisible:![_toolbar isVisible]];
    [sender setTitle:[NSString stringWithFormat:@"%@ Toolbar", [_toolbar isVisible] ? @"Hide" : @"Show"]];
}

-(void)runToolbarCustomizationPalette:sender {
    [_toolbar runCustomizationPalette:sender];
}

- (void)keyDown:(NSEvent *)event {
    if ([self performKeyEquivalent:event] == NO)
        [self interpretKeyEvents:[NSArray arrayWithObject:event]];
}

- (void)doCommandBySelector:(SEL)selector {
    if ([_delegate respondsToSelector:selector])
        [_delegate performSelector:selector withObject:nil];
    else
        [super doCommandBySelector:selector];
}

- (void)insertTab:sender {
    [self selectNextKeyView:nil];
}

- (void)insertBacktab:sender {
    [self selectPreviousKeyView:nil];
}

- (void)insertNewline:sender {
    if (_defaultButtonCell != nil)
        [(NSControl *)[_defaultButtonCell controlView] performClick:nil];
}

-(void)_showForActivation {
   if(_hiddenForDeactivate){
    _hiddenForDeactivate=NO;
    if(!_isVisible && !_isMiniaturized)
     [self showWindowWithoutActivation];
   }
}

-(void)showWindowWithoutActivation {
    // Ordering paints the backing store without making the window key.
    [self orderFront:nil];
}

-(void)hideWindow {
    if(getenv("PD_WS_TRACE"))
        fprintf(stderr,"AppKit: window %ld hideWindow, visible %d\n",_number,_isVisible);
    _isVisible = NO;
    [self _updateWSState];
}

-(void)_hideForDeactivation {
   if([self hidesOnDeactivate] && [self isVisible] && ![self isMiniaturized]){
    _hiddenForDeactivate=YES;
   }
}

-(void)_forcedHideForDeactivation {
    if([self isVisible]){
        _hiddenForDeactivate=YES;
        // -hide: takes the window off the screen, -unhide: puts it back
        [self hideWindow];
    }
}

-(BOOL)performKeyEquivalent:(NSEvent *)event {
   return [_backgroundView performKeyEquivalent:event];
}

// a plain Return or Escape goes to the button with it as key equivalent, keypad Enter to the default button
-(BOOL)_performDialogKey:(NSEvent *)event {
   NSString *chars=[event charactersIgnoringModifiers];
   unichar   c=([chars length]==1)?[chars characterAtIndex:0]:0;

   if([event modifierFlags]&(NSCommandKeyMask|NSAlternateKeyMask|NSControlKeyMask))
    return NO;
   if(c!='\r' && c!=3 && c!=27)
    return NO;
   // a text view that takes several lines keeps them, only a field editor gives them up
   if([_firstResponder isKindOfClass:[NSTextView class]] && ![(NSTextView *)_firstResponder isFieldEditor])
    return NO;
   if(c!=3){
    if(c=='\r' && _defaultButtonCellKeyEquivalentDisabled && _defaultButtonCell!=nil)
     return NO;
    return [self performKeyEquivalent:event];
   }
   if(_defaultButtonCell==nil || _defaultButtonCellKeyEquivalentDisabled || ![_defaultButtonCell isEnabled])
    return NO;
   [(NSControl *)[_defaultButtonCell controlView] performClick:nil];
   return YES;
}

-(void)setMenu:(NSMenu *)menu {
    [menu retain];
    [_menu release];
    _menu = menu;
}

-(NSMenu *)menu {
   return _menu;
}

-(BOOL)_isActive {
   return _isActive;
}

-(void)_setVisible:(BOOL)visible;
{
    if(visible) {
        [self showWindowWithoutActivation];
    } else {
        [self hideWindow];
    }
}

// a window registered for drags passes them to its delegate, as NSWindow does on macOS
-(NSDragOperation)draggingEntered:(id <NSDraggingInfo>)sender {
   if([_delegate respondsToSelector:_cmd])
    return [_delegate draggingEntered:sender];
   return NSDragOperationNone;
}

-(NSDragOperation)draggingUpdated:(id <NSDraggingInfo>)sender {
   if([_delegate respondsToSelector:_cmd])
    return [_delegate draggingUpdated:sender];
   if([_delegate respondsToSelector:@selector(draggingEntered:)])
    return [_delegate draggingEntered:sender];
   return NSDragOperationNone;
}

-(void)draggingExited:(id <NSDraggingInfo>)sender {
   if([_delegate respondsToSelector:_cmd])
    [_delegate draggingExited:sender];
}

-(BOOL)prepareForDragOperation:(id <NSDraggingInfo>)sender {
   if([_delegate respondsToSelector:_cmd])
    return [_delegate prepareForDragOperation:sender];
   return YES;
}

-(BOOL)performDragOperation:(id <NSDraggingInfo>)sender {
   if([_delegate respondsToSelector:_cmd])
    return [_delegate performDragOperation:sender];
   return NO;
}

-(void)concludeDragOperation:(id <NSDraggingInfo>)sender {
   if([_delegate respondsToSelector:_cmd])
    [_delegate concludeDragOperation:sender];
}

-(void)draggingEnded:(id <NSDraggingInfo>)sender {
   if([_delegate respondsToSelector:_cmd])
    [_delegate draggingEnded:sender];
}

-(NSArray *)_draggedTypes {
   return _draggedTypes;
}

-(void)_setSheetOrigin {
   NSWindow *sheet=[_sheetContext sheet];
   NSRect    sheetFrame=[sheet frame];
   NSRect    frame=[self frame];
   NSPoint   origin;

   // as measured on macOS 15: centred on the whole frame, the gap above rounded down, and never over
   // the title bar and toolbar, a sheet too tall for that hangs from their bottom edge
   CGFloat chrome=([self styleMask]&NSFullSizeContentViewWindowMask) ? [(NSThemeFrame *)[self _backgroundView] _titlebarHeight]
       : NSHeight(frame)-NSMaxY([[self contentView] frame]);
   CGFloat gap=PDThemeMetric(@"sheetCentred")!=0 ? MAX(floor((frame.size.height-sheetFrame.size.height)/2),chrome) : chrome;

   origin.x=frame.origin.x+floor((frame.size.width-sheetFrame.size.width)/2);
   origin.y=NSMaxY(frame)-gap-sheetFrame.size.height;

   [sheet setFrameOrigin:origin];
}

-(void)_setSheetOriginAndFront {
   if(_sheetContext!=nil){
    [self _setSheetOrigin];

    [[_sheetContext sheet] orderFront:nil];
   }
}

-(void)_attachSheetContextOrderFrontAndAnimate:(NSSheetContext *)sheetContext {
   NSWindow *sheet = [sheetContext sheet];

   if ([sheet styleMask] != NSDocModalWindowMask)
    [sheet setStyleMask:NSDocModalWindowMask];

   [_sheetContext autorelease];
   _sheetContext=[sheetContext retain];

   [(NSThemeFrame *)[sheet _backgroundView] setWindowBorderType:NSWindowSheetBorderType];

   [self _setSheetOrigin];

   // no slide animation, the sheet just appears above its parent
   [sheet display];
   [sheet orderWindow:NSWindowAbove relativeTo:[self windowNumber]];
   [sheet makeKeyWindow];
}

- (void)_setSheetContext:(NSSheetContext *)sheetContext
{
    [sheetContext retain];
    [_sheetContext release];
    _sheetContext = sheetContext;
}

-(NSSheetContext *)_sheetContext {
   return _sheetContext;
}

-(void)_detachSheetContextAnimateAndOrderOut {
    NSWindow *sheet = [_sheetContext sheet];

    [sheet orderWindow:NSWindowOut relativeTo:0];

    [_sheetContext release];
    _sheetContext=nil;
    [self makeKeyWindow];
}

// the menu bar is a separate process, so there is no in-window menu to hide
-(void)_hideMenuViewIfNeeded {
}

-(void)_showMenuViewIfNeeded {
}

// the compositor has no attention signal yet, so requestUserAttention: shows nothing
-(void)_flashWindow {
}

#if 0 // This seems all backwards for WindowServer
-(void)platformWindowActivated:(CGWindow *)window displayIfNeeded:(BOOL)displayIfNeeded {
   [NSApp _windowWillBecomeActive:self];

   [self _setSheetOriginAndFront];
   [_childWindows makeObjectsPerformSelector:@selector(_parentWindowDidActivate:) withObject:self];
   [_drawers makeObjectsPerformSelector:@selector(parentWindowDidActivate:) withObject:self];

   _isActive=YES;
   if([self canBecomeKeyWindow])
    [self makeKeyWindow];
   if([self canBecomeMainWindow] && ![self isMainWindow])
    [self becomeMainWindow];

   [_menuView setNeedsDisplay:YES];
   if(displayIfNeeded)
    [self displayIfNeeded];

   [NSApp _windowDidBecomeActive:self];

   [NSApp updateWindows];
}

-(void)platformWindowDeactivated:(CGWindow *)window checkForAppDeactivation:(BOOL)checkForAppDeactivation {
   [NSApp _windowWillBecomeDeactive:self];

   [_childWindows makeObjectsPerformSelector:@selector(_parentWindowDidDeactivate:) withObject:self];
   [_drawers makeObjectsPerformSelector:@selector(parentWindowDidDeactivate:) withObject:self];

   _isActive=NO;

   [_menuView setNeedsDisplay:YES];
   [self displayIfNeeded];

   if(checkForAppDeactivation)
    [NSApp performSelector:@selector(_checkForAppActivation)];

   [NSApp _windowDidBecomeDeactive:self];

   [NSApp updateWindows];
}

-(void)platformWindowDeminiaturized:(CGWindow *)window {
   [self _updatePlatformWindowTitle];
   if(_sheetContext!=nil){
    [[_sheetContext sheet] orderWindow:NSWindowAbove relativeTo:[self windowNumber]];
   }
   [self postNotificationName:NSWindowDidDeminiaturizeNotification];
   [NSApp updateWindows];
}

-(void)platformWindowMiniaturized:(CGWindow *)window {
    _isActive=NO;

   [self _updatePlatformWindowTitle];
   if(_sheetContext!=nil){
    [[_sheetContext sheet] orderWindow:NSWindowOut relativeTo:0];
   }

   [self postNotificationName:NSWindowDidMiniaturizeNotification];

   if([self isKeyWindow])
    [self resignKeyWindow];

   if([self isMainWindow])
    [self resignMainWindow];

   [_childWindows makeObjectsPerformSelector:@selector(_parentWindowDidMiniaturize:) withObject:self];
   [_drawers makeObjectsPerformSelector:@selector(parentWindowDidMiniaturize:) withObject:self];

   [NSApp updateWindows];
}

-(void)platformWindowExitMove:(CGWindow *)window {
   [self _setSheetOriginAndFront];
   [_childWindows makeObjectsPerformSelector:@selector(_parentWindowDidExitMove:) withObject:self];
   [_drawers makeObjectsPerformSelector:@selector(parentWindowDidExitMove:) withObject:self];
}

-(NSSize)platformWindow:(CGWindow *)window frameSizeWillChange:(NSSize)size {
   if(_resizeIncrements.width!=1 || _resizeIncrements.height!=1){
    NSSize vertical=size;
    NSSize horizontal=size;

    vertical.width=vertical.height*(_resizeIncrements.width/_resizeIncrements.height);
    horizontal.height=horizontal.width*(_resizeIncrements.height/_resizeIncrements.width);
    if(vertical.width*vertical.height>horizontal.width*horizontal.height)
     size=vertical;
    else
     size=horizontal;
   }


   if([_delegate respondsToSelector:@selector(windowWillResize:toSize:)])
    size=[_delegate windowWillResize:self toSize:size];

   return size;
}

-(void)platformWindowWillBeginSizing:(CGWindow *)window {
   [self postNotificationName:NSWindowWillStartLiveResizeNotification];
    _isInLiveResize=YES;
   [_backgroundView viewWillStartLiveResize];
}

-(void)platformWindowDidEndSizing:(CGWindow *)window {
   _isInLiveResize=NO;
   [_backgroundView viewDidEndLiveResize];
   [self postNotificationName:NSWindowDidEndLiveResizeNotification];
}

-(void)platformWindow:(CGWindow *)window needsDisplayInRect:(NSRect)rect {
    [self display];
}

-(void)platformWindowStyleChanged:(CGWindow *)window {
    [self display];
}

-(void)platformWindowWillClose:(CGWindow *)window {
   [self performClose:nil];
}

-(BOOL)platformWindowIgnoreModalMessages:(CGWindow *)window {
   if([NSApp modalWindow]==nil)
    return NO;

   if([self worksWhenModal])
    return NO;

   return ([NSApp modalWindow]==self)?NO:YES;
}
#endif // 0

// cursor rects and tracking areas against the pointer, run on every mouse move
-(BOOL)platformWindowSetCursorEvent:(CGWindow *)window {
   NSMutableArray *exited=[NSMutableArray array];
   NSMutableArray *entered=[NSMutableArray array];
   NSMutableArray *moved=[NSMutableArray array];
   NSMutableArray *update=[NSMutableArray array];

   BOOL        cursorIsSet=NO;
   BOOL        raiseToolTipWindow=NO;
   NSUInteger  i,count;
   NSPoint     mousePoint=[self mouseLocationOutsideOfEventStream];


   // This collects only the active ones.
   [self _resetTrackingAreas];

   count=[_trackingAreas count];
   for(i=0;i<count;i++){
    NSTrackingArea *area=[_trackingAreas objectAtIndex:i];
    BOOL mouseWasInside=[area _mouseInside];
    BOOL mouseIsInside=NSPointInRect(mousePoint,[area _rectInWindow]);
    id owner=[area owner];

       if([area _isToolTip]==YES){
           NSToolTipWindow *toolTipWindow=[NSToolTipWindow sharedToolTipWindow];

           if([self isKeyWindow]==NO || [self _sheetContext]!=nil)
               mouseIsInside=NO;

           if(mouseWasInside==YES && mouseIsInside==NO && [toolTipWindow _trackingArea]==area){
               [NSObject cancelPreviousPerformRequestsWithTarget:toolTipWindow selector:@selector(orderFront:) object:nil];
               [toolTipWindow orderOut:nil];
           }
           if(mouseWasInside==NO && mouseIsInside==YES){ // AllowsToolTipsWhenApplicationIsInactive
               // is handled when rebuilding areas.
               [NSObject cancelPreviousPerformRequestsWithTarget:toolTipWindow selector:@selector(orderFront:) object:nil];
               [toolTipWindow orderOut:nil];
               NSString *tooltip = nil;

               if([owner respondsToSelector:@selector(view:stringForToolTip:point:userData:)]==YES) {
                   NSPoint pt =[[area _view] convertPoint:mousePoint fromView:nil];
                   tooltip = [owner view:[area _view] stringForToolTip:area point:pt userData:[area userInfo]];
               } else {
                   tooltip = [owner description];
               }

               if (tooltip) {
                   [toolTipWindow setToolTip:tooltip];

                   // This gives us some protection when ToolTip areas overlap:
                   [toolTipWindow _setTrackingArea:area];

                   raiseToolTipWindow=YES;
               }
           }
       }
       else{ // not ToolTip
     NSTrackingAreaOptions options=[area options];

     // Options by view activation.
     if(options&NSTrackingActiveAlways){
     }
     else if(options&NSTrackingActiveInActiveApp && [NSApp isActive]==NO){
      mouseIsInside=NO;
     }
     else if(options&NSTrackingActiveInKeyWindow && ([self isKeyWindow]==NO || [self _sheetContext]!=nil)){
      mouseIsInside=NO;
     }
     else if(options&NSTrackingActiveWhenFirstResponder && [area _view]!=[self firstResponder]){
      mouseIsInside=NO;
     }
     if(options&NSTrackingInVisibleRect){
      // This does not do hit testing, it just checks if it's inside the visible rect,
      // child views will cause the test to fail if they aren't tracking anything
      NSPoint check=[[area _view] convertPoint:mousePoint fromView:nil];

      if(!NSMouseInRect(check,[[area _view] visibleRect],[[area _view] isFlipped]))
       mouseIsInside=NO;
     }

//FIXME:
     if(options&NSTrackingEnabledDuringMouseDrag){
      // NSLog(@"NSTrackingEnabledDuringMouseDrag handling unimplemented.");
     }

     // Send appropriate events.
     if(options&NSTrackingMouseEnteredAndExited && mouseWasInside==NO && mouseIsInside==YES){
      [entered addObject:area];
     }
     if(options&(NSTrackingMouseEnteredAndExited|NSTrackingCursorUpdate) && mouseWasInside==YES && mouseIsInside==NO){
      [exited addObject:area];
     }
     if(options&NSTrackingMouseMoved && [self acceptsMouseMovedEvents]==YES){
      [moved addObject:area];
     }
     if(options&NSTrackingCursorUpdate && mouseWasInside==NO && mouseIsInside==YES && !(options&NSTrackingActiveAlways)){
      cursorIsSet=YES;
      [update addObject:area];
     }
#if 0
     if(options&NSTrackingCursorUpdate && mouseIsInside==YES)
      cursorIsSet=YES;
#endif
    } // (not) ToolTip

    [area _setMouseInside:mouseIsInside];
   }

// Exited events need to be sent before entered events
// The order of the other two is not specific at this time

   for(NSTrackingArea *check in exited){
    id owner=[check owner];

       if([check options]&NSTrackingCursorUpdate){
           [[NSCursor arrowCursor] set];
       }

    if([owner respondsToSelector:@selector(mouseExited:)]){
      NSEvent *event=[NSEvent enterExitEventWithType:NSMouseExited
                                            location:mousePoint
                                       modifierFlags:[NSEvent modifierFlags]
                                           timestamp:[NSDate timeIntervalSinceReferenceDate]
                                        windowNumber:[self windowNumber]
                                             context:[self graphicsContext]
                                         eventNumber:0 // NSEvent currently ignores this.
                                      trackingNumber:(NSInteger)check
                                            userData:[check userInfo]];
      [owner mouseExited:event];
     }
   }

   for(NSTrackingArea *check in entered){
    id owner=[check owner];

    if([owner respondsToSelector:@selector(mouseEntered:)]){
      NSEvent *event=[NSEvent enterExitEventWithType:NSMouseEntered
                                            location:mousePoint
                                       modifierFlags:[NSEvent modifierFlags]
                                           timestamp:[NSDate timeIntervalSinceReferenceDate]
                                        windowNumber:[self windowNumber]
                                             context:[self graphicsContext]
                                         eventNumber:0 // NSEvent currently ignores this.
                                      trackingNumber:(NSInteger)check
                                            userData:[check userInfo]];
      [owner mouseEntered:event];
     }
   }

   for(NSTrackingArea *check in moved){
    id owner=[check owner];

    if([owner respondsToSelector:@selector(mouseMoved:)]){
      NSEvent *event=[NSEvent mouseEventWithType:NSMouseMoved
                                        location:mousePoint
                                   modifierFlags:[NSEvent modifierFlags]
                                       timestamp:[NSDate timeIntervalSinceReferenceDate]
                                    windowNumber:[self windowNumber]
                                         context:[self graphicsContext]
                                     eventNumber:0 // NSEvent currently ignores this.
                                      clickCount:0
                                        pressure:0.];
      [owner mouseMoved:event];
     }
   }

   for(NSTrackingArea *check in update){
    id owner=[check owner];

    if([owner respondsToSelector:@selector(cursorUpdate:)]){
      NSEvent *event=[NSEvent enterExitEventWithType:NSCursorUpdate
                                            location:mousePoint
                                       modifierFlags:[NSEvent modifierFlags]
                                           timestamp:[NSDate timeIntervalSinceReferenceDate]
                                        windowNumber:[self windowNumber]
                                             context:[self graphicsContext]
                                         eventNumber:0 // NSEvent currently ignores this.
                                      trackingNumber:(NSInteger)check
                                            userData:[check userInfo]];
      [owner cursorUpdate:event];
     }
   }

   if(raiseToolTipWindow==YES){
    NSTimeInterval delay=((NSTimeInterval)[[NSUserDefaults standardUserDefaults] integerForKey:@"NSInitialToolTipDelay"])/1000.;

    if(delay<=0.)
     delay=2.;
    [[NSToolTipWindow sharedToolTipWindow] performSelector:@selector(orderFront:) withObject:nil afterDelay:delay];
   }

   if(!cursorIsSet){
    NSPoint check=[_contentView convertPoint:mousePoint fromView:nil];

    // we set the cursor to the current cursor if it is inside the content area, this will need to be changed
    // if we're drawing out own window frame
    if(NSMouseInRect(check,[_contentView bounds],[_contentView isFlipped])){
     if([NSCursor currentCursor]==nil)
         [[NSCursor arrowCursor] set];
    else
        [[NSCursor currentCursor] set];
     cursorIsSet=YES;
    }
   }

   return cursorIsSet;
}

-(NSUndoManager *)undoManager {
    if ([_delegate respondsToSelector:@selector(windowWillReturnUndoManager:)])
        return [_delegate windowWillReturnUndoManager:self];

    // If this window is associated with a document, return the document's undo manager.
    // Apple's documentation says this is the delegate's responsibility, but that's not how it works in real life.
    if (_undoManager == nil) {
        _undoManager = [[[[self windowController] document] undoManager] retain];
    }

    //  If the delegate does not implement this method, the NSWindow creates an NSUndoManager for the window and all its views. -- seems like some duplication vs. NSDocument, but oh well..
    if (_undoManager == nil){
        _undoManager = [[NSUndoManager alloc] init];
        [_undoManager setRunLoopModes:[NSArray arrayWithObjects:NSDefaultRunLoopMode, NSModalPanelRunLoopMode, NSEventTrackingRunLoopMode,nil]];
    }

    return _undoManager;
}

-(void)undo:sender {
    [[self undoManager] undo];
}

-(void)redo:sender {
    [[self undoManager] redo];
}

-(BOOL)validateMenuItem:(NSMenuItem *)item {
    if ([item action] == @selector(undo:))
        return [[self undoManager] canUndo];
    if ([item action] == @selector(redo:))
        return [[self undoManager] canRedo];

    return YES;
}

-(void)_attachDrawer:(NSDrawer *)drawer {
    if (_drawers == nil)
        _drawers = [[NSMutableArray alloc] init];

    [_drawers addObject:drawer];
}

-(void)_detachDrawer:(NSDrawer *)drawer {
    [_drawers removeObject:drawer];
}

-(NSView *)_backgroundView {
    return _backgroundView;
}

-(void)dirtyRect:(NSRect)rect
{
}

-(void)requestMove:(NSEvent *)event {
    [self postNotificationName:NSWindowWillMoveNotification];

    struct wsRPCSimple move = {
        { kWSWindowMove, sizeof(struct wsRPCSimple) - sizeof(struct wsRPCBase) },
        _number, 0, 0, 0
    };
    kern_return_t result=_windowServerRPC(&move,sizeof(move),NULL,NULL);
}

// the band along the frame that resizes the window, as kWSResize* edges, wider along the corners
-(NSInteger)_resizeEdgesAtPoint:(NSPoint)point {
    // a thin band inside the frame, so the scroll bars along an edge stay reachable on a trackpad
    const CGFloat edge = 4.0, corner = 14.0;
    CGFloat width = NSWidth(_frame), height = NSHeight(_frame);
    int edges = 0;

    if(!(_styleMask & NSResizableWindowMask) || (_styleMask & NSFullScreenWindowMask) || _isZoomed || _sheetContext != nil)
        return 0;
    if(point.x < 0 || point.y < 0 || point.x > width || point.y > height)
        return 0;

    BOOL left = point.x <= edge, right = point.x >= width - edge;
    BOOL bottom = point.y <= edge, top = point.y >= height - edge;

    if(left || right) {
        bottom = bottom || point.y <= corner;
        top = top || point.y >= height - corner;
    }
    if(top || bottom) {
        left = left || point.x <= corner;
        right = right || point.x >= width - corner;
    }

    // the theme's resize bar resizes the bottom edge, and the corner from its grab at either end
    CGFloat bar = PDThemeMetric(@"windowResizeBarHeight");

    if(bar > 0 && point.y <= bar) {
        CGFloat grab = PDThemeMetric(@"windowResizeGrabWidth") ?: corner;

        bottom = YES;
        top = NO;
        left = point.x <= grab;
        right = point.x >= width - grab;
    }

    // a scroll bar under the point takes the press, only the corner squares still resize over one
    if(!((left || right) && (top || bottom))) {
        NSView *view = [_backgroundView hitTest:point];

        for(; view != nil; view = [view superview])
            if([view isKindOfClass:[NSScroller class]])
                return 0;
    }

    if(left)
        edges |= kWSResizeLeft;
    else if(right)
        edges |= kWSResizeRight;
    if(bottom)
        edges |= kWSResizeBottom;
    else if(top)
        edges |= kWSResizeTop;
    return edges;
}

-(void)requestResize:(NSEvent *)event {
    NSInteger edges = [self _resizeEdgesAtPoint:[event locationInWindow]];

    if(edges == 0)
        return;

    struct wsRPCSimple resize = {
        { kWSWindowResize, sizeof(struct wsRPCSimple) - sizeof(struct wsRPCBase) },
        _number, edges, 0, 0
    };
    _windowServerRPC(&resize,sizeof(resize),NULL,NULL);
}

// WindowServer wants us to do something...
-(void)processStateUpdate:(struct wsRPCWindow *)data {
    switch(data->state) {
        case NORMAL:
            if(!_isVisible)
                [self _setVisible:YES];
            if([self isMiniaturized])
                [self deminiaturize:self];
            if([self isZoomed])
                [self zoom:self];
            break;
        case MAXIMIZED:
            if(![self isZoomed])
                [self zoom:self];
            break;
        case MINIMIZED:
            if(![self isMiniaturized])
                [self miniaturize:self];
            break;
        case HIDDEN:
            if(_isVisible)
                [self _setVisible:NO];
            break;
        case CLOSED:
            [self performClose:self];
            return;
    }

    NSRect geom = NSMakeRect(data->x, data->y, data->w, data->h);

    if(_styleMask != data->style)
        [self setStyleMask:data->style];
    if(!NSEqualPoints(geom.origin, _frame.origin) || !NSEqualSizes(geom.size, _frame.size))
        [self setFrame:geom display:NO animate:NO tellWS:NO];
}

/* Cocotron split NSWindow from a per-platform window object. Here the two are
 * one: NSWindow already carries the device dictionary and receives the
 * platformWindow* callbacks, so callers asking for it get self. */
-(id)platformWindow {
   return self;
}

-(void)addEntriesToDeviceDictionary:(NSDictionary *)entries {
    [_deviceDictionary addEntriesFromDictionary:entries];
}

-(BOOL)setProperty:(NSString *)property toValue:(NSString *)value {
    // FIXME: implement
    return YES;
}


-(NSPoint)transformPoint:(NSPoint)pos {
    return pos;
}

-(NSRect)transformFrame:(NSRect)frame {
    return frame;
}

+(NSDictionary *)_windowServerInfoForWindowNumber:(NSInteger)windowNumber {
    struct wsRPCWindow data = {
        { kWSGetWindowInfo, sizeof(struct wsRPCWindow) - sizeof(struct wsRPCBase) },
        (int)windowNumber, 0, 0, 0, 0, 0, 0, {'\0'}, 0
    };
    int len = sizeof(data);

    if(_windowServerRPC(&data, sizeof(data), &data, &len) != KERN_SUCCESS)
        return nil;
    if(data.windowID == 0)
        return nil;

    data.title[sizeof(data.title) - 1] = '\0';

    return [NSDictionary dictionaryWithObjectsAndKeys:
        [NSNumber numberWithInt:data.windowID], @"windowNumber",
        [NSString stringWithUTF8String:data.title], @"title",
        [NSNumber numberWithInt:data.level], @"level",
        [NSNumber numberWithDouble:data.x], @"x",
        [NSNumber numberWithDouble:data.y], @"y",
        [NSNumber numberWithDouble:data.w], @"width",
        [NSNumber numberWithDouble:data.h], @"height",
        nil];
}

-(BOOL)_updateWSState {
    struct wsRPCWindow data = {
        { kWSWindowModifyState, sizeof(struct wsRPCWindow) - sizeof(struct wsRPCBase) },
        _number, _frame.origin.x, _frame.origin.y,
        _frame.size.width, _frame.size.height, _styleMask, 0, {'\0'}, _level
    };
    strncpy(data.title, [_title UTF8String], sizeof(data.title));
    if(_isMiniaturized == YES)
        data.state = MINIMIZED;
    else if(_styleMask & NSFullScreenWindowMask)
        data.state = FULLSCREEN;
    else if(_isZoomed == YES)
        data.state = MAXIMIZED;
    else if(_isVisible == NO)
        data.state = HIDDEN;
    if(getenv("PD_WS_TRACE"))
        fprintf(stderr,"AppKit: window %ld state %d, visible %d\n",_number,data.state,_isVisible);
    NSMutableArray *ordered = [NSApp _orderedWindowNumbers];
    NSNumber *number = @(_number);
    if (!_isVisible || _isMiniaturized)
        [ordered removeObject:number];
    else if (![ordered containsObject:number])
        [ordered insertObject:number atIndex:0];
    int len = sizeof(data);
    BOOL success = _windowServerRPC(&data, len, &data, &len) == KERN_SUCCESS;
    BOOL occlusionVisible = ([self occlusionState] & NSWindowOcclusionStateVisible) != 0;
    if (occlusionVisible != _lastOcclusionVisible) {
        _lastOcclusionVisible = occlusionVisible;
        [self postNotificationName:NSWindowDidChangeOcclusionStateNotification];
        [NSApp _pdUpdateOcclusionState];
    }
    return success;
}

@end

void CGNativeBorderFrameWidthsForStyle(unsigned styleMask,CGFloat *top,CGFloat *left,
                                       CGFloat *bottom,CGFloat *right);

CGRect CGInsetRectForNativeWindowBorder(CGRect frame,unsigned styleMask) {
    CGFloat top, left, bottom, right;
    CGNativeBorderFrameWidthsForStyle(styleMask, &top, &left, &bottom, &right);
    // the size loses both borders on each axis
    frame.origin.x += left;
    frame.origin.y += bottom;
    frame.size.width -= left + right;
    frame.size.height -= top + bottom;
    return frame;
}

CGRect CGOutsetRectForNativeWindowBorder(CGRect frame,unsigned styleMask) {
    CGFloat top, left, bottom, right;
    CGNativeBorderFrameWidthsForStyle(styleMask, &top, &left, &bottom, &right);
    frame.origin.x -= left;
    frame.origin.y -= bottom;
    frame.size.width += left + right;
    frame.size.height += top + bottom;
    return frame;
}

void CGNativeBorderFrameWidthsForStyle(unsigned styleMask,CGFloat *top,CGFloat *left,
                                       CGFloat *bottom,CGFloat *right)
{
    // full screen has no title bar or border, as on macOS
    if(styleMask & NSFullScreenWindowMask) {
        *top=*left=*bottom=*right=0;
        return;
    }

    if(!(styleMask & NSTitledWindowMask)) {
        *top=0;
        *left=0;
        *bottom=0;
        *right=0;
        return;
    }
    // the title bar is the only frame, content runs to the window's edges as on macOS
    *top=PDThemeMetric(@"windowTitleBarHeight");
    *left=0;
    // a theme may put a resize bar under a window that can be resized
    *bottom=(styleMask & NSResizableWindowMask) ? PDThemeMetric(@"windowResizeBarHeight") : 0;
    *right=0;
}
