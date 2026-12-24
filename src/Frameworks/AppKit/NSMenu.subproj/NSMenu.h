/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <Foundation/Foundation.h>
#import <AppKit/AppKitExport.h>

APPKIT_EXPORT NSString *const NSMenuWillSendActionNotification;

@class NSScreen, NSMenu, NSMenuItem, NSWindow, NSEvent, NSView;

NS_ASSUME_NONNULL_BEGIN


@protocol NSMenuDelegate;

@interface NSMenu : NSObject <NSCopying> {
    NSMenu *_supermenu;
    NSString *_title;
    NSString *_name;
    NSMutableArray *_itemArray;
    BOOL _autoenablesItems;
    id<NSMenuDelegate> _delegate;
    int _DBusItemID;
    NSInteger _userInterfaceLayoutDirection;
    void *_reserved; // SWT gives the live app menu a subclass with one more pointer, malloc rounds up to fit it
}

+ (void)popUpContextMenu:(NSMenu *)menu withEvent:(NSEvent *)event forView:(NSView *)view;
+ (BOOL)menuBarVisible;
+ (void)setMenuBarVisible:(BOOL)visible;

/* Shows the menu in its own window with its top-left at location, which is in
 * view's coordinates (or screen coordinates when view is nil). Returns whether
 * a menu was shown. */
- (BOOL)popUpMenuPositioningItem:(NSMenuItem *)item
                      atLocation:(NSPoint)location
                          inView:(nullable NSView *)view;

- (instancetype)initWithTitle:(NSString *)title;

- (nullable NSMenu *)supermenu;
- (NSString *)title;
- (NSInteger)numberOfItems;
- (NSArray<NSMenuItem *> *)itemArray;
- (BOOL)autoenablesItems;

- (NSMenuItem *)itemAtIndex:(NSInteger)index;
- (nullable NSMenuItem *)itemWithTag:(NSInteger)tag;
- (nullable NSMenuItem *)itemWithTitle:(NSString *)title;

- (NSInteger)indexOfItem:(NSMenuItem *)item;
- (NSInteger)indexOfItemWithTag:(NSInteger)tag;
- (NSInteger)indexOfItemWithTitle:(NSString *)title;
- (NSInteger)indexOfItemWithRepresentedObject:(id)object;
- (NSInteger)indexOfItemWithTarget:(id)target andAction:(SEL)action;
- (NSInteger)indexOfItemWithSubmenu:(NSMenu *)menu;

- (void)setSupermenu:(NSMenu *)value;
- (void)setTitle:(NSString *)title;
- (void)setAutoenablesItems:(BOOL)flag;

- (void)addItem:(NSMenuItem *)item;
- (NSMenuItem *)addItemWithTitle:(NSString *)title action:(SEL)action keyEquivalent:(NSString *)keyEquivalent;

- (void)removeAllItems; // private, don't use outside framework
- (void)removeItem:(NSMenuItem *)item;
- (void)removeItemAtIndex:(NSInteger)index;

- (void)insertItem:(NSMenuItem *)item atIndex:(NSInteger)index;
- (NSMenuItem *)insertItemWithTitle:(NSString *)title action:(SEL)action keyEquivalent:(NSString *)keyEquivalent atIndex:(NSInteger)index;

- (void)setSubmenu:(NSMenu *)submenu forItem:(NSMenuItem *)item;

/* GNUstep caches item cell sizes and recomputes them here. NSMenuView derives
 * item geometry from the menu on every draw, so there is no cached layout to
 * invalidate - this exists so callers that force a relayout still compile and
 * behave. */
- (void)sizeToFit;

- (void)update;

- (void)itemChanged:(NSMenuItem *)item;

- (BOOL)performKeyEquivalent:(NSEvent *)event;

- (void)setDelegate:(id<NSMenuDelegate>)object;
- (nullable id<NSMenuDelegate>)delegate;

- (CGFloat)menuBarHeight;

- (NSInteger)userInterfaceLayoutDirection;
- (void)setUserInterfaceLayoutDirection:(NSInteger)direction;

@property (readonly) NSSize size;
@property CGFloat minimumWidth;
@end

// what a menu delegate asked to be updated, for each item
typedef NS_OPTIONS(NSUInteger, NSMenuProperties) {
   NSMenuPropertyItemTitle=1<<0,
   NSMenuPropertyItemAttributedTitle=1<<1,
   NSMenuPropertyItemKeyEquivalent=1<<2,
   NSMenuPropertyItemImage=1<<3,
   NSMenuPropertyItemEnabled=1<<4,
   NSMenuPropertyItemAccessibilityDescription=1<<5,
};

@interface NSMenu (PDWritingTools)
@property BOOL automaticallyInsertsWritingToolsItems;
@end

@interface NSMenu (NSMenuProperties)
-(NSMenuProperties)propertiesToUpdate;
@end

@interface NSObject (NSMenu_validateItem)
- (BOOL)validateMenuItem:(NSMenuItem *)item;
@end

@protocol NSMenuDelegate <NSObject>

@optional

- (NSRect)confinementRectForMenu:(NSMenu *)menu onScreen:(NSScreen *)screen;
- (BOOL)menuHasKeyEquivalent:(NSMenu *)menu forEvent:(NSEvent *)event target:(id *)target action:(SEL *)action;
- (void)menuNeedsUpdate:(NSMenu *)menu;
- (void)menuWillOpen:(NSMenu *)menu;
- (void)menuDidClose:(NSMenu *)menu;
- (NSInteger)numberOfItemsInMenu:(NSMenu *)menu;
- (void)menu:(NSMenu *)menu willHighlightItem:(NSMenuItem *)item;
- (BOOL)menu:(NSMenu *)menu updateItem:(NSMenuItem *)item atIndex:(NSInteger)index shouldCancel:(BOOL)shouldCancel;

@end


NS_ASSUME_NONNULL_END
