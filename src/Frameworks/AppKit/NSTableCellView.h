// NSTableCellView.h - the view a view-based table puts in each cell, and the view behind each row
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSView.h>
#import <AppKit/NSTableView.h>

@class NSTextField, NSImageView, NSColor, NSArray;

NS_ASSUME_NONNULL_BEGIN


typedef NS_ENUM(NSInteger, NSTableViewRowSizeStyle) {
    NSTableViewRowSizeStyleDefault = -1,
    NSTableViewRowSizeStyleCustom = 0,
    NSTableViewRowSizeStyleSmall = 1,
    NSTableViewRowSizeStyleMedium = 2,
    NSTableViewRowSizeStyleLarge = 3,
};

@interface NSTableCellView : NSView {
    id _objectValue;
    NSTextField *_textField;
    NSImageView *_imageView;
    NSInteger _backgroundStyle;
    NSTableViewRowSizeStyle _rowSizeStyle;
    NSArray *_draggingImageComponents;
}
@property(retain) id objectValue;
@property(assign) NSTextField *textField;
@property(assign) NSImageView *imageView;
@property NSInteger backgroundStyle;
@property NSTableViewRowSizeStyle rowSizeStyle;
@property(copy) NSArray *draggingImageComponents;
@end

typedef NS_ENUM(NSInteger, NSTableViewDraggingDestinationFeedbackStyle) {
    NSTableViewDraggingDestinationFeedbackStyleNone = -1,
    NSTableViewDraggingDestinationFeedbackStyleRegular = 0,
    NSTableViewDraggingDestinationFeedbackStyleSourceList = 1,
    NSTableViewDraggingDestinationFeedbackStyleGap = 2,
};

@interface NSTableRowView : NSView {
    NSTableViewSelectionHighlightStyle _selectionHighlightStyle;
    BOOL _emphasized, _groupRowStyle, _selected, _floating, _nextRowSelected, _previousRowSelected;
    NSInteger _interiorBackgroundStyle;
    NSColor *_backgroundColor;
    NSTableViewDraggingDestinationFeedbackStyle _draggingDestinationFeedbackStyle;
    CGFloat _indentationForDropOperation;
    BOOL _targetForDropOperation;
}
@property NSTableViewSelectionHighlightStyle selectionHighlightStyle;
@property(getter=isEmphasized) BOOL emphasized;
@property(getter=isGroupRowStyle) BOOL groupRowStyle;
@property(getter=isSelected) BOOL selected;
@property(getter=isFloating) BOOL floating;
@property(getter=isNextRowSelected) BOOL nextRowSelected;
@property(getter=isPreviousRowSelected) BOOL previousRowSelected;
@property(readonly) NSInteger interiorBackgroundStyle;
@property(copy) NSColor *backgroundColor;
@property NSTableViewDraggingDestinationFeedbackStyle draggingDestinationFeedbackStyle;
@property CGFloat indentationForDropOperation;
@property(getter=isTargetForDropOperation) BOOL targetForDropOperation;
- (NSInteger)numberOfColumns;
- (id)viewAtColumn:(NSInteger)column;
- (void)drawBackgroundInRect:(NSRect)dirtyRect;
- (void)drawSelectionInRect:(NSRect)dirtyRect;
- (void)drawSeparatorInRect:(NSRect)dirtyRect;
- (void)drawDraggingDestinationFeedbackInRect:(NSRect)dirtyRect;
@end


NS_ASSUME_NONNULL_END
