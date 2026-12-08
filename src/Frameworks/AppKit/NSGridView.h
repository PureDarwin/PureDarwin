// NSGridView.h - views in rows and columns, sized and placed without a constraint solver
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/NSView.h>

@class NSGridRow, NSGridColumn, NSGridCell, NSMutableArray, NSArray;

typedef NS_ENUM(NSInteger, NSGridCellPlacement) {
    NSGridCellPlacementInherited = 0,
    NSGridCellPlacementNone = 1,
    NSGridCellPlacementLeading = 2,
    NSGridCellPlacementTop = 2,
    NSGridCellPlacementTrailing = 3,
    NSGridCellPlacementBottom = 3,
    NSGridCellPlacementCenter = 4,
    NSGridCellPlacementFill = 5,
};

typedef NS_ENUM(NSInteger, NSGridRowAlignment) {
    NSGridRowAlignmentInherited = 0,
    NSGridRowAlignmentNone = 1,
    NSGridRowAlignmentFirstBaseline = 2,
    NSGridRowAlignmentLastBaseline = 3,
};

extern const CGFloat NSGridViewSizeForContent;

@interface NSGridCell : NSObject {
    NSView *_contentView;
    NSGridRow *_row;
    NSGridColumn *_column;
    NSGridCellPlacement _xPlacement, _yPlacement;
    NSGridRowAlignment _rowAlignment;
    NSArray *_customPlacementConstraints;
}
@property(retain) NSView *contentView;
+ (NSView *)emptyContentView;
@property(assign, readonly) NSGridRow *row;
@property(assign, readonly) NSGridColumn *column;
@property NSGridCellPlacement xPlacement;
@property NSGridCellPlacement yPlacement;
@property NSGridRowAlignment rowAlignment;
@property(copy) NSArray *customPlacementConstraints;
@end

@interface NSGridRow : NSObject {
@package
    NSView *_gridView;
    NSMutableArray *_cells;
    BOOL _hidden;
    CGFloat _height, _topPadding, _bottomPadding;
    NSGridCellPlacement _yPlacement;
    NSGridRowAlignment _rowAlignment;
}
@property(assign, readonly) NSView *gridView;
@property(readonly) NSInteger numberOfCells;
- (NSGridCell *)cellAtIndex:(NSInteger)index;
@property NSGridCellPlacement yPlacement;
@property NSGridRowAlignment rowAlignment;
@property CGFloat height;
@property CGFloat topPadding;
@property CGFloat bottomPadding;
@property(getter=isHidden) BOOL hidden;
- (void)mergeCellsInRange:(NSRange)range;
@end

@interface NSGridColumn : NSObject {
@package
    NSView *_gridView;
    NSMutableArray *_cells;
    BOOL _hidden;
    CGFloat _width, _leadingPadding, _trailingPadding;
    NSGridCellPlacement _xPlacement;
}
@property(assign, readonly) NSView *gridView;
@property(readonly) NSInteger numberOfCells;
- (NSGridCell *)cellAtIndex:(NSInteger)index;
@property NSGridCellPlacement xPlacement;
@property CGFloat width;
@property CGFloat leadingPadding;
@property CGFloat trailingPadding;
@property(getter=isHidden) BOOL hidden;
- (void)mergeCellsInRange:(NSRange)range;
@end

@interface NSGridView : NSView {
    NSMutableArray *_rows, *_columns;
    NSGridCellPlacement _xPlacement, _yPlacement;
    NSGridRowAlignment _rowAlignment;
    CGFloat _rowSpacing, _columnSpacing;
}
+ (instancetype)gridViewWithNumberOfColumns:(NSInteger)columnCount rows:(NSInteger)rowCount;
+ (instancetype)gridViewWithViews:(NSArray *)rows;
@property(readonly) NSInteger numberOfRows;
@property(readonly) NSInteger numberOfColumns;
- (NSGridRow *)rowAtIndex:(NSInteger)index;
- (NSInteger)indexOfRow:(NSGridRow *)row;
- (NSGridColumn *)columnAtIndex:(NSInteger)index;
- (NSInteger)indexOfColumn:(NSGridColumn *)column;
- (NSGridCell *)cellAtColumnIndex:(NSInteger)columnIndex rowIndex:(NSInteger)rowIndex;
- (NSGridCell *)cellForView:(NSView *)view;
- (NSGridRow *)addRowWithViews:(NSArray *)views;
- (NSGridRow *)insertRowAtIndex:(NSInteger)index withViews:(NSArray *)views;
- (void)moveRowAtIndex:(NSInteger)fromIndex toIndex:(NSInteger)toIndex;
- (void)removeRowAtIndex:(NSInteger)index;
- (NSGridColumn *)addColumnWithViews:(NSArray *)views;
- (NSGridColumn *)insertColumnAtIndex:(NSInteger)index withViews:(NSArray *)views;
- (void)moveColumnAtIndex:(NSInteger)fromIndex toIndex:(NSInteger)toIndex;
- (void)removeColumnAtIndex:(NSInteger)index;
@property NSGridCellPlacement xPlacement;
@property NSGridCellPlacement yPlacement;
@property NSGridRowAlignment rowAlignment;
@property CGFloat rowSpacing;
@property CGFloat columnSpacing;
- (void)mergeCellsInHorizontalRange:(NSRange)hRange verticalRange:(NSRange)vRange;
@end
