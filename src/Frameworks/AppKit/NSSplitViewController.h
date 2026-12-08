// NSSplitViewController.h - a split view whose panes are view controllers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSViewController.h>

@class NSSplitView, NSSplitViewItem, NSMutableArray, NSArray;

typedef NS_ENUM(NSInteger, NSSplitViewItemBehavior) {
    NSSplitViewItemBehaviorDefault = 0,
    NSSplitViewItemBehaviorSidebar = 1,
    NSSplitViewItemBehaviorContentList = 2,
};

@interface NSSplitViewItem : NSObject {
    NSViewController *_viewController;
    NSSplitViewItemBehavior _behavior;
    BOOL _collapsed, _canCollapse, _springLoaded, _allowsFullHeightLayout;
    CGFloat _minimumThickness, _maximumThickness, _preferredThicknessFraction;
    float _holdingPriority;
}
+ (instancetype)splitViewItemWithViewController:(NSViewController *)viewController;
+ (instancetype)sidebarWithViewController:(NSViewController *)viewController;
+ (instancetype)contentListWithViewController:(NSViewController *)viewController;
@property(retain) NSViewController *viewController;
@property(readonly) NSSplitViewItemBehavior behavior;
@property(getter=isCollapsed) BOOL collapsed;
@property BOOL canCollapse;
@property CGFloat minimumThickness;
@property CGFloat maximumThickness;
@property CGFloat preferredThicknessFraction;
@property float holdingPriority;
@property(getter=isSpringLoaded) BOOL springLoaded;
@property BOOL allowsFullHeightLayout;
@end

@interface NSSplitViewController : NSViewController {
    NSSplitView *_splitView;
    NSMutableArray *_items;
}
@property(retain) NSSplitView *splitView;
@property(copy) NSArray *splitViewItems;
- (void)addSplitViewItem:(NSSplitViewItem *)splitViewItem;
- (void)insertSplitViewItem:(NSSplitViewItem *)splitViewItem atIndex:(NSInteger)index;
- (void)removeSplitViewItem:(NSSplitViewItem *)splitViewItem;
- (NSSplitViewItem *)splitViewItemForViewController:(NSViewController *)viewController;
- (void)toggleSidebar:(id)sender;
@end
