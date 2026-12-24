/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import "NSTableViewPrivate.h"
#import <AppKit/NSButton.h>
#import <sys/param.h>
#import <AppKit/NSOutlineView.h>
#import <AppKit/NSInterfaceStyle.h>
#import <AppKit/NSGraphicsStyle.h>
#import <AppKit/NSImage.h>
#import <AppKit/NSColor.h>
#import <AppKit/NSImageCell.h>
#import <AppKit/NSTextFieldCell.h>
#import <AppKit/NSTableColumn.h>
#import <AppKit/NSStringDrawing.h>
#import <AppKit/NSButtonCell.h>
#import <AppKit/NSGraphicsContextFunctions.h>
#import <Foundation/NSKeyedArchiver.h>
#import <AppKit/NSRaise.h>

NSString * const NSOutlineViewItemWillExpandNotification=@"NSOutlineViewItemWillExpandNotification";
NSString * const NSOutlineViewItemDidExpandNotification=@"NSOutlineViewItemDidExpandNotification";
NSString * const NSOutlineViewItemWillCollapseNotification=@"NSOutlineViewItemWillCollapseNotification";
NSString * const NSOutlineViewItemDidCollapseNotification=@"NSOutlineViewItemDidCollapseNotification";

NSString * const NSOutlineViewColumnDidMoveNotification=@"NSOutlineViewColumnDidMoveNotification";
NSString * const NSOutlineViewColumnDidResizeNotification=@"NSOutlineViewColumnDidResizeNotification";

NSString * const NSOutlineViewSelectionDidChangeNotification=@"NSOutlineViewSelectionDidChangeNotification";
NSString * const NSOutlineViewSelectionIsChangingNotification=@"NSOutlineViewSelectionIsChangingNotification";

// We probably don't want this public, but NSOutlineView needs it, and it would prove invaluable to
// other subclasses of NSTableView.
@interface NSTableView(NSTableView_notifications)

-(BOOL)delegateShouldSelectTableColumn:(NSTableColumn *)tableColumn ;
-(BOOL)delegateShouldSelectRow:(NSInteger)row;
-(BOOL)delegateShouldEditTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row;
-(BOOL)delegateSelectionShouldChange;
-(void)noteSelectionIsChanging;
-(void)noteSelectionDidChange;
-(void)noteColumnDidResizeWithOldWidth:(CGFloat)oldWidth;
-(id)dataSourceObjectValueForTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row;
-(BOOL)dataSourceCanSetObjectValue;
-(void)dataSourceSetObjectValue:(id)object forTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row;

-(void)drawHighlightedSelectionForColumn:(NSInteger)column row:(NSInteger)row inRect:(NSRect)rect;

@end

@interface NSTableView (PDOutlineInternal)
-(void)_setSelectedRowIndexes:(NSIndexSet *)value;
@end

@implementation NSOutlineView

static inline BOOL isItemExpanded(NSOutlineView *self,id item){
   return (BOOL)((unsigned)NSMapGet(self->_itemToExpansionState, item));
}

static inline NSInteger numberOfChildrenOfItemAndReload(NSOutlineView *self,id item,BOOL reload){
   NSInteger result;

   if(!reload)
    result=(int)NSMapGet(self->_itemToNumberOfChildren,item);
   else {
    result=[self->_dataSource outlineView:self numberOfChildrenOfItem:item];

    NSMapInsert(self->_itemToNumberOfChildren,item,(void *)result);
   }

   return result;
}

static inline id childOfItemAtIndex(NSOutlineView *self,id item,int index){
#if 1
   //NSLog(@"%s %d",__FILE__,__LINE__);
   id result=[self->_dataSource outlineView:self child:index ofItem:item];

   //NSLog(@"item %@ child %d = %@",item,index,result);

   return result;
#else // broken
   if(item==nil)
    return [self->_dataSource outlineView:self child:index ofItem:item];
   else {
    int row=(int)NSMapGet(self->_itemToRow,item);

    return (id)NSMapGet(self->_rowToItem,(void *)(row+1+index));
   }
#endif
}

-(void)encodeWithCoder:(NSCoder *)coder {
    NSUnimplementedMethod();
}

-(void)invalidateRowCache {
    _numberOfCachedRows = 0;
}

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];

   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;

    _rowToItem=NSCreateMapTable(NSIntegerMapKeyCallBacks, NSObjectMapValueCallBacks, 0);
    _itemToRow = NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSIntegerMapValueCallBacks, 0);
    _itemToParent=NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSNonOwnedPointerMapValueCallBacks, 0);
    _itemToLevel = NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSIntegerMapValueCallBacks, 0);
    _itemToExpansionState = NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSIntegerMapValueCallBacks, 0);
    _itemToNumberOfChildren = NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSIntegerMapValueCallBacks, 0);

    _markerCell = [[NSButtonCell alloc] initImageCell:nil];
    [_markerCell setBezelStyle:NSDisclosureBezelStyle];

    [self setIndentationPerLevel:_standardRowHeight];   // square it off

    [self setIndentationMarkerFollowsCell:YES];
    [self setAutoresizesOutlineColumn:YES];
    [self setAutosaveExpandedItems:NO];

    _editingCellPadding = 10.0;

    [self invalidateRowCache];

    _outlineTableColumn=[[[self tableColumns] firstObject] retain];
    if([keyed containsValueForKey:@"NSOutlineViewIndentationPerLevelKey"])
     _indentationPerLevel=[keyed decodeFloatForKey:@"NSOutlineViewIndentationPerLevelKey"];
   }
    else {
        [NSException raise:NSInvalidArgumentException format:@"-[%@ %s] is not implemented for coder %@",[self class],sel_getName(_cmd),coder];
    }
    return self;
}

-(id)initWithFrame:(NSRect)frame {
   [super initWithFrame:frame];
    _rowToItem = NSCreateMapTable(NSIntegerMapKeyCallBacks, NSObjectMapValueCallBacks, 0);
    _itemToRow = NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSIntegerMapValueCallBacks, 0);
    _itemToParent=NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSNonOwnedPointerMapValueCallBacks, 0);
    _itemToLevel = NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSIntegerMapValueCallBacks, 0);
    _itemToExpansionState = NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSIntegerMapValueCallBacks, 0);
    _itemToNumberOfChildren = NSCreateMapTable(NSNonOwnedPointerOrNullMapKeyCallBacks, NSIntegerMapValueCallBacks, 0);

    _markerCell = [[NSButtonCell alloc] initImageCell:nil];
    [_markerCell setBezelStyle:NSDisclosureBezelStyle];

    [self setIndentationPerLevel:_standardRowHeight];   // square it off

    [self setIndentationMarkerFollowsCell:YES];
    [self setAutoresizesOutlineColumn:YES];
    [self setAutosaveExpandedItems:NO];

    _editingCellPadding = 10.0;

    [self invalidateRowCache];

    return self;
}

-(void)dealloc {
    NSFreeMapTable(_rowToItem);
    NSFreeMapTable(_itemToRow);
    NSFreeMapTable(_itemToParent);
    NSFreeMapTable(_itemToLevel);
    NSFreeMapTable(_itemToExpansionState);
    NSFreeMapTable(_itemToNumberOfChildren);

    [_markerCell release];
    [_outlineTableColumn release];

    [super dealloc];
}

- (NSTableColumn *)outlineTableColumn
{
    return _outlineTableColumn;
}

-itemAtRow:(NSInteger)row {
    if (row < 0 || row >= [self numberOfRows])
        return nil;
    return (id)NSMapGet(_rowToItem, (void *)row);
}

-(NSInteger)rowForItem:(id)item {
    void *key, *value;

    [self numberOfRows];
    if (item == nil || !NSMapMember(_itemToRow, item, &key, &value))
        return -1;
    return (NSInteger)value;
}

-parentForItem:item {
    return NSMapGet(_itemToParent, item);
}

- (BOOL)isExpandable:(id)item
{
    return [_dataSource outlineView:self isItemExpandable:item];
}

-(NSInteger)levelForItem:(id)item {
    unsigned level = (unsigned)NSMapGet(_itemToLevel, item);
    return level;
}

-(NSInteger)levelForRow:(NSInteger)row {
    return [self levelForItem:[self itemAtRow:row]];
}

- (BOOL)isItemExpanded:(id)item
{
    return isItemExpanded(self,item);
}

-(CGFloat)indentationPerLevel {
    return _indentationPerLevel;
}

- (BOOL)autoresizesOutlineColumn
{
    return _autoresizesOutlineColumn;
}

- (BOOL)indentationMarkerFollowsCell
{
    return _indentationMarkerFollowsCell;
}

-(BOOL)autosaveExpandedItems {
    return _autosaveExpandedItems;
}

- (void)setOutlineTableColumn:(NSTableColumn *)tableColumn
{
    [_outlineTableColumn release];
    _outlineTableColumn = [tableColumn retain];
}

-(void)setIndentationPerLevel:(CGFloat)value {
    _indentationPerLevel = value;
}

- (void)setAutoresizesOutlineColumn:(BOOL)flag
{
    _autoresizesOutlineColumn = flag;
}

- (void)setIndentationMarkerFollowsCell:(BOOL)flag
{
    _indentationMarkerFollowsCell = flag;
}

-(void)setAutosaveExpandedItems:(BOOL)flag {
    _autosaveExpandedItems = flag;
}

// YES when rows changed, a nil item stands for the root and expands what is directly below it
-(BOOL)_delayResizeButExpandItem:(id)item expandChildren:(BOOL)expandChildren {
    BOOL changed = NO;

    if (item != nil) {
        if (![self isExpandable:item])
            return NO;
        if (!isItemExpanded(self, item) &&
            !([_delegate respondsToSelector:@selector(outlineView:shouldExpandItem:)] && [_delegate outlineView:self shouldExpandItem:item] == NO)) {
            NSDictionary *userInfo = [NSDictionary dictionaryWithObjectsAndKeys:item, @"NSObject", nil];

            [[NSNotificationCenter defaultCenter] postNotificationName:NSOutlineViewItemWillExpandNotification object:self userInfo:userInfo];
            NSMapInsert(_itemToExpansionState, item, (void *)YES);
            [self _rebuildRows];
            changed = YES;
            [[NSNotificationCenter defaultCenter] postNotificationName:NSOutlineViewItemDidExpandNotification object:self userInfo:userInfo];
        }
    }

    if (expandChildren || item == nil) {
        NSInteger i, numberOfChildren = [_dataSource outlineView:self numberOfChildrenOfItem:item];

        for (i = 0; i < numberOfChildren; ++i)
            if ([self _delayResizeButExpandItem:[_dataSource outlineView:self child:i ofItem:item] expandChildren:expandChildren])
                changed = YES;
    }

    return changed;
}

-_objectValueForTableColumn:(NSTableColumn *)column byItem:(id)item {
   if([_dataSource respondsToSelector:@selector(outlineView:objectValueForTableColumn:byItem:)])
    return [_dataSource outlineView:self objectValueForTableColumn:column byItem:item];

// FIXME: Does it actually send this to the delegate too?
   if([_delegate respondsToSelector:@selector(outlineView:objectValueForTableColumn:byItem:)])
   return [_delegate outlineView:self objectValueForTableColumn:column byItem:item];

   return nil;
}

-(void)_tightenUpColumn:(NSTableColumn *)column forItem:(id)item {
   float minWidth=[column width],width;
   NSInteger   rootLevel=[self levelForItem:item];
   NSInteger   i=[self rowForItem:item]+1,numberOfRows=[self numberOfRows];

   for(;i<numberOfRows;i++) {
    NSCell *dataCell=[column dataCellForRow:i];
    id      item=[self itemAtRow:i];
    NSInteger     level=[self levelForItem:item];

    if(level<=rootLevel)
     break;

    id objectValue=[self _objectValueForTableColumn:column byItem:item];
    if(objectValue!=nil)
     [dataCell setObjectValue:objectValue];

    width=[[dataCell attributedStringValue] size].width+level*_indentationPerLevel;

    if(width>minWidth)
     minWidth=width;
   }
   width = [[[column headerCell] attributedStringValue] size].width;
   if(width>minWidth)
    minWidth=width;

   [column setMinWidth:minWidth];
}

-(void)_tightenUpColumn:(NSTableColumn *)column {
   [self _tightenUpColumn:column forItem:[self itemAtRow:0]];
}


- (void)expandItem:(id)item expandChildren:(BOOL)expandChildren {
   if([self _delayResizeButExpandItem:item expandChildren:expandChildren]){
    if(_autoresizesOutlineColumn && ![self _usesViews]){
     [self _tightenUpColumn: _outlineTableColumn forItem:item];
     if([_outlineTableColumn width]<[_outlineTableColumn minWidth])
      [_outlineTableColumn setWidth:[_outlineTableColumn minWidth]];
    }
    [self setNeedsDisplay:YES];
   }
}

- (void)expandItem:(id)item
{
    [self expandItem:item expandChildren:NO];
}

- (void)collapseItem:(id)item collapseChildren:(BOOL)collapseChildren
{
    // the children first, they are not part of the view any more once their parent is closed
    if (collapseChildren || item == nil) {
        NSInteger i, numberOfChildren = [_dataSource outlineView:self numberOfChildrenOfItem:item];

        for (i = 0; i < numberOfChildren; ++i)
            [self collapseItem:[_dataSource outlineView:self child:i ofItem:item] collapseChildren:collapseChildren];
    }

    if (item != nil && isItemExpanded(self, item) &&
        !([_delegate respondsToSelector:@selector(outlineView:shouldCollapseItem:)] && [_delegate outlineView:self shouldCollapseItem:item] == NO)) {
        NSDictionary *userInfo = [NSDictionary dictionaryWithObjectsAndKeys:item, @"NSObject", nil];

        [[NSNotificationCenter defaultCenter] postNotificationName:NSOutlineViewItemWillCollapseNotification object:self userInfo:userInfo];
        NSMapInsert(_itemToExpansionState, item, (void *)NO);
        [self _rebuildRows];
        [[NSNotificationCenter defaultCenter] postNotificationName:NSOutlineViewItemDidCollapseNotification object:self userInfo:userInfo];
    }

    if (_autoresizesOutlineColumn && ![self _usesViews] && [self numberOfRows] > 0)
        [self _tightenUpColumn:_outlineTableColumn];
    [self setNeedsDisplay:YES];
}

- (void)collapseItem:(id)item {
    [self collapseItem:item collapseChildren:NO];
}

-(void)_resetMapTables {
    NSResetMapTable(_rowToItem);
    NSResetMapTable(_itemToRow);
    NSResetMapTable(_itemToParent);
    NSResetMapTable(_itemToLevel);
   // NSResetMapTable(_itemToExpansionState);
    NSResetMapTable(_itemToNumberOfChildren);
}

-(void)reloadData {
   [self _resetMapTables];
   [self invalidateRowCache];
   [super reloadData];
}

// Asks the data source for the rows again. The row views, the selection and the hidden rows stay with their items.
-(void)_rebuildRows {
    NSMapTable *oldItems = _rowToItem;
    NSMutableIndexSet *selection = [NSMutableIndexSet indexSet];
    NSUInteger lost = 0;

    if (_views->updates > 0) {
        _views->rebuild = YES;
        return;
    }
    _views->rebuild = NO;
    if (_numberOfCachedRows == 0) {
        // nothing was loaded, so there is nothing to keep
        [self _resetMapTables];
        [self noteNumberOfRowsChanged];
        [self _viewsChanged];
        return;
    }
    // the old table keeps the items alive until every row has found its new place
    _rowToItem = NSCreateMapTable(NSIntegerMapKeyCallBacks, _weakItems ? NSNonOwnedPointerMapValueCallBacks : NSObjectMapValueCallBacks, 0);
    [self _resetMapTables];
    [self invalidateRowCache];
    [self numberOfRows];

    for (NSUInteger row = [_selectedRowIndexes firstIndex]; row != NSNotFound; row = [_selectedRowIndexes indexGreaterThanIndex:row]) {
        NSInteger now = [self rowForItem:(id)NSMapGet(oldItems, (void *)row)];

        if (now >= 0)
            [selection addIndex:now];
        else
            lost++;
    }
    for (NSTableRowView *view in [NSArray arrayWithArray:_views->rows]) {
        NSInteger now = [self rowForItem:(id)NSMapGet(oldItems, (void *)view->_row)];

        if (now >= 0)
            view->_row = now;
        else
            [self _removeRowView:view row:-1];
    }
    NSFreeMapTable(oldItems);

    if (lost == 0) {
        [_selectedRowIndexes release];
        _selectedRowIndexes = [selection copy];
    } else
        [self _setSelectedRowIndexes:selection];
    [self noteNumberOfRowsChanged];
    for (NSTableRowView *view in _views->rows)
        [self _finishRowView:view];
    [self _updateRowStates];
    [self _viewsChanged];
}

-(void)_finishUpdates {
    if (_views->rebuild)
        [self _rebuildRows];
    else
        [super _finishUpdates];
}

- (void)reloadItem:(id)item reloadChildren:(BOOL)reloadChildren {
    if (item == nil && reloadChildren) {
        [self reloadData];
        return;
    }
    [self _rebuildRows];
    for (NSTableRowView *view in [NSArray arrayWithArray:_views->rows]) {
        id each = [self itemAtRow:view->_row];

        while (reloadChildren && each != item && each != nil)
            each = [self parentForItem:each];
        if (each == item && item != nil)
            [self _removeRowView:view row:view->_row];
    }
    [self _viewsChanged];
}

- (NSInteger)numberOfChildrenOfItem:(id)item {
    return [_dataSource outlineView:self numberOfChildrenOfItem:item];
}

- (id)child:(NSInteger)index ofItem:(id)item {
    return index >= 0 && index < [self numberOfChildrenOfItem:item] ? [_dataSource outlineView:self child:index ofItem:item] : nil;
}

- (NSInteger)childIndexForItem:(id)item {
    id parent;
    NSInteger count;

    if ([self rowForItem:item] < 0)
        return -1;
    parent = [self parentForItem:item];
    count = [self numberOfChildrenOfItem:parent];
    for (NSInteger i = 0; i < count; i++)
        if ([_dataSource outlineView:self child:i ofItem:parent] == item)
            return i;
    return -1;
}

// the number of children a shown parent had when the rows were built, with the changes since then, -1 for a closed one
- (NSInteger)_knownChildrenOf:(id)parent {
    [self numberOfRows];
    if (parent != nil && ([self rowForItem:parent] < 0 || !isItemExpanded(self, parent)))
        return -1;
    return (NSInteger)NSMapGet(_itemToNumberOfChildren, parent);
}

- (void)_noteItemsChanged:(NSInteger)change in:(id)parent {
    NSMapInsert(_itemToNumberOfChildren, parent, (void *)([self _knownChildrenOf:parent] + change));
    [self _rebuildRows];
}

// The data source is asked for the items once the updates end, so it only has to be right by then
- (void)insertItemsAtIndexes:(NSIndexSet *)indexes inParent:(id)parent withAnimation:(NSTableViewAnimationOptions)options {
    BOOL loaded = _numberOfCachedRows > 0;
    NSInteger known = [self _knownChildrenOf:parent];

    if ([indexes count] == 0 || known < 0)
        return;
    if (!loaded) {
        [self _rebuildRows];
        return;
    }
    if ((NSInteger)[indexes lastIndex] >= known + (NSInteger)[indexes count])
        [NSException raise:NSRangeException format:@"cannot insert items %@ into the %ld children of %@", indexes, (long)known, parent];
    [self _noteItemsChanged:[indexes count] in:parent];
}

- (void)removeItemsAtIndexes:(NSIndexSet *)indexes inParent:(id)parent withAnimation:(NSTableViewAnimationOptions)options {
    BOOL loaded = _numberOfCachedRows > 0;
    NSInteger known = [self _knownChildrenOf:parent];

    if ([indexes count] == 0 || known < 0)
        return;
    if (!loaded) {
        [self _rebuildRows];
        return;
    }
    if ((NSInteger)[indexes lastIndex] >= known)
        [NSException raise:NSRangeException format:@"cannot remove items %@ from the %ld children of %@", indexes, (long)known, parent];
    [self _noteItemsChanged:-(NSInteger)[indexes count] in:parent];
}

- (void)moveItemAtIndex:(NSInteger)from inParent:(id)oldParent toIndex:(NSInteger)to inParent:(id)newParent {
    NSInteger known = [self _knownChildrenOf:oldParent], target = [self _knownChildrenOf:newParent];

    if (known >= 0 && (from < 0 || from >= known))
        [NSException raise:NSRangeException format:@"cannot move item %ld of the %ld children of %@", (long)from, (long)known, oldParent];
    if (target >= 0 && (to < 0 || to >= target + (oldParent == newParent ? 0 : 1)))
        [NSException raise:NSRangeException format:@"cannot move an item to %ld of the %ld children of %@", (long)to, (long)target, newParent];
    if (oldParent != newParent) {
        if (known >= 0)
            NSMapInsert(_itemToNumberOfChildren, oldParent, (void *)(known - 1));
        if (target >= 0)
            NSMapInsert(_itemToNumberOfChildren, newParent, (void *)(target + 1));
    }
    [self _rebuildRows];
}

- (BOOL)stronglyReferencesItems {
    return !_weakItems;
}

- (void)setStronglyReferencesItems:(BOOL)flag {
    if (_weakItems == !flag)
        return;
    _weakItems = !flag;
    [self _rebuildRows];
}

-(void)reloadItem:(id)item {
    [self reloadItem:item reloadChildren:NO];
}

-(void)setDropItem:(id)item dropChildIndex:(NSInteger)index {
    _dropItem = item;
    _dropIndex = index;
}

-(BOOL)shouldCollapseAutoExpandedItemsForDeposited:(BOOL)collapse {
    if (collapse)
        return NO;

    return YES;
}


// override for new outline-related selectors.
// FIX: Cocoa checks for selectors as they are needed, see -[NSTableView setDataSource].
-(void)setDataSource:dataSource {
    SEL requiredSelectors[] = {
        @selector(outlineView:child:ofItem:),
        @selector(outlineView:isItemExpandable:),
        @selector(outlineView:numberOfChildrenOfItem:),
        NULL};
    int i;

    for (i = 0; requiredSelectors[i] != NULL; ++i)
        if (dataSource!=nil && ![dataSource respondsToSelector:requiredSelectors[i]])
            [NSException raise:NSInternalInconsistencyException
                        format:@"NSOutlineView dataSource does not respond to %@", NSStringFromSelector(requiredSelectors[i])];

    _dataSource=dataSource;
    [self _dropRowViews];
    [self _resetMapTables];
    [self invalidateRowCache];
    // the program may not be ready to be asked yet, the rows are loaded with the next drawing
    _views->reload=dataSource!=nil;
    [self setNeedsDisplay:YES];
}

-(void)setDelegate:delegate {
    struct {
        NSString *name;
        SEL selector;
    } notes [] = {
      { NSOutlineViewItemWillExpandNotification, @selector(outlineViewItemWillExpand:) },
      { NSOutlineViewItemDidExpandNotification, @selector(outlineViewItemDidExpand:) },
      { NSOutlineViewItemWillCollapseNotification, @selector(outlineViewItemWillCollapse:) },
      { NSOutlineViewItemDidCollapseNotification, @selector(outlineViewItemDidCollapse:) },
      { NSOutlineViewColumnDidMoveNotification, @selector(outlineViewColumnDidMove:) },
      { NSOutlineViewColumnDidResizeNotification, @selector(outlineViewColumnDidResize:) },
      { NSOutlineViewSelectionIsChangingNotification, @selector(outlineViewSelectionIsChanging:) },
      { NSOutlineViewSelectionDidChangeNotification, @selector(outlineViewSelectionDidChange:) },
      { nil, NULL }
    };
    int i;

    if (_delegate != nil)
        for (i = 0; notes[i].name != nil; ++i)
            [[NSNotificationCenter defaultCenter] removeObserver:_delegate name:notes[i].name object:self];

    _delegate=delegate;
    [self _dropRowViews];
    [self _viewsChanged];

    for (i = 0; notes[i].name != nil; ++i)
        if ([_delegate respondsToSelector:notes[i].selector])
            [[NSNotificationCenter defaultCenter] addObserver:_delegate
                                                     selector:notes[i].selector
                                                         name:notes[i].name
                                                       object:self];
}

static void loadItemIntoMapTables(NSOutlineView *self,id item,NSUInteger *rowCountPtr,NSUInteger recursionLevel,NSHashTable *removeItems){
    NSInteger i,numberOfChildren=numberOfChildrenOfItemAndReload(self,item,YES);

    for (i = 0; i < numberOfChildren; ++i) {
        id child = [self->_dataSource outlineView:self child:i ofItem:item];

        NSHashRemove(removeItems,child);

     //   NSLog(@"got child %@ for row %d, level %d", child, *rowCountPtr, recursionLevel);

        NSMapInsert(self->_rowToItem, (void *)(*rowCountPtr), child);
        NSMapInsert(self->_itemToRow, child, (void *)(*rowCountPtr));
        NSMapInsert(self->_itemToParent, child, item);
        NSMapInsert(self->_itemToLevel, child, (void *)recursionLevel);

        (*rowCountPtr)++;

       if(isItemExpanded(self,child))
        loadItemIntoMapTables(self,child,rowCountPtr,recursionLevel+1,removeItems);
    }
}

-(void)loadRootItem {
   NSHashTable    *removeItems=NSCreateHashTable(NSNonOwnedPointerHashCallBacks,0);

   {
    NSMapEnumerator state=NSEnumerateMapTable(_itemToExpansionState);
    void           *key,*value;

    while(NSNextMapEnumeratorPair(&state,&key,&value))
     NSHashInsert(removeItems,key);
   }

   loadItemIntoMapTables(self,nil,&_numberOfCachedRows,0,removeItems);

   {
    NSHashEnumerator state=NSEnumerateHashTable(removeItems);
    void            *key;

    while((key= NSNextHashEnumeratorItem(&state))!=NULL)
     NSMapRemove(_itemToExpansionState,key);

   }
}

-(NSInteger)numberOfRows {
   if (_numberOfCachedRows == 0) {
    [self loadRootItem];
   }

   return _numberOfCachedRows;
}

-(NSRect)frameOfOutlineCellAtRow:(NSInteger)row {
   NSInteger column=[_tableColumns indexOfObjectIdenticalTo:_outlineTableColumn];
   NSRect    result=[super frameOfCellAtColumn:column row:row];
   NSInteger level=[self levelForRow:row];
    float indentPixels = level * _indentationPerLevel;
   id        item=[self itemAtRow:row];

   if([_delegate respondsToSelector:@selector(outlineView:shouldShowOutlineCellForItem:)] && [self isExpandable:item] && ![_delegate outlineView:self shouldShowOutlineCellForItem:item])
    return NSZeroRect;

   result.size.width = indentPixels;

    if (_indentationMarkerFollowsCell)
    result.origin.x += result.size.width;

   result.size.width = _indentationPerLevel;

   return result;
}

- (NSRect)_adjustedFrameOfCellAtColumn:(NSInteger)column row:(NSInteger)row objectValue:(id)objectValue {
    NSRect cellRect = [super frameOfCellAtColumn:column row:row];
    NSTableColumn *tableColumn = [_tableColumns objectAtIndex:column];

    if (tableColumn == _outlineTableColumn) {
        NSCell *dataCell = [tableColumn dataCellForRow:row];
        float indentPixels = [self levelForRow:row] * _indentationPerLevel;
        float cellWidth;

        cellRect.origin.x += (indentPixels + _standardRowHeight) + _intercellSpacing.width;


        // instead, give the delegate an opportunity to provide the cell width. (i was keying on attributed
        // string value width, but this broke when i tried to use an NSBrowserCell, naturally..

        if([_delegate respondsToSelector:@selector(outlineView:widthOfCell:forTableColumn:byItem:)]){
         cellWidth = [_delegate outlineView:self widthOfCell:dataCell forTableColumn:tableColumn byItem:[self itemAtRow:row]] + _intercellSpacing.width;
        }
        else {
#if 1
         // this is more NSTableView-ish behavior.
         cellWidth=cellRect.size.width -(indentPixels + _standardRowHeight);
#else
         [dataCell setObjectValue:objectValue];

         cellWidth=[dataCell cellSize].width + _intercellSpacing.width;
#endif
        }

        // since we shrink the cell frame to fit the title, when editing occurs, we need to pad
        // the frame slightly so that the entire title will be visible in the editing cell
        // (space permitting in the column)
        if (column == _editedColumn && row == _editedRow)
            cellWidth += _editingCellPadding;

        cellRect.size.width = MIN(cellWidth, cellRect.size.width - (indentPixels + _standardRowHeight));
    }

    return cellRect;
}

-(NSRect)frameOfCellAtColumn:(NSInteger)column row:(NSInteger)row {
   NSTableColumn *tableColumn=[_tableColumns objectAtIndex:column];

   if(tableColumn ==_outlineTableColumn && ![self _usesViews]){
    id objectValue=[self _objectValueForTableColumn:tableColumn byItem:[self itemAtRow:row]];

    if(objectValue!=nil)
    return [self _adjustedFrameOfCellAtColumn:column row:row objectValue:objectValue];
   }

   return [super frameOfCellAtColumn:column row:row];
}

-(void)drawHighlightedSelectionForColumn:(NSInteger)column row:(NSInteger)row inRect:(NSRect)rect
{
    if ([_tableColumns objectAtIndex:column] == _outlineTableColumn) {
        NSRect newRect = NSInsetRect(rect,1,0);
        // NSDottedFrameRect is kinda weird
        newRect.origin.y++;
        newRect.size.height--;
        [super drawHighlightedSelectionForColumn:column row:row inRect:newRect];
        NSDottedFrameRect(rect);
    }
    else
        [super drawHighlightedSelectionForColumn:column row:row inRect:rect];
}

-(void)_drawGridForItem:(id)item style:(NSGraphicsStyle *)style level:(NSInteger)level {
    NSInteger column = [_tableColumns indexOfObject:_outlineTableColumn];
    NSInteger row = [self rowForItem:item];
    NSRect myFrame = [self frameOfCellAtColumn:column row:row];

    if (level > 0) {
        NSRect rect = myFrame;

        // it is safe to assume that all marker cells are the same size.
        rect.origin.x -= rect.size.width/2;
        rect.size.width += rect.size.width/2;
        rect.origin.y += (rect.size.height/2)-1;
        rect.size.height = 1;

        [style drawOutlineViewGridInRect:rect];
    }

   if (isItemExpanded(self,item)) {
    NSInteger i,numberOfChildren=numberOfChildrenOfItemAndReload(self,item,NO);
    id  lastChild=nil;

    for(i=0;i<numberOfChildren;i++){
     lastChild=childOfItemAtIndex(self,item,i);
     [self _drawGridForItem:lastChild style:style level:level+1];
    }

    if(lastChild!=nil){
     NSRect rect=myFrame;
     NSRect lastChildRect=[self frameOfCellAtColumn:column row:[self rowForItem:lastChild]];
     float  delta=lastChildRect.origin.y - myFrame.origin.y;

         // it is safe to assume that all rows are the same height.
     rect.origin.x += (rect.size.width/2)-1;
     rect.size.width = 1;
     rect.origin.y += rect.size.height/2;
     rect.size.height = delta;

     [style drawOutlineViewGridInRect:rect];
    }
   }
}

-(void)drawGridInClipRect:(NSRect)clipRect {
    // this doesn't look right at all when the indentation marker isn't set to follow the cell
    NSGraphicsStyle *style=[self graphicsStyle];
    BOOL temp = _indentationMarkerFollowsCell;
    NSInteger  i,count=numberOfChildrenOfItemAndReload(self,nil,NO);

    [[NSColor grayColor] setStroke];

    [self setIndentationMarkerFollowsCell:YES];
    for(i=0;i<count;i++)
     [self _drawGridForItem:childOfItemAtIndex(self,nil,i) style:style level:0];
    [self setIndentationMarkerFollowsCell:temp];

    [super drawGridInClipRect:clipRect];
}

-(NSCell *)preparedCellAtColumn:(NSInteger)columnNumber row:(NSInteger)row {
   NSTableColumn *column = [_tableColumns objectAtIndex:columnNumber];
   NSCell *result=[super preparedCellAtColumn:columnNumber row:row];

   if ([_delegate respondsToSelector:@selector(outlineView:willDisplayCell:forTableColumn:item:)])
    [_delegate outlineView:self willDisplayCell:result forTableColumn:column item:[self itemAtRow:row]];

   return result;
}

-(void)drawRow:(NSInteger)row clipRect:(NSRect)rect {
// FIXME: This should be changed to just call super, then draw the markers
// But there are some fine differences with _adjustedFrame in NSTableView
    NSRange visibleColumns = [self columnsInRect:rect];
    NSInteger drawThisColumn = visibleColumns.location;

    if (row < 0 || row >= [self numberOfRows])
        [NSException raise:NSInvalidArgumentException format:@"invalid row in drawRow:clipRect:"];

   for(;drawThisColumn < NSMaxRange(visibleColumns);drawThisColumn++) {

    if(row == _editedRow && drawThisColumn == _editedColumn && _editingCell!=nil){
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
     [dataCell drawWithFrame:[self frameOfCellAtColumn:drawThisColumn row:row] inView:self];
    }

// Marker cell is drawn after data cell so it is on top

    NSTableColumn *column = [_tableColumns objectAtIndex:drawThisColumn];

            // special outline behavior. we indent the entire cell so as not to rely on a custom
            // NSCell class (who knows what you might want in the outline view?)
    if (column == _outlineTableColumn) {
     id item = [self itemAtRow:row];

                if ([self isExpandable:item]) {
      NSRect outlineCellFrame=[self frameOfOutlineCellAtRow:row];

      if(!NSIsEmptyRect(outlineCellFrame)){
                    if (isItemExpanded(self,item))
                        [_markerCell setState:NSOnState];
                    else
                        [_markerCell setState:NSOffState];

                    if ([_delegate respondsToSelector:@selector(outlineView:willDisplayOutlineCell:forTableColumn:item:)])
                        [_delegate outlineView:self willDisplayOutlineCell:_markerCell forTableColumn:column item:item];

                    [_markerCell setControlView:self];
       [_markerCell drawWithFrame:outlineCellFrame inView:self];
                }
            }
        }

    }
}

// intercept mouse clicks destined for the "dead space" in the indented area or the triangle.
// proper adjustment of the highlighted area in the outline column is performed elsewhere.
-(void)mouseDown:(NSEvent *)event {
    NSPoint location = [self convertPoint:[event locationInWindow] fromView:nil];

    _clickedColumn = [self columnAtPoint:location];
    _clickedRow = [self rowAtPoint:location];
    _clickedItem = [self itemAtRow:_clickedRow];

    if (_clickedColumn >= 0 && _clickedRow >= 0 &&
        [_tableColumns objectAtIndex:_clickedColumn] == _outlineTableColumn) {
        if (NSPointInRect(location, [self frameOfOutlineCellAtRow:_clickedRow]) && [self isExpandable:_clickedItem]) {
            if (isItemExpanded(self,_clickedItem) == NO)
                [self expandItem:_clickedItem];
            else
                [self collapseItem:_clickedItem];

            return;
        }
    }

    [super mouseDown:event];
}

//
// NSTableColumn delegate override methods
//
-(BOOL)delegateShouldSelectTableColumn:(NSTableColumn *)tableColumn {
    if ([_delegate respondsToSelector:@selector(outlineView:shouldSelectTableColumn:)])
        return [_delegate outlineView:self shouldSelectTableColumn:tableColumn];

    return YES;
}

-(BOOL)delegateShouldSelectRow:(NSInteger)row
{
    if ([_delegate respondsToSelector:@selector(outlineView:shouldSelectItem:)])
        return [_delegate outlineView:self shouldSelectItem:[self itemAtRow:row]];

    return YES;
}

- (BOOL)delegateShouldEditTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row
{
    if ([_delegate respondsToSelector:@selector(outlineView:shouldEditTableColumn:item:)])
        return [_delegate outlineView:self shouldEditTableColumn:tableColumn item:[self itemAtRow:row]];

    return YES;
}

-(BOOL)delegateSelectionShouldChange
{
    if ([_delegate respondsToSelector:@selector(selectionShouldChangeInOutlineView:)])
        return [_delegate selectionShouldChangeInOutlineView:self];

    return YES;
}

-(void)noteSelectionIsChanging {
    [[NSNotificationCenter defaultCenter] postNotificationName:NSOutlineViewSelectionIsChangingNotification
                                                        object:self];
}

-(void)noteSelectionDidChange {
    [[NSNotificationCenter defaultCenter] postNotificationName:NSOutlineViewSelectionDidChangeNotification
                                                        object:self];
}

-(void)noteColumnDidResizeWithOldWidth:(CGFloat)oldWidth
{
    [[NSNotificationCenter defaultCenter] postNotificationName:NSOutlineViewColumnDidResizeNotification
            object:self
            userInfo:[NSDictionary dictionaryWithObjectsAndKeys:
                [NSNumber numberWithFloat:oldWidth], @"NSOldWidth", nil]];
}

-(BOOL)dataSourceCanSetObjectValue
{
    return [_dataSource respondsToSelector:@selector(outlineView:setObjectValue:forTableColumn:byItem:)];
}

-(void)dataSourceSetObjectValue:(id)object forTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row
{
    if([self dataSourceCanSetObjectValue])
     [_dataSource outlineView:self setObjectValue:object forTableColumn:tableColumn byItem:[self itemAtRow:row]];
}

-(id)dataSourceObjectValueForTableColumn:(NSTableColumn *)tableColumn row:(NSInteger)row
{
    return [self _objectValueForTableColumn:tableColumn byItem:[self itemAtRow:row]];
}

-(void)_willDisplayCell:(NSCell *)cell forTableColumn:(NSTableColumn *)column row:(NSInteger)row {
   if([_delegate respondsToSelector:@selector(outlineView:willDisplayCell:forTableColumn:item:)])
    [_delegate outlineView:self willDisplayCell:cell forTableColumn:column item:[self itemAtRow:row]];
}


//
// what a table asks with a row
//
-(BOOL)_delegateMakesViews {
    return [_delegate respondsToSelector:@selector(outlineView:viewForTableColumn:item:)];
}

-(NSView *)_askViewForColumn:(NSTableColumn *)column row:(NSInteger)row {
    return [_delegate outlineView:self viewForTableColumn:column item:[self itemAtRow:row]];
}

-(NSTableRowView *)_askRowViewForRow:(NSInteger)row {
    return [_delegate respondsToSelector:@selector(outlineView:rowViewForItem:)] ? [_delegate outlineView:self rowViewForItem:[self itemAtRow:row]] : nil;
}

-(BOOL)_askIsGroupRow:(NSInteger)row {
    return [_delegate respondsToSelector:@selector(outlineView:isGroupItem:)] && [_delegate outlineView:self isGroupItem:[self itemAtRow:row]];
}

-(BOOL)_askHeight:(CGFloat *)height row:(NSInteger)row {
    if (![_delegate respondsToSelector:@selector(outlineView:heightOfRowByItem:)])
        return NO;
    *height = [_delegate outlineView:self heightOfRowByItem:[self itemAtRow:row]];
    return YES;
}

-(BOOL)_askSelection:(NSIndexSet **)indexes {
    if (![_delegate respondsToSelector:@selector(outlineView:selectionIndexesForProposedSelection:)])
        return NO;
    *indexes = [_delegate outlineView:self selectionIndexesForProposedSelection:*indexes];
    return YES;
}

-(id)_askObjectValueForColumn:(NSTableColumn *)column row:(NSInteger)row known:(BOOL *)known {
    *known = [_dataSource respondsToSelector:@selector(outlineView:objectValueForTableColumn:byItem:)];
    return *known ? [_dataSource outlineView:self objectValueForTableColumn:column byItem:[self itemAtRow:row]] : nil;
}

-(void)_tellAdded:(NSTableRowView *)view row:(NSInteger)row {
    if ([_delegate respondsToSelector:@selector(outlineView:didAddRowView:forRow:)])
        [_delegate outlineView:self didAddRowView:view forRow:row];
}

-(void)_tellRemoved:(NSTableRowView *)view row:(NSInteger)row {
    if ([_delegate respondsToSelector:@selector(outlineView:didRemoveRowView:forRow:)])
        [_delegate outlineView:self didRemoveRowView:view forRow:row];
}

-(void)_tellClickedColumn:(NSTableColumn *)column {
    if ([_delegate respondsToSelector:@selector(outlineView:didClickTableColumn:)])
        [_delegate outlineView:self didClickTableColumn:column];
}

// the cell of the outline column starts behind the disclosure button, which every level moves to the right
-(NSRect)_viewFrameOfColumn:(NSInteger)column row:(NSInteger)row {
    NSRect rect = [super _viewFrameOfColumn:column row:row];

    if ([_tableColumns objectAtIndex:column] == _outlineTableColumn) {
        CGFloat indent = ([self levelForRow:row] + 1) * _indentationPerLevel;

        rect.origin.x += indent;
        rect.size.width = MAX(0, rect.size.width - indent);
    }
    return rect;
}

-(void)_disclosureClicked:(NSButton *)sender {
    id item = [self itemAtRow:[self rowForView:sender]];

    if (item == nil)
        return;
    if (isItemExpanded(self, item))
        [self collapseItem:item];
    else
        [self expandItem:item];
}

-(NSView *)makeViewWithIdentifier:(NSString *)identifier owner:(id)owner {
    NSView *view = [super makeViewWithIdentifier:identifier owner:owner];
    NSButton *button;

    if (view != nil || !([identifier isEqual:NSOutlineViewDisclosureButtonKey] || [identifier isEqual:NSOutlineViewShowHideButtonKey]))
        return view;
    button = [[[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 13, 13)] autorelease];
    [button setButtonType:NSOnOffButton];
    [button setBezelStyle:NSDisclosureBezelStyle];
    [button setTitle:@""];
    [button setRefusesFirstResponder:YES];
    [button setIdentifier:identifier];
    [button setTarget:self];
    [button setAction:@selector(_disclosureClicked:)];
    return button;
}

-(void)_finishRowView:(NSTableRowView *)view {
    id item = [self itemAtRow:view->_row];
    NSRect rect = [self isExpandable:item] && _outlineTableColumn != nil ? [self frameOfOutlineCellAtRow:view->_row] : NSZeroRect;

    if (NSIsEmptyRect(rect)) {
        [view->_disclosure removeFromSuperview];
        [view->_disclosure release];
        view->_disclosure = nil;
        return;
    }
    if (view->_disclosure == nil) {
        view->_disclosure = (NSButton *)[[self makeViewWithIdentifier:NSOutlineViewDisclosureButtonKey owner:self] retain];
        [view addSubview:view->_disclosure];
    }
    rect.origin.y -= NSMinY([self rectOfRow:view->_row]);
    NSSize size = NSMakeSize(MIN(13, NSWidth(rect)), MIN(13, NSHeight(rect)));
    [view->_disclosure setFrame:NSMakeRect(floor(NSMidX(rect) - size.width / 2), floor(NSMidY(rect) - size.height / 2), size.width, size.height)];
    [view->_disclosure setState:isItemExpanded(self, item) ? NSOnState : NSOffState];
}

-(NSArray *)_itemsOfRows:(NSIndexSet *)rows {
    NSMutableArray *items = [NSMutableArray array];

    for (NSUInteger row = [rows firstIndex]; row != NSNotFound; row = [rows indexGreaterThanIndex:row])
        [items addObject:[self itemAtRow:row]];
    return items;
}

-(BOOL)_asksWriters {
    return [_dataSource respondsToSelector:@selector(outlineView:pasteboardWriterForItem:)];
}

-(id)_askWriterForRow:(NSInteger)row {
    return [_dataSource outlineView:self pasteboardWriterForItem:[self itemAtRow:row]];
}

-(BOOL)_askWritesRows {
    return [_dataSource respondsToSelector:@selector(outlineView:writeItems:toPasteboard:)];
}

-(BOOL)_askWriteRows:(NSIndexSet *)rows toPasteboard:(NSPasteboard *)pasteboard {
    return [_dataSource outlineView:self writeItems:[self _itemsOfRows:rows] toPasteboard:pasteboard];
}

-(void)draggingSession:(NSDraggingSession *)session willBeginAtPoint:(NSPoint)point {
    if ([_dataSource respondsToSelector:@selector(outlineView:draggingSession:willBeginAtPoint:forItems:)])
        [_dataSource outlineView:self draggingSession:session willBeginAtPoint:point forItems:[self _itemsOfRows:_views->draggedRows]];
}

-(void)draggingSession:(NSDraggingSession *)session endedAtPoint:(NSPoint)point operation:(NSDragOperation)operation {
    if ([_dataSource respondsToSelector:@selector(outlineView:draggingSession:endedAtPoint:operation:)])
        [_dataSource outlineView:self draggingSession:session endedAtPoint:point operation:operation];
}

// a table proposes a row, here that is an item or a place between the children of one
-(NSDragOperation)_askValidateDrop:(id)info row:(NSInteger)row operation:(NSTableViewDropOperation)operation {
    NSDragOperation result;

    if (![_dataSource respondsToSelector:@selector(outlineView:validateDrop:proposedItem:proposedChildIndex:)])
        return NSDragOperationNone;
    if (operation == NSTableViewDropOn && row >= 0) {
        _dropItem = [self itemAtRow:row];
        _dropIndex = NSOutlineViewDropOnItemIndex;
    } else if (row >= 0 && row < [self numberOfRows]) {
        _dropItem = [self parentForItem:[self itemAtRow:row]];
        _dropIndex = [self childIndexForItem:[self itemAtRow:row]];
    } else {
        _dropItem = nil;
        _dropIndex = [self numberOfChildrenOfItem:nil];
    }
    result = [_dataSource outlineView:self validateDrop:info proposedItem:_dropItem proposedChildIndex:_dropIndex];

    // the data source may have named another target
    if (_dropIndex == NSOutlineViewDropOnItemIndex)
        [self setDropRow:_dropItem != nil ? [self rowForItem:_dropItem] : -1 dropOperation:NSTableViewDropOn];
    else {
        NSInteger count = [self numberOfChildrenOfItem:_dropItem], target;

        if (_dropIndex < count)
            target = [self rowForItem:[self child:_dropIndex ofItem:_dropItem]];
        else {
            // behind the last child and everything open below it
            NSInteger level = _dropItem != nil ? [self levelForItem:_dropItem] : -1;

            target = _dropItem != nil ? [self rowForItem:_dropItem] + 1 : [self numberOfRows];
            while (_dropItem != nil && target < [self numberOfRows] && [self levelForRow:target] > level)
                target++;
        }
        [self setDropRow:target >= 0 ? target : [self numberOfRows] dropOperation:NSTableViewDropAbove];
    }
    return result;
}

-(BOOL)_askAcceptDrop:(id)info row:(NSInteger)row operation:(NSTableViewDropOperation)operation {
    if (![_dataSource respondsToSelector:@selector(outlineView:acceptDrop:item:childIndex:)])
        return NO;
    return [_dataSource outlineView:self acceptDrop:info item:_dropItem childIndex:_dropIndex];
}

-(void)moveRight:(id)sender {
    id item = [self itemAtRow:[self selectedRow]];

    if (item != nil && [self isExpandable:item])
        [self expandItem:item];
}

// closes an open item, from anything else it goes to the parent
-(void)moveLeft:(id)sender {
    id item = [self itemAtRow:[self selectedRow]];
    NSInteger parent;

    if (item == nil)
        return;
    if (isItemExpanded(self, item)) {
        [self collapseItem:item];
        return;
    }
    parent = [self rowForItem:[self parentForItem:item]];
    if (parent >= 0) {
        [self selectRowIndexes:[NSIndexSet indexSetWithIndex:parent] byExtendingSelection:NO];
        [self scrollRowToVisible:parent];
    }
}

@end
