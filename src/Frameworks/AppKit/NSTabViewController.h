/*
 * Copyright (c) 2026 The PureDarwin Project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/.
 */

#import <AppKit/NSViewController.h>
#import <AppKit/NSTabView.h>
#import <AppKit/NSTabViewItem.h>

typedef NS_ENUM(NSInteger, NSTabViewControllerTabStyle) {
    NSTabViewControllerTabStyleSegmentedControlOnTop = 0,
    NSTabViewControllerTabStyleSegmentedControlOnBottom,
    NSTabViewControllerTabStyleToolbar,
    NSTabViewControllerTabStyleUnspecified = -1
};

@interface NSTabViewItem (NSTabViewItemViewController)
+ (instancetype)tabViewItemWithViewController:(NSViewController *)viewController;
@property (strong) NSViewController *viewController;
@end

/* A view controller that shows one of its child view controllers at a time, in a tab view. */
@interface NSTabViewController : NSViewController {
    NSTabView *_tabView;
    NSMutableArray *_children;
    NSTabViewControllerTabStyle _tabStyle;
    BOOL _canPropagateSelectedChildViewControllerTitle;
}

@property NSTabViewControllerTabStyle tabStyle;
@property (strong) NSTabView *tabView;
@property NSInteger selectedTabViewItemIndex;
@property (copy) NSArray<NSTabViewItem *> *tabViewItems;
@property BOOL canPropagateSelectedChildViewControllerTitle;
@property (copy) NSArray<NSViewController *> *childViewControllers;

- (void)addTabViewItem:(NSTabViewItem *)item;
- (void)insertTabViewItem:(NSTabViewItem *)item atIndex:(NSInteger)index;
- (void)removeTabViewItem:(NSTabViewItem *)item;
- (NSTabViewItem *)tabViewItemForViewController:(NSViewController *)viewController;
- (void)addChildViewController:(NSViewController *)child;
- (void)tabView:(NSTabView *)tabView didSelectTabViewItem:(NSTabViewItem *)item;

@end
