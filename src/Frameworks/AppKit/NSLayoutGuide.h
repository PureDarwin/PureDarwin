// NSLayoutGuide.h - a rectangle of a view that takes part in Auto Layout without being a view
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <Foundation/NSObject.h>
#import <Foundation/NSGeometry.h>
#import <AppKit/NSView.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSModernAppKit.h>
#import <AppKit/NSLayoutAnchor.h>

NS_ASSUME_NONNULL_BEGIN

@interface NSLayoutGuide : NSObject <NSCoding> {
    NSRect _frame;
    id _owningView;
    NSString *_identifier;
}

@property(readonly) NSRect frame;
@property(nullable, assign) NSView *owningView;
@property(copy) NSString *identifier;

@property(readonly, strong) NSLayoutXAxisAnchor *leadingAnchor;
@property(readonly, strong) NSLayoutXAxisAnchor *trailingAnchor;
@property(readonly, strong) NSLayoutXAxisAnchor *leftAnchor;
@property(readonly, strong) NSLayoutXAxisAnchor *rightAnchor;
@property(readonly, strong) NSLayoutYAxisAnchor *topAnchor;
@property(readonly, strong) NSLayoutYAxisAnchor *bottomAnchor;
@property(readonly, strong) NSLayoutDimension *widthAnchor;
@property(readonly, strong) NSLayoutDimension *heightAnchor;
@property(readonly, strong) NSLayoutXAxisAnchor *centerXAnchor;
@property(readonly, strong) NSLayoutYAxisAnchor *centerYAnchor;

@property(readonly) BOOL hasAmbiguousLayout;
- (NSArray<NSLayoutConstraint *> *)constraintsAffectingLayoutForOrientation:(NSLayoutConstraintOrientation)orientation;

@end

@interface NSView (NSLayoutGuideSupport)
- (void)addLayoutGuide:(NSLayoutGuide *)guide;
- (void)removeLayoutGuide:(NSLayoutGuide *)guide;
@property(readonly, copy) NSArray<NSLayoutGuide *> *layoutGuides;
@property(readonly, strong) NSLayoutGuide *safeAreaLayoutGuide;
@property(readonly, strong) NSLayoutGuide *layoutMarginsGuide;
@end

@interface NSWindow (NSLayoutGuideSupport)
@property(nullable, readonly) id contentLayoutGuide;
@end

NS_ASSUME_NONNULL_END
