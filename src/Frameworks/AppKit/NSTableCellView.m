// NSTableCellView.m - the view a view-based table puts in each cell, and the view behind each row
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import "NSTableViewPrivate.h"
#import <AppKit/NSBitmapImageRep.h>
#import <AppKit/NSButton.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSDraggingItem.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSImageView.h>
#import <AppKit/NSTextField.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSNull.h>

static void SetBackgroundStyle(NSView *view, NSBackgroundStyle style)
{
    if ([view respondsToSelector:@selector(setBackgroundStyle:)])
        [(id)view setBackgroundStyle:style];
    else if ([view isKindOfClass:[NSControl class]] && [[(NSControl *)view cell] respondsToSelector:@selector(setBackgroundStyle:)]) {
        [[(NSControl *)view cell] setBackgroundStyle:style];
        [view setNeedsDisplay:YES];
    }
}

static NSDraggingImageComponent *DraggingComponent(NSView *view, NSView *cell, NSString *key)
{
    NSDraggingImageComponent *component;
    NSBitmapImageRep *rep;
    NSImage *image;

    if (view == nil || NSIsEmptyRect([view bounds]) || (rep = [view bitmapImageRepForCachingDisplayInRect:[view bounds]]) == nil)
        return nil;
    [view cacheDisplayInRect:[view bounds] toBitmapImageRep:rep];
    image = [[[NSImage alloc] initWithSize:[view bounds].size] autorelease];
    [image addRepresentation:rep];
    component = [NSDraggingImageComponent draggingImageComponentWithKey:key];
    [component setContents:image];
    [component setFrame:[view convertRect:[view bounds] toView:cell]];
    return component;
}

@implementation NSTableCellView
@synthesize objectValue = _objectValue, textField = _textField, imageView = _imageView, backgroundStyle = _backgroundStyle,
            rowSizeStyle = _rowSizeStyle;

- (void)dealloc
{
    [_objectValue release];
    [super dealloc];
}

- (void)setBackgroundStyle:(NSBackgroundStyle)style
{
    _backgroundStyle = style;
    for (NSView *view in [self subviews])
        SetBackgroundStyle(view, style);
}

- (NSArray *)draggingImageComponents
{
    NSMutableArray *result = [NSMutableArray array];
    NSDraggingImageComponent *icon = DraggingComponent(_imageView, self, NSDraggingImageComponentIconKey);
    NSDraggingImageComponent *label = DraggingComponent(_textField, self, NSDraggingImageComponentLabelKey);

    if (icon != nil)
        [result addObject:icon];
    if (label != nil)
        [result addObject:label];
    return result;
}
@end

@implementation NSTableRowView
@synthesize selectionHighlightStyle = _selectionHighlightStyle, emphasized = _emphasized, groupRowStyle = _groupRowStyle,
            selected = _selected, floating = _floating, nextRowSelected = _nextRowSelected,
            previousRowSelected = _previousRowSelected,
            backgroundColor = _backgroundColor, draggingDestinationFeedbackStyle = _draggingDestinationFeedbackStyle,
            indentationForDropOperation = _indentationForDropOperation, targetForDropOperation = _targetForDropOperation;

- (void)dealloc
{
    [_backgroundColor release];
    [_cells release];
    [_disclosure release];
    [super dealloc];
}

- (BOOL)isFlipped { return YES; }

- (NSInteger)numberOfColumns { return [_cells count]; }

- (id)viewAtColumn:(NSInteger)column
{
    id view = column >= 0 && column < (NSInteger)[_cells count] ? [_cells objectAtIndex:column] : nil;

    return view != [NSNull null] ? view : nil;
}

- (NSBackgroundStyle)interiorBackgroundStyle
{
    return _selected && _emphasized && _selectionHighlightStyle != NSTableViewSelectionHighlightStyleNone ? NSBackgroundStyleEmphasized : NSBackgroundStyleNormal;
}

- (void)_redraw { [self setNeedsDisplay:YES]; }

- (void)_applyBackgroundStyle
{
    NSBackgroundStyle style = [self interiorBackgroundStyle];

    for (NSView *view in _cells)
        if ((id)view != [NSNull null])
            SetBackgroundStyle(view, style);
}

- (void)didAddSubview:(NSView *)subview
{
    [super didAddSubview:subview];
    if ([_cells indexOfObjectIdenticalTo:subview] != NSNotFound)
        SetBackgroundStyle(subview, [self interiorBackgroundStyle]);
}

- (void)setSelected:(BOOL)selected
{
    if (_selected == selected)
        return;
    _selected = selected;
    [self _applyBackgroundStyle];
    [self setNeedsDisplay:YES];
}

- (void)setEmphasized:(BOOL)emphasized
{
    if (_emphasized == emphasized)
        return;
    _emphasized = emphasized;
    if (!_selected)
        return;
    [self _applyBackgroundStyle];
    [self setNeedsDisplay:YES];
}

- (void)_setPreviousSelected:(BOOL)previous next:(BOOL)next
{
    if (_previousRowSelected != previous)
        [self setPreviousRowSelected:previous];
    if (_nextRowSelected != next)
        [self setNextRowSelected:next];
}

- (void)setTargetForDropOperation:(BOOL)target
{
    if (_targetForDropOperation == target)
        return;
    _targetForDropOperation = target;
    [self setNeedsDisplay:YES];
}

- (void)setBackgroundColor:(NSColor *)color
{
    if (_backgroundColor == color)
        return;
    [_backgroundColor release];
    _backgroundColor = [color copy];
    [self setNeedsDisplay:YES];
}

- (void)drawBackgroundInRect:(NSRect)dirtyRect
{
    if (_groupRowStyle && _selectionHighlightStyle != NSTableViewSelectionHighlightStyleSourceList) {
        [[NSColor windowBackgroundColor] set];
        NSRectFill(dirtyRect);
    } else if (_backgroundColor) {
        [_backgroundColor set];
        NSRectFillUsingOperation(dirtyRect, NSCompositeSourceOver);
    }
}

- (void)drawSelectionInRect:(NSRect)dirtyRect
{
    if (_selectionHighlightStyle == NSTableViewSelectionHighlightStyleNone)
        return;
    [(_emphasized ? [NSColor alternateSelectedControlColor] : [NSColor secondarySelectedControlColor]) set];
    NSRectFill(NSIntersectionRect(dirtyRect, [self bounds]));
}

- (void)drawSeparatorInRect:(NSRect)dirtyRect
{
    NSRect line = [self bounds];

    if (([_tableView gridStyleMask] & NSTableViewSolidHorizontalGridLineMask) == 0)
        return;
    line.origin.y = NSMaxY(line) - 1;
    line.size.height = 1;
    [[_tableView gridColor] set];
    NSRectFill(NSIntersectionRect(line, dirtyRect));
}

- (void)drawDraggingDestinationFeedbackInRect:(NSRect)dirtyRect
{
    NSRect rect = NSInsetRect([self bounds], 1, 1);

    if (_draggingDestinationFeedbackStyle == NSTableViewDraggingDestinationFeedbackStyleNone)
        return;
    rect.origin.x += _indentationForDropOperation;
    rect.size.width -= _indentationForDropOperation;
    [[NSColor alternateSelectedControlColor] set];
    NSFrameRectWithWidth(rect, 2);
}

- (void)drawRect:(NSRect)dirtyRect
{
    [self drawBackgroundInRect:dirtyRect];
    if (_selected && _selectionHighlightStyle != NSTableViewSelectionHighlightStyleNone)
        [self drawSelectionInRect:dirtyRect];
    [self drawSeparatorInRect:dirtyRect];
    if (_targetForDropOperation)
        [self drawDraggingDestinationFeedbackInRect:dirtyRect];
}
@end
