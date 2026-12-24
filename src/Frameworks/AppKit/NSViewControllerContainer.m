// NSViewControllerContainer.m - child view controllers, and view controllers shown by another one
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#import <AppKit/NSPopover.h>
#import <AppKit/NSViewController.h>

// what presentViewControllerAsSheet: and its two siblings pass on to presentViewController:animator:
@interface PDSheetAnimator : NSObject <NSViewControllerPresentationAnimator> {
    NSWindow *_window;
}
@end

@interface PDModalWindowAnimator : NSObject <NSViewControllerPresentationAnimator> {
    NSWindow *_window;
}
@end

@interface PDPopoverAnimator : NSObject <NSViewControllerPresentationAnimator> {
@public
    NSPopover *_popover;
    NSRect _rect;
    NSView *_view;
    NSRectEdge _edge;
    NSPopoverBehavior _behavior;
}
@end

static NSWindow *presentedWindow(NSViewController *controller, NSUInteger style)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 100, 100) styleMask:style
                                                     backing:NSBackingStoreBuffered defer:YES];

    [window setReleasedWhenClosed:NO];
    [window setContentViewController:controller];
    [window setDelegate:(id)controller];
    return window;
}

// the view leaves its window, so its controller can be presented again
static void dropWindow(NSWindow *window, NSViewController *controller)
{
    [window orderOut:nil];
    [window setDelegate:nil];
    [window setContentViewController:nil];
    [[controller viewIfLoaded] removeFromSuperview];
}

@implementation PDSheetAnimator
- (void)animatePresentationOfViewController:(NSViewController *)controller fromViewController:(NSViewController *)from
{
    _window = presentedWindow(controller, NSWindowStyleMaskTitled | NSWindowStyleMaskResizable);
    [[[from view] window] beginSheet:_window completionHandler:nil];
}
- (void)animateDismissalOfViewController:(NSViewController *)controller fromViewController:(NSViewController *)from
{
    [[_window sheetParent] endSheet:_window];
    dropWindow(_window, controller);
    [_window autorelease];
    _window = nil;
}
@end

@implementation PDModalWindowAnimator
- (void)run
{
    if (_window != nil)
        [NSApp runModalForWindow:_window];
}
- (void)animatePresentationOfViewController:(NSViewController *)controller fromViewController:(NSViewController *)from
{
    _window = presentedWindow(controller, NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable);
    [_window setTitle:[controller title] ?: @""];
    [_window center];
    [_window makeKeyAndOrderFront:nil];
    [[NSNotificationCenter defaultCenter] addObserver:controller selector:@selector(dismissController:)
                                                 name:NSWindowWillCloseNotification object:_window];
    // the caller goes on, the window is modal from the next turn of the run loop
    [self performSelector:@selector(run) withObject:nil afterDelay:0
                  inModes:@[ NSDefaultRunLoopMode, NSModalPanelRunLoopMode ]];
}
- (void)animateDismissalOfViewController:(NSViewController *)controller fromViewController:(NSViewController *)from
{
    NSWindow *window = [_window autorelease];

    _window = nil;
    [NSObject cancelPreviousPerformRequestsWithTarget:self];
    [[NSNotificationCenter defaultCenter] removeObserver:controller name:NSWindowWillCloseNotification object:window];
    if ([NSApp modalWindow] == window)
        [NSApp stopModal];
    dropWindow(window, controller);
}
@end

@implementation PDPopoverAnimator
- (void)dealloc
{
    [_view release];
    [super dealloc];
}
- (void)animatePresentationOfViewController:(NSViewController *)controller fromViewController:(NSViewController *)from
{
    _popover = [[NSPopover alloc] init];
    [_popover setContentViewController:controller];
    [_popover setDelegate:(id)controller];
    [_popover setBehavior:_behavior];
    [_popover showRelativeToRect:_rect ofView:_view preferredEdge:_edge];
    [[NSNotificationCenter defaultCenter] addObserver:controller selector:@selector(dismissController:)
                                                 name:NSPopoverDidCloseNotification object:_popover];
}
- (void)animateDismissalOfViewController:(NSViewController *)controller fromViewController:(NSViewController *)from
{
    NSPopover *popover = [_popover autorelease];

    _popover = nil;
    [[NSNotificationCenter defaultCenter] removeObserver:controller name:NSPopoverDidCloseNotification object:popover];
    [popover close];
    [popover setDelegate:nil];
    [[controller viewIfLoaded] removeFromSuperview];
}
@end

@implementation NSViewController (NSViewControllerContainer)

- (NSViewController *)parentViewController
{
    return _parentViewController;
}

- (NSArray *)childViewControllers
{
    return _childViewControllers != nil ? [[_childViewControllers copy] autorelease] : @[];
}

- (void)setChildViewControllers:(NSArray *)children
{
    for (NSViewController *child in [self childViewControllers])
        if (![children containsObject:child])
            [child removeFromParentViewController];
    for (NSViewController *child in children)
        if ([child parentViewController] != self)
            [self addChildViewController:child];
    [_childViewControllers setArray:children];
}

- (void)addChildViewController:(NSViewController *)child
{
    [self insertChildViewController:child atIndex:[[self childViewControllers] count]];
}

- (void)insertChildViewController:(NSViewController *)child atIndex:(NSInteger)index
{
    if (child == nil || index < 0 || (NSUInteger)index > [_childViewControllers count])
        [NSException raise:NSInvalidArgumentException format:@"-[%@ %@] child %@ at index %ld of %lu", [self class],
                    NSStringFromSelector(_cmd), child, (long)index, (unsigned long)[_childViewControllers count]];
    [[child retain] autorelease];
    if ([child parentViewController] != nil) {
        [child removeFromParentViewController];
        index = MIN((NSUInteger)index, [_childViewControllers count]);
    }
    if (_childViewControllers == nil)
        _childViewControllers = [[NSMutableArray alloc] init];
    [_childViewControllers insertObject:child atIndex:index];
    child->_parentViewController = self;
}

- (void)removeChildViewControllerAtIndex:(NSInteger)index
{
    NSViewController *child = [[[_childViewControllers objectAtIndex:index] retain] autorelease];

    child->_parentViewController = nil;
    [_childViewControllers removeObjectAtIndex:index];
}

- (void)removeFromParentViewController
{
    NSUInteger index = [[_parentViewController childViewControllers] indexOfObjectIdenticalTo:self];

    if (_parentViewController != nil && index != NSNotFound)
        [_parentViewController removeChildViewControllerAtIndex:index];
}

- (NSSize)preferredContentSize
{
    return _preferredContentSize;
}

- (void)setPreferredContentSize:(NSSize)size
{
    if (NSEqualSizes(size, _preferredContentSize))
        return;
    _preferredContentSize = size;
    [_parentViewController preferredContentSizeDidChangeForViewController:self];
    [_presentingViewController preferredContentSizeDidChangeForViewController:self];
    [[NSNotificationCenter defaultCenter] postNotificationName:@"_PDPreferredContentSize" object:self];
}

- (void)preferredContentSizeDidChangeForViewController:(NSViewController *)controller
{
}

- (NSPoint)preferredScreenOrigin
{
    return _preferredScreenOrigin;
}

- (void)setPreferredScreenOrigin:(NSPoint)origin
{
    _preferredScreenOrigin = origin;
}

// only app extensions use these two: small but not empty, and as large as the app likes
- (NSSize)preferredMinimumSize
{
    return NSMakeSize(1, 1);
}

- (NSSize)preferredMaximumSize
{
    return NSMakeSize(CGFLOAT_MAX, CGFLOAT_MAX);
}

- (NSArray *)presentedViewControllers
{
    return [_presentations count] ? [_presentations valueForKey:@"controller"] : nil;
}

- (NSViewController *)presentingViewController
{
    for (NSViewController *c = self; c != nil; c = c->_parentViewController)
        if (c->_presentingViewController != nil)
            return c->_presentingViewController;
    return nil;
}

- (void)presentViewController:(NSViewController *)controller animator:(id<NSViewControllerPresentationAnimator>)animator
{
    if (controller == nil || animator == nil)
        [NSException raise:NSInvalidArgumentException format:@"-[%@ %@] needs a view controller and an animator", [self class],
                    NSStringFromSelector(_cmd)];
    if (controller->_presentingViewController != nil || [[controller viewIfLoaded] window] != nil)
        [NSException raise:NSInvalidArgumentException format:@"%@ is already visible", controller];
    if ([[self view] window] == nil)
        [NSException raise:NSInvalidArgumentException format:@"the view of %@ has no window to present %@ from", self, controller];
    if (_presentations == nil)
        _presentations = [[NSMutableArray alloc] init];
    // the presenter stays alive until the dismissal, which its animator needs it for
    [_presentations addObject:@{ @"controller" : controller, @"animator" : animator, @"presenter" : self }];
    controller->_presentingViewController = self;
    [animator animatePresentationOfViewController:controller fromViewController:self];
}

- (void)dismissViewController:(NSViewController *)controller
{
    for (NSDictionary *presentation in [[_presentations copy] autorelease]) {
        if ([presentation objectForKey:@"controller"] != controller)
            continue;
        [[presentation retain] autorelease];
        [_presentations removeObjectIdenticalTo:presentation];
        controller->_presentingViewController = nil;
        [[presentation objectForKey:@"animator"] animateDismissalOfViewController:controller fromViewController:self];
        return;
    }
}

- (IBAction)dismissController:(id)sender
{
    for (NSViewController *c = self; c != nil; c = c->_parentViewController)
        if (c->_presentingViewController != nil) {
            [c->_presentingViewController dismissViewController:c];
            return;
        }
}

- (void)presentViewControllerAsSheet:(NSViewController *)controller
{
    [self presentViewController:controller animator:[[[PDSheetAnimator alloc] init] autorelease]];
}

- (void)presentViewControllerAsModalWindow:(NSViewController *)controller
{
    [self presentViewController:controller animator:[[[PDModalWindowAnimator alloc] init] autorelease]];
}

- (void)presentViewController:(NSViewController *)controller asPopoverRelativeToRect:(NSRect)rect ofView:(NSView *)view
                preferredEdge:(NSRectEdge)edge behavior:(NSPopoverBehavior)behavior
{
    PDPopoverAnimator *animator = [[[PDPopoverAnimator alloc] init] autorelease];

    if (view == nil)
        [NSException raise:NSInvalidArgumentException format:@"-[%@ %@] needs a view", [self class], NSStringFromSelector(_cmd)];
    animator->_rect = rect;
    animator->_view = [view retain];
    animator->_edge = edge;
    animator->_behavior = behavior;
    [self presentViewController:controller animator:animator];
}

// the views change places at once, PD has no transition animations
- (void)transitionFromViewController:(NSViewController *)from toViewController:(NSViewController *)to
                             options:(NSViewControllerTransitionOptions)options completionHandler:(void (^)(void))completion
{
    NSView *old = [from view], *holder = [old superview];

    if ([from parentViewController] != self || [to parentViewController] != self)
        [NSException raise:NSInvalidArgumentException format:@"%@ and %@ are not both children of %@", from, to, self];
    if (holder == nil)
        [NSException raise:NSInvalidArgumentException format:@"the view of %@ has no superview", from];
    [[to view] setFrame:[old frame]];
    [holder replaceSubview:old with:[to view]];
    if (completion != nil)
        dispatch_async(dispatch_get_main_queue(), completion);
}

- (NSView *)viewIfLoaded
{
    return [self isViewLoaded] ? [self view] : nil;
}

- (void)loadViewIfNeeded
{
    [self view];
}

@end
