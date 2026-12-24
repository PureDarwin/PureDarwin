/*
 * NSWindowMenuBar.m - the main menu as a strip inside a window, for sessions without a menu bar service.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import "NSWindowMenuBar.h"
#import <AppKit/NSApplication.h>
#import <AppKit/NSMenu.h>
#import <AppKit/NSMenuView.h>
#import <AppKit/NSPanel.h>
#import <AppKit/NSView.h>
#import "NSThemeFrame.h"

#define PD_MENU_STRIP_HEIGHT 26.0

@interface NSThemeFrame (PDTitleHeight)
-(CGFloat)_titleHeight;
@end

static BOOL pdInWindowMenusActive;

void PDSetInWindowMenusActive(BOOL on) {
    pdInWindowMenusActive = on;
}

BOOL PDInWindowMenusActive(void) {
    return pdInWindowMenusActive;
}

// the same rule as -_pdWantsMenuStrip, for what a class and style can tell
static BOOL PDStyleCarriesMenuStrip(Class windowClass, NSWindowStyleMask styleMask) {
    if(!pdInWindowMenusActive || [windowClass isSubclassOfClass:[NSPanel class]])
        return NO;
    if(!(styleMask & NSTitledWindowMask) || (styleMask & (NSFullScreenWindowMask|NSDocModalWindowMask)))
        return NO;
    return YES;
}

static CGFloat PDMenuStripHeight(NSWindowStyleMask styleMask, CGFloat titleHeight) {
    return PD_MENU_STRIP_HEIGHT + ((styleMask & NSFullSizeContentViewWindowMask) ? titleHeight : 0);
}

CGFloat PDMenuStripExtraForStyle(Class windowClass, NSWindowStyleMask styleMask, CGFloat titleHeight) {
    return PDStyleCarriesMenuStrip(windowClass, styleMask) ? PDMenuStripHeight(styleMask, titleHeight) : 0;
}

@implementation NSWindow (PDInWindowMenu)

- (NSView *)_pdMenuStrip {
    return _menuView;
}

// under a full-size content view the content began at the top of the frame, below the strip it begins under the title bar too
- (CGFloat)_pdMenuStripExtra {
    CGFloat title = 32;

    if(_menuView == nil)
        return 0;
    if([_backgroundView respondsToSelector:@selector(_titleHeight)])
        title = [_backgroundView _titleHeight];
    return PDMenuStripHeight(_styleMask, title);
}

- (BOOL)_pdWantsMenuStrip {
    if([self isKindOfClass:[NSPanel class]] || [self isSheet])
        return NO;
    if(!(_styleMask & NSTitledWindowMask) || (_styleMask & NSFullScreenWindowMask))
        return NO;
    // a transparent title bar without a title is a frame the app draws itself, as Electron does for its custom header
    if(_titlebarAppearsTransparent && _titleVisibility == NSWindowTitleHidden)
        return NO;
    return _level == NSNormalWindowLevel && [self windowNumber] != 0;
}

- (void)_pdSetMenuStrip:(BOOL)on {
    if(on == (_menuView != nil))
        return;

    NSRect frame = [self frame];
    NSUInteger mask = [[self contentView] autoresizingMask];
    CGFloat before = [self _pdMenuStripExtra];
    NSView *gone = nil;

    if(on) {
        NSMenuView *strip = [[NSMenuView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth([_backgroundView bounds]), PD_MENU_STRIP_HEIGHT)];

        [strip setHorizontal:YES];
        [strip setMenu:[NSApp mainMenu]];
        _menuView = strip;
        [_backgroundView addSubview:strip];
        [strip release];
    } else {
        gone = _menuView;
        _menuView = nil;
        [gone removeFromSuperview];
    }
    // the frame keeps its size when the strip goes, its height goes back to the content
    if(gone != nil) {
        [_backgroundView resizeSubviewsWithOldSize:[_backgroundView frame].size];
        [_backgroundView setNeedsDisplay:YES];
        return;
    }
    // the content keeps its size, the frame grows at the bottom as a toolbar does
    CGFloat delta = [self _pdMenuStripExtra] - before;

    frame.size.height += delta;
    frame.origin.y -= delta;
    [[self contentView] setAutoresizingMask:NSViewNotSizable];
    [self setFrame:frame display:NO animate:NO];
    [[self contentView] setAutoresizingMask:mask];
    [_backgroundView resizeSubviewsWithOldSize:[_backgroundView frame].size];
    [_backgroundView setNeedsDisplay:YES];
}

@end
