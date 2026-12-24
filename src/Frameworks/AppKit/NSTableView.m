/* Copyright (c) 2006-2007 Christopher J. W. Lloyd
                 2009 Markus Hitter <mah@jump-ing.de>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import "NSTableViewPrivate.h"
#import <Foundation/NSUserDefaults.h>
#import <sys/param.h>
#import <objc/runtime.h>
#import <AppKit/AppKit.h>
#import <AppKit/NSTableCornerView.h>
#import <Foundation/NSKeyedArchiver.h>
#import "NSKeyValueBinding/NSMultipleValueBinder.h"
#import "NSKeyValueBinding/NSKVOBinder.h"
#import <AppKit/NSRaise.h>
#import <AppKit/NSInterfaceTheme.h>

NSString * const NSTableViewSelectionIsChangingNotification=@"NSTableViewSelectionIsChangingNotification";
NSString * const NSTableViewSelectionDidChangeNotification=@"NSTableViewSelectionDidChangeNotification";
NSString * const NSTableViewColumnDidMoveNotification=@"NSTableViewColumnDidMoveNotification";
NSString * const NSTableViewColumnDidResizeNotification=@"NSTableViewColumnDidResizeNotification";

const float NSTableViewDefaultRowHeight=16.0f;


@interface NSTableView(NSTableView_notifications)

-(BOOL)delegateShouldSelectTableColumn:(NSTableColumn *)tableColumn ;
-(BOOL)delegateShouldSelectRow:(NSInteger)row;
-(BOOL)delegateShouldEditTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row;
-(BOOL)delegateSelectionShouldChange;
-(void)noteSelectionIsChanging;
-(void)noteSelectionDidChange;
-(void)noteColumnDidResizeWithOldWidth:(CGFloat)oldWidth;
-(BOOL)dataSourceCanSetObjectValue;
-(void)dataSourceSetObjectValue:object forTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row;

@end

@interface NSTableRowView (PDRedraw)
- (void)_redraw;
@end

@interface NSTableView (PDFocus)
- (BOOL)_hasFocus:(NSView *)view;
@end

@implementation NSTableView

-(id)_replacementKeyPathForBinding:(id)binding
{
    if([binding isEqual:@"selectionIndexes"])
        return @"selectedRowIndexes";
   return [super _replacementKeyPathForBinding:binding];
}

+(Class)_binderClassForBinding:(id)binding
{
    if([binding isEqual:@"content"])
       return [_NSTableViewContentBinder class];
    return [_NSKVOBinder class];
}

-(void)_boundValuesChanged
{
    [_tableColumns makeObjectsPerformSelector:@selector(_boundValuesChanged)];
    [self reloadData];
}

-(void)_establishBindingsWithDestinationIfUnbound:(id)destination
{
    // this method is called after table column bindings have been established.
    // if the table view doesn't have any bindings at this point, it needs to have
    // its content, sortDescriptors and selectedIndexes bindings established
    if([[self _allUsedBinders] count]==0)
    {
        [self bind:@"content"  toObject:destination  withKeyPath:@"arrangedObjects" options:nil];
        [self bind:@"sortDescriptors"  toObject:destination  withKeyPath:@"sortDescriptors" options:nil];
        [self bind:@"selectionIndexes"  toObject:destination  withKeyPath:@"selectionIndexes" options:nil];
    }
}


-(void)encodeWithCoder:(NSCoder *)coder {
   NSUnimplementedMethod();
}

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];

   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;
    unsigned              flags=[keyed decodeIntForKey:@"NSTvFlags"];

    _headerView=[[keyed decodeObjectForKey:@"NSHeaderView"] retain];
    [_headerView setTableView:self];
    _cornerView=[[keyed decodeObjectForKey:@"NSCornerView"] retain];
    _tableColumns=[[NSMutableArray alloc] initWithArray:[keyed decodeObjectForKey:@"NSTableColumns"]];
    [_tableColumns makeObjectsPerformSelector:@selector(setTableView:) withObject:self];
    _backgroundColor=[[keyed decodeObjectForKey:@"NSBackgroundColor"] retain];
    _gridColor=[[keyed decodeObjectForKey:@"NSGridColor"] retain];
    _rowHeightsCount=0;
    _rowHeights=NULL;
    _standardRowHeight=[keyed decodeFloatForKey:@"NSRowHeight"];
    _allowsColumnReordering=(flags&0x80000000)?YES:NO;
    _allowsColumnResizing=(flags&0x40000000)?YES:NO;
    _autoresizesAllColumnsToFit=(flags&0x00008000)?YES:NO;
    _allowsMultipleSelection=(flags&0x08000000)?YES:NO;
    _allowsEmptySelection=(flags&0x10000000)?YES:NO;
    _allowsColumnSelection=(flags&0x04000000)?YES:NO;
    _intercellSpacing = NSMakeSize(3.0,2.0);
    if([keyed containsValueForKey:@"NSIntercellSpacingWidth"])
     _intercellSpacing.width=[keyed decodeFloatForKey:@"NSIntercellSpacingWidth"];
    if([keyed containsValueForKey:@"NSIntercellSpacingHeight"])
     _intercellSpacing.height=[keyed decodeFloatForKey:@"NSIntercellSpacingHeight"];
    _selectedRowIndexes = [[NSIndexSet alloc] init];
    _selectedColumns = [[NSMutableArray alloc] init];
    _editedColumn = -1;
    _editedRow = -1;
    _clickedColumn = -1;
    _clickedRow = -1;
    _numberOfRows = -1;
    _draggingRow = -1;
    _views = [PDTableViews new];
    if([keyed containsValueForKey:@"NSTableViewArchivedReusableViewsKey"])
     [_views->nibs addEntriesFromDictionary:[keyed decodeObjectForKey:@"NSTableViewArchivedReusableViewsKey"]];
    if([keyed containsValueForKey:@"NSColumnAutoresizingStyle"])
     _views->columnStyle=[keyed decodeIntForKey:@"NSColumnAutoresizingStyle"];
    if([keyed containsValueForKey:@"NSTableViewDraggingDestinationStyle"])
     _views->feedbackStyle=[keyed decodeIntForKey:@"NSTableViewDraggingDestinationStyle"];
    if([keyed containsValueForKey:@"NSDraggingSourceMaskForLocal"])
     _views->localMask=[keyed decodeIntForKey:@"NSDraggingSourceMaskForLocal"];
    if([keyed containsValueForKey:@"NSDraggingSourceMaskForNonLocal"])
     _views->externalMask=[keyed decodeIntForKey:@"NSDraggingSourceMaskForNonLocal"];

    // row background and grid attributes for OS X >= 10.3
    _alternatingRowBackground=(flags&0x00800000)?YES:NO;
    if ([keyed containsValueForKey:@"NSGridStyleMask"])
       _gridStyleMask=[keyed decodeIntForKey:@"NSGridStyleMask"];
    else
       _gridStyleMask=NSTableViewGridNone;
   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"-[%@ %s] is not implemented for coder %@",[self class], sel_getName(_cmd),coder];
   }
   return self;
}


-initWithFrame:(NSRect)frame {
    [super initWithFrame:frame];
    _rowHeightsCount=0;
    _rowHeights=NULL;
    _standardRowHeight = NSTableViewDefaultRowHeight;
    _intercellSpacing = NSMakeSize(3.0,2.0);
    _selectedRowIndexes = [[NSIndexSet alloc] init];
    _selectedColumns = [[NSMutableArray alloc] init];
    _editedColumn = -1;
    _editedRow = -1;
    _clickedColumn = -1;
    _clickedRow = -1;
    _numberOfRows = -1;
    _draggingRow = -1;
    _views = [PDTableViews new];

    _allowsColumnReordering = YES;
    _allowsColumnResizing = YES;
    _autoresizesAllColumnsToFit = NO; // the default isn't actually given in the spec, but this seems more like default behavior
    _allowsMultipleSelection = NO;
    _allowsEmptySelection = YES;
    _allowsColumnSelection = YES;

    _headerView = [[NSTableHeaderView alloc] initWithFrame:NSMakeRect(0,0,[self bounds].size.width,_standardRowHeight+_intercellSpacing.height)];
    [_headerView setTableView:self];

    _cornerView = [[NSTableCornerView alloc] initWithFrame:NSMakeRect(0,0,_standardRowHeight,_standardRowHeight)];

    _tableColumns = [[NSMutableArray alloc] init];
    _backgroundColor = [[NSColor controlBackgroundColor] retain];
    _gridColor = [[NSColor gridColor] retain];

    // row background and grid attributes for OS X >= 10.3
    _alternatingRowBackground = NO;
    _gridStyleMask = NSTableViewGridNone;

    return self;
}

-(void)dealloc {
   [[NSNotificationCenter defaultCenter] removeObserver:self];
   for(NSTableColumn *column in _tableColumns)
    if([column tableView]==self)
     [column setTableView:nil];
   [_views release];
   _views=nil;
   [_highlightedTableColumn release];
   NSZoneFree(NULL,_rowHeights);
   [_headerView release];
   [_cornerView release];
   [_tableColumns release];
   [_autosaveName release];
   [_backgroundColor release];
   [_gridColor release];
   [_selectedRowIndexes release];
   [_selectedColumns release];
   [_sortDescriptors release];
   [super dealloc];
}

-target {
   return _target;
}

-(SEL)action {
   return _action;
}

-(SEL)doubleAction {
   return _doubleAction;
}

-dataSource {
   return _dataSource;
}

-delegate {
   return _delegate;
}

-(NSView *)headerView {
    return _headerView;
}

-(NSView *)cornerView {
    return [[_cornerView retain] autorelease];
}

-(CGFloat)rowHeight {
    return _standardRowHeight;
}

-(NSSize)intercellSpacing {
    return _intercellSpacing;
}

-(NSColor *)backgroundColor {
   return _backgroundColor;
}

-(NSColor *)gridColor {
   return _gridColor;
}

-(NSString *)autosaveName {
   return _autosaveName;
}

/* Column widths and order, persisted under the autosave name. Keyed the way
 * AppKit names these defaults so a layout written by one run is found by the
 * next. Silently does nothing without a name, which is the documented
 * behaviour rather than an error. */
-(NSString *)_autosaveDefaultsKey {
   if([_autosaveName length]==0)
    return nil;

   return [NSString stringWithFormat:@"NSTableView Columns %@",_autosaveName];
}

-(void)_saveColumnLayout {
   NSString *key=[self _autosaveDefaultsKey];

   if(key==nil || !_autosaveTableColumns)
    return;

   NSMutableDictionary *layout=[NSMutableDictionary dictionary];

   for(NSTableColumn *column in _tableColumns){
    NSString *identifier=[[column identifier] description];

    if([identifier length]==0)
     continue;

    [layout setObject:[NSNumber numberWithDouble:(double)[column width]]
               forKey:identifier];
   }
   [[NSUserDefaults standardUserDefaults] setObject:layout forKey:key];
}

-(void)_restoreColumnLayout {
   NSString *key=[self _autosaveDefaultsKey];

   if(key==nil || !_autosaveTableColumns)
    return;

   NSDictionary *layout=[[NSUserDefaults standardUserDefaults] objectForKey:key];

   if(![layout isKindOfClass:[NSDictionary class]])
    return;

   for(NSTableColumn *column in _tableColumns){
    NSString *identifier=[[column identifier] description];
    NSNumber *width=(identifier!=nil)?[layout objectForKey:identifier]:nil;

    if(width!=nil)
     [column setWidth:(CGFloat)[width doubleValue]];
   }
   [self tile];
   [self setNeedsDisplay:YES];
}

// deprecated in OS X >= 10.3
// use gridStyleMask instead
-(BOOL)drawsGrid {
    return _gridStyleMask != NSTableViewGridNone;
}

-(NSTableViewSelectionHighlightStyle)selectionHighlightStyle {
   return _selectionHighlightStyle;
}

-(BOOL)allowsColumnReordering {
    return _allowsColumnReordering;
}

-(BOOL)allowsColumnResizing {
    return _allowsColumnResizing;
}

-(BOOL)autoresizesAllColumnsToFit {
    return _autoresizesAllColumnsToFit;
}

-(BOOL)allowsMultipleSelection {
    return _allowsMultipleSelection;
}

-(BOOL)allowsEmptySelection {
    return _allowsEmptySelection;
}

-(BOOL)allowsColumnSelection {
    return _allowsColumnSelection;
}

-(BOOL)verticalMotionCanBeginDrag {
    return _verticalMotionCanBeginDrag;
}

-(BOOL)autosaveTableColumns {
   return _autosaveTableColumns;
}

// row background and grid attributes for OS X >= 10.3
-(BOOL)usesAlternatingRowBackgroundColors {
   return _alternatingRowBackground;
}

-(NSUInteger)gridStyleMask {
   return _gridStyleMask;
}

-(NSInteger)numberOfRows {

   if (_numberOfRows < 0) {
    id binding=[self _binderForBinding:@"content"];

    if(binding)
     _numberOfRows=[binding numberOfRows];

    if (_numberOfRows < 0){
     if (_dataSource==nil)
      _numberOfRows=0;
     else {
      if ([_dataSource respondsToSelector:@selector(numberOfRowsInTableView:)]==YES)
       _numberOfRows=[_dataSource numberOfRowsInTableView:self];
      else {
       // Apple AppKit only logs here, so we do the same.
       NSLog(@"data source %@ does not respond to numberOfRowsInTableView:", _dataSource);
       _numberOfRows=0;
      }
   }
    }
   }

   return _numberOfRows;
}

-(NSInteger)numberOfColumns {
    return [_tableColumns count];
}

-(NSArray *)tableColumns {
   return _tableColumns;
}

-(NSInteger)columnWithIdentifier:(id)identifier {
    NSEnumerator *tableColumnEnumerator = [_tableColumns objectEnumerator];
    NSTableColumn *column;

    int idx = 0;
    while ((column = [tableColumnEnumerator nextObject])!=nil) {
        if ([[column identifier] isEqual:identifier])
            return idx;

        idx++;
    }

    return -1;
}

-(NSTableColumn *)tableColumnWithIdentifier:identifier {
    NSEnumerator *tableColumnEnumerator = [_tableColumns objectEnumerator];
    NSTableColumn *column;

    while ((column = [tableColumnEnumerator nextObject])!=nil)
        if ([[column identifier] isEqual:identifier])
            return column;

    return nil;
}

static float rowHeightAtIndex(NSTableView *self,NSInteger index){
   if(index<self->_rowHeightsCount)
    return self->_rowHeights[index];

   return self->_standardRowHeight;
}

// a row with the space around it, a hidden row takes none
static float rowSlotAtIndex(NSTableView *self,NSInteger index){
   if(self->_views!=nil && [self->_views->hidden containsIndex:index])
    return 0;

   return rowHeightAtIndex(self,index)+self->_intercellSpacing.height;
}

-(CGFloat)_slotOfRow:(NSInteger)row {
   return rowSlotAtIndex(self,row);
}

-(NSRect)rectOfRow:(NSInteger)row {
    NSRect rect = _bounds;
    NSInteger i, count;

    if (row < 0 || row >= [self numberOfRows]) {
        return NSZeroRect;
    }

    rect.origin.x = 0.;
    rect.origin.y = 0.;
    for (i = 0; i < row; i++)
        rect.origin.y += rowSlotAtIndex(self,i);

    rect.size.width = 0.;
    count = [_tableColumns count];
    for (i = 0; i < count; i++)
        rect.size.width += [[_tableColumns objectAtIndex:i] _slotWidth];
    rect.size.height = rowSlotAtIndex(self,row);

    return rect;
}

-(NSRect)rectOfColumn:(NSInteger)column {
    NSInteger numberOfRows=[self numberOfRows];
    NSRect rect = _bounds;
    NSInteger i;

    if (column < 0 || column >= [_tableColumns count]) {
        [NSException raise:NSInternalInconsistencyException
                    format:@"rectOfColumn: invalid index %ld (valid {%d, %lu})", column, 0, [_tableColumns count]];
    }

    rect.origin.x = 0.;
    for (i = 0; i < column; i++)
        rect.origin.x += [[_tableColumns objectAtIndex:i] _slotWidth];
    rect.origin.y = 0.;

    rect.size.width = [[_tableColumns objectAtIndex:column] width] + _intercellSpacing.width;
    rect.size.height = 0.;
    for (i = 0; i < numberOfRows; i++)
        rect.size.height += rowSlotAtIndex(self,i);
    rect.size.height = MAX(rect.size.height, [[self superview] bounds].size.height);

    return rect;
}

-(NSRange)rowsInRect:(NSRect)rect {
    NSRange range = NSMakeRange(0, 0);
    NSInteger numberOfRows=[self numberOfRows];
    NSInteger i;
    float height = 0.;

    for (i = 0; i < numberOfRows; i++) {
        if (height + rowSlotAtIndex(self,i) > rect.origin.y)
            break;
        else
            height += rowSlotAtIndex(self,i);
    }
    if (i < numberOfRows) {
        range.location = i;

        for ( ; i < numberOfRows; i++) {
            if (height > rect.origin.y + rect.size.height)
                break;
            else
                height += rowSlotAtIndex(self,i);
        }
        if (i < numberOfRows)
            range.length = i - range.location + 1;
        else
            range.length = numberOfRows - range.location;
    }

    return range; // returns 0,0 if not found, not NSNotFound
}

-(NSRange)columnsInRect:(NSRect)rect {
    NSRange range = NSMakeRange(0, 0);
    NSInteger numberOfColumns=[self numberOfColumns];
    NSInteger i;
    float width = 0.;

    for (i = 0; i < numberOfColumns; i++) {
     width += [[_tableColumns objectAtIndex:i] _slotWidth];

        if (width > rect.origin.x)
            break;

    }
    if (i < numberOfColumns) {
        range.location = i;

        for ( ; i < numberOfColumns; i++) {
            if (width > rect.origin.x + rect.size.width)
                break;

                width += [[_tableColumns objectAtIndex:i] _slotWidth];
        }
        if (i < numberOfColumns)
            range.length = i - range.location + 1;
        else
            range.length = numberOfColumns - range.location;
    }

    return range; // returns 0,0 if not found, not NSNotFound
}

-(NSInteger)rowAtPoint:(NSPoint)point {
    NSInteger row = -1;
    NSRange range;

    range = [self rowsInRect:NSMakeRect(point.x, point.y, 0., 0.)];
    if (range.length != 0)
        row = range.location;

    return row;
}

-(NSInteger)columnAtPoint:(NSPoint)point {
    NSInteger column = -1;
    NSRange range;

    range = [self columnsInRect:NSMakeRect(point.x, point.y, 0., 0.)];
    if (range.length != 0)
        column = range.location;

    return column;
}

-(NSRect)frameOfCellAtColumn:(NSInteger)column row:(NSInteger)row {
   NSRect frame;
   NSInteger i;

   if (column < 0 || column >= [self numberOfColumns] || row < 0 || row >= [self numberOfRows])
    return NSZeroRect;

   if([self _usesViews]){
    frame=[self _viewFrameOfColumn:column row:row];
    frame.origin.y+=NSMinY([self rectOfRow:row]);
    return frame;
   }

   frame.origin.x = 0.;
   for (i = 0; i < column; i++)
    frame.origin.x += [[_tableColumns objectAtIndex:i] _slotWidth];

   frame.origin.y = 0.;
   for (i = 0; i < row; i++)
    frame.origin.y += rowSlotAtIndex(self,i);

   frame.size.width = [[_tableColumns objectAtIndex:column] width] + _intercellSpacing.width;
   frame.size.height = rowSlotAtIndex(self,row);

   return frame;
}

-(void)setTarget:target {
   _target=target;
}

-(void)setAction:(SEL)action {
   _action=action;
}

-(void)setDoubleAction:(SEL)action {
   _doubleAction=action;
}

-(void)setDataSource:dataSource {
   _dataSource=dataSource;
   [self _dropRowViews];
   [self tile]; // documented
}

-(void)setDelegate:delegate {
    struct {
        NSString *name;
        SEL selector;
    } notes [] = {
      { NSTableViewSelectionDidChangeNotification, @selector(tableViewSelectionDidChange:) },
      { NSTableViewColumnDidMoveNotification, @selector(tableViewColumnDidMove:) },
      { NSTableViewColumnDidResizeNotification, @selector(tableViewColumnDidResize:) },
      { NSTableViewSelectionIsChangingNotification, @selector(tableViewSelectionIsChanging:) },
      { nil, NULL }
    };
    int i;

    if (_delegate != nil)
        for (i = 0; notes[i].name != nil; ++i)
            [[NSNotificationCenter defaultCenter] removeObserver:_delegate name:notes[i].name object:self];

    _delegate=delegate;
    // the old delegate must not hear about the views it did not make
    [self _dropRowViews];
    [self _viewsChanged];

    for (i = 0; notes[i].name != nil; ++i)
        if ([_delegate respondsToSelector:notes[i].selector])
            [[NSNotificationCenter defaultCenter] addObserver:_delegate
                                                     selector:notes[i].selector
                                                         name:notes[i].name
                                                       object:self];
}

-(void)setHeaderView:(NSTableHeaderView *)headerView {
    [headerView retain];
    [_headerView release];
    _headerView = headerView;
    [_headerView setTableView:self];
    [[self enclosingScrollView] tile];
}

-(void)setCornerView:(NSView *)view {
    [view retain];
    [_cornerView release];
    _cornerView = view;
    [[self enclosingScrollView] tile];
}

-(void)setRowHeight:(CGFloat)height {
    NSInteger numberOfRows=[self numberOfRows];
    NSInteger i;

    if (height > 0.)
        _standardRowHeight = height;
    else
        // Cocoa doesn't even NSLog() here, instead the table isn't drawn.
        _standardRowHeight = 0.;

    for (i = 0; i < _rowHeightsCount; i++)
        _rowHeights[i] = _standardRowHeight;

    [self tile];
}

-(void)setIntercellSpacing:(NSSize)size {
    _intercellSpacing = size;
    [self _sizeToRows];
    [self _viewsChanged];
}

-(void)setBackgroundColor:(NSColor *)color {
   color=[color retain];
   [_backgroundColor release];
   _backgroundColor=color;
   [self _dropRowViews];
   [self setNeedsDisplay:YES];
}

-(void)setGridColor:(NSColor *)color {
   color=[color retain];
   [_gridColor release];
   _gridColor=color;
}

/* These four raised until now, so an application doing the ordinary thing -
 * naming a table so its column layout persists - threw during setup. */
-(void)setAutosaveName:(NSString *)name {
   if(name==_autosaveName)
    return;

   [_autosaveName release];
   _autosaveName=[name copy];

   if(_autosaveTableColumns)
    [self _restoreColumnLayout];
}

// deprecated in OS X >= 10.3
// use setGridStyleMask instead
-(void)setDrawsGrid:(BOOL)flag {
    if (flag)
       _gridStyleMask = NSTableViewSolidVerticalGridLineMask | NSTableViewSolidHorizontalGridLineMask;
    else
       _gridStyleMask = NSTableViewGridNone;
}

-(void)setAllowsColumnReordering:(BOOL)flag {
    _allowsColumnReordering = flag;
}

-(void)setAllowsColumnResizing:(BOOL)flag {
    _allowsColumnResizing = flag;
}

-(void)setAutoresizesAllColumnsToFit:(BOOL)flag {
    _autoresizesAllColumnsToFit = flag;
    _views->columnStyle = flag ? NSTableViewUniformColumnAutoresizingStyle : NSTableViewLastColumnOnlyAutoresizingStyle;
}

-(void)setAllowsMultipleSelection:(BOOL)flag {
    _allowsMultipleSelection = flag;
}

-(void)setAllowsEmptySelection:(BOOL)flag {
    _allowsEmptySelection = flag;
}

-(void)setAllowsColumnSelection:(BOOL)flag {
    _allowsColumnSelection = flag;
}

-(void)setVerticalMotionCanBeginDrag:(BOOL)flag {
    _verticalMotionCanBeginDrag = flag;
}

-(void)setAutosaveTableColumns:(BOOL)flag {
   if(_autosaveTableColumns==flag)
    return;

   _autosaveTableColumns=flag;

   if(flag)
    [self _restoreColumnLayout];
}

// row background and grid attributes for OS X >= 10.3
-(void)setUsesAlternatingRowBackgroundColors:(BOOL)flag {
   _alternatingRowBackground = flag;
   [self _dropRowViews];
   [self setNeedsDisplay:YES];
}

-(void)setGridStyleMask:(NSUInteger)gridStyle {
   _gridStyleMask = gridStyle;
   [self setNeedsDisplay:YES];
   [_views->rows makeObjectsPerformSelector:@selector(_redraw)];
}

-(void)setSelectionHighlightStyle:(NSTableViewSelectionHighlightStyle)value {
   _selectionHighlightStyle=value;
   if(value==NSTableViewSelectionHighlightStyleSourceList)
    [self setDraggingDestinationFeedbackStyle:NSTableViewDraggingDestinationFeedbackStyleSourceList]; // documented
   for(NSTableRowView *view in _views->rows)
    [view setSelectionHighlightStyle:value];
   [self setNeedsDisplay:YES];
}

// the appkit dox are pretty vague on these two. should they trigger a redraw or reloadData?
// also.. i wonder if remove should use an isEqual method in NSTableColumn, or removeObjectIdenticalTo...
-(void)addTableColumn:(NSTableColumn *)column {
    [_tableColumns addObject:column];
    [column setTableView:self];
    [self reloadData];
    [_headerView setNeedsDisplay:YES];
}

-(void)removeTableColumn:(NSTableColumn *)column {
    [column setTableView:nil];
    [_tableColumns removeObject:column];
    [self reloadData];
    [_headerView setNeedsDisplay:YES];
}

-(void)moveColumn:(NSInteger)columnIndex toColumn:(NSInteger)newIndex {
    NSInteger count=(NSInteger)[_tableColumns count];

    if(columnIndex<0 || columnIndex>=count || newIndex<0 || newIndex>=count)
     return;
    if(columnIndex==newIndex)
     return;

    NSTableColumn *column=[[_tableColumns objectAtIndex:columnIndex] retain];

    [_tableColumns removeObjectAtIndex:columnIndex];
    [_tableColumns insertObject:column atIndex:newIndex];
    [column release];

    [[NSNotificationCenter defaultCenter]
       postNotificationName:NSTableViewColumnDidMoveNotification
                     object:self
                   userInfo:[NSDictionary dictionaryWithObjectsAndKeys:
                             [NSNumber numberWithInteger:columnIndex],@"NSOldColumn",
                             [NSNumber numberWithInteger:newIndex],@"NSNewColumn",nil]];

    [self _saveColumnLayout];
    [self _dropRowViews];
    [self tile];
    [self setNeedsDisplay:YES];
}

-(NSInteger)editedRow {
    return _editedRow;
}

-(NSInteger)editedColumn {
    return _editedColumn;
}

-(id)dataSourceObjectValueForTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row {

    if (_dataSource!=nil &&
        [_dataSource
respondsToSelector:@selector(tableView:objectValueForTableColumn:row:)]==YES)
        return [_dataSource tableView:self objectValueForTableColumn:tableColumn row:row];

    id binder = [tableColumn _binderForBinding:@"value"];
    id vals = [[binder destination] valueForKeyPath:[binder valueForKey:@"keyPath"]];
    if (vals != nil){
        return [vals objectAtIndex:row];
    }
    // Apple AppKit only logs here, so we do the same.
    NSLog(@"data source %@ does not respond to tableView:objectValueForTableColumn:row:",
_dataSource);
    return nil;
}


-(NSRect)_adjustedFrame:(NSRect)frame forCell:(NSCell *)dataCell {
   frame.origin.x    += _intercellSpacing.width - 1.;
   frame.origin.y    += _intercellSpacing.height;
   frame.size.width  -= _intercellSpacing.width;
   frame.size.height -= _intercellSpacing.height;
   if ([dataCell isKindOfClass:[NSTextFieldCell class]])
      frame.size.height--;
   else {
      frame.origin.x--;
      frame.origin.y--;
   }
   if (frame.origin.x < 0.) frame.origin.x = 0.;
   if (frame.origin.y < 0.) frame.origin.y = 0.;
   if (frame.size.width < 0.) frame.size.width = 0.;
   if (frame.size.height < 0.) frame.size.height = 0.;

   return frame;
}

-(void)editColumn:(NSInteger)column row:(NSInteger)row withEvent:(NSEvent *)event select:(BOOL)select {
   if([self _usesViews]){
    [self _editViewAtColumn:column row:row event:event select:select];
    return;
   }
   if (_editingCell)
      [self textDidEndEditing:nil];

   NSCell        *editingCell;
   NSTableColumn *editingColumn = [_tableColumns objectAtIndex:column];
   NSInteger      numberOfRows  = [self numberOfRows];

   // light sanity check; invalid columns caught above in objectAtIndex:
   if (row < 0 || row >= numberOfRows)
      [NSException raise:NSInvalidArgumentException
                  format:@"invalid row in %@", NSStringFromSelector(_cmd)];

   if (![editingColumn isEditable])
      return;

   if ([self delegateShouldEditTableColumn:editingColumn row:row] == NO)
      return;

   if ([self dataSourceCanSetObjectValue] == NO && [[editingColumn _binderForBinding:@"value" create:NO] allowsEditingForRow:row] == NO)
      [NSException raise:NSInternalInconsistencyException
                  format:@"data source does not respond to tableView:setObjectValue:forTableColumn:row: and binding is read-only"];

   editingCell=[[self preparedCellAtColumn:column row:row] copy];

   [_editingCell release];
   _editingCell = nil;
   _editedColumn = column;
   _editedRow = row;
   _editingFrame = _editingBorder = [self frameOfCellAtColumn:column row:row];
   _editingFrame = [self _adjustedFrame:_editingFrame forCell:editingCell];
   _editingBorder.origin.x--;
   _editingBorder.origin.y--;
   _editingBorder.size.width++;
   _editingBorder.size.height++;
   if ([editingCell isKindOfClass:[NSTextFieldCell class]])
   {
      _editingCell = editingCell;

      [_editingCell setDrawsBackground:YES];
      [_editingCell setBackgroundColor:_backgroundColor];

      NSText *oldEditor = _currentEditor;
      [_currentEditor setDelegate:nil];
      NSText *editor = [[self window] fieldEditor:YES forObject:self];
      _currentEditor = [[_editingCell setUpFieldEditorAttributes: editor] retain];
      [_currentEditor setDelegate:self];
      [oldEditor release];

      if (select == YES)
         [_editingCell selectWithFrame:_editingFrame inView:self editor:_currentEditor delegate:self start:0 length:[[_editingCell stringValue] length]];
      else
         [_editingCell editWithFrame:_editingFrame inView:self editor:_currentEditor delegate:self event:event];

      [self setNeedsDisplay:YES];
   }
   else
      [editingCell release];
}

-(NSInteger)clickedRow {
    return _clickedRow;
}

-(NSInteger)clickedColumn {
    return _clickedColumn;
}

- (NSArray *)sortDescriptors {
    if(!_sortDescriptors)
        _sortDescriptors=[NSArray new];
    return [[_sortDescriptors retain] autorelease];
}

- (void)setSortDescriptors:(NSArray *)value {
    if (_sortDescriptors != value) {
        [_sortDescriptors release];
        _sortDescriptors = [value copy];
    }
}

// a header click that changed the sort order tells the delegate, which re-sorts its data
- (void)_sortDescriptorsChangedByUser:(NSArray *)old {
    // the data source is the documented receiver, some programs only have it in the delegate
    if ([_dataSource respondsToSelector:@selector(tableView:sortDescriptorsDidChange:)])
        [_dataSource tableView:self sortDescriptorsDidChange:old];
    else if ([_delegate respondsToSelector:@selector(tableView:sortDescriptorsDidChange:)])
        [_delegate tableView:self sortDescriptorsDidChange:old];
    [_headerView setNeedsDisplay:YES];
}

- (BOOL)acceptsFirstResponder {
    return YES;
}

// a table has no cell to ask, a click on it takes the keyboard
- (BOOL)needsPanelToBecomeKey {
    return YES;
}

// arrow keys move and extend the selection through moveUp:, moveDown: and their modify forms
- (void)keyDown:(NSEvent *)event {
    [self interpretKeyEvents:[NSArray arrayWithObject:event]];
}

- (NSIndexSet *)selectedRowIndexes {
    return _selectedRowIndexes;
}

// Use this so that KVO/Bindings notifications work automatically
-(void)_setSelectedRowIndexes:(NSIndexSet *)value {
   value=[value copy];
   [_selectedRowIndexes release];
   _selectedRowIndexes = value;

   if([_selectedRowIndexes count]==0 && !_allowsEmptySelection){
    [_selectedRowIndexes release];
    _selectedRowIndexes=[[NSIndexSet alloc] initWithIndex:0];
   }

   if ([_selectedRowIndexes count] > 0 && [_selectedColumns count] > 0) {
    // selecting a row deselects the previously selected column
    [_selectedColumns removeAllObjects];
    [self setNeedsDisplay:YES];
    [_headerView setNeedsDisplay:YES];
   }

    [self _updateRowStates];
    [self noteSelectionDidChange];
}

// That's the setter for _selectedRowIndexes.
- (void)selectRowIndexes:(NSIndexSet *)indexes byExtendingSelection:(BOOL)extend {
        unsigned index;
   NSIndexSet * newIndexes;
   NSInteger i, last, try;
   BOOL changed = NO;

   // Mac OS X doesn't raise an exception if one of the indices
   // is out of range. Instead, the selection is left untouched.
   if ([indexes firstIndex] != NSNotFound &&
       ([indexes firstIndex] < 0 || [indexes lastIndex] >= [self numberOfRows]))
    return;

   // Selecting a row deselects all columns.
   if ([_selectedColumns count]) {
    [_selectedColumns removeAllObjects];
    [self setNeedsDisplay:YES];
    [_headerView setNeedsDisplay:YES];
    changed = YES;
   }

   if (extend) {
    NSMutableIndexSet * mutableIndexes = [[NSMutableIndexSet alloc] initWithIndexSet:_selectedRowIndexes];
    [mutableIndexes addIndexes:indexes];
    newIndexes = [[[NSIndexSet alloc] initWithIndexSet:mutableIndexes] autorelease];
    [mutableIndexes release];
   } else
    newIndexes = indexes;

   // Find the changed rows and mark them for redraw.
   i = [_selectedRowIndexes firstIndex];
   if (i == NSNotFound)
    i = [newIndexes firstIndex];
   else {
    try = [newIndexes firstIndex];
    if (try != NSNotFound && try < i)
     i = try;
   }
   last = [_selectedRowIndexes lastIndex];
   if (last == NSNotFound)
    last = [newIndexes lastIndex];
   else {
    try = [newIndexes lastIndex];
   if (try != NSNotFound && try > last)
    last = try;
   }
   if (i != NSNotFound) // If i is valid, last is valid as well.
    for ( ; i <= last; i++)
     if ([_selectedRowIndexes containsIndex:i] != [newIndexes containsIndex:i]) {
      if (_editedRow == i && _editingCell != nil)
       [self textDidEndEditing:nil];

      [self setNeedsDisplay:YES];
      changed = YES;
      // NSLog(@"NSTableView row %d for redraw.", i);
     }

   if(changed)
    [self _setSelectedRowIndexes:newIndexes];
}

-(NSInteger)selectedRow {
   NSInteger row = [_selectedRowIndexes firstIndex];

   if (row == NSNotFound)
    return -1;

   return row;
}

-(NSInteger)selectedColumn {
    if([_selectedColumns count]==0)
     return -1;

    return [_tableColumns indexOfObject:[_selectedColumns objectAtIndex:0]];
}

-(NSInteger)numberOfSelectedRows {
    return [_selectedRowIndexes count];
}

-(NSInteger)numberOfSelectedColumns {
    return [_selectedColumns count];
}

-(BOOL)isRowSelected:(NSInteger)row {
    return [_selectedRowIndexes containsIndex:row];
}

-(BOOL)isColumnSelected:(NSInteger)col {
    return [_selectedColumns containsObject:[_tableColumns objectAtIndex:col]];
}

-(NSEnumerator *)selectedColumnEnumerator {
    return [_selectedColumns objectEnumerator];
}

-(NSIndexSet *)selectedColumnIndexes {
   NSMutableIndexSet *result=[NSMutableIndexSet indexSet];
   NSInteger i,count=[_selectedColumns count];

   for(i=0;i<count;i++){
    NSUInteger index=[_tableColumns indexOfObjectIdenticalTo:[_selectedColumns objectAtIndex:i]];
    [result addIndex:index];
   }

   return result;
}

// Deprecated in Mac OS X 10.3.
-(NSEnumerator *)selectedRowEnumerator {
   NSMutableArray *rows=[NSMutableArray array];
   NSUInteger i,count=[_selectedRowIndexes count];
   NSUInteger buffer[count];

   [_selectedRowIndexes getIndexes:buffer maxCount:count inIndexRange:NULL];
   for(i=0;i<count;i++)
    [rows addObject:[NSNumber numberWithInteger:buffer[i]]];

   return [rows objectEnumerator];
}

// Deprecated in Mac OS X 10.3.
-(void)selectRow:(NSInteger)row byExtendingSelection:(BOOL)extend  {

   if (extend) {
    NSUInteger startRow=[self selectedRow], endRow=row;
    if (startRow>endRow) {
     endRow=startRow;
     startRow=row;
    }
    [self selectRowIndexes:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(startRow, endRow-startRow+1)] byExtendingSelection:NO];
   } else
    [self selectRowIndexes:[NSIndexSet indexSetWithIndex:row] byExtendingSelection:NO];
}

-(void)selectColumn:(NSInteger)column byExtendingSelection:(BOOL)extend {
    NSTableColumn *tableColumn = [_tableColumns objectAtIndex:column];

    // selecting a column deselects all rows
    [self selectRowIndexes:[NSIndexSet indexSet] byExtendingSelection:NO];

    if (extend == NO)
        [_selectedColumns removeAllObjects];

    if ([_selectedColumns containsObject:tableColumn] == NO) {
        if ([self delegateShouldSelectTableColumn:tableColumn] == YES)
            [_selectedColumns addObject:tableColumn];
    }

    [self noteSelectionDidChange];
    [self setNeedsDisplay:YES];
    [_headerView setNeedsDisplay:YES];
}

-(void)deselectRow:(NSInteger)row {
    NSIndexSet* selectedRowIndexes=[self selectedRowIndexes];

    if ([selectedRowIndexes containsIndex:row]) {
     NSMutableIndexSet *newSelection=[[selectedRowIndexes mutableCopy] autorelease];

     [newSelection removeIndex:row];
     [self selectRowIndexes:newSelection byExtendingSelection:NO];
    }
}

-(void)deselectColumn:(NSInteger)column  {
    if ([_selectedColumns containsObject:[_tableColumns objectAtIndex:column]]) {
        [_selectedColumns removeObject:[_tableColumns objectAtIndex:column]];
        [self setNeedsDisplayInRect:[self rectOfColumn:column]];
        [_headerView setNeedsDisplay:YES];
    }
}

-(void)selectAll:sender {
    if(!_allowsMultipleSelection || ![self delegateSelectionShouldChange])
     return;
    [self selectRowIndexes:[self _allowedSelection:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(0, [self numberOfRows])]] byExtendingSelection:NO];
}

-(void)deselectAll:sender  {
    [self selectRowIndexes:[NSIndexSet indexSet] byExtendingSelection:NO];
    [_selectedColumns removeAllObjects];
}


-(void)scrollRowToVisible:(NSInteger)index {
    [self scrollRectToVisible:[self rectOfRow:index]];
}

-(void)scrollColumnToVisible:(NSInteger)index {
    [self scrollRectToVisible:[self rectOfColumn:index]];
}

// This also resizes the row heights cache size as appropriate.
-(void)noteHeightOfRowsWithIndexesChanged:(NSIndexSet *)indexSet {
   NSInteger numberOfRows=[self numberOfRows];
   BOOL      measured=[self _usesViews] && _views->automatic;

   if([indexSet count]>0 && [indexSet lastIndex]>=numberOfRows)
    [NSException raise:NSInternalInconsistencyException
                format:@"Index set %@ out of range (valid are 0 to %ld).", indexSet, numberOfRows];

   if(numberOfRows!=_rowHeightsCount){
    _rowHeights=realloc(_rowHeights,sizeof(float)*MAX(numberOfRows,1));
    for(NSInteger i=_rowHeightsCount;i<numberOfRows;i++)
     _rowHeights[i]=_standardRowHeight;
    _rowHeightsCount=numberOfRows;
   }

   _views->askingHeights=YES;
   @try {
    for(NSUInteger row=[indexSet firstIndex];row!=NSNotFound;row=[indexSet indexGreaterThanIndex:row]){
     CGFloat height;

     if([self _askHeight:&height row:row])
      _rowHeights[row]=height;
     else if(!measured) // a measured row keeps its height until it is measured again
      _rowHeights[row]=_standardRowHeight;
    }
   }
   @finally {
    _views->askingHeights=NO;
   }
   if(!_views->tiling && !_sizingRows){
    [self _sizeToRows];
    [self _viewsChanged];
   }
}

-(void)_sizeToRows {
    NSSize size = [self frame].size;
    NSSize headerSize = [_headerView frame].size;

    if ([self numberOfRows] > 0)
        size.width = [self rectOfRow:0].size.width;
    if ([[self superview] isKindOfClass:[NSClipView class]] && [self _usesViews])
        size.width = MAX(size.width, [[self superview] bounds].size.width);
    if ([_tableColumns count] > 0)
        size.height = [self rectOfColumn:0].size.height;

    headerSize.width = size.width;

    if (!NSEqualSizes(size, [self frame].size))
        [self setFrameSize:size];
    [_headerView setFrameSize:headerSize];
}

-(void)noteNumberOfRowsChanged {
    _numberOfRows = -1;
    NSInteger numberOfRows = [self numberOfRows];

    // There isn't much point in trying to validate the heights of
    // visible rows only, as the often used -rectOfColumn: needs them all.
    _sizingRows = YES;
    [self noteHeightOfRowsWithIndexesChanged:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(0, numberOfRows)]];
    _sizingRows = NO;
    _views->dirty = YES;

    // if there's any editing going on, we'd better stop it.
    if (_editingCell != nil)
     [self textDidEndEditing:nil];

    [self _sizeToRows];

    NSMutableIndexSet *selection=[[_selectedRowIndexes mutableCopy] autorelease];
    NSInteger count=[selection count];
    NSUInteger indexes[count];
    [selection getIndexes:indexes maxCount:count inIndexRange:NULL];

    while(--count>=0){
     if(indexes[count]>=numberOfRows)
      [selection removeIndex:indexes[count]];
}

/* Do not change the selection if it didnt change. _setSelectedRowIndexes posts a notification and doing it
   unnecessarily can cause performance and behavior problems. For example, if there is no selection in a newly
   created tableview and you post the notification indirectly with setDataSource:, an application which expects
   a non-empty selection will have problems.

   FIXME: investigate whether _setSelectedRowIndexes: should do this check or not.
  */
    if(![selection isEqualToIndexSet:_selectedRowIndexes])
     [self _setSelectedRowIndexes:selection];
}

-(void)reloadData {
    _views->reload = NO;
    [_views->hidden removeAllIndexes];
    [_views->needHeight removeAllIndexes];
    [self _dropRowViews];
    [self noteNumberOfRowsChanged];
    [self setNeedsDisplay:YES];
    [_headerView setNeedsDisplay:YES];
}

-(void)tile {
    NSRect rect;

    if (_views->columnStyle == NSTableViewLastColumnOnlyAutoresizingStyle)
        [self sizeLastColumnToFit];
    [self noteNumberOfRowsChanged];
    rect=[_headerView frame];
    rect.size.width=[self frame].size.width;
    [_headerView setFrameSize:rect.size];

    [[self enclosingScrollView] setVerticalLineScroll:_standardRowHeight + _intercellSpacing.height];

    [self setNeedsDisplay:YES];
    [_headerView setNeedsDisplay:YES];
}

-(void)sizeLastColumnToFit {
    NSClipView *clipView = (NSClipView *)[self superview];
    NSTableColumn *last = nil;
    CGFloat rest;

    if (![clipView isKindOfClass:[NSClipView class]])
        return;
    for (NSTableColumn *column in _tableColumns)
        if (![column isHidden])
            last = column;
    rest = [clipView bounds].size.width - [self _displayWidthOfColumns];
    if (last != nil && rest != 0)
        [last setWidth:[last width] + rest];

    [self setNeedsDisplay:YES];
}

-(void)drawHighlightedSelectionForColumn:(NSInteger)column row:(NSInteger)row inRect:(NSRect)rect
{
    BOOL active=[[self window] isKeyWindow] && [[self window] firstResponder]==self;

    if(PDThemeDrawPart(@"tableSelection",active ? nil : @"inactive",rect,[self isFlipped],[[self effectiveAppearance] _isDark]))
     return;
    [[NSColor selectedControlColor] setFill];
    NSRectFill(rect);
}

-(void)highlightSelectionInClipRect:(NSRect)rect {
    NSInteger row, column;
    NSInteger numberOfRows=[self numberOfRows];

    for (column = 0; column < [_tableColumns count]; ++column)
        for (row = 0; row < numberOfRows; ++row)
            if ([self isColumnSelected:column] || [self isRowSelected:row])
               if (!(row == _editedRow && column == _editedColumn))
                  [self drawHighlightedSelectionForColumn:column row:row inRect:[self frameOfCellAtColumn:column row:row]];
}

- (NSCell *)preparedCellAtColumn:(NSInteger)columnNumber row:(NSInteger)row {
   NSTableColumn *column = [_tableColumns objectAtIndex:columnNumber];
   NSCell *dataCell = [column dataCellForRow:row];

   [dataCell setControlView:self];
    id value = [self dataSourceObjectValueForTableColumn:column row:row];
    if ([dataCell isKindOfClass: [NSPopUpButtonCell class]]) {
        [(NSPopUpButtonCell *)dataCell selectItemAtIndex: [value intValue]];
    } else {
        [dataCell setObjectValue: value];
    }

   if ([dataCell respondsToSelector:@selector(setTextColor:)]) {
      if ([self isRowSelected:row] || [self isColumnSelected:columnNumber]){
       [(NSTextFieldCell *)dataCell setDrawsBackground:NO]; // so the selection shows properly, dont just set the color so custom background works
         [(NSTextFieldCell *)dataCell setTextColor:[NSColor selectedTextColor]];
      }
      else
         [(NSTextFieldCell *)dataCell setTextColor:[NSColor textColor]];
   }

   [column prepareCell:dataCell inRow:row];

   if([_delegate respondsToSelector:@selector(tableView:willDisplayCell:forTableColumn:row:)])
    [_delegate tableView:self willDisplayCell:dataCell forTableColumn:column row:row];

   return dataCell;
}

- (void)drawRow:(NSInteger)row clipRect:(NSRect)clipRect {
    // draw only visible columns.
    NSRange visibleColumns = [self columnsInRect:clipRect];
    NSInteger drawThisColumn = visibleColumns.location;
    NSInteger numberOfRows=[self numberOfRows];

    if (row < 0 || row >= numberOfRows)
        [NSException raise:NSInvalidArgumentException format:@"invalid row in drawRow:clipRect:"];

   for(;drawThisColumn < NSMaxRange(visibleColumns);drawThisColumn++) {

    if (row == _editedRow && drawThisColumn == _editedColumn  && _editingCell!=nil){
     [_backgroundColor setFill];
     NSRectFill(_editingBorder);
     [_editingCell setControlView:self];
     [_editingCell drawWithFrame:_editingFrame inView:self];
     if ([_editingCell focusRingType] != NSFocusRingTypeNone){
      [[NSColor keyboardFocusIndicatorColor] setStroke];
      NSFrameRectWithWidth(_editingBorder, 2.0);
     }
    }
    else {
          NSCell *dataCell=[self preparedCellAtColumn:drawThisColumn row:row];
          // the cell gets the whole row slot as the outline view does, the inset frame is shorter than the text and draws nothing
          NSRect cellRect = [self frameOfCellAtColumn:drawThisColumn row:row];

          [dataCell drawWithFrame:cellRect inView:self];
       }
    }
}

- (void)drawBackgroundInClipRect:(NSRect)clipRect {
   NSArray *rowColors   = [NSColor controlAlternatingRowBackgroundColors];
   NSInteger      colorCount  = [rowColors count];

   if (colorCount == 0 || !_alternatingRowBackground) {
      [_backgroundColor setFill];
      NSRectFill(clipRect);
   }
   else if (colorCount == 1) {
      [(NSColor *)[rowColors objectAtIndex:0] setFill];
      NSRectFill(clipRect);
   }
   else {
        NSRange rangeOfRows = [self rowsInRect:clipRect];
        NSInteger i;
        NSRect rectToFill = clipRect;
        float heightFilled = 0.;

        for (i = rangeOfRows.location; i < rangeOfRows.location + rangeOfRows.length; i++) {
            rectToFill = [self rectOfRow:i];

            [(NSColor *)[rowColors objectAtIndex:i%colorCount] setFill];
            NSRectFill(rectToFill);
            rectToFill.origin.y += rectToFill.size.height; // This is for beyond the loop.
            heightFilled = rectToFill.origin.y;
        }
        if (_standardRowHeight > 0.) {
            rectToFill.size.height = _standardRowHeight + _intercellSpacing.height;
            while (heightFilled < clipRect.size.height) {
                [(NSColor *)[rowColors objectAtIndex:i%colorCount] setFill];
                NSRectFill(rectToFill);
                heightFilled += rectToFill.size.height;
                rectToFill.origin.y += rectToFill.size.height;
                i++;
            }
        }
    }
}

// That is, draw a line one pixel wide in color gridColor at the
// bottom/right of each row/column, including the last row/column.
// Verified by comparing screen shots on Mac OS X 10.4.10.
- (void)drawGridInClipRect:(NSRect)clipRect {
    NSBezierPath *line = [NSBezierPath bezierPath];
    NSInteger i, n;
    float     x, y;

    [_gridColor setStroke];

    if ((_gridStyleMask & NSTableViewSolidVerticalGridLineMask) == NSTableViewSolidVerticalGridLineMask)
    {
        NSRange rangeOfColumns = [self columnsInRect:clipRect];
        n = rangeOfColumns.location + rangeOfColumns.length;
        for (i = rangeOfColumns.location; i < n; i++)
        {
            NSRect columnRect = [self rectOfColumn:i];
            x = columnRect.origin.x + columnRect.size.width + ((i < n-1) ? -0.5 : 0.5);
            y = clipRect.origin.y;
            [line moveToPoint:NSMakePoint(x, y)];
            [line lineToPoint:NSMakePoint(x, y + clipRect.size.height)];
        }
    }

    if ((_gridStyleMask & NSTableViewSolidHorizontalGridLineMask) == NSTableViewSolidHorizontalGridLineMask)
    {
        NSRange rangeOfRows = [self rowsInRect:clipRect];
        n = rangeOfRows.location + rangeOfRows.length;
        y = -0.5;
        for (i = rangeOfRows.location; i < n; i++)
        {
            NSRect rowRect = [self rectOfRow:i];
            x = clipRect.origin.x;
            y = rowRect.origin.y + rowRect.size.height - 0.5;
            [line moveToPoint:NSMakePoint(x, y)];
            [line lineToPoint:NSMakePoint(x + clipRect.size.width, y)];
        }

        if (_standardRowHeight > 0.0)
        {
            while (y < clipRect.size.height)
            {
                y += _standardRowHeight + _intercellSpacing.height;
                [line moveToPoint:NSMakePoint(clipRect.origin.x, y)];
                [line lineToPoint:NSMakePoint(clipRect.origin.x + clipRect.size.width, y)];
            }
        }
    }

    [line stroke];
}

// can't use rectOfRow because empty tableviews will explode!
-(CGFloat)_displayWidthOfColumns {
    NSInteger i, count = [_tableColumns count];
    float result = 0;

    for (i = 0; i < count; ++i)
        result += [[_tableColumns objectAtIndex:i] _slotWidth];

    return result;
}

// hands out the change of the visible width in the order the style names, each column within its limits
-(void)_resizeColumnsBy:(CGFloat)delta {
    NSInteger count = [_tableColumns count];
    BOOL reverse = _views->columnStyle == NSTableViewReverseSequentialColumnAutoresizingStyle;
    BOOL one = _views->columnStyle == NSTableViewFirstColumnOnlyAutoresizingStyle;

    for (NSInteger i = 0; i < count && delta != 0; i++) {
        NSTableColumn *column = [_tableColumns objectAtIndex:reverse ? count - 1 - i : i];
        CGFloat old = [column width];

        [column setWidth:old + delta];
        delta -= [column width] - old;
        if (one)
            break;
    }
}

-(void)resizeWithOldSuperviewSize:(NSSize)oldSize {
    NSSize size=[self frame].size;

    if(size.width<[[self superview] bounds].size.width){
     size.width=[[self superview] bounds].size.width;
     [self setFrameSize:size];
    }

    switch (_views->columnStyle) {
        case NSTableViewUniformColumnAutoresizingStyle: {
            float delta = [[self enclosingScrollView] contentSize].width - [self _displayWidthOfColumns];
            NSInteger i, count = [_tableColumns count];

            for (i = 0; i < count; ++i) {
                NSTableColumn *column = [_tableColumns objectAtIndex:i];
                [column setWidth:[column width] + floor((delta/count))];
            }
            break;
        }
        case NSTableViewSequentialColumnAutoresizingStyle:
        case NSTableViewReverseSequentialColumnAutoresizingStyle:
        case NSTableViewFirstColumnOnlyAutoresizingStyle:
            [self _resizeColumnsBy:[[self enclosingScrollView] contentSize].width - [self _displayWidthOfColumns]];
            break;
        case NSTableViewNoColumnAutoresizing:
        case NSTableViewLastColumnOnlyAutoresizingStyle: // tile sizes the last one
            break;
    }

   [self tile];
}

// a column got a new width from the program or the header
-(void)_columnWidthChanged {
    if (_views->tiling)
        return;
    _views->dirty = YES;
    [self setNeedsDisplay:YES];
}

-(void)viewWillDraw {
    if (_views->reload)
        [self reloadData];
    [self _tileViews];
    [super viewWillDraw];
}

-(NSView *)hitTest:(NSPoint)point {
    return [self _viewForHit:[super hitTest:point]];
}

-(BOOL)becomeFirstResponder {
    [self _updateRowStatesSoon];
    return [super becomeFirstResponder];
}

-(BOOL)resignFirstResponder {
    [self _updateRowStatesSoon];
    return [super resignFirstResponder];
}

-(void)_keyWindowChanged:(NSNotification *)note {
    [self _updateRowStatesSoon];
}

-(void)viewDidMoveToWindow {
    NSNotificationCenter *center = [NSNotificationCenter defaultCenter];

    [super viewDidMoveToWindow];
    [center removeObserver:self name:NSWindowDidBecomeKeyNotification object:nil];
    [center removeObserver:self name:NSWindowDidResignKeyNotification object:nil];
    if ([self window] != nil) {
        [center addObserver:self selector:@selector(_keyWindowChanged:) name:NSWindowDidBecomeKeyNotification object:[self window]];
        [center addObserver:self selector:@selector(_keyWindowChanged:) name:NSWindowDidResignKeyNotification object:[self window]];
    }
}

// the menu of a table asks for the clicked row
-(NSMenu *)menuForEvent:(NSEvent *)event {
    NSPoint location = [self convertPoint:[event locationInWindow] fromView:nil];

    _clickedRow = [self rowAtPoint:location];
    _clickedColumn = [self columnAtPoint:location];
    return [super menuForEvent:event];
}

-(BOOL)isFlipped {
   return YES;
}


-(BOOL)delegateShouldSelectTableColumn:(NSTableColumn *)tableColumn {
    if ([_delegate respondsToSelector:@selector(tableView:shouldSelectTableColumn:)])
        return [_delegate tableView:self shouldSelectTableColumn:tableColumn];

    return YES;
}

-(BOOL)delegateShouldSelectRow:(NSInteger)row
{
    if ([_delegate respondsToSelector:@selector(tableView:shouldSelectRow:)])
        return [_delegate tableView:self shouldSelectRow:row];

    return YES;
}


-(void)dataSourceSetObjectValue:object forTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row
{
   if([_dataSource respondsToSelector:@selector(tableView:setObjectValue:forTableColumn:row:)])
    [_dataSource tableView:self setObjectValue:object forTableColumn:tableColumn row:row];
}

-(BOOL)abortEditing {
    [super abortEditing];
    [_editingCell release];
    _editingCell = nil;
    [self setNeedsDisplayInRect:NSInsetRect(_editingBorder, -1, -1)];
    _editingFrame = NSMakeRect(-1,-1,-1,-1);
    _editedRow=-1;
    _editedColumn=-1;
    return NO;
}

-(void)textDidEndEditing:(NSNotification *)note {
    NSTableColumn *editedColumn = [_tableColumns objectAtIndex:_editedColumn];
    int textMovement = [[[note userInfo] objectForKey:@"NSTextMovement"] intValue];
    NSInteger numberOfRows=[self numberOfRows];

    [_editingCell endEditing:_currentEditor];

    if (_editedRow >= 0 && _editedRow < numberOfRows)
    {
        if([self dataSourceCanSetObjectValue])
        {
            [self dataSourceSetObjectValue:[_editingCell objectValue] forTableColumn:editedColumn row:_editedRow];
        }
        else
        {
            [[editedColumn _binderForBinding:@"value" create:NO] applyFromCell:_editingCell inRow:_editedRow];
        }
    }

    [self abortEditing];
    [_window makeFirstResponder:nil];

// NSReturnTextMovement has lousy behaviour , fix.
// don't really need any of the text movement stuff, so we ignore it for now
    textMovement= NSIllegalTextMovement ;

    if (textMovement == NSReturnTextMovement) {
        NSInteger nextRow = _editedRow+1;

        if (nextRow >= numberOfRows)
            nextRow = 0;

        [self selectRow:nextRow byExtendingSelection:NO];
        [self editColumn:_editedColumn row:nextRow withEvent:[[self window] currentEvent] select:YES];
    }
    else if (textMovement == NSTabTextMovement) {
        NSInteger nextColumn = _editedColumn;
        NSInteger nextRow = _editedRow;

        do {
         nextColumn++;
         if(nextColumn>=[_tableColumns count]){
          nextColumn=0;
          nextRow++;
          if(nextRow>=numberOfRows)
           nextRow=0;
         }

         if([[_tableColumns objectAtIndex:nextColumn] isEditable])
          break;
        }while(YES);

        [self selectRow:nextRow byExtendingSelection:NO];
        [self editColumn:nextColumn row:nextRow withEvent:[[self window] currentEvent] select:YES];
    }
    else if (textMovement == NSBacktabTextMovement) {
        NSInteger prevColumn = _editedColumn-1;
        NSInteger prevRow = _editedRow;

        if (prevColumn < 0) {
            prevColumn = [_tableColumns count] - 1;
            prevRow -= 1;
            if (prevRow < 0)
                prevRow = numberOfRows - 1;
        }

        [self selectRow:prevRow byExtendingSelection:NO];
        [self editColumn:prevColumn row:prevRow withEvent:[[self window] currentEvent] select:YES];
    }
    else {
        _editedColumn = -1;
        _editedRow = -1;
    }
}

- (BOOL)delegateShouldEditTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row
{
    if ([_delegate respondsToSelector:@selector(tableView:shouldEditTableColumn:row:)])
        return [_delegate tableView:self shouldEditTableColumn:tableColumn row:row];

    return YES;
}

-(void)updateCell:(NSCell *)sender {
    //blank
}

-(void)updateCellInside:(NSCell *)cell {
    //blank
}


-(void)drawRect:(NSRect)clipRect {
   NSRange visibleRows;
   NSInteger drawThisRow, numberOfRows=[self numberOfRows];

   [self drawBackgroundInClipRect:clipRect];

   if (numberOfRows > 0 && ![self _usesViews]) {
      [self highlightSelectionInClipRect:clipRect];

      visibleRows = [self rowsInRect:clipRect];
      if(visibleRows.length > 0){
         drawThisRow = visibleRows.location;

// FIX: Always drawing entire rows is inefficient.
//      Should draw visible cells, only.
         for (; drawThisRow < NSMaxRange(visibleRows) && drawThisRow<numberOfRows; drawThisRow++)
            if (![_views->hidden containsIndex:drawThisRow])
               [self drawRow:drawThisRow clipRect:clipRect];
      }
   }

   if ([self drawsGrid])
      [self drawGridInClipRect:clipRect];

   [self _drawDropTarget];
}

-(BOOL)delegateSelectionShouldChange
{
    if ([_delegate respondsToSelector:@selector(selectionShouldChangeInTableView:)])
        return [_delegate selectionShouldChangeInTableView:self];

    return YES;
}

-(void)noteSelectionIsChanging {
    [[NSNotificationCenter defaultCenter] postNotificationName:NSTableViewSelectionIsChangingNotification
                                                        object:self];
}

-(void)noteSelectionDidChange {
    [[NSNotificationCenter defaultCenter] postNotificationName:NSTableViewSelectionDidChangeNotification
                                                        object:self];
}

-(void)noteColumnDidResizeWithOldWidth:(CGFloat)oldWidth
{
    [[NSNotificationCenter defaultCenter] postNotificationName:NSTableViewColumnDidResizeNotification
            object:self
            userInfo:[NSDictionary dictionaryWithObjectsAndKeys:
                [NSNumber numberWithFloat:oldWidth], @"NSOldWidth", nil]];
}

-(BOOL)dataSourceCanSetObjectValue
{
    return [_dataSource respondsToSelector:@selector(tableView:setObjectValue:forTableColumn:row:)];
}

// the selection a click or a key asks for, without what the delegate refuses
-(void)_userSelects:(NSIndexSet *)rows {
    NSIndexSet *allowed = [self _allowedSelection:rows];

    // a click on a row that cannot be selected changes nothing
    if ([allowed count] == 0 && [rows count] > 0)
        return;
    [self selectRowIndexes:allowed byExtendingSelection:NO];
}

-(void)mouseDown:(NSEvent *)event {
    if ([self isEnabled] && ![self _hasFocus:self] && ![self refusesFirstResponder])
        [[self window] makeFirstResponder:self];

    NSPoint location = [self convertPoint:[event locationInWindow] fromView:nil];
    NSInteger numberOfRows=[self numberOfRows];

    _clickedColumn = [self columnAtPoint:location];
    _clickedRow = [self rowAtPoint:location];

    if (_clickedRow < 0) { // click beyond the end of the table
        if (_editingCell != nil)
            [self textDidEndEditing:nil];
        [self selectRowIndexes:[NSIndexSet indexSet] byExtendingSelection:NO];
        [_selectedColumns removeAllObjects];
        return;
    }

    // right of the last column the row is selected all the same
    NSTableColumn *clickedColumnObject = _clickedColumn < 0 ? nil : [_tableColumns objectAtIndex:_clickedColumn];
    BOOL views = [self _usesViews];
    NSCell *clickedCell = views ? nil : [clickedColumnObject dataCellForRow:_clickedRow];

    [clickedCell setControlView:self];
    if ([clickedCell isKindOfClass:[NSButtonCell class]])
    {
     [clickedCell setObjectValue:[self dataSourceObjectValueForTableColumn:clickedColumnObject row:_clickedRow]];

     if([clickedCell trackMouse:event inRect:[self frameOfCellAtColumn:_clickedColumn row:_clickedRow] ofView:self untilMouseUp:YES]){
       [clickedCell setNextState];
         NSNumber *value = nil;
         if ([clickedCell isKindOfClass: [NSPopUpButtonCell class]]) {
             value = [NSNumber numberWithInteger: [(NSPopUpButtonCell *)clickedCell indexOfSelectedItem]];
         } else {
             value = [NSNumber numberWithInteger:[clickedCell state]];
         }
         [self dataSourceSetObjectValue: value forTableColumn:clickedColumnObject row:_clickedRow];
      [self sendAction:[clickedCell action] to:[clickedCell target]];
     }

     [self setNeedsDisplay:YES];

     return;
    }

    // NSLog(@"click in col %d row %d", _clickedColumn, _clickedRow);
    // single click behavior
    if ([event clickCount] < 2) {
        NSInteger clicked = _clickedRow;
        NSIndexSet *row = [NSIndexSet indexSetWithIndex:clicked];
        BOOL drags = [self _isDragSource] && [self canDragRowsWithIndexes:[self isRowSelected:clicked] ? _selectedRowIndexes : row atPoint:location];
        BOOL extend = ([event modifierFlags] & (NSAlternateKeyMask|NSCommandKeyMask)) != 0, range = ([event modifierFlags] & NSShiftKeyMask) != 0;

        if ([self delegateSelectionShouldChange] == NO) // provide delegate opportunity
            return;

        if (extend) {       // extend/change selection
            if ([self isRowSelected:clicked]) {         // deselect previously selected?
                if ([self allowsEmptySelection] || [self numberOfSelectedRows] > 1) {
                    NSMutableIndexSet *rest = [[_selectedRowIndexes mutableCopy] autorelease];

                    [rest removeIndex:clicked];
                    [self selectRowIndexes:[self _allowedSelection:rest] byExtendingSelection:NO];
                }
            }
            else {
                NSMutableIndexSet *more = [self allowsMultipleSelection] ? [[_selectedRowIndexes mutableCopy] autorelease] : [NSMutableIndexSet indexSet];

                [more addIndex:clicked];
                [self _userSelects:more];
            }
        }
        else if (range && [self allowsMultipleSelection] && [self selectedRow] != -1) {
            NSInteger first = MIN([self selectedRow], clicked), last = MAX([self selectedRow], clicked);

            [self _userSelects:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(first, last - first + 1)]];
        }
        else {                              // normal selection, allow for dragging
            BOOL wasSelected = [self isRowSelected:clicked], up = NO, dragged = NO;
            NSInteger last = clicked;

            // a row out of a larger selection may be the start of a drag of all of it
            if (!(drags && wasSelected && [_selectedRowIndexes count] > 1))
                [self _userSelects:row];
            while (!up && (drags || [self allowsMultipleSelection])) {
                NSEvent *next = [_window nextEventMatchingMask:NSLeftMouseUpMask|NSLeftMouseDraggedMask];
                NSPoint point = [self convertPoint:[next locationInWindow] fromView:nil];
                CGFloat dx = fabs(location.x - point.x), dy = fabs(location.y - point.y);

                if (next == nil || [next type] == NSLeftMouseUp) {
                    up = YES;
                    break;
                }
                if (drags) {
                    // with several rows to select, moving up or down does that unless the table says it drags
                    if (dx > 5 && dx >= dy || dy > 5 && (_verticalMotionCanBeginDrag || ![self allowsMultipleSelection] || wasSelected)) {
                        dragged = [self _dragRows:[self isRowSelected:clicked] ? _selectedRowIndexes : row event:next];
                        if (dragged)
                            break;
                        drags = NO;
                    }
                    if (dx <= 5 && dy <= 5)
                        continue;
                }
                if (![self allowsMultipleSelection])
                    continue;
                [self autoscroll:next];
                NSInteger over = [self rowAtPoint:point];
                if (over < 0 || over == last)
                    continue;
                last = over;
                [self _userSelects:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(MIN(clicked, over), labs(over - clicked) + 1)]];
                [self noteSelectionIsChanging];
            }
            if (dragged)
                return;
            if (last == clicked)
                [self _userSelects:row];
        }

        [self sendAction:[self action] to:[self target]];
    }
    else if ([event clickCount] == 2) {
       // nb this logic was backwards previously

       id binder=[clickedColumnObject _binderForBinding:@"value" create:NO];
       BOOL interpretedAsEdit=NO;
       if (!views && [clickedColumnObject isEditable])
       {
          if ([self dataSourceCanSetObjectValue] ||
              [binder allowsEditingForRow:_clickedRow]) {
             if (_clickedColumn != -1 && _clickedRow != -1) {
                if([self delegateShouldEditTableColumn:[_tableColumns objectAtIndex:_clickedColumn]
                                                   row:_clickedRow]) {
                   interpretedAsEdit=YES;
                   [self editColumn:[self clickedColumn] row:_clickedRow withEvent:event select:YES];
                }
             }
          }
       }
       if(!interpretedAsEdit)
          [self sendAction:[self doubleAction] to:[self target]];
    }
}

-(void)_tightenUpColumn:(NSTableColumn *)column {
    NSInteger i,numberOfRows=[self numberOfRows];
    float minWidth = 0.0, width;

    for (i = 0; i < numberOfRows; ++i) {
        NSCell *dataCell = [column dataCellForRow:i];

        [dataCell setControlView:self];
        [dataCell setObjectValue:[self dataSourceObjectValueForTableColumn:column row:i]];

        width = [[dataCell attributedStringValue] size].width;
        if (width > minWidth)
            minWidth = width;
    }
    width = [[[column headerCell] attributedStringValue] size].width;
    if (width > minWidth)
        minWidth = width;

    [column setMinWidth:minWidth];
}

-(void)sizeToFit {
    NSInteger i, count=[_tableColumns count];

    for (i = 0; i < count; ++i) {
        NSTableColumn *column = [_tableColumns objectAtIndex:i];

        [self _tightenUpColumn:column];
        [column setWidth:[column minWidth]];
    }

    [self tile];
}

-(NSString *)description {
    return [NSString stringWithFormat:@"<%@ %0x08lx tableColumns: %@>",
        [self class], self, _tableColumns];
}

-(void)_moveUp:(BOOL)up extend:(BOOL)extend {
    NSInteger count = [self numberOfRows], step = up ? -1 : 1, from;

    if (count == 0 || ![self delegateSelectionShouldChange])
        return;
    if ([_selectedRowIndexes count] == 0)
        from = up ? count : -1;
    else
        from = up ? [_selectedRowIndexes firstIndex] : [_selectedRowIndexes lastIndex];

    // rows that cannot be selected, such as group rows, are passed over
    for (NSInteger row = from + step; row >= 0 && row < count; row += step) {
        NSMutableIndexSet *wanted = extend && _allowsMultipleSelection ? [[_selectedRowIndexes mutableCopy] autorelease] : [NSMutableIndexSet indexSet];
        NSIndexSet *allowed;

        if ([_views->hidden containsIndex:row])
            continue;
        [wanted addIndex:row];
        allowed = [self _allowedSelection:wanted];
        if (![allowed containsIndex:row])
            continue;
        [self selectRowIndexes:allowed byExtendingSelection:NO];
        [self scrollRowToVisible:row];
        return;
    }
    if (from >= 0 && from < count)
        [self scrollRowToVisible:from];
}

-(void)moveUp:sender {
   [self _moveUp:YES extend:NO];
}

-(void)moveUpAndModifySelection:sender {
   [self _moveUp:YES extend:YES];
}

-(void)moveDown:sender {
   [self _moveUp:NO extend:NO];
}

-(void)moveDownAndModifySelection:sender {
   [self _moveUp:NO extend:YES];
}


/* Records the column a sort indicator would be drawn in; the header view does
 * not draw one yet. */
-(void)setHighlightedTableColumn:(NSTableColumn *)column {
   [column retain];
   [_highlightedTableColumn release];
   _highlightedTableColumn=column;
}

-(NSTableColumn *)highlightedTableColumn {
   return _highlightedTableColumn;
}

@end


@implementation NSTableView (Bindings)


@end

// the style is remembered and not drawn differently: every style looks like the plain table here
@implementation NSTableView (NSTableViewStyle)

static char tableStyleKey;

- (NSTableViewStyle)style {
    return (NSTableViewStyle)[objc_getAssociatedObject(self, &tableStyleKey) integerValue];
}

- (void)setStyle:(NSTableViewStyle)style {
    objc_setAssociatedObject(self, &tableStyleKey, [NSNumber numberWithInteger:style], OBJC_ASSOCIATION_RETAIN);
}

- (NSTableViewStyle)effectiveStyle {
    NSTableViewStyle style = [self style];

    return style == NSTableViewStyleAutomatic ? NSTableViewStyleFullWidth : style;
}

@end
