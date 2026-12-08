/* Copyright (c) 2009 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */
#import <AppKit/NSCollectionView.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSRaise.h>

@implementation NSCollectionView

-initWithFrame:(NSRect)frame {
   if ((self = [super initWithFrame:frame]) == nil)
    return nil;
   _isSelectable = YES;
   return self;
}

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];

   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;
    _isSelectable = [keyed containsValueForKey:@"NSSelectable"] ? [keyed decodeBoolForKey:@"NSSelectable"] : YES;
    _allowsMultipleSelection = [keyed decodeBoolForKey:@"NSAllowsMultipleSelection"];
   }
   else
    [NSException raise:NSInvalidArgumentException format:@"-[%@ %s] is not implemented for coder %@",[self class],sel_getName(_cmd),coder];

   return self;
}

-(NSArray *)content {
   return _content;
}

-(NSCollectionViewItem *)itemPrototype {
   return _itemPrototype;
}

-(BOOL)isSelectable {
   return _isSelectable;
}

-(NSSize)minItemSize {
   return _minItemSize;
}

-(NSSize)maxItemSize {
   return _maxItemSize;
}

-(NSUInteger)maxNumberOfRows {
   return _maxNumberOfRows;
}

-(NSUInteger)maxNumberOfColumns {
   return _maxNumberOfColumns;
}

-(NSArray *)backgroundColors {
   return _backgroundColors;
}

-(BOOL)allowsMultipleSelection {
   return _allowsMultipleSelection;
}

-(NSIndexSet *)selectionIndexes {
   return _selectionIndexes;
}

-(void)setContent:(NSArray *)value {
   value=[value retain];
   [_content release];
   _content=value;
}

-(void)setItemPrototype:(NSCollectionViewItem *)value {
   value=[value retain];
   [_itemPrototype release];
   _itemPrototype=value;
}

-(void)setSelectable:(BOOL)value {
   if (getenv("PD_EVENT_TRACE"))
      fprintf(stderr, "PD-CV setSelectable:%d on %s %p\n", value, object_getClassName(self), self);
   _isSelectable=value;
}

-(void)setMinItemSize:(NSSize)value {
   _minItemSize=value;
}

-(void)setMaxItemSize:(NSSize)value {
   _maxItemSize=value;
}

-(void)setMaxNumberOfRows:(NSUInteger)value {
   _maxNumberOfRows=value;
}

-(void)setMaxNumberOfColumns:(NSUInteger)value {
   _maxNumberOfColumns=value;
}

-(void)setBackgroundColors:(NSArray *)value {
   value=[value copy];
   [_backgroundColors release];
   _backgroundColors=value;
}

-(void)setAllowsMultipleSelection:(BOOL)value {
   _allowsMultipleSelection=value;
}

-(void)setSelectionIndexes:(NSIndexSet *)value {
   value=[value copy];
   [_selectionIndexes release];
   _selectionIndexes=value;
}

-(BOOL)isFirstResponder {
   return ([[self window] firstResponder]==self)?YES:NO;
}

-(NSCollectionViewItem *)newItemForRepresentedObject:object {
   NSUnimplementedMethod();
   return nil;
}

@end

#import <objc/runtime.h>
#import <AppKit/NSNib.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSButton.h>
#import <AppKit/NSCollectionViewItem.h>
#import <AppKit/NSCollectionViewFlowLayout.h>
#import <Foundation/NSBundle.h>
#import <Foundation/NSDictionary.h>
#import <Foundation/Foundation.h>
#import <Foundation/NSSet.h>

extern NSString *const NSCollectionElementKindSectionHeader;
extern NSString *const NSCollectionElementKindSectionFooter;

@interface NSCollectionViewLayout (PDCollectionViewInternal)
- (void)_pdSetCollectionView:(NSCollectionView *)cv;
@end

@interface NSCollectionViewItem (PDCollectionViewInternal)
- (void)_pdSetCollectionView:(NSCollectionView *)cv;
@end

@interface NSObject (PDCVDataSourceAndDelegate)
- (NSInteger)numberOfSectionsInCollectionView:(NSCollectionView *)cv;
- (NSInteger)collectionView:(NSCollectionView *)cv numberOfItemsInSection:(NSInteger)section;
- (NSCollectionViewItem *)collectionView:(NSCollectionView *)cv itemForRepresentedObjectAtIndexPath:(NSIndexPath *)indexPath;
- (NSView *)collectionView:(NSCollectionView *)cv viewForSupplementaryElementOfKind:(NSString *)kind atIndexPath:(NSIndexPath *)indexPath;
- (NSSize)collectionView:(NSCollectionView *)cv layout:(NSCollectionViewLayout *)layout sizeForItemAtIndexPath:(NSIndexPath *)indexPath;
- (NSEdgeInsets)collectionView:(NSCollectionView *)cv layout:(NSCollectionViewLayout *)layout insetForSectionAtIndex:(NSInteger)section;
- (CGFloat)collectionView:(NSCollectionView *)cv layout:(NSCollectionViewLayout *)layout minimumLineSpacingForSectionAtIndex:(NSInteger)section;
- (CGFloat)collectionView:(NSCollectionView *)cv layout:(NSCollectionViewLayout *)layout minimumInteritemSpacingForSectionAtIndex:(NSInteger)section;
- (NSSize)collectionView:(NSCollectionView *)cv layout:(NSCollectionViewLayout *)layout referenceSizeForHeaderInSection:(NSInteger)section;
- (NSSize)collectionView:(NSCollectionView *)cv layout:(NSCollectionViewLayout *)layout referenceSizeForFooterInSection:(NSInteger)section;
- (NSSet *)collectionView:(NSCollectionView *)cv shouldSelectItemsAtIndexPaths:(NSSet *)indexPaths;
- (void)collectionView:(NSCollectionView *)cv didSelectItemsAtIndexPaths:(NSSet *)indexPaths;
- (NSSet *)collectionView:(NSCollectionView *)cv shouldDeselectItemsAtIndexPaths:(NSSet *)indexPaths;
- (void)collectionView:(NSCollectionView *)cv didDeselectItemsAtIndexPaths:(NSSet *)indexPaths;
@end

static char PDCVDelegateKey, PDCVDataSourceKey, PDCVLayoutKey, PDCVAllowsEmptyKey;
static char PDCVSelectionKey, PDCVItemClassesKey, PDCVItemNibsKey, PDCVSuppClassesKey, PDCVSuppNibsKey;
static char PDCVItemsKey, PDCVItemsMapKey, PDCVSuppViewsKey, PDCVReloadingKey, PDCVLoadedKey;

@implementation NSCollectionView (PDModernCollectionView)

- (BOOL)isFlipped {
    return YES;
}

- (BOOL)acceptsFirstResponder {
    return [self isSelectable];
}

- (id)delegate { return objc_getAssociatedObject(self, &PDCVDelegateKey); }
- (void)setDelegate:(id)delegate { objc_setAssociatedObject(self, &PDCVDelegateKey, delegate, OBJC_ASSOCIATION_ASSIGN); }

- (id)dataSource { return objc_getAssociatedObject(self, &PDCVDataSourceKey); }
- (void)setDataSource:(id)dataSource {
    objc_setAssociatedObject(self, &PDCVDataSourceKey, dataSource, OBJC_ASSOCIATION_ASSIGN);
    if (dataSource != nil) {
        objc_setAssociatedObject(self, &PDCVLoadedKey, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [self setNeedsLayout:YES];
    }
}

- (NSCollectionViewLayout *)collectionViewLayout {
    NSCollectionViewLayout *l = objc_getAssociatedObject(self, &PDCVLayoutKey);
    if (l == nil) {
        l = [[[NSCollectionViewFlowLayout alloc] init] autorelease];
        [l _pdSetCollectionView:self];
        objc_setAssociatedObject(self, &PDCVLayoutKey, l, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    return l;
}
- (void)setCollectionViewLayout:(NSCollectionViewLayout *)layout {
    NSCollectionViewLayout *old = objc_getAssociatedObject(self, &PDCVLayoutKey);
    if (old != layout) {
        [old _pdSetCollectionView:nil];
        [layout _pdSetCollectionView:self];
        objc_setAssociatedObject(self, &PDCVLayoutKey, layout, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
        [self setNeedsLayout:YES];
    }
}

- (BOOL)allowsEmptySelection {
    NSNumber *n = objc_getAssociatedObject(self, &PDCVAllowsEmptyKey);
    return n != nil ? [n boolValue] : YES;
}
- (void)setAllowsEmptySelection:(BOOL)flag {
    objc_setAssociatedObject(self, &PDCVAllowsEmptyKey, [NSNumber numberWithBool:flag], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
}

- (NSSet *)selectionIndexPaths {
    NSSet *s = objc_getAssociatedObject(self, &PDCVSelectionKey);
    return s != nil ? s : [NSSet set];
}
- (void)setSelectionIndexPaths:(NSSet *)paths {
    NSSet *newSet = paths ? [NSSet setWithSet:paths] : [NSSet set];
    objc_setAssociatedObject(self, &PDCVSelectionKey, newSet, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    NSDictionary *map = objc_getAssociatedObject(self, &PDCVItemsMapKey);
    for (NSIndexPath *ip in map) {
        NSCollectionViewItem *item = [map objectForKey:ip];
        BOOL sel = [newSet containsObject:ip];
        [item setSelected:sel];
        if ([item isViewLoaded])
            [[item view] setNeedsDisplay:YES];
    }
    [self setNeedsDisplay:YES];
}

- (void)selectItemsAtIndexPaths:(NSSet *)indexPaths scrollPosition:(NSUInteger)scrollPosition {
    (void)scrollPosition;
    NSMutableSet *s = [NSMutableSet setWithSet:[self selectionIndexPaths]];
    if (indexPaths) [s unionSet:indexPaths];
    [self setSelectionIndexPaths:s];
}

- (void)deselectItemsAtIndexPaths:(NSSet *)indexPaths {
    NSMutableSet *s = [NSMutableSet setWithSet:[self selectionIndexPaths]];
    if (indexPaths) [s minusSet:indexPaths];
    [self setSelectionIndexPaths:s];
}

- (void)deselectAll:(id)sender { (void)sender; [self setSelectionIndexPaths:[NSSet set]]; }

- (void)scrollToItemsAtIndexPaths:(NSSet *)indexPaths scrollPosition:(NSUInteger)scrollPosition {
    (void)indexPaths; (void)scrollPosition;
}

- (NSMutableDictionary *)_pdDictForKey:(const void *)key {
    NSMutableDictionary *d = objc_getAssociatedObject(self, key);
    if (d == nil) {
        d = [NSMutableDictionary dictionary];
        objc_setAssociatedObject(self, key, d, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }
    return d;
}

- (void)registerClass:(Class)itemClass forItemWithIdentifier:(NSString *)identifier {
    if (!identifier) return;
    NSMutableDictionary *d = [self _pdDictForKey:&PDCVItemClassesKey];
    if (itemClass) [d setObject:itemClass forKey:identifier];
    else [d removeObjectForKey:identifier];
}

- (void)registerNib:(NSNib *)nib forItemWithIdentifier:(NSString *)identifier {
    if (!identifier) return;
    NSMutableDictionary *d = [self _pdDictForKey:&PDCVItemNibsKey];
    if (nib) [d setObject:nib forKey:identifier];
    else [d removeObjectForKey:identifier];
}

- (void)registerClass:(Class)viewClass forSupplementaryViewOfKind:(NSString *)kind withIdentifier:(NSString *)identifier {
    if (!kind || !identifier) return;
    NSString *k = [NSString stringWithFormat:@"%@::%@", kind, identifier];
    NSMutableDictionary *d = [self _pdDictForKey:&PDCVSuppClassesKey];
    if (viewClass) [d setObject:viewClass forKey:k];
    else [d removeObjectForKey:k];
}

- (void)registerNib:(NSNib *)nib forSupplementaryViewOfKind:(NSString *)kind withIdentifier:(NSString *)identifier {
    if (!kind || !identifier) return;
    NSString *k = [NSString stringWithFormat:@"%@::%@", kind, identifier];
    NSMutableDictionary *d = [self _pdDictForKey:&PDCVSuppNibsKey];
    if (nib) [d setObject:nib forKey:k];
    else [d removeObjectForKey:k];
}

- (NSCollectionViewItem *)makeItemWithIdentifier:(NSString *)identifier forIndexPath:(NSIndexPath *)indexPath {
    (void)indexPath;
    if (!identifier) return nil;
    NSCollectionViewItem *result = nil;
    NSNib *nib = [[self _pdDictForKey:&PDCVItemNibsKey] objectForKey:identifier];
    if (nib != nil) {
        NSArray *top = nil;
        if ([nib instantiateWithOwner:self topLevelObjects:&top]) {
            for (id obj in top) {
                if ([obj isKindOfClass:[NSCollectionViewItem class]]) {
                    result = [[obj retain] autorelease];
                    break;
                }
            }
        }
    }
    if (result == nil) {
        Class cls = [[self _pdDictForKey:&PDCVItemClassesKey] objectForKey:identifier];
        if (cls != Nil)
            result = [[[cls alloc] initWithNibName:nil bundle:nil] autorelease];
    }
    if (result == nil) {
        NSNib *autoNib = [[[NSNib alloc] initWithNibNamed:identifier bundle:[NSBundle mainBundle]] autorelease];
        if (autoNib != nil) {
            NSArray *top = nil;
            if ([autoNib instantiateWithOwner:self topLevelObjects:&top]) {
                for (id obj in top) {
                    if ([obj isKindOfClass:[NSCollectionViewItem class]]) {
                        result = [[obj retain] autorelease];
                        break;
                    }
                }
            }
        }
    }
    if (result == nil)
        result = [[[NSCollectionViewItem alloc] initWithNibName:nil bundle:nil] autorelease];
    [result _pdSetCollectionView:self];
    return result;
}

- (NSView *)makeSupplementaryViewOfKind:(NSString *)kind withIdentifier:(NSString *)identifier forIndexPath:(NSIndexPath *)indexPath {
    (void)indexPath;
    NSString *k = [NSString stringWithFormat:@"%@::%@", kind ? kind : @"", identifier ? identifier : @""];
    NSNib *nib = [[self _pdDictForKey:&PDCVSuppNibsKey] objectForKey:k];
    if (nib != nil) {
        NSArray *top = nil;
        if ([nib instantiateWithOwner:self topLevelObjects:&top]) {
            for (id obj in top) {
                if ([obj isKindOfClass:[NSView class]])
                    return [[obj retain] autorelease];
            }
        }
    }
    Class cls = [[self _pdDictForKey:&PDCVSuppClassesKey] objectForKey:k];
    if (cls != Nil)
        return [[[cls alloc] initWithFrame:NSZeroRect] autorelease];
    return [[[NSView alloc] initWithFrame:NSZeroRect] autorelease];
}

- (NSInteger)numberOfSections {
    id ds = [self dataSource];
    if (ds != nil && [ds respondsToSelector:@selector(numberOfSectionsInCollectionView:)])
        return [(id)ds numberOfSectionsInCollectionView:self];
    return ds != nil ? 1 : 0;
}

- (NSInteger)numberOfItemsInSection:(NSInteger)section {
    id ds = [self dataSource];
    if (ds != nil && [ds respondsToSelector:@selector(collectionView:numberOfItemsInSection:)])
        return [(id)ds collectionView:self numberOfItemsInSection:section];
    return 0;
}

- (NSArray *)visibleItems {
    NSMutableArray *items = objc_getAssociatedObject(self, &PDCVItemsKey);
    return items ? [[items copy] autorelease] : [NSArray array];
}

- (NSCollectionViewItem *)itemAtIndexPath:(NSIndexPath *)indexPath {
    if (!indexPath) return nil;
    NSDictionary *map = objc_getAssociatedObject(self, &PDCVItemsMapKey);
    return [map objectForKey:indexPath];
}

- (NSIndexPath *)indexPathForItem:(NSCollectionViewItem *)item {
    if (!item) return nil;
    NSDictionary *map = objc_getAssociatedObject(self, &PDCVItemsMapKey);
    for (NSIndexPath *ip in map) {
        if ([map objectForKey:ip] == item)
            return ip;
    }
    return nil;
}

- (NSIndexPath *)indexPathForItemAtPoint:(NSPoint)point {
    NSDictionary *map = objc_getAssociatedObject(self, &PDCVItemsMapKey);
    for (NSIndexPath *ip in map) {
        NSCollectionViewItem *item = [map objectForKey:ip];
        NSView *v = [item view];
        if (v != nil && NSPointInRect(point, [v frame]))
            return ip;
    }
    return nil;
}

- (void)reloadData {
    if ([objc_getAssociatedObject(self, &PDCVReloadingKey) boolValue])
        return;
    objc_setAssociatedObject(self, &PDCVReloadingKey, [NSNumber numberWithBool:YES], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(self, &PDCVLoadedKey, [NSNumber numberWithBool:YES], OBJC_ASSOCIATION_RETAIN_NONATOMIC);

    // Clear previous item views and supplementary views
    NSMutableArray *oldItems = objc_getAssociatedObject(self, &PDCVItemsKey);
    for (NSCollectionViewItem *item in oldItems) {
        if ([item isViewLoaded])
            [[item view] removeFromSuperview];
    }
    NSMutableArray *oldSupp = objc_getAssociatedObject(self, &PDCVSuppViewsKey);
    for (NSView *v in oldSupp) {
        [v removeFromSuperview];
    }

    NSMutableArray *newItems = [NSMutableArray array];
    NSMutableDictionary *newMap = [NSMutableDictionary dictionary];
    NSMutableArray *newSupp = [NSMutableArray array];
    objc_setAssociatedObject(self, &PDCVItemsKey, newItems, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(self, &PDCVItemsMapKey, newMap, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    objc_setAssociatedObject(self, &PDCVSuppViewsKey, newSupp, OBJC_ASSOCIATION_RETAIN_NONATOMIC);

    id ds = [self dataSource];
    id del = [self delegate];
    if (ds != nil && [ds respondsToSelector:@selector(collectionView:itemForRepresentedObjectAtIndexPath:)]) {
        NSCollectionViewLayout *layout = [self collectionViewLayout];
        NSCollectionViewFlowLayout *flow = [layout isKindOfClass:[NSCollectionViewFlowLayout class]] ? (NSCollectionViewFlowLayout *)layout : nil;

        CGFloat availWidth = [self bounds].size.width;
        if (availWidth < 1.0 && [self superview] != nil)
            availWidth = [[self superview] bounds].size.width;
        if (availWidth < 1.0)
            availWidth = 600.0;

        NSSet *sel = [self selectionIndexPaths];
        NSInteger sections = [self numberOfSections];
        CGFloat y = 0.0;

        for (NSInteger s = 0; s < sections; s++) {
            NSEdgeInsets inset = flow ? [flow sectionInset] : NSEdgeInsetsMake(8, 12, 8, 12);
            if (del && [del respondsToSelector:@selector(collectionView:layout:insetForSectionAtIndex:)])
                inset = [del collectionView:self layout:layout insetForSectionAtIndex:s];

            CGFloat lineSpacing = flow ? [flow minimumLineSpacing] : 10.0;
            if (del && [del respondsToSelector:@selector(collectionView:layout:minimumLineSpacingForSectionAtIndex:)])
                lineSpacing = [del collectionView:self layout:layout minimumLineSpacingForSectionAtIndex:s];

            CGFloat interSpacing = flow ? [flow minimumInteritemSpacing] : 10.0;
            if (del && [del respondsToSelector:@selector(collectionView:layout:minimumInteritemSpacingForSectionAtIndex:)])
                interSpacing = [del collectionView:self layout:layout minimumInteritemSpacingForSectionAtIndex:s];

            NSSize headerSize = flow ? [flow headerReferenceSize] : NSZeroSize;
            if (del && [del respondsToSelector:@selector(collectionView:layout:referenceSizeForHeaderInSection:)])
                headerSize = [del collectionView:self layout:layout referenceSizeForHeaderInSection:s];

            if (headerSize.height > 0.0 && [ds respondsToSelector:@selector(collectionView:viewForSupplementaryElementOfKind:atIndexPath:)]) {
                NSIndexPath *hip = [NSIndexPath indexPathForItem:0 inSection:s];
                NSView *hv = [ds collectionView:self viewForSupplementaryElementOfKind:NSCollectionElementKindSectionHeader atIndexPath:hip];
                if (hv != nil) {
                    [hv setFrame:NSMakeRect(0, y, availWidth, headerSize.height)];
                    [self addSubview:hv];
                    [newSupp addObject:hv];
                }
                y += headerSize.height;
            }

            y += inset.top;
            NSInteger count = [self numberOfItemsInSection:s];
            CGFloat x = inset.left;
            CGFloat rowHeight = 0.0;
            CGFloat maxX = availWidth - inset.right;

            for (NSInteger i = 0; i < count; i++) {
                NSIndexPath *ip = [NSIndexPath indexPathForItem:i inSection:s];
                NSSize sz = flow ? [flow itemSize] : NSMakeSize(96, 96);
                if (del && [del respondsToSelector:@selector(collectionView:layout:sizeForItemAtIndexPath:)])
                    sz = [del collectionView:self layout:layout sizeForItemAtIndexPath:ip];
                if (sz.width < 1.0) sz.width = 96.0;
                if (sz.height < 1.0) sz.height = 96.0;

                if (x > inset.left && (x + sz.width) > maxX) {
                    x = inset.left;
                    y += rowHeight + lineSpacing;
                    rowHeight = 0.0;
                }

                NSCollectionViewItem *item = [ds collectionView:self itemForRepresentedObjectAtIndexPath:ip];
                if (item != nil) {
                    [item _pdSetCollectionView:self];
                    [item setSelected:[sel containsObject:ip]];
                    NSView *v = [item view];
                    if (v != nil) {
                        [v setFrame:NSMakeRect(x, y, sz.width, sz.height)];
                        [self addSubview:v];
                    }
                    [newItems addObject:item];
                    [newMap setObject:item forKey:ip];
                }

                x += sz.width + interSpacing;
                if (sz.height > rowHeight)
                    rowHeight = sz.height;
            }

            if (count > 0)
                y += rowHeight;
            y += inset.bottom;

            NSSize footerSize = flow ? [flow footerReferenceSize] : NSZeroSize;
            if (del && [del respondsToSelector:@selector(collectionView:layout:referenceSizeForFooterInSection:)])
                footerSize = [del collectionView:self layout:layout referenceSizeForFooterInSection:s];

            if (footerSize.height > 0.0 && [ds respondsToSelector:@selector(collectionView:viewForSupplementaryElementOfKind:atIndexPath:)]) {
                NSIndexPath *fip = [NSIndexPath indexPathForItem:0 inSection:s];
                NSView *fv = [ds collectionView:self viewForSupplementaryElementOfKind:NSCollectionElementKindSectionFooter atIndexPath:fip];
                if (fv != nil) {
                    [fv setFrame:NSMakeRect(0, y, availWidth, footerSize.height)];
                    [self addSubview:fv];
                    [newSupp addObject:fv];
                }
                y += footerSize.height;
            }
        }

        CGFloat minH = [self superview] ? [[self superview] bounds].size.height : 0.0;
        CGFloat finalH = y > minH ? y : minH;
        NSSize cur = [self frame].size;
        if (fabs(cur.width - availWidth) > 1.0 || fabs(cur.height - finalH) > 1.0) {
            [self setFrameSize:NSMakeSize(availWidth, finalH)];
        }
    }

    objc_setAssociatedObject(self, &PDCVReloadingKey, [NSNumber numberWithBool:NO], OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    [self setNeedsDisplay:YES];
}

- (void)layout {
    [super layout];
    if ([self dataSource] != nil && ![objc_getAssociatedObject(self, &PDCVLoadedKey) boolValue]) {
        [self reloadData];
    }
}

- (NSView *)hitTest:(NSPoint)point {
    NSView *hit = [super hitTest:point];
    if (hit != nil && hit != self && [self isSelectable]) {
        // Let interactive controls (buttons, editable text fields) handle their own clicks;
        // route clicks on item views, image views, and labels directly to the collection view.
        if (![hit isKindOfClass:[NSButton class]]) {
            return self;
        }
    }
    return hit;
}

- (void)mouseDown:(NSEvent *)event {
    if (getenv("PD_EVENT_TRACE")) {
        NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
        NSIndexPath *h = [self indexPathForItemAtPoint:p];
        fprintf(stderr, "PD-CV mouseDown selectable=%d pt=(%.1f,%.1f) hit=%s items=%lu del=%s\n",
                [self isSelectable], p.x, p.y,
                h ? [[h description] UTF8String] : "nil",
                (unsigned long)[[self visibleItems] count],
                [self delegate] ? object_getClassName([self delegate]) : "nil");
    }
    if (![self isSelectable] && [self delegate] == nil) {
        [super mouseDown:event];
        return;
    }
    NSPoint pt = [self convertPoint:[event locationInWindow] fromView:nil];
    NSIndexPath *hit = [self indexPathForItemAtPoint:pt];
    [[self window] makeFirstResponder:self];
    if (hit == nil) {
        if ([self allowsEmptySelection]) {
            NSSet *oldSel = [self selectionIndexPaths];
            if ([oldSel count] > 0) {
                [self setSelectionIndexPaths:[NSSet set]];
                id del = [self delegate];
                if (del && [del respondsToSelector:@selector(collectionView:didDeselectItemsAtIndexPaths:)])
                    [del collectionView:self didDeselectItemsAtIndexPaths:oldSel];
            }
        }
        return;
    }

    id del = [self delegate];
    NSSet *oldSel = [self selectionIndexPaths];
    NSSet *toSelect = [NSSet setWithObject:hit];
    if (del && [del respondsToSelector:@selector(collectionView:shouldSelectItemsAtIndexPaths:)])
        toSelect = [del collectionView:self shouldSelectItemsAtIndexPaths:toSelect];
    if ([toSelect count] == 0)
        return;

    NSMutableSet *toDeselect = [NSMutableSet setWithSet:oldSel];
    [toDeselect minusSet:toSelect];
    if ([toDeselect count] > 0) {
        if (del && [del respondsToSelector:@selector(collectionView:shouldDeselectItemsAtIndexPaths:)])
            toDeselect = [NSMutableSet setWithSet:[del collectionView:self shouldDeselectItemsAtIndexPaths:toDeselect]];
    }

    NSMutableSet *newSel = [NSMutableSet setWithSet:oldSel];
    [newSel minusSet:toDeselect];
    [newSel unionSet:toSelect];
    [self setSelectionIndexPaths:newSel];

    if ([toDeselect count] > 0 && del && [del respondsToSelector:@selector(collectionView:didDeselectItemsAtIndexPaths:)])
        [del collectionView:self didDeselectItemsAtIndexPaths:toDeselect];
    if ([toSelect count] > 0 && del && [del respondsToSelector:@selector(collectionView:didSelectItemsAtIndexPaths:)])
        [del collectionView:self didSelectItemsAtIndexPaths:toSelect];
}

- (void)reloadSections:(NSIndexSet *)sections { (void)sections; [self reloadData]; }
- (void)reloadItemsAtIndexPaths:(NSSet *)indexPaths { (void)indexPaths; [self reloadData]; }

- (void)performBatchUpdates:(void (^)(void))updates completionHandler:(void (^)(BOOL))completionHandler {
    if (updates) updates();
    if (completionHandler) completionHandler(YES);
}

@end
