// NSTableViewDragging.m - rows dragged out of a table and dropped on one, and the images in its header
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "NSTableViewPrivate.h"
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSBitmapImageRep.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSDraggingItem.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSPasteboard.h>
#import <AppKit/NSTableColumn.h>
#import <AppKit/NSTableHeaderView.h>
#import <Foundation/Foundation.h>

@implementation NSTableView (PDDragging)

- (id)_askWriterForRow:(NSInteger)row
{
    return [_dataSource tableView:self pasteboardWriterForRow:row];
}

- (BOOL)_asksWriters
{
    return [_dataSource respondsToSelector:@selector(tableView:pasteboardWriterForRow:)];
}

- (BOOL)_askWritesRows
{
    return [_dataSource respondsToSelector:@selector(tableView:writeRowsWithIndexes:toPasteboard:)];
}

- (BOOL)_askWriteRows:(NSIndexSet *)rows toPasteboard:(NSPasteboard *)pasteboard
{
    return [_dataSource tableView:self writeRowsWithIndexes:rows toPasteboard:pasteboard];
}

- (NSDragOperation)_askValidateDrop:(id)info row:(NSInteger)row operation:(NSTableViewDropOperation)operation
{
    if (![_dataSource respondsToSelector:@selector(tableView:validateDrop:proposedRow:proposedDropOperation:)])
        return NSDragOperationNone;
    return [_dataSource tableView:self validateDrop:info proposedRow:row proposedDropOperation:operation];
}

- (BOOL)_askAcceptDrop:(id)info row:(NSInteger)row operation:(NSTableViewDropOperation)operation
{
    if (![_dataSource respondsToSelector:@selector(tableView:acceptDrop:row:dropOperation:)])
        return NO;
    return [_dataSource tableView:self acceptDrop:info row:row dropOperation:operation];
}

- (BOOL)_isDragSource
{
    return [self _asksWriters] || [self _askWritesRows];
}

// what shows of the rows, drawn the way it is on screen
- (NSImage *)_imageOfRect:(NSRect)rect
{
    NSBitmapImageRep *rep;
    NSImage *image;

    rect = NSIntersectionRect(rect, [self visibleRect]);
    if (NSIsEmptyRect(rect) || (rep = [self bitmapImageRepForCachingDisplayInRect:rect]) == nil)
        return nil;
    [self cacheDisplayInRect:rect toBitmapImageRep:rep];
    image = [[[NSImage alloc] initWithSize:rect.size] autorelease];
    [image addRepresentation:rep];
    return image;
}

- (BOOL)_dragRows:(NSIndexSet *)rows event:(NSEvent *)event
{
    [_views->draggedRows release];
    _views->draggedRows = [rows copy];

    if ([self _asksWriters]) {
        NSMutableArray *items = [NSMutableArray array];

        for (NSUInteger row = [rows firstIndex]; row != NSNotFound; row = [rows indexGreaterThanIndex:row]) {
            id writer = [self _askWriterForRow:row];
            NSDraggingItem *item;
            NSRect frame;

            if (writer == nil)
                continue;
            item = [[[NSDraggingItem alloc] initWithPasteboardWriter:writer] autorelease];
            frame = NSIntersectionRect([self rectOfRow:row], [self visibleRect]);
            if (NSIsEmptyRect(frame))
                frame.size = NSMakeSize(1, 1);
            [item setDraggingFrame:frame contents:[self _imageOfRect:frame]];
            [items addObject:item];
        }
        if ([items count] == 0)
            return NO;
        [self beginDraggingSessionWithItems:items event:event source:(id)self];
        return YES;
    }

    NSPasteboard *pasteboard = [NSPasteboard pasteboardWithName:NSDragPboard];
    NSPoint offset = NSZeroPoint, point = [self convertPoint:[event locationInWindow] fromView:nil];
    NSImage *image;

    if (![self _askWriteRows:rows toPasteboard:pasteboard])
        return NO;
    image = [self dragImageForRowsWithIndexes:rows tableColumns:[self tableColumns] event:event offset:&offset];
    // an offset of zero centres the image on the pointer
    point.x += offset.x - [image size].width / 2;
    point.y += offset.y + [image size].height / 2;
    [self dragImage:image at:point offset:NSZeroSize event:event pasteboard:pasteboard source:self slideBack:YES];
    return YES;
}

- (void)_drawDropTarget
{
    CGFloat y;

    if (!_views->dropping)
        return;
    [[NSColor alternateSelectedControlColor] set];
    if (_views->dropOperation == NSTableViewDropOn) {
        if (_views->dropRow < 0)
            NSFrameRectWithWidth([self visibleRect], 2);
        else if (![self _usesViews])
            NSFrameRectWithWidth([self rectOfRow:_views->dropRow], 2);
        return;
    }
    if ([self numberOfRows] == 0 || _views->dropRow <= 0)
        y = 1;
    else
        y = NSMaxY([self rectOfRow:MIN(_views->dropRow, [self numberOfRows]) - 1]);
    NSRectFill(NSMakeRect(0, y - 1, NSWidth([self bounds]), 2));
}

- (void)_showDrop:(BOOL)dropping
{
    _views->dropping = dropping;
    if (!dropping)
        _views->dropRow = -1;
    [self _updateRowStates];
    [self setNeedsDisplay:YES];
}

// The middle of a row proposes a drop on it, the edges one between the rows
- (void)_proposeDropAt:(NSPoint)point
{
    NSInteger row = [self rowAtPoint:point];

    if (row < 0) {
        _views->dropRow = point.y < 0 ? 0 : [self numberOfRows];
        _views->dropOperation = NSTableViewDropAbove;
        return;
    }
    NSRect rect = [self rectOfRow:row];
    CGFloat part = (point.y - NSMinY(rect)) / NSHeight(rect);

    _views->dropRow = part > 0.75 ? row + 1 : row;
    _views->dropOperation = part >= 0.25 && part <= 0.75 ? NSTableViewDropOn : NSTableViewDropAbove;
}

- (NSDragOperation)_validateDrop:(id<NSDraggingInfo>)info
{
    NSDragOperation operation;

    [self _proposeDropAt:[self convertPoint:[info draggingLocation] fromView:nil]];
    operation = [self _askValidateDrop:info row:_views->dropRow operation:_views->dropOperation];
    [self _showDrop:operation != NSDragOperationNone];
    return operation;
}

@end

@implementation NSTableView (NSTableViewDragging)

- (BOOL)_takesDrag:(id<NSDraggingInfo>)info
{
    return [[info draggingPasteboard] availableTypeFromArray:[self _draggedTypes]] != nil;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info
{
    return [self _takesDrag:info] ? [self _validateDrop:info] : NSDragOperationNone;
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info
{
    return [self _takesDrag:info] ? [self _validateDrop:info] : NSDragOperationNone;
}

- (void)draggingExited:(id<NSDraggingInfo>)info
{
    [self _showDrop:NO];
}

- (void)draggingEnded:(id<NSDraggingInfo>)info
{
    [self _showDrop:NO];
}

- (BOOL)prepareForDragOperation:(id<NSDraggingInfo>)info
{
    return YES;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)info
{
    NSInteger row;
    NSTableViewDropOperation operation;

    // the target is the one the data source accepted while the pointer moved
    if (!_views->dropping && [self _validateDrop:info] == NSDragOperationNone)
        return NO;
    row = _views->dropRow;
    operation = _views->dropOperation;
    [self _showDrop:NO];
    return [self _askAcceptDrop:info row:row operation:operation];
}

- (void)setDropRow:(NSInteger)row dropOperation:(NSTableViewDropOperation)operation
{
    _views->dropRow = row;
    _views->dropOperation = operation;
}

- (void)setDraggingSourceOperationMask:(NSDragOperation)mask forLocal:(BOOL)isLocal
{
    if (isLocal)
        _views->localMask = mask;
    else
        _views->externalMask = mask;
}

- (NSDragOperation)draggingSourceOperationMaskForLocal:(BOOL)isLocal
{
    return isLocal ? _views->localMask : _views->externalMask;
}

- (NSDragOperation)draggingSession:(NSDraggingSession *)session sourceOperationMaskForDraggingContext:(NSDraggingContext)context
{
    return [self draggingSourceOperationMaskForLocal:context == NSDraggingContextWithinApplication];
}

- (void)draggingSession:(NSDraggingSession *)session willBeginAtPoint:(NSPoint)point
{
    if ([_dataSource respondsToSelector:@selector(tableView:draggingSession:willBeginAtPoint:forRowIndexes:)])
        [_dataSource tableView:self draggingSession:session willBeginAtPoint:point forRowIndexes:_views->draggedRows];
}

- (void)draggingSession:(NSDraggingSession *)session endedAtPoint:(NSPoint)point operation:(NSDragOperation)operation
{
    if ([_dataSource respondsToSelector:@selector(tableView:draggingSession:endedAtPoint:operation:)])
        [_dataSource tableView:self draggingSession:session endedAtPoint:point operation:operation];
}

- (BOOL)canDragRowsWithIndexes:(NSIndexSet *)rows atPoint:(NSPoint)point
{
    return YES;
}

- (NSImage *)dragImageForRowsWithIndexes:(NSIndexSet *)rows tableColumns:(NSArray *)columns event:(NSEvent *)event offset:(NSPointPointer)offset
{
    NSRect rect = NSZeroRect;

    for (NSUInteger row = [rows firstIndex]; row != NSNotFound; row = [rows indexGreaterThanIndex:row])
        rect = NSUnionRect(rect, NSIntersectionRect([self rectOfRow:row], [self visibleRect]));
    return [self _imageOfRect:rect] ?: [[[NSImage alloc] initWithSize:NSMakeSize(1, 1)] autorelease];
}

- (void)setIndicatorImage:(NSImage *)image inTableColumn:(NSTableColumn *)column
{
    if (_views->indicators == nil)
        _views->indicators = [[NSMapTable strongToStrongObjectsMapTable] retain];
    if (image != nil)
        [_views->indicators setObject:image forKey:column];
    else
        [_views->indicators removeObjectForKey:column];
    [[self headerView] setNeedsDisplay:YES];
}

- (NSImage *)indicatorImageInTableColumn:(NSTableColumn *)column
{
    return [_views->indicators objectForKey:column];
}

@end
