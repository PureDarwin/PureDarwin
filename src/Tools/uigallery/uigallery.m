// uigallery.m - draws a fixed set of AppKit controls offscreen to PNGs, for comparing PureDarwin with macOS
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// usage: uigallery OUTDIR, or --window [--dates | --clips] for a window on screen
// views.png: the controls as views in a window's content view, rendered with cacheDisplayInRect
// cells-flipped.png and cells-unflipped.png: each control's cell drawn with drawWithFrame:inView: into a
// CGBitmapContext, the way Qt's macOS style paints its widgets
// extras-light.png and extras-dark.png: more states and control sizes, drawn the same way into a flipped bitmap

#import <AppKit/AppKit.h>

#define W 640
#define H 760

static NSButton *button(NSString *title, NSButtonType type, NSBezelStyle bezel, NSControlStateValue state, BOOL enabled)
{
    NSButton *b = [[NSButton alloc] initWithFrame:NSZeroRect];

    [b setButtonType:type];
    if (type == NSButtonTypeMomentaryPushIn)
        [b setBezelStyle:bezel];
    [b setTitle:title];
    [b setState:state];
    [b setEnabled:enabled];
    if (type == NSButtonTypeSwitch || type == NSButtonTypeRadio)
        [b setAllowsMixedState:YES];
    return b;
}

static NSProgressIndicator *progress(double value, BOOL indeterminate, NSProgressIndicatorStyle style)
{
    NSProgressIndicator *p = [[NSProgressIndicator alloc] initWithFrame:NSZeroRect];

    [p setStyle:style];
    [p setIndeterminate:indeterminate];
    [p setMinValue:0];
    [p setMaxValue:100];
    [p setDoubleValue:value];
    return p;
}

// every row is a label and a control, laid out top to bottom at fixed positions
static NSArray *controls(void)
{
    NSMutableArray *rows = [NSMutableArray array];
    void (^add)(NSString *, NSView *, CGFloat, CGFloat) = ^(NSString *name, NSView *view, CGFloat w, CGFloat h) {
        [rows addObject:@[ name, view, @(w), @(h) ]];
    };

    add(@"push", button(@"Copy", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, YES), 100, 24);
    add(@"push default", ({ NSButton *b = button(@"Launch", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, YES); [b setKeyEquivalent:@"\r"]; b; }), 100, 24);
    add(@"push disabled", button(@"Kill", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, NO), 100, 24);
    add(@"push regular square", button(@"Find", NSButtonTypeMomentaryPushIn, NSBezelStyleRegularSquare, NSControlStateValueOff, YES), 100, 24);
    add(@"check off", button(@"Keep updating", NSButtonTypeSwitch, 0, NSControlStateValueOff, YES), 160, 18);
    add(@"check on", button(@"Wrap lines", NSButtonTypeSwitch, 0, NSControlStateValueOn, YES), 160, 18);
    add(@"check mixed", button(@"Color lines", NSButtonTypeSwitch, 0, NSControlStateValueMixed, YES), 160, 18);
    add(@"check on disabled", button(@"Disabled", NSButtonTypeSwitch, 0, NSControlStateValueOn, NO), 160, 18);
    add(@"radio off", button(@"Option A", NSButtonTypeRadio, 0, NSControlStateValueOff, YES), 160, 18);
    add(@"radio on", button(@"Option B", NSButtonTypeRadio, 0, NSControlStateValueOn, YES), 160, 18);
    add(@"text field", ({ NSTextField *t = [[NSTextField alloc] initWithFrame:NSZeroRect]; [t setStringValue:@"FaintLove"]; t; }), 200, 22);
    add(@"text placeholder", ({ NSTextField *t = [[NSTextField alloc] initWithFrame:NSZeroRect]; [t setPlaceholderString:@"Search"]; t; }), 200, 22);
    add(@"search field", ({ NSSearchField *s = [[NSSearchField alloc] initWithFrame:NSZeroRect]; [s setPlaceholderString:@"Search"]; s; }), 200, 22);
    add(@"label", [NSTextField labelWithString:@"Minecraft Log"], 200, 17);
    add(@"popup", ({ NSPopUpButton *p = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO]; [p addItemsWithTitles:@[ @"Vulkan", @"OpenGL" ]]; p; }), 140, 24);
    add(@"combo", ({ NSComboBox *c = [[NSComboBox alloc] initWithFrame:NSZeroRect]; [c addItemsWithObjectValues:@[ @"26.3", @"26.2" ]]; [c setStringValue:@"26.3"]; c; }), 140, 24);
    add(@"progress 40%", progress(40, NO, NSProgressIndicatorStyleBar), 240, 20);
    add(@"progress 100%", progress(100, NO, NSProgressIndicatorStyleBar), 240, 20);
    add(@"progress indeterminate", progress(0, YES, NSProgressIndicatorStyleBar), 240, 20);
    add(@"slider", ({ NSSlider *s = [NSSlider sliderWithValue:30 minValue:0 maxValue:100 target:nil action:NULL]; s; }), 200, 22);
    add(@"stepper", ({ NSStepper *s = [[NSStepper alloc] initWithFrame:NSZeroRect]; [s setIntegerValue:3]; s; }), 19, 27);
    add(@"segmented", ({ NSSegmentedControl *s = [NSSegmentedControl segmentedControlWithLabels:@[ @"Log", @"Version", @"Mods" ] trackingMode:NSSegmentSwitchTrackingSelectOne target:nil action:NULL]; [s setSelectedSegment:0]; s; }), 200, 24);
    add(@"box", ({ NSBox *b = [[NSBox alloc] initWithFrame:NSZeroRect]; [b setTitle:@"Group"]; b; }), 200, 40);
    return rows;
}

static NSButton *sized(NSButton *b, NSControlSize size)
{
    [b setControlSize:size];
    [b setFont:[NSFont systemFontOfSize:[NSFont systemFontSizeForControlSize:size]]];
    return b;
}

// states and sizes the main gallery leaves out
static NSArray *extraControls(void)
{
    NSMutableArray *rows = [NSMutableArray array];
    void (^add)(NSString *, NSView *, CGFloat, CGFloat) = ^(NSString *name, NSView *view, CGFloat w, CGFloat h) {
        [rows addObject:@[ name, view, @(w), @(h) ]];
    };

    add(@"push small", sized(button(@"Copy", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, YES), NSControlSizeSmall), 100, 21);
    add(@"push mini", sized(button(@"Copy", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, YES), NSControlSizeMini), 100, 16);
    add(@"push pressed", ({ NSButton *b = button(@"Copy", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, YES); [[b cell] setHighlighted:YES]; b; }), 100, 24);
    add(@"push frame 32", button(@"Copy", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, YES), 100, 32);
    add(@"check small on", sized(button(@"Wrap lines", NSButtonTypeSwitch, 0, NSControlStateValueOn, YES), NSControlSizeSmall), 160, 18);
    add(@"check mini on", sized(button(@"Wrap lines", NSButtonTypeSwitch, 0, NSControlStateValueOn, YES), NSControlSizeMini), 160, 18);
    add(@"check off disabled", button(@"Disabled", NSButtonTypeSwitch, 0, NSControlStateValueOff, NO), 160, 18);
    add(@"check pressed", ({ NSButton *b = button(@"Wrap lines", NSButtonTypeSwitch, 0, NSControlStateValueOn, YES); [[b cell] setHighlighted:YES]; b; }), 160, 18);
    add(@"radio small on", sized(button(@"Option B", NSButtonTypeRadio, 0, NSControlStateValueOn, YES), NSControlSizeSmall), 160, 18);
    add(@"radio on disabled", button(@"Option B", NSButtonTypeRadio, 0, NSControlStateValueOn, NO), 160, 18);
    add(@"search with text", ({ NSSearchField *s = [[NSSearchField alloc] initWithFrame:NSZeroRect]; [s setStringValue:@"fabric"]; s; }), 200, 22);
    add(@"popup disabled", ({ NSPopUpButton *p = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:NO]; [p addItemsWithTitles:@[ @"Vulkan" ]]; [p setEnabled:NO]; p; }), 140, 24);
    add(@"slider 70% h28", ({ NSSlider *s = [NSSlider sliderWithValue:70 minValue:0 maxValue:100 target:nil action:NULL]; s; }), 200, 28);
    add(@"segmented second", ({ NSSegmentedControl *s = [NSSegmentedControl segmentedControlWithLabels:@[ @"Log", @"Version", @"Mods" ] trackingMode:NSSegmentSwitchTrackingSelectOne target:nil action:NULL]; [s setSelectedSegment:1]; s; }), 200, 24);
    return rows;
}

static NSButton *bezel(NSString *title, NSBezelStyle style, BOOL enabled)
{
    NSButton *b = button(title, NSButtonTypeMomentaryPushIn, style, NSControlStateValueOff, enabled);

    [b setBezelStyle:style];
    return b;
}

// the bezel styles Qt's macOS style draws with, beyond the rounded push button
static NSArray *bezelControls(void)
{
    NSMutableArray *rows = [NSMutableArray array];
    void (^add)(NSString *, NSView *, CGFloat, CGFloat) = ^(NSString *name, NSView *view, CGFloat w, CGFloat h) {
        [rows addObject:@[ name, view, @(w), @(h) ]];
    };

    add(@"textured square", bezel(@"Launch", NSBezelStyleTexturedSquare, YES), 100, 24);
    add(@"textured square off", bezel(@"Kill", NSBezelStyleTexturedSquare, NO), 100, 24);
    add(@"small square", bezel(@"Edit", NSBezelStyleSmallSquare, YES), 100, 24);
    add(@"shadowless square", bezel(@"Copy", NSBezelStyleShadowlessSquare, YES), 100, 24);
    add(@"textured rounded", bezel(@"Folder", NSBezelStyleTexturedRounded, YES), 100, 24);
    add(@"recessed", ({ NSButton *b = bezel(@"Mods", NSBezelStyleRecessed, YES); [b setButtonType:NSButtonTypePushOnPushOff]; [b setBezelStyle:NSBezelStyleRecessed]; [b setState:NSControlStateValueOn]; b; }), 100, 20);
    add(@"round rect", bezel(@"Export", NSBezelStyleRoundRect, YES), 100, 20);
    add(@"inline", bezel(@"12", NSBezelStyleInline, YES), 60, 18);
    add(@"disclosure", ({ NSButton *b = [[NSButton alloc] initWithFrame:NSZeroRect]; [b setButtonType:NSButtonTypeOnOff]; [b setBezelStyle:NSBezelStyleDisclosure]; [b setTitle:@""]; b; }), 21, 21);
    add(@"help", bezel(@"", NSBezelStyleHelpButton, YES), 25, 25);
    add(@"pull-down", ({ NSPopUpButton *p = [[NSPopUpButton alloc] initWithFrame:NSZeroRect pullsDown:YES]; [p addItemsWithTitles:@[ @"Launch", @"Launch Offline" ]]; p; }), 140, 24);
    // a header draws the columns of its table, so it gets a table with one
    add(@"table header", ({ NSTableView *t = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)]; NSTableColumn *col = [[NSTableColumn alloc] initWithIdentifier:@"name"]; [[col headerCell] setStringValue:@"Name"]; [col setWidth:196]; [t addTableColumn:col]; NSTableHeaderView *v = [t headerView]; objc_setAssociatedObject(v, "table", t, OBJC_ASSOCIATION_RETAIN); objc_setAssociatedObject(v, "cell", [col headerCell], OBJC_ASSOCIATION_RETAIN); v; }), 200, 24);
    add(@"search small", ({ NSSearchField *s = [[NSSearchField alloc] initWithFrame:NSZeroRect]; [s setControlSize:NSControlSizeSmall]; [s setFont:[NSFont systemFontOfSize:11]]; [s setPlaceholderString:@"Search"]; s; }), 200, 19);
    add(@"progress range 0-0", progress(0, NO, NSProgressIndicatorStyleBar), 240, 20);
    add(@"progress animating", ({ NSProgressIndicator *p = progress(0, YES, NSProgressIndicatorStyleBar); [p startAnimation:nil]; p; }), 240, 20);
    add(@"box bezel border", ({ NSBox *b = [[NSBox alloc] initWithFrame:NSZeroRect]; [b setTitlePosition:NSNoTitle]; [b setBoxType:NSBoxCustom]; [b setBorderType:NSBezelBorder]; b; }), 240, 40);
    add(@"push wide", button(@"Abort", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, YES), 430, 24);
    add(@"push default", ({ NSButton *b = button(@"Launch", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, YES); [b setKeyEquivalent:@"\r"]; b; }), 100, 24);
    add(@"push disabled", button(@"Kill", NSButtonTypeMomentaryPushIn, NSBezelStyleRounded, NSControlStateValueOff, NO), 100, 24);
    return rows;
}

static NSSegmentedControl *segments(NSArray *labels, NSInteger selected, NSSegmentStyle style)
{
    NSSegmentedControl *s = [NSSegmentedControl segmentedControlWithLabels:labels trackingMode:NSSegmentSwitchTrackingSelectOne target:nil action:NULL];

    [s setSegmentStyle:style];
    if (selected >= 0)
        [s setSelectedSegment:selected];
    return s;
}

static NSArray *tabControls(void)
{
    NSMutableArray *rows = [NSMutableArray array];
    void (^add)(NSString *, NSView *, CGFloat, CGFloat) = ^(NSString *name, NSView *view, CGFloat w, CGFloat h) {
        [rows addObject:@[ name, view, @(w), @(h) ]];
    };

    add(@"one on automatic", segments(@[ @"General" ], 0, NSSegmentStyleAutomatic), 90, 24);
    add(@"one off automatic", segments(@[ @"Java" ], -1, NSSegmentStyleAutomatic), 90, 24);
    add(@"one on rounded", segments(@[ @"General" ], 0, NSSegmentStyleRounded), 90, 24);
    add(@"one off rounded", segments(@[ @"Java" ], -1, NSSegmentStyleRounded), 90, 24);
    add(@"one on separated", segments(@[ @"General" ], 0, NSSegmentStyleSeparated), 90, 24);
    add(@"one on textured", segments(@[ @"General" ], 0, NSSegmentStyleTexturedSquare), 90, 24);
    add(@"one on capsule", segments(@[ @"General" ], 0, NSSegmentStyleCapsule), 90, 24);
    add(@"per segment", ({ NSSegmentedControl *s = segments(@[ @"General", @"Java", @"Tweaks" ], 0, NSSegmentStyleRounded); objc_setAssociatedObject(s, "persegment", @YES, OBJC_ASSOCIATION_RETAIN); s; }), 240, 24);
    add(@"tab view", ({ NSTabView *t = [[NSTabView alloc] initWithFrame:NSZeroRect]; for (NSString *l in @[ @"General", @"Java", @"Tweaks" ]) { NSTabViewItem *i = [[NSTabViewItem alloc] initWithIdentifier:l]; [i setLabel:l]; [t addTabViewItem:i]; } t; }), 300, 80);
    return rows;
}

static NSString *traitsLine(CTFontRef f)
{
    CFDictionaryRef traits = CTFontCopyTraits(f);
    CFNumberRef number = traits ? CFDictionaryGetValue(traits, kCTFontWeightTrait) : NULL;
    double weight = 0;
    NSString *name = CFBridgingRelease(CTFontCopyPostScriptName(f));
    CGGlyph g[2];
    UniChar c[2] = { 'M', 'i' };
    CGSize adv[2];

    if (number)
        CFNumberGetValue(number, kCFNumberDoubleType, &weight);
    CTFontGetGlyphsForCharacters(f, c, g, 2);
    CTFontGetAdvancesForGlyphs(f, kCTFontOrientationHorizontal, g, adv, 2);
    if (traits)
        CFRelease(traits);
    return [NSString stringWithFormat:@"%@ size=%.1f symbolic=0x%x bold=%d weight=%.3f advM=%.3f advi=%.3f", name, CTFontGetSize(f), CTFontGetSymbolicTraits(f),
                     (CTFontGetSymbolicTraits(f) & kCTFontBoldTrait) != 0, weight, adv[0].width, adv[1].width];
}

// the font paths a toolkit takes for bold and semibold system text
static void printFontTraits(void)
{
    CGFloat sizes[] = { 11, 13, 17 };

    for (int i = 0; i < 3; i++) {
        CGFloat size = sizes[i];
        CTFontRef ui = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, size, NULL);
        CTFontRef bold = CTFontCreateCopyWithSymbolicTraits(ui, size, NULL, kCTFontBoldTrait, kCTFontBoldTrait);
        NSDictionary *weightTraits = @{ (__bridge id)kCTFontWeightTrait: @(0.3) };
        CTFontDescriptorRef semiDesc = CTFontDescriptorCreateCopyWithAttributes(CTFontCopyFontDescriptor(ui), (__bridge CFDictionaryRef)@{ (__bridge id)kCTFontTraitsAttribute: weightTraits });
        CTFontRef semi = CTFontCreateWithFontDescriptor(semiDesc, size, NULL);

        printf("font ui %s\n", [traitsLine(ui) UTF8String]);
        printf("font copy-bold %s\n", bold ? [traitsLine(bold) UTF8String] : "NULL");
        printf("font desc-weight-0.3 %s\n", [traitsLine(semi) UTF8String]);
        // NSFont names, opened again through CoreText so both systems compare the same way
        printf("font NSFont-bold %s\n", [[[NSFont boldSystemFontOfSize:size] fontName] UTF8String]);
        printf("font NSFont-semibold %s\n", [[[NSFont systemFontOfSize:size weight:NSFontWeightSemibold] fontName] UTF8String]);
        printf("font NSFontManager-bold %s\n", [[[[NSFontManager sharedFontManager] convertFont:[NSFont systemFontOfSize:size] toHaveTrait:NSBoldFontMask] fontName] UTF8String]);
        fflush(stdout);
    }
}

static NSArray *fontControls(void)
{
    NSMutableArray *rows = [NSMutableArray array];
    CGFloat sizes[] = { 11, 13, 17 };
    CGFloat weights[] = { 0, 0.3, 0.4 };
    NSString *names[] = { @"regular", @"semibold", @"bold" };

    for (int w = 0; w < 3; w++) {
        for (int i = 0; i < 3; i++) {
            NSTextField *t = [NSTextField labelWithString:@"Minecraft Log Ungrouped"];

            [t setFont:[NSFont systemFontOfSize:sizes[i] weight:weights[w]]];
            [rows addObject:@[ [NSString stringWithFormat:@"%@ %.0f", names[w], sizes[i]], t, @(300), @(sizes[i] + 8) ]];
        }
    }
    return rows;
}

static void writePNG(NSBitmapImageRep *rep, NSString *path);

// text drawn straight into a flipped bitmap over a checkerboard, translucent colours must blend
static void renderText(NSString *dir)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef cg = CGBitmapContextCreate(NULL, 640, 300, 8, 0, space, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    NSArray *colors = @[ [NSColor labelColor], [NSColor secondaryLabelColor], [NSColor tertiaryLabelColor], [NSColor placeholderTextColor],
                         [NSColor colorWithCalibratedRed:1 green:0 blue:0 alpha:0.5] ];
    NSArray *names = @[ @"label", @"secondary", @"tertiary", @"placeholder", @"red 50%" ];

    CGColorSpaceRelease(space);
    CGContextTranslateCTM(cg, 0, 300);
    CGContextScaleCTM(cg, 1, -1);
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithCGContext:cg flipped:YES]];
    for (int y = 0; y < 300; y += 10) {
        for (int x = 0; x < 640; x += 10) {
            [(((x + y) / 10) % 2 ? [NSColor colorWithCalibratedWhite:0.9 alpha:1] : [NSColor colorWithCalibratedRed:0.3 green:0.5 blue:0.9 alpha:1]) setFill];
            NSRectFill(NSMakeRect(x, y, 10, 10));
        }
    }
    for (NSUInteger i = 0; i < [colors count]; i++)
        [[NSString stringWithFormat:@"%@ Minecraft Log Ungrouped", names[i]] drawAtPoint:NSMakePoint(10, 10 + i * 30)
                                                                   withAttributes:@{ NSFontAttributeName: [NSFont systemFontOfSize:17], NSForegroundColorAttributeName: colors[i] }];
    CGFloat sizes[] = { 13, 15, 17, 20 };
    for (int i = 0; i < 4; i++)
        [@"Minecraft Log" drawAtPoint:NSMakePoint(10 + i * 150, 170) withAttributes:@{ NSFontAttributeName: [NSFont boldSystemFontOfSize:sizes[i]], NSForegroundColorAttributeName: [NSColor blackColor] }];
    for (int i = 0; i < 4; i++)
        [@"Minecraft Log" drawAtPoint:NSMakePoint(10 + i * 150, 220) withAttributes:@{ NSFontAttributeName: [NSFont systemFontOfSize:sizes[i] weight:NSFontWeightSemibold], NSForegroundColorAttributeName: [NSColor blackColor] }];
    CGFloat small[] = { 11, 12, 13 };
    for (int i = 0; i < 3; i++)
        [@"latest Settings Edit Change Group Export" drawAtPoint:NSMakePoint(10 + i * 210, 265) withAttributes:@{ NSFontAttributeName: [NSFont systemFontOfSize:small[i]], NSForegroundColorAttributeName: [NSColor blackColor] }];
    [NSGraphicsContext restoreGraphicsState];

    CGImageRef image = CGBitmapContextCreateImage(cg);
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:image];
    writePNG(rep, [dir stringByAppendingPathComponent:@"text.png"]);
    CGImageRelease(image);
    CGContextRelease(cg);
}

static void writePNG(NSBitmapImageRep *rep, NSString *path)
{
    NSData *png = [rep representationUsingType:NSBitmapImageFileTypePNG properties:@{}];

    if (![png writeToFile:path atomically:YES])
        fprintf(stderr, "uigallery: cannot write %s\n", [path fileSystemRepresentation]);
}

// a flipped view to host the controls, so rows run top down like Qt's coordinate space
@interface GalleryView : NSView
@end

@implementation GalleryView
- (BOOL)isFlipped { return YES; }

- (void)drawRect:(NSRect)rect
{
    [[NSColor windowBackgroundColor] setFill];
    NSRectFill([self bounds]);
}
@end

// a live window with the controls, for screenshots of the whole frame
@interface GalleryTable : NSObject
@end

@implementation GalleryTable
- (NSInteger)numberOfRowsInTableView:(NSTableView *)table { return 20; }
- (id)tableView:(NSTableView *)table objectValueForTableColumn:(NSTableColumn *)column row:(NSInteger)row
{
    return [NSString stringWithFormat:@"Row %ld", (long)row];
}
@end

// a second window with the other bezels, a well, a date picker and a table
static void showSecondWindow(void)
{
    NSUInteger mask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable;
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(720, 60, 540, 760) styleMask:mask
                                                     backing:NSBackingStoreBuffered defer:NO];
    GalleryView *root = [[GalleryView alloc] initWithFrame:NSMakeRect(0, 0, 540, 760)];
    CGFloat y = 10;

    [window setTitle:@"Bezels"];
    [window setContentView:root];
    for (NSArray *row in bezelControls()) {
        NSTextField *label = [NSTextField labelWithString:row[0]];
        NSView *view = row[1];

        if (y > 700)
            break;
        [label setFrame:NSMakeRect(10, y + 2, 140, 17)];
        [view setFrame:NSMakeRect(150, y, MIN(150, [row[2] doubleValue]), [row[3] doubleValue])];
        [root addSubview:label];
        [root addSubview:view];
        y += [row[3] doubleValue] + 8;
    }

    NSColorWell *well = [[NSColorWell alloc] initWithFrame:NSMakeRect(330, 10, 60, 30)];
    [well setColor:[NSColor orangeColor]];
    [root addSubview:well];

    NSDatePicker *date = [[NSDatePicker alloc] initWithFrame:NSMakeRect(330, 50, 190, 24)];
    [root addSubview:date];

    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(330, 90, 190, 220)];
    NSTableView *table = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 175, 220)];
    NSTableColumn *column = [[NSTableColumn alloc] initWithIdentifier:@"name"];
    [[column headerCell] setStringValue:@"Name"];
    [column setWidth:170];
    [table addTableColumn:column];
    [table setUsesAlternatingRowBackgroundColors:YES];
    [table setDataSource:(id)[[GalleryTable alloc] init]];
    [scroll setHasVerticalScroller:YES];
    [scroll setDocumentView:table];
    [root addSubview:scroll];
    [table reloadData];
    [table selectRowIndexes:[NSIndexSet indexSetWithIndex:2] byExtendingSelection:NO];
    [window orderFront:nil];
}

static void showDatesWindow(void)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(60, 400, 620, 420) styleMask:NSWindowStyleMaskTitled
                                                     backing:NSBackingStoreBuffered defer:NO];
    NSView *root = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 620, 420)];
    NSDateComponents *parts = [[NSDateComponents alloc] init];
    CGFloat y = 380;

    [parts setYear:2026];
    [parts setMonth:12];
    [parts setDay:3];
    [parts setHour:15];
    [parts setMinute:36];
    NSDate *date = [[NSCalendar currentCalendar] dateFromComponents:parts];
    NSArray *rows = @[ @[ @"date", @97 ], @[ @"date+time", @162 ], @[ @"well default", @44 ], @[ @"well minimal", @44 ], @[ @"well expanded", @64 ] ];

    for (NSUInteger i = 0; i < [rows count]; i++) {
        NSTextField *label = [NSTextField labelWithString:rows[i][0]];
        NSView *view;

        if (i < 2) {
            NSDatePicker *picker = [[[NSDatePicker alloc] initWithFrame:NSZeroRect] autorelease];

            [picker setDatePickerElements:i == 0 ? NSYearMonthDayDatePickerElementFlag : NSYearMonthDayDatePickerElementFlag | NSHourMinuteDatePickerElementFlag];
            [picker setDateValue:date];
            view = picker;
        }
        else {
            NSColorWell *well = [NSColorWell colorWellWithStyle:(NSColorWellStyle)(i - 2)];

            [well setColor:[NSColor orangeColor]];
            view = well;
        }
        [label setFrame:NSMakeRect(10, y, 125, 18)];
        [view setFrame:NSMakeRect(140, y - 5, [rows[i][1] doubleValue], 28)];
        [root addSubview:label];
        [root addSubview:view];
        y -= 42;
    }
    NSDatePicker *graphical = [[NSDatePicker alloc] initWithFrame:NSMakeRect(380, 160, 139, 148)];

    [graphical setDatePickerStyle:NSClockAndCalendarDatePickerStyle];
    [graphical setDatePickerElements:NSYearMonthDayDatePickerElementFlag];
    [graphical setDateValue:date];
    [root addSubview:graphical];
    // the square bezels and a sorted table header, as in the Mac probe
    NSArray *squares = @[ @[ @"Copy", @(NSBezelStyleShadowlessSquare), @NO ], @[ @"Edit", @(NSBezelStyleSmallSquare), @NO ], @[ @"Copy", @(NSBezelStyleShadowlessSquare), @YES ] ];

    for (NSUInteger i = 0; i < [squares count]; i++) {
        NSButton *b = [NSButton buttonWithTitle:squares[i][0] target:nil action:NULL];

        [b setBezelStyle:[squares[i][1] integerValue]];
        [b setFrame:NSMakeRect(20, 150 - 35 * (CGFloat)i, 100, 24)];
        [b highlight:[squares[i][2] boolValue]];
        [root addSubview:b];
    }
    NSScrollView *tableScroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(140, 10, 220, 120)];
    NSTableView *table = [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 220, 120)];

    for (NSString *name in @[ @"Name", @"Size" ]) {
        NSTableColumn *column = [[[NSTableColumn alloc] initWithIdentifier:name] autorelease];

        [[column headerCell] setStringValue:name];
        [column setWidth:100];
        [column setSortDescriptorPrototype:[NSSortDescriptor sortDescriptorWithKey:name ascending:YES]];
        [table addTableColumn:column];
    }
    [table setSortDescriptors:@[ [NSSortDescriptor sortDescriptorWithKey:@"Name" ascending:YES] ]];
    [tableScroll setDocumentView:table];
    [tableScroll setBorderType:NSBezelBorder];
    [root addSubview:tableScroll];
    [window setContentView:root];
    [window setTitle:@"Dates"];
    [window makeKeyAndOrderFront:nil];
}

// a picture made from pixels, so the clip checks need no files
static NSImage *checkImage(void)
{
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:64 pixelsHigh:42 bitsPerSample:8
                                                                samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
                                                                    bytesPerRow:64 * 4 bitsPerPixel:32];
    unsigned char *p = [rep bitmapData];
    NSImage *image = [[NSImage alloc] initWithSize:NSMakeSize(64, 42)];

    // orange over a blue band
    for (int y = 0; y < 42; y++)
        for (int x = 0; x < 64; x++, p += 4) {
            p[0] = y < 28 ? 242 : 51;
            p[1] = y < 28 ? 140 : 153;
            p[2] = y < 28 ? 64 : 204;
            p[3] = 255;
        }
    [image addRepresentation:rep];
    return image;
}

// fills and an image inside a rounded clip, ringed like the Settings thumbnails
@interface ClipView : NSView
@end

@implementation ClipView
- (BOOL)isFlipped
{
    return YES;
}

- (void)drawRect:(NSRect)dirty
{
    // a rounded card around them, so each thumbnail is the second shaped clip
    [[NSBezierPath bezierPathWithRoundedRect:[self bounds] xRadius:10 yRadius:10] addClip];
    [[NSColor colorWithCalibratedWhite:0.5 alpha:0.2] setFill];
    NSRectFill([self bounds]);
    for (int i = 0; i < 3; i++) {
        NSRect p = NSMakeRect(10 + i * 84, 10, 64, 42);

        [(i == 1 ? [NSColor controlAccentColor] : [NSColor colorWithCalibratedWhite:0 alpha:0.15]) setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(p, i == 1 ? -3 : -1, i == 1 ? -3 : -1) xRadius:8 yRadius:8] fill];
        [NSGraphicsContext saveGraphicsState];
        [[NSBezierPath bezierPathWithRoundedRect:p xRadius:6 yRadius:6] addClip];
        if (i == 2)
            [checkImage() drawInRect:p fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        else {
            [(i == 0 ? [NSColor whiteColor] : [NSColor blackColor]) setFill];
            NSRectFill(p);
        }
        [NSGraphicsContext restoreGraphicsState];
    }
    // small stroked ovals, as the toolbar glyphs draw them, through AppKit and through CoreGraphics
    for (int i = 0; i < 2; i++) {
        NSRect o = NSMakeRect(260 + i * 30, 20, 12, 12);
        NSBezierPath *p = [NSBezierPath bezierPathWithOvalInRect:o];

        [[NSColor labelColor] set];
        if (i == 0) {
            [p setLineWidth:1.5];
            [p setLineCapStyle:NSRoundLineCapStyle];
            [p setLineJoinStyle:NSRoundLineJoinStyle];
            [p stroke];
        }
        else {
            CGContextRef c = [[NSGraphicsContext currentContext] graphicsPort];

            CGContextSetLineWidth(c, 1.5);
            CGContextSetLineJoin(c, kCGLineJoinRound);
            CGContextAddEllipseInRect(c, o);
            CGContextStrokePath(c);
        }
    }
}
@end

// rounded clips, an image view and an image button in a rounded window, where the clip needs a coverage mask
static void showClipsWindow(void)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(60, 400, 420, 160) styleMask:NSWindowStyleMaskTitled
                                                     backing:NSBackingStoreBuffered defer:NO];
    NSView *root = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 420, 160)];
    ClipView *clips = [[ClipView alloc] initWithFrame:NSMakeRect(10, 90, 330, 62)];
    NSImageView *imageView = [NSImageView imageViewWithImage:checkImage()];
    NSButton *imageButton = [NSButton buttonWithImage:checkImage() target:nil action:NULL];

    [imageView setFrame:NSMakeRect(20, 20, 64, 42)];
    [imageButton setBordered:NO];
    [imageButton setFrame:NSMakeRect(110, 20, 64, 42)];
    [root addSubview:clips];
    [root addSubview:imageView];
    [root addSubview:imageButton];
    [window setTitle:@"Clips"];
    [window setContentView:root];
    [window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
}

static void showWindow(NSArray *rows)
{
    NSUInteger mask = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(60, 60, W, H) styleMask:mask
                                                     backing:NSBackingStoreBuffered defer:NO];
    GalleryView *root = [[GalleryView alloc] initWithFrame:NSMakeRect(0, 0, W, H)];
    CGFloat y = 10;

    [window setTitle:@"Gallery"];
    [window setContentView:root];
    for (NSArray *row in rows) {
        NSTextField *label = [NSTextField labelWithString:row[0]];
        NSView *view = row[1];

        [label setFrame:NSMakeRect(10, y + 2, 180, 17)];
        [view setFrame:NSMakeRect(200, y, [row[2] doubleValue], [row[3] doubleValue])];
        [root addSubview:label];
        [root addSubview:view];
        y += [row[3] doubleValue] + 10;
    }
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:NSMakeRect(480, 10, 150, 300)];
    // as wide as the scroll view shows and widening with it, the setup the text system guide gives
    NSTextView *text = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, [NSScrollView contentSizeForFrameSize:NSMakeSize(150, 300) hasHorizontalScroller:NO hasVerticalScroller:YES borderType:NSBezelBorder].width, 300)];
    NSMutableString *lines = [NSMutableString string];

    for (int i = 1; i <= 60; i++)
        [lines appendFormat:@"Line %d of the scroll test\n", i];
    [text setString:lines];
    [scroll setHasVerticalScroller:YES];
    [scroll setHasHorizontalScroller:YES];
    [scroll setBorderType:NSBezelBorder];
    [text setAutoresizingMask:NSViewWidthSizable];
    [scroll setDocumentView:text];
    [root addSubview:scroll];

    NSTabView *tabs = [[NSTabView alloc] initWithFrame:NSMakeRect(470, 330, 165, 140)];
    for (NSString *name in @[ @"One", @"Two" ]) {
        NSTabViewItem *item = [[NSTabViewItem alloc] initWithIdentifier:name];
        [item setLabel:name];
        [tabs addTabViewItem:item];
    }
    [root addSubview:tabs];
    showSecondWindow();
    [window makeKeyAndOrderFront:nil];
    [NSApp activateIgnoringOtherApps:YES];
    [NSApp run];
}

static void renderViews(NSArray *rows, NSString *dir)
{
    NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, W, H) styleMask:NSWindowStyleMaskTitled
                                                     backing:NSBackingStoreBuffered defer:NO];
    GalleryView *root = [[GalleryView alloc] initWithFrame:NSMakeRect(0, 0, W, H)];
    CGFloat y = 10;

    [window setContentView:root];
    for (NSArray *row in rows) {
        NSTextField *label = [NSTextField labelWithString:row[0]];
        NSView *view = row[1];

        [label setFrame:NSMakeRect(10, y + 2, 180, 17)];
        [view setFrame:NSMakeRect(200, y, [row[2] doubleValue], [row[3] doubleValue])];
        [root addSubview:label];
        [root addSubview:view];
        y += [row[3] doubleValue] + 10;
    }
    [root layoutSubtreeIfNeeded];

    NSBitmapImageRep *rep = [root bitmapImageRepForCachingDisplayInRect:[root bounds]];
    [root cacheDisplayInRect:[root bounds] toBitmapImageRep:rep];
    writePNG(rep, [dir stringByAppendingPathComponent:@"views.png"]);
}

// Qt's way: a CGBitmapContext wrapped in an NSGraphicsContext, cells drawn straight into it
static void renderCellsNamed(NSArray *rows, NSString *dir, BOOL flipped, NSString *name)
{
    CGColorSpaceRef space = CGColorSpaceCreateDeviceRGB();
    CGContextRef cg = CGBitmapContextCreate(NULL, W, H, 8, 0, space, (CGBitmapInfo)kCGImageAlphaPremultipliedLast);
    NSGraphicsContext *ctx;
    CGFloat y = 10;

    CGColorSpaceRelease(space);
    if (flipped) {
        CGContextTranslateCTM(cg, 0, H);
        CGContextScaleCTM(cg, 1, -1);
    }
    ctx = [NSGraphicsContext graphicsContextWithCGContext:cg flipped:flipped];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:ctx];
    [[NSColor windowBackgroundColor] setFill];
    NSRectFill(NSMakeRect(0, 0, W, H));

    for (NSArray *row in rows) {
        NSView *view = row[1];
        CGFloat h = [row[3] doubleValue];
        NSRect frame = NSMakeRect(200, flipped ? y : H - y - h, [row[2] doubleValue], h);
        NSRect labelFrame = NSMakeRect(10, flipped ? y + 2 : H - y - 2 - 17, 180, 17);

        [view setFrame:frame];
        [(NSString *)row[0] drawInRect:labelFrame withAttributes:@{ NSFontAttributeName: [NSFont systemFontOfSize:13],
                                                                   NSForegroundColorAttributeName: [NSColor labelColor] }];
        if ([view isKindOfClass:[NSControl class]] && [(NSControl *)view cell] != nil)
            [[(NSControl *)view cell] drawWithFrame:frame inView:view];
        y += h + 10;
    }
    [NSGraphicsContext restoreGraphicsState];

    CGImageRef image = CGBitmapContextCreateImage(cg);
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithCGImage:image];
    writePNG(rep, [dir stringByAppendingPathComponent:name]);
    CGImageRelease(image);
    CGContextRelease(cg);
}

// the panels lay out their views without being shown when AppKit offers the private hook
static void renderPanel(NSSavePanel *panel, NSString *dir, NSString *name)
{
    SEL prepare = NSSelectorFromString(@"_prepareFilePanelForDisplay");

    if (![panel respondsToSelector:prepare])
        return;
    // offscreen, the first layout of an open panel with types draws only part of its views, so it is laid out twice
    [panel performSelector:prepare];
    [panel performSelector:prepare];

    NSView *frame = [[panel contentView] superview];
    NSBitmapImageRep *rep = [frame bitmapImageRepForCachingDisplayInRect:[frame bounds]];

    [frame cacheDisplayInRect:[frame bounds] toBitmapImageRep:rep];
    writePNG(rep, [dir stringByAppendingPathComponent:name]);
}

static void renderPanels(NSString *dir)
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *files = [dir stringByAppendingPathComponent:@"panel-files"];
    NSURL *url = [NSURL fileURLWithPath:files isDirectory:YES];

    [fm createDirectoryAtPath:[files stringByAppendingPathComponent:@"Projects"] withIntermediateDirectories:YES attributes:nil error:NULL];
    [fm createDirectoryAtPath:[files stringByAppendingPathComponent:@"Screenshots"] withIntermediateDirectories:YES attributes:nil error:NULL];
    for (NSString *name in @[ @"notes.txt", @"photo.png", @"report.pdf", @"setup.sh" ])
        [@"gallery" writeToFile:[files stringByAppendingPathComponent:name] atomically:NO encoding:NSUTF8StringEncoding error:NULL];

    NSOpenPanel *open = [NSOpenPanel openPanel];
    [open setDirectoryURL:url];
    [open setAllowedFileTypes:@[ @"txt", @"png" ]];
    renderPanel(open, dir, @"panels-open.png");

    NSSavePanel *save = [NSSavePanel savePanel];
    [save setDirectoryURL:url];
    [save setNameFieldStringValue:@"Untitled.txt"];
    [save setMessage:@"Choose where to keep the notes"];
    [[NSUserDefaults standardUserDefaults] setBool:NO forKey:@"NSNavPanelExpandedStateForSaveMode"];
    renderPanel(save, dir, @"panels-save.png");

    NSSavePanel *expanded = [NSSavePanel savePanel];
    [[NSUserDefaults standardUserDefaults] setBool:YES forKey:@"NSNavPanelExpandedStateForSaveMode"];
    [expanded setDirectoryURL:url];
    [expanded setNameFieldStringValue:@"Untitled.txt"];
    [expanded setAllowedFileTypes:@[ @"txt", @"rtf" ]];
    renderPanel(expanded, dir, @"panels-save-expanded.png");
    [[NSUserDefaults standardUserDefaults] removeObjectForKey:@"NSNavPanelExpandedStateForSaveMode"];
}

static void renderCells(NSArray *rows, NSString *dir, BOOL flipped)
{
    renderCellsNamed(rows, dir, flipped, flipped ? @"cells-flipped.png" : @"cells-unflipped.png");
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        NSString *dir = argc > 1 ? [NSString stringWithUTF8String:argv[1]] : @".";

        [NSApplication sharedApplication];
        // tells running apps to switch to the named theme
        if ([dir isEqualToString:@"--post-theme"] && argc > 2) {
            [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"PDThemeDidChange"
                object:[NSString stringWithUTF8String:argv[2]] userInfo:nil deliverImmediately:YES];
            return 0;
        }
        // dates and colour wells, the sizes macOS 14 gives them, to set beside the Mac's
        if ([dir isEqualToString:@"--window"] && argc > 2 && strcmp(argv[2], "--dates") == 0) {
            showDatesWindow();
            [NSApp run];
            return 0;
        }
        if ([dir isEqualToString:@"--window"] && argc > 2 && strcmp(argv[2], "--clips") == 0) {
            showClipsWindow();
            [NSApp run];
            return 0;
        }
        if ([dir isEqualToString:@"--window"]) {
            showWindow(controls());
            return 0;
        }
        [NSApp setAppearance:[NSAppearance appearanceNamed:NSAppearanceNameAqua]];
        [[NSFileManager defaultManager] createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
        renderViews(controls(), dir);
        renderCells(controls(), dir, YES);
        renderCells(controls(), dir, NO);
        renderCellsNamed(extraControls(), dir, YES, @"extras-light.png");
        [NSApp setAppearance:[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua]];
        [[NSAppearance appearanceNamed:NSAppearanceNameDarkAqua] performAsCurrentDrawingAppearance:^{
            renderCellsNamed(extraControls(), dir, YES, @"extras-dark.png");
        }];
        printf("uigallery: wrote views.png, cells-flipped.png, cells-unflipped.png and the extras to %s\n", [dir fileSystemRepresentation]);
    }
    return 0;
}
