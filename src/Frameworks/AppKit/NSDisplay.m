/* Copyright (c) 2006-2007 Christopher J. W. Lloyd <cjwl@objc.net>
   Copyright (C) 2022-2024 Zoe Knox <zoe@ravynsoft.com>

Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE. */

#import <AppKit/NSDisplay.h>
#import <AppKit/NSPanel.h>
#import <AppKit/NSOpenPanel.h>
#import <AppKit/NSDraggingManager.h>
#import <AppKit/NSApplication.h>
#import <AppKit/NSScreen.h>
#import <AppKit/NSPasteboard.h>
#import <AppKit/NSRaise.h>
#import <AppKit/NSColorList.h>
#import <AppKit/NSFontTypeface.h>
#import <Onyx2D/O2Font.h>
#import <AppKit/O2Font_FT.h>
#import <fontconfig.h>
#import <CoreText/CoreText.h>
#import <WindowServer/rpc.h>

#define MENU_BAR_HEIGHT 24  // exclude from visibleFrame height

// the compositor's usable area, the screen less the menu bar and dock, as macOS reports it
static NSRect visibleFrameForFrame(NSRect frame) {
    struct wsRPCSimple data = { { kWSGetUsableArea, sizeof(struct wsRPCSimple) - sizeof(struct wsRPCBase) }, 0, 0, 0, 0 };
    int len = sizeof(data);
    NSRect visFrame = frame;

    if (_windowServerRPC(&data, sizeof(data), &data, &len) == KERN_SUCCESS && data.val3 > 0 && data.val4 > 0)
        return NSIntersectionRect(frame, NSMakeRect(data.val1, data.val2, data.val3, data.val4));
    visFrame.size.height -= MENU_BAR_HEIGHT;
    return visFrame;
}

// methods this file sends that no header it imports declares, with their implementations' types: a guessed
// id return mismatches a void or floating point method, which wasm traps and other targets get away with
@interface NSObject (PDDeclaredHere)
-(int)_drainPipe; // AppKit/NSApplication.m
-(int)_wakeUp; // AppKit/NSApplication.m
-(void)_propertiesFromMode:(CGDisplayModeRef)mode colorSpace:(CGColorSpaceRef)cs displayID:(CGDirectDisplayID)displayID; // AppKit/NSScreen.m
-(NSSelectInputSource *)inputSource; // AppKit/NSApplication.m
@end

@interface NSDisplay (PDScreens)
-(void)_updateScreens;
@end

@interface NSScreen (NSDisplayModeChange)
-(void)_setFrame:(NSRect)frame visibleFrame:(NSRect)visibleFrame;
@end

// runs on the window server's thread, AppKit state is only touched on the main thread
static void displayReconfigured(CGDirectDisplayID display, CGDisplayChangeSummaryFlags flags, void *userInfo) {
    if (flags & kCGDisplayBeginConfigurationFlag)
        return;
    [(NSDisplay *)userInfo performSelectorOnMainThread:@selector(_screenParametersChanged) withObject:nil waitUntilDone:NO];
}

@interface NSDraggingManager (PDWaitingDrags)
- (void)_pdStartWaitingDrags;
@end

@implementation NSDisplay

+(void)initialize {
   if(self==[NSDisplay class]){
    NSDictionary *map=[NSDictionary dictionaryWithObjectsAndKeys:
     @"Command",@"LeftControl",
     @"Alt",@"LeftAlt",
     @"Control",@"RightControl",
     @"Alt",@"RightAlt",
     nil];
    NSDictionary *modifierMapping=[NSDictionary dictionaryWithObject:map forKey:@"NSModifierFlagMapping"];

    [[NSUserDefaults standardUserDefaults] registerDefaults:modifierMapping];
   }
}

+(NSDisplay *)currentDisplay {
   return NSThreadSharedInstance(@"NSDisplay");
}

// a display's rectangle in AppKit's coordinates: CoreGraphics counts down from the top of the main display,
// AppKit up from its bottom
static NSRect frameForDisplay(CGDirectDisplayID display) {
    CGRect bounds = CGDisplayBounds(display);
    CGRect main = CGDisplayBounds(CGMainDisplayID());

    return NSMakeRect(bounds.origin.x, NSMaxY(main) - bounds.origin.y - bounds.size.height,
                      bounds.size.width, bounds.size.height);
}

-init {
    _eventQueue=[NSMutableArray new];
    pthread_mutex_init(&_eventQueueLock,NULL);
    _screens = [NSMutableArray new];

    // the main display is first in our screen list, it is the one with an origin of 0,0
    CGDisplayModeRef mode = CGDisplayCopyDisplayMode(CGMainDisplayID());
    if (mode == NULL) {
        return nil;
    }
    CGDisplayModeRelease(mode);
    [self _updateScreens];

    _depth = 32;
    CGDisplayRegisterReconfigurationCallback(displayReconfigured, self);
    return self;
}

// one screen per display CoreGraphics lists, the main one first. A display that stays keeps its NSScreen,
// moved or resized in place, so references apps hold stay valid; one that went is dropped
-(void)_updateScreens {
    CGDirectDisplayID cgDisplays[16];
    uint32_t count = 0;
    CGDirectDisplayID mainDisplay = CGMainDisplayID();
    NSMutableArray *screens = [NSMutableArray array];

    CGGetActiveDisplayList(16, cgDisplays, &count);
    for (uint32_t i = 0; i < count; i++) {
        CGDirectDisplayID display = cgDisplays[i];
        NSRect frame = frameForDisplay(display);
        NSRect visFrame = display == mainDisplay ? visibleFrameForFrame(frame) : frame;
        NSScreen *screen = nil;

        if (NSWidth(frame) <= 0 || NSHeight(frame) <= 0)
            continue;
        for (NSScreen *old in _screens) {
            if ([[[old deviceDescription] objectForKey:@"NSScreenNumber"] unsignedIntValue] == display) {
                screen = old;
                break;
            }
        }
        if (screen != nil) {
            [screen _setFrame:frame visibleFrame:visFrame];
        } else {
            CGDisplayModeRef mode = CGDisplayCopyDisplayMode(display);
            CGColorSpaceRef cs = CGDisplayCopyColorSpace(display);

            if (mode == NULL) {
                CGColorSpaceRelease(cs);
                continue;
            }
            screen = [[[NSScreen alloc] initWithFrame:frame visibleFrame:visFrame] autorelease];
            [screen _propertiesFromMode:mode colorSpace:cs displayID:display];
            CGDisplayModeRelease(mode);
            CGColorSpaceRelease(cs);
        }
        if (display == mainDisplay)
            [screens insertObject:screen atIndex:0];
        else
            [screens addObject:screen];
    }
    [_screens setArray:screens];
}

-(void)_screenParametersChanged {
    [self _updateScreens];
    [[NSNotificationCenter defaultCenter] postNotificationName:NSApplicationDidChangeScreenParametersNotification object:NSApp];
}

-(NSArray *)screens {
    return [NSArray arrayWithArray:_screens];
}

-(NSWindowDepth)depth { return _depth; }

-(NSPasteboard *)pasteboardWithName:(NSString *)name {
   /* Pasteboards are process-local here; NSPasteboard owns the registry. */
   return [NSPasteboard pasteboardWithName:name];
}

-(NSDraggingManager *)draggingManager {
   return [NSDraggingManager draggingManager];
}

-(NSColor *)colorWithName:(NSString *)colorName {
   if([colorName isEqual:@"controlColor"])
      return [NSColor lightGrayColor];
   if([colorName isEqual:@"disabledControlTextColor"])
      return [NSColor grayColor];
   if([colorName isEqual:@"controlTextColor"])
      return [NSColor blackColor];
   if([colorName isEqual:@"menuBackgroundColor"])
      return [NSColor lightGrayColor];
   if([colorName isEqual:@"controlShadowColor"])
      return [NSColor darkGrayColor];
   if([colorName isEqual:@"selectedControlColor"])
      return [NSColor cyanColor];
   if([colorName isEqual:@"controlBackgroundColor"])
      return [NSColor whiteColor];
   if([colorName isEqual:@"controlLightHighlightColor"])
      return [NSColor lightGrayColor];

   if([colorName isEqual:@"textBackgroundColor"])
      return [NSColor whiteColor];
   if([colorName isEqual:@"textColor"])
      return [NSColor blackColor];
   if([colorName isEqual:@"menuItemTextColor"])
      return [NSColor blackColor];
   if([colorName isEqual:@"selectedMenuItemTextColor"])
      return [NSColor blackColor];
   if([colorName isEqual:@"selectedMenuItemColor"])
      return [NSColor cyanColor];
   if([colorName isEqual:@"selectedControlTextColor"])
      return [NSColor blackColor];
   
   return nil;
}

-(void)_addSystemColor:(NSColor *) result forName:(NSString *)colorName {
   NSUnimplementedMethod();
 }


-(NSTimeInterval)textCaretBlinkInterval {
   return 0.5;
}

-(void)hideCursor {
   _windowServerSetCursorHidden(1);
}

-(void)unhideCursor {
   _windowServerSetCursorHidden(0);
}

// Arrow, IBeam, HorizontalResize, VerticalResize
-(id)cursorWithName:(NSString *)name {
   /* Cursor shapes come from the Wayland compositor; the name is enough of a
    * token for callers that only pass it back to -setCursor:. */
   return name;
}

// a name from -cursorWithName:, or the NSData pixels of an image cursor
-(void)setCursor:(id)cursor {
   if([cursor isKindOfClass:[NSString class]])
    _windowServerSetCursorNamed([cursor UTF8String]);
   else if([cursor isKindOfClass:[NSDictionary class]]){
    NSData *pixels=[cursor objectForKey:@"pixels"];

    _windowServerSetCursorImage([pixels bytes],[[cursor objectForKey:@"width"] intValue],
                                [[cursor objectForKey:@"height"] intValue],
                                [[cursor objectForKey:@"hotX"] intValue],[[cursor objectForKey:@"hotY"] intValue]);
   }
   else
    _windowServerSetCursorNamed(NULL);
}

-(NSEvent *)nextEventMatchingMask:(NSEventMask)mask untilDate:(NSDate *)untilDate inMode:(NSString *)mode dequeue:(BOOL)dequeue {
    NSEvent *result=nil;

    // only a queued event the caller wants ends the wait early
    pthread_mutex_lock(&_eventQueueLock);
    for(NSEvent *queued in _eventQueue)
        if(NSEventMaskFromType([queued type])&mask){
            untilDate=[NSDate date];
            break;
        }
    pthread_mutex_unlock(&_eventQueueLock);
   
    NSSelectInputSource *source=[NSApp inputSource];

    if((source==nil || mode==nil) && getenv("PD_EVENT_TRACE"))
     fprintf(stderr,"PD-NOINPUTSOURCE NSApp %p class %s source %p mode %p\n",NSApp,NSApp?object_getClassName(NSApp):"nil",source,mode);
    if(source!=nil)
     [[NSRunLoop currentRunLoop] addInputSource:source forMode:mode];
    [[NSRunLoop currentRunLoop] runMode:mode beforeDate:untilDate];
    [NSApp _drainPipe]; // if there are events, read one at a time
    if(source!=nil)
     [[NSRunLoop currentRunLoop] removeInputSource:source forMode:mode];

    // a drag session begun while the last event was handled takes the ones queued behind it
    if(dequeue && pthread_main_np())
     [[NSDraggingManager draggingManager] _pdStartWaitingDrags];

    pthread_mutex_lock(&_eventQueueLock);
    // events outside the mask stay queued for a later call, as on macOS
    NSUInteger index=0;
    while(result==nil && index<[_eventQueue count]) {
        NSEvent *check=[_eventQueue objectAtIndex:index];

    if(!(NSEventMaskFromType([check type])&mask))
         index++;
    else {
         result=[[check retain] autorelease];

         // the pointer in screen coordinates, every mouse event carries it
         if(NSEventMaskFromType([result type]) & (NSMouseMovedMask|NSLeftMouseDraggedMask|NSRightMouseDraggedMask|NSOtherMouseDraggedMask|
            NSLeftMouseDownMask|NSLeftMouseUpMask|NSRightMouseDownMask|NSRightMouseUpMask|NSOtherMouseDownMask|NSOtherMouseUpMask)){
             NSWindow *window = [result window];

             pointerPos = (window != nil) ? [window convertBaseToScreen:[result locationInWindow]] : [result locationInWindow];
         }

        if(dequeue)
            [_eventQueue removeObjectAtIndex:index];
       }
   }
    pthread_mutex_unlock(&_eventQueueLock);

    if(result==nil)
        result=[[[NSEvent alloc] initWithType:NSAppKitSystem location:NSMakePoint(0,0) modifierFlags:0 window:nil] autorelease];
   
    return result;
}

-(void)discardEventsMatchingMask:(NSEventMask)mask beforeEvent:(NSEvent *)event {
   pthread_mutex_lock(&_eventQueueLock);

   NSInteger count=[_eventQueue count];

   while(--count>=0){
    NSEvent *check=[_eventQueue objectAtIndex:count];

    if(check==event)
     break;
   }
   // a marker that is not queued: nil discards every matching event, one already taken off the queue those older than it
   if(count<0){
    count=[_eventQueue count];
    while(--count>=0){
     NSEvent *older=[_eventQueue objectAtIndex:count];

     if((NSEventMaskFromType([older type])&mask) && (event==nil || [older timestamp]<[event timestamp]))
      [_eventQueue removeObjectAtIndex:count];
    }
   }

   while(--count>=0){
    NSEvent *older=[_eventQueue objectAtIndex:count];

    if(NSEventMaskFromType([older type])&mask)
     [_eventQueue removeObjectAtIndex:count];
   }

   pthread_mutex_unlock(&_eventQueueLock);
}

// the modifiers of the newest input event, which is as current as the window server tells us
static NSUInteger lastModifierFlags;

-(void)postEvent:(NSEvent *)event atStart:(BOOL)atStart {
   if(event==nil)
    return;

   if([event type]!=NSAppKitDefined && [event type]!=NSApplicationDefined && [event type]!=NSPeriodic)
    lastModifierFlags=[event modifierFlags];

   pthread_mutex_lock(&_eventQueueLock);
   if(atStart)
    [_eventQueue insertObject:event atIndex:0];
   else
    [_eventQueue addObject:event];
   pthread_mutex_unlock(&_eventQueueLock);
   // a timer, an observer or another thread may post while the loop waits, which only an input ends
   [NSApp _wakeUp];
}

// merges with motion still waiting at the end of the queue: every event is followed by a display, so a view slower
// than the pointer's reports kept following a drag long after the button was up, and scrolling after the fingers stopped
-(void)_postMouseMotion:(NSEvent *)event {
   NSEventType type=[event type];

   if(type==NSMouseMoved || type==NSLeftMouseDragged || type==NSRightMouseDragged || type==NSOtherMouseDragged ||
      type==NSScrollWheel){
    pthread_mutex_lock(&_eventQueueLock);

    NSEvent *last=[_eventQueue lastObject];

    if([last type]==type && [last windowNumber]==[event windowNumber] && [last modifierFlags]==[event modifierFlags]){
     event=[NSEvent mouseEventWithType:type location:[event locationInWindow] modifierFlags:[event modifierFlags] window:[event window]
                            clickCount:0 deltaX:[last deltaX]+[event deltaX] deltaY:[last deltaY]+[event deltaY]];
     [_eventQueue removeLastObject];
    }
    pthread_mutex_unlock(&_eventQueueLock);
   }
   [self postEvent:event atStart:NO];
}

-(BOOL)containsAndRemovePeriodicEvents {
   BOOL result=NO;

   pthread_mutex_lock(&_eventQueueLock);

   NSInteger  count=[_eventQueue count];

   while(--count>=0){
    if([(NSEvent *)[_eventQueue objectAtIndex:count] type]==NSPeriodic){
     result=YES;
     [_eventQueue removeObjectAtIndex:count];
    }
   }

   pthread_mutex_unlock(&_eventQueueLock);

   return result;
}

-(NSUInteger)modifierForDefault:(NSString *)key:(NSUInteger)standard {
   NSDictionary *modmap=[[NSUserDefaults standardUserDefaults] dictionaryForKey:@"NSModifierFlagMapping"];
   NSString     *remap=[modmap objectForKey:key];

   if([remap isEqualToString:@"Command"])
    return NSCommandKeyMask;
   if([remap isEqualToString:@"Alt"])
    return NSAlternateKeyMask;
   if([remap isEqualToString:@"Control"])
    return NSControlKeyMask;

   return standard;
}

// there is no alert sound yet, so NSBeep is silent
-(void)beep {
}

// the installed families and faces are CoreText's, the names it answers for other families are not listed
-(NSSet *)allFontFamilyNames {
   CFArrayRef families=CTFontManagerCopyAvailableFontFamilyNames();
   NSSet *result=[NSSet setWithArray:(NSArray *)families];

   if(families!=NULL)
    CFRelease(families);
   return result;
}

-(NSArray *)fontTypefacesForFamilyName:(NSString *)familyName {
   NSMutableArray *ret=[NSMutableArray array];
   CTFontCollectionRef collection=CTFontCollectionCreateFromAvailableFonts(NULL);
   CFArrayRef descriptors=collection!=NULL?CTFontCollectionCreateMatchingFontDescriptors(collection):NULL;
   CFIndex i,count=descriptors!=NULL?CFArrayGetCount(descriptors):0;

   for(i=0;i<count;i++){
    CTFontDescriptorRef descriptor=(CTFontDescriptorRef)CFArrayGetValueAtIndex(descriptors,i);
    NSString *family=[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontFamilyNameAttribute) autorelease];
    NSString *name=[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontNameAttribute) autorelease];
    NSString *traitName=[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontStyleNameAttribute) autorelease];
    NSDictionary *traitsDictionary=[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontTraitsAttribute) autorelease];

    if([family isEqualToString:familyName]){
     uint32_t symbolic=(uint32_t)[[traitsDictionary objectForKey:(id)kCTFontSymbolicTrait] unsignedIntValue];
     NSFontTraitMask traits=0;
     NSFontTypeface *face;

     if(symbolic&kCTFontTraitItalic)
      traits|=NSItalicFontMask;
     if(symbolic&kCTFontTraitBold)
      traits|=NSBoldFontMask;
     if(symbolic&kCTFontTraitCondensed)
      traits|=NSNarrowFontMask;
     if(symbolic&kCTFontTraitExpanded)
      traits|=NSExpandedFontMask;
     if(symbolic&kCTFontTraitMonoSpace)
      traits|=NSFixedPitchFontMask;
     if(traitName==nil)
      traitName=@"Regular";
     if(name==nil)
      name=[NSString stringWithFormat:@"%@-%@",familyName,traitName];
     face=[[NSFontTypeface alloc] initWithName:name traitName:traitName traits:traits];
     [ret addObject:face];
     [face release];
    }
   }
   if(descriptors!=NULL)
    CFRelease(descriptors);
   if(collection!=NULL)
    CFRelease(collection);
   if([ret count]==0)
    [self _addStandInTypefacesForFamilyName:familyName to:ret];
   return ret;
}

// the names applications ask for, Helvetica and the like, are answered by a stand-in family and are not
// listed, so their faces come from a lookup by family name
-(void)_addStandInTypefacesForFamilyName:(NSString *)familyName to:(NSMutableArray *)ret {
   CFStringRef keys[1]={kCTFontFamilyNameAttribute};
   CFTypeRef values[1]={familyName};
   CFDictionaryRef attributes=CFDictionaryCreate(NULL,(const void **)keys,(const void **)values,1,&kCFTypeDictionaryKeyCallBacks,&kCFTypeDictionaryValueCallBacks);
   CTFontDescriptorRef query=CTFontDescriptorCreateWithAttributes(attributes);
   CFArrayRef descriptors=CTFontDescriptorCreateMatchingFontDescriptors(query,NULL);
   CFIndex i,count=descriptors!=NULL?CFArrayGetCount(descriptors):0;

   for(i=0;i<count;i++){
    CTFontDescriptorRef descriptor=(CTFontDescriptorRef)CFArrayGetValueAtIndex(descriptors,i);
    NSString *family=[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontFamilyNameAttribute) autorelease];
    NSString *name=[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontNameAttribute) autorelease];
    NSString *traitName=[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontStyleNameAttribute) autorelease];
    NSDictionary *traitsDictionary=[(id)CTFontDescriptorCopyAttribute(descriptor,kCTFontTraitsAttribute) autorelease];

    if(name!=nil && [family isEqualToString:familyName]){
     uint32_t symbolic=(uint32_t)[[traitsDictionary objectForKey:(id)kCTFontSymbolicTrait] unsignedIntValue];
     NSFontTraitMask traits=0;
     NSFontTypeface *face;

     if(symbolic&kCTFontTraitItalic)
      traits|=NSItalicFontMask;
     if(symbolic&kCTFontTraitBold)
      traits|=NSBoldFontMask;
     if(symbolic&kCTFontTraitCondensed)
      traits|=NSNarrowFontMask;
     if(symbolic&kCTFontTraitExpanded)
      traits|=NSExpandedFontMask;
     if(symbolic&kCTFontTraitMonoSpace)
      traits|=NSFixedPitchFontMask;
     face=[[NSFontTypeface alloc] initWithName:name traitName:(traitName!=nil?traitName:@"Regular") traits:traits];
     [ret addObject:face];
     [face release];
    }
   }
   if(descriptors!=NULL)
    CFRelease(descriptors);
   CFRelease(query);
   CFRelease(attributes);
}

-(CGFloat)scrollerWidth {
   return 15.0;
}

-(CGFloat)doubleClickInterval {
   return 1.0;
}


// there is no print system, so both panels answer as if cancelled
-(NSModalResponse)runModalPageLayoutWithPrintInfo:(NSPrintInfo *)printInfo {
   return NSCancelButton;
}

-(NSModalResponse)runModalPrintPanelWithPrintInfoDictionary:(NSMutableDictionary *)attributes {
   return NSCancelButton;
}

-(O2Context *)graphicsPortForPrintOperationWithView:(NSView *)view printInfo:(NSPrintInfo *)printInfo pageRange:(NSRange)pageRange {
   NSUnimplementedMethod();
   return nil;
}

// the panels are AppKit windows on every display, these stay for callers of the older display API
-(NSInteger)savePanel:(NSSavePanel *)savePanel runModalForDirectory:(NSString *)directory file:(NSString *)file {
   return [savePanel runModalForDirectory:directory file:file];
}

-(NSInteger)openPanel:(NSOpenPanel *)openPanel runModalForDirectory:(NSString *)directory file:(NSString *)file types:(NSArray *)types {
   return [openPanel runModalForDirectory:directory file:file types:types];
}

-(NSPoint)mouseLocation {
    return pointerPos;
}

-(NSUInteger)currentModifierFlags {
   return lastModifierFlags;
}

@end

void NSColorSetCatalogColor(NSString *catalogName,NSString *colorName,NSColor *color){
    NSColorList *list = [NSColorList colorListNamed:catalogName];
    if(list)
        [list setColor:color forKey:colorName];
}

NSColor *NSColorGetCatalogColor(NSString *catalogName,NSString *colorName){
    return [NSColor colorWithCatalogName:catalogName colorName:colorName];
}

#import <AppKit/NSGraphicsStyle.h>


@implementation NSGraphicsStyle (Overrides) 
-(void)drawMenuBranchArrowInRect:(NSRect)rect selected:(BOOL)selected {
    NSImage* arrow=[NSImage imageNamed:@"NSMenuArrow"];
    // ??? magic numbers
    rect.origin.y+=5;
    rect.origin.x-=2;
    [arrow drawInRect:rect fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1.0];
}
@end
