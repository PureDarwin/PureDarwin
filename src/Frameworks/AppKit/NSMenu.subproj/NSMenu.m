/* Copyright (c) 2006-2007 Christopher J. W. Lloyd

Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE. */

#import <ctype.h>
#import <objc/runtime.h>
#import <string.h>
#import <AppKit/NSMenu.h>
#import <AppKit/NSScreen.h>
#import <AppKit/NSMenuView.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSMenuItem.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSWindow.h>
#import <AppKit/NSEvent.h>
#import <AppKit/NSRaise.h>
#import <Foundation/NSKeyedArchiver.h>


// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
+(NSColor *)clearColor; // AppKit/NSColor.subproj/NSColor.m
-(id)_binderForBinding:(id)binding create:(BOOL)create; // AppKit/NSKeyValueBinding/NSObject+BindingSupport.m
-(BOOL)validateUserInterfaceItem:(id <NSValidatedUserInterfaceItem>)item; // AppKit/NSDocument.m
@end

@interface NSWindow(PDBlur)
-(void)_setBackgroundBlurInset:(CGFloat)inset radius:(CGFloat)radius;
@end

@interface NSMenuView(PDTracking)
-(NSMenuItem *)_trackFromEvent:(NSEvent *)event;
@end

// the WebAssembly build maps these to argon_storeWeak with macros
#ifndef objc_storeWeak
OBJC_EXPORT id objc_storeWeak(id *location, id obj);
OBJC_EXPORT id objc_storeWeakOrNil(id *location, id obj);
#endif

@implementation NSMenu

// the bar belongs to the MenuBar process, its height is what the main screen reserves at the top
-(CGFloat)menuBarHeight {
   NSScreen *screen=[NSScreen mainScreen];

   if(self!=[NSApp mainMenu] || screen==nil)
    return 0;
   return NSMaxY([screen frame])-NSMaxY([screen visibleFrame]);
}

/* The windows currently showing a popped-up menu. A menu window has to outlive
 * the call that shows it, and only one popup is meaningful at a time, so the
 * previous one is closed when a new one appears. */
static NSMutableArray *__NSMenuPopUpWindows = nil;

-(BOOL)popUpMenuPositioningItem:(NSMenuItem *)item
                     atLocation:(NSPoint)location
                         inView:(NSView *)view {
   [self update];

   if([[self itemArray] count]==0)
    return NO;

   if(__NSMenuPopUpWindows==nil)
    __NSMenuPopUpWindows=[[NSMutableArray alloc] init];
   else {
    for(NSWindow *open in __NSMenuPopUpWindows)
     [open orderOut:nil];
    [__NSMenuPopUpWindows removeAllObjects];
   }

   NSMenuView *menuView=[[[NSMenuView alloc] initWithFrame:NSMakeRect(0,0,10,10)] autorelease];

   [menuView setMenu:self];
   [menuView sizeToFit];

   NSRect visible=[[NSScreen mainScreen] visibleFrame];

   // the shadow margin may hang over the edges
   [menuView _pdLimitHeight:NSHeight(visible)+32];

   NSPoint screenPoint=location;

   if(view!=nil){
    screenPoint=[view convertPoint:location toView:nil];
    screenPoint=[[view window] convertBaseToScreen:screenPoint];
   }

   NSRect frame=[menuView frame];

   /* location is the menu's top-left, and window frames are bottom-left. */
   frame.origin.x=screenPoint.x;
   frame.origin.y=screenPoint.y-frame.size.height;
   // the view carries a 16px shadow margin, so the panel itself lands 2px below the location
   frame.origin.x-=16;
   frame.origin.y+=16-2;

   // a positioned item opens centred on the location, as a pop-up button's current value does
   NSInteger itemIndex=(item!=nil)?[[menuView presentedItems] indexOfObjectIdenticalTo:item]:NSNotFound;

   if(itemIndex!=NSNotFound){
    NSRect itemRect=[menuView rectOfItemAtIndex:itemIndex];
    CGFloat itemMid=[menuView isFlipped]?NSHeight([menuView frame])-NSMidY(itemRect):NSMidY(itemRect);

    frame.origin.y=screenPoint.y-itemMid;
   }

   if(NSMaxY(frame)-16>NSMaxY(visible))
    frame.origin.y=NSMaxY(visible)-frame.size.height+16;
   if(NSMinY(frame)+16<NSMinY(visible))
    frame.origin.y=NSMinY(visible)-16;
   // one that scrolls fills the screen's height, its item still opens at the location
   if(itemIndex!=NSNotFound)
    [menuView _pdScrollItem:itemIndex toMiddle:NSMaxY(frame)-screenPoint.y];
   // past the right edge it opens to the left of the location instead, as macOS does
   if(NSMaxX(frame)-16>NSMaxX(visible))
    frame.origin.x=MAX(NSMinX(visible),screenPoint.x-(frame.size.width-32))-16;

   NSWindow *window=[[NSWindow alloc] initWithContentRect:frame
                                                styleMask:NSBorderlessWindowMask
                                                  backing:NSBackingStoreBuffered
                                                    defer:NO];

   [window setLevel:NSPopUpMenuWindowLevel];
   [window setOpaque:NO];
   [window setBackgroundColor:[NSColor clearColor]];
   // the panel inside the 16px shadow margin gets the compositor's blur, like the demo's backdrop-filter
   [window _setBackgroundBlurInset:16 radius:8];
   [[window contentView] addSubview:menuView];
   [window orderFront:nil];
   // drawn now, the tracking below holds the run loop that would otherwise paint it
   [window display];

   [__NSMenuPopUpWindows addObject:window];
   [window release];

   // tracks until the menu closes, as on macOS, and sends the pick once the window is gone
   NSEvent *start=[NSApp currentEvent];
   NSMenuItem *chosen=nil;

   [menuView retain];
   // the current value of a pop-up opened with a key is where its arrow keys start
   if([start type]==NSKeyDown && itemIndex!=NSNotFound)
    [menuView setHighlightedItemIndex:itemIndex];
   if(start!=nil)
    chosen=[menuView _trackFromEvent:start];
   [window orderOut:nil];
   [__NSMenuPopUpWindows removeObject:window];
   [menuView release];
   if(chosen!=nil && [chosen action]!=NULL)
    [NSApp sendAction:[chosen action] to:[chosen target] from:chosen];
   return chosen!=nil;
}

// the menu bar belongs to the MenuBar process, so an app hiding it for full screen only changes what it reads back
static BOOL menuBarVisible=YES;

+(BOOL)menuBarVisible {
   return menuBarVisible;
}

+(void)setMenuBarVisible:(BOOL)visible {
   menuBarVisible=visible;
}

+(void)popUpContextMenu:(NSMenu *)menu withEvent:(NSEvent *)event forView:(NSView *)view {
   // the click is in window coordinates, the view takes it to the screen
   NSPoint location=[event locationInWindow];

   if(view!=nil)
    location=[view convertPoint:location fromView:nil];
   else if([event window]!=nil)
    location=[[event window] convertBaseToScreen:location];
   [menu popUpMenuPositioningItem:nil atLocation:location inView:view];
}


-(void)encodeWithCoder:(NSCoder *)coder {
   [coder encodeObject:_title forKey:@"NSTitle"];
   [coder encodeObject:_name forKey:@"NSName"];
   [coder encodeObject:_itemArray forKey:@"NSMenuItems"];
   [coder encodeBool:!_autoenablesItems forKey:@"NSNoAutoenable"];
}

-initWithCoder:(NSCoder *)coder {
   if([coder allowsKeyedCoding]){
    NSKeyedUnarchiver *keyed=(NSKeyedUnarchiver *)coder;
    
    _supermenu=[keyed decodeObjectForKey:@"NSMenu"];
    _title=[[keyed decodeObjectForKey:@"NSTitle"] copy];
    _name=[[keyed decodeObjectForKey:@"NSName"] copy];
    
    _itemArray=[[NSMutableArray alloc] initWithArray:[keyed decodeObjectForKey:@"NSMenuItems"]];
    _autoenablesItems=![keyed decodeBoolForKey:@"NSNoAutoenable"];    
   }
   else {
    [NSException raise:NSInvalidArgumentException format:@"%@ can not initWithCoder:%@",[self class], [coder class]];
   }
   return self;
}

-initWithTitle:(NSString *)title {
   _title=[title copy];
   _itemArray=[NSMutableArray new];
   _autoenablesItems=YES;
   return self;
}

-init {
   return [self initWithTitle:@""];
}

-initApplicationMenu:(NSString*)appName {
   [self init];
   NSMenuItem *quitItem = [[NSMenuItem alloc] initWithTitle:[NSString stringWithFormat:NSLocalizedStringFromTableInBundle(@"Quit %@", nil, [NSBundle bundleForClass:[NSMenu class]], @"application menu item, the app name"), appName] action:@selector(terminate:) keyEquivalent:@"q"];
   [self addItem: quitItem];
   [self setValue:@"NSAppleMenu" forKey:@"name"];
   return self;
}

// stored, the menu bar process lays items out left to right
-(NSInteger)userInterfaceLayoutDirection {
   return _userInterfaceLayoutDirection;
}

-(void)setUserInterfaceLayoutDirection:(NSInteger)direction {
   _userInterfaceLayoutDirection=direction;
}

-(void)dealloc {
   objc_storeWeak(&_delegate, nil);
   [_title release];
   [_name release];
   [_itemArray makeObjectsPerformSelector:@selector(_setMenu:) withObject:nil];
   [_itemArray release];
   [super dealloc];
}

-copyWithZone:(NSZone *)zone {
	// only NSMenu ivars are copied, subclass ivars such as C++ members stay zeroed
	NSMenu *copy=[[self class] allocWithZone:zone];
	memcpy((char *)copy+sizeof(Class),(char *)self+sizeof(Class),class_getInstanceSize([NSMenu class])-sizeof(Class));
	
	copy->_delegate=nil;
	[copy setDelegate:_delegate];
	copy->_title=[_title copyWithZone:zone];
	copy->_name=[_name copyWithZone:zone];
	copy->_itemArray = [[NSMutableArray alloc] init];
	for (NSMenuItem *item in _itemArray) {
		NSMenuItem *itemCopy=[item copyWithZone:zone];

		// an item that cannot copy itself is left out rather than failing the whole menu
		if(itemCopy==nil){
			NSLog(@"NSMenu copy: a %s item did not copy",class_getName(object_getClass(item)));
			continue;
		}
		[copy addItem: itemCopy];
		[itemCopy release];
    }
	
	return copy;
}

-(NSMenu *)supermenu {
   return _supermenu;
}

-(NSString *)title {
   return _title;
}

-(NSInteger)numberOfItems {
   return [_itemArray count];
}

-(NSArray *)itemArray {
   return _itemArray;
}

-(void)_setItemArray:itemArray {
	if(_itemArray!=itemArray)
	{
		[_itemArray release];
		_itemArray=[itemArray retain];
	}
}

-(BOOL)autoenablesItems {
   return _autoenablesItems;
}

-(NSMenuItem *)itemAtIndex:(NSInteger)index {
   return [_itemArray objectAtIndex:index];
}

-(NSMenuItem *)itemWithTag:(NSInteger)tag {
    NSInteger i,count=[_itemArray count];

    for(i=0;i<count;i++){
        NSMenuItem *item=[_itemArray objectAtIndex:i];

        if ([item tag] == tag)
            return item;
    }

    return nil;
}

-(NSMenuItem *)itemWithTitle:(NSString *)title {
   NSInteger i,count=[_itemArray count];

   for(i=0;i<count;i++){
    NSMenuItem *item=[_itemArray objectAtIndex:i];

    if([[item title] isEqualToString:title])
     return item;
   }

   return nil;
}

-(NSInteger)indexOfItem:(NSMenuItem *)item {
    return [_itemArray indexOfObjectIdenticalTo:item];
}

-(NSInteger)indexOfItemWithTag:(NSInteger)tag {
    NSInteger i,count=[_itemArray count];

    for (i=0; i<count; ++i)
        if ([[_itemArray objectAtIndex:i] tag] == tag)
            return i;

    return -1;
}

-(NSInteger)indexOfItemWithTitle:(NSString *)title {
    NSInteger i,count=[_itemArray count];

    for (i=0;i<count;i++)
        if ([[[_itemArray objectAtIndex:i] title] isEqualToString:title])
            return i;

    return -1;
}

-(NSInteger)indexOfItemWithRepresentedObject:object {
   NSInteger i,count=[_itemArray count];
   
   for(i=0;i<count;i++)
    if([[(NSMenuItem *)[_itemArray objectAtIndex:i] representedObject] isEqual:object])
     return i;

   return -1;
}

// needed this for NSApplication windowsMenu stuff, so i did 'em all..
-(NSInteger)indexOfItemWithTarget:(id)target andAction:(SEL)action {
    NSInteger i,count=[_itemArray count];

    for (i=0; i<count; ++i) {
        NSMenuItem *item = [_itemArray objectAtIndex:i];

        if ([item target] == target) {
            if (action == NULL)
                return i;
            else if ([item action] == action)
                return i;
        }
    }

    return -1;
}

-(NSInteger)indexOfItemWithSubmenu:(NSMenu *)submenu {
    NSInteger i, count=[_itemArray count];

    for (i = 0; i < count; ++i) 
        if ([[_itemArray objectAtIndex:i] submenu] == submenu)
            return i;

    return -1;
}

-(void)setSupermenu:(NSMenu *)value {
   _supermenu=value;
}

-(void)setTitle:(NSString *)title {
   title=[title copy];
   [_title release];
   _title=title;
}

-(void)setAutoenablesItems:(BOOL)flag {
   _autoenablesItems=flag;
}

-(void)addItem:(NSMenuItem *)item {
   [item performSelector:@selector(_setMenu:) withObject:self];
   [_itemArray addObject:item];
}

-(NSMenuItem *)addItemWithTitle:(NSString *)title action:(SEL)action keyEquivalent:(NSString *)keyEquivalent {
   NSMenuItem *item=[[[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:keyEquivalent] autorelease];

   [self addItem:item];

   return item;
}

-(void)removeAllItems {
   while([_itemArray count]>0)
    [self removeItem:[_itemArray lastObject]];
}

-(void)removeItem:(NSMenuItem *)item {
   // a caller that got the item from this menu may put it back without a retain of its own, as PPSSPP does
   [[item retain] autorelease];
   [item performSelector:@selector(_setMenu:) withObject:nil];
   [_itemArray removeObjectIdenticalTo:item];
}

-(void)removeItemAtIndex:(NSInteger)index {
   [self removeItem:[_itemArray objectAtIndex:index]];
}

-(void)insertItem:(NSMenuItem *)item atIndex:(NSInteger)index {
   [item performSelector:@selector(_setMenu:) withObject:self];
   [_itemArray insertObject:item atIndex:index];
}

-(NSMenuItem *)insertItemWithTitle:(NSString *)title action:(SEL)action keyEquivalent:(NSString *)keyEquivalent atIndex:(NSInteger)index {
   NSMenuItem *item=[[[NSMenuItem alloc] initWithTitle:title action:action keyEquivalent:keyEquivalent] autorelease];

   [self insertItem:item atIndex:index];

   return item;
}

-(void)setSubmenu:(NSMenu *)submenu forItem:(NSMenuItem *)item {
   [item setSubmenu:submenu];
}

BOOL itemIsEnabled(NSMenuItem *item) {
    BOOL enabled=NO;

    /* A submenu's parent carries no action to validate, so falling through to
       the action checks below would have auto-enabling disable every title in
       the menu bar. Opening a submenu is always possible. */
    if([item hasSubmenu])
        return YES;

    if([item action]!=NULL){
        id target=[item target];
        
        target=[NSApp targetForAction:[item action] to:[item target] from:nil];
        
        if ((target == nil) || ![target respondsToSelector:[item action]]) {
            enabled = NO;
        } else if ([target respondsToSelector:@selector(validateMenuItem:)]) {
            enabled = [target validateMenuItem:item];
        } else if ([target respondsToSelector:@selector(validateUserInterfaceItem:)]) { // New validation scheme
            enabled = (BOOL)[target validateUserInterfaceItem:item];
        } else {
            enabled = YES;
        }
    } 

    return enabled;
}

/* See the header: menu views size themselves from the menu when they draw. */
-(void)sizeToFit {
}

// menus inside -update now: a delegate's menuNeedsUpdate: may update the menu itself, as Chrome's does
static NSMutableArray *pdMenusUpdating;

-(void)update {
    // macOS sends menuNeedsUpdate: as a menu opens, the menu bar here is in another process, so it goes out
    // before each publish, once per menu at a time
    if ([_delegate respondsToSelector:@selector(menuNeedsUpdate:)]) {
        if (pdMenusUpdating == nil)
            pdMenusUpdating = [NSMutableArray new];
        if ([pdMenusUpdating indexOfObjectIdenticalTo:self] != NSNotFound)
            return;
        [pdMenusUpdating addObject:self];
        [_delegate menuNeedsUpdate:self];
        [pdMenusUpdating removeObjectIdenticalTo:self];
    }

    NSInteger i,count=[_itemArray count];
    
    for(i=0;i<count;i++){
        NSMenuItem *item=[_itemArray objectAtIndex:i];
        
        if(_autoenablesItems){
            BOOL enabled = itemIsEnabled(item) ? YES : NO;
            BOOL currentlyEnabled = [item isEnabled] ? YES : NO;
            
            if(enabled!=currentlyEnabled && ![item _binderForBinding:@"enabled" create:NO]){
                [item setEnabled:enabled];
                [self itemChanged:item];
            }
        }
        
        [[item submenu] update];
    }
}

-(void)itemChanged:(NSMenuItem *)item {
    if([NSApp respondsToSelector:@selector(_pdMenuItemChanged)])
        [NSApp performSelector:@selector(_pdMenuItemChanged)];
}

// the key an equivalent names, lower case, with backspace and delete as one key
static NSString *PDNormalizedKey(NSString *key) {
    if([key length]==1){
        unichar c=[key characterAtIndex:0];

        if(c==0x08 || c==0x7f)
            return @"\x7f";
    }
    return [key lowercaseString];
}

// an upper case letter as equivalent asks for shift, as on macOS
static NSUInteger PDItemModifiers(NSMenuItem *item) {
    NSString *key=[item keyEquivalent];
    NSUInteger mask=[item keyEquivalentModifierMask]&(NSCommandKeyMask|NSAlternateKeyMask|NSShiftKeyMask|NSControlKeyMask);

    if([key length]==1 && ![[key lowercaseString] isEqualToString:key])
        mask|=NSShiftKeyMask;
    return mask;
}

// shift turns the period and comma keys into another symbol, which one depends on the layout, while an equivalent
// with shift names the plain key
__attribute__((visibility("hidden"))) BOOL PDShiftedKeyIs(NSEvent *event,NSString *key) {
    if(!([event modifierFlags]&NSShiftKeyMask))
        return NO;
    return ([event keyCode]==0x2f && [key isEqualToString:@"."]) || ([event keyCode]==0x2b && [key isEqualToString:@","]);
}

-(BOOL)performKeyEquivalent:(NSEvent *)event {
    NSInteger       i,count=[_itemArray count];
    NSString *characters=PDNormalizedKey([event charactersIgnoringModifiers]);
    NSUInteger modifiers=[event modifierFlags]&(NSCommandKeyMask|NSAlternateKeyMask|NSShiftKeyMask|NSControlKeyMask);
    
    if (_autoenablesItems)
        [self update];
    

    for(i=0;i<count;i++){
        NSMenuItem *item=[_itemArray objectAtIndex:i];
        NSString *key=[item keyEquivalent];

        /* An item without a key equivalent has no shortcut to match; a bare
           modifier event carries empty characters and would otherwise hit it.
           Submenus still have to be searched below. */
        NSUInteger wanted=PDItemModifiers(item),held=modifiers;

        // a symbol such as ? already carries the shift that types it
        if([key length]==1 && [key characterAtIndex:0]>0x20 && [key characterAtIndex:0]<0x7f &&
           !isalnum([key characterAtIndex:0]) && !(wanted&NSShiftKeyMask))
            held&=~NSShiftKeyMask;
        if([key length]!=0 && held==wanted &&
           ([PDNormalizedKey(key) isEqualToString:characters] || ((wanted&NSShiftKeyMask) && PDShiftedKeyIs(event,key)))){
            /* This *must* accurately reflect menu validation when ignoring or processing
                key equivalents. Relying on update to keep isEnabled in the proper state is
                unfortunately too tenuous.
             */
            if (itemIsEnabled(item))
                return [NSApp sendAction:[item action] to:[item target] from:item];
        }
        
        if([[item submenu] performKeyEquivalent:event])
            return YES;
    }
    
    return NO;
}

-(BOOL)performClickEquivalent:(NSMenuItem *)item {
    if(_autoenablesItems)
        [self update];

    if(itemIsEnabled(item))
        return [NSApp sendAction:[item action] to:[item target] from:item];

    return NO;
}


- (void)setDelegate:(id <NSMenuDelegate>)object
{
	if (object == nil || objc_storeWeakOrNil(&_delegate, object) == nil) {
		objc_storeWeak(&_delegate, nil);
		_delegate = object;
	}
}

- (id<NSMenuDelegate>)delegate
{
	return _delegate;
}

-(NSString *)_name {
   return _name;
}

-(NSMenu *)_menuWithName:(NSString *)name {
   if([_name isEqual:name])
    return self;
   else {
    NSInteger i,count=[_itemArray count];
    
    for(i=0;i<count;i++){
     NSMenu *check=[[[_itemArray objectAtIndex:i] submenu] _menuWithName:name];
     
     if(check!=nil)
      return check;
    }
   }   
   
   return nil;
}

-(int)DBusItemID {
    return _DBusItemID;
}

-(void)setDBusItemID:(int)itemID {
    _DBusItemID=itemID;
}


@end

NSString * const NSMenuWillSendActionNotification=@"NSMenuWillSendActionNotification";

@implementation NSMenu (NSMenuProperties)

// no partial update is tracked, so everything is reported as needing one
-(NSMenuProperties)propertiesToUpdate {
   return NSMenuPropertyItemTitle|NSMenuPropertyItemAttributedTitle|NSMenuPropertyItemKeyEquivalent|NSMenuPropertyItemImage|NSMenuPropertyItemEnabled|NSMenuPropertyItemAccessibilityDescription;
}


-(void)setItemArray:(NSArray *)items {
    [self removeAllItems];
    for (NSMenuItem *item in items)
        [self addItem:item];
}

@end

@implementation NSMenu (PDWritingTools)
- (BOOL)automaticallyInsertsWritingToolsItems { return NO; }
- (void)setAutomaticallyInsertsWritingToolsItems:(BOOL)flag { (void)flag; }
@end
