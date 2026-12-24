#import <AppKit/NSResponder.h>

#import <AppKit/NSWindow.h>

#import <AppKit/NSPopover.h>

@class NSView, NSViewController;

NS_ASSUME_NONNULL_BEGIN


@interface NSViewController : NSResponder <NSCoding> {
    NSString *_nibName;
    NSBundle *_nibBundle;
    id _representedObject;
    NSString *_title;
    NSView *_view;
    id _autounbinder;
@package
    NSMutableArray *_childViewControllers;
    NSViewController *_parentViewController;
    NSMutableArray *_presentations;
    NSViewController *_presentingViewController;
    NSMutableArray *_editors;
    NSSize _preferredContentSize;
    NSPoint _preferredScreenOrigin;
}

- (instancetype)initWithNibName:(nullable NSString *)name bundle:(nullable NSBundle *)bundle NS_DESIGNATED_INITIALIZER;
- (nullable instancetype)initWithCoder:(NSCoder *)coder NS_DESIGNATED_INITIALIZER;

- (nullable NSString *)nibName;
- (nullable NSBundle *)nibBundle;

- (NSView *)view;
@property (readonly, getter=isViewLoaded) BOOL viewLoaded;
- (NSString *)title;
- representedObject;

- (void)setRepresentedObject:(id)object;

- (void)setTitle:(NSString *)value;

- (void)setView:(NSView *)value;

- (void)loadView;

// called once the view is loaded (by -view through -loadView, or by a storyboard)
- (void)viewDidLoad;
- (void)viewWillAppear;
- (void)viewDidAppear;
- (void)viewWillLayout;
- (void)viewDidLayout;
- (void)updateViewConstraints;
- (void)viewWillDisappear;
- (void)viewDidDisappear;

- (void)discardEditing;

- (BOOL)commitEditing;
- (void)commitEditingWithDelegate:(id)delegate didCommitSelector:(SEL)didCommitSelector contextInfo:(void *)contextInfo;

@end

@protocol NSViewControllerPresentationAnimator <NSObject>
- (void)animatePresentationOfViewController:(NSViewController *)viewController fromViewController:(NSViewController *)fromViewController;
- (void)animateDismissalOfViewController:(NSViewController *)viewController fromViewController:(NSViewController *)fromViewController;
@end

// how a transition looks, PD changes the views without an animation whatever the options
typedef NSUInteger NSViewControllerTransitionOptions;

@interface NSViewController (NSViewControllerContainer)
@property (nullable, readonly) NSViewController *parentViewController;
@property (copy) NSArray<NSViewController *> *childViewControllers;
- (void)addChildViewController:(NSViewController *)childViewController;
- (void)insertChildViewController:(NSViewController *)childViewController atIndex:(NSInteger)index;
- (void)removeChildViewControllerAtIndex:(NSInteger)index;
- (void)removeFromParentViewController;
- (void)transitionFromViewController:(NSViewController *)fromViewController toViewController:(NSViewController *)toViewController options:(NSViewControllerTransitionOptions)options completionHandler:(void (^ _Nullable)(void))completion;

@property NSSize preferredContentSize;
- (void)preferredContentSizeDidChangeForViewController:(NSViewController *)viewController;
@property NSPoint preferredScreenOrigin;
@property (readonly) NSSize preferredMinimumSize;
@property (readonly) NSSize preferredMaximumSize;

@property (nullable, readonly) NSArray<NSViewController *> *presentedViewControllers;
@property (nullable, readonly, assign) NSViewController *presentingViewController;
- (void)presentViewController:(NSViewController *)viewController animator:(id<NSViewControllerPresentationAnimator>)animator;
- (void)presentViewControllerAsSheet:(NSViewController *)viewController;
- (void)presentViewControllerAsModalWindow:(NSViewController *)viewController;
- (void)presentViewController:(NSViewController *)viewController asPopoverRelativeToRect:(NSRect)positioningRect ofView:(NSView *)positioningView preferredEdge:(NSRectEdge)preferredEdge behavior:(NSPopoverBehavior)behavior;
- (void)dismissViewController:(NSViewController *)viewController;
- (void)dismissController:(nullable id)sender;

@property (nullable, readonly) NSView *viewIfLoaded;
- (void)loadViewIfNeeded;
@end

// a window whose content view is a view controller's view, the window takes the view's size
@interface NSWindow (NSViewController)
- (nullable NSViewController *)contentViewController;
- (void)setContentViewController:(nullable NSViewController *)controller;
+ (instancetype)windowWithContentViewController:(NSViewController *)contentViewController NS_SWIFT_NAME(init(contentViewController:));
@end


NS_ASSUME_NONNULL_END
