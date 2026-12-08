#import <AppKit/NSResponder.h>

#import <AppKit/NSWindow.h>

@class NSView;

NS_ASSUME_NONNULL_BEGIN


@interface NSViewController : NSResponder <NSCoding> {
    NSString *_nibName;
    NSBundle *_nibBundle;
    id _representedObject;
    NSString *_title;
    NSView *_view;
    id _autounbinder;
}

- (instancetype)initWithNibName:(nullable NSString *)name bundle:(nullable NSBundle *)bundle NS_DESIGNATED_INITIALIZER;
- (nullable instancetype)initWithCoder:(NSCoder *)coder NS_DESIGNATED_INITIALIZER;

- (nullable NSString *)nibName;
- (nullable NSBundle *)nibBundle;

- (NSView *)view;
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
- (void)viewWillDisappear;
- (void)viewDidDisappear;

- (void)discardEditing;

- (BOOL)commitEditing;
- (void)commitEditingWithDelegate:(id)delegate didCommitSelector:(SEL)didCommitSelector contextInfo:(void *)contextInfo;

@end

// a window whose content view is a view controller's view, the window takes the view's size
@interface NSWindow (NSViewController)
- (nullable NSViewController *)contentViewController;
- (void)setContentViewController:(nullable NSViewController *)controller;
+ (instancetype)windowWithContentViewController:(NSViewController *)contentViewController NS_SWIFT_NAME(init(contentViewController:));
@end


NS_ASSUME_NONNULL_END
