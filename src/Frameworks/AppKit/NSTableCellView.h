// NSTableCellView.h - the view a view-based table puts in each cell, and the view behind each row
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSCell.h>
#import <AppKit/NSView.h>
#import <AppKit/NSTableView.h>

@class NSTextField, NSImageView, NSColor, NSArray;

NS_ASSUME_NONNULL_BEGIN


@interface NSTableCellView : NSView {
    id _objectValue;
    NSTextField *_textField;
    NSImageView *_imageView;
    NSBackgroundStyle _backgroundStyle;
    NSTableViewRowSizeStyle _rowSizeStyle;
}
@property(retain, nullable) id objectValue;
@property(assign, nullable) NSTextField *textField;
@property(assign, nullable) NSImageView *imageView;
@property NSBackgroundStyle backgroundStyle;
@property NSTableViewRowSizeStyle rowSizeStyle;
@property(readonly, copy) NSArray *draggingImageComponents;
@end

@interface NSTableRowView : NSView {
    NSTableViewSelectionHighlightStyle _selectionHighlightStyle;
    BOOL _emphasized, _groupRowStyle, _selected, _floating, _nextRowSelected, _previousRowSelected;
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
@property(readonly) NSBackgroundStyle interiorBackgroundStyle;
@property(copy) NSColor *backgroundColor;
@property NSTableViewDraggingDestinationFeedbackStyle draggingDestinationFeedbackStyle;
@property CGFloat indentationForDropOperation;
@property(getter=isTargetForDropOperation) BOOL targetForDropOperation;
@property(readonly) NSInteger numberOfColumns;
- (nullable id)viewAtColumn:(NSInteger)column;
- (void)drawBackgroundInRect:(NSRect)dirtyRect;
- (void)drawSelectionInRect:(NSRect)dirtyRect;
- (void)drawSeparatorInRect:(NSRect)dirtyRect;
- (void)drawDraggingDestinationFeedbackInRect:(NSRect)dirtyRect;
@end


NS_ASSUME_NONNULL_END
