// NSTableViewPrivate.h - what NSTableView, NSOutlineView and NSTableRowView share about view-based tables
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSTableCellView.h>
#import <AppKit/NSTableColumn.h>
#import <AppKit/NSTableView.h>

@class NSButton, NSMutableIndexSet, NSNib;

@interface PDTableViews : NSObject {
  @public
    NSMutableDictionary *nibs;  // identifier to NSNib, from the archive and from registerNib:forIdentifier:
    NSMutableDictionary *queue; // identifier to the views that left the screen
    NSMutableArray *rows;       // the row views in the table, in no order
    NSMutableIndexSet *hidden, *needHeight;
    NSRect tiledRect;
    NSInteger updates;
    BOOL dirty, tiling, askingHeights, automatic, reload, rebuild;
    BOOL floatsGroupRows;
    NSTableViewRowSizeStyle rowSizeStyle;
    NSTableViewDraggingDestinationFeedbackStyle feedbackStyle;
    NSTableViewColumnAutoresizingStyle columnStyle;
    NSDragOperation localMask, externalMask;
    // the drop target, dropRow is -1 with NSTableViewDropOn for the whole table
    NSInteger dropRow;
    NSTableViewDropOperation dropOperation;
    BOOL dropping;
    NSIndexSet *draggedRows;
    NSMapTable *indicators; // column to the image in its header
}
@end

@interface NSTableRowView () {
  @public
    NSTableView *_tableView; // not retained, nil once the row left the table
    NSInteger _row;
    NSMutableArray *_cells; // a view or NSNull for each column, a group row has one
    NSButton *_disclosure;
}
- (void)_setPreviousSelected:(BOOL)previous next:(BOOL)next;
- (void)_applyBackgroundStyle;
@end

@interface NSTableColumn (PDWidth)
// the width with the space between two columns, nothing for a hidden column
- (CGFloat)_slotWidth;
@end

@interface NSTableView (PDViewBased)
- (BOOL)_usesViews;
- (void)_tileViews;
- (void)_viewsChanged;
- (void)_dropRowViews;
- (void)_updateRowStates;
- (void)_updateRowStatesSoon;
- (NSTableRowView *)_rowViewForRow:(NSInteger)row;
- (void)_removeRowView:(NSTableRowView *)view row:(NSInteger)row;
- (NSRect)_viewFrameOfColumn:(NSInteger)column row:(NSInteger)row;
- (NSIndexSet *)_allowedSelection:(NSIndexSet *)proposed;
- (void)_finishUpdates;
- (NSView *)_viewForHit:(NSView *)hit;
- (void)_editViewAtColumn:(NSInteger)column row:(NSInteger)row event:(NSEvent *)event select:(BOOL)select;
- (CGFloat)_slotOfRow:(NSInteger)row;
- (void)_sizeToRows;
- (void)_columnWidthChanged;
// what a table asks its delegate and data source with a row and an outline view with an item
- (BOOL)_delegateMakesViews;
- (NSView *)_askViewForColumn:(NSTableColumn *)column row:(NSInteger)row;
- (NSTableRowView *)_askRowViewForRow:(NSInteger)row;
- (BOOL)_askIsGroupRow:(NSInteger)row;
- (BOOL)_askHeight:(CGFloat *)height row:(NSInteger)row;
- (BOOL)_askSelection:(NSIndexSet **)indexes;
- (id)_askObjectValueForColumn:(NSTableColumn *)column row:(NSInteger)row known:(BOOL *)known;
- (void)_tellAdded:(NSTableRowView *)view row:(NSInteger)row;
- (void)_tellRemoved:(NSTableRowView *)view row:(NSInteger)row;
- (void)_finishRowView:(NSTableRowView *)view;
- (void)_tellClickedColumn:(NSTableColumn *)column;
@end

@interface NSTableView (PDDragging)
- (BOOL)_isDragSource;
- (BOOL)_dragRows:(NSIndexSet *)rows event:(NSEvent *)event;
- (id)_askWriterForRow:(NSInteger)row;
- (BOOL)_askWritesRows;
- (BOOL)_askWriteRows:(NSIndexSet *)rows toPasteboard:(NSPasteboard *)pasteboard;
- (NSDragOperation)_askValidateDrop:(id)info row:(NSInteger)row operation:(NSTableViewDropOperation)operation;
- (BOOL)_askAcceptDrop:(id)info row:(NSInteger)row operation:(NSTableViewDropOperation)operation;
- (void)_drawDropTarget;
@end
