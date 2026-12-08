// NSSearchToolbarItem.m - a toolbar item that holds a search field
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSSearchToolbarItem.h>
#import <AppKit/NSSearchField.h>
#import <AppKit/NSWindow.h>

@implementation NSSearchToolbarItem

- (instancetype)initWithItemIdentifier:(NSString *)identifier
{
    if ((self = [super initWithItemIdentifier:identifier]) == nil)
        return nil;
    _resignsFirstResponderWithCancel = YES;
    [self setSearchField:[[[NSSearchField alloc] initWithFrame:NSMakeRect(0, 0, 140, 22)] autorelease]];
    return self;
}

- (void)dealloc
{
    [_searchField release];
    [super dealloc];
}

- (NSSearchField *)searchField
{
    return _searchField;
}

- (void)setSearchField:(NSSearchField *)field
{
    [field retain];
    [_searchField release];
    _searchField = field;
    [self setView:field];
}

- (BOOL)resignsFirstResponderWithCancel { return _resignsFirstResponderWithCancel; }
- (void)setResignsFirstResponderWithCancel:(BOOL)flag { _resignsFirstResponderWithCancel = flag; }
- (CGFloat)preferredWidthForSearchField { return _preferredWidthForSearchField; }
- (void)setPreferredWidthForSearchField:(CGFloat)width { _preferredWidthForSearchField = width; }

- (void)beginSearchInteraction
{
    [[_searchField window] makeFirstResponder:_searchField];
}

- (void)endSearchInteraction
{
    if ([[_searchField window] firstResponder] == [_searchField currentEditor])
        [[_searchField window] makeFirstResponder:nil];
}

@end
