// NSGridView.m - views in rows and columns, sized and placed without a constraint solver
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Each column is as wide as its widest cell content and each row as tall as its tallest, unless a width or height is
// set. Cells place their content by the placement of the cell, else its row, column, then the grid. Merged cells
// are not supported: mergeCells... leaves the cells as they are.
#import <AppKit/NSGridView.h>
#import <AppKit/NSControl.h>
#import <AppKit/NSStackView.h>
#import <Foundation/NSArray.h>
#import <Foundation/NSNull.h>

const CGFloat NSGridViewSizeForContent = -1;

@interface NSGridCell (PDPrivate)
- (void)_setRow:(NSGridRow *)row column:(NSGridColumn *)column;
@end
@interface NSGridRow (PDPrivate)
- (NSMutableArray *)_cells;
@end
@interface NSGridColumn (PDPrivate)
- (NSMutableArray *)_cells;
@end

@implementation NSGridCell
@synthesize contentView = _contentView, row = _row, column = _column, xPlacement = _xPlacement, yPlacement = _yPlacement,
            rowAlignment = _rowAlignment, customPlacementConstraints = _customPlacementConstraints;

+ (NSView *)emptyContentView
{
    static NSView *v;
    if (v == nil)
        v = [[NSView alloc] initWithFrame:NSZeroRect];
    return v;
}

- (instancetype)initWithCoder:(NSCoder *)coder { (void)coder; return [self init]; }
- (void)encodeWithCoder:(NSCoder *)coder { (void)coder; }

- (void)dealloc
{
    [_contentView release];
    [_customPlacementConstraints release];
    [super dealloc];
}
@end

@implementation NSGridRow
@synthesize gridView = _gridView, yPlacement = _yPlacement, rowAlignment = _rowAlignment, height = _height, topPadding = _topPadding,
            bottomPadding = _bottomPadding, hidden = _hidden;
- (instancetype)init
{
    if ((self = [super init])) {
        _cells = [[NSMutableArray alloc] init];
        _height = NSGridViewSizeForContent;
    }
    return self;
}
- (instancetype)initWithCoder:(NSCoder *)coder { (void)coder; return [self init]; }
- (void)encodeWithCoder:(NSCoder *)coder { (void)coder; }
- (void)dealloc { [_cells release]; [super dealloc]; }
- (NSInteger)numberOfCells { return [_cells count]; }
- (NSGridCell *)cellAtIndex:(NSInteger)index { return [_cells objectAtIndex:index]; }
- (void)mergeCellsInRange:(NSRange)range { }
@end

@implementation NSGridRow (PDPrivate)
- (NSMutableArray *)_cells { return _cells; }
@end

@implementation NSGridColumn
@synthesize gridView = _gridView, xPlacement = _xPlacement, width = _width, leadingPadding = _leadingPadding,
            trailingPadding = _trailingPadding, hidden = _hidden;
- (instancetype)init
{
    if ((self = [super init])) {
        _cells = [[NSMutableArray alloc] init];
        _width = NSGridViewSizeForContent;
    }
    return self;
}
- (instancetype)initWithCoder:(NSCoder *)coder { (void)coder; return [self init]; }
- (void)encodeWithCoder:(NSCoder *)coder { (void)coder; }
- (void)dealloc { [_cells release]; [super dealloc]; }
- (NSInteger)numberOfCells { return [_cells count]; }
- (NSGridCell *)cellAtIndex:(NSInteger)index { return [_cells objectAtIndex:index]; }
- (void)mergeCellsInRange:(NSRange)range { }
@end

@implementation NSGridColumn (PDPrivate)
- (NSMutableArray *)_cells { return _cells; }
@end

@implementation NSGridCell (PDPrivate)
- (void)_setRow:(NSGridRow *)row column:(NSGridColumn *)column { _row = row; _column = column; }
@end

// the size a view wants: a grid or stack knows it, a control is asked to fit its content, anything else keeps its frame
static NSSize naturalSize(NSView *v)
{
    if ([v isKindOfClass:[NSGridView class]])
        return [(NSGridView *)v fittingSize];
    if ([v isKindOfClass:[NSStackView class]])
        return [(NSStackView *)v fittingSize];
    if ([v isKindOfClass:[NSControl class]] && [v respondsToSelector:@selector(sizeToFit)]) {
        NSRect old = [v frame];
        NSSize s;

        [(NSControl *)v sizeToFit];
        s = [v frame].size;
        [v setFrame:old];
        return s;
    }
    return [v frame].size;
}

@implementation NSGridView
@synthesize xPlacement = _xPlacement, yPlacement = _yPlacement, rowAlignment = _rowAlignment, rowSpacing = _rowSpacing,
            columnSpacing = _columnSpacing;

- (instancetype)initWithCoder:(NSCoder *)coder
{
    if ((self = [super initWithCoder:coder])) {
        _rows = [[NSMutableArray alloc] init];
        _columns = [[NSMutableArray alloc] init];
        _xPlacement = NSGridCellPlacementLeading;
        _yPlacement = NSGridCellPlacementCenter;
    }
    return self;
}

- (instancetype)initWithFrame:(NSRect)frame
{
    if ((self = [super initWithFrame:frame])) {
        _rows = [[NSMutableArray alloc] init];
        _columns = [[NSMutableArray alloc] init];
        _xPlacement = NSGridCellPlacementLeading;
        _yPlacement = NSGridCellPlacementCenter;
        _rowSpacing = _columnSpacing = 6;
    }
    return self;
}

- (void)dealloc { [_rows release]; [_columns release]; [super dealloc]; }
- (BOOL)isFlipped { return YES; }

+ (instancetype)gridViewWithNumberOfColumns:(NSInteger)columnCount rows:(NSInteger)rowCount
{
    NSGridView *g = [[[self alloc] initWithFrame:NSZeroRect] autorelease];

    for (NSInteger r = 0; r < rowCount; r++) {
        NSMutableArray *views = [NSMutableArray array];

        for (NSInteger c = 0; c < columnCount; c++)
            [views addObject:[NSGridCell emptyContentView]];
        [g addRowWithViews:views];
    }
    return g;
}

+ (instancetype)gridViewWithViews:(NSArray *)rows
{
    NSGridView *g = [[[self alloc] initWithFrame:NSZeroRect] autorelease];

    for (NSArray *row in rows)
        [g addRowWithViews:row];
    return g;
}

- (NSInteger)numberOfRows { return [_rows count]; }
- (NSInteger)numberOfColumns { return [_columns count]; }
- (NSGridRow *)rowAtIndex:(NSInteger)index { return [_rows objectAtIndex:index]; }
- (NSInteger)indexOfRow:(NSGridRow *)row { return [_rows indexOfObjectIdenticalTo:row]; }
- (NSGridColumn *)columnAtIndex:(NSInteger)index { return [_columns objectAtIndex:index]; }
- (NSInteger)indexOfColumn:(NSGridColumn *)column { return [_columns indexOfObjectIdenticalTo:column]; }

- (NSGridCell *)cellAtColumnIndex:(NSInteger)columnIndex rowIndex:(NSInteger)rowIndex
{
    return [[self rowAtIndex:rowIndex] cellAtIndex:columnIndex];
}

- (NSGridCell *)cellForView:(NSView *)view
{
    for (NSGridRow *r in _rows) {
        for (NSGridCell *c in [r _cells]) {
            if ([c contentView] == view)
                return c;
        }
    }
    return nil;
}

- (void)_placeContent:(NSView *)v
{
    if (v && v != [NSGridCell emptyContentView] && [v superview] != self)
        [self addSubview:v];
}

- (NSGridCell *)_newCellWithView:(id)v row:(NSGridRow *)row column:(NSGridColumn *)column
{
    NSGridCell *c = [[[NSGridCell alloc] init] autorelease];
    NSView *view = [v isKindOfClass:[NSNull class]] ? [NSGridCell emptyContentView] : v;

    [c setContentView:view];
    [c _setRow:row column:column];
    [self _placeContent:view];
    return c;
}

- (void)_ensureColumns:(NSInteger)n
{
    while ((NSInteger)[_columns count] < n) {
        NSGridColumn *col = [[[NSGridColumn alloc] init] autorelease];

        col->_gridView = self;
        [_columns addObject:col];
        for (NSGridRow *r in _rows) {
            NSGridCell *c = [self _newCellWithView:[NSGridCell emptyContentView] row:r column:col];

            [[r _cells] addObject:c];
            [[col _cells] addObject:c];
        }
    }
}

- (NSGridRow *)insertRowAtIndex:(NSInteger)index withViews:(NSArray *)views
{
    NSGridRow *row = [[[NSGridRow alloc] init] autorelease];
    NSInteger i = 0;

    row->_gridView = self;
    [self _ensureColumns:[views count]];
    if (index < 0 || index > (NSInteger)[_rows count])
        index = [_rows count];
    [_rows insertObject:row atIndex:index];
    for (NSGridColumn *col in _columns) {
        id v = i < (NSInteger)[views count] ? [views objectAtIndex:i] : [NSGridCell emptyContentView];
        NSGridCell *c = [self _newCellWithView:v row:row column:col];

        [[row _cells] addObject:c];
        [[col _cells] insertObject:c atIndex:index];
        i++;
    }
    [self setNeedsLayout:YES];
    return row;
}

- (NSGridRow *)addRowWithViews:(NSArray *)views { return [self insertRowAtIndex:[_rows count] withViews:views]; }

- (void)removeRowAtIndex:(NSInteger)index
{
    NSGridRow *row = [_rows objectAtIndex:index];

    for (NSGridCell *c in [row _cells]) {
        NSView *v = [c contentView];

        if (v != [NSGridCell emptyContentView])
            [v removeFromSuperview];
        [[[c column] _cells] removeObjectIdenticalTo:c];
    }
    [_rows removeObjectAtIndex:index];
    [self setNeedsLayout:YES];
}

- (void)moveRowAtIndex:(NSInteger)from toIndex:(NSInteger)to
{
    NSGridRow *r = [[[_rows objectAtIndex:from] retain] autorelease];

    [_rows removeObjectAtIndex:from];
    [_rows insertObject:r atIndex:to];
    for (NSGridColumn *col in _columns) {
        NSGridCell *c = [[[col _cells] objectAtIndex:from] retain];

        [[col _cells] removeObjectAtIndex:from];
        [[col _cells] insertObject:c atIndex:to];
        [c release];
    }
    [self setNeedsLayout:YES];
}

- (NSGridColumn *)insertColumnAtIndex:(NSInteger)index withViews:(NSArray *)views
{
    NSGridColumn *col = [[[NSGridColumn alloc] init] autorelease];
    NSInteger i = 0;

    col->_gridView = self;
    if (index < 0 || index > (NSInteger)[_columns count])
        index = [_columns count];
    [_columns insertObject:col atIndex:index];
    for (NSGridRow *r in _rows) {
        id v = i < (NSInteger)[views count] ? [views objectAtIndex:i] : [NSGridCell emptyContentView];
        NSGridCell *c = [self _newCellWithView:v row:r column:col];

        [[r _cells] insertObject:c atIndex:index];
        [[col _cells] addObject:c];
        i++;
    }
    [self setNeedsLayout:YES];
    return col;
}

- (NSGridColumn *)addColumnWithViews:(NSArray *)views { return [self insertColumnAtIndex:[_columns count] withViews:views]; }

- (void)removeColumnAtIndex:(NSInteger)index
{
    NSGridColumn *col = [_columns objectAtIndex:index];

    for (NSGridCell *c in [col _cells]) {
        NSView *v = [c contentView];

        if (v != [NSGridCell emptyContentView])
            [v removeFromSuperview];
        [[[c row] _cells] removeObjectIdenticalTo:c];
    }
    [_columns removeObjectAtIndex:index];
    [self setNeedsLayout:YES];
}

- (void)moveColumnAtIndex:(NSInteger)from toIndex:(NSInteger)to
{
    NSGridColumn *col = [[[_columns objectAtIndex:from] retain] autorelease];

    [_columns removeObjectAtIndex:from];
    [_columns insertObject:col atIndex:to];
    for (NSGridRow *r in _rows) {
        NSGridCell *c = [[[r _cells] objectAtIndex:from] retain];

        [[r _cells] removeObjectAtIndex:from];
        [[r _cells] insertObject:c atIndex:to];
        [c release];
    }
    [self setNeedsLayout:YES];
}

- (void)mergeCellsInHorizontalRange:(NSRange)hRange verticalRange:(NSRange)vRange { }

// the content's size as the grid asks for it: column widths and row heights
- (void)_measure:(CGFloat *)widths heights:(CGFloat *)heights
{
    NSInteger ci = 0, ri = 0;

    for (NSGridColumn *col in _columns) {
        CGFloat w = [col width] >= 0 ? [col width] : 0;

        if ([col width] < 0) {
            for (NSGridCell *c in [col _cells])
                w = MAX(w, naturalSize([c contentView]).width);
        }
        widths[ci++] = [col isHidden] ? 0 : w + [col leadingPadding] + [col trailingPadding];
    }
    for (NSGridRow *row in _rows) {
        CGFloat h = [row height] >= 0 ? [row height] : 0;

        if ([row height] < 0) {
            for (NSGridCell *c in [row _cells])
                h = MAX(h, naturalSize([c contentView]).height);
        }
        heights[ri++] = [row isHidden] ? 0 : h + [row topPadding] + [row bottomPadding];
    }
}

- (NSSize)fittingSize
{
    NSInteger nc = [_columns count], nr = [_rows count];
    CGFloat widths[nc ? nc : 1], heights[nr ? nr : 1], w = 0, h = 0;

    [self _measure:widths heights:heights];
    for (NSInteger i = 0; i < nc; i++)
        w += widths[i] + (i ? _columnSpacing : 0);
    for (NSInteger i = 0; i < nr; i++)
        h += heights[i] + (i ? _rowSpacing : 0);
    return NSMakeSize(w, h);
}


static NSGridCellPlacement pick(NSGridCellPlacement a, NSGridCellPlacement b, NSGridCellPlacement c, NSGridCellPlacement d)
{
    return a != NSGridCellPlacementInherited ? a : b != NSGridCellPlacementInherited ? b : c != NSGridCellPlacementInherited ? c : d;
}

- (void)layout
{
    NSInteger nc = [_columns count], nr = [_rows count];
    CGFloat widths[nc ? nc : 1], heights[nr ? nr : 1], y = 0;

    [super layout];
    [self _measure:widths heights:heights];
    for (NSInteger r = 0; r < nr; r++) {
        NSGridRow *row = [_rows objectAtIndex:r];
        CGFloat x = 0;

        for (NSInteger c = 0; c < nc; c++) {
            NSGridColumn *col = [_columns objectAtIndex:c];
            NSGridCell *cell = [[row _cells] objectAtIndex:c];
            NSView *v = [cell contentView];

            if (v != [NSGridCell emptyContentView]) {
                BOOL hidden = [row isHidden] || [col isHidden];
                NSRect box = NSMakeRect(x + [col leadingPadding], y + [row topPadding],
                                        widths[c] - [col leadingPadding] - [col trailingPadding],
                                        heights[r] - [row topPadding] - [row bottomPadding]);
                NSSize s = naturalSize(v);
                NSGridCellPlacement xp = pick([cell xPlacement], [col xPlacement], _xPlacement, NSGridCellPlacementLeading);
                NSGridCellPlacement yp = pick([cell yPlacement], [row yPlacement], _yPlacement, NSGridCellPlacementCenter);
                NSRect f = NSMakeRect(box.origin.x, box.origin.y, MIN(s.width, box.size.width), MIN(s.height, box.size.height));

                if (xp == NSGridCellPlacementFill)
                    f.size.width = box.size.width;
                else if (xp == NSGridCellPlacementTrailing)
                    f.origin.x = NSMaxX(box) - f.size.width;
                else if (xp == NSGridCellPlacementCenter)
                    f.origin.x = box.origin.x + (box.size.width - f.size.width) / 2;
                if (yp == NSGridCellPlacementFill)
                    f.size.height = box.size.height;
                else if (yp == NSGridCellPlacementBottom)
                    f.origin.y = NSMaxY(box) - f.size.height;
                else if (yp == NSGridCellPlacementCenter)
                    f.origin.y = box.origin.y + (box.size.height - f.size.height) / 2;
                [v setFrame:f];
                [v setHidden:hidden];
            }
            x += widths[c] + _columnSpacing;
        }
        y += heights[r] + _rowSpacing;
    }
}

- (void)resizeSubviewsWithOldSize:(NSSize)oldSize { [self layout]; }
- (void)setFrameSize:(NSSize)size { [super setFrameSize:size]; [self layout]; }
@end
