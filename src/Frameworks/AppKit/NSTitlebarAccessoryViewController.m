// NSTitlebarAccessoryViewController.m - a view in a window's title bar area
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSTitlebarAccessoryViewController.h>
#import "NSWindowMenuBar.h"
#import <AppKit/NSView.h>
#import <Foundation/Foundation.h>
#import <objc/runtime.h>
#import <AppKit/NSInterfaceTheme.h>

@interface NSView (PDControlsOverlay)
- (NSRect)_controlsOverlayFrame;
@end

static char PDAccessoriesKey;

@interface NSWindow (PDTitlebarAccessories)
- (void)_accessoryResized:(NSNotification *)notification;
- (CGFloat)_pdChromeHeight;
@end

@implementation NSTitlebarAccessoryViewController

@synthesize layoutAttribute = _layoutAttribute, fullScreenMinHeight = _fullScreenMinHeight, automaticallyAdjustsSize = _automaticallyAdjustsSize;

- (instancetype)initWithNibName:(NSString *)name bundle:(NSBundle *)bundle
{
    if ((self = [super initWithNibName:name bundle:bundle]) == nil)
        return nil;
    _layoutAttribute = NSLayoutAttributeBottom;
    _automaticallyAdjustsSize = YES;
    return self;
}

- (BOOL)isHidden
{
    return _hidden;
}

- (void)setHidden:(BOOL)hidden
{
    _hidden = hidden;
    [[self view] setHidden:hidden];
    [[[self view] window] _accessoryResized:nil];
}

@end

@implementation NSWindow (TitlebarAccessories)

- (NSMutableArray *)_accessories
{
    NSMutableArray *accessories = objc_getAssociatedObject(self, &PDAccessoriesKey);

    if (accessories == nil) {
        accessories = [NSMutableArray array];
        objc_setAssociatedObject(self, &PDAccessoriesKey, accessories, OBJC_ASSOCIATION_RETAIN);
    }
    return accessories;
}

- (NSArray *)titlebarAccessoryViewControllers
{
    return [[[self _accessories] copy] autorelease];
}

- (void)setTitlebarAccessoryViewControllers:(NSArray *)controllers
{
    while ([[self _accessories] count])
        [self removeTitlebarAccessoryViewControllerAtIndex:0];
    for (NSTitlebarAccessoryViewController *controller in controllers)
        [self addTitlebarAccessoryViewController:controller];
}

// what the accessories below the title bar and toolbar take from the content
- (CGFloat)_pdBottomAccessoryHeight
{
    CGFloat height = 0;

    for (NSTitlebarAccessoryViewController *controller in objc_getAssociatedObject(self, &PDAccessoriesKey))
        if ([controller layoutAttribute] == NSLayoutAttributeBottom && ![controller isHidden])
            height += NSHeight([[controller view] frame]);
    return height;
}

- (void)_accessoryResized:(NSNotification *)notification
{
    NSView *frameView = [[self contentView] superview];

    [frameView resizeSubviewsWithOldSize:[frameView bounds].size];
    [frameView setNeedsDisplay:YES];
}

// bottom accessories span the window below the title bar and toolbar with the height of their views. The others sit in
// the title bar and are as tall, a top one starts after the lights, side ones keep their width
- (void)_layoutTitlebarAccessories
{
    NSView *frameView = [[self contentView] superview];
    NSRect bounds = [frameView bounds];
    CGFloat lights = [frameView respondsToSelector:@selector(_controlsOverlayFrame)] ? NSMaxX([(id)frameView _controlsOverlayFrame]) : 72;
    CGFloat right = NSMaxX(bounds), left = NSMinX(bounds) + lights;
    CGFloat height = PDThemeMetric(@"windowTitleBarHeight");
    CGFloat below = NSMaxY(bounds) - [self _pdChromeHeight] - ([self _pdMenuStrip] != nil ? [self _pdMenuStripExtra] : 0);

    for (NSTitlebarAccessoryViewController *controller in [self _accessories]) {
        NSView *view = [controller view];
        CGFloat width = NSWidth([view frame]);
        NSRect frame;

        if ([controller layoutAttribute] == NSLayoutAttributeRight || [controller layoutAttribute] == NSLayoutAttributeTrailing) {
            right -= width;
            frame = NSMakeRect(right, NSMaxY(bounds) - height, width, height);
        } else if ([controller layoutAttribute] == NSLayoutAttributeLeft || [controller layoutAttribute] == NSLayoutAttributeLeading) {
            frame = NSMakeRect(left, NSMaxY(bounds) - height, width, height);
            left += width;
        } else if ([controller layoutAttribute] == NSLayoutAttributeTop) {
            frame = NSMakeRect(NSMinX(bounds) + lights, NSMaxY(bounds) - height, MAX(0, NSWidth(bounds) - lights), height);
        } else {
            CGFloat own = NSHeight([view frame]);

            if ([controller isHidden])
                continue;
            below -= own;
            frame = NSMakeRect(NSMinX(bounds), below, NSWidth(bounds), own);
        }
        [view setAutoresizingMask:NSViewNotSizable];
        [view setPostsFrameChangedNotifications:NO];
        [view setFrame:frame];
        [view setPostsFrameChangedNotifications:YES];
    }
}

// whether a view is one of the window's titlebar accessories, the frame view leaves those to the layout above
- (BOOL)_isTitlebarAccessoryView:(NSView *)view
{
    for (NSTitlebarAccessoryViewController *controller in [self _accessories])
        if ([controller view] == view)
            return YES;
    return NO;
}

- (void)insertTitlebarAccessoryViewController:(NSTitlebarAccessoryViewController *)controller atIndex:(NSInteger)index
{
    NSView *frameView = [[self contentView] superview];

    [[self _accessories] insertObject:controller atIndex:(NSUInteger)index];
    if (frameView != nil)
        [frameView addSubview:[controller view]];
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(_accessoryResized:) name:NSViewFrameDidChangeNotification object:[controller view]];
    [self _accessoryResized:nil];
}

- (void)addTitlebarAccessoryViewController:(NSTitlebarAccessoryViewController *)controller
{
    [self insertTitlebarAccessoryViewController:controller atIndex:(NSInteger)[[self _accessories] count]];
}

- (void)removeTitlebarAccessoryViewControllerAtIndex:(NSInteger)index
{
    NSTitlebarAccessoryViewController *controller = [[self _accessories] objectAtIndex:(NSUInteger)index];

    [[NSNotificationCenter defaultCenter] removeObserver:self name:NSViewFrameDidChangeNotification object:[controller view]];
    [[controller view] removeFromSuperview];
    [[self _accessories] removeObjectAtIndex:(NSUInteger)index];
    [self _accessoryResized:nil];
}

@end
