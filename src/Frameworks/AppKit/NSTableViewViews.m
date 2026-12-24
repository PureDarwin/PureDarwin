// NSTableViewViews.m - tables whose cells are views: the row views on screen, their reuse and incremental changes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "NSTableViewPrivate.h"
#import <AppKit/NSButton.h>
#import <AppKit/NSClipView.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSImageView.h>
#import <AppKit/NSLayoutConstraint.h>
#import "NSLayoutPrivate.h"
#import <AppKit/NSNib.h>
#import <AppKit/NSObject+BindingSupport.h>
#import <AppKit/NSTableColumn.h>
#import <AppKit/NSTableHeaderView.h>
#import <AppKit/NSTextField.h>
#import <AppKit/NSTextFieldCell.h>
#import <AppKit/NSTextView.h>
#import <AppKit/NSWindow.h>
#import <Foundation/Foundation.h>
#import <objc/runtime.h>

@interface NSTableView (PDInternalMethods)
- (void)_setSelectedRowIndexes:(NSIndexSet *)value;
- (BOOL)delegateShouldSelectRow:(NSInteger)row;
- (void)textDidEndEditing:(NSNotification *)note;
@end

@interface NSObject (PDTableBinder)
- (id)_binderForBinding:(id)binding create:(BOOL)create;
- (id)destination;
- (NSUInteger)count;
- (id)objectAtIndex:(NSUInteger)index;
@end

@implementation PDTableViews

- (instancetype)init
{
    if ((self = [super init]) == nil)
        return nil;
    nibs = [NSMutableDictionary new];
    queue = [NSMutableDictionary new];
    rows = [NSMutableArray new];
    hidden = [NSMutableIndexSet new];
    needHeight = [NSMutableIndexSet new];
    dirty = YES;
    floatsGroupRows = YES;
    rowSizeStyle = NSTableViewRowSizeStyleCustom;
    columnStyle = NSTableViewLastColumnOnlyAutoresizingStyle;
    localMask = NSDragOperationEvery;
    externalMask = NSDragOperationNone;
    dropRow = -1;
    return self;
}

- (void)dealloc
{
    for (NSTableRowView *view in rows)
        view->_tableView = nil;
    [nibs release];
    [queue release];
    [rows release];
    [hidden release];
    [needHeight release];
    [draggedRows release];
    [indicators release];
    [super dealloc];
}

@end

#pragma mark automatic heights

// the height a text field needs at its width, or the intrinsic height
static CGFloat OwnHeight(NSView *view)
{
    if ([view isKindOfClass:[NSTextField class]] && [[(NSTextField *)view cell] wraps])
        return ceil([(NSCell *)[(NSTextField *)view cell] cellSizeForBounds:NSMakeRect(0, 0, NSWidth([view frame]), 1e6)].height);
    return [view intrinsicContentSize].height;
}

static CGFloat FittingHeight(NSView *view)
{
    NSSize size;

    return PDLayoutFit(view, NSWidth([view frame]), &size) ? size.height : MAX(OwnHeight(view), 0);
}

#pragma mark views

static char nibObjectsKey;

@implementation NSTableView (PDViewBased)

- (BOOL)_delegateMakesViews
{
    return [_delegate respondsToSelector:@selector(tableView:viewForTableColumn:row:)];
}

- (BOOL)_usesViews
{
    return [_views->nibs count] > 0 || [self _delegateMakesViews];
}

- (NSView *)_askViewForColumn:(NSTableColumn *)column row:(NSInteger)row
{
    return [_delegate tableView:self viewForTableColumn:column row:row];
}

- (NSTableRowView *)_askRowViewForRow:(NSInteger)row
{
    return [_delegate respondsToSelector:@selector(tableView:rowViewForRow:)] ? [_delegate tableView:self rowViewForRow:row] : nil;
}

- (BOOL)_askIsGroupRow:(NSInteger)row
{
    return [_delegate respondsToSelector:@selector(tableView:isGroupRow:)] && [_delegate tableView:self isGroupRow:row];
}

- (BOOL)_askHeight:(CGFloat *)height row:(NSInteger)row
{
    if (![_delegate respondsToSelector:@selector(tableView:heightOfRow:)])
        return NO;
    *height = [_delegate tableView:self heightOfRow:row];
    return YES;
}

- (BOOL)_askSelection:(NSIndexSet **)indexes
{
    if (![_delegate respondsToSelector:@selector(tableView:selectionIndexesForProposedSelection:)])
        return NO;
    *indexes = [_delegate tableView:self selectionIndexesForProposedSelection:*indexes];
    return YES;
}

- (id)_askObjectValueForColumn:(NSTableColumn *)column row:(NSInteger)row known:(BOOL *)known
{
    id binder;

    *known = YES;
    if ([_dataSource respondsToSelector:@selector(tableView:objectValueForTableColumn:row:)])
        return [_dataSource tableView:self objectValueForTableColumn:column row:row];
    binder = [column _binderForBinding:@"value" create:NO];
    if (binder != nil)
        return row < (NSInteger)[binder count] ? [binder objectAtIndex:row] : nil;
    binder = [self _binderForBinding:@"content" create:NO];
    if (binder != nil) {
        NSArray *content = [[binder destination] valueForKeyPath:[binder valueForKey:@"keyPath"]];

        return row < (NSInteger)[content count] ? [content objectAtIndex:row] : nil;
    }
    *known = NO;
    return nil;
}

- (void)_tellAdded:(NSTableRowView *)view row:(NSInteger)row
{
    if ([_delegate respondsToSelector:@selector(tableView:didAddRowView:forRow:)])
        [_delegate tableView:self didAddRowView:view forRow:row];
}

- (void)_tellRemoved:(NSTableRowView *)view row:(NSInteger)row
{
    if ([_delegate respondsToSelector:@selector(tableView:didRemoveRowView:forRow:)])
        [_delegate tableView:self didRemoveRowView:view forRow:row];
}

- (void)_tellClickedColumn:(NSTableColumn *)column
{
    if ([_delegate respondsToSelector:@selector(tableView:didClickTableColumn:)])
        [_delegate tableView:self didClickTableColumn:column];
}

// an outline view adds its disclosure button here
- (void)_finishRowView:(NSTableRowView *)view
{
}

- (void)registerNib:(NSNib *)nib forIdentifier:(NSString *)identifier
{
    if (nib != nil)
        [_views->nibs setObject:nib forKey:identifier];
    else
        [_views->nibs removeObjectForKey:identifier];
}

- (NSDictionary *)registeredNibsByIdentifier
{
    return [[_views->nibs copy] autorelease];
}

- (NSView *)makeViewWithIdentifier:(NSString *)identifier owner:(id)owner
{
    NSMutableArray *queue;
    NSView *view = nil;
    NSNib *nib;

    if (identifier == nil)
        return nil;
    queue = [_views->queue objectForKey:identifier];
    if ([queue count] > 0) {
        view = [[[queue lastObject] retain] autorelease];
        [queue removeLastObject];
        [view prepareForReuse];
        return view;
    }
    nib = [_views->nibs objectForKey:identifier];
    if (nib != nil) {
        NSArray *objects = nil;

        if (![nib instantiateWithOwner:owner topLevelObjects:&objects])
            return nil;
        // one nib can serve several identifiers, the view with the right one wins
        for (id object in objects) {
            if (![object isKindOfClass:[NSView class]])
                continue;
            if ([[object identifier] isEqual:identifier]) {
                view = object;
                break;
            }
            if (view == nil)
                view = object;
        }
        if ([view identifier] == nil)
            [view setIdentifier:identifier];
        // the other top level objects of the nib live as long as the view, NSNib retained each of them once
        [[view retain] autorelease];
        if (view != nil && [objects count] > 1) {
            NSMutableArray *others = [NSMutableArray arrayWithArray:objects];

            [others removeObjectIdenticalTo:view];
            objc_setAssociatedObject(view, &nibObjectsKey, others, OBJC_ASSOCIATION_RETAIN);
        }
        [objects makeObjectsPerformSelector:@selector(release)];
    }
    return view;
}

- (void)_enqueue:(NSView *)view
{
    NSString *identifier = [view identifier];
    NSMutableArray *queue;

    if (identifier == nil)
        return;
    queue = [_views->queue objectForKey:identifier];
    if (queue == nil)
        [_views->queue setObject:queue = [NSMutableArray array] forKey:identifier];
    if ([queue count] < 100)
        [queue addObject:view];
}

- (NSTableRowView *)_rowViewForRow:(NSInteger)row
{
    for (NSTableRowView *view in _views->rows)
        if (view->_row == row)
            return view;
    return nil;
}

- (void)_viewsChanged
{
    _views->dirty = YES;
    [self setNeedsDisplay:YES];
}

- (void)_removeRowView:(NSTableRowView *)view row:(NSInteger)row
{
    [[view retain] autorelease];
    [_views->rows removeObjectIdenticalTo:view];
    [view removeFromSuperview];
    [self _tellRemoved:view row:row];
    view->_tableView = nil;
    for (NSView *cell in [NSArray arrayWithArray:view->_cells]) {
        if ((id)cell == [NSNull null])
            continue;
        // a view handed out twice may sit in another row by now
        if ([cell superview] == view) {
            [cell removeFromSuperview];
            [self _enqueue:cell];
        }
    }
    [view->_cells removeAllObjects];
    if (view->_disclosure != nil) {
        [view->_disclosure removeFromSuperview];
        [view->_disclosure release];
        view->_disclosure = nil;
    }
    [self _enqueue:view];
}

- (void)_dropRowViews
{
    for (NSTableRowView *view in [NSArray arrayWithArray:_views->rows])
        [self _removeRowView:view row:view->_row];
    _views->dirty = YES;
}

- (NSRect)_viewFrameOfColumn:(NSInteger)column row:(NSInteger)row
{
    CGFloat x = floor(_intercellSpacing.width / 2);

    for (NSInteger i = 0; i < column; i++)
        x += [[_tableColumns objectAtIndex:i] _slotWidth];
    return NSMakeRect(x, floor(_intercellSpacing.height / 2), [[_tableColumns objectAtIndex:column] width],
                      [self _slotOfRow:row] - _intercellSpacing.height);
}

- (NSView *)_makeCellForColumn:(NSTableColumn *)column row:(NSInteger)row
{
    NSView *cell = [self _delegateMakesViews] ? [self _askViewForColumn:column row:row] :
                                                [self makeViewWithIdentifier:[column identifier] owner:_delegate];
    BOOL known;

    if (cell == nil)
        return nil;
    if (column != nil && [cell respondsToSelector:@selector(setObjectValue:)]) {
        id value = [self _askObjectValueForColumn:column row:row known:&known];

        if (known && (value != nil || ![cell isKindOfClass:[NSControl class]]))
            [(id)cell setObjectValue:value];
    }
    if ([cell respondsToSelector:@selector(setRowSizeStyle:)])
        [(id)cell setRowSizeStyle:[self effectiveRowSizeStyle]];
    [cell setAutoresizingMask:NSViewHeightSizable];
    return cell;
}

- (void)_setCell:(NSView *)cell at:(NSUInteger)index of:(NSTableRowView *)view
{
    NSView *old = index < [view->_cells count] ? [view->_cells objectAtIndex:index] : nil;

    if (old != nil && (id)old != [NSNull null] && old != cell) {
        [[old retain] autorelease];
        if ([old superview] == view)
            [old removeFromSuperview];
        [self _enqueue:old];
    }
    if (old != nil)
        [view->_cells replaceObjectAtIndex:index withObject:cell ?: (id)[NSNull null]];
    else
        [view->_cells addObject:cell ?: (id)[NSNull null]];
    if (cell != nil && [cell superview] != view)
        [view addSubview:cell];
}

- (NSColor *)_backgroundOfRow:(NSInteger)row
{
    if (_alternatingRowBackground) {
        NSArray *colors = [NSColor controlAlternatingRowBackgroundColors];

        if ([colors count] > 0)
            return [colors objectAtIndex:row % [colors count]];
    }
    return _backgroundColor;
}

- (NSTableRowView *)_makeRowView:(NSInteger)row
{
    NSTableRowView *view = [self _askRowViewForRow:row];

    if (view == nil)
        view = (NSTableRowView *)[self makeViewWithIdentifier:NSTableViewRowViewKey owner:_delegate];
    if (view == nil)
        view = [[[NSTableRowView alloc] init] autorelease];
    if (view->_cells == nil)
        view->_cells = [NSMutableArray new];
    view->_tableView = self;
    view->_row = row;
    [view setGroupRowStyle:[self _askIsGroupRow:row]];
    [view setSelectionHighlightStyle:_selectionHighlightStyle];
    [view setDraggingDestinationFeedbackStyle:_views->feedbackStyle];
    [view setBackgroundColor:[self _backgroundOfRow:row]];
    // the cells find the row at its size
    [view setFrame:NSMakeRect(0, 0, MAX(NSWidth([self bounds]), 1), [self _slotOfRow:row])];
    if ([view isGroupRowStyle]) {
        NSView *cell = [self _makeCellForColumn:nil row:row];

        if (cell != nil)
            [self _setCell:cell at:0 of:view];
    }
    if ([view->_cells count] == 0)
        for (NSUInteger i = 0; i < [_tableColumns count]; i++)
            [self _setCell:[self _makeCellForColumn:[_tableColumns objectAtIndex:i] row:row] at:i of:view];
    [self _finishRowView:view];
    return view;
}

- (void)_layoutRowView:(NSTableRowView *)view
{
    NSRect frame = [self rectOfRow:view->_row];
    NSUInteger count = [view->_cells count];
    BOOL spans = [view isGroupRowStyle] && count == 1 && [_tableColumns count] != 1;

    frame.size.width = MAX(NSWidth(frame), NSWidth([self bounds]));
    if (!NSEqualRects(frame, [view frame])) {
        [view setFrame:frame];
        [view setNeedsDisplay:YES];
    }
    for (NSUInteger i = 0; i < count; i++) {
        NSView *cell = [view->_cells objectAtIndex:i];
        NSRect rect;

        if ((id)cell == [NSNull null] || i >= [_tableColumns count])
            continue;
        rect = [self _viewFrameOfColumn:i row:view->_row];
        [cell setHidden:!spans && [[_tableColumns objectAtIndex:i] isHidden]];
        if (spans)
            rect.size.width = NSWidth(frame) - NSMinX(rect) - floor(_intercellSpacing.width / 2);
        if (!NSEqualRects(rect, [cell frame]))
            [cell setFrame:rect];
    }
}

- (CGFloat)_automaticHeightOf:(NSTableRowView *)view
{
    CGFloat height = 0;

    [self _layoutRowView:view];
    for (NSView *cell in view->_cells) {
        if ((id)cell == [NSNull null])
            continue;
        height = MAX(height, FittingHeight(cell));
    }
    return height > 0 ? height : _standardRowHeight;
}

- (BOOL)_hasFocus:(NSView *)view
{
    id responder = [[self window] firstResponder];

    if ([responder isKindOfClass:[NSTextView class]] && [responder isFieldEditor])
        responder = [responder delegate];
    return [responder isKindOfClass:[NSView class]] && [responder isDescendantOf:view];
}

// brings the row views in line with the part of the table that shows
- (void)_tileViews
{
    PDTableViews *state = [[_views retain] autorelease];
    NSRect visible;
    BOOL resized = NO, again = YES;

    if (state == nil || state->tiling || state->updates > 0)
        return;
    if (![self _usesViews]) {
        if ([state->rows count] > 0)
            [self _dropRowViews];
        return;
    }
    visible = [self visibleRect];
    if (!state->dirty && NSEqualRects(visible, state->tiledRect))
        return;
    state->tiling = YES;
    @try {
        for (int pass = 0; again && pass < 4; pass++) {
            NSInteger count = [self numberOfRows];
            NSRange range = NSIsEmptyRect(visible) ? NSMakeRange(0, 0) : [self rowsInRect:visible];

            again = NO;
            for (NSTableRowView *view in [NSArray arrayWithArray:state->rows]) {
                NSInteger row = view->_row;

                if (row < 0 || row >= count)
                    [self _removeRowView:view row:-1];
                else if ([state->hidden containsIndex:row] || (!NSLocationInRange(row, range) && ![self _hasFocus:view]))
                    [self _removeRowView:view row:row];
            }
            for (NSInteger row = range.location; row < (NSInteger)NSMaxRange(range) && row < count; row++) {
                NSTableRowView *view;

                if ([state->hidden containsIndex:row])
                    continue;
                view = [self _rowViewForRow:row];
                if (view == nil) {
                    view = [self _makeRowView:row];
                    [state->rows addObject:view];
                    [self _layoutRowView:view];
                    [self _applyStateTo:view];
                    [self addSubview:view];
                    [view setNeedsDisplay:YES];
                    [self _tellAdded:view row:row];
                }
                if (state->automatic && row < _rowHeightsCount) {
                    CGFloat height = [self _automaticHeightOf:view];

                    if (fabs(height - _rowHeights[row]) > 0.5) {
                        _rowHeights[row] = height;
                        again = resized = YES;
                    }
                }
            }
        }
        for (NSTableRowView *view in state->rows)
            [self _layoutRowView:view];
        state->tiledRect = visible;
        state->dirty = NO;
    } @finally {
        state->tiling = NO;
    }
    if (resized)
        [self _sizeToRows];
}

- (void)_applyStateTo:(NSTableRowView *)view
{
    NSInteger row = view->_row;
    NSWindow *window = [self window];

    [view setEmphasized:[window isKeyWindow] && [self _hasFocus:self]];
    [view _setPreviousSelected:row > 0 && [_selectedRowIndexes containsIndex:row - 1] next:[_selectedRowIndexes containsIndex:row + 1]];
    [view setSelected:[_selectedRowIndexes containsIndex:row]];
    [view setTargetForDropOperation:_views->dropping && _views->dropOperation == NSTableViewDropOn && _views->dropRow == row];
}

- (void)_updateRowStates
{
    for (NSTableRowView *view in _views->rows)
        [self _applyStateTo:view];
}

// the window sets its first responder after it told the old and the new one
- (void)_updateRowStatesSoon
{
    if (![self _usesViews]) {
        [self setNeedsDisplay:YES];
        return;
    }
    [NSObject cancelPreviousPerformRequestsWithTarget:self selector:@selector(_updateRowStates) object:nil];
    [self performSelector:@selector(_updateRowStates) withObject:nil afterDelay:0];
}

- (void)_checkRow:(NSInteger)row
{
    if (_views->askingHeights)
        [NSException raise:NSInternalInconsistencyException format:@"%@ asked for a view while it was told its height", self];
    if (row < 0 || row >= [self numberOfRows])
        [NSException raise:NSRangeException format:@"row %ld is outside of the %ld rows of %@", (long)row, (long)[self numberOfRows], self];
}

- (NSTableRowView *)rowViewAtRow:(NSInteger)row makeIfNecessary:(BOOL)make
{
    NSTableRowView *view;

    [self _checkRow:row];
    if (![self _usesViews])
        return nil;
    [self _tileViews];
    view = [self _rowViewForRow:row];
    if (view == nil && make) {
        view = [self _makeRowView:row];
        [self _layoutRowView:view];
        [self _applyStateTo:view];
    }
    return view;
}

- (id)viewAtColumn:(NSInteger)column row:(NSInteger)row makeIfNecessary:(BOOL)make
{
    [self _checkRow:row];
    if (column < 0 || column >= (NSInteger)[_tableColumns count])
        [NSException raise:NSRangeException format:@"column %ld is outside of the %lu columns of %@", (long)column, (unsigned long)[_tableColumns count], self];
    return [[self rowViewAtRow:row makeIfNecessary:make] viewAtColumn:column];
}

- (NSTableRowView *)_rowViewAround:(NSView *)view
{
    for (; view != nil && view != self; view = [view superview])
        if ([view isKindOfClass:[NSTableRowView class]] && ((NSTableRowView *)view)->_tableView == self)
            return (NSTableRowView *)view;
    return nil;
}

- (NSInteger)rowForView:(NSView *)view
{
    NSTableRowView *around = [self _rowViewAround:view];

    return around != nil ? around->_row : -1;
}

- (NSInteger)columnForView:(NSView *)view
{
    NSTableRowView *around = [self _rowViewAround:view];

    for (NSUInteger i = 0; around != nil && i < [around->_cells count]; i++) {
        id cell = [around->_cells objectAtIndex:i];

        if (cell != [NSNull null] && [view isDescendantOf:cell])
            return i;
    }
    return -1;
}

- (void)enumerateAvailableRowViewsUsingBlock:(void (^)(NSTableRowView *rowView, NSInteger row))handler
{
    [self _tileViews];
    for (NSTableRowView *view in [NSArray arrayWithArray:_views->rows])
        handler(view, view->_row);
}

- (void)reloadDataForRowIndexes:(NSIndexSet *)rowIndexes columnIndexes:(NSIndexSet *)columnIndexes
{
    if (![self _usesViews]) {
        [self setNeedsDisplay:YES];
        return;
    }
    for (NSTableRowView *view in [NSArray arrayWithArray:_views->rows]) {
        BOOL spans = [view isGroupRowStyle] && [view->_cells count] == 1;

        if (![rowIndexes containsIndex:view->_row])
            continue;
        for (NSUInteger i = 0; i < [view->_cells count]; i++) {
            if (![columnIndexes containsIndex:i] || i >= [_tableColumns count])
                continue;
            // the old view goes to the queue first, so it can come back with its new content
            [self _setCell:nil at:i of:view];
            [self _setCell:[self _makeCellForColumn:spans ? nil : [_tableColumns objectAtIndex:i] row:view->_row] at:i of:view];
        }
        [self _layoutRowView:view];
        [view _applyBackgroundStyle];
        [view setNeedsDisplay:YES];
    }
    if (_views->automatic)
        [self _viewsChanged];
}

#pragma mark mouse and selection

// Text that cannot be edited lets a click through to the table. Text that can is first selected with its row.
- (NSView *)_viewForHit:(NSView *)hit
{
    NSTableRowView *row;

    if (hit == nil || hit == self || ![hit isKindOfClass:[NSTextField class]])
        return hit;
    row = [self _rowViewAround:hit];
    if (row == nil || [(NSTextField *)hit action] != NULL && ![(NSTextField *)hit isEditable])
        return hit;
    if (class_getMethodImplementation([hit class], @selector(mouseDown:)) != class_getMethodImplementation([NSTextField class], @selector(mouseDown:)))
        return hit;
    if (![(NSTextField *)hit isEditable] && ![(NSTextField *)hit isSelectable])
        return self;
    if ([(NSTextField *)hit isBezeled] || [(NSTextField *)hit isBordered] || [(NSTextField *)hit currentEditor] != nil)
        return hit;
    return [self isRowSelected:row->_row] && [self _hasFocus:self] ? hit : self;
}

// what the user may select of a proposed selection
- (NSIndexSet *)_allowedSelection:(NSIndexSet *)proposed
{
    NSMutableIndexSet *result = [[proposed mutableCopy] autorelease];
    NSIndexSet *asked;

    [result removeIndexes:_views->hidden];
    // a hidden row that was selected stays selected
    if ([proposed count] > 0)
        [_views->hidden enumerateIndexesUsingBlock:^(NSUInteger row, BOOL *stop) {
            if ([_selectedRowIndexes containsIndex:row])
                [result addIndex:row];
        }];
    asked = result;
    if ([self _askSelection:&asked])
        return asked ?: [NSIndexSet indexSet];
    for (NSUInteger row = [proposed firstIndex]; row != NSNotFound; row = [proposed indexGreaterThanIndex:row])
        if (![_selectedRowIndexes containsIndex:row] && ![self delegateShouldSelectRow:row])
            [result removeIndex:row];
    return result;
}

- (void)_editViewAtColumn:(NSInteger)column row:(NSInteger)row event:(NSEvent *)event select:(BOOL)select
{
    id cell = [self viewAtColumn:column row:row makeIfNecessary:NO];

    if (![cell isKindOfClass:[NSTextField class]] && [cell respondsToSelector:@selector(textField)])
        cell = [cell textField];
    if (![cell isKindOfClass:[NSTextField class]] || ![cell isEditable])
        return;
    [[self window] makeFirstResponder:cell];
    if (select)
        [cell selectText:nil];
}

#pragma mark incremental changes

- (void)beginUpdates
{
    _views->updates++;
}

- (void)endUpdates
{
    if (_views->updates > 0 && --_views->updates == 0)
        [self _finishUpdates];
}

- (void)_finishUpdates
{
    NSMutableIndexSet *rows = [[_views->needHeight retain] autorelease];

    [_views->needHeight release];
    _views->needHeight = [NSMutableIndexSet new];
    if ([rows count] > 0 && _numberOfRows >= 0)
        [self noteHeightOfRowsWithIndexesChanged:rows];
    for (NSTableRowView *view in _views->rows)
        if (_alternatingRowBackground && view->_row >= 0)
            [view setBackgroundColor:[self _backgroundOfRow:view->_row]];
    [self _sizeToRows];
    [self _updateRowStates];
    [self _viewsChanged];
}

// the heights follow their rows, the count is the table's own until the next reload
- (void)_insertRows:(NSIndexSet *)rows height:(float)height selection:(NSMutableIndexSet *)selection
{
    NSInteger total = _numberOfRows + [rows count];
    float *old = _rowHeights, *heights = malloc(sizeof(float) * total);
    __block NSInteger from = 0, to = 0;
    NSInteger known = _rowHeightsCount;
    float standard = _standardRowHeight;
    void (^keep)(NSInteger) = ^(NSInteger until) {
        for (; to < until; to++, from++)
            heights[to] = from < known ? old[from] : standard;
    };

    [rows enumerateRangesUsingBlock:^(NSRange range, BOOL *stop) {
        keep(range.location);
        for (; to < (NSInteger)NSMaxRange(range); to++)
            heights[to] = height;
        [_views->hidden shiftIndexesStartingAtIndex:range.location by:range.length];
        [_views->needHeight shiftIndexesStartingAtIndex:range.location by:range.length];
        [selection shiftIndexesStartingAtIndex:range.location by:range.length];
        for (NSTableRowView *view in _views->rows)
            if (view->_row >= (NSInteger)range.location)
                view->_row += range.length;
    }];
    keep(total);
    free(old);
    _rowHeights = heights;
    _rowHeightsCount = _numberOfRows = total;
}

- (void)_removeRows:(NSIndexSet *)rows selection:(NSMutableIndexSet *)selection
{
    float *heights = _rowHeights;
    NSInteger known = _rowHeightsCount;
    __block NSInteger to = 0, from = 0;
    void (^keep)(NSInteger) = ^(NSInteger until) {
        for (; from < until; from++)
            heights[to++] = heights[from];
    };

    [rows enumerateRangesUsingBlock:^(NSRange range, BOOL *stop) {
        keep(MIN((NSInteger)range.location, known));
        from = MIN((NSInteger)NSMaxRange(range), known);
    }];
    keep(known);
    _rowHeightsCount = to;
    _numberOfRows -= [rows count];
    // from the last run on, so the ones before it keep their place
    [rows enumerateRangesWithOptions:NSEnumerationReverse usingBlock:^(NSRange range, BOOL *stop) {
        NSUInteger end = NSMaxRange(range);
        NSInteger by = -(NSInteger)range.length;

        [_views->hidden shiftIndexesStartingAtIndex:end by:by];
        [_views->needHeight shiftIndexesStartingAtIndex:end by:by];
        [selection shiftIndexesStartingAtIndex:end by:by];
        for (NSTableRowView *view in _views->rows)
            if (view->_row >= (NSInteger)end)
                view->_row += by;
    }];
}

- (void)_keepSelection:(NSIndexSet *)selection
{
    [_selectedRowIndexes autorelease];
    _selectedRowIndexes = [selection copy];
}

- (BOOL)_countIsKnown
{
    if (_numberOfRows >= 0)
        return YES;
    // nothing was asked yet, so the data source counts the change itself
    [self reloadData];
    return NO;
}

- (void)insertRowsAtIndexes:(NSIndexSet *)indexes withAnimation:(NSTableViewAnimationOptions)options
{
    NSMutableIndexSet *selection = [[_selectedRowIndexes mutableCopy] autorelease];

    if ([indexes count] == 0 || ![self _countIsKnown])
        return;
    if ((NSInteger)[indexes lastIndex] >= _numberOfRows + (NSInteger)[indexes count])
        [NSException raise:NSRangeException format:@"cannot insert rows %@ into the %ld rows of %@", indexes, (long)_numberOfRows, self];
    [self _insertRows:indexes height:_standardRowHeight selection:selection];
    [_views->needHeight addIndexes:indexes];
    [self _keepSelection:selection];
    if (_views->updates == 0)
        [self _finishUpdates];
}

- (void)removeRowsAtIndexes:(NSIndexSet *)indexes withAnimation:(NSTableViewAnimationOptions)options
{
    NSMutableIndexSet *selection = [[_selectedRowIndexes mutableCopy] autorelease];
    NSUInteger selected = [selection count];

    if ([indexes count] == 0 || ![self _countIsKnown])
        return;
    if ((NSInteger)[indexes lastIndex] >= _numberOfRows)
        [NSException raise:NSRangeException format:@"cannot remove rows %@ from the %ld rows of %@", indexes, (long)_numberOfRows, self];
    if (_editingCell != nil)
        [self textDidEndEditing:nil];
    for (NSTableRowView *view in [NSArray arrayWithArray:_views->rows])
        if (view->_row >= 0 && [indexes containsIndex:view->_row])
            [self _removeRowView:view row:-1];
    [self _removeRows:indexes selection:selection];
    if ([selection count] != selected)
        [self _setSelectedRowIndexes:selection];
    else
        [self _keepSelection:selection];
    if (_views->updates == 0)
        [self _finishUpdates];
}

- (void)moveRowAtIndex:(NSInteger)from toIndex:(NSInteger)to
{
    NSMutableIndexSet *selection = [[_selectedRowIndexes mutableCopy] autorelease];
    BOOL selected = [selection containsIndex:from], hidden = [_views->hidden containsIndex:from], asks = [_views->needHeight containsIndex:from];
    NSTableRowView *view;
    float height;

    if (![self _countIsKnown])
        return;
    if (from < 0 || from >= _numberOfRows || to < 0 || to >= _numberOfRows)
        [NSException raise:NSRangeException format:@"cannot move row %ld to %ld in the %ld rows of %@", (long)from, (long)to, (long)_numberOfRows, self];
    view = [self _rowViewForRow:from];
    height = from < _rowHeightsCount ? _rowHeights[from] : _standardRowHeight;
    [self _removeRows:[NSIndexSet indexSetWithIndex:from] selection:selection];
    if (view != nil)
        view->_row = -1;
    [self _insertRows:[NSIndexSet indexSetWithIndex:to] height:height selection:selection];
    if (view != nil)
        view->_row = to;
    if (selected)
        [selection addIndex:to];
    if (hidden)
        [_views->hidden addIndex:to];
    if (asks)
        [_views->needHeight addIndex:to];
    [self _keepSelection:selection];
    if (_views->updates == 0)
        [self _finishUpdates];
}

- (void)hideRowsAtIndexes:(NSIndexSet *)indexes withAnimation:(NSTableViewAnimationOptions)options
{
    [_views->hidden addIndexes:indexes];
    [self _sizeToRows];
    [self _viewsChanged];
}

- (void)unhideRowsAtIndexes:(NSIndexSet *)indexes withAnimation:(NSTableViewAnimationOptions)options
{
    [_views->hidden removeIndexes:indexes];
    [self _sizeToRows];
    [self _viewsChanged];
}

- (NSIndexSet *)hiddenRowIndexes
{
    return [[_views->hidden copy] autorelease];
}

#pragma mark properties

- (BOOL)usesAutomaticRowHeights
{
    return _views->automatic;
}

- (void)setUsesAutomaticRowHeights:(BOOL)flag
{
    _views->automatic = flag;
    [self _viewsChanged];
}

// kept for reading back, a group row scrolls with the others
- (BOOL)floatsGroupRows
{
    return _views->floatsGroupRows;
}

- (void)setFloatsGroupRows:(BOOL)flag
{
    _views->floatsGroupRows = flag;
}

- (NSTableViewRowSizeStyle)rowSizeStyle
{
    return _views->rowSizeStyle;
}

- (void)setRowSizeStyle:(NSTableViewRowSizeStyle)style
{
    _views->rowSizeStyle = style;
    [self _dropRowViews];
    [self _viewsChanged];
}

// there is no system setting for the size of source lists, medium is what this system draws
- (NSTableViewRowSizeStyle)effectiveRowSizeStyle
{
    return _views->rowSizeStyle == NSTableViewRowSizeStyleDefault ? NSTableViewRowSizeStyleMedium : _views->rowSizeStyle;
}

- (NSTableViewDraggingDestinationFeedbackStyle)draggingDestinationFeedbackStyle
{
    return _views->feedbackStyle;
}

- (void)setDraggingDestinationFeedbackStyle:(NSTableViewDraggingDestinationFeedbackStyle)style
{
    _views->feedbackStyle = style;
    for (NSTableRowView *view in _views->rows)
        [view setDraggingDestinationFeedbackStyle:style];
}

- (NSTableViewColumnAutoresizingStyle)columnAutoresizingStyle
{
    return _views->columnStyle;
}

- (void)setColumnAutoresizingStyle:(NSTableViewColumnAutoresizingStyle)style
{
    _views->columnStyle = style;
    _autoresizesAllColumnsToFit = style == NSTableViewUniformColumnAutoresizingStyle;
}

@end
