// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// akff2.m - drag and drop, clipboard, idle time, keyboard layout and layer redraw checks that need a running desktop
#include <dlfcn.h>
#include <libproc.h>
#include <malloc/malloc.h>
#include <objc/runtime.h>
#include <time.h>
#include <unistd.h>
#import <AppKit/AppKit.h>
#import <Carbon/Carbon.h>
#import <QuartzCore/CALayer.h>
#include <stdio.h>
#include <unistd.h>

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } else printf("ok   %s\n", #cond); } while (0)

@interface DragTarget : NSView {
@public
    int entered, updated, exited, performed;
    NSString *received;
    NSDragOperation offered;
}
@end

@implementation DragTarget

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info
{
    entered++;
    offered = [info draggingSourceOperationMask];
    return NSDragOperationCopy;
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info
{
    updated++;
    return NSDragOperationCopy;
}

- (void)draggingExited:(id<NSDraggingInfo>)info
{
    exited++;
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)info
{
    performed++;
    received = [[[info draggingPasteboard] stringForType:NSPasteboardTypeString] copy];
    return YES;
}

@end

@interface DragSource : NSView <NSDraggingSource> {
@public
    int began, ended;
    NSDragOperation endOperation;
}
@end

@implementation DragSource

- (NSDragOperation)draggingSession:(NSDraggingSession *)session sourceOperationMaskForDraggingContext:(NSDraggingContext)context
{
    return NSDragOperationCopy | NSDragOperationMove;
}

- (void)draggingSession:(NSDraggingSession *)session willBeginAtPoint:(NSPoint)point
{
    began++;
}

- (void)draggingSession:(NSDraggingSession *)session endedAtPoint:(NSPoint)point operation:(NSDragOperation)operation
{
    ended++;
    endOperation = operation;
}

@end

static NSEvent *MouseEvent(NSEventType type, NSWindow *window, NSPoint location)
{
    return [NSEvent mouseEventWithType:type location:location modifierFlags:0 timestamp:[[NSProcessInfo processInfo] systemUptime]
                          windowNumber:[window windowNumber] context:nil eventNumber:0 clickCount:1 pressure:1];
}

// the app's event loop, which also services main-thread performs and timers
static void Spin(NSTimeInterval seconds)
{
    NSDate *until = [NSDate dateWithTimeIntervalSinceNow:seconds];

    while ([until timeIntervalSinceNow] > 0) {
        NSEvent *event = [NSApp nextEventMatchingMask:NSAnyEventMask untilDate:until inMode:NSDefaultRunLoopMode dequeue:YES];
        if (event != nil)
            [NSApp sendEvent:event];
    }
}

static void BeginDrag(DragSource *source, DragTarget *target, NSDraggingItem *item, NSWindow *window)
{
    source->began = source->ended = 0;
    source->endOperation = NSDragOperationNone;
    target->entered = target->updated = target->exited = target->performed = 0;
    [source beginDraggingSessionWithItems:@[ item ] event:MouseEvent(NSLeftMouseDown, window, NSMakePoint(58, 58)) source:source];
}

// a drag inside one window from a source view to a target view, driven by posted mouse events
static void TestDrag(void)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 400, 200) styleMask:NSTitledWindowMask
                                                     backing:NSBackingStoreBuffered defer:NO];
    DragSource *source = [[DragSource alloc] initWithFrame:NSMakeRect(0, 0, 200, 200)];
    DragTarget *target = [[DragTarget alloc] initWithFrame:NSMakeRect(200, 0, 200, 200)];
    NSImage *image = [NSImage imageWithSize:NSMakeSize(16, 16) flipped:NO drawingHandler:^BOOL(NSRect r) {
        [[NSColor blueColor] set];
        NSRectFill(r);
        return YES;
    }];
    NSDraggingItem *item = [[NSDraggingItem alloc] initWithPasteboardWriter:@"dragged text"];

    [[window contentView] addSubview:source];
    [[window contentView] addSubview:target];
    [target registerForDraggedTypes:@[ NSPasteboardTypeString ]];
    [window makeKeyAndOrderFront:nil];
    Spin(1.0);

    [item setDraggingFrame:NSMakeRect(50, 50, 16, 16) contents:image];
    NSEvent *down = MouseEvent(NSLeftMouseDown, window, NSMakePoint(58, 58));
    [source beginDraggingSessionWithItems:@[ item ] event:down source:source];
    [NSApp postEvent:MouseEvent(NSLeftMouseDragged, window, NSMakePoint(120, 60)) atStart:NO];
    [NSApp postEvent:MouseEvent(NSLeftMouseDragged, window, NSMakePoint(260, 70)) atStart:NO];
    [NSApp postEvent:MouseEvent(NSLeftMouseDragged, window, NSMakePoint(300, 80)) atStart:NO];
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, NSMakePoint(300, 80)) atStart:NO];
    Spin(2.0);

    CHECK(source->began == 1);
    CHECK(target->entered == 1);
    CHECK(target->updated >= 1);
    CHECK(target->performed == 1);
    CHECK([target->received isEqualToString:@"dragged text"]);
    CHECK(target->offered == (NSDragOperationCopy | NSDragOperationMove));
    CHECK(source->ended == 1 && source->endOperation == NSDragOperationCopy);

    // a click that starts a session: it begins after the call returned, and ends where it began
    BeginDrag(source, target, item, window);
    CHECK(source->began == 0);
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, NSMakePoint(58, 58)) atStart:NO];
    Spin(1.0);
    CHECK(source->began == 1 && source->ended == 1 && source->endOperation == NSDragOperationNone && target->entered == 0);

    // a flick: the button is up over the target before any motion was seen there
    BeginDrag(source, target, item, window);
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, NSMakePoint(300, 80)) atStart:NO];
    Spin(1.0);
    CHECK(source->ended == 1 && target->performed == 1 && source->endOperation == NSDragOperationCopy);

    // the mouse-up was handled before the session began
    [NSApp postEvent:MouseEvent(NSLeftMouseDown, window, NSMakePoint(58, 58)) atStart:NO];
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, NSMakePoint(58, 58)) atStart:NO];
    Spin(0.5);
    BeginDrag(source, target, item, window);
    Spin(1.0);
    CHECK(source->began == 1 && source->ended == 1 && source->endOperation == NSDragOperationNone);

    // Escape over the target
    BeginDrag(source, target, item, window);
    [NSApp postEvent:MouseEvent(NSLeftMouseDragged, window, NSMakePoint(300, 80)) atStart:NO];
    [NSApp postEvent:[NSEvent keyEventWithType:NSKeyDown location:NSZeroPoint modifierFlags:0 timestamp:0 windowNumber:[window windowNumber]
                                       context:nil characters:@"\e" charactersIgnoringModifiers:@"\e" isARepeat:NO keyCode:53] atStart:NO];
    Spin(1.0);
    CHECK(source->ended == 1 && target->exited == 1 && target->performed == 0 && source->endOperation == NSDragOperationNone);

    // a second session begun before the first one runs, each takes its own mouse-up
    BeginDrag(source, target, item, window);
    [source beginDraggingSessionWithItems:@[ item ] event:MouseEvent(NSLeftMouseDown, window, NSMakePoint(58, 58)) source:source];
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, NSMakePoint(300, 80)) atStart:NO];
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, NSMakePoint(300, 80)) atStart:NO];
    Spin(1.5);
    CHECK(source->began == 2 && source->ended == 2 && target->performed == 2);
    [window orderOut:nil];
}

@interface RowSource : NSObject <NSTableViewDataSource>
@end

@implementation RowSource
- (NSInteger)numberOfRowsInTableView:(NSTableView *)table { return 5; }
- (id)tableView:(NSTableView *)table objectValueForTableColumn:(NSTableColumn *)column row:(NSInteger)row { return @"row"; }
- (id)tableView:(NSTableView *)table pasteboardWriterForRow:(NSInteger)row { return [NSString stringWithFormat:@"row %ld", (long)row]; }
@end

// rows dragged by the table's own tracking, with the mouse-up queued before it starts
static void TestDragRows(void)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 400, 200) styleMask:NSTitledWindowMask
                                                     backing:NSBackingStoreBuffered defer:NO];
    NSTableView *table = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 200, 200)];
    NSTableColumn *column = [[NSTableColumn alloc] initWithIdentifier:@"c"];
    DragTarget *target = [[DragTarget alloc] initWithFrame:NSMakeRect(200, 0, 200, 200)];
    NSPoint start;

    [column setWidth:180];
    [table addTableColumn:column];
    [table setDataSource:[[RowSource alloc] init]];
    [[window contentView] addSubview:table];
    [[window contentView] addSubview:target];
    [target registerForDraggedTypes:@[ NSPasteboardTypeString ]];
    [table reloadData];
    [window makeKeyAndOrderFront:nil];
    Spin(1.0);

    NSRect row = [table rectOfRow:2];
    start = [table convertPoint:NSMakePoint(40, NSMidY(row)) toView:nil];
    [NSApp postEvent:MouseEvent(NSLeftMouseDown, window, start) atStart:NO];
    [NSApp postEvent:MouseEvent(NSLeftMouseDragged, window, NSMakePoint(start.x + 30, start.y)) atStart:NO];
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, NSMakePoint(300, 80)) atStart:NO];
    Spin(1.0);
    CHECK(target->performed == 1 && [target->received isEqualToString:@"row 2"]);

    // a click selects and drags nothing
    [NSApp postEvent:MouseEvent(NSLeftMouseDown, window, start) atStart:NO];
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, start) atStart:NO];
    Spin(0.5);
    CHECK(target->performed == 1 && [table selectedRow] == 2);
    [window orderOut:nil];
}

// a minimal UCKeyTranslate: one key in one table with dead key states, enough to check the uchr data
static UniChar Translate(CFDataRef data, UInt16 key, UInt32 modifiers, UInt32 *deadState)
{
    const UInt8 *b = CFDataGetBytePtr(data);
    UInt32 modOff = *(const UInt32 *)(b + 20), idxOff = *(const UInt32 *)(b + 24);
    UInt32 recIdx = *(const UInt32 *)(b + 28), termOff = *(const UInt32 *)(b + 32);
    UInt32 m = (modifiers >> 8) & 0xff;
    UInt8 table = m < *(const UInt32 *)(b + modOff + 4) ? b[modOff + 8 + m] : 0;
    UInt32 tableOff = *(const UInt32 *)(b + idxOff + 8 + 4 * table);
    UInt16 output = *(const UInt16 *)(b + tableOff + 2 * key);

    if ((output & 0xc000) == 0x4000 && recIdx != 0) {
        const UInt16 *record = (const UInt16 *)(b + *(const UInt32 *)(b + recIdx + 4 + 4 * (output & 0x3fff)));
        if (*deadState != 0) {
            for (UInt16 i = 0; i < record[2]; i++) {
                if (record[4 + 2 * i] == *deadState) {
                    *deadState = 0;
                    return record[5 + 2 * i];
                }
            }
            UniChar terminator = ((const UInt16 *)(b + termOff + 4))[*deadState - 1];
            *deadState = record[1];
            return terminator;
        }
        *deadState = record[1];
        return record[0];
    }
    *deadState = 0;
    return output;
}

static void TestLayouts(void)
{
    const void *keys[] = { kTISPropertyInputSourceType };
    const void *values[] = { kTISTypeKeyboardLayout };
    CFDictionaryRef query = CFDictionaryCreate(NULL, keys, values, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
    CFArrayRef list = TISCreateInputSourceList(query, false);
    TISInputSourceRef german = NULL, us = NULL, current;
    UInt32 dead = 0;

    CHECK(CFArrayGetCount(list) == 3);
    for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
        TISInputSourceRef source = (TISInputSourceRef)CFArrayGetValueAtIndex(list, i);
        CFStringRef sourceID = TISGetInputSourceProperty(source, kTISPropertyInputSourceID);
        if (CFEqual(sourceID, CFSTR("com.apple.keylayout.German")))
            german = source;
        if (CFEqual(sourceID, CFSTR("com.apple.keylayout.US")))
            us = source;
    }
    CHECK(german != NULL && us != NULL);

    CFDataRef usData = TISGetInputSourceProperty(us, kTISPropertyUnicodeKeyLayoutData);
    CHECK(Translate(usData, 0, optionKey, &dead) == 0xe5);
    dead = 0;
    CHECK(Translate(usData, 14, optionKey, &dead) == 0xffff && dead == 2);
    CHECK(Translate(usData, 14, 0, &dead) == 0xe9 && dead == 0);
    CHECK(Translate(usData, 45, optionKey, &dead) == 0xffff && Translate(usData, 45, 0, &dead) == 0xf1);
    CHECK(Translate(usData, 14, optionKey, &dead) == 0xffff && Translate(usData, 49, 0, &dead) == 0xb4);

    CHECK(TISSelectInputSource(german) == noErr);
    current = TISCopyCurrentKeyboardLayoutInputSource();
    CHECK(CFEqual(TISGetInputSourceProperty(current, kTISPropertyInputSourceID), CFSTR("com.apple.keylayout.German")));
    CFDataRef deData = TISGetInputSourceProperty(current, kTISPropertyUnicodeKeyLayoutData);
    dead = 0;
    CHECK(Translate(deData, 16, 0, &dead) == 'z' && Translate(deData, 6, 0, &dead) == 'y');
    CHECK(Translate(deData, 37, optionKey, &dead) == '@');
    CHECK(Translate(deData, 10, 0, &dead) == 0xffff && Translate(deData, 0, 0, &dead) == 0xe2);
    CFRelease(current);
    CHECK(TISSelectInputSource(us) == noErr);
    CFRelease(list);
    CFRelease(query);
}

// the minimal image has no sync command, so output reaches the disk before the VM is stopped
static void FlushOutput(void)
{
    fflush(stdout);
    fsync(1);
    sync();
}

@interface FrontView : NSView {
@public
    int drawn;
}
@end

@implementation FrontView

- (void)drawRect:(NSRect)rect
{
    drawn++;
}

@end

// a layer change draws the layers again without the views, whatever is in front of them has to follow
static void TestLayerUnderSibling(void)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(80, 80, 200, 120) styleMask:NSTitledWindowMask
                                                     backing:NSBackingStoreBuffered defer:NO];
    NSView *back = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 200, 120)];
    FrontView *front = [[FrontView alloc] initWithFrame:NSMakeRect(10, 10, 40, 40)];
    FrontView *beside = [[FrontView alloc] initWithFrame:NSMakeRect(210, 10, 40, 40)];
    Class layerClass = NSClassFromString(@"CALayer");
    CALayer *layer = [layerClass layer];
    int before, untouched;

    [back setLayer:[layerClass layer]];
    [back setWantsLayer:YES];
    [layer setFrame:CGRectMake(0, 0, 200, 120)];
    [[back layer] addSublayer:layer];
    [[window contentView] addSubview:back];
    [[window contentView] addSubview:front];
    [[window contentView] addSubview:beside];
    [window makeKeyAndOrderFront:nil];
    Spin(1.0);
    before = front->drawn;
    untouched = beside->drawn;
    CHECK(before > 0);
    [layer setBackgroundColor:[[NSColor redColor] CGColor]];
    Spin(1.0);
    CHECK(front->drawn > before);
    CHECK(beside->drawn == untouched);
    [window orderOut:nil];
}

static CGImageRef Square(CGFloat x)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(NULL, 200, 120, 8, 0, space, kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
    CGImageRef image;

    CGContextClearRect(c, CGRectMake(0, 0, 200, 120));
    CGContextSetRGBFillColor(c, 1, 0, 0, 1);
    CGContextFillRect(c, CGRectMake(x, 40, 40, 40));
    image = CGBitmapContextCreateImage(c);
    CGContextRelease(c);
    CGColorSpaceRelease(space);
    return image;
}

// what the window shows where the view is, red pixels in the left and in the right half
static void CountRed(NSView *view, int *left, int *right)
{
    NSBitmapImageRep *rep;

    [[view superview] lockFocus];
    rep = [[[NSBitmapImageRep alloc] initWithFocusedViewRect:[view frame]] autorelease];
    [[view superview] unlockFocus];
    *left = *right = 0;
    for (NSInteger y = 0; y < [rep pixelsHigh]; y++)
        for (NSInteger x = 0; x < [rep pixelsWide]; x++) {
            NSColor *c = [rep colorAtX:x y:y];

            if ([c redComponent] > 0.9 && [c greenComponent] < 0.1)
                ++*(x < [rep pixelsWide] / 2 ? left : right);
        }
}

// where a layer's new contents are clear the window behind has to show, not the contents before
static void clearLayer(void)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(300, 300, 200, 120) styleMask:NSTitledWindowMask
                                                     backing:NSBackingStoreBuffered defer:NO];
    NSView *view = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 200, 120)] autorelease];
    FrontView *behind = [[[FrontView alloc] initWithFrame:NSMakeRect(0, 0, 200, 120)] autorelease];
    CALayer *layer = [NSClassFromString(@"CALayer") layer];
    CGImageRef first = Square(20), second = Square(140);
    int left, right;

    [layer setFrame:CGRectMake(0, 0, 200, 120)];
    [view setLayer:layer];
    [view setWantsLayer:YES];
    [[window contentView] addSubview:behind];
    [[window contentView] addSubview:view];
    [layer setContents:(id)first];
    [window makeKeyAndOrderFront:nil];
    Spin(1.0);
    CountRed(view, &left, &right);
    printf("first contents: red %d left, %d right\n", left, right);
    CHECK(left > 1500 && right == 0);
    [layer setContents:(id)second];
    Spin(1.0);
    CountRed(view, &left, &right);
    printf("second contents: red %d left, %d right\n", left, right);
    CHECK(left == 0 && right > 1500);
    [window orderOut:nil];
    CGImageRelease(first);
    CGImageRelease(second);
}

// milliseconds a layer change takes to reach the window, for a view as large as a browser's
static void layerTime(void)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(20, 40, 1200, 680) styleMask:NSTitledWindowMask
                                                     backing:NSBackingStoreBuffered defer:NO];
    NSView *view = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 1200, 680)] autorelease];
    CALayer *layer = [NSClassFromString(@"CALayer") layer];
    CGImageRef image = Square(20);
    double times[200];

    [layer setFrame:CGRectMake(0, 0, 1200, 680)];
    [layer setContents:(id)image];
    [view setLayer:layer];
    [view setWantsLayer:YES];
    [[window contentView] addSubview:view];
    [window makeKeyAndOrderFront:nil];
    Spin(1.0);
    for (int i = 0; i < 200; i++) {
        double start = CFAbsoluteTimeGetCurrent();

        [(id)view layerContextNeedsDisplay:nil];
        times[i] = (CFAbsoluteTimeGetCurrent() - start) * 1000;
        Spin(0.016);
    }
    qsort_b(times, 200, sizeof(double), ^int(const void *a, const void *b) { return *(double *)a < *(double *)b ? -1 : *(double *)a > *(double *)b; });
    printf("layer change: middle %.2f ms, slowest tenth from %.2f ms, longest %.2f ms\n", times[100], times[180], times[199]);
    [window orderOut:nil];
    CGImageRelease(image);
}

// "not found" is -1 or NSNotFound and has to arrive as such in 64 bits, a float has to arrive as a float
static void TestNumbers(void)
{
    NSMenu *menu = [[NSMenu alloc] initWithTitle:@"numbers"];
    NSMenuItem *item = [menu addItemWithTitle:@"one" action:NULL keyEquivalent:@""];
    NSInteger big = 0x123456789LL, row = 7, column = 7;
    CGFloat fraction = 7;

    CHECK([menu indexOfItemWithRepresentedObject:@"nothing"] == -1);
    CHECK([menu indexOfItemWithTag:big] == -1);
    [item setTag:big];
    CHECK([item tag] == big && [menu indexOfItemWithTag:big] == 0);
    [item setState:NSControlStateValueMixed];
    CHECK([item state] == -1);

    NSButton *button = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 80, 20)];
    [button setTag:big];
    CHECK([button tag] == big && [[button superview] viewWithTag:big] == nil && [button viewWithTag:big] == button);
    NSSlider *slider = [[NSSlider alloc] initWithFrame:NSMakeRect(0, 0, 20, 80)];
    [slider setMaxValue:10];
    [slider setFloatValue:2.5f];
    CHECK([slider floatValue] == 2.5f && [slider doubleValue] == 2.5 && [slider isVertical] == YES);

    NSTabView *tabs = [[NSTabView alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)];
    NSTabViewItem *stranger = [[NSTabViewItem alloc] initWithIdentifier:@"x"];
    CHECK([tabs indexOfTabViewItem:stranger] == NSNotFound);
    NSComboBox *combo = [[NSComboBox alloc] initWithFrame:NSMakeRect(0, 0, 100, 24)];
    CHECK([combo indexOfSelectedItem] == -1 && [combo indexOfItemWithObjectValue:@"x"] == NSNotFound);
    NSTableView *table = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 100, 100)];
    CHECK([table selectedRow] == -1 && [table clickedRow] == -1 && [table rowAtPoint:NSMakePoint(5, 5)] == -1);

    NSMatrix *matrix = [[NSMatrix alloc] initWithFrame:NSMakeRect(0, 0, 100, 100) mode:NSRadioModeMatrix cellClass:[NSButtonCell class]
                                          numberOfRows:3 numberOfColumns:2];
    [matrix getNumberOfRows:&row columns:&column];
    CHECK(row == 3 && column == 2);
    CHECK([matrix getRow:&row column:&column ofCell:[matrix cellAtRow:2 column:1]] && row == 2 && column == 1);

    NSTextView *text = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)];
    [text setString:@"words in a row"];
    [[text layoutManager] glyphIndexForPoint:NSMakePoint(20, 5) inTextContainer:[text textContainer] fractionOfDistanceThroughGlyph:&fraction];
    CHECK(fraction >= 0 && fraction <= 1);

    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:4 pixelsHigh:4 bitsPerSample:8 samplesPerPixel:4
                                                                      hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace
                                                                   bytesPerRow:0 bitsPerPixel:0];
    [rep setColor:[NSColor colorWithCalibratedRed:1 green:0.4 blue:0.2 alpha:1] atX:2 y:1];
    const unsigned char *at = [rep bitmapData] + [rep bytesPerRow] + 2 * [rep bitsPerPixel] / 8;
    CHECK(at[0] == 255 && at[1] == 102 && at[2] == 51 && at[3] == 255);
    NSColor *color = [rep colorAtX:2 y:1];
    CHECK(fabs([color redComponent] - 1) < 0.01 && fabs([color greenComponent] - 0.4) < 0.01 && fabs([color blueComponent] - 0.2) < 0.01);
    CHECK([rep colorAtX:4 y:0] == nil);
}

// layout guides take a share of the space and hold constraints like a view
static void TestGuides(void)
{
    NSView *box = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 100)] autorelease];
    NSView *left = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)] autorelease];
    NSView *right = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)] autorelease];
    NSLayoutGuide *gap = [[[NSLayoutGuide alloc] init] autorelease];
    NSWindow *window;

    for (NSView *view in @[ left, right ]) {
        [view setTranslatesAutoresizingMaskIntoConstraints:NO];
        [box addSubview:view];
    }
    CHECK([gap owningView] == nil && [gap topAnchor] == [gap topAnchor]);
    [gap setIdentifier:@"gap"];
    [box addLayoutGuide:gap];
    CHECK([gap owningView] == box && [[box layoutGuides] isEqual:@[ gap ]] && [gap hasAmbiguousLayout]);
    [NSLayoutConstraint activateConstraints:@[
        [[left leadingAnchor] constraintEqualToAnchor:[box leadingAnchor] constant:5], [[left widthAnchor] constraintEqualToConstant:50],
        [[gap leadingAnchor] constraintEqualToAnchor:[left trailingAnchor]], [[gap widthAnchor] constraintEqualToConstant:40],
        [[right leadingAnchor] constraintEqualToAnchor:[gap trailingAnchor]], [[right widthAnchor] constraintEqualToConstant:60],
        [[gap topAnchor] constraintEqualToAnchor:[box topAnchor]], [[gap bottomAnchor] constraintEqualToAnchor:[box bottomAnchor]],
    ]];
    [box layoutSubtreeIfNeeded];
    CHECK(NSEqualRects([gap frame], NSMakeRect(55, 0, 40, 100)));
    CHECK(NSMinX([right frame]) == 95 && NSWidth([right frame]) == 60);
    CHECK(![gap hasAmbiguousLayout] && [[gap constraintsAffectingLayoutForOrientation:NSLayoutConstraintOrientationHorizontal] count] == 3);
    NSUInteger before = [[box constraints] count];
    [box removeLayoutGuide:gap];
    CHECK([gap owningView] == nil && [[box layoutGuides] count] == 0 && [[box constraints] count] == before - 5);

    window = [[[NSWindow alloc] initWithContentRect:NSMakeRect(60, 60, 200, 100) styleMask:NSTitledWindowMask | NSFullSizeContentViewWindowMask
                                            backing:NSBackingStoreBuffered defer:NO] autorelease];
    NSView *content = [window contentView];
    NSView *inside = [[[NSView alloc] initWithFrame:NSZeroRect] autorelease];
    [inside setTranslatesAutoresizingMaskIntoConstraints:NO];
    [content addSubview:inside];
    [[[inside topAnchor] constraintEqualToAnchor:[[window contentLayoutGuide] topAnchor]] setActive:YES];
    [[[inside heightAnchor] constraintEqualToConstant:20] setActive:YES];
    [content layoutSubtreeIfNeeded];
    // the content view goes under the title bar, the guide does not
    CHECK(NSMaxY([inside frame]) == NSMaxY([content convertRect:[window contentLayoutRect] fromView:nil]));
    CHECK(NSMaxY([inside frame]) < NSMaxY([content bounds]));
    CHECK(NSEqualRects([[content safeAreaLayoutGuide] frame], [content safeAreaRect]));
}

@interface Promiser : NSObject <NSFilePromiseProviderDelegate> {
@public
    int written;
    BOOL fail;
}
@end

@implementation Promiser
- (NSString *)filePromiseProvider:(NSFilePromiseProvider *)provider fileNameForType:(NSString *)type
{
    return [provider userInfo];
}
- (void)filePromiseProvider:(NSFilePromiseProvider *)provider writePromiseToURL:(NSURL *)url completionHandler:(void (^)(NSError *))done
{
    written++;
    if (fail)
        done([NSError errorWithDomain:NSCocoaErrorDomain code:NSFileWriteNoPermissionError userInfo:nil]);
    else
        done([[provider userInfo] writeToURL:url atomically:YES encoding:NSUTF8StringEncoding error:NULL] ? nil
             : [NSError errorWithDomain:NSCocoaErrorDomain code:NSFileWriteUnknownError userInfo:nil]);
}
@end

static NSString *PromiseDirectory(void)
{
    NSString *path = [NSTemporaryDirectory() stringByAppendingPathComponent:[[NSUUID UUID] UUIDString]];

    [[NSFileManager defaultManager] createDirectoryAtPath:path withIntermediateDirectories:YES attributes:nil error:NULL];
    return path;
}

static void TestPromises(void)
{
    Promiser *delegate = [[[Promiser alloc] init] autorelease];
    NSPasteboard *board = [NSPasteboard pasteboardWithName:@"PDPromiseTest"];
    NSMutableArray *writers = [NSMutableArray array], *results = [NSMutableArray array];
    NSString *directory = PromiseDirectory();

    for (NSString *name in @[ @"one.txt", @"two.txt" ]) {
        NSFilePromiseProvider *provider = [[[NSFilePromiseProvider alloc] initWithFileType:@"public.plain-text" delegate:delegate] autorelease];
        [provider setUserInfo:name];
        [writers addObject:provider];
    }
    [board clearContents];
    CHECK([board writeObjects:writers]);
    CHECK([board availableTypeFromArray:[NSFilePromiseReceiver readableDraggedTypes]] != nil);
    NSArray *receivers = [board readObjectsForClasses:@[ [NSFilePromiseReceiver class], [NSURL class] ] options:nil];
    CHECK([receivers count] == 2 && [[[receivers firstObject] fileTypes] isEqual:@[ @"public.plain-text" ]]);
    CHECK([[[receivers firstObject] fileNames] count] == 0 && delegate->written == 0);
    // a file of that name stays as it is
    [@"old" writeToFile:[directory stringByAppendingPathComponent:@"one.txt"] atomically:YES encoding:NSUTF8StringEncoding error:NULL];
    for (NSFilePromiseReceiver *receiver in receivers)
        [receiver receivePromisedFilesAtDestination:[NSURL fileURLWithPath:directory] options:@{} operationQueue:[NSOperationQueue mainQueue]
                                             reader:^(NSURL *url, NSError *error) { [results addObject:error ? (id)error : [url lastPathComponent]]; }];
    CHECK([[[receivers firstObject] fileNames] isEqual:@[ @"one 2.txt" ]]);
    CHECK(delegate->written == 0);
    Spin(0.5);
    CHECK([results isEqual:(@[ @"one 2.txt", @"two.txt" ])]);
    CHECK([[NSString stringWithContentsOfFile:[directory stringByAppendingPathComponent:@"one.txt"] encoding:NSUTF8StringEncoding error:NULL] isEqual:@"old"]);
    CHECK([[NSString stringWithContentsOfFile:[directory stringByAppendingPathComponent:@"two.txt"] encoding:NSUTF8StringEncoding error:NULL] isEqual:@"two.txt"]);

    delegate->fail = YES;
    [results removeAllObjects];
    [[receivers lastObject] receivePromisedFilesAtDestination:[NSURL fileURLWithPath:directory] options:@{} operationQueue:[NSOperationQueue mainQueue]
                                                       reader:^(NSURL *url, NSError *error) { [results addObject:error ?: (id)@"no error"]; }];
    Spin(0.5);
    CHECK([results count] == 1 && [[results firstObject] isKindOfClass:[NSError class]] && [[results firstObject] code] == NSFileWriteNoPermissionError);
}

// answers a request as another process does when its delegate names no usable file
@interface Refuser : NSObject
@end

@implementation Refuser
- (void)asked:(NSNotification *)note
{
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"org.puredarwin.file-promise.reply" object:[[note userInfo] objectForKey:@"reply"]
        userInfo:@{ @"done" : @"", @"domain" : NSCocoaErrorDomain, @"code" : @(NSFileWriteInvalidFileNameError) } deliverImmediately:YES];
}
@end

static void TestRefusal(void)
{
    NSString *type = [[NSFilePromiseReceiver readableDraggedTypes] firstObject];
    Refuser *refuser = [[[Refuser alloc] init] autorelease];
    NSDate *start = [NSDate date];
    __block int answers = 0;

    [[NSDistributedNotificationCenter defaultCenter] addObserver:refuser selector:@selector(asked:) name:@"org.puredarwin.file-promise.request" object:nil];
    @autoreleasepool {
        NSArray *promise = @[ @{ @"token" : @"of another process", @"type" : @"public.data", @"pid" : @1 } ];
        NSFilePromiseReceiver *receiver = [[[NSFilePromiseReceiver alloc] initWithPasteboardPropertyList:promise ofType:type] autorelease];
        [receiver receivePromisedFilesAtDestination:[NSURL fileURLWithPath:PromiseDirectory()] options:@{} operationQueue:[NSOperationQueue mainQueue]
                                             reader:^(NSURL *url, NSError *error) { answers += error != nil; }];
    }
    CHECK([[NSDate date] timeIntervalSinceDate:start] < 5);
    Spin(0.5);
    CHECK(answers == 1);
    [[NSDistributedNotificationCenter defaultCenter] removeObserver:refuser];
}

// one process promises, the other takes the file
static void PromiseOut(void)
{
    static Promiser *delegate;
    NSFilePromiseProvider *provider;

    delegate = [[Promiser alloc] init];
    provider = [[[NSFilePromiseProvider alloc] initWithFileType:@"public.plain-text" delegate:delegate] autorelease];
    [provider setUserInfo:@"far.txt"];
    id list = [provider pasteboardPropertyListForType:[[provider writableTypesForPasteboard:[NSPasteboard pasteboardWithName:@"PDPromiseFar"]] firstObject]];
    [[NSPropertyListSerialization dataWithPropertyList:list format:NSPropertyListXMLFormat_v1_0 options:0 error:NULL]
        writeToFile:@"/tmp/pd-promise.plist" atomically:YES];
    Spin(20);
    printf("promiser wrote %d\n", delegate->written);
}

static void PromiseIn(void)
{
    NSString *directory = PromiseDirectory();
    NSString *type = [[NSFilePromiseReceiver readableDraggedTypes] firstObject];
    __block NSString *name = nil;

    for (int pass = 0; pass < 2; pass++) {
        NSFilePromiseReceiver *receiver = [[[NSFilePromiseReceiver alloc] initWithPasteboardPropertyList:[NSData dataWithContentsOfFile:@"/tmp/pd-promise.plist"]
                                                                                                  ofType:type] autorelease];
        __block NSError *problem = nil;
        name = nil;
        [receiver receivePromisedFilesAtDestination:[NSURL fileURLWithPath:directory] options:@{} operationQueue:[NSOperationQueue mainQueue]
                                             reader:^(NSURL *url, NSError *error) { name = [[url lastPathComponent] copy]; problem = [error retain]; }];
        if (pass == 0)
            CHECK([[receiver fileNames] isEqual:@[ @"far.txt" ]]);
        Spin(2);
        if (pass == 0)
            CHECK([name isEqual:@"far.txt"] && problem == nil);
        else
            CHECK(problem != nil && [[receiver fileNames] count] == 0);
    }
    CHECK([[NSString stringWithContentsOfFile:[directory stringByAppendingPathComponent:@"far.txt"] encoding:NSUTF8StringEncoding error:NULL] isEqual:@"far.txt"]);
}

// the drawn system images side by side, to look at
static void ShowImages(void)
{
    NSArray *names = @[ NSImageNameStatusAvailable, NSImageNameStatusPartiallyAvailable, NSImageNameStatusUnavailable, NSImageNameStatusNone,
                        NSImageNameMenuOnStateTemplate, NSImageNameMenuMixedStateTemplate, NSImageNameListViewTemplate, NSImageNameIconViewTemplate,
                        NSImageNameColumnViewTemplate, NSImageNameFlowViewTemplate, NSImageNameHomeTemplate, NSImageNameGoBackTemplate,
                        NSImageNameGoForwardTemplate, NSImageNameSlideshowTemplate, NSImageNameRevealFreestandingTemplate, NSImageNameQuickLookTemplate,
                        NSImageNameShareTemplate, NSImageNameColorPanel, NSImageNameFontPanel, NSImageNameUserAccounts, NSImageNameUserGuest ];
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(80, 80, 420, 180) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO];

    for (NSUInteger i = 0; i < [names count]; i++) {
        NSImageView *view = [[[NSImageView alloc] initWithFrame:NSMakeRect(10 + (i % 7) * 58, 120 - (i / 7) * 55, 40, 40)] autorelease];
        [view setImage:[NSImage imageNamed:[names objectAtIndex:i]]];
        [[window contentView] addSubview:view];
    }
    [window makeKeyAndOrderFront:nil];
    Spin(20);
}

static int occlusionChanges;

@interface OcclusionWatcher : NSObject
@end
@implementation OcclusionWatcher
- (void)changed:(NSNotification *)note
{
    occlusionChanges++;
}
@end

// names, images and small classes apps bind at launch
static void TestNames(void)
{
    for (NSString *name in @[ NSImageNameListViewTemplate, NSImageNameColorPanel, NSImageNameFontPanel, NSImageNameUserAccounts,
                              NSImageNameStatusPartiallyAvailable, NSImageNameStatusAvailable, NSImageNameStatusUnavailable, NSImageNameStatusNone,
                              NSImageNameMenuOnStateTemplate, NSImageNameIconViewTemplate, NSImageNameHomeTemplate, NSImageNameShareTemplate ]) {
        NSImage *image = [NSImage imageNamed:name];
        CHECK(image != nil && [image size].width > 0 && [image isTemplate] == [name hasSuffix:@"Template"]);
        if (image == nil)
            printf("no image %s\n", [name UTF8String]);
    }
    CHECK([NSImage imageNamed:NSImageNameColorPanel] == [NSImage imageNamed:NSImageNameColorPanel]);
    CHECK([NSTextEncodingNameDocumentOption isEqualToString:@"TextEncodingName"] && [NSContentObjectBinding isEqualToString:@"contentObject"]);

    NSBitmapImageRep *bitmap = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:8 pixelsHigh:8 bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES
                                                                          isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:0 bitsPerPixel:0] autorelease];
    NSGraphicsContext *context = [NSGraphicsContext graphicsContextWithAttributes:@{ NSGraphicsContextDestinationAttributeName : bitmap }];
    CHECK(context != nil && [[context attributes] objectForKey:NSGraphicsContextDestinationAttributeName] == bitmap);
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:context];
    [[NSColor redColor] set];
    NSRectFill(NSMakeRect(0, 0, 8, 8));
    [NSGraphicsContext restoreGraphicsState];
    CHECK([[bitmap colorAtX:4 y:4] redComponent] > 0.9);
    CHECK([NSGraphicsContext graphicsContextWithAttributes:@{ NSGraphicsContextDestinationAttributeName : @"a.pdf" }] == nil);

    NSSpeechSynthesizer *speech = [[[NSSpeechSynthesizer alloc] init] autorelease];
    NSError *error = nil;
    CHECK([speech setObject:@60 forProperty:NSSpeechPitchBaseProperty error:&error] && [[speech objectForProperty:NSSpeechPitchBaseProperty error:&error] intValue] == 60);
    CHECK([speech setObject:nil forProperty:NSSpeechResetProperty error:&error] && [[speech objectForProperty:NSSpeechPitchBaseProperty error:&error] intValue] != 60);
    CHECK([[[speech objectForProperty:NSSpeechStatusProperty error:&error] objectForKey:NSSpeechStatusOutputBusy] boolValue] == NO && error == nil);
    CHECK(![speech setObject:@"x" forProperty:NSSpeechNumberModeProperty error:&error] && error != nil);
    error = nil;
    CHECK([speech objectForProperty:NSSpeechPhonemeSymbolsProperty error:&error] == nil && error != nil);

    NSTreeNode *root = [NSTreeNode treeNodeWithRepresentedObject:nil];
    for (NSString *name in @[ @"b", @"c", @"a" ])
        [[root mutableChildNodes] addObject:[NSTreeNode treeNodeWithRepresentedObject:name]];
    NSTreeNode *last = [[root childNodes] lastObject];
    CHECK([last parentNode] == root && [[last indexPath] isEqual:[NSIndexPath indexPathWithIndex:2]] && [last isLeaf] && ![root isLeaf]);
    [root sortWithSortDescriptors:@[ [NSSortDescriptor sortDescriptorWithKey:@"self" ascending:YES] ] recursively:YES];
    CHECK([[[root childNodes] valueForKey:@"representedObject"] isEqual:(@[ @"a", @"b", @"c" ])] && [root descendantNodeAtIndexPath:[last indexPath]] == last);
    [[[[root childNodes] lastObject] mutableChildNodes] addObject:last];
    CHECK([[root childNodes] count] == 2 && [[last indexPath] length] == 2 && [root descendantNodeAtIndexPath:[NSIndexPath indexPathWithIndex:9]] == nil);

    OcclusionWatcher *watcher = [[OcclusionWatcher alloc] init];
    [[NSNotificationCenter defaultCenter] addObserver:watcher selector:@selector(changed:) name:NSApplicationDidChangeOcclusionStateNotification object:NSApp];
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(60, 60, 200, 100) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO];
    [window setReleasedWhenClosed:NO];
    [window makeKeyAndOrderFront:nil];
    Spin(0.5);
    CHECK([NSApp occlusionState] & (1 << 1));
    int shown = occlusionChanges;
    [window orderOut:nil];
    Spin(0.5);
    CHECK(occlusionChanges == shown + 1 && !([NSApp occlusionState] & (1 << 1)));
    [[NSNotificationCenter defaultCenter] removeObserver:watcher];

    NSTextField *field = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 50, 20)] autorelease];
    [field setContentType:NSTextContentTypePassword];
    CHECK([[field contentType] isEqualToString:NSTextContentTypePassword]);
}

// two fingers turning, as a trackpad would report it
@interface PDTurn : NSEvent {
@public
    float degrees;
    NSEventPhase where;
}
@end
@implementation PDTurn
- (float)rotation { return degrees; }
- (NSEventPhase)phase { return where; }
@end
@interface PDTurnTarget : NSObject {
@public
    CGFloat last;
    int calls;
}
@end
@implementation PDTurnTarget
- (void)turned:(NSRotationGestureRecognizer *)sender { calls++, last = [sender rotation]; }
@end

static void search(void)
{
    NSObject *handler = [[NSObject new] autorelease];
    NSRange found;

    [NSApp registerUserInterfaceItemSearchHandler:(id)handler];
    [NSApp registerUserInterfaceItemSearchHandler:(id)handler];
    [NSApp unregisterUserInterfaceItemSearchHandler:(id)handler];
    [NSApp unregisterUserInterfaceItemSearchHandler:(id)handler];
    CHECK([NSApp searchString:@"CAFE" inUserInterfaceItemString:@"The caf\u00e9" searchRange:NSMakeRange(0, 8) foundRange:&found] && found.location == 4 && found.length == 4);
    CHECK(![NSApp searchString:@"the" inUserInterfaceItemString:@"The cafe" searchRange:NSMakeRange(1, 7) foundRange:NULL]);
    CHECK([NSAntialiasThresholdChangedNotification length] > 0);
}

// a menu that counts what is made of it, an app's subclass may not stand a copy made behind its back
static int menusGone, menuCopies;

@interface CountedMenu : NSMenu
@end

@implementation CountedMenu
- (id)copyWithZone:(NSZone *)zone
{
    menuCopies++;
    return [super copyWithZone:zone];
}
- (void)dealloc
{
    menusGone++;
    [super dealloc];
}
@end

@interface NSSearchField (DocumentedProperties)
- (NSMenu *)searchMenuTemplate;
- (void)setSearchMenuTemplate:(NSMenu *)menu;
- (NSInteger)maximumRecents;
- (void)setMaximumRecents:(NSInteger)value;
@end

static void menus(void)
{
    NSMenu *before = [[NSApp mainMenu] retain];
    CountedMenu *bar = [[CountedMenu alloc] initWithTitle:@"Bar"], *file = [[CountedMenu alloc] initWithTitle:@"File"];

    [[bar addItemWithTitle:@"File" action:NULL keyEquivalent:@""] setSubmenu:file];
    [file addItemWithTitle:@"Open" action:@selector(open:) keyEquivalent:@"o"];
    [file addItem:[NSMenuItem separatorItem]];
    NSInteger tag = [[file itemAtIndex:0] tag];
    [NSApp setMainMenu:bar];
    Spin(0.5);
    CHECK(menuCopies == 0 && menusGone == 0);
    CHECK([[file itemAtIndex:0] action] == @selector(open:));
    CHECK([[file itemAtIndex:0] tag] == tag);
    CHECK([[file itemAtIndex:1] isSeparatorItem]);
    [NSApp setMainMenu:before];
    [before release];
    [file release];
    [bar release];
}

// FLTK answers each old call with the new one
@interface CrossedWindow : NSWindow
@end

@implementation CrossedWindow
- (NSPoint)convertBaseToScreen:(NSPoint)point { return [self convertRectToScreen:NSMakeRect(point.x, point.y, 0, 0)].origin; }
- (NSPoint)convertScreenToBase:(NSPoint)point { return [self convertRectFromScreen:NSMakeRect(point.x, point.y, 0, 0)].origin; }
@end

static int linkCalls;

static int linkCallback(void *link, const void *now, const void *out, uint64_t in, uint64_t *flags, void *context)
{
    linkCalls++;
    return 0;
}

// the last release of a running link ends its callbacks, SDL counts on it
static void displayLinks(void)
{
    void *cv = dlopen("/System/Library/Frameworks/CoreVideo.framework/CoreVideo", RTLD_LAZY), *link = NULL;
    int (*create)(void **) = dlsym(cv, "CVDisplayLinkCreateWithActiveCGDisplays");
    int (*set)(void *, void *, void *) = dlsym(cv, "CVDisplayLinkSetOutputCallback");
    int (*start)(void *) = dlsym(cv, "CVDisplayLinkStart"), (*stop)(void *) = dlsym(cv, "CVDisplayLinkStop");
    void (*release)(void *) = dlsym(cv, "CVDisplayLinkRelease");
    int calls;

    CHECK(create(&link) == 0 && set(link, linkCallback, NULL) == 0 && start(link) == 0);
    usleep(200000);
    CHECK(linkCalls > 3 && start(link) != 0 && stop(link) == 0 && stop(link) != 0);
    calls = linkCalls;
    usleep(100000);
    CHECK(linkCalls == calls && start(link) == 0);
    usleep(100000);
    release(link);
    CHECK(linkCalls > calls);
    calls = linkCalls;
    usleep(100000);
    CHECK(linkCalls == calls);
}

@interface NSObject (NotDeclaredYet)
- (BOOL)allowsDisplayModeCustomization;
- (void)setAllowsDisplayModeCustomization:(BOOL)allows;
@end

@protocol TimedBuffer
- (id)newCommandQueue;
- (id)commandBuffer;
- (void)commit;
- (void)waitUntilCompleted;
- (NSUInteger)status;
- (CFTimeInterval)GPUStartTime;
- (CFTimeInterval)GPUEndTime;
- (CFTimeInterval)kernelStartTime;
- (CFTimeInterval)kernelEndTime;
@end

static double hostTime(void)
{
    return (double)clock_gettime_nsec_np(CLOCK_UPTIME_RAW) / 1e9;
}

static void metalTimes(void)
{
    void *metal = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_LAZY);
    id (*create)(void) = dlsym(metal, "MTLCreateSystemDefaultDevice");
    id device = create ? create() : nil, queue = [device newCommandQueue], buffer = [(id<TimedBuffer>)queue commandBuffer];
    double before = hostTime();

    CHECK(buffer && [buffer GPUStartTime] == 0 && [buffer GPUEndTime] == 0 && [buffer kernelEndTime] == 0);
    [(id<TimedBuffer>)buffer commit];
    [(id<TimedBuffer>)buffer waitUntilCompleted];
    CHECK([buffer kernelStartTime] >= before && [buffer kernelEndTime] >= [buffer kernelStartTime]);
    CHECK([buffer GPUStartTime] >= [buffer kernelEndTime] && [buffer GPUEndTime] >= [buffer GPUStartTime]);
    CHECK([buffer GPUEndTime] <= hostTime());
    [queue release];
}

typedef struct { double red, green, blue, alpha; } PassColor;

@interface NSObject (MetalByName)
+ (id)texture2DDescriptorWithPixelFormat:(NSUInteger)format width:(NSUInteger)width height:(NSUInteger)height mipmapped:(BOOL)mipmapped;
+ (id)renderPassDescriptor;
- (void)setUsage:(NSUInteger)usage;
- (id)colorAttachments;
- (id)objectAtIndexedSubscript:(NSUInteger)index;
- (void)setTexture:(id)texture;
- (void)setLoadAction:(NSUInteger)action;
- (void)setClearColor:(PassColor)color;
- (id)newTextureWithDescriptor:(id)descriptor iosurface:(void *)surface plane:(NSUInteger)plane;
- (id)renderCommandEncoderWithDescriptor:(id)descriptor;
- (id)newSharedEvent;
- (void)encodeSignalEvent:(id)event value:(uint64_t)value;
- (void)encodeWaitForEvent:(id)event value:(uint64_t)value;
- (uint64_t)signaledValue;
- (void)setSignaledValue:(uint64_t)value;
- (id)initWithFrame:(CGRect)frame;
- (void)render;
@end

@interface RedrawCounter : NSObject {
@public
    int asked;
}
@end

@implementation RedrawCounter
- (void)layerContextNeedsDisplay:(id)context
{
    ++asked;
    [context render];
}
@end

// a layer shows a surface as soon as the work that fills it was committed: it is drawn again once the pixels are there.
// The surface is large so that copying it takes longer than a signal
static void surfaces(void)
{
    void *metal = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_LAZY);
    void *lib = dlopen("/System/Library/Frameworks/IOSurface.framework/IOSurface", RTLD_LAZY);
    id (*createDevice)(void) = dlsym(metal, "MTLCreateSystemDefaultDevice");
    void *(*create)(NSDictionary *) = dlsym(lib, "IOSurfaceCreate");
    uint32_t (*seed)(void *) = dlsym(lib, "IOSurfaceGetSeed");
    unsigned *(*base)(void *) = dlsym(lib, "IOSurfaceGetBaseAddress");
    NSNumber *side = [NSNumber numberWithInt:2048], *four = [NSNumber numberWithInt:4], *bgra = [NSNumber numberWithUnsignedInt:'BGRA'];
    void *surface = create([NSDictionary dictionaryWithObjectsAndKeys:side, @"IOSurfaceWidth", side, @"IOSurfaceHeight",
                                                                      four, @"IOSurfaceBytesPerElement", bgra, @"IOSurfacePixelFormat", nil]);
    id device = createDevice(), queue = [device newCommandQueue], buffer = [(id<TimedBuffer>)queue commandBuffer], event = [device newSharedEvent];
    id descriptor = [NSClassFromString(@"MTLTextureDescriptor") texture2DDescriptorWithPixelFormat:80 width:2048 height:2048 mipmapped:NO];
    id pass = [NSClassFromString(@"MTLRenderPassDescriptor") renderPassDescriptor], color = [[pass colorAttachments] objectAtIndexedSubscript:0];
    RedrawCounter *counter = [[RedrawCounter new] autorelease];
    CALayer *layer = [NSClassFromString(@"CALayer") layer];
    id context = [[NSClassFromString(@"CALayerContext") alloc] initWithFrame:CGRectMake(0, 0, 16, 16)];
    uint32_t before = seed(surface);

    [layer setFrame:CGRectMake(0, 0, 16, 16)];
    [layer setContents:(id)surface];
    [context setLayer:layer];
    [context render];
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.2]];
    [context setDelegate:counter];
    [descriptor setUsage:5];
    [color setTexture:[[device newTextureWithDescriptor:descriptor iosurface:surface plane:0] autorelease]];
    [color setLoadAction:2];
    [color setClearColor:(PassColor){ 1, 0, 0, 1 }];
    [[buffer renderCommandEncoderWithDescriptor:pass] endEncoding];
    [buffer encodeSignalEvent:event value:1];
    [(id<TimedBuffer>)buffer commit];
    while ([event signaledValue] < 1)
        usleep(50);
    CHECK(seed(surface) != before && base(surface)[0] == 0xffff0000);
    [(id<TimedBuffer>)buffer waitUntilCompleted];
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.5]];
    CHECK(counter->asked == 1);
    [context setDelegate:nil];
    [context release];
    [event release];
    [queue release];
    CFRelease(surface);
}

static BOOL Completed(id buffer)
{
    for (int i = 0; i < 300 && [buffer status] != 4; i++)
        usleep(10000);
    return [buffer status] == 4;
}

// the name SWT gives an app: the menu bar's first menu, NSRunningApplication and other processes show it
static void processName(void)
{
    OSStatus (*set)(const ProcessSerialNumber *, const char *) = dlsym(dlopen("/System/Library/Frameworks/ApplicationServices.framework/ApplicationServices", RTLD_LAZY), "CPSSetProcessName");
    ProcessSerialNumber me = { 0, 2 }, other = { 0, 77 };
    NSRunningApplication *app = [NSRunningApplication currentApplication];
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@"Main"] autorelease];
    char name[64] = "";

    [[menu addItemWithTitle:@"Placeholder" action:NULL keyEquivalent:@""] setSubmenu:[[[NSMenu alloc] initWithTitle:@"Placeholder"] autorelease]];
    [NSApp setMainMenu:menu];
    CHECK([[app localizedName] isEqual:@"akff2"] && [[[menu itemAtIndex:0] title] isEqual:@"akff2"]);
    CHECK(set != NULL && set(&other, "Nobody") != noErr && set(&me, NULL) != noErr);
    CHECK([[app localizedName] isEqual:@"akff2"]);
    CHECK(set(&me, "Caf\xc3\xa9 Editor") == noErr);
    CHECK([[[menu itemAtIndex:0] title] isEqual:[NSString stringWithUTF8String:"Caf\xc3\xa9 Editor"]]);
    CHECK([[app localizedName] isEqual:[[menu itemAtIndex:0] title]]);
    // the kernel takes 31 bytes, a character is never cut in half
    CHECK(set(&me, "A name of thirty bytes exactly\xc3\xa9\xc3\xa9") == noErr);
    CHECK(proc_name(getpid(), name, sizeof(name)) == 30 && !strcmp(name, "A name of thirty bytes exactly"));
    [NSApp setMainMenu:menu];
    CHECK([[[menu itemAtIndex:0] title] length] == 32);
}

@interface LinkDelegate : NSObject {
@public
    id clicked;
    NSUInteger where;
}
@end

@implementation LinkDelegate
- (BOOL)textView:(NSTextView *)view clickedOnLink:(id)link atIndex:(NSUInteger)index
{
    clicked = link, where = index;
    return YES;
}
@end

static int CountColor(NSView *view, BOOL red)
{
    NSBitmapImageRep *rep = [view bitmapImageRepForCachingDisplayInRect:[view bounds]];
    int n = 0;

    [view cacheDisplayInRect:[view bounds] toBitmapImageRep:rep];
    for (NSInteger y = 0; y < [rep pixelsHigh]; y++)
        for (NSInteger x = 0; x < [rep pixelsWide]; x++) {
            NSColor *c = [[rep colorAtX:x y:y] colorUsingColorSpaceName:NSCalibratedRGBColorSpace];
            CGFloat on = red ? [c redComponent] : [c blueComponent], off = red ? [c blueComponent] : [c redComponent];
            n += [c alphaComponent] > 0.5 && on > off + 0.3;
        }
    return n;
}

// SWT reads and sets the title of every item of the app menu, separators too
static void separators(void)
{
    NSMenuItem *line = [NSMenuItem separatorItem];

    CHECK([line isSeparatorItem] && [[line title] isEqual:@""] && [[line keyEquivalent] isEqual:@""]);
    [line setTitle:[[line title] stringByReplacingOccurrencesOfString:@"%@" withString:@"x"]];
    CHECK([line isSeparatorItem]);
    [line setTitle:@"Text"];
    CHECK([line isSeparatorItem] && [[[line copy] autorelease] isSeparatorItem]);
    CHECK([[NSKeyedUnarchiver unarchiveObjectWithData:[NSKeyedArchiver archivedDataWithRootObject:line]] isSeparatorItem]);
    CHECK(![[[[NSMenuItem alloc] initWithTitle:@"" action:NULL keyEquivalent:@""] autorelease] isSeparatorItem]);

    // SWT puts a subclass with one more ivar on the live app menu and delegates it to itself
    NSMenu *bar = [[[NSMenu alloc] initWithTitle:@""] autorelease], *old = [[[NSApp mainMenu] retain] autorelease];
    NSMenu *app = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    [app addItemWithTitle:@"One" action:NULL keyEquivalent:@""];
    [bar setSubmenu:app forItem:[bar addItemWithTitle:@"" action:NULL keyEquivalent:@""]];
    [NSApp setMainMenu:bar];
    Class live = objc_allocateClassPair([NSMenu class], "PDLiveMenu", 0);
    class_addIvar(live, "widget", sizeof(void *), 3, "*");
    objc_registerClassPair(live);
    app = [[bar itemAtIndex:0] submenu];
    printf("menu %zu, with ivar %zu, room %zu\n", class_getInstanceSize([NSMenu class]), class_getInstanceSize(live), malloc_size(app));
    CHECK(malloc_size(app) >= class_getInstanceSize(live));
    object_setClass(app, live);
    [app setDelegate:(id)app];
    CHECK([app numberOfItems] == 1);
    Spin(0.5);
    CHECK([app numberOfItems] == 1);
    if (old)
        [NSApp setMainMenu:old];
}

// links are drawn with linkTextAttributes, a click on one reaches the delegate
static void links(void)
{
    NSWindow *window = [[[NSWindow alloc] initWithContentRect:NSMakeRect(200, 200, 300, 100) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO] autorelease];
    NSTextView *view = [[[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 300, 100)] autorelease];
    LinkDelegate *delegate = [[[LinkDelegate alloc] init] autorelease];
    NSURL *url = [NSURL URLWithString:@"https://example.org/"];
    NSMutableAttributedString *text = [[[NSMutableAttributedString alloc] initWithString:@"MMMM plain" attributes:[NSDictionary dictionaryWithObjectsAndKeys:[NSFont systemFontOfSize:20], NSFontAttributeName, [NSColor blackColor], NSForegroundColorAttributeName, nil]] autorelease];

    [window setReleasedWhenClosed:NO];
    [window setContentView:view];
    [view setDelegate:(id)delegate];
    [text addAttribute:NSLinkAttributeName value:url range:NSMakeRange(0, 4)];
    [view setDrawsBackground:NO];
    [[view textStorage] setAttributedString:text];
    CHECK([[view linkTextAttributes] objectForKey:NSForegroundColorAttributeName] != nil && [[[view linkTextAttributes] objectForKey:NSUnderlineStyleAttributeName] intValue] == NSUnderlineStyleSingle);
    CHECK([[view markedTextAttributes] objectForKey:NSUnderlineStyleAttributeName] != nil);
    CHECK(CountColor(view, NO) > 40 && CountColor(view, YES) == 0);
    [view setLinkTextAttributes:[NSDictionary dictionaryWithObject:[NSColor redColor] forKey:NSForegroundColorAttributeName]];
    CHECK(CountColor(view, YES) > 40 && CountColor(view, NO) == 0);
    [window orderFront:nil];
    NSRect glyph = [[view layoutManager] boundingRectForGlyphRange:NSMakeRange(1, 1) inTextContainer:[view textContainer]];
    NSPoint at = [view convertPoint:NSMakePoint(NSMidX(glyph) + [view textContainerInset].width, NSMidY(glyph) + [view textContainerInset].height) toView:nil];
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, at) atStart:NO];
    [view mouseDown:MouseEvent(NSLeftMouseDown, window, at)];
    CHECK([delegate->clicked isEqual:url] && delegate->where == 1);
    delegate->clicked = nil;
    at.x = [view convertPoint:NSMakePoint(NSMidX([[view layoutManager] boundingRectForGlyphRange:NSMakeRange(7, 1) inTextContainer:[view textContainer]]), 0) toView:nil].x;
    [NSApp postEvent:MouseEvent(NSLeftMouseUp, window, at) atStart:NO];
    [view mouseDown:MouseEvent(NSLeftMouseDown, window, at)];
    CHECK(delegate->clicked == nil);

    CHECK([view displaysLinkToolTips] && [view baseWritingDirection] == NSWritingDirectionNatural);
    [view discardCursorRects];
    [view resetCursorRects];
    NSUInteger areas = [[view trackingAreas] count];
    [view discardCursorRects];
    [view resetCursorRects];
    CHECK([[view trackingAreas] count] == areas);
    printf("areas %lu\n", (unsigned long)areas);
    [view setDisplaysLinkToolTips:NO];
    [view discardCursorRects];
    [view resetCursorRects];
    printf("without tips %lu\n", (unsigned long)[[view trackingAreas] count]);
    CHECK([[view trackingAreas] count] == areas - 1);
    [view setBaseWritingDirection:NSWritingDirectionRightToLeft];
    CHECK([view baseWritingDirection] == NSWritingDirectionRightToLeft && [[[view textStorage] attribute:NSParagraphStyleAttributeName atIndex:5 effectiveRange:NULL] baseWritingDirection] == NSWritingDirectionRightToLeft);

    CGFloat few = [NSWindow minFrameWidthWithTitle:@"M" styleMask:NSTitledWindowMask], many = [NSWindow minFrameWidthWithTitle:@"MMMMMMMMMM" styleMask:NSTitledWindowMask];
    CHECK(few > 60 && many > few + 60 && [NSWindow minFrameWidthWithTitle:@"MMMMMMMMMM" styleMask:NSBorderlessWindowMask] < 5);
    [window close];
}

@interface PatternView : NSView {
@public
    NSImage *image;
}
@end
@implementation PatternView
- (void)drawRect:(NSRect)rect
{
    [[NSColor colorWithPatternImage:image] setFill];
    [NSBezierPath fillRect:[self bounds]];
}
@end

// a bitmap with a padding byte in each pixel draws, reads back and tiles
static void patterns(void)
{
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:8 pixelsHigh:8 bitsPerSample:8 samplesPerPixel:3 hasAlpha:NO isPlanar:NO
                                                                 colorSpaceName:NSDeviceRGBColorSpace bitmapFormat:NSAlphaFirstBitmapFormat | NSAlphaNonpremultipliedBitmapFormat bytesPerRow:32 bitsPerPixel:32] autorelease];
    NSImage *image = [[[NSImage alloc] initWithSize:NSMakeSize(8, 8)] autorelease];
    PatternView *view = [[[PatternView alloc] initWithFrame:NSMakeRect(0, 0, 40, 40)] autorelease];

    for (int i = 0; i < 64; i++)
        memcpy([rep bitmapData] + i * 4, (unsigned char[]){0, 255, 0, 0}, 4);
    CHECK(CGImageGetBitsPerComponent([rep CGImage]) == 8 && CGImageGetBitsPerPixel([rep CGImage]) == 32);
    CHECK([[rep colorAtX:3 y:3] redComponent] == 1 && [[rep colorAtX:3 y:3] blueComponent] == 0);
    [rep setColor:[NSColor colorWithDeviceRed:1 green:0 blue:0 alpha:1] atX:0 y:0];
    CHECK([rep bitmapData][1] == 255 && [rep bitmapData][2] == 0);
    [image addRepresentation:rep];
    view->image = image;
    CHECK(CountColor(view, YES) == 1600);
    image = [[[NSImage alloc] initWithSize:NSMakeSize(-1, -1)] autorelease];
    view->image = image;
    CHECK(CountColor(view, YES) == 0);
    [image addRepresentation:rep];
    CHECK(NSEqualSizes([image size], NSMakeSize(8, 8)) && CountColor(view, YES) == 1600);
    view->image = [[[NSImage alloc] initWithSize:NSZeroSize] autorelease];
    CHECK(CountColor(view, YES) == 0);

    // half transparent white over black is grey, not white
    NSBitmapImageRep *half = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:8 pixelsHigh:8 bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                                                                  colorSpaceName:NSDeviceRGBColorSpace bitmapFormat:NSAlphaFirstBitmapFormat | NSAlphaNonpremultipliedBitmapFormat bytesPerRow:32 bitsPerPixel:32] autorelease];
    NSBitmapImageRep *black = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:8 pixelsHigh:8 bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO
                                                                   colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:32 bitsPerPixel:32] autorelease];
    for (int i = 0; i < 64; i++)
        memcpy([half bitmapData] + i * 4, (unsigned char[]){128, 255, 255, 255}, 4);
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:black]];
    [[NSColor blackColor] set];
    NSRectFill(NSMakeRect(0, 0, 8, 8));
    CGContextDrawImage([[NSGraphicsContext currentContext] graphicsPort], CGRectMake(0, 0, 8, 8), [half CGImage]);
    [NSGraphicsContext restoreGraphicsState];
    printf("half %g\n", [[black colorAtX:4 y:4] redComponent]);
    CHECK(fabs([[black colorAtX:4 y:4] redComponent] - 0.5) < 0.03);

    NSBox *box = [[[NSBox alloc] init] autorelease];
    NSView *first = [[[box contentView] retain] autorelease], *spare = [[[NSView alloc] init] autorelease], *inner = [[[NSView alloc] init] autorelease];
    [box addSubview:inner];
    [box addSubview:spare];
    [box setContentView:inner];
    [box setFrame:NSMakeRect(0, 0, 60, 30)];
    CHECK([box contentView] == inner && [first superview] == nil && [spare superview] == box && NSEqualSizes([inner frame].size, NSMakeSize(60, 30)));
    [box setContentView:nil];
    CHECK([inner superview] == nil);

    NSScrollView *scroll = [[[NSScrollView alloc] initWithFrame:NSMakeRect(0, 0, 40, 40)] autorelease];
    [scroll setDocumentCursor:[NSCursor IBeamCursor]];
    CHECK([scroll documentCursor] == [NSCursor IBeamCursor] && [[scroll contentView] documentCursor] == [NSCursor IBeamCursor]);
    [[scroll contentView] setDocumentCursor:nil];
    CHECK([scroll documentCursor] == nil);

    NSLayoutManager *layout = [[[NSLayoutManager alloc] init] autorelease];
    NSFont *font = [NSFont systemFontOfSize:20];
    CHECK([layout backgroundLayoutEnabled]);
    [layout setBackgroundLayoutEnabled:NO];
    CHECK(![layout backgroundLayoutEnabled]);
    NSTextStorage *storage = [[[NSTextStorage alloc] initWithString:@"Mg" attributes:[NSDictionary dictionaryWithObject:font forKey:NSFontAttributeName]] autorelease];
    NSTextContainer *container = [[[NSTextContainer alloc] initWithContainerSize:NSMakeSize(300, 300)] autorelease];
    CHECK([storage isKindOfClass:[NSTextStorage class]] && [[storage attributesAtIndex:1 effectiveRange:NULL] objectForKey:NSFontAttributeName] == font);
    CHECK([[[[NSTextStorage alloc] initWithAttributedString:storage] autorelease] isEqualToAttributedString:storage]);
    [storage addLayoutManager:layout];
    [layout addTextContainer:container];
    [layout glyphRangeForTextContainer:container];
    printf("baseline %g, %g\n", [layout locationForGlyphAtIndex:0].y, [layout defaultBaselineOffsetForFont:font]);
    CHECK([layout locationForGlyphAtIndex:0].y == [layout defaultBaselineOffsetForFont:font]);
    CHECK([layout defaultBaselineOffsetForFont:font] > 10 && [layout defaultBaselineOffsetForFont:font] < [layout defaultLineHeightForFont:font]);
}

// a queue that waits for an event lets the others go on, one of them sends the signal. A queue keeps its own order
static void events(void)
{
    void *metal = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_LAZY);
    id (*createDevice)(void) = dlsym(metal, "MTLCreateSystemDefaultDevice");
    id device = createDevice(), event = [device newSharedEvent], event2 = [device newSharedEvent];
    id first = [device newCommandQueue], second = [device newCommandQueue];
    id waits = [(id<TimedBuffer>)first commandBuffer], behind = [(id<TimedBuffer>)first commandBuffer];
    id signals = [(id<TimedBuffer>)second commandBuffer], other = [(id<TimedBuffer>)second commandBuffer];

    [waits encodeWaitForEvent:event value:1];
    [waits encodeSignalEvent:event2 value:1];
    [waits encodeWaitForEvent:event value:2];
    [signals encodeSignalEvent:event value:1];
    [signals encodeWaitForEvent:event2 value:1];
    [(id<TimedBuffer>)waits commit];
    [(id<TimedBuffer>)behind commit];
    usleep(200000);
    CHECK([(id<TimedBuffer>)waits status] != 4 && [(id<TimedBuffer>)behind status] != 4);
    [(id<TimedBuffer>)signals commit];
    CHECK(Completed(signals));
    [(id<TimedBuffer>)other commit];
    CHECK(Completed(other));
    CHECK([event2 signaledValue] == 1 && [(id<TimedBuffer>)waits status] != 4 && [(id<TimedBuffer>)behind status] != 4);
    // the last value comes from the CPU
    [event setSignaledValue:2];
    CHECK(Completed(waits) && Completed(behind));
    [first release];
    [second release];
    [event release];
    [event2 release];
}

// GTK's window uses what its -init made in this method
@interface PlacedWindow : NSWindow {
@public
    int *asked;
}
@end

@implementation PlacedWindow
- (id)initWithContentRect:(NSRect)rect styleMask:(NSWindowStyleMask)mask backing:(NSBackingStoreType)backing defer:(BOOL)defer
{
    if ((self = [super initWithContentRect:rect styleMask:mask backing:backing defer:defer]))
        asked = calloc(1, sizeof(int));
    return self;
}
- (NSRect)constrainFrameRect:(NSRect)rect toScreen:(NSScreen *)screen
{
    ++*asked;
    return NSOffsetRect(rect, 7, 0);
}
@end

// run by name with the font folders moved away: text has a size, draws nothing and does not crash
static void noFonts(void)
{
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:64 pixelsHigh:32 bitsPerSample:8 samplesPerPixel:4
        hasAlpha:YES isPlanar:NO colorSpaceName:NSCalibratedRGBColorSpace bytesPerRow:0 bitsPerPixel:0] autorelease];
    NSTextField *field = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 80, 20)] autorelease];
    NSTextView *text = [[[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 80, 60)] autorelease];
    NSFont *font = [NSFont systemFontOfSize:12];
    int ink = 0;

    CHECK(access("/System/Library/Fonts", F_OK) != 0);
    CHECK(font != nil && [font ascender] > 0);
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [@"Hello" drawAtPoint:NSMakePoint(2, 2) withAttributes:nil];
    [@"Hello" drawAtPoint:NSMakePoint(2, 2) withAttributes:[NSDictionary dictionaryWithObject:[NSFont boldSystemFontOfSize:20] forKey:NSFontAttributeName]];
    [NSGraphicsContext restoreGraphicsState];
    for (int i = 0; i < 64 * 32 * 4; i++)
        ink += [rep bitmapData][i] != 0;
    CHECK(ink == 0);
    [field setStringValue:@"Hello"];
    [field cacheDisplayInRect:[field bounds] toBitmapImageRep:[field bitmapImageRepForCachingDisplayInRect:[field bounds]]];
    [text setString:@"Hello"];
    [text cacheDisplayInRect:[text bounds] toBitmapImageRep:[text bitmapImageRepForCachingDisplayInRect:[text bounds]]];
    CHECK([[text string] isEqual:@"Hello"]);
}

// a number is positive, and one process never has another's
static void windowNumbers(void)
{
    NSMutableSet *numbers = [NSMutableSet set];

    for (int i = 0; i < 20; i++) {
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 50, 50) styleMask:0 backing:NSBackingStoreBuffered defer:YES];

        if ([window windowNumber] > 0 && [window windowNumber] >> 14 == getpid() && [NSApp windowWithWindowNumber:[window windowNumber]] == window)
            [numbers addObject:[NSNumber numberWithInteger:[window windowNumber]]];
    }
    CHECK([numbers count] == 20);
}

static void identifiers(void)
{
    for (Class cls in [NSArray arrayWithObjects:[NSViewController class], [NSCell class], [NSMenu class], [NSMenuItem class], [NSView class], [NSTableColumn class], nil]) {
        id item = [[cls new] autorelease];

        [item setIdentifier:@"one"];
        CHECK([[item identifier] isEqual:@"one"]);
    }
}

static void placing(void)
{
    NSUInteger mask = NSTitledWindowMask | NSResizableWindowMask;
    PlacedWindow *own = [[PlacedWindow alloc] initWithContentRect:NSMakeRect(100, 100, 200, 100) styleMask:mask
                                                         backing:NSBackingStoreBuffered defer:YES];
    NSWindow *plain = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 200, 100) styleMask:mask
                                                    backing:NSBackingStoreBuffered defer:YES];
    NSRect visible = [[NSScreen mainScreen] visibleFrame], fit;
    CGFloat x = NSMinX([own frame]);

    CHECK(*own->asked == 0);
    [own orderFront:nil];
    CHECK(*own->asked == 1 && NSMinX([own frame]) == x + 7);
    fit = [plain constrainFrameRect:NSMakeRect(-50, NSMaxY(visible) - 20, 200, 100) toScreen:[NSScreen mainScreen]];
    CHECK(NSEqualRects(fit, NSMakeRect(-50, NSMaxY(visible) - 100, 200, 100)));
    fit = [plain constrainFrameRect:NSMakeRect(10, 10, 200, NSHeight(visible) + 50) toScreen:[NSScreen mainScreen]];
    CHECK(NSEqualRects(fit, NSMakeRect(10, NSMinY(visible), 200, NSHeight(visible))));
    [own orderOut:nil];
}

@interface ToolbarItems : NSObject
@end

@implementation ToolbarItems
- (NSArray *)toolbarAllowedItemIdentifiers:(NSToolbar *)toolbar
{
    return @[ @"a", @"middle", @"b", NSToolbarFlexibleSpaceItemIdentifier ];
}
- (NSArray *)toolbarDefaultItemIdentifiers:(NSToolbar *)toolbar
{
    return @[ @"a", @"middle", @"b" ];
}
- (NSToolbarItem *)toolbar:(NSToolbar *)toolbar itemForItemIdentifier:(NSString *)identifier willBeInsertedIntoToolbar:(BOOL)flag
{
    NSToolbarItem *item = [[[NSToolbarItem alloc] initWithItemIdentifier:identifier] autorelease];
    CGFloat width = [identifier isEqual:@"a"] ? 40 : [identifier isEqual:@"b"] ? 90 : 120;

    [item setView:[[[NSView alloc] initWithFrame:NSMakeRect(0, 0, width, 20)] autorelease]];
    [item setMinSize:NSMakeSize(width, 20)];
    [item setMaxSize:NSMakeSize(width, 20)];
    return item;
}
@end

static NSRect toolbar_frame(NSToolbar *toolbar, NSUInteger i)
{
    NSView *view = [[[toolbar items] objectAtIndex:i] view];

    return [view convertRect:[view bounds] toView:nil];
}

@interface KVOCounter : NSObject { @public int count; }
@end
@implementation KVOCounter
- (void)observeValueForKeyPath:(NSString *)path ofObject:(id)object change:(NSDictionary *)change context:(void *)context { count++; }
@end

// a menu that counts how often it was opened instead of showing
@interface CountingMenu : NSMenu {
@public
    int opened;
}
@end

@implementation CountingMenu
- (BOOL)popUpMenuPositioningItem:(NSMenuItem *)item atLocation:(NSPoint)location inView:(NSView *)view { opened++; return YES; }
@end

@interface MenuItems : NSObject {
@public
    int acted;
}
@end

@implementation MenuItems
- (NSArray *)toolbarAllowedItemIdentifiers:(NSToolbar *)toolbar { return @[ @"menu" ]; }
- (NSArray *)toolbarDefaultItemIdentifiers:(NSToolbar *)toolbar { return @[ @"menu" ]; }
- (NSToolbarItem *)toolbar:(NSToolbar *)toolbar itemForItemIdentifier:(NSString *)identifier willBeInsertedIntoToolbar:(BOOL)flag
{
    NSMenuToolbarItem *item = [[[NSMenuToolbarItem alloc] initWithItemIdentifier:identifier] autorelease];

    [item setLabel:@"Menu"];
    return item;
}
- (void)act:(id)sender { acted++; }
@end

@interface NSToolbarItem (Akff2)
- (NSView *)_enclosingView;
@end

// a press at x in the item's view, with the mouse-up queued behind it or coming a second later
static void PressItem(NSToolbarItem *item, CGFloat x, BOOL hold)
{
    NSView *view = [item _enclosingView];
    NSWindow *window = [view window];
    NSPoint point = [view convertPoint:NSMakePoint(x, NSMidY([view bounds])) toView:nil];
    NSEvent *up = MouseEvent(NSLeftMouseUp, window, point);

    if (!hold)
        [NSApp postEvent:up atStart:NO];
    [view mouseDown:MouseEvent(NSLeftMouseDown, window, point)];
    if (hold)
        [NSApp postEvent:up atStart:NO];
    Spin(0.2);
}

static void menuToolbarItem(void)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 400, 200) styleMask:NSTitledWindowMask
                                                     backing:NSBackingStoreBuffered defer:NO];
    NSToolbar *toolbar = [[[NSToolbar alloc] initWithIdentifier:@"menuitem"] autorelease];
    MenuItems *items = [[MenuItems alloc] init];
    CountingMenu *menu = [[CountingMenu alloc] initWithTitle:@"m"];

    [menu addItemWithTitle:@"One" action:@selector(act:) keyEquivalent:@""];
    [toolbar setDelegate:items];
    [window setToolbar:toolbar];
    [window makeKeyAndOrderFront:nil];
    Spin(0.5);
    NSMenuToolbarItem *item = (NSMenuToolbarItem *)[[toolbar items] lastObject];
    CHECK([item isKindOfClass:[NSMenuToolbarItem class]] && [item menu] != nil);
    [item setMenu:menu];
    CHECK([item menu] == menu);

    // no action: a click opens the menu wherever it lands
    [item validate];
    CHECK([item isEnabled]);
    PressItem(item, 5, NO);
    CHECK(menu->opened == 1 && items->acted == 0);

    // an action: a click performs it, holding opens the menu, and so does the indicator
    [item setTarget:items];
    [item setAction:@selector(act:)];
    [item setShowsIndicator:YES];
    PressItem(item, 5, NO);
    CHECK(menu->opened == 1 && items->acted == 1);
    PressItem(item, 5, YES);
    CHECK(menu->opened == 2 && items->acted == 1);
    PressItem(item, NSWidth([[item _enclosingView] bounds]) - 4, NO);
    CHECK(menu->opened == 3 && items->acted == 1);
    [item setShowsIndicator:NO];
    CHECK(![item showsIndicator]);
    PressItem(item, NSWidth([[item _enclosingView] bounds]) - 4, NO);
    CHECK(menu->opened == 3 && items->acted == 2);
    CHECK([[[item menuFormRepresentation] submenu] numberOfItems] == 1);
    [window orderOut:nil];
}

static void toolbars(void)
{
    NSWindow *window = [[[NSWindow alloc] initWithContentRect:NSMakeRect(100, 200, 600, 200) styleMask:NSTitledWindowMask
                                                      backing:NSBackingStoreBuffered defer:NO] autorelease];
    NSToolbar *toolbar = [[[NSToolbar alloc] initWithIdentifier:@"centred"] autorelease];

    // a saved frame includes the toolbar, one that comes after it is restored does not make the window higher
    NSToolbar *late = [[[NSToolbar alloc] initWithIdentifier:@"late"] autorelease];
    NSWindow *saved = [[[NSWindow alloc] initWithContentRect:NSMakeRect(100, 200, 300, 200) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO] autorelease];
    NSRect before = [saved frame];
    [saved setToolbar:late];
    CHECK(NSHeight([saved frame]) > NSHeight(before));
    [saved saveFrameUsingName:@"akff2 saved"];
    NSRect kept = [saved frame];
    NSRect content = [[saved contentView] frame];
    saved = [[[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 300, 200) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO] autorelease];
    CHECK([saved setFrameUsingName:@"akff2 saved"] && NSEqualRects([saved frame], kept));
    [saved setToolbar:[[[NSToolbar alloc] initWithIdentifier:@"later"] autorelease]];
    printf("saved %s content %s was %s\n", [NSStringFromRect([saved frame]) UTF8String], [NSStringFromRect([[saved contentView] frame]) UTF8String], [NSStringFromRect(content) UTF8String]);
    CHECK(NSEqualRects([saved frame], kept) && NSEqualRects([[saved contentView] frame], content));

    [toolbar setDelegate:[[ToolbarItems alloc] init]];
    CHECK([[toolbar centeredItemIdentifiers] isEqual:[NSSet set]]);
    [window setToolbar:toolbar];
    [window orderFront:nil];
    CHECK([[toolbar items] count] == 3);
    // without a centred item they follow each other from the left
    CHECK(NSMidX(toolbar_frame(toolbar, 1)) < 250);
    [toolbar setCenteredItemIdentifiers:[NSSet setWithObject:@"middle"]];
    CHECK([[toolbar centeredItemIdentifiers] isEqual:[NSSet setWithObject:@"middle"]]);
    CHECK(fabs(NSMidX(toolbar_frame(toolbar, 1)) - 300) <= 1);
    CHECK(NSMinX(toolbar_frame(toolbar, 0)) < 100 && NSMinX(toolbar_frame(toolbar, 2)) > 450);
    // narrower, the middle gives way before the items overlap, until one of them no longer fits
    int moved = 0, overlaps = 0;
    for (int width = 580; width > 300; width -= 10) {
        [window setContentSize:NSMakeSize(width, 200)];
        if ([[toolbar visibleItems] count] < 3)
            break;
        NSRect a = toolbar_frame(toolbar, 0), middle = toolbar_frame(toolbar, 1), b = toolbar_frame(toolbar, 2);
        moved += fabs(NSMidX(middle) - width / 2) > 1;
        overlaps += NSMinX(middle) < NSMaxX(a) || NSMinX(b) < NSMaxX(middle);
    }
    CHECK(moved > 0 && overlaps == 0);
    [window setContentSize:NSMakeSize(600, 200)];
    NSToolbarItem *item = [[toolbar items] objectAtIndex:2];
    CHECK(![item isBordered] && ![item isNavigational] && ![item isHidden] && [item isVisible]);
    CHECK([[item title] isEqual:@""] && [[item possibleLabels] count] == 0);
    // a hidden item leaves its room to the others and says so to observers
    KVOCounter *watch = [[[KVOCounter alloc] init] autorelease];
    [item addObserver:watch forKeyPath:@"visible" options:0 context:NULL];
    [item setHidden:YES];
    CHECK(![item isVisible] && [[toolbar visibleItems] count] == 2 && watch->count == 1);
    [item setHidden:NO];
    CHECK([item isVisible] && [[toolbar visibleItems] count] == 3 && watch->count == 2);
    [item removeObserver:watch forKeyPath:@"visible"];
    // labels show only in a toolbar below the title
    [(id)window setToolbarStyle:1];
    [toolbar setDisplayMode:NSToolbarDisplayModeIconAndLabel];
    [item setLabel:@"b"];
    float width = NSWidth([[[item view] superview] frame]);
    [item setPossibleLabels:[NSSet setWithObjects:@"a", @"a label with much more text", nil]];
    CHECK(NSWidth([[[item view] superview] frame]) > width + 40);
    NSButton *button = [[[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 80, 24)] autorelease];
    [button setBordered:NO];
    [item setView:button];
    [item setBordered:YES];
    [item setTitle:@"Go"];
    CHECK([button isBordered] && [[button title] isEqual:@"Go"] && [[item title] isEqual:@"Go"]);
    [window orderOut:nil];
}

static void conversions(void)
{
    NSToolbar *toolbar = [[[NSToolbar alloc] initWithIdentifier:@"modes"] autorelease];

    CHECK([(id)toolbar allowsDisplayModeCustomization]);
    [(id)toolbar setAllowsDisplayModeCustomization:NO];
    CHECK(![(id)toolbar allowsDisplayModeCustomization]);
    CHECK(NSProtocolFromString(@"NSTextInputClient") && NSProtocolFromString(@"NSWindowDelegate") && NSProtocolFromString(@"NSMenuDelegate"));
    CHECK(NSProtocolFromString(@"CALayerDelegate"));
    NSWindow *window = [[[CrossedWindow alloc] initWithContentRect:NSMakeRect(40, 60, 100, 80) styleMask:NSTitledWindowMask
                                                           backing:NSBackingStoreBuffered defer:YES] autorelease];
    NSPoint origin = [window frame].origin, point = [window convertBaseToScreen:NSMakePoint(3, 4)];

    [window setReleasedWhenClosed:NO];
    CHECK(point.x == origin.x + 3 && point.y == origin.y + 4);
    point = [window convertScreenToBase:point];
    CHECK(point.x == 3 && point.y == 4);
    CHECK(NSEqualPoints([window convertPointFromScreen:[window convertPointToScreen:NSMakePoint(5, 6)]], NSMakePoint(5, 6)));
}

static void documents(void)
{
    NSDocument *document = [[NSDocument alloc] init];
    NSUndoManager *undo = [document undoManager];
    NSMutableString *text = [NSMutableString stringWithString:@"a"];
    NSSearchField *field = [[[NSSearchField alloc] initWithFrame:NSMakeRect(0, 0, 100, 22)] autorelease];

    Spin(0.1);
    CHECK(undo != nil && [undo groupingLevel] == 0 && ![document isDocumentEdited]);
    [undo registerUndoWithTarget:text selector:@selector(setString:) object:@"b"];
    [undo registerUndoWithTarget:text selector:@selector(setString:) object:@"c"];
    Spin(0.2);
    CHECK([undo groupingLevel] == 0 && [document isDocumentEdited]);
    [undo undo];
    CHECK([text isEqualToString:@"b"] && ![document isDocumentEdited]);
    [undo undo];
    CHECK(![document isDocumentEdited]);
    [document release];

    [field setMaximumRecents:300];
    CHECK([field maximumRecents] == 254);
    [field setMaximumRecents:-1];
    CHECK([field maximumRecents] == 10);
    [field setSearchMenuTemplate:[[[NSMenu alloc] initWithTitle:@"Recent"] autorelease]];
    CHECK([[[field cell] searchMenuTemplate] title] != nil && [[[field searchMenuTemplate] title] isEqualToString:@"Recent"]);
}

static void rotation(void)
{
    PDTurnTarget *target = [PDTurnTarget new];
    NSRotationGestureRecognizer *recognizer = [[NSRotationGestureRecognizer alloc] initWithTarget:target action:@selector(turned:)];
    PDTurn *event = [[PDTurn alloc] init];

    event->degrees = 45, event->where = NSEventPhaseBegan;
    [recognizer rotateWithEvent:event];
    CHECK(target->calls == 1 && fabs(target->last - M_PI / 4) < 1e-6 && [recognizer state] == NSGestureRecognizerStateBegan);
    event->where = NSEventPhaseEnded;
    [recognizer rotateWithEvent:event];
    CHECK(target->calls == 2 && fabs(target->last - M_PI / 2) < 1e-6);
    CHECK([recognizer rotation] == 0 && [recognizer state] == NSGestureRecognizerStatePossible);
    [recognizer setRotation:M_PI];
    CHECK(fabs([recognizer rotationInDegrees] - 180) < 1e-6);
}

// Chrome makes the system font "not italic", which has to leave a font alone that already is
static void fontWeights(void)
{
    NSFontManager *manager = [NSFontManager sharedFontManager];
    NSFont *regular = [NSFont systemFontOfSize:13], *medium = [NSFont systemFontOfSize:13 weight:NSFontWeightMedium];
    NSFont *semibold = [NSFont systemFontOfSize:13 weight:NSFontWeightSemibold], *bold = [NSFont boldSystemFontOfSize:13], *slanted;

    printf("faces %s, %s, %s, %s\n", [[regular fontName] UTF8String], [[medium fontName] UTF8String], [[semibold fontName] UTF8String], [[bold fontName] UTF8String]);
    CHECK([manager weightOfFont:regular] == 5 && [manager weightOfFont:medium] == 6 && [manager weightOfFont:semibold] == 8);
    CHECK([[bold fontName] isEqual:[semibold fontName]]);
    CHECK([[[manager convertFont:regular toHaveTrait:NSUnitalicFontMask] fontName] isEqual:[regular fontName]]);
    CHECK([[[manager convertFont:semibold toHaveTrait:NSUnitalicFontMask] fontName] isEqual:[semibold fontName]]);
    CHECK([[[manager convertFont:bold toHaveTrait:NSUnboldFontMask] fontName] isEqual:[regular fontName]]);
    CHECK([manager weightOfFont:[manager convertFont:regular toHaveTrait:NSBoldFontMask]] == 9);
    slanted = [manager convertFont:medium toHaveTrait:NSItalicFontMask];
    CHECK([manager traitsOfFont:slanted] & NSItalicFontMask && [manager weightOfFont:slanted] == 6);
    CHECK([[[manager convertFont:slanted toNotHaveTrait:NSItalicFontMask] fontName] isEqual:[medium fontName]]);
    CHECK([[[manager fontWithFamily:[regular familyName] traits:0 weight:5 size:13] fontName] isEqual:[regular fontName]]);
    CHECK([[[manager fontWithFamily:[regular familyName] traits:0 weight:6 size:13] fontName] isEqual:[medium fontName]]);
}

#pragma mark tables

// a table whose cells are views, with a model that can change
@interface TableModel : NSObject {
  @public
    NSMutableArray *names;
    NSInteger made, added, removed, gone, changes;
    BOOL plain, tall, noObject;
}
@end

@implementation TableModel

- (NSInteger)numberOfRowsInTableView:(NSTableView *)table
{
    return [names count];
}

- (NSView *)tableView:(NSTableView *)table viewForTableColumn:(NSTableColumn *)column row:(NSInteger)row
{
    NSTableCellView *cell = (NSTableCellView *)[table makeViewWithIdentifier:[column identifier] owner:self];

    if (cell == nil) {
        NSTextField *text = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 80, 16)] autorelease];

        made++;
        cell = [[[NSTableCellView alloc] initWithFrame:NSMakeRect(0, 0, 80, 16)] autorelease];
        [cell setIdentifier:[column identifier]];
        [text setBezeled:NO];
        [text setBordered:NO];
        [text setDrawsBackground:NO];
        [text setEditable:NO];
        [text setSelectable:NO];
        [cell addSubview:text];
        [cell setTextField:text];
        if (tall) {
            [text setTranslatesAutoresizingMaskIntoConstraints:NO];
            [[text cell] setWraps:YES];
            [cell addConstraint:[NSLayoutConstraint constraintWithItem:text attribute:NSLayoutAttributeTop relatedBy:NSLayoutRelationEqual toItem:cell attribute:NSLayoutAttributeTop multiplier:1 constant:5]];
            [cell addConstraint:[NSLayoutConstraint constraintWithItem:text attribute:NSLayoutAttributeBottom relatedBy:NSLayoutRelationEqual toItem:cell attribute:NSLayoutAttributeBottom multiplier:1 constant:-5]];
            [cell addConstraint:[NSLayoutConstraint constraintWithItem:text attribute:NSLayoutAttributeLeading relatedBy:NSLayoutRelationEqual toItem:cell attribute:NSLayoutAttributeLeading multiplier:1 constant:0]];
            [cell addConstraint:[NSLayoutConstraint constraintWithItem:text attribute:NSLayoutAttributeTrailing relatedBy:NSLayoutRelationEqual toItem:cell attribute:NSLayoutAttributeTrailing multiplier:1 constant:0]];
        }
    }
    [[cell textField] setStringValue:[names objectAtIndex:row]];
    return cell;
}

- (void)tableView:(NSTableView *)table didAddRowView:(NSTableRowView *)view forRow:(NSInteger)row
{
    added++;
}

- (void)tableView:(NSTableView *)table didRemoveRowView:(NSTableRowView *)view forRow:(NSInteger)row
{
    removed++;
    if (row == -1)
        gone++;
}

- (BOOL)tableView:(NSTableView *)table shouldSelectRow:(NSInteger)row
{
    return ![[names objectAtIndex:row] isEqual:@"fixed"];
}

- (void)tableViewSelectionDidChange:(NSNotification *)note
{
    changes++;
}

@end

// the same with a tree: the children of an item are in the dictionary under its name
@interface TreeModel : NSObject {
  @public
    NSMutableDictionary *children;
}
@end

@implementation TreeModel

- (NSArray *)under:(id)item { return [children objectForKey:item ?: @""]; }
- (NSInteger)outlineView:(NSOutlineView *)view numberOfChildrenOfItem:(id)item { return [[self under:item] count]; }
- (id)outlineView:(NSOutlineView *)view child:(NSInteger)index ofItem:(id)item { return [[self under:item] objectAtIndex:index]; }
- (BOOL)outlineView:(NSOutlineView *)view isItemExpandable:(id)item { return [[self under:item] count] > 0; }

- (NSView *)outlineView:(NSOutlineView *)view viewForTableColumn:(NSTableColumn *)column item:(id)item
{
    NSTextField *text = (NSTextField *)[view makeViewWithIdentifier:@"text" owner:self];

    if (text == nil) {
        text = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 80, 16)] autorelease];
        [text setIdentifier:@"text"];
        [text setEditable:NO];
    }
    [text setStringValue:item];
    return text;
}

- (CGFloat)outlineView:(NSOutlineView *)view heightOfRowByItem:(id)item { return [item isEqual:@"b"] ? 30 : 20; }

@end

static NSString *TextAt(NSTableView *table, NSInteger row)
{
    id view = [table viewAtColumn:0 row:row makeIfNecessary:YES];

    return [[view isKindOfClass:[NSTableCellView class]] ? [view textField] : view stringValue];
}

static NSTableView *TableIn(NSWindow *window, Class cls, NSInteger columns)
{
    NSScrollView *scroll = [[[NSScrollView alloc] initWithFrame:[[window contentView] bounds]] autorelease];
    NSTableView *table = [[[cls alloc] initWithFrame:[[window contentView] bounds]] autorelease];

    for (NSInteger i = 0; i < columns; i++) {
        NSTableColumn *column = [[[NSTableColumn alloc] initWithIdentifier:[NSString stringWithFormat:@"c%ld", (long)i]] autorelease];

        [column setWidth:100];
        [table addTableColumn:column];
    }
    [scroll setHasVerticalScroller:YES];
    [table setHeaderView:nil];
    [scroll setDocumentView:table];
    [[window contentView] addSubview:scroll];
    return table;
}

static NSInteger RowViews(NSTableView *table)
{
    __block NSInteger count = 0;

    [table enumerateAvailableRowViewsUsingBlock:^(NSTableRowView *view, NSInteger row) { count++; }];
    return count;
}

static void Click(NSWindow *window, NSView *view, NSPoint point, NSUInteger flags)
{
    NSPoint where = [view convertPoint:point toView:nil];
    NSEvent *down = [NSEvent mouseEventWithType:NSLeftMouseDown location:where modifierFlags:flags timestamp:0 windowNumber:[window windowNumber] context:nil eventNumber:0 clickCount:1 pressure:1];
    NSEvent *up = [NSEvent mouseEventWithType:NSLeftMouseUp location:where modifierFlags:flags timestamp:0 windowNumber:[window windowNumber] context:nil eventNumber:0 clickCount:1 pressure:0];

    [NSApp postEvent:up atStart:NO];
    [window sendEvent:down];
    [NSApp nextEventMatchingMask:NSLeftMouseUpMask untilDate:[NSDate date] inMode:NSDefaultRunLoopMode dequeue:YES];
}

#define RAISES(kind, expression) ({ BOOL raised = NO; @try { expression; } @catch (NSException *e) { raised = [[e name] isEqual:kind]; } raised; })

static void tables(void)
{
    NSWindow *window = [[[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 300, 200) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO] autorelease];
    TableModel *model = [[[TableModel alloc] init] autorelease];
    NSTableView *table = TableIn(window, [NSTableView class], 2);
    NSInteger shown, before;
    id cell;

    [window setReleasedWhenClosed:NO];
    model->names = [NSMutableArray array];
    for (int i = 0; i < 1000; i++)
        [model->names addObject:[NSString stringWithFormat:@"row %d", i]];
    [table setRowHeight:18];
    [table setAllowsMultipleSelection:YES];
    [table setDataSource:model];
    [table setDelegate:model];
    [table reloadData];
    [window makeKeyAndOrderFront:nil];
    [window display];

    // only the rows on screen have views
    shown = RowViews(table);
    printf("shown %ld made %ld\n", (long)shown, (long)model->made);
    CHECK(shown >= 10 && shown <= 13 && model->made == 2 * shown && model->added == shown);
    cell = [table viewAtColumn:1 row:3 makeIfNecessary:NO];
    CHECK([cell isKindOfClass:[NSTableCellView class]] && [[[cell textField] stringValue] isEqual:@"row 3"]);
    CHECK([table rowForView:[cell textField]] == 3 && [table columnForView:[cell textField]] == 1);
    CHECK([table rowForView:[window contentView]] == -1 && [table columnForView:table] == -1);
    CHECK(NSEqualRects([cell convertRect:[cell bounds] toView:table], [table frameOfCellAtColumn:1 row:3]));
    CHECK([table viewAtColumn:0 row:900 makeIfNecessary:NO] == nil && [TextAt(table, 900) isEqual:@"row 900"]);
    CHECK(RAISES(NSRangeException, [table viewAtColumn:0 row:1000 makeIfNecessary:YES]) && RAISES(NSRangeException, [table rowViewAtRow:-1 makeIfNecessary:NO]));

    // scrolling hands the views on
    before = model->made;
    [table scrollRowToVisible:500];
    [window display];
    CHECK([TextAt(table, 500) isEqual:@"row 500"] && [table viewAtColumn:0 row:500 makeIfNecessary:NO] != nil);
    CHECK([table viewAtColumn:0 row:3 makeIfNecessary:NO] == nil && model->removed == shown && model->gone == 0);
    printf("made %ld after scrolling, %ld before\n", (long)model->made, (long)before);
    CHECK(model->made <= before + 4);
    [table scrollRowToVisible:0];
    [window display];

    // selection: the row draws it and tells its cell
    [table selectRowIndexes:[NSIndexSet indexSetWithIndex:2] byExtendingSelection:NO];
    CHECK([[table rowViewAtRow:2 makeIfNecessary:NO] isSelected] && [[table rowViewAtRow:1 makeIfNecessary:NO] isNextRowSelected] && [[table rowViewAtRow:3 makeIfNecessary:NO] isPreviousRowSelected]);
    [[table rowViewAtRow:2 makeIfNecessary:NO] setEmphasized:YES];
    cell = [table viewAtColumn:0 row:2 makeIfNecessary:NO];
    CHECK([cell backgroundStyle] == NSBackgroundStyleEmphasized && [[[cell textField] cell] backgroundStyle] == NSBackgroundStyleEmphasized);
    CHECK([[table viewAtColumn:0 row:3 makeIfNecessary:NO] backgroundStyle] == NSBackgroundStyleNormal);

    // rows come and go one step at a time, the selection stays with its row
    model->changes = 0;
    cell = [table viewAtColumn:0 row:2 makeIfNecessary:NO];
    [table beginUpdates];
    [model->names insertObject:@"new 0" atIndex:0];
    [model->names insertObject:@"new 1" atIndex:1];
    [table insertRowsAtIndexes:[NSIndexSet indexSetWithIndexesInRange:NSMakeRange(0, 2)] withAnimation:0];
    CHECK([table numberOfRows] == 1002 && [table selectedRow] == 4 && [table rowForView:cell] == 4);
    [model->names removeObjectAtIndex:0];
    [table removeRowsAtIndexes:[NSIndexSet indexSetWithIndex:0] withAnimation:0];
    [table endUpdates];
    CHECK([table numberOfRows] == 1001 && [table selectedRow] == 3 && model->changes == 0);
    CHECK([TextAt(table, 0) isEqual:@"new 1"] && [TextAt(table, 3) isEqual:@"row 2"] && [table viewAtColumn:0 row:3 makeIfNecessary:NO] == cell);
    [model->names exchangeObjectAtIndex:3 withObjectAtIndex:4];
    [table moveRowAtIndex:3 toIndex:4];
    CHECK([table selectedRow] == 4 && [table viewAtColumn:0 row:4 makeIfNecessary:NO] == cell && [TextAt(table, 3) isEqual:@"row 3"]);
    before = model->gone;
    [model->names removeObjectAtIndex:4];
    [table removeRowsAtIndexes:[NSIndexSet indexSetWithIndex:4] withAnimation:0];
    CHECK([table selectedRow] == -1 && model->changes == 1 && model->gone == before + 1 && [table rowForView:cell] == -1);
    CHECK(RAISES(NSRangeException, [table removeRowsAtIndexes:[NSIndexSet indexSetWithIndex:5000] withAnimation:0]));

    // one row again, with the same row view
    NSTableRowView *row = [table rowViewAtRow:1 makeIfNecessary:NO];
    [model->names replaceObjectAtIndex:1 withObject:@"changed"];
    [table reloadDataForRowIndexes:[NSIndexSet indexSetWithIndex:1] columnIndexes:[NSIndexSet indexSetWithIndex:0]];
    CHECK([TextAt(table, 1) isEqual:@"changed"] && [table rowViewAtRow:1 makeIfNecessary:NO] == row);
    CHECK([[[[table viewAtColumn:1 row:1 makeIfNecessary:NO] textField] stringValue] isEqual:@"row 0"]);

    // hidden rows take no space
    NSRect third = [table rectOfRow:2];
    [table hideRowsAtIndexes:[NSIndexSet indexSetWithIndex:1] withAnimation:0];
    CHECK(NSHeight([table rectOfRow:1]) == 0 && NSMinY([table rectOfRow:2]) == NSMinY(third) - 20 && [table rowViewAtRow:1 makeIfNecessary:NO] == nil);
    CHECK([[table hiddenRowIndexes] isEqual:[NSIndexSet indexSetWithIndex:1]] && [table rowAtPoint:NSMakePoint(5, NSMinY(third) - 15)] == 2);
    [table unhideRowsAtIndexes:[NSIndexSet indexSetWithIndex:1] withAnimation:0];
    CHECK(NSEqualRects([table rectOfRow:2], third) && [table rowViewAtRow:1 makeIfNecessary:NO] != nil);

    // a click on the text selects the row, one on a refused row does not, and the arrow keys pass over it
    [model->names replaceObjectAtIndex:2 withObject:@"fixed"];
    [table reloadData];
    [window display];
    Click(window, table, NSMakePoint(20, 30), 0);
    CHECK([table selectedRow] == 1 && [table clickedRow] == 1 && [window firstResponder] == table);
    Click(window, table, NSMakePoint(20, 50), 0);
    CHECK([table selectedRow] == 1);
    [table moveDown:nil];
    CHECK([table selectedRow] == 3);
    Click(window, table, NSMakePoint(20, 90), NSCommandKeyMask);
    CHECK([[table selectedRowIndexes] count] == 2 && [table isRowSelected:4]);

    // a hidden column gives its room away
    [[[table tableColumns] objectAtIndex:0] setHidden:YES];
    CHECK(NSMinX([table frameOfCellAtColumn:1 row:0]) < 5);
    [[[table tableColumns] objectAtIndex:0] setHidden:NO];

    // heights from the constraints of the cells
    model->tall = YES;
    [model->names replaceObjectAtIndex:0 withObject:@"a text that is long enough to need more than a single line in a column this narrow"];
    table = TableIn(window, [NSTableView class], 1);
    [table setUsesAutomaticRowHeights:YES];
    [table setColumnAutoresizingStyle:NSTableViewNoColumnAutoresizing];
    [table setDataSource:(id)model];
    [table setDelegate:(id)model];
    [table reloadData];
    [window display];
    printf("heights %g %g\n", NSHeight([table rectOfRow:0]), NSHeight([table rectOfRow:1]));
    CHECK(NSHeight([table rectOfRow:0]) > 2 * NSHeight([table rectOfRow:1]) && NSHeight([table rectOfRow:1]) >= 24);
    CHECK([[[table tableColumns] objectAtIndex:0] width] == 100);

    // a tree
    TreeModel *tree = [[[TreeModel alloc] init] autorelease];
    NSOutlineView *outline = (NSOutlineView *)TableIn(window, [NSOutlineView class], 1);
    tree->children = [NSMutableDictionary dictionaryWithObjectsAndKeys:[NSMutableArray arrayWithObjects:@"a", @"b", @"c", nil], @"", [NSMutableArray arrayWithObjects:@"a1", @"a2", nil], @"a", nil];
    [outline setOutlineTableColumn:[[outline tableColumns] objectAtIndex:0]];
    [outline setIndentationPerLevel:16];
    [outline setDataSource:tree];
    [outline setDelegate:tree];
    [outline reloadData];
    [window display];
    CHECK([outline numberOfRows] == 3 && [TextAt(outline, 1) isEqual:@"b"] && NSHeight([outline rectOfRow:1]) == 32);
    CHECK([outline rowForItem:@"nowhere"] == -1 && [outline childIndexForItem:@"c"] == 2);
    [outline selectRowIndexes:[NSIndexSet indexSetWithIndex:1] byExtendingSelection:NO];
    cell = [outline viewAtColumn:0 row:1 makeIfNecessary:NO];
    NSButton *button = nil;
    for (NSView *view in [[outline rowViewAtRow:0 makeIfNecessary:NO] subviews])
        if ([view isKindOfClass:[NSButton class]])
            button = (NSButton *)view;
    [button performClick:nil];
    [window display];
    CHECK(button != nil && [outline isItemExpanded:@"a"] && [outline numberOfRows] == 5 && [TextAt(outline, 1) isEqual:@"a1"]);
    CHECK([outline selectedRow] == 3 && [outline viewAtColumn:0 row:3 makeIfNecessary:NO] == cell);
    CHECK(NSMinX([outline frameOfCellAtColumn:0 row:1]) == NSMinX([outline frameOfCellAtColumn:0 row:0]) + 16);
    [outline beginUpdates];
    [outline insertItemsAtIndexes:[NSIndexSet indexSetWithIndex:0] inParent:@"a" withAnimation:0];
    [[tree->children objectForKey:@"a"] insertObject:@"a0" atIndex:0];
    [outline endUpdates];
    CHECK([outline numberOfRows] == 6 && [TextAt(outline, 1) isEqual:@"a0"] && [outline selectedRow] == 4);
    CHECK(RAISES(NSRangeException, [outline removeItemsAtIndexes:[NSIndexSet indexSetWithIndex:3] inParent:@"a" withAnimation:0]));
    [[tree->children objectForKey:@""] removeObject:@"b"];
    [outline removeItemsAtIndexes:[NSIndexSet indexSetWithIndex:1] inParent:nil withAnimation:0];
    CHECK([outline numberOfRows] == 5 && [outline selectedRow] == -1 && [TextAt(outline, 4) isEqual:@"c"]);
    [outline collapseItem:nil collapseChildren:YES];
    CHECK([outline numberOfRows] == 2 && [outline rowForItem:@"a1"] == -1);
    [window orderOut:nil];
}

#pragma mark string drawing

// first and last dark row and the last dark column of what the block draws, 0 is the bottom
static NSRect Drawn(void (^draw)(void))
{
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:200 pixelsHigh:100 bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace bytesPerRow:800 bitsPerPixel:32] autorelease];
    int low = 1000, high = -1, right = -1;

    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    draw();
    [NSGraphicsContext restoreGraphicsState];
    for (int y = 0; y < 100; y++)
        for (int x = 0; x < 200; x++)
            if ([rep bitmapData][y * 800 + x * 4 + 3] > 100) {
                low = MIN(low, 99 - y);
                high = MAX(high, 99 - y);
                right = MAX(right, x);
            }
    return NSMakeRect(0, low, right, high - low + 1);
}

// keeps what it is given inside a frame view of its own, as Itsycal's window does
@interface WrappingWindow : NSWindow {
  @public
    NSView *child;
}
@end

@implementation WrappingWindow

- (void)setContentView:(NSView *)view
{
    NSView *frame = [super contentView];

    if (frame == nil) {
        frame = [[[NSBox alloc] initWithFrame:NSZeroRect] autorelease];
        [super setContentView:frame];
    }
    [child removeFromSuperview];
    child = view;
    [frame addSubview:view];
}

- (NSView *)contentView { return child; }
- (NSView *)outer { return [super contentView]; }

@end

static void contents(void)
{
    WrappingWindow *window = [[[WrappingWindow alloc] initWithContentRect:NSMakeRect(100, 100, 200, 100) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:YES] autorelease];
    NSView *view = [[[NSView alloc] initWithFrame:NSZeroRect] autorelease];

    [window setReleasedWhenClosed:NO];
    CHECK([[window outer] isKindOfClass:[NSBox class]] && NSEqualSizes([[window outer] frame].size, NSMakeSize(200, 100)));
    [window setContentView:view];
    // an accessory below the title bar takes its height from the content, whatever the height is at the time
    NSWindow *plain = [[[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 200, 100) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:YES] autorelease];
    NSTitlebarAccessoryViewController *accessory = [[[NSTitlebarAccessoryViewController alloc] init] autorelease];
    NSView *bar = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 50, 22)] autorelease];

    [plain setReleasedWhenClosed:NO];
    [accessory setView:bar];
    [plain addTitlebarAccessoryViewController:accessory];
    CHECK(NSHeight([[plain contentView] frame]) == 78 && NSEqualRects([bar frame], NSMakeRect(0, 78, 200, 22)));
    [bar setFrameSize:NSMakeSize(200, 30)];
    CHECK(NSHeight([[plain contentView] frame]) == 70 && NSMinY([bar frame]) == 70 && NSHeight([plain contentLayoutRect]) == 70);
    CHECK(NSHeight([plain frameRectForContentRect:NSMakeRect(0, 0, 10, 10)]) == NSHeight([NSWindow frameRectForContentRect:NSMakeRect(0, 0, 10, 10) styleMask:NSTitledWindowMask]) + 30);
    [accessory setHidden:YES];
    CHECK(NSHeight([[plain contentView] frame]) == 100);
    [accessory setHidden:NO];
    [plain removeTitlebarAccessoryViewControllerAtIndex:0];
    CHECK(NSHeight([[plain contentView] frame]) == 100 && [bar superview] == nil);
    CHECK([window contentView] == view && [[window outer] isKindOfClass:[NSBox class]] && [view isDescendantOf:[window outer]]);
}

// adds a view that only constraints place
static NSView *Placed(NSView *in, Class cls)
{
    NSView *view = [[[cls alloc] initWithFrame:NSZeroRect] autorelease];

    [view setTranslatesAutoresizingMaskIntoConstraints:NO];
    [in addSubview:view];
    return view;
}

static NSLayoutConstraint *At(NSLayoutConstraint *constraint, float priority)
{
    [constraint setPriority:priority];
    return constraint;
}

static NSRect FromTop(NSView *view)
{
    NSRect frame = [view frame];

    if (![[view superview] isFlipped])
        frame.origin.y = NSMaxY([[view superview] bounds]) - NSMaxY(frame);
    return frame;
}

@interface Counted : NSView {
@public
    int layouts;
    NSSize natural;
}
@end

@implementation Counted
- (void)layout { [super layout]; layouts++; }
- (NSSize)intrinsicContentSize { return natural; }
@end

// what Interface Builder writes for a custom view with a child and constraints on both
@interface NibConstraint : NSObject { @public id first, second; int attribute; float constant; }
@end
@implementation NibConstraint
- (void)encodeWithCoder:(NSCoder *)coder
{
    [coder encodeObject:first forKey:@"NSFirstItem"];
    [coder encodeObject:second forKey:@"NSSecondItem"];
    [coder encodeInteger:attribute forKey:@"NSFirstAttribute"];
    [coder encodeInteger:second ? attribute : 0 forKey:@"NSSecondAttribute"];
    [coder encodeDouble:constant forKey:@"NSConstant"];
}
@end
@interface NibView : NSObject { @public NSArray *subviews, *constraints; }
@end
@implementation NibView
- (void)encodeWithCoder:(NSCoder *)coder
{
    [coder encodeObject:@"NSView" forKey:@"NSClassName"];
    [coder encodeObject:@"{100, 100}" forKey:@"NSFrameSize"];
    [coder encodeObject:@"box" forKey:@"NSReuseIdentifierKey"];
    [coder encodeObject:subviews forKey:@"NSSubviews"];
    [coder encodeObject:constraints forKey:@"NSViewConstraints"];
    [coder encodeBool:YES forKey:@"NSDoNotTranslateAutoresizingMask"];
}
@end

static id nib_constraint(id first, id second, int attribute, float constant)
{
    NibConstraint *c = [[[NibConstraint alloc] init] autorelease];

    c->first = first, c->second = second, c->attribute = attribute, c->constant = constant;
    return c;
}

// a compiled nib of one object with the values yes (type 5) and no (type 4), as ibtool writes them
static void nib_booleans(void)
{
    static const uint8_t body[] = { 0x80, 0x80, 0x82,                        // class 0, values from 0, 2 of them
                                    0x83, 'y', 'e', 's', 0x82, 'n', 'o',     // keys
                                    0x80, 5, 0x81, 4,                        // values
                                    0x89, 0x80, 'N', 'S', 'O', 'b', 'j', 'e', 'c', 't', 0 };
    uint32_t words[10] = { 1, 9, 1, 50, 2, 53, 2, 60, 1, 64 };
    NSMutableData *data = [NSMutableData dataWithBytes:"NIBArchive" length:10];

    [data appendBytes:words length:sizeof(words)];
    [data appendBytes:body length:sizeof(body)];
    NSKeyedUnarchiver *nib = [[[NSClassFromString(@"NSNibArchiveUnarchiver") alloc] initForReadingWithData:data] autorelease];
    CHECK(nib != nil && [nib containsValueForKey:@"yes"] && [nib containsValueForKey:@"no"]);
    CHECK([nib decodeBoolForKey:@"yes"] && ![nib decodeBoolForKey:@"no"]);
}

static void insets(void)
{
    NSButton *push = [NSButton buttonWithTitle:@"Check Automatically" target:nil action:NULL];
    NSTextField *label = [NSTextField labelWithString:@"text"], *field = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 80, 22)] autorelease];
    NSEdgeInsets in = [push alignmentRectInsets];

    CHECK(in.top == 5 && in.left == 7 && in.bottom == 7 && in.right == 7);
    CHECK([label alignmentRectInsets].left == 2 && [label alignmentRectInsets].right == 2 && [field alignmentRectInsets].left == 0);
    CHECK([push intrinsicContentSize].width == ceil([[push cell] cellSize].width) - 14 && [push intrinsicContentSize].height == 20);
}

static void nib_views(void)
{
    NibView *outer = [[[NibView alloc] init] autorelease], *inner = [[[NibView alloc] init] autorelease];
    NSMutableData *data = [NSMutableData data];
    NSKeyedArchiver *archiver = [[[NSKeyedArchiver alloc] initForWritingWithMutableData:data] autorelease];

    inner->constraints = @[ nib_constraint(inner, nil, NSLayoutAttributeWidth, 30), nib_constraint(inner, nil, NSLayoutAttributeHeight, 20) ];
    outer->subviews = @[ inner ];
    outer->constraints = @[ nib_constraint(inner, outer, NSLayoutAttributeLeading, 0), nib_constraint(inner, outer, NSLayoutAttributeTrailing, 0),
                            nib_constraint(inner, outer, NSLayoutAttributeTop, 0), nib_constraint(inner, outer, NSLayoutAttributeBottom, 0) ];
    [archiver setClassName:@"NSCustomView" forClass:[NibView class]];
    [archiver setClassName:@"NSLayoutConstraint" forClass:[NibConstraint class]];
    [archiver encodeObject:outer forKey:@"view"];
    [archiver finishEncoding];
    NSView *view = [[[[NSKeyedUnarchiver alloc] initForReadingWithData:data] autorelease] decodeObjectForKey:@"view"];
    NSView *child = [[view subviews] lastObject];

    CHECK([view class] == [NSView class] && [child class] == [NSView class] && [[child identifier] isEqual:@"box"]);
    CHECK([[view constraints] count] == 4 && [[child constraints] count] == 2 && ![child translatesAutoresizingMaskIntoConstraints]);
    CHECK([[[view constraints] objectAtIndex:0] firstItem] == child && [[[view constraints] objectAtIndex:0] secondItem] == view);
    CHECK(NSEqualSizes([view fittingSize], NSMakeSize(30, 20)));
}

static void autolayout(void)
{
    nib_booleans();
    insets();
    nib_views();
    NSView *box = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 200)] autorelease];
    Counted *a = (Counted *)Placed(box, [Counted class]), *b = (Counted *)Placed(box, [Counted class]);
    NSView *inner = Placed(a, [NSView class]);
    NSLayoutConstraint *width, *top;

    // inequalities, priorities and constraints that reach across the tree
    a->natural = NSMakeSize(100, 20), b->natural = NSMakeSize(50, -1);
    [NSLayoutConstraint activateConstraints:@[
        [[a leadingAnchor] constraintEqualToAnchor:[box leadingAnchor] constant:10],
        top = [[a topAnchor] constraintEqualToAnchor:[box topAnchor] constant:15],
        [[b leadingAnchor] constraintEqualToAnchor:[a trailingAnchor] constant:8],
        [[b trailingAnchor] constraintEqualToAnchor:[box trailingAnchor] constant:-10],
        [[b topAnchor] constraintEqualToAnchor:[a bottomAnchor]],
        [[b bottomAnchor] constraintLessThanOrEqualToAnchor:[box bottomAnchor] constant:-30],
        At([[b heightAnchor] constraintEqualToConstant:500], 700),
        [[inner widthAnchor] constraintEqualToAnchor:[b widthAnchor] multiplier:0.5],
        [[inner heightAnchor] constraintEqualToConstant:5],
        [[inner centerXAnchor] constraintEqualToAnchor:[a centerXAnchor]],
        [[inner bottomAnchor] constraintEqualToAnchor:[a bottomAnchor]],
    ]];
    [a setContentHuggingPriority:251 forOrientation:NSLayoutConstraintOrientationHorizontal];
    CHECK([box needsLayout]);
    [box layoutSubtreeIfNeeded];
    CHECK(![box needsLayout] && a->layouts == 1);
    CHECK(NSEqualRects(FromTop(a), NSMakeRect(10, 15, 100, 20)));
    CHECK(NSEqualRects(FromTop(b), NSMakeRect(118, 35, 172, 135)));
    CHECK(NSEqualSizes([inner frame].size, NSMakeSize(86, 5)) && NSMinX([inner frame]) == 7 && NSMinY([inner frame]) == 0);

    // the view that hugs its content less takes the room
    [a setContentHuggingPriority:100 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [top setConstant:0];
    [box layoutSubtreeIfNeeded];
    CHECK(NSEqualRects(FromTop(a), NSMakeRect(10, 0, 222, 20)) && NSWidth([b frame]) == 50);
    // and gives it up again when the superview shrinks, down to its content and no further
    [box setFrameSize:NSMakeSize(178, 200)];
    [box layoutSubtreeIfNeeded];
    CHECK(NSWidth([a frame]) == 100 && NSWidth([b frame]) == 50);
    int before = a->layouts;
    [box layoutSubtreeIfNeeded];
    CHECK(a->layouts == before);

    // a view that follows its mask next to one that follows constraints
    NSView *masked = [[[NSView alloc] initWithFrame:NSMakeRect(20, 100, 50, 50)] autorelease];
    [masked setAutoresizingMask:NSViewMinXMargin];
    [box addSubview:masked];
    width = [[b heightAnchor] constraintEqualToAnchor:[masked heightAnchor]];
    [width setActive:YES];
    [box setFrameSize:NSMakeSize(278, 200)];
    [box layoutSubtreeIfNeeded];
    CHECK(NSEqualRects([masked frame], NSMakeRect(120, 100, 50, 50)) && NSHeight([b frame]) == 50);

    // one that cannot hold with the others is left out
    [[[inner heightAnchor] constraintEqualToConstant:9] setActive:YES];
    [box layoutSubtreeIfNeeded];
    CHECK(NSHeight([inner frame]) == 5 && NSHeight([b frame]) == 50);

    // the least size the constraints allow, which changes nothing
    NSView *small = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 400, 400)] autorelease];
    Counted *c = (Counted *)Placed(small, [Counted class]);
    c->natural = NSMakeSize(70, 30);
    [small addConstraints:[NSLayoutConstraint constraintsWithVisualFormat:@"H:|-10-[c]-(>=5)-|" options:0 metrics:nil views:@{ @"c": c }]];
    [small addConstraints:[NSLayoutConstraint constraintsWithVisualFormat:@"V:|-3-[c]-4-|" options:0 metrics:nil views:@{ @"c": c }]];
    CHECK(NSEqualSizes([small fittingSize], NSMakeSize(85, 37)) && NSWidth([small frame]) == 400);

    // a window grows with its content, its top left corner stays, and it does not shrink by itself
    NSWindow *window = [[[NSWindow alloc] initWithContentRect:NSMakeRect(300, 300, 60, 40) styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:YES] autorelease];
    [window setReleasedWhenClosed:NO];
    [window setContentView:small];
    CHECK(NSEqualSizes([small frame].size, NSMakeSize(60, 40)));
    NSRect frame = [window frame];
    [window layoutIfNeeded];
    CHECK(NSEqualSizes([small frame].size, NSMakeSize(85, 40)) && NSMaxY([window frame]) == NSMaxY(frame) && NSMinX([window frame]) == NSMinX(frame));
    c->natural = NSMakeSize(20, 10);
    [c invalidateIntrinsicContentSize];
    [window layoutIfNeeded];
    CHECK(NSWidth([small frame]) == 85);

    // text takes more lines where it is narrow
    NSTextField *label = [NSTextField wrappingLabelWithString:@"one two three four five six seven eight nine ten"];
    NSView *column = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 100, 300)] autorelease];
    [label setTranslatesAutoresizingMaskIntoConstraints:NO];
    [column addSubview:label];
    [column addConstraints:[NSLayoutConstraint constraintsWithVisualFormat:@"H:|[l]|" options:0 metrics:nil views:@{ @"l": label }]];
    [column addConstraints:[NSLayoutConstraint constraintsWithVisualFormat:@"V:|[l]" options:0 metrics:nil views:@{ @"l": label }]];
    [label setContentCompressionResistancePriority:200 forOrientation:NSLayoutConstraintOrientationHorizontal];
    [column layoutSubtreeIfNeeded];
    printf("label %s\n", [NSStringFromRect([label frame]) UTF8String]);
    CHECK(NSWidth([label frame]) == 104 && NSHeight([label frame]) > 40);

    CHECK([label contentHuggingPriorityForOrientation:0] == 250 && [label contentHuggingPriorityForOrientation:1] == 750 && [column contentHuggingPriorityForOrientation:1] == 250);

    // every line of a field that is as high as its text is drawn
    NSTextField *lines = [NSTextField wrappingLabelWithString:@"Red words that take three lines in a field that is just wide enough for a few of them"];
    [lines setFont:[NSFont systemFontOfSize:11]];
    [lines setTextColor:[NSColor redColor]];
    [lines setFrameSize:NSMakeSize(170, [[lines cell] cellSizeForBounds:NSMakeRect(0, 0, 170, 1e6)].height)];
    int whole = CountColor(lines, YES);
    [lines setFrameSize:NSMakeSize(170, NSHeight([lines frame]) + 30)];
    printf("lines %d of %d in %g\n", whole, CountColor(lines, YES), NSHeight([lines frame]) - 30);
    CHECK(NSHeight([lines frame]) >= 66 && whole > 100 && CountColor(lines, YES) == whole);

    // baselines of different sizes meet
    NSTextField *big = [NSTextField labelWithString:@"Big"], *little = [NSTextField labelWithString:@"little"];
    [big setFont:[NSFont systemFontOfSize:30]];
    for (NSTextField *text in @[ big, little ])
        [text setTranslatesAutoresizingMaskIntoConstraints:NO], [column addSubview:text];
    [[[little firstBaselineAnchor] constraintEqualToAnchor:[big firstBaselineAnchor]] setActive:YES];
    [[[big topAnchor] constraintEqualToAnchor:[column topAnchor] constant:50] setActive:YES];
    [column layoutSubtreeIfNeeded];
    CHECK(fabs(NSMinY(FromTop(little)) + [little firstBaselineOffsetFromTop] - NSMinY(FromTop(big)) - [big firstBaselineOffsetFromTop]) < 1 && NSMinY(FromTop(little)) > 55);

    // stack views take part
    Counted *one = [[Counted new] autorelease], *two = [[Counted new] autorelease], *three = [[Counted new] autorelease];
    one->natural = NSMakeSize(30, 10), two->natural = NSMakeSize(50, 20), three->natural = NSMakeSize(10, 40);
    NSStackView *stack = [NSStackView stackViewWithViews:@[ one, two, three ]];
    [stack setEdgeInsets:NSEdgeInsetsMake(1, 2, 3, 4)];
    [stack setSpacing:5];
    CHECK(NSEqualSizes([stack fittingSize], NSMakeSize(106, 44)));
    // an arranged view gets its size from the layout, not from the frame it came with
    NSView *filled = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 300, 300)] autorelease];
    Counted *inside = [[Counted new] autorelease];
    inside->natural = NSMakeSize(30, 20);
    [inside setTranslatesAutoresizingMaskIntoConstraints:NO];
    [filled addSubview:inside];
    [NSLayoutConstraint activateConstraints:@[ [[inside leadingAnchor] constraintEqualToAnchor:[filled leadingAnchor]], [[inside trailingAnchor] constraintEqualToAnchor:[filled trailingAnchor]], [[inside topAnchor] constraintEqualToAnchor:[filled topAnchor]], [[inside bottomAnchor] constraintEqualToAnchor:[filled bottomAnchor]] ]];
    CHECK(NSEqualSizes([[NSStackView stackViewWithViews:@[ filled ]] fittingSize], NSMakeSize(30, 20)) && ![filled translatesAutoresizingMaskIntoConstraints]);
    [two setHidden:YES];
    CHECK(NSEqualSizes([stack fittingSize], NSMakeSize(51, 44)));
    [two setHidden:NO];
    [stack setVisibilityPriority:0 forView:two];
    CHECK([two isHidden] && [[stack detachedViews] isEqual:@[ two ]] && [stack fittingSize].width == 51);
    [stack setVisibilityPriority:1000 forView:two];
    CHECK(![two isHidden] && [[stack detachedViews] count] == 0);
    [stack setDistribution:NSStackViewDistributionFillEqually];
    [stack setTranslatesAutoresizingMaskIntoConstraints:NO];
    [column addSubview:stack];
    [NSLayoutConstraint activateConstraints:@[ [[stack leadingAnchor] constraintEqualToAnchor:[column leadingAnchor]], [[stack topAnchor] constraintEqualToAnchor:[column topAnchor]] ]];
    [column setFrameSize:NSMakeSize(400, 300)];
    [column layoutSubtreeIfNeeded];
    CHECK(NSEqualRects(FromTop(stack), NSMakeRect(0, 0, 166, 44)));
    CHECK(NSEqualRects(FromTop(two), NSMakeRect(57, 11, 50, 20)) && NSMinX([three frame]) == 112 && NSWidth([three frame]) == 50);
}

static void strings(void)
{
    NSDictionary *attributes = [NSDictionary dictionaryWithObject:[NSFont systemFontOfSize:20] forKey:NSFontAttributeName];
    NSAttributedString *text = [[[NSAttributedString alloc] initWithString:@"HHHH HHHH HHHH" attributes:attributes] autorelease];
    NSStringDrawingContext *context = [[[NSStringDrawingContext alloc] init] autorelease];
    NSRect line = [text boundingRectWithSize:NSZeroSize options:0 context:nil];
    NSRect lines = [text boundingRectWithSize:NSMakeSize(80, 0) options:NSStringDrawingUsesLineFragmentOrigin context:context];

    printf("line %g %g lines %g %g\n", NSWidth(line), NSHeight(line), NSWidth(lines), NSHeight(lines));
    CHECK(NSWidth(line) > 150 && NSWidth(lines) <= 80 && NSHeight(lines) > 2.5 * NSHeight(line));
    CHECK([context actualScaleFactor] == 1 && NSEqualRects([context totalBounds], lines));
    CHECK(NSEqualRects([@"HHHH HHHH HHHH" boundingRectWithSize:NSMakeSize(80, 0) options:NSStringDrawingUsesLineFragmentOrigin attributes:attributes context:nil], lines));
    CHECK(NSWidth([text boundingRectWithSize:NSMakeSize(80, 0) options:0 context:nil]) == NSWidth(line));

    // shrinks only as far as asked
    [context setMinimumScaleFactor:0.5];
    CHECK(NSWidth([text boundingRectWithSize:NSMakeSize(NSWidth(line) * 0.75, 0) options:0 context:context]) <= NSWidth(line) * 0.75);
    printf("scale %g\n", [context actualScaleFactor]);
    CHECK([context actualScaleFactor] > 0.6 && [context actualScaleFactor] < 0.8);
    [text boundingRectWithSize:NSMakeSize(20, 0) options:0 context:context];
    CHECK([context actualScaleFactor] == 0.5);

    // the origin is the baseline without line fragments, letters without a descender stand on it
    NSRect baseline = Drawn(^{ [text drawWithRect:NSMakeRect(5, 40, 0, 0) options:0]; });
    NSRect box = Drawn(^{ [text drawWithRect:NSMakeRect(5, 10, 80, 80) options:NSStringDrawingUsesLineFragmentOrigin context:nil]; });
    printf("baseline %s box %s\n", [NSStringFromRect(baseline) UTF8String], [NSStringFromRect(box) UTF8String]);
    CHECK(fabs(NSMinY(baseline) - 40) <= 1 && NSWidth(baseline) > 140);
    CHECK(NSWidth(box) < 86 && NSHeight(box) > 2 * NSHeight(baseline));
}

// a window that puts a frame view of its own around its content and answers the content, as Itsycal's does
@interface FramedWindow : NSWindow {
@public
    NSView *inner;
}
@end
@implementation FramedWindow
- (NSView *)contentView { return inner; }
@end

static void framed_window(void)
{
    FramedWindow *w = [[FramedWindow alloc] initWithContentRect:NSMakeRect(200, 200, 50, 50) styleMask:0 backing:NSBackingStoreBuffered defer:NO];
    NSView *frame = [[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 50, 50)] autorelease], *inner = [[NSView alloc] init];

    [w setContentView:frame];
    w->inner = inner;
    [inner setTranslatesAutoresizingMaskIntoConstraints:NO];
    [frame addSubview:inner];
    NSDictionary *views = @{ @"inner" : inner };
    [frame addConstraints:[NSLayoutConstraint constraintsWithVisualFormat:@"H:|-5-[inner(120)]-5-|" options:0 metrics:nil views:views]];
    [frame addConstraints:[NSLayoutConstraint constraintsWithVisualFormat:@"V:|-20-[inner(80)]-10-|" options:0 metrics:nil views:views]];
    [w layoutIfNeeded];
    [w layoutIfNeeded];
    CHECK(NSEqualSizes([w frame].size, NSMakeSize(130, 110)) && NSEqualRects([inner frame], NSMakeRect(5, 10, 120, 80)));
    CHECK([[[[inner constraints] lastObject] description] rangeOfString:@".height == 80 active>"].location != NSNotFound);
}

// ---- a view's opacity, custom boxes, constraints of a view that leaves

@interface Ink : NSView
@end
@implementation Ink
- (void)drawRect:(NSRect)rect { [[NSColor redColor] set]; NSRectFill([self bounds]); }
@end

static NSColor *ink_at(NSBitmapImageRep *rep, NSInteger x, NSInteger y)
{
    return [[rep colorAtX:x * [rep pixelsWide] / 100 y:y * [rep pixelsHigh] / 100] colorUsingColorSpaceName:NSDeviceRGBColorSpace];
}

static void drawing(void)
{
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(500, 300, 100, 100) styleMask:0 backing:NSBackingStoreBuffered defer:NO];
    Ink *ink = [[Ink alloc] initWithFrame:NSMakeRect(50, 0, 50, 100)], *inside = [[Ink alloc] initWithFrame:NSMakeRect(10, 10, 30, 30)];
    NSBox *plain = [[NSBox alloc] initWithFrame:NSMakeRect(0, 0, 40, 40)];
    NSView *content = [w contentView];

    [w setBackgroundColor:[NSColor whiteColor]];
    [plain setBoxType:NSBoxCustom];
    [plain setBorderWidth:0];
    [plain setFillColor:[NSColor whiteColor]];
    [content addSubview:plain];
    [content addSubview:ink];
    [ink addSubview:inside];
    double full[2] = { 0, 0 };
    for (int faded = 0; faded < 3; faded++) {
        [ink setAlphaValue:1 - faded * 0.5];
        for (int cached = 0; cached < 2; cached++) {
            NSBitmapImageRep *rep;
            [w orderFront:nil];
            if (cached) {
                rep = [content bitmapImageRepForCachingDisplayInRect:[content bounds]];
                [content cacheDisplayInRect:[content bounds] toBitmapImageRep:rep];
            } else {
                [content display];
                [content lockFocus];
                rep = [[[NSBitmapImageRep alloc] initWithFocusedViewRect:[content bounds]] autorelease];
                [content unlockFocus];
            }
            NSColor *over = ink_at(rep, 75, 75), *clean = ink_at(rep, 48, 75), *edge = ink_at(rep, 53, 97), *box = ink_at(rep, 0, 80);
            // cached over nothing the fade is in the alpha, on the window's white it is in the green
            double seen = cached ? [over alphaComponent] : 1 - [over greenComponent], left = cached ? [clean alphaComponent] : 1 - [clean greenComponent];
            double corner = cached ? [edge alphaComponent] : 1 - [edge greenComponent];
            printf("  alpha %g cached %d: %g %g %g\n", [ink alphaValue], cached, seen, corner, left);
            // the window's own color space leaves some green in red, so the fade is measured against the plain view
            if (faded == 0)
                full[cached] = seen;
            CHECK(full[cached] > 0.7 && fabs(seen - full[cached] * [ink alphaValue]) < 0.02 && fabs(corner - seen) < 0.02 && left < 0.02);
            CHECK([box redComponent] > 0.99);
        }
    }

    NSView *outer = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 80, 80)], *middle = [[NSView alloc] init], *leaf = [[NSView alloc] init];
    [outer addSubview:middle];
    [middle addSubview:leaf];
    NSLayoutConstraint *far = [[leaf leadingAnchor] constraintEqualToAnchor:[outer leadingAnchor] constant:3];
    NSLayoutConstraint *near = [[leaf topAnchor] constraintEqualToAnchor:[middle topAnchor]];
    [NSLayoutConstraint activateConstraints:@[ far, near ]];
    CHECK([[outer constraints] count] == 1 && [[middle constraints] count] == 1);
    [middle removeFromSuperview];
    CHECK([[outer constraints] count] == 0 && ![far isActive] && [near isActive] && [[middle constraints] count] == 1);
}

// ---- view controllers in and over each other, GIF frames

@interface Child : NSViewController {
@public
    int minded;
    BOOL refuse;
}
@end
@implementation Child
- (void)loadView { [self setView:[[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 120, 60)] autorelease]]; }
- (void)preferredContentSizeDidChangeForViewController:(NSViewController *)c { minded++; }
- (BOOL)commitEditing { return !refuse && [super commitEditing]; }
@end

@interface Animator : NSObject <NSViewControllerPresentationAnimator> {
@public
    int shown, gone;
}
@end
@implementation Animator
- (void)animatePresentationOfViewController:(NSViewController *)c fromViewController:(NSViewController *)f { shown++; }
- (void)animateDismissalOfViewController:(NSViewController *)c fromViewController:(NSViewController *)f { gone++; }
@end

static BOOL raises(void (^block)(void))
{
    @try { block(); } @catch (NSException *e) { return YES; }
    return NO;
}

static void spin(double seconds)
{
    [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:seconds]];
}

static const unsigned char twoFrames[] = {
    0x47, 0x49, 0x46, 0x38, 0x39, 0x61, 0x02, 0x00, 0x02, 0x00, 0xf1, 0x00, 0x00, 0xff, 0x00, 0x00,
    0x00, 0x00, 0xff, 0x00, 0xff, 0x00, 0x00, 0x00, 0x00, 0x21, 0xff, 0x0b, 0x4e, 0x45, 0x54, 0x53,
    0x43, 0x41, 0x50, 0x45, 0x32, 0x2e, 0x30, 0x03, 0x01, 0x03, 0x00, 0x00, 0x21, 0xf9, 0x04, 0x04,
    0x14, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00, 0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00, 0x02, 0x04,
    0x04, 0x41, 0x10, 0x05, 0x00, 0x21, 0xf9, 0x04, 0x04, 0x32, 0x00, 0x00, 0x00, 0x2c, 0x00, 0x00,
    0x00, 0x00, 0x02, 0x00, 0x02, 0x00, 0x00, 0x02, 0x04, 0x0c, 0xc3, 0x30, 0x05, 0x00, 0x3b
};

static void controllers_test(void)
{
    Child *a = [[Child alloc] init], *b = [[Child alloc] init], *c = [[Child alloc] init];

    framed_window();

    [a addChildViewController:b];
    [a insertChildViewController:c atIndex:0];
    CHECK([[a childViewControllers] isEqual:(@[ c, b ])] && [b parentViewController] == a && [a parentViewController] == nil);
    [b addChildViewController:c];
    CHECK([[a childViewControllers] isEqual:@[ b ]] && [c parentViewController] == b);
    [c setPreferredContentSize:NSMakeSize(200, 90)];
    CHECK(b->minded == 1 && a->minded == 0 && NSEqualSizes([c preferredContentSize], NSMakeSize(200, 90)));
    [c setPreferredContentSize:NSMakeSize(200, 90)];
    CHECK(b->minded == 1);
    [c removeFromParentViewController];
    CHECK([c parentViewController] == nil && [[b childViewControllers] count] == 0);
    CHECK(raises(^{ [a insertChildViewController:c atIndex:7]; }));
    [a setChildViewControllers:@[ c, b ]];
    CHECK([[a childViewControllers] isEqual:(@[ c, b ])] && [c parentViewController] == a);
    CHECK([a viewIfLoaded] == nil && ![a isViewLoaded]);
    [a loadViewIfNeeded];
    CHECK([a viewIfLoaded] != nil && [a isViewLoaded]);

    // an editor that refuses keeps the edit
    [a objectDidBeginEditing:b];
    CHECK([a commitEditing]);
    b->refuse = YES;
    CHECK(![a commitEditing]);
    [a objectDidEndEditing:b];
    CHECK([a commitEditing]);

    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(300, 300, 400, 300) styleMask:15 backing:NSBackingStoreBuffered defer:NO];
    Animator *animator = [[Animator alloc] init];
    Child *shown = [[Child alloc] init];

    CHECK(raises(^{ [a presentViewController:shown animator:(id)animator]; }));
    [w setContentView:[a view]];
    [w orderFront:nil];
    CHECK(raises(^{ [a presentViewController:shown animator:nil]; }));
    [a presentViewController:shown animator:(id)animator];
    CHECK(animator->shown == 1 && [[a presentedViewControllers] isEqual:@[ shown ]] && [shown presentingViewController] == a);
    CHECK(raises(^{ [a presentViewController:shown animator:(id)animator]; }));
    [shown dismissController:nil];
    CHECK(animator->gone == 1 && [a presentedViewControllers] == nil && [shown presentingViewController] == nil);

    [a presentViewControllerAsSheet:shown];
    spin(1);
    CHECK([w attachedSheet] != nil && [w attachedSheet] == [[shown view] window]);
    [a dismissViewController:shown];
    spin(1);
    CHECK([w attachedSheet] == nil && [a presentedViewControllers] == nil);

    [a presentViewControllerAsModalWindow:shown];
    NSWindow *modal = [[[[shown view] window] retain] autorelease];
    __block BOOL ran = NO;
    [[NSRunLoop currentRunLoop] performInModes:@[ NSModalPanelRunLoopMode ] block:^{
        ran = [NSApp modalWindow] == modal;
        [a dismissViewController:shown];
    }];
    spin(1);
    CHECK(modal != nil && ran && [NSApp modalWindow] == nil && ![modal isVisible]);

    // a popover takes the size its controller asks for, also while it is shown
    [shown setPreferredContentSize:NSMakeSize(180, 70)];
    [a presentViewController:shown asPopoverRelativeToRect:NSMakeRect(10, 10, 20, 20) ofView:[a view] preferredEdge:NSMaxYEdge
                    behavior:NSPopoverBehaviorApplicationDefined];
    CHECK([[[shown view] window] isVisible] && NSEqualSizes([[shown view] frame].size, NSMakeSize(180, 70)));
    [shown setPreferredContentSize:NSMakeSize(220, 110)];
    CHECK(NSEqualSizes([[shown view] frame].size, NSMakeSize(220, 110)));
    CHECK(NSEqualSizes([[[shown view] window] frame].size, NSMakeSize(220, 110)));
    [a dismissViewController:shown];
    CHECK(![[[shown view] window] isVisible] && [a presentedViewControllers] == nil);

    NSData *gif = [NSData dataWithBytes:twoFrames length:sizeof(twoFrames)];
    NSArray *reps = [NSBitmapImageRep imageRepsWithData:gif];
    NSBitmapImageRep *rep = [reps lastObject];
    CHECK([reps count] == 1 && [[rep valueForProperty:NSImageFrameCount] intValue] == 2);
    CHECK([[rep valueForProperty:NSImageLoopCount] intValue] == 3 && [[rep valueForProperty:NSImageCurrentFrame] intValue] == 0);
    CHECK(fabs([[rep valueForProperty:NSImageCurrentFrameDuration] doubleValue] - 0.2) < 1e-6);
    CHECK([[rep colorAtX:0 y:0] redComponent] > 0.9 && [[rep colorAtX:0 y:0] blueComponent] < 0.1);
    [rep setProperty:NSImageCurrentFrame withValue:@1];
    CHECK([[rep colorAtX:1 y:1] blueComponent] > 0.9 && [[rep colorAtX:1 y:1] redComponent] < 0.1);
    CHECK([[rep valueForProperty:NSImageCurrentFrame] intValue] == 1);
    CHECK(fabs([[rep valueForProperty:NSImageCurrentFrameDuration] doubleValue] - 0.5) < 1e-6);
    [rep setProperty:NSImageCompressionFactor withValue:@0.5];
    CHECK([[rep valueForProperty:NSImageCompressionFactor] isEqual:@0.5]);
    [rep setProperty:NSImageCompressionFactor withValue:nil];
    CHECK([rep valueForProperty:NSImageCompressionFactor] == nil);
    CHECK(NSUnderlineByWordMask == NSUnderlineStyleByWord);

    // a separator draws one line, not the title every new box has
    NSBox *line = [[NSBox alloc] initWithFrame:NSMakeRect(0, 0, 60, 20)];
    [line setBoxType:NSBoxSeparator];
    NSBitmapImageRep *ink = [line bitmapImageRepForCachingDisplayInRect:[line bounds]];
    [line cacheDisplayInRect:[line bounds] toBitmapImageRep:ink];
    int rows = 0;
    for (NSInteger y = 0; y < [ink pixelsHigh]; y++) {
        BOOL inked = NO;
        for (NSInteger x = 0; x < [ink pixelsWide]; x++)
            inked |= [[ink colorAtX:x y:y] alphaComponent] > 0.05;
        rows += inked;
    }
    CHECK(rows >= 1 && rows <= 2 * [ink pixelsHigh] / 20);
}

// ---- Metal argument buffers: a kernel that finds its buffers, texture, sampler and scale in one

typedef struct { NSUInteger w, h, d; } Size3;
typedef struct { Size3 origin, size; } Region;

@protocol ArgumentMetal
+ (id)argumentDescriptor;
- (void)setDataType:(NSUInteger)type;
- (void)setIndex:(NSUInteger)index;
- (void)setArrayLength:(NSUInteger)length;
- (id)newArgumentEncoderWithArguments:(NSArray *)arguments;
- (id)newArgumentEncoderWithBufferIndex:(NSUInteger)index;
- (NSUInteger)encodedLength;
- (void)setArgumentBuffer:(id)buffer offset:(NSUInteger)offset;
- (void)setBuffer:(id)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index;
- (void)setTexture:(id)texture atIndex:(NSUInteger)index;
- (void)setSamplerState:(id)sampler atIndex:(NSUInteger)index;
- (void *)constantDataAtIndex:(NSUInteger)index;
- (id)newLibraryWithSource:(NSString *)source options:(id)options error:(NSError **)error;
- (id)newFunctionWithName:(NSString *)name;
- (id)newComputePipelineStateWithFunction:(id)function error:(NSError **)error;
- (id)newBufferWithLength:(NSUInteger)length options:(NSUInteger)options;
- (void *)contents;
- (id)newTextureWithDescriptor:(id)descriptor;
- (id)newSamplerStateWithDescriptor:(id)descriptor;
+ (id)texture2DDescriptorWithPixelFormat:(NSUInteger)f width:(NSUInteger)w height:(NSUInteger)h mipmapped:(BOOL)m;
- (void)replaceRegion:(Region)r mipmapLevel:(NSUInteger)l withBytes:(const void *)b bytesPerRow:(NSUInteger)n;
- (id)commandBuffer;
- (id)computeCommandEncoder;
- (void)setComputePipelineState:(id)state;
- (id)newRenderPipelineStateWithDescriptor:(id)descriptor error:(NSError **)error;
- (id)renderCommandEncoderWithDescriptor:(id)descriptor;
- (void)setRenderPipelineState:(id)state;
- (void)setVertexBuffer:(id)buffer offset:(NSUInteger)offset atIndex:(NSUInteger)index;
- (void)drawPrimitives:(NSUInteger)type vertexStart:(NSUInteger)start vertexCount:(NSUInteger)count;
- (void)getBytes:(void *)bytes bytesPerRow:(NSUInteger)n fromRegion:(Region)r mipmapLevel:(NSUInteger)l;
- (void)dispatchThreadgroups:(Size3)groups threadsPerThreadgroup:(Size3)threads;
- (void)endEncoding;
- (void)commit;
- (void)waitUntilCompleted;
@end

static id argument(NSUInteger type, NSUInteger index)
{
    id d = [(Class<ArgumentMetal>)NSClassFromString(@"MTLArgumentDescriptor") argumentDescriptor];

    [(id<ArgumentMetal>)d setDataType:type];
    [(id<ArgumentMetal>)d setIndex:index];
    return d;
}

static void argumentDraw(id<ArgumentMetal> device, id<ArgumentMetal> queue, unsigned index);
static void argumentChoice(id<ArgumentMetal> device, id<ArgumentMetal> queue);

static void arguments_test(void)
{
    static NSString *const source = @"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct Args { constant float4 *tint [[id(0)]]; device float4 *out [[id(1)]]; texture2d<float> tex [[id(2)]];"
        " sampler smp [[id(3)]]; float scale [[id(4)]]; };\n"
        "kernel void argk(constant Args &a [[buffer(0)]], uint i [[thread_position_in_grid]]) {"
        " a.out[i] = a.tex.sample(a.smp, float2(0.5, 0.5), level(0)) * *a.tint * a.scale + float(i); }\n";
    void *metal = dlopen("/System/Library/Frameworks/Metal.framework/Metal", RTLD_LAZY);
    id<ArgumentMetal> device = ((id (*)(void))dlsym(metal, "MTLCreateSystemDefaultDevice"))(), queue = [(id)device newCommandQueue];
    NSError *error = nil;
    id<ArgumentMetal> library = [device newLibraryWithSource:source options:nil error:&error];
    id<ArgumentMetal> function = [library newFunctionWithName:@"argk"];
    id<ArgumentMetal> state = [device newComputePipelineStateWithFunction:function error:&error];

    CHECK(state != nil);
    if (state == nil)
        printf("  %s\n", [[error description] UTF8String]);
    // the layout from the shader and the one from descriptors agree
    id<ArgumentMetal> byShader = [function newArgumentEncoderWithBufferIndex:0];
    id<ArgumentMetal> byHand = [device newArgumentEncoderWithArguments:@[ argument(3, 4), argument(60, 0), argument(60, 1),
                                                                          argument(58, 2), argument(59, 3) ]];
    CHECK(byShader != nil && [byShader encodedLength] == 40 && [byHand encodedLength] == 40);
    CHECK([function newArgumentEncoderWithBufferIndex:5] == nil);

    id<ArgumentMetal> tint = [device newBufferWithLength:32 options:0], out = [device newBufferWithLength:64 options:0];
    static const float half[4] = { 1, 0.5, 0.25, 1 };
    memcpy((char *)[tint contents] + 16, half, 16);
    id<ArgumentMetal> tex = [device newTextureWithDescriptor:[(Class<ArgumentMetal>)NSClassFromString(@"MTLTextureDescriptor")
                                 texture2DDescriptorWithPixelFormat:70 width:1 height:1 mipmapped:NO]];
    static const unsigned char pixel[4] = { 255, 255, 255, 255 };
    Region all = { { 0, 0, 0 }, { 1, 1, 1 } };
    [tex replaceRegion:all mipmapLevel:0 withBytes:pixel bytesPerRow:4];
    id sampler = [device newSamplerStateWithDescriptor:[[[NSClassFromString(@"MTLSamplerDescriptor") alloc] init] autorelease]];
    for (id<ArgumentMetal> encoder in @[ byShader, byHand ]) {
        id<ArgumentMetal> args = [device newBufferWithLength:256 + [encoder encodedLength] options:0];
        [encoder setArgumentBuffer:args offset:256];
        [encoder setBuffer:tint offset:16 atIndex:0];
        [encoder setBuffer:out offset:0 atIndex:1];
        [encoder setTexture:tex atIndex:2];
        [encoder setSamplerState:sampler atIndex:3];
        *(float *)[encoder constantDataAtIndex:4] = 2;
        CHECK([encoder constantDataAtIndex:0] == NULL && [encoder constantDataAtIndex:9] == NULL);
        memset([out contents], 0, 64);
        id<ArgumentMetal> cb = [queue commandBuffer], ce = [cb computeCommandEncoder];
        [ce setComputePipelineState:state];
        [ce setBuffer:args offset:256 atIndex:0];
        Size3 groups = { 4, 1, 1 }, threads = { 1, 1, 1 };
        [ce dispatchThreadgroups:groups threadsPerThreadgroup:threads];
        [ce endEncoding];
        [cb commit];
        [cb waitUntilCompleted];
        const float *o = [out contents];
        CHECK(fabs(o[0] - 2) < 0.01 && fabs(o[1] - 1) < 0.01 && fabs(o[2] - 0.5) < 0.01 && fabs(o[12] - 5) < 0.01);
    }
    argumentDraw(device, queue, 1);
    argumentDraw(device, queue, 20);
    argumentChoice(device, queue);
}

// what a run of shifts and batches must leave, against one index at a time
static void archives(void)
{
    BOOL same = YES;

    srandom(7);
    for (int round = 0; round < 2000 && same; round++) {
        NSMutableIndexSet *set = [NSMutableIndexSet indexSet], *slow = [NSMutableIndexSet indexSet];
        for (int i = 0; i < 6; i++)
            [set addIndexesInRange:NSMakeRange(random() % 40, random() % 6)];
        NSUInteger start = random() % 45;
        NSInteger by = random() % 41 - 20;
        [set enumerateIndexesUsingBlock:^(NSUInteger i, BOOL *stop) {
            NSInteger to = i < start ? (NSInteger)i : (NSInteger)i + by;
            if (to >= 0 && !(i < start && by < 0 && (NSInteger)i >= (NSInteger)start + by))
                [slow addIndex:to];
        }];
        [set shiftIndexesStartingAtIndex:start by:by];
        same = [set isEqual:slow];
    }
    CHECK(same);

    NSMutableIndexSet *runs = [NSMutableIndexSet indexSetWithIndexesInRange:NSMakeRange(3, 4)];
    [runs addIndex:90];
    CHECK([[NSKeyedUnarchiver unarchiveObjectWithData:[NSKeyedArchiver archivedDataWithRootObject:runs]] isEqual:runs]);
    NSCountedSet *counted = [NSCountedSet setWithObjects:@"x", @"x", @"y", nil];
    id copy = [[counted copy] autorelease], back = [NSKeyedUnarchiver unarchiveObjectWithData:[NSKeyedArchiver archivedDataWithRootObject:counted]];
    CHECK([copy countForObject:@"x"] == 2 && [back countForObject:@"x"] == 2 && [back countForObject:@"y"] == 1);
    for (NSString *text in @[ @"-12345678901234567890.123456789", @"NaN", @"0" ]) {
        NSDecimalNumber *number = [NSDecimalNumber decimalNumberWithString:text];
        back = [NSKeyedUnarchiver unarchiveObjectWithData:[NSKeyedArchiver archivedDataWithRootObject:number]];
        CHECK([back isKindOfClass:[NSDecimalNumber class]] && [[back description] isEqual:[number description]]);
    }
    NSError *error = nil;
    NSArray *values = @[ @"a", @1, [NSDate date], [NSURL URLWithString:@"http://localhost/"], [NSNull null], [NSColor redColor], [NSFont systemFontOfSize:12],
                         [NSParagraphStyle defaultParagraphStyle], runs, counted, [NSUUID UUID] ];
    for (id value in values) {
        NSData *data = [NSKeyedArchiver archivedDataWithRootObject:value requiringSecureCoding:YES error:&error];
        if (data == nil)
            printf("  %s: %s\n", object_getClassName(value), [[error description] UTF8String]);
        CHECK(data != nil && error == nil);
    }
    CHECK([NSKeyedArchiver archivedDataWithRootObject:@[ [[NSObject new] autorelease] ] requiringSecureCoding:NO error:&error] == nil && [error code] == 4866);
    error = nil;
    CHECK([NSKeyedArchiver archivedDataWithRootObject:[[[NSView alloc] initWithFrame:NSZeroRect] autorelease] requiringSecureCoding:YES error:&error] == nil && error != nil);
}

static int parentsFreed;
@interface FreedParent : NSViewController
@end
@implementation FreedParent
- (void)dealloc
{
    parentsFreed++;
    [super dealloc];
}
@end

// a child and a view that outlive their controller know nothing of it
static void controllerEnd(void)
{
    NSViewController *child = [[NSViewController alloc] init];
    NSView *view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)];

    [child setView:[[[NSView alloc] initWithFrame:NSMakeRect(0, 0, 10, 10)] autorelease]];
    @autoreleasepool {
        FreedParent *parent = [[FreedParent alloc] init];

        [parent setView:view];
        [parent addChildViewController:child];
        CHECK([child parentViewController] == parent);
        [parent release];
    }
    CHECK(parentsFreed == 1 && [child parentViewController] == nil && [child retainCount] == 1);

    // a view with constraints asks its controller for updates in a pass
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 80, 80) styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    [window setReleasedWhenClosed:NO];
    [[window contentView] addSubview:view];
    [view setNeedsUpdateConstraints:YES];
    [window layoutIfNeeded];
    [window orderFront:nil];

    // the presenter lives until what it shows is dismissed
    @autoreleasepool {
        FreedParent *presenter = [[FreedParent alloc] init];

        [presenter setView:view];
        [presenter presentViewControllerAsSheet:child];
        [presenter release];
    }
    CHECK(parentsFreed == 1 && [child presentingViewController] != nil);
    @autoreleasepool {
        [child dismissController:nil];
    }
    CHECK(parentsFreed == 2 && [child presentingViewController] == nil);
    [window close];
    [window release];
    [view release];
    [child release];
}

// a vertex shader with an argument buffer at 0 and its vertices at INDEX, which the argument's buffer must keep off
static void argumentDraw(id<ArgumentMetal> device, id<ArgumentMetal> queue, unsigned index)
{
    static NSString *const source = @"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct VArgs { constant float4 *color [[id(0)]]; }; struct In { float2 pos [[attribute(0)]]; };"
        " struct Out { float4 pos [[position]]; float4 color; };\n"
        "vertex Out argv(In in [[stage_in]], constant VArgs &a [[buffer(0)]]) { Out o; o.pos = float4(in.pos, 0, 1); o.color = *a.color; return o; }\n"
        "fragment float4 argf(Out in [[stage_in]]) { return in.color; }\n";
    static const float corners[6] = { -1, -1, 3, -1, -1, 3 }, color[4] = { 1, 0.5, 0, 1 };
    NSError *error = nil;
    id<ArgumentMetal> library = [device newLibraryWithSource:source options:nil error:&error];
    id<ArgumentMetal> vertex = [library newFunctionWithName:@"argv"], fragment = [library newFunctionWithName:@"argf"];
    id fetch = [[[NSClassFromString(@"MTLVertexDescriptor") alloc] init] autorelease], attribute = [[fetch valueForKey:@"attributes"] objectAtIndexedSubscript:0];
    id pipeline = [[[NSClassFromString(@"MTLRenderPipelineDescriptor") alloc] init] autorelease];

    CHECK(vertex != nil && fragment != nil);
    if (vertex == nil || fragment == nil) {
        printf("  %s\n", [[error description] UTF8String]);
        return;
    }
    [attribute setValue:@29 forKey:@"format"];
    [attribute setValue:@(index) forKey:@"bufferIndex"];
    [[[fetch valueForKey:@"layouts"] objectAtIndexedSubscript:index] setValue:@8 forKey:@"stride"];
    [pipeline setValue:(id)vertex forKey:@"vertexFunction"];
    [pipeline setValue:(id)fragment forKey:@"fragmentFunction"];
    [pipeline setValue:fetch forKey:@"vertexDescriptor"];
    [[[pipeline valueForKey:@"colorAttachments"] objectAtIndexedSubscript:0] setValue:@70 forKey:@"pixelFormat"];
    id state = [device newRenderPipelineStateWithDescriptor:pipeline error:&error];
    CHECK(state != nil);

    id<ArgumentMetal> encoder = [vertex newArgumentEncoderWithBufferIndex:0], args = [device newBufferWithLength:64 options:0];
    id<ArgumentMetal> colors = [device newBufferWithLength:16 options:0], vertices = [device newBufferWithLength:sizeof(corners) options:0];
    memcpy([colors contents], color, sizeof(color));
    memcpy([vertices contents], corners, sizeof(corners));
    [encoder setArgumentBuffer:args offset:0];
    [encoder setBuffer:colors offset:0 atIndex:0];

    id about = [(Class<ArgumentMetal>)NSClassFromString(@"MTLTextureDescriptor") texture2DDescriptorWithPixelFormat:70 width:4 height:4 mipmapped:NO];
    [about setValue:@5 forKey:@"usage"];
    id<ArgumentMetal> target = [device newTextureWithDescriptor:about];
    id pass = [NSClassFromString(@"MTLRenderPassDescriptor") performSelector:@selector(renderPassDescriptor)];
    id first = [[pass valueForKey:@"colorAttachments"] objectAtIndexedSubscript:0];
    [first setValue:(id)target forKey:@"texture"];
    [first setValue:@2 forKey:@"loadAction"];
    [first setValue:@1 forKey:@"storeAction"];
    id<ArgumentMetal> cb = [queue commandBuffer], re = [cb renderCommandEncoderWithDescriptor:pass];
    [re setRenderPipelineState:state];
    [re setVertexBuffer:args offset:0 atIndex:0];
    [re setVertexBuffer:vertices offset:0 atIndex:index];
    [re drawPrimitives:3 vertexStart:0 vertexCount:3];
    [re endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    unsigned char got[64] = { 0 };
    Region all = { { 0, 0, 0 }, { 4, 4, 1 } };
    [target getBytes:got bytesPerRow:16 fromRegion:all mipmapLevel:0];
    printf("  vertices at %u: %d %d %d %d\n", index, got[40], got[41], got[42], got[43]);
    CHECK(got[40] == 255 && abs(got[41] - 128) <= 1 && got[42] == 0 && got[43] == 255);
}

// a resource pointer chosen at run time is right or refused, never something else
static void argumentChoice(id<ArgumentMetal> device, id<ArgumentMetal> queue)
{
    static NSString *const source = @"#include <metal_stdlib>\nusing namespace metal;\n"
        "struct CArgs { constant float *value [[id(0)]]; };\n"
        "kernel void argc(constant CArgs &a [[buffer(0)]], constant CArgs &b [[buffer(1)]], device float *out [[buffer(2)]],"
        " uint i [[thread_position_in_grid]]) { constant CArgs *p = (i & 1) ? &a : &b; out[i] = *p->value; }\n";
    NSError *error = nil;
    id<ArgumentMetal> function = [(id<ArgumentMetal>)[device newLibraryWithSource:source options:nil error:&error] newFunctionWithName:@"argc"];
    id state = function != nil ? [device newComputePipelineStateWithFunction:function error:&error] : nil;
    id<ArgumentMetal> out = [device newBufferWithLength:64 options:0], cb = [queue commandBuffer], ce = [cb computeCommandEncoder];
    Size3 groups = { 4, 1, 1 }, threads = { 1, 1, 1 };

    if (state == nil) {
        printf("  the choice is refused: %s\n", [[error description] UTF8String]);
        return;
    }
    [ce setComputePipelineState:state];
    for (unsigned i = 0; i < 2; i++) {
        id<ArgumentMetal> encoder = [function newArgumentEncoderWithBufferIndex:i], args = [device newBufferWithLength:64 options:0];
        id<ArgumentMetal> value = [device newBufferWithLength:16 options:0];
        *(float *)[value contents] = i + 5;
        [encoder setArgumentBuffer:args offset:0];
        [encoder setBuffer:value offset:0 atIndex:0];
        [ce setBuffer:args offset:0 atIndex:i];
    }
    [ce setBuffer:out offset:0 atIndex:2];
    [ce dispatchThreadgroups:groups threadsPerThreadgroup:threads];
    [ce endEncoding];
    [cb commit];
    [cb waitUntilCompleted];
    const float *o = [out contents];
    printf("  a pointer chosen at run time: %g %g %g %g\n", o[0], o[1], o[2], o[3]);
    CHECK((o[0] == 6 && o[1] == 5 && o[2] == 6 && o[3] == 5) || (o[0] == 0 && o[1] == 0 && o[2] == 0 && o[3] == 0));
}

// AVFoundation is loaded at run time, these are its calls
@interface NSObject (TaggedFile)
+ (NSArray *)metadataItemsFromArray:(NSArray *)items withKey:(id)key keySpace:(NSString *)keySpace;
+ (NSArray *)metadataItemsFromArray:(NSArray *)items filteredByIdentifier:(NSString *)identifier;
@end

static void AddFrame(NSMutableData *data, const char *name, const void *body, unsigned length) {
    unsigned char head[10] = { name[0], name[1], name[2], name[3], length >> 24, length >> 16, length >> 8, length, 0, 0 };

    [data appendBytes:head length:10];
    [data appendBytes:body length:length];
}

// AVURLAsset reads the ID3 frames at the start of an MP3 file
static void metadata(void) {
    void *av = dlopen("/System/Library/Frameworks/AVFoundation.framework/AVFoundation", RTLD_LAZY);
    NSString **space = dlsym(av, "AVMetadataKeySpaceID3"), **common = dlsym(av, "AVMetadataKeySpaceCommon"), **artist = dlsym(av, "AVMetadataCommonKeyArtist");
    NSString **title = dlsym(av, "AVMetadataIdentifierID3MetadataTitleDescription"), **comments = dlsym(av, "AVMetadataID3MetadataKeyComments");
    NSString **artwork = dlsym(av, "AVMetadataCommonKeyArtwork"), **info = dlsym(av, "AVMetadataExtraAttributeInfoKey");
    Class assets = NSClassFromString(@"AVURLAsset"), items = NSClassFromString(@"AVMetadataItem");
    NSMutableData *frames = [NSMutableData data], *file = [NSMutableData data];
    NSString *path = [NSTemporaryDirectory() stringByAppendingPathComponent:@"akff2-tagged.mp3"];

    CHECK(space != NULL && common != NULL && artist != NULL && title != NULL && comments != NULL && artwork != NULL && info != NULL && assets != nil && items != nil);
    if (space == NULL || common == NULL || artist == NULL || title == NULL || comments == NULL || artwork == NULL || info == NULL || assets == nil)
        return;
    AddFrame(frames, "TIT2", "\1\xff\xfeS\0\xe4\0", 7);
    AddFrame(frames, "TPE1", "\0Someone", 8);
    AddFrame(frames, "TRCK", "\0" "7", 2);
    AddFrame(frames, "COMM", "\0engnote\0a remark", 17);
    AddFrame(frames, "APIC", "\0image/png\0\3cover\0\x89PNG", 22);
    [frames increaseLengthBy:40];
    unsigned size = [frames length];
    unsigned char head[10] = { 'I', 'D', '3', 3, 0, 0, size >> 21 & 127, size >> 14 & 127, size >> 7 & 127, size & 127 };
    [file appendBytes:head length:10];
    [file appendData:frames];
    [file appendBytes:"\xff\xfb\x90\x00" length:4];
    CHECK([file writeToFile:path atomically:YES]);

    id asset = [assets performSelector:@selector(assetWithURL:) withObject:[NSURL fileURLWithPath:path]];
    NSArray *all = [asset valueForKey:@"metadata"], *shared = [asset valueForKey:@"commonMetadata"];
    CHECK([all count] == 5 && [shared count] == 3);
    id found = [[items metadataItemsFromArray:shared withKey:*artist keySpace:*common] lastObject];
    CHECK([[found stringValue] isEqual:@"Someone"] && [[found valueForKey:@"keySpace"] isEqual:*space]);
    found = [[items metadataItemsFromArray:all filteredByIdentifier:*title] lastObject];
    CHECK([[found stringValue] isEqual:@"S\u00e4"]);
    CHECK([[items performSelector:@selector(identifierForKey:keySpace:) withObject:@"TIT2" withObject:*space] isEqual:*title] &&
          [[found valueForKey:@"identifier"] isEqual:*title]);
    found = [[items metadataItemsFromArray:all withKey:*comments keySpace:*space] lastObject];
    CHECK([[found stringValue] isEqual:@"a remark"] && [[[found valueForKey:@"extraAttributes"] objectForKey:*info] isEqual:@"note"]);
    found = [[items metadataItemsFromArray:shared withKey:*artwork keySpace:*common] lastObject];
    CHECK([[found valueForKey:@"dataValue"] isEqual:[NSData dataWithBytes:"\x89PNG" length:4]]);
    CHECK([[[[items metadataItemsFromArray:all withKey:@"TRCK" keySpace:nil] lastObject] valueForKey:@"numberValue"] intValue] == 7);

    // a cut off file gives what is whole, any other file nothing
    CHECK([[file subdataWithRange:NSMakeRange(0, 50)] writeToFile:path atomically:YES]);
    CHECK([[[assets performSelector:@selector(assetWithURL:) withObject:[NSURL fileURLWithPath:path]] valueForKey:@"metadata"] count] == 2);
    CHECK([[@"plain" dataUsingEncoding:NSUTF8StringEncoding] writeToFile:path atomically:YES]);
    CHECK([[[assets performSelector:@selector(assetWithURL:) withObject:[NSURL fileURLWithPath:path]] valueForKey:@"metadata"] count] == 0);
    unlink([path fileSystemRepresentation]);
}

int main(int argc, char **argv)
{
    atexit(FlushOutput);
    setvbuf(stdout, NULL, _IOLBF, 0);
    @autoreleasepool {
        const char *mode = argc > 1 ? argv[1] : "all";

        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];

        if (!strcmp(mode, "copy")) {
            NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(50, 50, 200, 100) styleMask:NSTitledWindowMask
                                                             backing:NSBackingStoreBuffered defer:NO];
            [window makeKeyAndOrderFront:nil];
            Spin(1.0);
            [[NSPasteboard generalPasteboard] clearContents];
            [[NSPasteboard generalPasteboard] setString:[NSString stringWithUTF8String:argc > 2 ? argv[2] : "hello"] forType:NSPasteboardTypeString];
            printf("copied\n");
            FlushOutput();
            Spin(argc > 3 ? atof(argv[3]) : 30);
            return 0;
        }
        if (!strcmp(mode, "paste")) {
            NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(300, 50, 200, 100) styleMask:NSTitledWindowMask
                                                             backing:NSBackingStoreBuffered defer:NO];
            [window makeKeyAndOrderFront:nil];
            Spin(2.0);
            NSString *text = [[NSPasteboard generalPasteboard] stringForType:NSPasteboardTypeString];
            printf("pasted [%s] types %s\n", [text UTF8String] ?: "(null)",
                   [[[[NSPasteboard generalPasteboard] types] componentsJoinedByString:@","] UTF8String]);
            CHECK(argc < 3 || [text isEqualToString:[NSString stringWithUTF8String:argv[2]]]);
        }
        if (!strcmp(mode, "idle")) {
            printf("mode idle: %.1f s since the last input\n", CGEventSourceSecondsSinceLastEventType(kCGEventSourceStateCombinedSessionState, kCGAnyInputEventType));
            return 0;
        }
        if (!strcmp(mode, "all") || !strcmp(mode, "drag")) {
            TestDrag();
            TestDragRows();
        }
        if (!strcmp(mode, "all") || !strcmp(mode, "layouts"))
            TestLayouts();
        if (!strcmp(mode, "all") || !strcmp(mode, "layers"))
            TestLayerUnderSibling(), clearLayer();
        if (!strcmp(mode, "layertime"))
            layerTime();
        if (!strcmp(mode, "all") || !strcmp(mode, "numbers"))
            TestNumbers();
        if (!strcmp(mode, "all") || !strcmp(mode, "search"))
            search();
        if (!strcmp(mode, "all") || !strcmp(mode, "menus"))
            menus(), separators();
        if (!strcmp(mode, "all") || !strcmp(mode, "documents"))
            documents();
        if (!strcmp(mode, "all") || !strcmp(mode, "controllers"))
            controllers_test();
        if (!strcmp(mode, "all") || !strcmp(mode, "archives"))
            archives();
        if (!strcmp(mode, "all") || !strcmp(mode, "controllerend"))
            controllerEnd();
        if (!strcmp(mode, "all") || !strcmp(mode, "arguments"))
            arguments_test();
        if (!strcmp(mode, "all") || !strcmp(mode, "drawing"))
            drawing();
        if (!strcmp(mode, "all") || !strcmp(mode, "toolbars")) {
            toolbars();
            menuToolbarItem();
        }
        if (!strcmp(mode, "all") || !strcmp(mode, "conversions"))
            conversions();
        if (!strcmp(mode, "all") || !strcmp(mode, "placing"))
            placing();
        if (!strcmp(mode, "all") || !strcmp(mode, "identifiers"))
            identifiers();
        if (!strcmp(mode, "all") || !strcmp(mode, "windownumbers"))
            windowNumbers();
        if (!strcmp(mode, "nofonts"))
            noFonts();
        if (!strcmp(mode, "all") || !strcmp(mode, "displaylinks"))
            displayLinks();
        if (!strcmp(mode, "all") || !strcmp(mode, "metal"))
            metalTimes();
        if (!strcmp(mode, "all") || !strcmp(mode, "surfaces"))
            surfaces();
        if (!strcmp(mode, "all") || !strcmp(mode, "links"))
            links();
        if (!strcmp(mode, "all") || !strcmp(mode, "patterns"))
            patterns();
        if (!strcmp(mode, "all") || !strcmp(mode, "tables"))
            tables();
        if (!strcmp(mode, "all") || !strcmp(mode, "strings"))
            strings();
        if (!strcmp(mode, "all") || !strcmp(mode, "autolayout"))
            autolayout();
        if (!strcmp(mode, "all") || !strcmp(mode, "metadata"))
            metadata();
        if (!strcmp(mode, "all") || !strcmp(mode, "contents"))
            contents();
        if (!strcmp(mode, "all") || !strcmp(mode, "processname"))
            processName();
        if (!strcmp(mode, "all") || !strcmp(mode, "events"))
            events();
        if (!strcmp(mode, "all") || !strcmp(mode, "fontweights"))
            fontWeights();
        if (!strcmp(mode, "all") || !strcmp(mode, "rotation"))
            rotation();
        if (!strcmp(mode, "all") || !strcmp(mode, "guides"))
            TestGuides();
        if (!strcmp(mode, "all") || !strcmp(mode, "promises"))
            TestPromises(), TestRefusal();
        if (!strcmp(mode, "all") || !strcmp(mode, "names"))
            TestNames();
        if (!strcmp(mode, "images"))
            ShowImages();
        if (!strcmp(mode, "promise-out"))
            PromiseOut();
        if (!strcmp(mode, "promise-in"))
            PromiseIn();
    }
    printf("%s: %d failure(s)\n", failures ? "FAILED" : "PASSED", failures);
    return failures != 0;
}
