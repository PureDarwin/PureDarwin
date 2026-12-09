// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// textwrap: lay out wrapped rich text without a window and check every glyph lands on a line, lines go down the
// container in order and none is skipped. Prints FAIL lines and a summary, exits 1 on a failure.
// textwrap [-v] [-k KIND] [-w WIDTH] [file.rtf]: -v prints the text of each line of the first layout, -k and -w lay out
// only one of the four sample kinds and one width
#import <AppKit/AppKit.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static NSString *const kSample =
    @"IMPORTANT: BY USING ANY PART OF THE APPLE SERVICES, YOU ARE AGREEING TO BE BOUND BY THE TERMS AND CONDITIONS "
    @"STATED BELOW. IF YOU DO NOT AGREE TO THESE TERMS, DO NOT USE THE SERVICES. IN THAT CASE YOU MAY RETURN THE "
    @"SOFTWARE FOR A REFUND. THIS SOFTWARE IS LICENSED FOR USE ON COMPUTERS RUNNING MACOS. ANY OTHER USE IS NOT "
    @"PERMITTED. Definitions: the software, documentation and any updates are licensed, not sold, to you.";

// a licence as a word processor saves it, with a document information group ahead of the text
static const char kRTF[] =
    "{\\rtf1\\ansi\\ansicpg1252\\cocoartf2580\n{\\fonttbl\\f0\\fswiss\\fcharset0 Helvetica;\\f1\\fswiss\\fcharset0 Helvetica-Bold;}\n"
    "{\\colortbl;\\red255\\green255\\blue255;}\n"
    "{\\info\n{\\author Jane Writer}\n{\\*\\company Example}\n{\\operator John Editor}}\\vieww12000\\viewh15840\\viewkind0\n"
    "\\pard\\qj\\f1\\b\\fs24 \\cf0 LICENSE AGREEMENT\\\n\\\n\\f0\\b0 IMPORTANT: BY USING ANY PART OF THE APPLE SERVICES, YOU ARE "
    "\\f1\\b AGREEING\\f0\\b0  TO BE BOUND BY THE TERMS AND CONDITIONS STATED BELOW. IN THAT CASE THIS SOFTWARE IS LICENSED "
    "FOR COMPUTERS RUNNING MACOS. ANY OTHER USE IS NOT PERMITTED.\\\n}";

static NSAttributedString *sampleText(BOOL justified, BOOL mixed) {
    NSMutableParagraphStyle *style = [[[NSMutableParagraphStyle alloc] init] autorelease];
    NSFont *plain = [NSFont systemFontOfSize:13];
    NSFont *bold = [NSFont boldSystemFontOfSize:13];
    NSMutableAttributedString *text = [[[NSMutableAttributedString alloc] init] autorelease];

    [style setAlignment:justified ? NSJustifiedTextAlignment : NSLeftTextAlignment];
    for (int p = 0; p < 3; p++) {
        NSUInteger start = [text length];

        [text appendAttributedString:[[[NSAttributedString alloc] initWithString:kSample attributes:@{NSFontAttributeName: plain}] autorelease]];
        [text appendAttributedString:[[[NSAttributedString alloc] initWithString:@"\n" attributes:@{NSFontAttributeName: plain}] autorelease]];
        if (mixed) {
            // runs that change in the middle of words and at spaces, as a converted document has
            for (NSUInteger i = start + p; i + 5 < [text length]; i += 11 + p)
                [text addAttribute:NSFontAttributeName value:bold range:NSMakeRange(i, 5)];
        }
        [text addAttribute:NSParagraphStyleAttributeName value:style range:NSMakeRange(start, [text length] - start)];
    }
    return text;
}

static int failures;

// the first two failures of a layout are enough to see what went wrong
#define FAIL(...) do { if (bad < 2) printf(__VA_ARGS__); bad++; } while (0)

static int check(NSAttributedString *text, CGFloat width, const char *label, BOOL verbose) {
    // a text view builds its own storage, layout manager and container, as a document window does
    NSTextView *view = [[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, width, 400)];
    NSTextStorage *storage = [view textStorage];
    NSLayoutManager *layout = [view layoutManager];
    NSTextContainer *container = [view textContainer];
    int bad = 0, lines = 0;

    [container setLineFragmentPadding:0];
    [container setContainerSize:NSMakeSize(width, 1e7)];
    [storage setAttributedString:text];
    NSString *string = [storage string];
    [layout glyphRangeForTextContainer:container];

    NSUInteger count = [layout numberOfGlyphs];
    CGFloat lastY = -1, lastBottom = 0, lastMaxX = 0;
    NSUInteger i = 0;

    while (i < count) {
        NSRange range = NSMakeRange(i, 0);
        NSRect rect = [layout lineFragmentRectForGlyphAtIndex:i effectiveRange:&range];
        NSRect used = [layout lineFragmentUsedRectForGlyphAtIndex:i effectiveRange:NULL];
        NSPoint location = [layout locationForGlyphAtIndex:i];

        if (range.length == 0 || range.location > i) {
            unichar c = [string characterAtIndex:i];
            FAIL("FAIL %s width %g: glyph %lu '%C' is on no line fragment\n", label, width, (unsigned long)i, c);
            i++;
            continue;
        }
        NSString *piece = [string substringWithRange:range];
        if (NSMinY(rect) != lastY) {
            if (lastY >= 0 && NSMinY(rect) < lastY) {
                FAIL("FAIL %s width %g: line at y %g comes after one at y %g\n", label, width, NSMinY(rect), lastY);
            } else if (lastY >= 0 && NSMinY(rect) > lastBottom + 0.5) {
                FAIL("FAIL %s width %g: gap of %g above glyph %lu '%s'\n", label, width, NSMinY(rect) - lastBottom,
                       (unsigned long)range.location, [piece UTF8String]);
            }
            lines++;
            if (verbose) printf("\n%4g: ", NSMinY(rect));
            lastY = NSMinY(rect);
            lastBottom = NSMaxY(rect);
            lastMaxX = 0;
        } else if (location.x + 0.5 < lastMaxX) {
            FAIL("FAIL %s width %g: fragment %lu+%lu at x %g overlaps the one before ending at %g\n", label, width,
                   (unsigned long)range.location, (unsigned long)range.length, location.x, lastMaxX);
        }
        if (NSMaxX(used) > width + 1) {
            FAIL("FAIL %s width %g: fragment %lu+%lu ends at %g past the container\n", label, width,
                   (unsigned long)range.location, (unsigned long)range.length, NSMaxX(used));
        }
        lastMaxX = MAX(lastMaxX, NSMaxX(used));
        if (verbose) printf("[%s]", [[piece stringByReplacingOccurrencesOfString:@"\n" withString:@"\\n"] UTF8String]);
        i = NSMaxRange(range);
    }
    if (verbose) printf("\n");
    [view release];
    if (bad) printf("%s width %g: %d failures\n", label, width, bad);
    failures += bad;
    return lines;
}

int main(int argc, char **argv) {
    NSAutoreleasePool *pool = [NSAutoreleasePool new];
    BOOL verbose = NO;
    NSAttributedString *file = nil;
    int runs = 0, only = -1;
    CGFloat from = 180, to = 720;

    [NSApplication sharedApplication];
    for (int a = 1; a < argc; a++) {
        if (!strcmp(argv[a], "-v")) { verbose = YES; continue; }
        if (!strcmp(argv[a], "-k") && a + 1 < argc) { only = atoi(argv[++a]); continue; }
        if (!strcmp(argv[a], "-w") && a + 1 < argc) { from = to = atof(argv[++a]); continue; }
        NSData *data = [NSData dataWithContentsOfFile:[NSString stringWithUTF8String:argv[a]]];
        file = data ? [[NSAttributedString alloc] initWithRTF:data documentAttributes:NULL] : nil;
        if (file == nil) { printf("FAIL cannot read %s\n", argv[a]); return 1; }
    }
    for (int k = 0; k < 4; k++) {
        NSAttributedString *text = sampleText(k & 1, (k & 2) != 0);
        if (only >= 0 && k != only) continue;
        const char *label = (const char *[]){"left", "justified", "left-mixed", "justified-mixed"}[k];

        for (CGFloat width = from; width <= to; width += 7, runs++)
            check(text, width, label, verbose && width == from && (only >= 0 || k == 3));
    }
    // the document information is not text, the title comes first
    NSAttributedString *rtf = [[NSAttributedString alloc] initWithRTF:[NSData dataWithBytes:kRTF length:sizeof(kRTF) - 1]
                                                   documentAttributes:NULL];
    if (![[rtf string] hasPrefix:@"LICENSE AGREEMENT"]) {
        printf("FAIL rtf: the text starts with \"%.40s\"\n", [[rtf string] UTF8String]);
        failures++;
    }
    if (only < 0)
        for (CGFloat width = from; width <= to; width += 7, runs++)
            check(rtf, width, "rtf", NO);
    if (file)
        for (CGFloat width = from; width <= to; width += 7, runs++)
            check(file, width, "file", verbose && width == from);
    printf("textwrap: %d layouts, %d failures\n", runs, failures);
    [pool release];
    return failures ? 1 : 0;
}
