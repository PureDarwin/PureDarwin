// NSPopover.m - content shown in a panel attached to a rectangle of a view
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSPopover.h>
#import <AppKit/NSPanel.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSScreen.h>
#import <AppKit/NSView.h>
#import <AppKit/NSViewController.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSColor.h>
#import <Foundation/Foundation.h>

NSString *const NSPopoverWillShowNotification = @"NSPopoverWillShowNotification";
NSString *const NSPopoverDidShowNotification = @"NSPopoverDidShowNotification";
NSString *const NSPopoverWillCloseNotification = @"NSPopoverWillCloseNotification";
NSString *const NSPopoverDidCloseNotification = @"NSPopoverDidCloseNotification";
NSString *const NSPopoverCloseReasonKey = @"NSPopoverCloseReasonKey";
NSString *const NSPopoverCloseReasonStandard = @"NSPopoverCloseReasonStandard";
NSString *const NSPopoverCloseReasonDetachToWindow = @"NSPopoverCloseReasonDetachToWindow";

// the gap between the anchor rectangle and the popover's edge
static const CGFloat PDPopoverGap = 6;

@implementation NSPopover

@synthesize behavior = _behavior, animates = _animates, delegate = _delegate, positioningRect = _positioningRect;

- (instancetype)init
{
    if ((self = [super init]) == nil)
        return nil;
    _animates = YES;
    return self;
}

- (void)dealloc
{
    [[NSNotificationCenter defaultCenter] removeObserver:self];
    [_panel orderOut:nil];
    [_panel release];
    [_positioningView release];
    if (_outside != nil)
        [NSEvent removeMonitor:_outside];
    [_contentViewController release];
    [_appearance release];
    [super dealloc];
}

- (NSViewController *)contentViewController
{
    return _contentViewController;
}

- (void)setContentViewController:(NSViewController *)controller
{
    [controller retain];
    [_contentViewController release];
    _contentViewController = controller;
    // the content view's size, or the one the controller asks for
    NSSize size = [controller preferredContentSize];
    NSView *view = [controller view];
    [self setContentSize:size.width > 0 && size.height > 0 ? size : [view frame].size];
    [[NSNotificationCenter defaultCenter] removeObserver:self name:@"_PDPreferredContentSize" object:nil];
    if (controller != nil)
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(_preferredSizeChanged:)
                                                     name:@"_PDPreferredContentSize" object:controller];
}

- (void)_preferredSizeChanged:(NSNotification *)note
{
    NSSize size = [_contentViewController preferredContentSize];

    if (size.width > 0 && size.height > 0)
        [self setContentSize:size];
}

- (NSSize)contentSize
{
    return _contentSize;
}

- (void)setContentSize:(NSSize)size
{
    if (NSEqualSizes(size, _contentSize))
        return;
    _contentSize = size;
    if ([self isShown] && [_positioningView window] != nil)
        [self _place];
}

- (NSAppearance *)appearance
{
    return _appearance;
}

- (void)setAppearance:(NSAppearance *)appearance
{
    [appearance retain];
    [_appearance release];
    _appearance = appearance;
}

- (NSAppearance *)effectiveAppearance
{
    return _appearance ?: [NSApp effectiveAppearance];
}

- (BOOL)isShown
{
    return [_panel isVisible];
}

- (BOOL)isDetached
{
    return NO;
}

- (void)_post:(NSString *)name selector:(SEL)selector
{
    NSNotification *note = [NSNotification notificationWithName:name object:self
        userInfo:@{ NSPopoverCloseReasonKey: NSPopoverCloseReasonStandard }];

    if ([_delegate respondsToSelector:selector])
        [_delegate performSelector:selector withObject:note];
    [[NSNotificationCenter defaultCenter] postNotification:note];
}

// the panel goes on the preferred side of the anchor in screen space, flipped when it would leave the screen
- (NSRect)_panelFrameForSize:(NSSize)size
{
    NSWindow *window = [_positioningView window];
    NSRect anchor = [window convertRectToScreen:[_positioningView convertRect:_positioningRect toView:nil]];
    NSRect screen = [[window screen] visibleFrame], frame;

    frame.size = size;
    switch (_preferredEdge) {
    case NSMinXEdge:
        frame.origin = NSMakePoint(NSMinX(anchor) - size.width - PDPopoverGap, NSMidY(anchor) - size.height / 2);
        break;
    case NSMaxXEdge:
        frame.origin = NSMakePoint(NSMaxX(anchor) + PDPopoverGap, NSMidY(anchor) - size.height / 2);
        break;
    case NSMaxYEdge:
        frame.origin = NSMakePoint(NSMidX(anchor) - size.width / 2, NSMaxY(anchor) + PDPopoverGap);
        if (NSMaxY(frame) > NSMaxY(screen))
            frame.origin.y = NSMinY(anchor) - size.height - PDPopoverGap;
        break;
    default:
        frame.origin = NSMakePoint(NSMidX(anchor) - size.width / 2, NSMinY(anchor) - size.height - PDPopoverGap);
        if (NSMinY(frame) < NSMinY(screen))
            frame.origin.y = NSMaxY(anchor) + PDPopoverGap;
        break;
    }
    frame.origin.x = MAX(NSMinX(screen), MIN(frame.origin.x, NSMaxX(screen) - size.width));
    return frame;
}

- (void)_place
{
    NSView *content = [_contentViewController view];
    NSSize size = NSEqualSizes(_contentSize, NSZeroSize) ? [content frame].size : _contentSize;

    [_panel setFrame:[self _panelFrameForSize:size] display:YES];
    [content setFrame:NSMakeRect(0, 0, size.width, size.height)];
}

- (void)showRelativeToRect:(NSRect)positioningRect ofView:(NSView *)positioningView preferredEdge:(NSRectEdge)preferredEdge
{
    NSView *content = [_contentViewController view];
    NSSize size = NSEqualSizes(_contentSize, NSZeroSize) ? [content frame].size : _contentSize;
    NSRect frame;

    if (content == nil || [positioningView window] == nil)
        return;
    [positioningView retain];
    [_positioningView release];
    _positioningView = positioningView;
    _positioningRect = NSIsEmptyRect(positioningRect) ? [positioningView bounds] : positioningRect;
    _preferredEdge = preferredEdge;
    frame = [self _panelFrameForSize:size];

    [self _post:NSPopoverWillShowNotification selector:@selector(popoverWillShow:)];
    if (_panel == nil) {
        _panel = [[NSPanel alloc] initWithContentRect:frame styleMask:NSBorderlessWindowMask backing:NSBackingStoreBuffered defer:NO];
        [_panel setReleasedWhenClosed:NO];
        [_panel setHasShadow:YES];
        [_panel setBackgroundColor:[NSColor windowBackgroundColor]];
    } else {
        [_panel setFrame:frame display:NO];
    }
    [content setFrame:NSMakeRect(0, 0, size.width, size.height)];
    [_panel setContentView:content];
    [_panel orderFront:nil];
    if (_behavior != NSPopoverBehaviorApplicationDefined)
        [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(_appResigned:)
                                                     name:NSApplicationDidResignActiveNotification object:NSApp];
    // a click anywhere else in the app closes a transient popover, the click itself goes on
    if (_behavior == NSPopoverBehaviorTransient && _outside == nil) {
        __block NSPopover *popover = self;
        _outside = [[NSEvent addLocalMonitorForEventsMatchingMask:NSLeftMouseDownMask | NSRightMouseDownMask
                                                          handler:^NSEvent *(NSEvent *event) {
            NSWindow *window = [event window];
            // a menu opened from the popover belongs to it
            if (window != nil && window != popover->_panel && [window level] < NSPopUpMenuWindowLevel)
                [popover performClose:nil];
            return event;
        }] retain];
    }
    [self _post:NSPopoverDidShowNotification selector:@selector(popoverDidShow:)];
}

- (void)_appResigned:(NSNotification *)note
{
    [self performClose:nil];
}

- (void)performClose:(id)sender
{
    if ([_delegate respondsToSelector:@selector(popoverShouldClose:)] && ![_delegate popoverShouldClose:self])
        return;
    [self close];
}

- (void)close
{
    if (![self isShown])
        return;
    [[NSNotificationCenter defaultCenter] removeObserver:self name:NSApplicationDidResignActiveNotification object:NSApp];
    if (_outside != nil) {
        [NSEvent removeMonitor:_outside];
        [_outside release];
        _outside = nil;
    }
    [self _post:NSPopoverWillCloseNotification selector:@selector(popoverWillClose:)];
    [_panel orderOut:nil];
    [self _post:NSPopoverDidCloseNotification selector:@selector(popoverDidClose:)];
}

@end
