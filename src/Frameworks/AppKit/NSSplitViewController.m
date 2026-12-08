// NSSplitViewController.m - a split view whose panes are view controllers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Panes are added to the split view as their controllers' views, collapsing hides the pane's view
#import <AppKit/NSSplitViewController.h>
#import <AppKit/NSSplitView.h>
#import <Foundation/NSArray.h>

@implementation NSSplitViewItem
@synthesize viewController = _viewController, behavior = _behavior, collapsed = _collapsed, canCollapse = _canCollapse,
            minimumThickness = _minimumThickness, maximumThickness = _maximumThickness,
            preferredThicknessFraction = _preferredThicknessFraction, holdingPriority = _holdingPriority,
            springLoaded = _springLoaded, allowsFullHeightLayout = _allowsFullHeightLayout;

+ (instancetype)splitViewItemWithViewController:(NSViewController *)viewController
{
    NSSplitViewItem *i = [[[self alloc] init] autorelease];

    i->_viewController = [viewController retain];
    i->_minimumThickness = 0;
    i->_maximumThickness = -1;
    i->_preferredThicknessFraction = -1;
    i->_holdingPriority = 250;
    return i;
}

+ (instancetype)sidebarWithViewController:(NSViewController *)viewController
{
    NSSplitViewItem *i = [self splitViewItemWithViewController:viewController];

    i->_behavior = NSSplitViewItemBehaviorSidebar;
    i->_canCollapse = YES;
    i->_minimumThickness = 150;
    i->_maximumThickness = 400;
    i->_holdingPriority = 260;
    return i;
}

+ (instancetype)contentListWithViewController:(NSViewController *)viewController
{
    NSSplitViewItem *i = [self splitViewItemWithViewController:viewController];

    i->_behavior = NSSplitViewItemBehaviorContentList;
    i->_minimumThickness = 270;
    i->_maximumThickness = 400;
    return i;
}

+ (instancetype)inspectorWithViewController:(NSViewController *)viewController
{
    NSSplitViewItem *i = [self splitViewItemWithViewController:viewController];

    i->_behavior = 3; // NSSplitViewItemBehaviorInspector
    i->_canCollapse = YES;
    i->_minimumThickness = 200;
    i->_maximumThickness = 400;
    i->_holdingPriority = 260;
    return i;
}

- (void)setCollapsed:(BOOL)collapsed
{
    _collapsed = collapsed;
    [[_viewController view] setHidden:collapsed];
}

- (void)dealloc
{
    [_viewController release];
    [super dealloc];
}

- (NSInteger)titlebarSeparatorStyle {
    return 0;
}

- (void)setTitlebarSeparatorStyle:(NSInteger)style {
    (void)style;
}

@end

@implementation NSSplitViewController
@synthesize splitView = _splitView;

- (void)_pdCommonInit
{
    if (_items == nil)
        _items = [[NSMutableArray alloc] init];
    if (_splitView == nil) {
        _splitView = [[NSSplitView alloc] initWithFrame:NSMakeRect(0, 0, 400, 300)];
        [_splitView setVertical:YES];
    }
}

- (instancetype)initWithNibName:(NSString *)nibName bundle:(NSBundle *)bundle
{
    if ((self = [super initWithNibName:nibName bundle:bundle])) {
        [self _pdCommonInit];
    }
    return self;
}

- (instancetype)initWithCoder:(NSCoder *)coder
{
    if ((self = [super initWithCoder:coder])) {
        [self _pdCommonInit];
    }
    return self;
}

- (void)dealloc
{
    [_splitView release];
    [_items release];
    [super dealloc];
}

- (void)loadView
{
    [self setView:_splitView];
}

- (NSView *)view
{
    if ([super view] == nil)
        [self setView:_splitView];
    return [super view];
}

- (NSArray *)splitViewItems { return [[_items copy] autorelease]; }

- (void)setSplitViewItems:(NSArray *)items
{
    for (NSSplitViewItem *i in [[_items copy] autorelease])
        [self removeSplitViewItem:i];
    for (NSSplitViewItem *i in items)
        [self addSplitViewItem:i];
}

- (void)insertSplitViewItem:(NSSplitViewItem *)item atIndex:(NSInteger)index
{
    NSView *v = [[item viewController] view];

    if (index < 0 || index > (NSInteger)[_items count])
        index = [_items count];
    [_items insertObject:item atIndex:index];
    [_splitView addSubview:v];
    [_splitView adjustSubviews];
}

- (void)addSplitViewItem:(NSSplitViewItem *)item { [self insertSplitViewItem:item atIndex:[_items count]]; }

- (void)removeSplitViewItem:(NSSplitViewItem *)item
{
    [[[item viewController] view] removeFromSuperview];
    [_items removeObject:item];
    [_splitView adjustSubviews];
}

- (NSSplitViewItem *)splitViewItemForViewController:(NSViewController *)viewController
{
    for (NSSplitViewItem *i in _items) {
        if ([i viewController] == viewController)
            return i;
    }
    return nil;
}

- (void)toggleSidebar:(id)sender
{
    for (NSSplitViewItem *i in _items) {
        if ([i behavior] == NSSplitViewItemBehaviorSidebar) {
            [i setCollapsed:![i isCollapsed]];
            [_splitView adjustSubviews];
            return;
        }
    }
}
@end
