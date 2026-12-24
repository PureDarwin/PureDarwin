// NSMenuToolbarItem.m - a toolbar item that shows a menu
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSMenuToolbarItem.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSMenu.h>
#import <AppKit/NSMenuItem.h>
#import <AppKit/NSToolbar.h>
#import <AppKit/NSView.h>
#import <AppKit/NSWindow.h>

#define INDICATOR_WIDTH 14
// how long a press on an item with an action lasts before it shows the menu
#define HOLD_TIME 0.5

@interface NSToolbarItem (PDMenu)
- (void)_layoutToolbar;
- (void)drawInRect:(NSRect)bounds highlighted:(BOOL)highlighted;
- (NSSize)sizeForSizeMode:(NSToolbarSizeMode)sizeMode displayMode:(NSToolbarDisplayMode)displayMode minSize:(NSSize)minSize maxSize:(NSSize)maxSize;
@end

@implementation NSMenuToolbarItem

- (instancetype)initWithItemIdentifier:(NSString *)identifier
{
    if ((self = [super initWithItemIdentifier:identifier]) == nil)
        return nil;
    _menu = [[NSMenu alloc] initWithTitle:@""];
    _showsIndicator = YES;
    return self;
}

- (id)copyWithZone:(NSZone *)zone
{
    NSMenuToolbarItem *copy = [super copyWithZone:zone];

    copy->_menu = [_menu copy];
    return copy;
}

- (void)dealloc
{
    [_menu release];
    [super dealloc];
}

- (NSMenu *)menu { return _menu; }

- (void)setMenu:(NSMenu *)menu
{
    [menu retain];
    [_menu release];
    _menu = menu;
}

- (BOOL)showsIndicator { return _showsIndicator; }

- (void)setShowsIndicator:(BOOL)flag
{
    _showsIndicator = flag;
    [self _layoutToolbar];
}

// in the overflow menu the item opens its menu as a submenu
- (NSMenuItem *)menuFormRepresentation
{
    NSMenuItem *item;

    if (_menuFormRepresentation != nil)
        return _menuFormRepresentation;
    item = [[[NSMenuItem alloc] initWithTitle:[self label] action:NULL keyEquivalent:@""] autorelease];
    [item setImage:[self image]];
    [item setSubmenu:[[_menu copy] autorelease]];
    return item;
}

// without an action there is no target to ask, the menu can always be opened
- (void)validate
{
    if ([self action] != NULL)
        [super validate];
    else if (![self isEnabled])
        [self setEnabled:YES];
}

- (NSSize)sizeForSizeMode:(NSToolbarSizeMode)sizeMode displayMode:(NSToolbarDisplayMode)displayMode minSize:(NSSize)minSize maxSize:(NSSize)maxSize
{
    NSSize size = [super sizeForSizeMode:sizeMode displayMode:displayMode minSize:minSize maxSize:maxSize];

    if (_showsIndicator)
        size.width += INDICATOR_WIDTH;
    return size;
}

- (void)drawInRect:(NSRect)bounds highlighted:(BOOL)highlighted
{
    NSBezierPath *path;
    CGFloat x, y;

    if (!_showsIndicator) {
        [super drawInRect:bounds highlighted:highlighted];
        return;
    }
    bounds.size.width -= INDICATOR_WIDTH;
    [super drawInRect:bounds highlighted:highlighted];
    x = floor(NSMaxX(bounds) + INDICATOR_WIDTH / 2) - 1;
    y = floor(NSMidY(bounds)) + 2;
    path = [NSBezierPath bezierPath];
    [path moveToPoint:NSMakePoint(x - 3, y)];
    [path lineToPoint:NSMakePoint(x, y - 3)];
    [path lineToPoint:NSMakePoint(x + 3, y)];
    [path setLineWidth:1.5];
    [[self isEnabled] ? [NSColor controlTextColor] : [NSColor disabledControlTextColor] set];
    [path stroke];
    // with an action the indicator is a segment of its own
    if ([self action] != NULL) {
        [[NSColor colorWithCalibratedWhite:0.0 alpha:0.2] set];
        NSRectFill(NSMakeRect(NSMaxX(bounds), y - 7, 1, 12));
    }
}

// YES when the press showed the menu, NO leaves it to the action
- (BOOL)_trackMenuWithEvent:(NSEvent *)event inView:(NSView *)view
{
    NSRect bounds = [view bounds];
    NSPoint point = [view convertPoint:[event locationInWindow] fromView:nil];
    NSEvent *up;

    if (_menu == nil)
        return NO;
    if ([self action] != NULL && !(_showsIndicator && point.x >= NSMaxX(bounds) - INDICATOR_WIDTH)) {
        // a short press is the action's, its mouse-up stays queued for the tracking that follows
        up = [[view window] nextEventMatchingMask:NSLeftMouseUpMask untilDate:[NSDate dateWithTimeIntervalSinceNow:HOLD_TIME]
                                           inMode:NSEventTrackingRunLoopMode dequeue:NO];
        if (up != nil)
            return NO;
    }
    [_menu popUpMenuPositioningItem:nil atLocation:NSMakePoint(NSMinX(bounds), [view isFlipped] ? NSMaxY(bounds) : NSMinY(bounds)) inView:view];
    return YES;
}

@end
