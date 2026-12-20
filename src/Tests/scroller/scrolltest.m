// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// scrolltest: scroll views in both scroller styles in one window, for looking at the scrollers and checking how the content lays out
// PD_SCROLLTEST=flash shows the overlay scrollers, hover widens one, dark makes the knobs light, long keeps them in the middle of a scroll
#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

@interface StripeView : NSView
@end

@interface TableData : NSObject <NSTableViewDataSource>
@end

@implementation TableData

- (void)tableView:(NSTableView *)table sortDescriptorsDidChange:(NSArray *)old {
    NSMutableString *keys = [NSMutableString string];

    for (NSSortDescriptor *descriptor in [table sortDescriptors])
        [keys appendFormat:@"%@%@ ", [descriptor key], [descriptor ascending] ? @"+" : @"-"];
    printf("sort changed: %s\n", [keys UTF8String]);
    fflush(stdout);
}

- (void)watch:(NSTimer *)timer {
    static NSString *last[3];
    NSArray *tables = [timer userInfo];
    static id lastResponder;
    id responder = [[[tables objectAtIndex:0] window] firstResponder];

    if (responder != lastResponder) {
        printf("first responder %s\n", [[responder description] UTF8String]);
        lastResponder = responder;
    }

    for (int i = 0; i < 3; i++) {
        NSTableView *table = [tables objectAtIndex:i];
        NSMutableString *rows = [NSMutableString string];

        for (NSUInteger row = [[table selectedRowIndexes] firstIndex]; row != NSNotFound; row = [[table selectedRowIndexes] indexGreaterThanIndex:row])
            [rows appendFormat:@"%lu ", (unsigned long)row];
        NSString *state = [NSString stringWithFormat:@"rows %@ widths %g/%g/%g", rows, [[[table tableColumns] objectAtIndex:0] width], [[[table tableColumns] objectAtIndex:1] width], [[[table tableColumns] objectAtIndex:2] width]];

        if (![state isEqual:last[i]]) {
            printf("table %d: %s\n", i, [state UTF8String]);
            fflush(stdout);
            last[i] = [state retain];
        }
    }
}

- (NSInteger)numberOfRowsInTableView:(NSTableView *)table {
    return 60;
}

- (id)tableView:(NSTableView *)table objectValueForTableColumn:(NSTableColumn *)column row:(NSInteger)row {
    return [NSString stringWithFormat:@"%@ %ld", [column identifier], (long)row];
}

- (NSInteger)outlineView:(NSOutlineView *)outline numberOfChildrenOfItem:(id)item {
    return item == nil ? 30 : ([item intValue] < 1000 ? 3 : 0);
}

- (id)outlineView:(NSOutlineView *)outline child:(NSInteger)index ofItem:(id)item {
    return [NSNumber numberWithInt:item == nil ? (int)index : 1000 + [item intValue] * 10 + (int)index];
}

- (BOOL)outlineView:(NSOutlineView *)outline isItemExpandable:(id)item {
    return [item intValue] < 1000;
}

- (id)outlineView:(NSOutlineView *)outline objectValueForTableColumn:(NSTableColumn *)column byItem:(id)item {
    return [NSString stringWithFormat:@"%@ %d", [column identifier], [item intValue]];
}

@end

@implementation StripeView

- (BOOL)isFlipped {
    return YES;
}

- (void)drawRect:(NSRect)rect {
    NSDictionary *attributes = @{ NSFontAttributeName : [NSFont systemFontOfSize:12] };

    BOOL dark = getenv("PD_SCROLLTEST") && !strcmp(getenv("PD_SCROLLTEST"), "dark");

    attributes = dark ? @{ NSFontAttributeName : [NSFont systemFontOfSize:12], NSForegroundColorAttributeName : [NSColor whiteColor] } : attributes;
    [(dark ? [NSColor colorWithCalibratedWhite:0.15 alpha:1] : [NSColor whiteColor]) setFill];
    NSRectFill(rect);
    for (int row = 0; row < 80; row++) {
        NSRect line = NSMakeRect(0, row * 24, [self bounds].size.width, 24);

        if (!NSIntersectsRect(line, rect))
            continue;
        if (row % 2) {
            [(dark ? [NSColor colorWithCalibratedWhite:0.2 alpha:1] : [NSColor colorWithCalibratedWhite:0.95 alpha:1]) setFill];
            NSRectFill(line);
        }
        [[NSString stringWithFormat:@"row %d  the content runs the whole width of the view", row] drawAtPoint:NSMakePoint(8, row * 24 + 5) withAttributes:attributes];
    }
}

@end

// a table or outline view in a scroll view, three columns that together are narrower than the clip view
static NSScrollView *makeTableScrollView(NSRect frame, NSScrollerStyle style, BOOL outline, TableData *data)
{
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:frame];
    NSTableView *table = outline ? [[NSOutlineView alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)] : [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, 200, 100)];

    for (NSString *name in @[ @"name", @"kind", @"size" ]) {
        NSTableColumn *column = [[NSTableColumn alloc] initWithIdentifier:name];

        [column setWidth:60];
        [column setSortDescriptorPrototype:[[NSSortDescriptor alloc] initWithKey:name ascending:YES]];
        [[column headerCell] setStringValue:name];
        [table addTableColumn:column];
    }
    if (outline) {
        [(NSOutlineView *)table setOutlineTableColumn:[table tableColumnWithIdentifier:@"name"]];
        [(NSOutlineView *)table setDataSource:data];
    } else
        [table setDataSource:data];
    [table setAllowsMultipleSelection:YES];
    [table setDelegate:data];
    [scroll setHasVerticalScroller:YES];
    [scroll setScrollerStyle:style];
    [scroll setBorderType:NSLineBorder];
    [scroll setDocumentView:table];
    [table reloadData];
    return scroll;
}

static void describeTable(const char *name, NSScrollView *scroll)
{
    NSTableView *table = [scroll documentView];
    CGFloat columns = 0;

    for (NSTableColumn *column in [table tableColumns])
        columns += [column width];
    printf("%s: rows %ld row 0 rect %s data source %p; ", name, (long)[table numberOfRows], [NSStringFromRect([table rectOfRow:0]) UTF8String], [table dataSource]);
    printf("rowsInRect %s cell %s visible %s; ", [NSStringFromRange([table rowsInRect:[table visibleRect]]) UTF8String], [[[table preparedCellAtColumn:0 row:3] description] UTF8String], [NSStringFromRect([table visibleRect]) UTF8String]);
    printf("cell frame %s; ", [NSStringFromRect([table frameOfCellAtColumn:1 row:3]) UTF8String]);
    printf("scroll view %s clip %s table frame %s header %s columns total %g, vertical scroller %s style %d hidden %d\n", name, [NSStringFromSize([scroll frame].size) UTF8String],
           [NSStringFromRect([[scroll contentView] frame]) UTF8String], [NSStringFromRect([table frame]) UTF8String], [NSStringFromRect([[table headerView] frame]) UTF8String], columns,
           [NSStringFromRect([[scroll verticalScroller] frame]) UTF8String], (int)[[scroll verticalScroller] scrollerStyle], (int)[[scroll verticalScroller] isHidden]);
}

@interface Reporter : NSObject
@end

@implementation Reporter

- (void)reportFragments:(NSTimer *)timer {
    NSTextView *text = [timer userInfo];
    NSLayoutManager *lm = [text layoutManager];
    NSUInteger glyph = 0;

    [lm glyphRangeForTextContainer:[text textContainer]];
    printf("glyphs %lu frame %s\n", (unsigned long)[lm numberOfGlyphs], [NSStringFromRect([text frame]) UTF8String]);
    while (glyph < 260 && glyph < [lm numberOfGlyphs]) {
        NSRange range;
        NSRect rect = [lm lineFragmentRectForGlyphAtIndex:glyph effectiveRange:&range];

        if (NSIsEmptyRect(rect)) {
            printf("  glyph %lu none\n", (unsigned long)glyph);
            glyph++;
        } else {
            printf("  glyphs %s rect %s\n", [NSStringFromRange(range) UTF8String], [NSStringFromRect(rect) UTF8String]);
            glyph = NSMaxRange(range);
        }
    }
    fflush(stdout);
}

- (void)report:(NSTimer *)timer {
    NSScrollView *tv = [timer userInfo];
    NSTextView *text = [tv documentView];

    if (getenv("PD_SCROLLTEST_REDRAW")) {
        [[text layoutManager] ensureLayoutForTextContainer:[text textContainer]];
        [text setNeedsDisplay:YES];
    }
    printf("textview now: clip bounds %s text frame %s bounds %s container %s width tracks %d visible %s knob %g/%g hidden %d\n", [NSStringFromRect([[tv contentView] bounds]) UTF8String],
           [NSStringFromRect([text frame]) UTF8String], [NSStringFromRect([text bounds]) UTF8String], [NSStringFromSize([[text textContainer] containerSize]) UTF8String],
           (int)[[text textContainer] widthTracksTextView], [NSStringFromRect([text visibleRect]) UTF8String], [[tv verticalScroller] floatValue], [[tv verticalScroller] knobProportion],
           (int)[[tv verticalScroller] isHidden]);
    NSLayoutManager *lm = [text layoutManager];
    NSUInteger glyph = 0;

    for (int i = 0; i < 4 && glyph < [lm numberOfGlyphs]; i++) {
        NSRange range;
        NSRect rect = [lm lineFragmentRectForGlyphAtIndex:glyph effectiveRange:&range];

        printf("  fragment %d glyphs %s rect %s used %s\n", i, [NSStringFromRange(range) UTF8String], [NSStringFromRect(rect) UTF8String], [NSStringFromRect([lm lineFragmentUsedRectForGlyphAtIndex:glyph effectiveRange:NULL]) UTF8String]);
        glyph = NSMaxRange(range);
    }
    fflush(stdout);
}

@end

static id data_report_target(void)
{
    return [[Reporter alloc] init];
}

static NSScrollView *makeScrollView(NSRect frame, NSScrollerStyle style, BOOL horizontal)
{
    NSScrollView *scroll = [[NSScrollView alloc] initWithFrame:frame];
    StripeView *document = [[StripeView alloc] initWithFrame:NSMakeRect(0, 0, horizontal ? 700 : frame.size.width, 80 * 24)];

    [scroll setHasVerticalScroller:YES];
    [scroll setHasHorizontalScroller:horizontal];
    [scroll setScrollerStyle:style];
    [scroll setBorderType:NSLineBorder];
    [scroll setDocumentView:document];
    return scroll;
}

int main(int argc, char **argv)
{
    @autoreleasepool {
        const char *mode = getenv("PD_SCROLLTEST") ? getenv("PD_SCROLLTEST") : "flash";

        [NSApplication sharedApplication];
        [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
        NSWindow *window = [[NSWindow alloc] initWithContentRect:NSMakeRect(80, 120, 940, 460) styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable backing:NSBackingStoreBuffered defer:NO];
        NSView *content = [window contentView];
        NSScrollView *legacy = makeScrollView(NSMakeRect(10, 10, 300, 400), NSScrollerStyleLegacy, YES);
        NSScrollView *overlay = makeScrollView(NSMakeRect(320, 10, 300, 400), NSScrollerStyleOverlay, YES);
        NSScrollView *preferred = makeScrollView(NSMakeRect(630, 10, 300, 400), [NSScroller preferredScrollerStyle], NO);

        [window setTitle:@"scrolltest"];
        [content addSubview:legacy];
        [content addSubview:overlay];
        [content addSubview:preferred];
        if (!strcmp(mode, "dark")) {
            [overlay setScrollerKnobStyle:NSScrollerKnobStyleLight];
            [overlay setBackgroundColor:[NSColor colorWithCalibratedWhite:0.15 alpha:1]];
        }
        if (!strcmp(mode, "textview")) {
            // the way a text editor builds its scroll view: empty frame, a scroller, a text view, the frame later
            BOOL sized = getenv("PD_SCROLLTEST_SIZED") != NULL;
            NSScrollView *tv = [[NSScrollView alloc] initWithFrame:sized ? NSMakeRect(630, 10, 300, 400) : NSMakeRect(0, 0, 100, 100)];
            NSTextView *text = [[NSTextView alloc] initWithFrame:sized ? NSMakeRect(0, 0, 298, 398) : NSMakeRect(0, 0, 100, 100)];
            NSMutableString *lines = [NSMutableString string];

            [tv setHasVerticalScroller:YES];
            [tv setBorderType:NSBezelBorder];
            [text setMinSize:NSMakeSize(0, 0)];
            [text setMaxSize:NSMakeSize(1e7, 1e7)];
            [text setVerticallyResizable:YES];
            [text setHorizontallyResizable:NO];
            [text setAutoresizingMask:NSViewWidthSizable];
            [text setBackgroundColor:[NSColor whiteColor]];
            [text setTextColor:[NSColor blackColor]];
            [tv setDocumentView:text];
            for (int i = 0; i < 120; i++)
                [lines appendFormat:@"line %d with enough words in it to wrap around the right edge of this narrow text view\n", i];
            if (getenv("PD_SCROLLTEST_NOBG"))
                [text setDrawsBackground:NO];
            if (getenv("PD_SCROLLTEST_FIXED"))
                [text setFont:[NSFont userFixedPitchFontOfSize:12]];
            [text setString:lines];
            [content addSubview:tv];
            [tv setFrame:NSMakeRect(630, 10, 300, 400)];
            [preferred removeFromSuperview];
            preferred = tv;
            printf("textview: scroll %s clip %s bounds %s text frame %s container %s line %g\n", [NSStringFromRect([tv frame]) UTF8String], [NSStringFromRect([[tv contentView] frame]) UTF8String],
                   [NSStringFromRect([[tv contentView] bounds]) UTF8String], [NSStringFromRect([text frame]) UTF8String], [NSStringFromSize([[text textContainer] containerSize]) UTF8String], [tv verticalLineScroll]);
            fflush(stdout);
        }
        if (!strcmp(mode, "textview")) {
            NSScrollView *tv = preferred;

            [NSTimer scheduledTimerWithTimeInterval:2 target:data_report_target() selector:@selector(report:) userInfo:tv repeats:YES];
        }
        if (!strcmp(mode, "autohide")) {
            // a legacy scroll view that hides its scrollers: a document that fits gives the room back, one that does not takes it
            NSScrollView *fits = makeScrollView(NSMakeRect(630, 10, 300, 190), NSScrollerStyleLegacy, NO);
            NSScrollView *grows = makeScrollView(NSMakeRect(630, 210, 300, 190), NSScrollerStyleLegacy, NO);

            [fits setAutohidesScrollers:YES];
            [grows setAutohidesScrollers:YES];
            [[fits documentView] setFrameSize:NSMakeSize(100, 100)];
            [content addSubview:fits];
            [content addSubview:grows];
            [preferred removeFromSuperview];
            printf("autohide: fits clip %s scroller hidden %d; grows clip %s scroller hidden %d\n", [NSStringFromSize([[fits contentView] frame].size) UTF8String],
                   (int)[[fits verticalScroller] isHidden], [NSStringFromSize([[grows contentView] frame].size) UTF8String], (int)[[grows verticalScroller] isHidden]);
            [[fits documentView] setFrameSize:NSMakeSize(100, 400)];
            printf("autohide after growing: fits clip %s scroller hidden %d\n", [NSStringFromSize([[fits contentView] frame].size) UTF8String], (int)[[fits verticalScroller] isHidden]);
            [[fits documentView] setFrameSize:NSMakeSize(100, 100)];
            printf("autohide after shrinking: fits clip %s scroller hidden %d\n", [NSStringFromSize([[fits contentView] frame].size) UTF8String], (int)[[fits verticalScroller] isHidden]);
            fflush(stdout);
        }
        if (!strcmp(mode, "kern")) {
            // kerned pairs stay kerned: the width of a pair is less than its two letters apart
            NSFont *font = [NSFont systemFontOfSize:48];
            NSDictionary *attributes = [NSDictionary dictionaryWithObject:font forKey:NSFontAttributeName];

            for (NSString *pair in @[ @"AV", @"To", @"Ty", @"LT", @"AT" ]) {
                CGFloat together = [pair sizeWithAttributes:attributes].width;
                CGFloat apart = [[pair substringToIndex:1] sizeWithAttributes:attributes].width + [[pair substringFromIndex:1] sizeWithAttributes:attributes].width;

                printf("kern %s together %g apart %g\n", [pair UTF8String], together, apart);
            }
            NSTextView *text = [[NSTextView alloc] initWithFrame:NSMakeRect(10, 10, 920, 400)];

            [text setString:@"AV To Ty LT AT\nAVAVAV ToToTo\nThe Way Today"];
            [text setFont:font];
            [content addSubview:text];
            // the laid out width of a pair against its letters on their own, through a text view
            for (NSString *pair in @[ @"AV", @"To" ]) {
                NSTextView *probe = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 900, 100)];
                NSTextView *first = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 900, 100)];
                NSTextView *second = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 900, 100)];
                NSArray *views = @[ probe, first, second ];
                NSArray *strings = @[ pair, [pair substringToIndex:1], [pair substringFromIndex:1] ];
                CGFloat widths[3];

                for (int i = 0; i < 3; i++) {
                    NSTextView *view = [views objectAtIndex:i];

                    [view setString:[strings objectAtIndex:i]];
                    [view setFont:font];
                    widths[i] = NSWidth([[view layoutManager] usedRectForTextContainer:[view textContainer]]);
                }
                printf("laid out %s together %g apart %g\n", [pair UTF8String], widths[0], widths[1] + widths[2]);
            }
            fflush(stdout);
        }
        if (!strcmp(mode, "plaintext")) {
            // a text view with no scroll view around it
            NSTextView *text = [[NSTextView alloc] initWithFrame:NSMakeRect(630, 10, 300, 400)];
            NSMutableString *lines = [NSMutableString string];

            for (int i = 0; i < 12; i++)
                [lines appendFormat:@"line %d with enough words in it to wrap around the right edge of this narrow text view\n", i];
            if (getenv("PD_SCROLLTEST_FIXEDSIZE"))
                [text setVerticallyResizable:NO];
            [text setString:lines];
            [content addSubview:text];
            [NSTimer scheduledTimerWithTimeInterval:2 target:data_report_target() selector:@selector(reportFragments:) userInfo:text repeats:NO];
        }
        if (!strcmp(mode, "plaintable")) {
            // a table view with no scroll view around it, to tell a table that does not draw from a scroller that is wrong
            TableData *data = [[TableData alloc] init];
            NSTableView *table = [[NSTableView alloc] initWithFrame:NSMakeRect(10, 10, 280, 380)];

            for (NSString *name in @[ @"name", @"kind" ]) {
                NSTableColumn *column = [[NSTableColumn alloc] initWithIdentifier:name];

                [column setWidth:120];
                [table addTableColumn:column];
            }
            [table setDataSource:data];
            [content addSubview:table];
            [table reloadData];
        }
        if (!strcmp(mode, "tables")) {
            TableData *data = [[TableData alloc] init];
            NSScrollView *legacyTable = makeTableScrollView(NSMakeRect(10, 10, 300, 400), NSScrollerStyleLegacy, NO, data);
            NSScrollView *overlayTable = makeTableScrollView(NSMakeRect(320, 10, 300, 400), NSScrollerStyleOverlay, NO, data);
            NSScrollView *overlayOutline = makeTableScrollView(NSMakeRect(630, 10, 300, 400), NSScrollerStyleOverlay, YES, data);

            [legacy removeFromSuperview];
            [overlay removeFromSuperview];
            [preferred removeFromSuperview];
            legacy = legacyTable;
            overlay = overlayTable;
            preferred = overlayOutline;
            [content addSubview:legacy];
            [content addSubview:overlay];
            [content addSubview:preferred];
            for (NSScrollView *scroll in @[ legacy, overlay, preferred ])
                [[scroll documentView] sizeLastColumnToFit];
            [NSTimer scheduledTimerWithTimeInterval:0.3 target:data selector:@selector(watch:) userInfo:@[ [legacy documentView], [overlay documentView], [preferred documentView] ] repeats:YES];
            describeTable("legacy table", legacy);
            describeTable("overlay table", overlay);
            describeTable("overlay outline", preferred);
            if (getenv("PD_SCROLLTEST_RETILE")) {
                for (NSScrollView *scroll in @[ legacy, overlay, preferred ])
                    [scroll tile];
                describeTable("legacy table after tile", legacy);
                describeTable("overlay table after tile", overlay);
                describeTable("overlay outline after tile", preferred);
            }
            fflush(stdout);
        }
        [window makeKeyAndOrderFront:nil];
        for (NSScrollView *scroll in @[ legacy, overlay, preferred ]) {
            [[scroll contentView] scrollToPoint:NSMakePoint(strcmp(mode, "tables") && strcmp(mode, "textview") ? 40 : 0, getenv("PD_SCROLLTEST_TOP") ? 0 : 300)];
            [scroll reflectScrolledClipView:[scroll contentView]];
        }
        printf("clip sizes: legacy %s overlay %s preferred %s\n", [NSStringFromSize([[legacy contentView] frame].size) UTF8String],
               [NSStringFromSize([[overlay contentView] frame].size) UTF8String], [NSStringFromSize([[preferred contentView] frame].size) UTF8String]);
        printf("scroller widths: legacy %g overlay %g, preferred style %d\n", [NSScroller scrollerWidthForControlSize:NSRegularControlSize scrollerStyle:NSScrollerStyleLegacy],
               [NSScroller scrollerWidthForControlSize:NSRegularControlSize scrollerStyle:NSScrollerStyleOverlay], (int)[NSScroller preferredScrollerStyle]);
        printf("preferred scroller: frame %s hidden %d enabled %d style %d clip %s\n", [NSStringFromRect([[preferred verticalScroller] frame]) UTF8String], (int)[[preferred verticalScroller] isHidden],
               (int)[[preferred verticalScroller] isEnabled], (int)[[preferred verticalScroller] scrollerStyle], [NSStringFromRect([[preferred contentView] frame]) UTF8String]);
        fflush(stdout);
        int ticks = 0;

        while (ticks < 600) {
            NSEvent *event = [NSApp nextEventMatchingMask:NSAnyEventMask untilDate:[NSDate dateWithTimeIntervalSinceNow:0.05] inMode:NSDefaultRunLoopMode dequeue:YES];

            if (event)
                [NSApp sendEvent:event];
            ticks++;
            if (!strcmp(mode, "flash") && ticks % 100 == 20) {
                [overlay flashScrollers];
                [preferred flashScrollers];
            }
            if (!strcmp(mode, "hover") && ticks == 20)
                [[overlay verticalScroller] performSelector:@selector(mouseEntered:) withObject:nil];
            if (!strcmp(mode, "long") && ticks % 10 == 0)
                [overlay flashScrollers];
            if (!strcmp(mode, "dark") && ticks % 10 == 0)
                [overlay flashScrollers];
        }
    }
    return 0;
}
