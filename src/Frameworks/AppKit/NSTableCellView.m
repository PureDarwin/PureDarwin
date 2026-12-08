// NSTableCellView.m - the view a view-based table puts in each cell, and the view behind each row
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSTableCellView.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSBezierPath.h>
#import <AppKit/NSTextField.h>
#import <AppKit/NSImageView.h>
#import <Foundation/NSArray.h>

@implementation NSTableCellView
@synthesize objectValue = _objectValue, textField = _textField, imageView = _imageView, backgroundStyle = _backgroundStyle,
            rowSizeStyle = _rowSizeStyle, draggingImageComponents = _draggingImageComponents;

- (instancetype)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame]))
        _rowSizeStyle = NSTableViewRowSizeStyleDefault;
    return self;
}

- (void)dealloc
{
    [_objectValue release];
    [_draggingImageComponents release];
    [super dealloc];
}
@end

@implementation NSTableRowView
@synthesize selectionHighlightStyle = _selectionHighlightStyle, emphasized = _emphasized, groupRowStyle = _groupRowStyle,
            selected = _selected, floating = _floating, nextRowSelected = _nextRowSelected,
            previousRowSelected = _previousRowSelected, interiorBackgroundStyle = _interiorBackgroundStyle,
            backgroundColor = _backgroundColor, draggingDestinationFeedbackStyle = _draggingDestinationFeedbackStyle,
            indentationForDropOperation = _indentationForDropOperation, targetForDropOperation = _targetForDropOperation;

- (void)dealloc
{
    [_backgroundColor release];
    [super dealloc];
}

- (NSInteger)numberOfColumns { return [[self subviews] count]; }

- (id)viewAtColumn:(NSInteger)column
{
    NSArray *s = [self subviews];

    return column >= 0 && column < (NSInteger)[s count] ? [s objectAtIndex:column] : nil;
}

- (void)setSelected:(BOOL)selected
{
    _selected = selected;
    [self setNeedsDisplay:YES];
}

- (void)drawBackgroundInRect:(NSRect)dirtyRect
{
    if (_backgroundColor) {
        [_backgroundColor set];
        NSRectFill(dirtyRect);
    }
}

- (void)drawSelectionInRect:(NSRect)dirtyRect
{
    if (_selectionHighlightStyle == NSTableViewSelectionHighlightStyleNone)
        return;
    [(_emphasized ? [NSColor alternateSelectedControlColor] : [NSColor secondarySelectedControlColor]) set];
    NSRectFill(dirtyRect);
}

- (void)drawSeparatorInRect:(NSRect)dirtyRect
{
    [[NSColor gridColor] set];
    NSRectFill(NSMakeRect(dirtyRect.origin.x, NSMaxY(dirtyRect) - 1, dirtyRect.size.width, 1));
}

- (void)drawDraggingDestinationFeedbackInRect:(NSRect)dirtyRect
{
    if (_draggingDestinationFeedbackStyle == NSTableViewDraggingDestinationFeedbackStyleNone || !_targetForDropOperation)
        return;
    [[NSColor alternateSelectedControlColor] set];
    NSFrameRectWithWidth(NSInsetRect([self bounds], 1, 1), 2);
}

- (void)drawRect:(NSRect)dirtyRect
{
    [self drawBackgroundInRect:dirtyRect];
    if (_selected)
        [self drawSelectionInRect:dirtyRect];
    [self drawDraggingDestinationFeedbackInRect:dirtyRect];
}
@end
