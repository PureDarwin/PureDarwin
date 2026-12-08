/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSTabViewController.h>
#import <objc/runtime.h>

static char PDTabItemControllerKey;

@implementation NSTabViewItem (NSTabViewItemViewController)

+ (instancetype)tabViewItemWithViewController:(NSViewController *)viewController {
    NSTabViewItem *item = [[[self alloc] initWithIdentifier:nil] autorelease];

    [item setViewController:viewController];
    if ([viewController title] != nil)
        [item setLabel:[viewController title]];
    return item;
}

- (NSViewController *)viewController {
    return objc_getAssociatedObject(self, &PDTabItemControllerKey);
}

// the item shows its controller's view, loaded when it is set
- (void)setViewController:(NSViewController *)viewController {
    objc_setAssociatedObject(self, &PDTabItemControllerKey, viewController, OBJC_ASSOCIATION_RETAIN);
    if (viewController != nil)
        [self setView:[viewController view]];
}

@end

@implementation NSTabViewController

@synthesize tabStyle = _tabStyle, canPropagateSelectedChildViewControllerTitle = _canPropagateSelectedChildViewControllerTitle;

- (instancetype)initWithNibName:(NSString *)name bundle:(NSBundle *)bundle {
    if ((self = [super initWithNibName:name bundle:bundle]) != nil) {
        _children = [[NSMutableArray alloc] init];
        _canPropagateSelectedChildViewControllerTitle = YES;
    }
    return self;
}

- (void)dealloc {
    [_tabView setDelegate:nil];
    [_tabView release];
    [_children release];
    [super dealloc];
}

- (NSTabView *)tabView {
    if (_tabView == nil) {
        _tabView = [[NSTabView alloc] initWithFrame:NSMakeRect(0, 0, 480, 270)];
        [_tabView setTabViewType:NSNoTabsNoBorder];
        [_tabView setDelegate:self];
    }
    return _tabView;
}

- (void)setTabView:(NSTabView *)tabView {
    [tabView retain];
    [_tabView setDelegate:nil];
    [_tabView release];
    _tabView = tabView;
    [_tabView setDelegate:self];
}

- (void)loadView {
    [self setView:[self tabView]];
}

- (NSArray<NSTabViewItem *> *)tabViewItems {
    return [[self tabView] tabViewItems];
}

- (void)setTabViewItems:(NSArray<NSTabViewItem *> *)items {
    while ([[self tabView] numberOfTabViewItems] > 0)
        [self removeTabViewItem:[[self tabView] tabViewItemAtIndex:0]];
    for (NSTabViewItem *item in items)
        [self addTabViewItem:item];
}

- (NSArray<NSViewController *> *)childViewControllers {
    return [[_children copy] autorelease];
}

- (void)setChildViewControllers:(NSArray<NSViewController *> *)children {
    NSMutableArray *items = [NSMutableArray array];

    for (NSViewController *child in children)
        [items addObject:[NSTabViewItem tabViewItemWithViewController:child]];
    [self setTabViewItems:items];
}

- (void)addTabViewItem:(NSTabViewItem *)item {
    [self insertTabViewItem:item atIndex:[[self tabView] numberOfTabViewItems]];
}

- (void)insertTabViewItem:(NSTabViewItem *)item atIndex:(NSInteger)index {
    NSViewController *child = [item viewController];

    if (child != nil && ![_children containsObject:child])
        [_children insertObject:child atIndex:MIN((NSUInteger)index, [_children count])];
    [[self tabView] insertTabViewItem:item atIndex:(int)index];
}

- (void)removeTabViewItem:(NSTabViewItem *)item {
    NSViewController *child = [item viewController];

    if (child != nil)
        [_children removeObject:child];
    [[self tabView] removeTabViewItem:item];
}

- (NSTabViewItem *)tabViewItemForViewController:(NSViewController *)viewController {
    for (NSTabViewItem *item in [self tabViewItems])
        if ([item viewController] == viewController)
            return item;
    return nil;
}

- (void)addChildViewController:(NSViewController *)child {
    [self addTabViewItem:[NSTabViewItem tabViewItemWithViewController:child]];
}

- (NSInteger)selectedTabViewItemIndex {
    NSTabViewItem *item = [[self tabView] selectedTabViewItem];

    return item ? [[self tabView] indexOfTabViewItem:item] : -1;
}

- (void)setSelectedTabViewItemIndex:(NSInteger)index {
    if (index >= 0 && index < [[self tabView] numberOfTabViewItems])
        [[self tabView] selectTabViewItemAtIndex:(int)index];
}

// the selected child's title becomes this controller's title
- (void)tabView:(NSTabView *)tabView didSelectTabViewItem:(NSTabViewItem *)item {
    if (_canPropagateSelectedChildViewControllerTitle && [[item viewController] title] != nil)
        [self setTitle:[[item viewController] title]];
}

@end
