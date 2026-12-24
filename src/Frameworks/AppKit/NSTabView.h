/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <AppKit/NSCell.h>
#import <AppKit/NSView.h>

@class NSTabViewItem, NSFont;

NS_ASSUME_NONNULL_BEGIN


typedef enum : NSUInteger {
    NSTopTabsBezelBorder,
    NSLeftTabsBezelBorder,
    NSBottomTabsBezelBorder,
    NSRightTabsBezelBorder,
    NSNoTabsBezelBorder,
    NSNoTabsLineBorder,
    NSNoTabsNoBorder
} NSTabViewType;

@interface NSTabView : NSView {
    NSMutableArray *_items;
    NSTabViewItem *_selectedItem;
    NSFont *_font;
    NSTabViewType _type;
    BOOL _allowsTruncatedLabels;
    id _delegate;
    BOOL _drawsBackground;
    NSControlSize _controlSize;
}

- delegate;

- (NSSize)minimumSize;
- (NSRect)contentRect;

- (NSFont *)font;
- (NSTabViewType)tabViewType;
- (BOOL)drawsBackground;
- (BOOL)allowsTruncatedLabels;

- (void)setDelegate:(id)delegate;
- (void)setFont:(NSFont *)font;
- (void)setTabViewType:(NSTabViewType)type;
- (void)setDrawsBackground:(BOOL)flag;
- (void)setAllowsTruncatedLabels:(BOOL)flag;

- (NSInteger)numberOfTabViewItems;
- (NSArray<NSTabViewItem *> *)tabViewItems;
- (NSTabViewItem *)tabViewItemAtIndex:(NSInteger)index;
- (NSTabViewItem *)tabViewItemAtPoint:(NSPoint)point;
- (NSInteger)indexOfTabViewItem:(NSTabViewItem *)item;
- (NSInteger)indexOfTabViewItemWithIdentifier:(id)identifier;

- (void)addTabViewItem:(NSTabViewItem *)item;
- (void)removeTabViewItem:(NSTabViewItem *)item;
- (void)insertTabViewItem:(NSTabViewItem *)item atIndex:(NSInteger)index;

- (NSTabViewItem *)selectedTabViewItem;
- (void)selectTabViewItem:(NSTabViewItem *)item;
- (void)selectTabViewItemAtIndex:(NSInteger)index;
- (void)selectTabViewItemWithIdentifier:(id)identifier;
- (void)selectFirstTabViewItem:(id)sender;
- (void)selectLastTabViewItem:(id)sender;
- (void)takeSelectedTabViewItemFromSender:(id)sender;

- (void)_itemViewDidChange:(NSTabViewItem *)item;

@end

@interface NSObject (NSTabView_delegate)
- (void)tabViewDidChangeNumberOfTabViewItems:(NSTabView *)tabView;

- (BOOL)tabView:(NSTabView *)tabView shouldSelectTabViewItem:(NSTabViewItem *)item;
- (void)tabView:(NSTabView *)tabView willSelectTabViewItem:(NSTabViewItem *)item;
- (void)tabView:(NSTabView *)tabView didSelectTabViewItem:(NSTabViewItem *)item;
@end


NS_ASSUME_NONNULL_END
