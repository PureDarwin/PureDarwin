// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// imagefocus: NSImage initWithSize: plus lockFocus must draw into an offscreen bitmap in the image's own coordinate
// system. Each case fills the image, draws a two-colour source image, a corner marker and text, then checks the pixels
// read back through TIFFRepresentation, through drawing the image into a bitmap and through drawing it into a window.
// Covers lockFocus outside any drawing and inside a flipped and an unflipped view's drawRect:, lockFocusFlipped:,
// repeated and nested lockFocus. Prints every case with FAIL on a mismatch and a summary, exits 1 on a failure.
// Argument: a directory to save each result as PNG (default /tmp/imagefocus).
#import <AppKit/AppKit.h>

enum { W = 64, H = 48 };
static int fails, cases;
static NSString *outDir = @"/tmp/imagefocus";
static NSImage *source;

typedef struct { int r, g, b; } RGB;
static const RGB red = { 255, 0, 0 }, blue = { 0, 0, 255 }, green = { 0, 255, 0 }, black = { 0, 0, 0 }, yellow = { 255, 255, 0 };

// a 16x16 image, top half blue, bottom half green; bitmap row 0 is the top
static NSImage *makeSource(void) {
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:16 pixelsHigh:16
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:16 * 4 bitsPerPixel:32] autorelease];
    unsigned char *p = [rep bitmapData];
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 16; x++) {
            unsigned char *q = p + y * 64 + x * 4;
            q[0] = 0; q[1] = y < 8 ? 0 : 255; q[2] = y < 8 ? 255 : 0; q[3] = 255;
        }
    NSImage *img = [[NSImage alloc] initWithSize:NSMakeSize(16, 16)];
    [img addRepresentation:rep];
    return img;
}

// draws the test content in the focused image. y up unless flipped: the marker sits at the origin corner, the source
// at x 24..40 / y 4..20 measured from that corner, text at the right
static void drawContent(BOOL flipped) {
    [[NSColor colorWithDeviceRed:1 green:0 blue:0 alpha:1] setFill];
    NSRectFill(NSMakeRect(0, 0, W, H));
    [[NSColor colorWithDeviceRed:0 green:0 blue:0 alpha:1] setFill];
    NSRectFill(NSMakeRect(0, 0, 8, 8));
    [source drawInRect:NSMakeRect(24, 4, 16, 16) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1
        respectFlipped:YES hints:nil];
    NSDictionary *a = [NSDictionary dictionaryWithObjectsAndKeys:[NSFont boldSystemFontOfSize:20], NSFontAttributeName,
        [NSColor colorWithDeviceRed:1 green:1 blue:0 alpha:1], NSForegroundColorAttributeName, nil];
    [@"W" drawAtPoint:NSMakePoint(44, flipped ? 24 : 4) withAttributes:a];
}

static NSImage *paint(void) {
    NSImage *img = [[[NSImage alloc] initWithSize:NSMakeSize(W, H)] autorelease];
    [img lockFocus];
    drawContent(NO);
    [img unlockFocus];
    return img;
}

// pixels of a readback as RGBA, row 0 at the top, through CG so every rep format reads the same
static unsigned char *pixels;
static int pw, ph;
static void load(NSBitmapImageRep *r) {
    free(pixels);
    pw = (int)[r pixelsWide]; ph = (int)[r pixelsHigh];
    pixels = calloc((size_t)pw * ph, 4);
    CGColorSpaceRef cs = CGColorSpaceCreateDeviceRGB();
    CGContextRef c = CGBitmapContextCreate(pixels, pw, ph, 8, pw * 4, cs, kCGImageAlphaPremultipliedLast);
    CGContextDrawImage(c, CGRectMake(0, 0, pw, ph), [r CGImage]);
    CGContextRelease(c);
    CGColorSpaceRelease(cs);
}
static RGB px(int x, int topY) {
    unsigned char *q = pixels + ((size_t)topY * pw + x) * 4;
    RGB v = { q[0], q[1], q[2] };
    return v;
}
static BOOL near(RGB a, RGB b) { return abs(a.r - b.r) < 40 && abs(a.g - b.g) < 40 && abs(a.b - b.b) < 40; }

// checks a W x H readback, row 0 at the top. Image y up, so a y measured from the bottom is row H-1-y
static void check(NSString *name, NSBitmapImageRep *r, BOOL flipped) {
    char why[256] = "";
    cases++;
    if (r == nil || [r pixelsWide] < W || [r pixelsHigh] < H) {
        snprintf(why, sizeof why, "no readback (%ldx%ld)", (long)[r pixelsWide], (long)[r pixelsHigh]);
    } else {
        load(r);
        #define ROW(y) (flipped ? (y) : H - 1 - (y))
        struct { int x, y; RGB want; const char *what; } pts[] = {
            { 3, 3, black, "marker at the origin corner" },
            { 20, 44, red, "fill far edge" },
            { 12, 30, red, "fill middle" },
            { 32, flipped ? 8 : 16, blue, "source top half" },
            { 32, flipped ? 16 : 8, green, "source bottom half" },
        };
        for (unsigned i = 0; i < sizeof pts / sizeof pts[0] && !why[0]; i++) {
            RGB v = px(pts[i].x, ROW(pts[i].y));
            if (!near(v, pts[i].want))
                snprintf(why, sizeof why, "%s: (%d,%d) is %d,%d,%d want %d,%d,%d", pts[i].what, pts[i].x, pts[i].y,
                         v.r, v.g, v.b, pts[i].want.r, pts[i].want.g, pts[i].want.b);
        }
        if (!why[0]) {
            int ink = 0;
            for (int y = 0; y < H; y++) for (int x = 44; x < W; x++) if (near(px(x, y), yellow)) ink++;
            if (ink < 10) snprintf(why, sizeof why, "text: %d yellow pixels", ink);
        }
        NSData *png = [r representationUsingType:NSPNGFileType properties:[NSDictionary dictionary]];
        [png writeToFile:[outDir stringByAppendingPathComponent:[name stringByAppendingString:@".png"]] atomically:NO];
    }
    if (why[0]) fails++;
    printf("%-44s %s %s\n", [name UTF8String], why[0] ? "FAIL" : "ok", why);
    fflush(stdout);
}

static NSBitmapImageRep *viaTIFF(NSImage *img) {
    NSData *d = [img TIFFRepresentation];
    return d ? [NSBitmapImageRep imageRepWithData:d] : nil;
}
// the image drawn into a fresh bitmap: what drawing it anywhere gives
static NSBitmapImageRep *viaDraw(NSImage *img) {
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:W pixelsHigh:H
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:W * 4 bitsPerPixel:32] autorelease];
    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:[NSGraphicsContext graphicsContextWithBitmapImageRep:rep]];
    [img drawInRect:NSMakeRect(0, 0, W, H) fromRect:NSZeroRect operation:NSCompositeCopy fraction:1];
    [NSGraphicsContext restoreGraphicsState];
    return rep;
}
static void checkImage(NSString *name, NSImage *img, BOOL flipped) {
    check([name stringByAppendingString:@"-draw"], viaDraw(img), flipped);
    check([name stringByAppendingString:@"-tiff"], viaTIFF(img), flipped);
}

// a view that builds an image with lockFocus inside its drawRect:, as Finder did, then draws it at 10,10
@interface PaintView : NSView { BOOL _flipped; @public NSImage *made; int draws; }
@end
@implementation PaintView
- (id)initWithFrame:(NSRect)f flipped:(BOOL)fl { if ((self = [super initWithFrame:f])) _flipped = fl; return self; }
- (BOOL)isFlipped { return _flipped; }
- (void)drawRect:(NSRect)dirty {
    [[NSColor colorWithDeviceRed:1 green:1 blue:1 alpha:1] setFill];
    NSRectFill([self bounds]);
    [[NSColor colorWithDeviceRed:0 green:0 blue:1 alpha:1] setFill];
    NSRectFill(NSMakeRect(100, 10, 20, 20));
    // a fresh image each draw, so a cache of the window's content would show
    [made release];
    made = [paint() retain];
    draws++;
    [made drawInRect:NSMakeRect(10, 10, W, H) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1
        respectFlipped:YES hints:nil];
}
@end

// a rect of a view as its window's backing store holds it: the image of the window's context, upright, cut to the rect
static NSBitmapImageRep *windowShot(NSView *v, NSRect r) {
    NSWindow *w = [v window];
    CGImageRef all = CGBitmapContextCreateImage((CGContextRef)[[w graphicsContext] graphicsPort]);
    if (all == NULL) return nil;
    NSRect inWin = [v convertRect:r toView:nil];
    CGFloat fh = CGImageGetHeight(all);
    CGImageRef part = CGImageCreateWithImageInRect(all, CGRectMake(NSMinX(inWin), fh - NSMaxY(inWin), NSWidth(r), NSHeight(r)));
    CGImageRelease(all);
    if (part == NULL) return nil;
    NSBitmapImageRep *rep = [[[NSBitmapImageRep alloc] initWithCGImage:part] autorelease];
    CGImageRelease(part);
    return rep;
}

static void windowCase(BOOL flippedView) {
    NSString *name = flippedView ? @"in-drawRect-flipped-view" : @"in-drawRect-view";
    NSWindow *w = [[NSWindow alloc] initWithContentRect:NSMakeRect(100, 100, 200, 120)
        styleMask:NSWindowStyleMaskTitled backing:NSBackingStoreBuffered defer:NO];
    PaintView *v = [[[PaintView alloc] initWithFrame:NSMakeRect(0, 0, 200, 120) flipped:flippedView] autorelease];
    [w setContentView:v];
    [w orderFront:nil];
    [v display];
    [v display]; // a second draw must not pick up the first one's window content
    checkImage(name, v->made, NO);
    // the view itself: the image drawn at 10,10 must read back upright
    NSBitmapImageRep *shot = windowShot(v, NSMakeRect(10, 10, W, H));
    check([name stringByAppendingString:@"-onscreen"], shot, NO);
    // drawing in the view after the image was made must still land in the window, not the image
    RGB b = { 0, 0, 0 };
    NSBitmapImageRep *after = windowShot(v, NSMakeRect(100, 10, 20, 20));
    cases++;
    if (after) { load(after); b = px(10, 10); }
    if (!near(b, blue)) { fails++; printf("%-44s FAIL view content after lockFocus is %d,%d,%d want blue\n", [[name stringByAppendingString:@"-restore"] UTF8String], b.r, b.g, b.b); }
    else printf("%-44s ok\n", [[name stringByAppendingString:@"-restore"] UTF8String]);
    [w orderOut:nil];
}

int main(int argc, char **argv) {
    @autoreleasepool {
        if (argc > 1) outDir = [NSString stringWithUTF8String:argv[1]];
        [[NSFileManager defaultManager] createDirectoryAtPath:outDir withIntermediateDirectories:YES attributes:nil error:NULL];
        [NSApplication sharedApplication];
        source = makeSource();
        @try {

        checkImage(@"outside-drawing", paint(), NO);

        // lockFocusFlipped: the drawing runs top-down, the image is still upright
        if (![NSImage instancesRespondToSelector:@selector(lockFocusFlipped:)]) {
            cases++; fails++;
            printf("%-44s FAIL not implemented\n", "lockFocusFlipped");
        } else {
            NSImage *img = [[[NSImage alloc] initWithSize:NSMakeSize(W, H)] autorelease];
            [img lockFocusFlipped:YES];
            // the marker at the top left in flipped coordinates is the top left of the upright image
            drawContent(YES);
            [img unlockFocus];
            checkImage(@"lockFocusFlipped", img, YES);
        }

        // repeated: a second lockFocus draws over the first content, which stays where it was
        {
            NSImage *img = paint();
            [img lockFocus];
            [[NSColor colorWithDeviceRed:0 green:0 blue:0 alpha:1] setFill];
            NSRectFill(NSMakeRect(0, 0, 8, 8));
            [img unlockFocus];
            checkImage(@"repeated", img, NO);
        }

        // nested: an inner image painted while the outer one is focused, then drawn into it
        {
            NSImage *outer = [[[NSImage alloc] initWithSize:NSMakeSize(W, H)] autorelease];
            [outer lockFocus];
            [[NSColor colorWithDeviceRed:0 green:0 blue:0 alpha:1] setFill];
            NSRectFill(NSMakeRect(0, 0, W, H));
            NSImage *inner = paint();
            // still drawing into the outer image after the inner one unlocked
            [inner drawInRect:NSMakeRect(0, 0, W, H) fromRect:NSZeroRect operation:NSCompositeCopy fraction:1];
            [outer unlockFocus];
            checkImage(@"nested-inner", inner, NO);
            checkImage(@"nested-outer", outer, NO);
        }

        windowCase(NO);
        windowCase(YES);
        } @catch (NSException *e) {
            fails++;
            printf("exception after %d cases FAIL %s: %s\n", cases, [[e name] UTF8String], [[e reason] UTF8String]);
        }

        printf("%d/%d passed\n", cases - fails, cases);
        return fails ? 1 : 0;
    }
}
