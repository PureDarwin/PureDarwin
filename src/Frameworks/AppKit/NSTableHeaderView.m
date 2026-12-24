/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/PDControlDrawing.h>
#import <AppKit/NSTableHeaderView.h>
#import <AppKit/NSTableView.h>
#import <AppKit/NSTableColumn.h>
#import <AppKit/NSCell.h>
#import <AppKit/NSGraphics.h>
#import <AppKit/NSCursor.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSScrollView.h>
#import <AppKit/NSClipView.h>
#import <Foundation/NSKeyedArchiver.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSImage.h>
#import "NSTableViewPrivate.h"

@interface NSTableView(NSTableView_private)
-(void)noteColumnDidResizeWithOldWidth:(CGFloat)oldWidth;
@end

#import <Foundation/NSSortDescriptor.h>
#import <AppKit/NSFontManager.h>
#import <AppKit/NSFont.h>
#import <AppKit/NSTableHeaderCell.h>

@implementation NSTableHeaderView

-initWithCoder:(NSCoder *)coder {
   [super initWithCoder:coder];
   
   if([coder allowsKeyedCoding]){
    // NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;
    // nothing
   }
   return self;
}

-(NSTableView *)tableView {
    return _tableView;
}

-(NSInteger)resizedColumn {
    return _resizedColumn;
}

-(NSInteger)draggedColumn {
    NSUnimplementedMethod();
    return -1;
}

-(CGFloat)draggedDistance {
    NSUnimplementedMethod();
    return -1;
}

-(void)setTableView:(NSTableView *)tableView {
    _tableView = tableView;
}

-(NSRect)headerRectOfColumn:(NSInteger)column {
    NSArray *tableColumns = [_tableView tableColumns];
    NSRect headerRect = _bounds;

    if (column < 0 || column >= [[_tableView tableColumns] count]) {
        [NSException raise:NSInternalInconsistencyException
                    format:@"headerRectOfColumn: invalid index %ld (valid {%d, %lu})",
            column, 0, [tableColumns count]];
    }

    headerRect.size.width = [[tableColumns objectAtIndex:column--] _slotWidth];
    while (column >= 0)
        headerRect.origin.x += [[tableColumns objectAtIndex:column--] _slotWidth];
    
    return headerRect;
}

-(NSInteger)columnAtPoint:(NSPoint)point {
    NSInteger i, count = [[_tableView tableColumns] count];

    for (i = 0; i < count; ++i) {
        if (NSMouseInRect(point, [self headerRectOfColumn:i],[self isFlipped]))
            return i;
    }

    return NSNotFound;
}

-(void)drawRect:(NSRect)rect {
   PD_TRACE(@"%@ drawRect rect=%@ %@",[self class],NSStringFromRect(rect),PDTraceAppearance(self));
    NSArray *tableColumns = [_tableView tableColumns];
    NSInteger i, count = [tableColumns count];
    NSRect columnRect = _bounds;
    NSSize spacing = [_tableView intercellSpacing];

    // fixes a bizarre drawing bug i couldn't otherwise track down;
    // uncomment to notice a 1-pixel wide white line just inside
    // the NSDrawButton bezel of the rightmost NSTableHeaderCell
   // NSDrawButton(_bounds, _bounds);

    for (i = 0; i < count; ++i) {
        NSTableColumn *column = [tableColumns objectAtIndex:i];

        if ([column isHidden])
            continue;
        columnRect.size.width = [column width] + spacing.width;
        [[column headerCell] setHighlighted:[_tableView isColumnSelected:[[_tableView tableColumns] indexOfObject:column]]];
        [[column headerCell] setControlView:self];
        // the column the table is sorted by has a bold title and shows the direction
        NSSortDescriptor *sort=[[_tableView sortDescriptors] firstObject];
        NSString *key=[[column sortDescriptorPrototype] key];
        BOOL sorted=(sort!=nil && key!=nil && [[sort key] isEqualToString:key]);
        NSFont *plain=[[[column headerCell] font] retain];

        if(sorted && plain!=nil)
         [[column headerCell] setFont:[[NSFontManager sharedFontManager] fontWithFamily:[plain familyName] traits:0 weight:8 size:[plain pointSize]]]; // semibold
        [[column headerCell] drawWithFrame:columnRect inView:self];
        if(sorted && plain!=nil)
         [[column headerCell] setFont:plain];
        [plain release];

        if(sorted && [[column headerCell] respondsToSelector:@selector(drawSortIndicatorWithFrame:inView:ascending:priority:)])
         [(NSTableHeaderCell *)[column headerCell] drawSortIndicatorWithFrame:columnRect inView:self ascending:[sort ascending] priority:0];
        NSImage *indicator=[_tableView indicatorImageInTableColumn:column];

        if(!sorted && indicator!=nil){
         NSSize size=[indicator size];

         [indicator drawInRect:NSMakeRect(NSMaxX(columnRect)-size.width-6,floor(NSMidY(columnRect)-size.height/2),size.width,size.height) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1.0 respectFlipped:YES hints:nil];
        }
        columnRect.origin.x += [column width] + spacing.width;
    }
}

-(NSRect)_resizeRectBeforeColumn:(NSInteger)column {
    NSRect rect=[self headerRectOfColumn:column];

    rect.origin.x -= 2;
    rect.size.width = 6;

    return rect;
}

-(void)mouseDown:(NSEvent *)theEvent {
    NSPoint location = [self convertPoint:[theEvent locationInWindow] fromView:nil];
    NSInteger clickedColumn = [self columnAtPoint:location];

    if (clickedColumn < 0 || clickedColumn == NSNotFound) // right of the last column
        return;

    if ([[_tableView delegate] respondsToSelector:@selector(tableView:mouseDownInHeaderOfTableColumn:)])
        [[_tableView delegate] tableView:_tableView
          mouseDownInHeaderOfTableColumn:[[_tableView tableColumns] objectAtIndex:clickedColumn]];

    if ([_tableView allowsColumnResizing]) {
        NSInteger i, count=[[_tableView tableColumns] count];

        // if there is any editing going on, we have to end it. Apple ends editing, sends the
        // setObjectValue, but does NOT select any following cells. sending nil to textDidEndEditing
        // will cause a 0 or NSIllegalTextMovement, so no editing chain stuff will happen.
        if ([_tableView editedColumn] != -1 || [_tableView editedRow] != -1)
            [[self window] endEditingFor:nil];

        for (i = 1; i < count; ++i) {
            if (NSMouseInRect(location, [self _resizeRectBeforeColumn:i],[self isFlipped])) {
                NSTableColumn *resizingColumn = [[_tableView tableColumns] objectAtIndex:i-1];
                float resizedColumnWidth = [resizingColumn width];

                if (![resizingColumn isResizable])
                    return;

                _resizedColumn = i - 1;
                location=[self convertPoint:[theEvent locationInWindow] fromView:nil];
                do { // greatly simplified code...
                    NSPoint newPoint;
                    NSRect newRect;
                    int q;
                    float newWidth;

                    theEvent=[[self window] nextEventMatchingMask:NSLeftMouseUpMask|NSLeftMouseDraggedMask];
                    newPoint=[self convertPoint:[theEvent locationInWindow] fromView:nil];

                    newWidth=newPoint.x;
                    for (q = 0; q < _resizedColumn; ++q) {
                        newWidth -= [[[_tableView tableColumns] objectAtIndex:q] _slotWidth];
                    }

                    [resizingColumn setWidth:newWidth];

                    [_tableView tile];
                    newRect.origin=[_tableView convertPoint:newPoint fromView:self];
                    newRect.size=NSMakeSize(10,10);
                    [_tableView scrollRectToVisible:newRect];
                    
                    location=newPoint;
                } while ([theEvent type] != NSLeftMouseUp);

                [[self window] invalidateCursorRectsForView:self];

                [_tableView noteColumnDidResizeWithOldWidth:resizedColumnWidth];
         
                _resizedColumn = -1;
                return;
            }
        }
    }
	
    if ([[_tableView delegate] respondsToSelector:@selector(tableView:didClickTableColumn:)] || [[_tableView delegate] respondsToSelector:@selector(outlineView:didClickTableColumn:)])
        [_tableView _tellClickedColumn:[[_tableView tableColumns] objectAtIndex:clickedColumn]];

    // a sortable column sorts on a header click and is not selected
    if ([[[_tableView tableColumns] objectAtIndex:clickedColumn] sortDescriptorPrototype]!=nil) {
        [[[_tableView tableColumns] objectAtIndex:clickedColumn] _sort];
        return;
    }

    if ([_tableView allowsColumnSelection]) {
        if ([theEvent modifierFlags] & (NSAlternateKeyMask|NSCommandKeyMask)) {		// extend/change selection
            if ([_tableView isColumnSelected:clickedColumn])		// deselect previously selected?
                [_tableView deselectColumn:clickedColumn];
            else if ([_tableView allowsMultipleSelection] == YES) {
                [_tableView selectColumn:clickedColumn byExtendingSelection:YES];	// add to selection
            }
        }
        else if ([theEvent modifierFlags] & NSShiftKeyMask) {
            NSInteger startColumn = [_tableView selectedColumn];
            int endColumn = clickedColumn;

            if (startColumn == -1)
                startColumn = 0;
            if (startColumn > endColumn) {
                endColumn = startColumn;
                startColumn = clickedColumn;
            }

            [_tableView deselectAll:nil];
            while (startColumn <= endColumn)
                [_tableView selectColumn:startColumn++ byExtendingSelection:YES];
        }
        else
            [_tableView selectColumn:clickedColumn byExtendingSelection:NO];
    }
	
	[[[_tableView tableColumns] objectAtIndex:clickedColumn] _sort];
}

-(void)resetCursorRects {
    int i;

    for (i = 1; i < [[_tableView tableColumns] count]; ++i)
        [self addCursorRect:[self _resizeRectBeforeColumn:i] cursor:[NSCursor resizeLeftRightCursor]];
}

-(void)resizeWithOldSuperviewSize:(NSSize)size {
    [self resetCursorRects];
}

@end
