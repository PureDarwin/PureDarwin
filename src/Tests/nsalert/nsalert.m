// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// nsalert.m - NSAlert on a running desktop: buttons, an accessory view with a text field and a secure text field,
// clicks into the accessory, Tab, Return and Escape, runModal's answer, sheets, and a "Show password" checkbox that
// swaps the secure field for a plain one the way apps do it. Events are posted to the application's queue, so they
// go through the same modal loop, hit testing and field editor as the compositor's.
// Prints ok/FAIL lines and "nsalert: N failures", exits 1 on any failure.
#import <AppKit/AppKit.h>
#include <objc/runtime.h>
#include <stdio.h>
#include <string.h>

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); failures++; } else printf("ok   %s\n", #cond); fflush(stdout); } while (0)
#define CHECK_STR(a, b) do { NSString *_a = (a), *_b = (b); if (![_a isEqualToString:_b]) { printf("FAIL %s:%d %s is \"%s\", wanted \"%s\"\n", __FILE__, __LINE__, #a, [_a UTF8String], [_b UTF8String]); failures++; } else printf("ok   %s == \"%s\"\n", #a, [_b UTF8String]); fflush(stdout); } while (0)

typedef void (^Step)(void);

// runs steps one after another, a tenth of a second apart, in every run loop mode a modal loop or sheet uses
@interface Script : NSObject {
@public
    NSMutableArray *steps;
    NSTimer *timer;
    NSInteger next;
}
@end

@implementation Script
- (void)tick:(NSTimer *)t
{
    if (next >= (NSInteger)[steps count]) {
        [timer invalidate];
        timer = nil;
        return;
    }
    Step s = [steps objectAtIndex:next++];
    s();
}
- (void)start
{
    timer = [NSTimer timerWithTimeInterval:0.15 target:self selector:@selector(tick:) userInfo:nil repeats:YES];
    [[NSRunLoop currentRunLoop] addTimer:timer forMode:NSDefaultRunLoopMode];
    [[NSRunLoop currentRunLoop] addTimer:timer forMode:NSModalPanelRunLoopMode];
    [[NSRunLoop currentRunLoop] addTimer:timer forMode:NSEventTrackingRunLoopMode];
}
@end

// the steps of an array literal are stack blocks: the script keeps heap copies, and every test drains its own
// pool before it returns, so the literal array never outlives the blocks in it
static Script *script(NSArray *steps)
{
    Script *s = [[Script alloc] init];
    s->steps = [[NSMutableArray alloc] init];
    for (Step st in steps)
        [s->steps addObject:[[st copy] autorelease]];
    [s start];
    return s;
}

static NSTimeInterval now(void)
{
    return [[NSProcessInfo processInfo] systemUptime];
}

// a click at the middle of a view, in its window's coordinates
static void click(NSView *view)
{
    NSWindow *w = [view window];
    NSRect b = [view bounds];
    NSPoint p = [view convertPoint:NSMakePoint(NSMidX(b), NSMidY(b)) toView:nil];

    [NSApp postEvent:[NSEvent mouseEventWithType:NSLeftMouseDown location:p modifierFlags:0 timestamp:now()
                                    windowNumber:[w windowNumber] context:nil eventNumber:0 clickCount:1 pressure:1]
             atStart:NO];
    [NSApp postEvent:[NSEvent mouseEventWithType:NSLeftMouseUp location:p modifierFlags:0 timestamp:now()
                                    windowNumber:[w windowNumber] context:nil eventNumber:0 clickCount:1 pressure:0]
             atStart:NO];
}

static void key(NSWindow *w, NSString *chars, unsigned short code)
{
    NSEvent *down = [NSEvent keyEventWithType:NSKeyDown location:NSZeroPoint modifierFlags:0 timestamp:now()
                                 windowNumber:[w windowNumber] context:nil characters:chars charactersIgnoringModifiers:chars
                                    isARepeat:NO keyCode:code];
    NSEvent *up = [NSEvent keyEventWithType:NSKeyUp location:NSZeroPoint modifierFlags:0 timestamp:now()
                               windowNumber:[w windowNumber] context:nil characters:chars charactersIgnoringModifiers:chars
                                  isARepeat:NO keyCode:code];

    [NSApp postEvent:down atStart:NO];
    [NSApp postEvent:up atStart:NO];
}

static void type(NSWindow *w, NSString *text)
{
    for (NSUInteger i = 0; i < [text length]; i++)
        key(w, [text substringWithRange:NSMakeRange(i, 1)], 0);
}

// the control the keyboard goes to: the field editor's delegate while a field is edited
static id editing(NSWindow *w)
{
    id r = [w firstResponder];

    if ([r isKindOfClass:[NSTextView class]] && [(NSTextView *)r isFieldEditor])
        return [(NSTextView *)r delegate];
    return r;
}

// the text of a field, the field editor's while it is edited
static NSString *text(NSTextField *f)
{
    NSText *editor = [f currentEditor];

    return editor != nil ? [[[editor string] copy] autorelease] : [f stringValue];
}

static const char *name(id o)
{
    return o == nil ? "nil" : [[NSString stringWithFormat:@"%@ %p", [o class], o] UTF8String];
}

// the accessory used by every alert here: a name field above a password field, Tab goes between them
@interface Accessory : NSView {
@public
    NSTextField *name;
    NSSecureTextField *password;
    NSTextField *plain;
    NSButton *show;
}
@end

@implementation Accessory
- (instancetype)initWithReveal:(BOOL)reveal
{
    self = [super initWithFrame:NSMakeRect(0, 0, 228, reveal ? 82 : 56)];
    CGFloat top = NSHeight([self frame]);
    name = [[NSTextField alloc] initWithFrame:NSMakeRect(0, top - 24, 228, 24)];
    [name setPlaceholderString:@"Name"];
    password = [[NSSecureTextField alloc] initWithFrame:NSMakeRect(0, top - 56, 228, 24)];
    [password setPlaceholderString:@"Password"];
    [self addSubview:name];
    [self addSubview:password];
    [name setNextKeyView:password];
    [password setNextKeyView:name];
    if (reveal) {
        // the plain field sits where the secure one is, hidden until "Show password" is on
        plain = [[NSTextField alloc] initWithFrame:[password frame]];
        [plain setPlaceholderString:@"Password"];
        [plain setHidden:YES];
        [plain setNextKeyView:name];
        [self addSubview:plain];
        show = [[NSButton alloc] initWithFrame:NSMakeRect(0, 0, 228, 20)];
        [show setButtonType:NSSwitchButton];
        [show setTitle:@"Show password"];
        [show setTarget:self];
        [show setAction:@selector(toggle:)];
        [self addSubview:show];
    }
    return self;
}

- (NSTextField *)passwordField
{
    return [show state] == NSOnState ? plain : password;
}

// what apps do: copy what was typed over, swap which field is shown, keep the keyboard in the password
- (void)toggle:(id)sender
{
    BOOL on = [show state] == NSOnState;
    NSTextField *from = on ? password : plain, *to = on ? plain : password;
    NSWindow *w = [self window];
    BOOL wasEditing = editing(w) == from;

    [to setStringValue:text(from)];
    [from setHidden:YES];
    [to setHidden:NO];
    [name setNextKeyView:to];
    // a field made first responder selects all of its text, the caret goes back to the end
    if (wasEditing || editing(w) == show || editing(w) == nil) {
        [w makeFirstResponder:to];
        [[to currentEditor] setSelectedRange:NSMakeRange([[to stringValue] length], 0)];
    }
}
@end

static NSAlert *makeAlert(Accessory **out, BOOL reveal)
{
    NSAlert *alert = [[NSAlert alloc] init];
    Accessory *acc = [[[Accessory alloc] initWithReveal:reveal] autorelease];

    [alert setMessageText:@"Test alert"];
    [alert setInformativeText:@"An accessory view with a name and a password."];
    [alert addButtonWithTitle:@"OK"];
    [alert addButtonWithTitle:@"Other"];
    [alert addButtonWithTitle:@"Cancel"];
    [alert setAccessoryView:acc];
    *out = acc;
    return alert;
}

// premultiplied ARGB words of the window's backing store, NULL when it is not a CPU bitmap
static const uint32_t *backing(NSWindow *w, size_t *wide, size_t *high)
{
    CGContextRef port = (CGContextRef)[[w graphicsContext] graphicsPort];
    void *data = port ? CGBitmapContextGetData(port) : NULL;

    if (data == NULL)
        return NULL;
    *wide = CGBitmapContextGetWidth(port);
    *high = CGBitmapContextGetHeight(port);
    if (CGBitmapContextGetBitsPerPixel(port) != 32)
        return NULL;
    return data;
}

// the share of the window outside the given view that is drawn (not fully transparent), 0..1, -1 if unreadable
static double drawnOutside(NSWindow *w, NSView *except)
{
    size_t wide = 0, high = 0, drawn = 0, total = 0;
    const uint32_t *px = backing(w, &wide, &high);
    NSRect skip = except ? [except convertRect:[except bounds] toView:nil] : NSZeroRect;

    if (px == NULL)
        return -1;
    for (size_t y = 2; y + 2 < high; y += 3) {
        for (size_t x = 2; x + 2 < wide; x += 3) {
            // buffer rows run top down, window coordinates bottom up
            if (NSPointInRect(NSMakePoint(x, high - 1 - y), NSInsetRect(skip, -6, -6)))
                continue;
            total++;
            if ((px[y * wide + x] >> 24) != 0)
                drawn++;
        }
    }
    return total ? (double)drawn / total : -1;
}

// a copy of the backing store, to compare before and after
static NSData *snapshot(NSWindow *w)
{
    size_t wide = 0, high = 0;
    const uint32_t *px = backing(w, &wide, &high);

    return px ? [NSData dataWithBytes:px length:wide * high * 4] : nil;
}

// pixels outside a view that differ between two snapshots of the same window
static long changedOutside(NSWindow *w, NSData *a, NSData *b, NSView *except)
{
    size_t wide = 0, high = 0;
    long changed = 0;
    NSRect skip = [except convertRect:[except bounds] toView:nil];

    if (a == nil || b == nil || [a length] != [b length] || backing(w, &wide, &high) == NULL || [a length] != wide * high * 4)
        return -1;
    const uint32_t *pa = [a bytes], *pb = [b bytes];
    for (size_t y = 0; y < high; y++) {
        for (size_t x = 0; x < wide; x++) {
            if (NSPointInRect(NSMakePoint(x, high - 1 - y), NSInsetRect(skip, -8, -8)))
                continue;
            if (pa[y * wide + x] != pb[y * wide + x])
                changed++;
        }
    }
    return changed;
}

static void stopRun(void)
{
    [NSApp stop:nil];
    [NSApp postEvent:[NSEvent otherEventWithType:NSApplicationDefined location:NSZeroPoint modifierFlags:0 timestamp:0
                                    windowNumber:0 context:nil subtype:0 data1:0 data2:0] atStart:NO];
}

// clicks into both accessory fields, typing, Tab both ways, Return gives the first button
static void testRunModalReturn(void)
{
    @autoreleasepool {
        __block Accessory *acc;
        NSAlert *alert = makeAlert(&acc, NO);
        NSWindow *w = [alert window];

        printf("-- runModal: click, type, Tab, Return\n");
        Script *s = script(@[
            ^{ CHECK([w isVisible]); CHECK([acc window] == w); click(acc->name); },
            ^{ printf("   first responder %s\n", name([w firstResponder]));
               CHECK(editing(w) == acc->name); type(w, @"alice"); },
            ^{ CHECK_STR(text(acc->name), @"alice"); click(acc->password); },
            ^{ printf("   first responder %s\n", name([w firstResponder]));
               CHECK(editing(w) == acc->password); CHECK_STR([acc->name stringValue], @"alice"); type(w, @"s3cret"); },
            ^{ CHECK_STR(text(acc->password), @"s3cret"); key(w, @"\t", 48); },
            ^{ CHECK(editing(w) == acc->name); key(w, @"\t", 48); },
            ^{ // Tab into a field selects all of it, as on macOS, so typing replaces it
               CHECK(editing(w) == acc->password);
               CHECK(NSEqualRanges([(NSTextView *)[w firstResponder] selectedRange], NSMakeRange(0, 6)));
               type(w, @"s3cret!"); },
            ^{ key(w, @"\r", 36); },
            ^{ // still running means Return did not end the alert: leave with a known code so the test goes on
               if ([w isVisible]) { printf("FAIL Return did not end the alert\n"); failures++; [NSApp stopModalWithCode:-1]; } },
        ]);
        // the alert owns its panel: a button closing it must not free it while the alert lives
        id weakWindow = nil;
        objc_storeWeak(&weakWindow, w);
        NSInteger r;
        @autoreleasepool {
            r = [alert runModal];
        }
        [s->timer invalidate];
        printf("   runModal returned %ld\n", (long)r);
        CHECK(r == NSAlertFirstButtonReturn);
        CHECK(objc_loadWeak(&weakWindow) == w);
        objc_storeWeak(&weakWindow, nil);
        CHECK_STR([acc->name stringValue], @"alice");
        CHECK_STR([acc->password stringValue], @"s3cret!");
        CHECK(![w isVisible]);
        [alert release];
    }
}

// Escape gives the Cancel button, a click on the second button gives the second
static void testRunModalEscapeAndClick(void)
{
    @autoreleasepool {
        __block Accessory *acc;
        NSAlert *alert = makeAlert(&acc, NO);
        NSWindow *w = [alert window];

        printf("-- runModal: Escape while a field is edited\n");
        Script *s = script(@[
            ^{ click(acc->password); },
            ^{ CHECK(editing(w) == acc->password); type(w, @"x"); },
            ^{ key(w, @"\033", 53); },
            ^{ if ([w isVisible]) { printf("FAIL Escape did not end the alert\n"); failures++; [NSApp stopModalWithCode:-1]; } },
        ]);
        NSInteger r = [alert runModal];
        [s->timer invalidate];
        printf("   runModal returned %ld\n", (long)r);
        CHECK(r == NSAlertThirdButtonReturn);
        [alert release];

        alert = makeAlert(&acc, NO);
        w = [alert window];
        printf("-- runModal: click the second button\n");
        s = script(@[
            ^{ click(acc->name); },
            ^{ type(w, @"bob"); },
            ^{ click([[alert buttons] objectAtIndex:1]); },
            ^{ if ([w isVisible]) { printf("FAIL a click on Other did not end the alert\n"); failures++; [NSApp stopModalWithCode:-1]; } },
        ]);
        r = [alert runModal];
        [s->timer invalidate];
        printf("   runModal returned %ld\n", (long)r);
        CHECK(r == NSAlertSecondButtonReturn);
        CHECK_STR([acc->name stringValue], @"bob");
        [alert release];
    }
}

// an alert as a sheet on a window: clicks reach its accessory, OK and Escape answer the completion handler
static void testSheet(void)
{
    @autoreleasepool {
        NSWindow *parent = [[NSWindow alloc] initWithContentRect:NSMakeRect(200, 200, 480, 360)
                                                       styleMask:NSTitledWindowMask | NSClosableWindowMask
                                                         backing:NSBackingStoreBuffered defer:NO];
        __block NSInteger answer = 0;
        __block Accessory *acc;
        NSAlert *alert = makeAlert(&acc, NO);
        NSWindow *w = [alert window];

        [parent setTitle:@"nsalert sheet parent"];
        [parent makeKeyAndOrderFront:nil];
        printf("-- sheet: click, type, OK\n");
        Script *s = script(@[
            ^{ [alert beginSheetModalForWindow:parent completionHandler:^(NSInteger code) { answer = code; }]; },
            ^{ CHECK([w isVisible]); CHECK([w isSheet]); CHECK([parent attachedSheet] == w); click(acc->password); },
            ^{ printf("   first responder %s\n", name([w firstResponder]));
               CHECK(editing(w) == acc->password); type(w, @"pw"); },
            ^{ click([[alert buttons] objectAtIndex:0]); },
            ^{ CHECK(answer == NSAlertFirstButtonReturn); CHECK_STR([acc->password stringValue], @"pw");
               CHECK(![w isVisible]); CHECK([parent attachedSheet] == nil); stopRun(); },
        ]);
        [NSApp run];
        [s->timer invalidate];

        NSAlert *second = makeAlert(&acc, NO);
        NSWindow *w2 = [second window];
        answer = 0;
        printf("-- sheet: Escape\n");
        s = script(@[
            ^{ [second beginSheetModalForWindow:parent completionHandler:^(NSInteger code) { answer = code; }]; },
            ^{ click(acc->name); },
            ^{ key(w2, @"\033", 53); },
            ^{ CHECK(answer == NSAlertThirdButtonReturn); CHECK(![w2 isVisible]); stopRun(); },
        ]);
        [NSApp run];
        [s->timer invalidate];
        [parent orderOut:nil];
    }
}

// "Show password": the swap keeps what was typed both ways, the keyboard stays in the password, the whole alert
// stays drawn (not just the field), and Return still answers with the right value
static void testReveal(void)
{
    @autoreleasepool {
        __block Accessory *acc;
        __block NSData *before = nil;
        NSAlert *alert = makeAlert(&acc, YES);
        NSWindow *w = [alert window];

        printf("-- reveal: Show password on and off while typing\n");
        Script *s = script(@[
            ^{ click(acc->password); },
            ^{ CHECK(editing(w) == acc->password); type(w, @"abc"); },
            ^{ double d = drawnOutside(w, acc->password);
               printf("   drawn outside the field %.3f\n", d);
               if (d < 0) printf("   (backing store not readable, pixel checks skipped)\n");
               else CHECK(d > 0.9);
               [before release]; before = [snapshot(w) retain];
               click(acc->show); },
            ^{ CHECK([acc->show state] == NSOnState); CHECK([acc->password isHidden]); CHECK(![acc->plain isHidden]);
               CHECK_STR(text(acc->plain), @"abc");
               printf("   first responder %s\n", name([w firstResponder]));
               CHECK(editing(w) == acc->plain); type(w, @"d"); },
            ^{ CHECK_STR(text(acc->plain), @"abcd");
               double d = drawnOutside(w, acc->password);
               long c = changedOutside(w, before, snapshot(w), acc);
               printf("   drawn outside the field %.3f, pixels changed outside the accessory %ld\n", d, c);
               if (d >= 0) { CHECK(d > 0.9); CHECK(c == 0); }
               click(acc->show); },
            ^{ CHECK([acc->show state] == NSOffState); CHECK(![acc->password isHidden]); CHECK([acc->plain isHidden]);
               CHECK_STR(text(acc->password), @"abcd");
               CHECK(editing(w) == acc->password); type(w, @"e"); },
            ^{ CHECK_STR(text(acc->password), @"abcde");
               double d = drawnOutside(w, acc->password);
               long c = changedOutside(w, before, snapshot(w), acc);
               printf("   drawn outside the field %.3f, pixels changed outside the accessory %ld\n", d, c);
               if (d >= 0) { CHECK(d > 0.9); CHECK(c == 0); }
               click(acc->show); },
            ^{ // Return with reveal on: the plain field holds the answer
               CHECK(editing(w) == acc->plain); type(w, @"f"); },
            ^{ key(w, @"\r", 36); },
            ^{ if ([w isVisible]) { printf("FAIL Return with reveal on did not end the alert\n"); failures++; [NSApp stopModalWithCode:-1]; } },
        ]);
        NSInteger r = [alert runModal];
        [s->timer invalidate];
        printf("   runModal returned %ld\n", (long)r);
        CHECK(r == NSAlertFirstButtonReturn);
        CHECK_STR([[acc passwordField] stringValue], @"abcdef");
        [alert release];
    }
}

// a text view of several lines in the accessory keeps Return for its newlines, the default button does not take it
static void testTextView(void)
{
    @autoreleasepool {
        NSAlert *alert = [[NSAlert alloc] init];
        NSTextView *tv = [[[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 228, 60)] autorelease];
        NSWindow *w = [alert window];

        [alert setMessageText:@"Text view alert"];
        [alert addButtonWithTitle:@"OK"];
        [alert addButtonWithTitle:@"Cancel"];
        [alert setAccessoryView:tv];
        printf("-- runModal: Return in a text view of several lines\n");
        Script *s = script(@[
            ^{ click(tv); },
            ^{ CHECK([w firstResponder] == tv); type(w, @"a"); key(w, @"\r", 36); type(w, @"b"); },
            ^{ CHECK([w isVisible]); CHECK_STR([[tv string] stringByReplacingOccurrencesOfString:@"\r" withString:@"\n"], @"a\nb");
               click([[alert buttons] objectAtIndex:1]); },
            ^{ if ([w isVisible]) { printf("FAIL a click on Cancel did not end the alert\n"); failures++; [NSApp stopModalWithCode:-1]; } },
        ]);
        NSInteger r = [alert runModal];
        [s->timer invalidate];
        printf("   runModal returned %ld\n", (long)r);
        CHECK(r == NSAlertSecondButtonReturn);
        [alert release];
    }
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        [NSApp finishLaunching];
        [NSApp activateIgnoringOtherApps:YES];
        // with an argument, only that test
        const char *only = argc > 1 ? argv[1] : NULL;
        if (only == NULL || strcmp(only, "modal") == 0)
            testRunModalReturn();
        if (only == NULL || strcmp(only, "escape") == 0)
            testRunModalEscapeAndClick();
        if (only == NULL || strcmp(only, "sheet") == 0)
            testSheet();
        if (only == NULL || strcmp(only, "reveal") == 0)
            testReveal();
        if (only == NULL || strcmp(only, "textview") == 0)
            testTextView();
        printf("nsalert: %d failures\n", failures);
        fflush(stdout);
    }
    return failures ? 1 : 0;
}
