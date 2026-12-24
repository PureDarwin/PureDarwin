// NSLayoutPrivate.h - what the Auto Layout files share
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSLayoutConstraint.h>
#import <AppKit/NSLayoutGuide.h>
#import <AppKit/NSStackView.h>

extern id objc_loadWeak(id *location);
extern id objc_storeWeak(id *location, id object);
extern void objc_destroyWeak(id *location);

__attribute__((visibility("hidden"))) id PDLayoutAnchorFor(id item, Class cls, NSLayoutAttribute attribute);
__attribute__((visibility("hidden"))) BOOL PDLayoutAttributeIsHorizontal(NSLayoutAttribute attribute);

// some view of this process uses constraints
extern __attribute__((visibility("hidden"))) BOOL PDLayoutInUse;
// the view whose constraints are solved together with this one's
__attribute__((visibility("hidden"))) NSView *PDLayoutRoot(NSView *view);
__attribute__((visibility("hidden"))) void PDLayoutMark(NSView *view, BOOL solve);
__attribute__((visibility("hidden"))) void PDLayoutSizeChanged(NSView *view);
// the view is solved in the next pass anyway
__attribute__((visibility("hidden"))) BOOL PDLayoutIsMarked(NSView *view);
__attribute__((visibility("hidden"))) void PDLayoutPass(NSView *root);
// the least size the constraints below the view allow, at a width when that is not negative. NO without any
__attribute__((visibility("hidden"))) BOOL PDLayoutFit(NSView *view, CGFloat width, NSSize *fitting);

@interface NSView (PDLayout)
- (NSMutableArray *)_pdConstraints:(BOOL)create;
- (void)_pdSendLayout;
- (void)_pdDecodeLayout:(NSCoder *)coder;
@end

@interface NSStackView (PDLayout)
- (NSArray *)_visibleArranged;
- (CGFloat)_spacingAfter:(NSView *)view;
- (NSStackViewGravity)_gravityOf:(NSView *)view;
@end

@interface NSLayoutGuide (PDPrivate)
- (void)_pdSetFrame:(NSRect)frame;
- (BOOL)_pdIsFixed;
@end
// drops the constraints between the views above a view that leaves them and the view or anything in it
void PDLayoutForget(NSView *view);

@interface NSWindow (PDLayoutContent)
- (NSView *)_pdContentView;
@end
