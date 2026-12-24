/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSTableView.h>
#import <AppKit/NSDragging.h>
#import <AppKit/AppKitExport.h>

@protocol NSPasteboardWriting;
@class NSTableColumn, NSButtonCell;

NS_ASSUME_NONNULL_BEGIN


APPKIT_EXPORT NSString *const NSOutlineViewItemWillExpandNotification;
APPKIT_EXPORT NSString *const NSOutlineViewItemDidExpandNotification;
APPKIT_EXPORT NSString *const NSOutlineViewItemWillCollapseNotification;
APPKIT_EXPORT NSString *const NSOutlineViewItemDidCollapseNotification;

APPKIT_EXPORT NSString *const NSOutlineViewColumnDidMoveNotification;
APPKIT_EXPORT NSString *const NSOutlineViewColumnDidResizeNotification;

APPKIT_EXPORT NSString *const NSOutlineViewSelectionDidChangeNotification;
APPKIT_EXPORT NSString *const NSOutlineViewSelectionIsChangingNotification;

APPKIT_EXPORT NSString *const NSOutlineViewDisclosureButtonKey;
APPKIT_EXPORT NSString *const NSOutlineViewShowHideButtonKey;

enum { NSOutlineViewDropOnItemIndex = -1 };

@interface NSOutlineView : NSTableView {
    NSTableColumn *_outlineTableColumn;
    NSMapTable *_rowToItem;
    NSMapTable *_itemToRow;
    NSMapTable *_itemToParent;
    NSMapTable *_itemToLevel;
    NSMapTable *_itemToExpansionState;
    NSMapTable *_itemToNumberOfChildren;

    NSUInteger _numberOfCachedRows;
    NSButtonCell *_markerCell;
    NSSize _markerSize;
    id _clickedItem;
    float _widestColumnWidth;

    float _indentationPerLevel;
    BOOL _indentationMarkerFollowsCell;
    BOOL _autoresizesOutlineColumn;
    BOOL _autosaveExpandedItems;
    float _editingCellPadding;
    BOOL _weakItems;
    // the drop target, _dropIndex is NSOutlineViewDropOnItemIndex for the item itself
    id _dropItem;
    NSInteger _dropIndex;
}

- (nullable NSTableColumn *)outlineTableColumn;

- itemAtRow:(NSInteger)row;
- (NSInteger)rowForItem:(id)item;
- parentForItem:(id)item;

- (BOOL)isExpandable:(id)item;
- (NSInteger)levelForItem:(id)item;
- (NSInteger)levelForRow:(NSInteger)row;
- (BOOL)isItemExpanded:(id)item;
- (CGFloat)indentationPerLevel;

- (BOOL)autoresizesOutlineColumn;
- (BOOL)indentationMarkerFollowsCell;
- (BOOL)autosaveExpandedItems;

- (void)setOutlineTableColumn:(NSTableColumn *)tableColumn;

- (void)setIndentationPerLevel:(CGFloat)value;
- (void)setAutoresizesOutlineColumn:(BOOL)flag;
- (void)setIndentationMarkerFollowsCell:(BOOL)flag;
- (void)setAutosaveExpandedItems:(BOOL)flag;

- (void)expandItem:(id)item expandChildren:(BOOL)expandChildren;
- (void)expandItem:(id)item;
- (void)collapseItem:(id)item collapseChildren:(BOOL)collapseChildren;
- (void)collapseItem:(id)item;
- (void)reloadItem:(id)item reloadChildren:(BOOL)reloadChildren;
- (void)reloadItem:(id)item;

- (void)setDropItem:(id)item dropChildIndex:(NSInteger)index;
- (BOOL)shouldCollapseAutoExpandedItemsForDeposited:(BOOL)collapse;

- (NSRect)frameOfOutlineCellAtRow:(NSInteger)row;

- (nullable id)child:(NSInteger)index ofItem:(nullable id)item;
- (NSInteger)numberOfChildrenOfItem:(nullable id)item;
- (NSInteger)childIndexForItem:(id)item;

- (void)insertItemsAtIndexes:(NSIndexSet *)indexes inParent:(nullable id)parent withAnimation:(NSTableViewAnimationOptions)animationOptions;
- (void)removeItemsAtIndexes:(NSIndexSet *)indexes inParent:(nullable id)parent withAnimation:(NSTableViewAnimationOptions)animationOptions;
- (void)moveItemAtIndex:(NSInteger)fromIndex inParent:(nullable id)oldParent toIndex:(NSInteger)toIndex inParent:(nullable id)newParent;

@property BOOL stronglyReferencesItems;

@end

@interface NSObject (NSOutlineView_dataSource)
- (NSInteger)outlineView:(NSOutlineView *)outlineView numberOfChildrenOfItem:(id)item;
- (BOOL)outlineView:(NSOutlineView *)outlineView isItemExpandable:(id)item;
- outlineView:(NSOutlineView *)outlineView child:(NSInteger)index ofItem:(id)item;
- outlineView:(NSOutlineView *)outlineView objectValueForTableColumn:(NSTableColumn *)tableColumn byItem:(id)item;
- (void)outlineView:(NSOutlineView *)outlineView setObjectValue:(id)object forTableColumn:(NSTableColumn *)tableColumn byItem:(id)item;
@end

@interface NSObject (NSOutlineView_delegate)
- (BOOL)outlineView:(NSOutlineView *)outlineView shouldExpandItem:(id)item;
- (BOOL)outlineView:(NSOutlineView *)outlineView shouldCollapseItem:(id)item;
- (BOOL)selectionShouldChangeInOutlineView:(NSOutlineView *)outlineView;
- (BOOL)outlineView:(NSOutlineView *)outlineView shouldEditTableColumn:(NSTableColumn *)tableColumn item:(id)item;
- (BOOL)outlineView:(NSOutlineView *)outlineView shouldSelectItem:(id)item;
- (BOOL)outlineView:(NSOutlineView *)outlineView shouldSelectTableColumn:(NSTableColumn *)tableColumn;
- (void)outlineView:(NSOutlineView *)outlineView willDisplayCell:(id)cell forTableColumn:(NSTableColumn *)tableColumn item:(id)item;
- (void)outlineView:(NSOutlineView *)outlineView willDisplayOutlineCell:(id)cell forTableColumn:(NSTableColumn *)tableColumn item:(id)item;
@end

@interface NSObject (NSOutlineView_notifications)
- (void)outlineViewItemWillExpand:(NSNotification *)note;
- (void)outlineViewItemDidExpand:(NSNotification *)note;
- (void)outlineViewItemWillCollapse:(NSNotification *)note;
- (void)outlineViewItemDidCollapse:(NSNotification *)note;
- (void)outlineViewColumnDidMove:(NSNotification *)note;
- (void)outlineViewColumnDidResize:(NSNotification *)note;
- (void)outlineViewSelectionIsChanging:(NSNotification *)note;
- (void)outlineViewSelectionDidChange:(NSNotification *)note;
@end

@interface NSObject (NSOutlineView_views)
- (nullable NSView *)outlineView:(NSOutlineView *)outlineView viewForTableColumn:(nullable NSTableColumn *)tableColumn item:(id)item;
- (nullable NSTableRowView *)outlineView:(NSOutlineView *)outlineView rowViewForItem:(id)item;
- (void)outlineView:(NSOutlineView *)outlineView didAddRowView:(NSTableRowView *)rowView forRow:(NSInteger)row;
- (void)outlineView:(NSOutlineView *)outlineView didRemoveRowView:(NSTableRowView *)rowView forRow:(NSInteger)row;
- (CGFloat)outlineView:(NSOutlineView *)outlineView heightOfRowByItem:(id)item;
- (BOOL)outlineView:(NSOutlineView *)outlineView isGroupItem:(id)item;
- (BOOL)outlineView:(NSOutlineView *)outlineView shouldShowOutlineCellForItem:(id)item;
- (NSIndexSet *)outlineView:(NSOutlineView *)outlineView selectionIndexesForProposedSelection:(NSIndexSet *)proposedSelectionIndexes;
- (void)outlineView:(NSOutlineView *)outlineView didClickTableColumn:(NSTableColumn *)tableColumn;
- (nullable id<NSPasteboardWriting>)outlineView:(NSOutlineView *)outlineView pasteboardWriterForItem:(id)item;
- (BOOL)outlineView:(NSOutlineView *)outlineView writeItems:(NSArray *)items toPasteboard:(NSPasteboard *)pasteboard;
- (NSDragOperation)outlineView:(NSOutlineView *)outlineView validateDrop:(id<NSDraggingInfo>)info proposedItem:(nullable id)item proposedChildIndex:(NSInteger)index;
- (BOOL)outlineView:(NSOutlineView *)outlineView acceptDrop:(id<NSDraggingInfo>)info item:(nullable id)item childIndex:(NSInteger)index;
- (void)outlineView:(NSOutlineView *)outlineView draggingSession:(NSDraggingSession *)session willBeginAtPoint:(NSPoint)screenPoint forItems:(NSArray *)draggedItems;
- (void)outlineView:(NSOutlineView *)outlineView draggingSession:(NSDraggingSession *)session endedAtPoint:(NSPoint)screenPoint operation:(NSDragOperation)operation;
@end

@interface NSObject (NSOutlineView_cellSizing)
- (CGFloat)outlineView:(NSOutlineView *)outlineView widthOfCell:(id)cell forTableColumn:(NSTableColumn *)tableColumn byItem:(id)item;
@end


NS_ASSUME_NONNULL_END
