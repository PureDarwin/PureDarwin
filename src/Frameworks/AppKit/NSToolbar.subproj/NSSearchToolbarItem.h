// NSSearchToolbarItem.h - a toolbar item that holds a search field
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSToolbarItem.h>

@class NSSearchField;

@interface NSSearchToolbarItem : NSToolbarItem {
    NSSearchField *_searchField;
    BOOL _resignsFirstResponderWithCancel;
    CGFloat _preferredWidthForSearchField;
}
@property (strong) NSSearchField *searchField;
@property BOOL resignsFirstResponderWithCancel;
@property CGFloat preferredWidthForSearchField;
- (void)beginSearchInteraction;
- (void)endSearchInteraction;
@end
