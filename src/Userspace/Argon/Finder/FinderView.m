/*
 * FinderView.m - one Finder window's contents: sidebar, toolbar, icon grid and status bar.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import "FinderView.h"
#import <AppKit/NSInterfaceTheme.h>
#import "PDDesktopPicture.h"
#include <errno.h>
#include "pdai.h"
#include <limits.h>
#include <pwd.h>
#include <sys/mount.h>
#include <sys/stat.h>

// sizes from the demo's finder window
#define SIDE_W 180
#define TB_H 52
#define STATUS_H 24
#define GRID_PAD 14
#define CELL_MIN 92
#define COL_GAP 4
#define ROW_GAP 10
#define ICON 64
#define LABEL_H 18
#define ITEM_H (4 + ICON + 4 + LABEL_H + 4)
#define ROW_H 22
#define LINE_SCROLL 24
// the sidebar starts below the traffic lights, which sit over it
#define SIDE_TOP 56
// section headers and row icons start under the close button, AppKit puts it 20 in on a 52 high band
#define SIDE_INSET 20

enum { KindFolder, KindApp, KindFile };

@interface FinderEntry : NSObject {
@public
    NSString *name;
    NSString *full;
    NSString *icon;
    int kind;
    BOOL volume;
    BOOL alias;
}
@end

@implementation FinderEntry

- (void)dealloc
{
    [name release];
    [full release];
    [icon release];
    [super dealloc];
}

@end

static NSColor *fixed(int r, int g, int b)
{
    return [NSColor colorWithCalibratedRed:r / 255.0 green:g / 255.0 blue:b / 255.0 alpha:1];
}

// the light palette and its dark counterpart, after the demo's dark Finder
static const struct { unsigned light, dark; } palette[] = {
    { 0x1b1b1b, 0xe6e6e6 }, { 0x8a8a8a, 0x969696 }, { 0x777777, 0x9a9a9a }, { 0x555555, 0xc4c4c4 },
    { 0xc4c4c4, 0x555555 }, { 0xe8e6e6, 0x302e30 }, { 0xd6d6d6, 0x141414 }, { 0xf6f6f6, 0x2c2c2e },
    { 0xe2e2e2, 0x141414 }, { 0xc8c8c8, 0x555555 }, { 0xfafafa, 0x3a3a3c },
};

static BOOL darkNow(void)
{
    return [[NSAppearance currentDrawingAppearance] _isDark];
}

static NSColor *rgb(int r, int g, int b)
{
    unsigned light = (unsigned)(r << 16 | g << 8 | b);

    for (unsigned i = 0; i < sizeof(palette) / sizeof(palette[0]); i++) {
        if (palette[i].light != light)
            continue;
        unsigned dark = palette[i].dark;
        return [NSColor colorWithName:nil dynamicProvider:^NSColor *(NSAppearance *a) {
            unsigned v = [a _isDark] ? dark : light;
            return fixed(v >> 16, (v >> 8) & 0xff, v & 0xff);
        }];
    }
    return fixed(r, g, b);
}

// the file grid and status bar, the demo's #1f1f21
static NSColor *paper(void)
{
    return darkNow() ? fixed(0x1f, 0x1f, 0x21) : [NSColor whiteColor];
}

static NSFont *font(NSString *name, CGFloat size)
{
    NSFont *f = [NSFont fontWithName:name size:size];

    return f != nil ? f : [NSFont systemFontOfSize:size];
}

// the icon images, 128px for the grid and 32px for the sidebar, loaded once
// an absolute path is an app's own icon from its bundle
static NSImage *iconImage(NSString *name, BOOL small)
{
    static NSMutableDictionary *cache;
    NSString *key = small ? [name stringByAppendingString:@"-small"] : name;
    NSImage *image;

    // the theme's icon comes first, an app by its bundle identifier
    if ([name isAbsolutePath] && [name rangeOfString:@".app/"].location != NSNotFound) {
        NSString *app = [name substringToIndex:NSMaxRange([name rangeOfString:@".app/"]) - 1];

        if ((image = PDThemeIcon([[NSBundle bundleWithPath:app] bundleIdentifier]) ?: PDThemeIcon(@"application")) != nil)
            return image;
    }
    else if (![name isAbsolutePath] && (image = PDThemeIcon(name)) != nil)
        return image;
    if (cache == nil) {
        cache = [[NSMutableDictionary alloc] init];
        // a new theme may bring other icons, the cached ones go
        [[NSNotificationCenter defaultCenter] addObserverForName:NSInterfaceThemeDidChangeNotification object:nil queue:nil
                                                      usingBlock:^(NSNotification *note) { [cache removeAllObjects]; }];
    }
    image = [cache objectForKey:key];
    if (image == nil) {
        NSString *png = [name isAbsolutePath] ? name : [[NSBundle mainBundle] pathForResource:key ofType:@"png"];

        image = png != nil ? [[[NSImage alloc] initWithContentsOfFile:png] autorelease] : nil;
        if (image == nil)
            return nil;
        [cache setObject:image forKey:key];
    }
    return image;
}

// cuts a label to fit, ending it with an ellipsis
static NSString *fitted(NSString *text, NSDictionary *attrs, CGFloat width)
{
    NSUInteger n = [text length];

    if ([text sizeWithAttributes:attrs].width <= width)
        return text;
    while (n > 1) {
        NSString *cut = [[text substringToIndex:--n] stringByAppendingString:@"…"];

        if ([cut sizeWithAttributes:attrs].width <= width)
            return cut;
    }
    return @"…";
}

// an app's own icon: PD's AppIcon.png, else the CFBundleIconFile it names, an .icns on macOS
static NSString *appIconPath(NSString *app)
{
    NSString *png = [app stringByAppendingPathComponent:@"Contents/Resources/AppIcon.png"];
    NSDictionary *info;
    NSString *name, *res;

    if ([[NSFileManager defaultManager] fileExistsAtPath:png])
        return png;
    info = [NSDictionary dictionaryWithContentsOfFile:[app stringByAppendingPathComponent:@"Contents/Info.plist"]];
    name = [info objectForKey:@"CFBundleIconFile"];
    if (![name isKindOfClass:[NSString class]] || [name length] == 0)
        name = [info objectForKey:@"CFBundleIconName"];
    if (![name isKindOfClass:[NSString class]] || [name length] == 0)
        return png;
    res = [[app stringByAppendingPathComponent:@"Contents/Resources"] stringByAppendingPathComponent:name];
    if ([[res pathExtension] length] == 0)
        res = [res stringByAppendingPathExtension:@"icns"];
    return [[NSFileManager defaultManager] fileExistsAtPath:res] ? res : png;
}

static NSString *iconForPath(NSString *path)
{
    NSString *home = NSHomeDirectory();
    NSDictionary *named = @{
        home: @"user-home",
        [home stringByAppendingPathComponent:@"Desktop"]: @"user-desktop",
        [home stringByAppendingPathComponent:@"Documents"]: @"folder-documents",
        [home stringByAppendingPathComponent:@"Downloads"]: @"folder-download",
        [home stringByAppendingPathComponent:@"Music"]: @"folder-music",
        [home stringByAppendingPathComponent:@"Pictures"]: @"folder-pictures",
        [home stringByAppendingPathComponent:@"Movies"]: @"folder-videos",
    };
    NSString *icon = [named objectForKey:path];

    // volumes and the trash have icons only when a theme gives them
    if (icon == nil && ([path isEqualToString:@"/"] || [[path stringByDeletingLastPathComponent] isEqualToString:@"/Volumes"]))
        return @"volume";
    if (icon == nil && [[path lastPathComponent] isEqualToString:@".Trash"] && PDThemeIcon(@"trash") != nil)
        return @"trash";
    return icon != nil ? icon : @"folder";
}

NSString *FinderTrashPath(void)
{
    NSString *trash = [NSHomeDirectory() stringByAppendingPathComponent:@".Trash"];

    [[NSFileManager defaultManager] createDirectoryAtPath:trash withIntermediateDirectories:YES
                                               attributes:@{ NSFilePosixPermissions: @0700 } error:NULL];
    return trash;
}

void FinderShowError(NSWindow *window, NSString *message, NSError *error)
{
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];
    NSString *reason = [error localizedDescription];
    int code = [[error domain] isEqualToString:NSPOSIXErrorDomain] ? (int)[error code] : 0;

    // the errors people hit most get a plain sentence, anything else shows the system's reason
    if (code == EACCES || code == EPERM)
        reason = NSLocalizedString(@"You don’t have permission to do this.", @"");
    else if (code == ENOSPC)
        reason = NSLocalizedString(@"There isn’t enough space on the disk.", @"");
    else if (code == EEXIST)
        reason = NSLocalizedString(@"An item with that name already exists.", @"");
    else if (code == EROFS)
        reason = NSLocalizedString(@"The disk is read-only.", @"");
    [alert setAlertStyle:NSWarningAlertStyle];
    [alert setMessageText:message];
    [alert setInformativeText:reason ?: @""];
    [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
    FinderRunSheet(alert, window, nil);
}

// a dialog shown above a Finder window: PD's AppKit crashes in both its app-modal run
// (_hideMenuViewIfNeeded) and its sheets (sheetOrderFrontFromFrame:), so Finder draws its own
@interface FinderDialog : NSObject {
@public
    NSPanel *panel;
    void (^done)(NSInteger);
}
@end

static NSMutableSet *openDialogs;

@implementation FinderDialog

- (void)pressed:(NSButton *)sender
{
    void (^handler)(NSInteger) = [done retain];

    [[self retain] autorelease];
    [panel orderOut:nil];
    [openDialogs removeObject:self];
    if (handler != nil)
        handler(NSAlertFirstButtonReturn + [sender tag]);
    [handler release];
}

- (void)dealloc
{
    [panel release];
    [done release];
    [super dealloc];
}

@end

static NSTextField *label(NSString *text, NSFont *f, NSRect frame)
{
    NSTextField *field = [[[NSTextField alloc] initWithFrame:frame] autorelease];

    [field setStringValue:text ?: @""];
    [field setFont:f];
    [field setBezeled:NO];
    [field setBordered:NO];
    [field setEditable:NO];
    [field setSelectable:NO];
    [field setDrawsBackground:NO];
    [[field cell] setWraps:YES];
    return field;
}

// lines a text needs at this width, counting its own line breaks
static CGFloat textHeight(NSString *text, NSFont *f, CGFloat width)
{
    NSDictionary *attrs = @{ NSFontAttributeName: f };
    CGFloat lineH = ceil([@"Ag" sizeWithAttributes:attrs].height) + 2;
    NSUInteger lines = 0;

    for (NSString *line in [text componentsSeparatedByString:@"\n"])
        lines += MAX(1, (NSUInteger)ceil([line sizeWithAttributes:attrs].width / width));
    return [text length] ? lines * lineH : 0;
}

void FinderRunSheet(NSAlert *alert, NSWindow *window, void (^done)(NSInteger))
{
    const CGFloat W = 380, pad = 20, gap = 8, buttonH = 28;
    NSFont *title = [NSFont boldSystemFontOfSize:13], *body = [NSFont systemFontOfSize:11];
    NSString *message = [alert messageText], *info = [alert informativeText];
    NSView *accessory = [alert accessoryView];
    NSArray *buttons = [alert buttons];
    CGFloat textW = W - 2 * pad, titleH = textHeight(message, title, textW), infoH = textHeight(info, body, textW);
    CGFloat accH = accessory ? NSHeight([accessory frame]) + gap : 0;
    CGFloat H = pad + titleH + (infoH ? gap + infoH : 0) + (accH ? gap + accH : 0) + gap * 2 + buttonH + pad;
    FinderDialog *dialog = [[[FinderDialog alloc] init] autorelease];
    NSView *content;
    NSRect frame;
    CGFloat y = H - pad, x = W - pad;

    window = window ?: [NSApp keyWindow] ?: [NSApp mainWindow];
    if (openDialogs == nil)
        openDialogs = [[NSMutableSet alloc] init];
    // centred over the window's top, where a sheet would hang
    frame = NSMakeRect(0, 0, W, H);
    if (window != nil) {
        frame.origin.x = floor(NSMidX([window frame]) - W / 2);
        frame.origin.y = floor(NSMaxY([window frame]) - 60 - H);
    } else {
        NSRect screen = [[NSScreen mainScreen] visibleFrame];
        frame.origin = NSMakePoint(floor(NSMidX(screen) - W / 2), floor(NSMidY(screen)));
    }
    dialog->panel = [[NSPanel alloc] initWithContentRect:frame styleMask:NSTitledWindowMask
                                                 backing:NSBackingStoreBuffered defer:NO];
    [dialog->panel setTitle:@""];
    [dialog->panel setLevel:NSFloatingWindowLevel];
    [dialog->panel setReleasedWhenClosed:NO];
    dialog->done = [done copy];
    content = [dialog->panel contentView];

    y -= titleH;
    [content addSubview:label(message, title, NSMakeRect(pad, y, textW, titleH))];
    if (infoH) {
        y -= gap + infoH;
        [content addSubview:label(info, body, NSMakeRect(pad, y, textW, infoH))];
    }
    if (accessory) {
        y -= gap + NSHeight([accessory frame]);
        [accessory setFrame:NSMakeRect(pad, y, textW, NSHeight([accessory frame]))];
        [content addSubview:accessory];
        // Return in a text field answers with the default button
        if ([accessory isKindOfClass:[NSTextField class]]) {
            [(NSTextField *)accessory setTag:0];
            [(NSTextField *)accessory setTarget:dialog];
            [(NSTextField *)accessory setAction:@selector(pressed:)];
        }
    }
    // buttons right to left in the order they were added, the first is the default
    for (NSUInteger i = 0; i < [buttons count]; i++) {
        NSString *t = [[buttons objectAtIndex:i] title];
        CGFloat bw = MAX(80, ceil([t sizeWithAttributes:@{ NSFontAttributeName: body }].width) + 28);
        NSButton *b = [[[NSButton alloc] initWithFrame:NSMakeRect(x - bw, pad, bw, buttonH)] autorelease];

        [b setTitle:t];
        [b setBezelStyle:NSRoundedBezelStyle];
        [b setTag:(NSInteger)i];
        [b setTarget:dialog];
        [b setAction:@selector(pressed:)];
        if (i == 0)
            [b setKeyEquivalent:@"\r"];
        else if ([t isEqualToString:NSLocalizedString(@"Cancel", @"")])
            [b setKeyEquivalent:@"\e"];
        [content addSubview:b];
        x -= bw + gap;
    }
    [openDialogs addObject:dialog];
    [dialog->panel makeKeyAndOrderFront:nil];
    if (accessory)
        [dialog->panel makeFirstResponder:accessory];
}

// where trashed items came from, so Put Back knows where to return them
static NSString *putBackListPath(void)
{
    return [FinderTrashPath() stringByAppendingPathComponent:@".PutBack.plist"];
}

static NSMutableDictionary *readPutBackList(void)
{
    NSMutableDictionary *list = [NSMutableDictionary dictionaryWithContentsOfFile:putBackListPath()];

    return list ?: [NSMutableDictionary dictionary];
}

// "name", then "name 2", "name 3" in folder, the extension kept at the end
static NSString *freeName(NSString *folder, NSString *name, NSString *suffix)
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *ext = [name pathExtension], *base = [name stringByDeletingPathExtension];
    NSString *candidate;
    int n = 1;

    for (;;) {
        NSString *stem = base;

        if (suffix != nil)
            stem = n == 1 ? [NSString stringWithFormat:@"%@ %@", base, suffix] : [NSString stringWithFormat:@"%@ %@ %d", base, suffix, n];
        else if (n > 1)
            stem = [NSString stringWithFormat:@"%@ %d", base, n];
        candidate = [folder stringByAppendingPathComponent:[ext length] ? [stem stringByAppendingPathExtension:ext] : stem];
        if (![fm fileExistsAtPath:candidate])
            return candidate;
        n++;
    }
}

// one character per item, enabled or not, through every submenu
static NSString *menuState(NSMenu *menu)
{
    NSMutableString *state = [NSMutableString string];

    for (NSMenuItem *item in [menu itemArray]) {
        [state appendString:[item isEnabled] ? @"1" : @"0"];
        if ([item submenu] != nil)
            [state appendFormat:@"(%@)", menuState([item submenu])];
    }
    return state;
}

// the disks under /Volumes, a link back to / is the boot volume and is left out
static NSArray *currentVolumes(void)
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSMutableArray *list = [NSMutableArray array];

    for (NSString *n in [[fm contentsOfDirectoryAtPath:@"/Volumes" error:NULL] sortedArrayUsingSelector:@selector(caseInsensitiveCompare:)]) {
        NSString *full = [@"/Volumes" stringByAppendingPathComponent:n];
        BOOL dir = NO;

        if ([n hasPrefix:@"."] || ![fm fileExistsAtPath:full isDirectory:&dir] || !dir)
            continue;
        if ([[full stringByResolvingSymlinksInPath] isEqualToString:@"/"])
            continue;
        [list addObject:full];
    }
    return list;
}

// both on one file system, where a move is a rename
static BOOL sameVolume(NSString *a, NSString *b)
{
    struct stat sa, sb;

    return stat([a fileSystemRepresentation], &sa) == 0 && stat([b fileSystemRepresentation], &sb) == 0 && sa.st_dev == sb.st_dev;
}

static unsigned long long sizeOfPath(NSString *path);

// ---- /Applications belongs to root. What a user cannot do there, an administrator can allow: Finder asks
// (Authorization, the dialog pdauthd shows, no password in this process) and the root install helper does the
// copy or the removal, inside /Applications only. One session per job, so one dialog per job. ----

typedef struct {
    pdai_session *session;
    int cancelled;
} InstallJob;

static BOOL needsHelper(NSString *folder)
{
    return pdai_needs_helper([folder fileSystemRepresentation]) != 0;
}

static NSError *posixError(int err)
{
    return [NSError errorWithDomain:NSPOSIXErrorDomain code:err userInfo:nil];
}

static int jobOpen(InstallJob *job)
{
    int err;

    if (job->session != NULL)
        return 0;
    if (job->cancelled)
        return ECANCELED;
    err = pdai_open(&job->session);
    if (err == ECANCELED)
        job->cancelled = 1;
    return err;
}

static BOOL helperCopy(InstallJob *job, NSString *src, NSString *dest, NSError **error)
{
    int err = jobOpen(job);

    if (err == 0)
        err = pdai_copy(job->session, [src fileSystemRepresentation], [dest fileSystemRepresentation]);
    // a grant is good for a few minutes: when it ran out, ask again once
    if (err == EAUTH && job->session != NULL) {
        pdai_close(job->session);
        job->session = NULL;
        if ((err = jobOpen(job)) == 0)
            err = pdai_copy(job->session, [src fileSystemRepresentation], [dest fileSystemRepresentation]);
    }
    if (err != 0 && error != NULL)
        *error = posixError(err);
    return err == 0;
}

static BOOL helperRemove(InstallJob *job, NSString *path, NSError **error)
{
    int err = jobOpen(job);

    if (err == 0)
        err = pdai_remove(job->session, [path fileSystemRepresentation]);
    if (err == EAUTH && job->session != NULL) {
        pdai_close(job->session);
        job->session = NULL;
        if ((err = jobOpen(job)) == 0)
            err = pdai_remove(job->session, [path fileSystemRepresentation]);
    }
    if (err != 0 && error != NULL)
        *error = posixError(err);
    return err == 0;
}

static void jobClose(InstallJob *job)
{
    if (job->session != NULL)
        pdai_close(job->session);
    job->session = NULL;
}

// a small window with a bar while files copy in the background
@interface FinderProgress : NSObject {
@public
    NSPanel *panel;
    NSProgressIndicator *bar;
    NSTextField *detail;
    NSTimer *timer;
    NSArray *dests;
    unsigned long long total;
}
@end

static NSMutableSet *openProgress;

@implementation FinderProgress

static NSString *byteString(unsigned long long n)
{
    if (n < 1000 * 1000)
        return [NSString stringWithFormat:NSLocalizedString(@"%llu KB", @""), (n + 999) / 1000];
    if (n < 1000ULL * 1000 * 1000)
        return [NSString stringWithFormat:NSLocalizedString(@"%.1f MB", @""), n / 1e6];
    return [NSString stringWithFormat:NSLocalizedString(@"%.2f GB", @""), n / 1e9];
}

- (void)tick:(NSTimer *)t
{
    unsigned long long done = 0;

    if (total == 0)
        return;
    for (NSString *d in dests)
        done += sizeOfPath(d);
    done = MIN(done, total);
    [bar setIndeterminate:NO];
    [bar setDoubleValue:100.0 * done / total];
    [detail setStringValue:[NSString stringWithFormat:NSLocalizedString(@"%@ of %@", @""), byteString(done), byteString(total)]];
}

- (void)finish
{
    [timer invalidate];
    timer = nil;
    [panel orderOut:nil];
    [openProgress removeObject:self];
}

- (void)dealloc
{
    [panel release];
    [dests release];
    [super dealloc];
}

@end

static FinderProgress *showProgress(NSWindow *window, NSString *message, NSArray *dests)
{
    const CGFloat W = 380, H = 96;
    FinderProgress *p = [[[FinderProgress alloc] init] autorelease];
    NSRect frame = NSMakeRect(0, 0, W, H);
    NSView *content;

    if (openProgress == nil)
        openProgress = [[NSMutableSet alloc] init];
    if (window != nil)
        frame.origin = NSMakePoint(floor(NSMidX([window frame]) - W / 2), floor(NSMaxY([window frame]) - 60 - H));
    p->panel = [[NSPanel alloc] initWithContentRect:frame styleMask:NSTitledWindowMask backing:NSBackingStoreBuffered defer:NO];
    [p->panel setTitle:NSLocalizedString(@"Copy", @"")];
    [p->panel setLevel:NSFloatingWindowLevel];
    [p->panel setReleasedWhenClosed:NO];
    content = [p->panel contentView];
    [content addSubview:label(message, [NSFont systemFontOfSize:12], NSMakeRect(20, H - 34, W - 40, 18))];
    p->bar = [[[NSProgressIndicator alloc] initWithFrame:NSMakeRect(20, H - 58, W - 40, 16)] autorelease];
    [p->bar setStyle:NSProgressIndicatorBarStyle];
    [p->bar setIndeterminate:YES];
    [p->bar setMinValue:0];
    [p->bar setMaxValue:100];
    [content addSubview:p->bar];
    p->detail = label(NSLocalizedString(@"Preparing…", @""), [NSFont systemFontOfSize:11], NSMakeRect(20, 12, W - 40, 16));
    [content addSubview:p->detail];
    p->dests = [dests copy];
    p->timer = [NSTimer scheduledTimerWithTimeInterval:0.5 target:p selector:@selector(tick:) userInfo:nil repeats:YES];
    [openProgress addObject:p];
    [p->panel orderFront:nil];
    return p;
}

// an eject arrow over a bar, like the sidebar's eject buttons
static void drawEject(NSRect r, NSColor *color)
{
    NSBezierPath *tri = [NSBezierPath bezierPath];
    CGFloat cx = NSMidX(r), top = NSMinY(r) + 3;

    [color setFill];
    [tri moveToPoint:NSMakePoint(cx, top)];
    [tri lineToPoint:NSMakePoint(cx + 5, top + 6)];
    [tri lineToPoint:NSMakePoint(cx - 5, top + 6)];
    [tri closePath];
    [tri fill];
    NSRectFill(NSMakeRect(cx - 5, top + 8, 10, 2));
}

// the curved arrow in the corner of an alias's icon
static void drawAliasBadge(NSRect icon, BOOL flipped)
{
    NSRect r = NSMakeRect(NSMinX(icon) + 2, flipped ? NSMaxY(icon) - 20 : NSMinY(icon) + 2, 18, 18);
    NSBezierPath *p = [NSBezierPath bezierPath];
    CGFloat d = flipped ? -1 : 1, x = NSMinX(r), y = flipped ? NSMaxY(r) : NSMinY(r);

    [[NSColor whiteColor] setFill];
    [[NSBezierPath bezierPathWithRoundedRect:r xRadius:3 yRadius:3] fill];
    [[NSColor colorWithCalibratedWhite:0.55 alpha:1] setStroke];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(r, 0.5, 0.5) xRadius:3 yRadius:3] stroke];
    [p moveToPoint:NSMakePoint(x + 4, y + d * 4)];
    [p curveToPoint:NSMakePoint(x + 12, y + d * 12) controlPoint1:NSMakePoint(x + 4, y + d * 10) controlPoint2:NSMakePoint(x + 8, y + d * 12)];
    [p setLineWidth:2];
    [[NSColor blackColor] setStroke];
    [p stroke];
    p = [NSBezierPath bezierPath];
    [p moveToPoint:NSMakePoint(x + 10, y + d * 15)];
    [p lineToPoint:NSMakePoint(x + 15, y + d * 12)];
    [p lineToPoint:NSMakePoint(x + 10, y + d * 9)];
    [p closePath];
    [[NSColor blackColor] setFill];
    [p fill];
}

@interface NSApplication (FinderMenuBar)
- (oneway void)requestMenuUpdateForWindow:(NSNumber *)windowId;
@end

@implementation FinderView

- (void)scheduleMenuUpdate
{
    static BOOL pending;

    if (pending)
        return;
    pending = YES;
    dispatch_async(dispatch_get_main_queue(), ^{
        static NSString *published;
        NSString *state;

        pending = NO;
        [[NSApp mainMenu] update];
        state = menuState([NSApp mainMenu]);
        if ([state isEqualToString:published] || ![NSApp respondsToSelector:@selector(requestMenuUpdateForWindow:)])
            return;
        [published release];
        published = [state retain];
        [NSApp requestMenuUpdateForWindow:nil];
    });
}

// every selection or folder change redraws, which is also when the File menu's state changes.
// PD's menu bar only takes enabled states at publish time, so revalidate and publish again
- (void)setNeedsDisplay:(BOOL)flag
{
    [super setNeedsDisplay:flag];
    if (flag)
        [self scheduleMenuUpdate];
}

- (instancetype)initWithFrame:(NSRect)frame path:(NSString *)path delegate:(id<FinderViewDelegate>)delegate
{
    NSString *home = NSHomeDirectory();

    if ((self = [super initWithFrame:frame]) == nil)
        return nil;
    _delegate = delegate;
    _selection = [[NSMutableIndexSet alloc] init];
    _back = [[NSMutableArray alloc] init];
    _forward = [[NSMutableArray alloc] init];
    // a nil path marks a section heading
    _places = [@[
        @[ NSLocalizedString(@"Favorites", @"") ],
        @[ NSLocalizedString(@"Home", @""), home ],
        @[ NSLocalizedString(@"Desktop", @""), [home stringByAppendingPathComponent:@"Desktop"] ],
        @[ NSLocalizedString(@"Documents", @""), [home stringByAppendingPathComponent:@"Documents"] ],
        @[ NSLocalizedString(@"Downloads", @""), [home stringByAppendingPathComponent:@"Downloads"] ],
        @[ NSLocalizedString(@"Applications", @""), @"/Applications" ],
        @[ NSLocalizedString(@"Locations", @"") ],
        @[ @"PureDarwin", @"/" ],
    ] retain];
    _volumes = [currentVolumes() retain];
    [self setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
    [self registerForDraggedTypes:@[ NSFilenamesPboardType ]];
    [self showPath:path];
    return self;
}

- (void)dealloc
{
    [_path release];
    [_entries release];
    [_selection release];
    [_back release];
    [_forward release];
    [_places release];
    [_volumes release];
    [super dealloc];
}

- (BOOL)isFlipped
{
    return YES;
}

// disks come and go, the sidebar looks for them every two seconds while the window is up
- (void)viewDidMoveToWindow
{
    [super viewDidMoveToWindow];
    [_volumeTimer invalidate];
    _volumeTimer = nil;
    if ([self window] != nil)
        _volumeTimer = [NSTimer scheduledTimerWithTimeInterval:2 target:self selector:@selector(refreshVolumes) userInfo:nil repeats:YES];
}

- (void)refreshVolumes
{
    NSArray *now = currentVolumes();

    if ([now isEqualToArray:_volumes])
        return;
    [_volumes release];
    _volumes = [now retain];
    [self setNeedsDisplay:YES];
}

// the fixed places, then a row for each disk, which carries an eject button
- (NSArray *)sidebarPlaces
{
    NSMutableArray *all = [NSMutableArray arrayWithArray:_places];

    for (NSString *v in _volumes)
        [all addObject:@[ [v lastPathComponent], v, @YES ]];
    return all;
}

- (NSRect)ejectRectInRow:(NSRect)r
{
    return NSMakeRect(NSMaxX(r) - 22, NSMinY(r) + 3, 16, 16);
}

// the disk a path is on, nil for the boot volume
- (NSString *)volumeForPath:(NSString *)path
{
    for (NSString *v in _volumes) {
        if ([path isEqualToString:v] || [path hasPrefix:[v stringByAppendingString:@"/"]])
            return v;
    }
    return nil;
}

- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

- (NSString *)path
{
    return _path;
}

- (BOOL)sidebarHidden
{
    return _sidebarHidden;
}

// visible entries of a folder, folders and files mixed and sorted by name like Finder
- (NSArray *)entriesAtPath:(NSString *)path
{
    return [self entriesAtPath:path error:NULL];
}

- (NSArray *)entriesAtPath:(NSString *)path error:(NSError **)error
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSArray *names = [[fm contentsOfDirectoryAtPath:path error:error] sortedArrayUsingSelector:@selector(caseInsensitiveCompare:)];
    NSMutableArray *entries = [NSMutableArray array];
    BOOL hidden = FinderShowsHidden();

    if (names == nil)
        return nil;

    for (NSString *n in names) {
        FinderEntry *e;
        BOOL dir = NO;
        struct stat st;

        if (!hidden && [n hasPrefix:@"."])
            continue;
        e = [[[FinderEntry alloc] init] autorelease];
        e->name = [n retain];
        e->full = [[path stringByAppendingPathComponent:n] retain];
        [fm fileExistsAtPath:e->full isDirectory:&dir];
        e->alias = lstat([e->full fileSystemRepresentation], &st) == 0 && S_ISLNK(st.st_mode);
        if (dir && [[n pathExtension] isEqualToString:@"app"]) {
            e->kind = KindApp;
            [e->name release];
            e->name = [[n stringByDeletingPathExtension] retain];
            if ([e->name isEqualToString:@"Terminal"])
                e->icon = @"terminal";
            else if ([e->name isEqualToString:@"Finder"])
                e->icon = @"files";
            else
                e->icon = [appIconPath(e->full) retain];
        } else if (dir) {
            e->kind = KindFolder;
            e->icon = [iconForPath(e->full) retain];
        } else {
            e->kind = KindFile;
        }
        [entries addObject:e];
    }
    return entries;
}

- (void)showPath:(NSString *)path
{
    [_path release];
    _path = [path copy];
    [_entries release];
    _entries = [[self entriesAtPath:path] retain];
    [_selection removeAllIndexes];
    _scroll = 0;
    [self setNeedsDisplay:YES];
    [_delegate finderView:self didChangePath:_path];
}

- (void)goToPath:(NSString *)path
{
    BOOL dir = NO;

    NSError *error = nil;

    path = [path stringByStandardizingPath];
    if ([path isEqualToString:_path] || ![[NSFileManager defaultManager] fileExistsAtPath:path isDirectory:&dir] || !dir)
        return;
    // an unreadable folder reports the error
    if ([self entriesAtPath:path error:&error] == nil) {
        FinderShowError([self window], [NSString stringWithFormat:NSLocalizedString(@"The folder “%@” can’t be opened.", @""),
                                        [path lastPathComponent]], error);
        return;
    }
    if (_path != nil)
        [_back addObject:_path];
    [_forward removeAllObjects];
    [self showPath:path];
}

- (NSRect)sidebarRect
{
    return _sidebarHidden ? NSZeroRect : NSMakeRect(0, 0, SIDE_W, NSHeight([self bounds]));
}

- (CGFloat)mainX
{
    return _sidebarHidden ? 0 : SIDE_W + 1;
}

- (NSRect)gridRect
{
    NSRect b = [self bounds];
    CGFloat x = [self mainX];

    return NSMakeRect(x, TB_H + 1, NSWidth(b) - x, NSHeight(b) - TB_H - 1 - STATUS_H - 1);
}

- (NSRect)backButtonRect
{
    // with the sidebar hidden the toolbar starts after the lights, which end at 20 + 3 * 12 + 2 * 8, or at the edge
    // when a theme's own title bar has them
    CGFloat lights = ([[self window] styleMask] & NSFullSizeContentViewWindowMask) ? 76 : 0;

    return NSMakeRect(_sidebarHidden ? lights + 14 : [self mainX] + 12, (TB_H - 24) / 2, 26, 24);
}

- (NSRect)forwardButtonRect
{
    return NSOffsetRect([self backButtonRect], 26 + 6, 0);
}

- (NSInteger)columns
{
    CGFloat inner = NSWidth([self gridRect]) - 2 * GRID_PAD;

    return MAX(1, (NSInteger)floor((inner + COL_GAP) / (CELL_MIN + COL_GAP)));
}

// an item's cell in view coordinates, already moved by the scroll offset
- (NSRect)itemRect:(NSUInteger)i
{
    NSRect grid = [self gridRect];
    NSInteger cols = [self columns];
    CGFloat inner = NSWidth(grid) - 2 * GRID_PAD;
    CGFloat w = floor((inner - (cols - 1) * COL_GAP) / cols);

    return NSMakeRect(NSMinX(grid) + GRID_PAD + (i % cols) * (w + COL_GAP),
                      NSMinY(grid) + GRID_PAD + (i / cols) * (ITEM_H + ROW_GAP) - _scroll, w, ITEM_H);
}

- (CGFloat)contentHeight
{
    NSInteger rows = ([_entries count] + [self columns] - 1) / [self columns];

    return 2 * GRID_PAD + rows * ITEM_H + MAX(0, rows - 1) * ROW_GAP;
}

- (void)clampScroll
{
    CGFloat max = MAX(0, [self contentHeight] - NSHeight([self gridRect]));

    _scroll = MIN(MAX(_scroll, 0), max);
}

- (void)drawChevron:(NSRect)r left:(BOOL)left enabled:(BOOL)enabled
{
    NSBezierPath *p = [NSBezierPath bezierPath];
    CGFloat cx = NSMidX(r), cy = NSMidY(r), d = left ? 1 : -1;

    [p moveToPoint:NSMakePoint(cx + 2.5 * d, cy - 6)];
    [p lineToPoint:NSMakePoint(cx - 3.5 * d, cy)];
    [p lineToPoint:NSMakePoint(cx + 2.5 * d, cy + 6)];
    [p setLineWidth:1.8];
    [(enabled ? rgb(0x55, 0x55, 0x55) : rgb(0xc4, 0xc4, 0xc4)) setStroke];
    [p stroke];
}

- (void)drawSidebar
{
    NSRect side = [self sidebarRect];
    NSDictionary *head = @{ NSFontAttributeName: font(@"Inter-SemiBold", 11), NSForegroundColorAttributeName: rgb(0x8a, 0x8a, 0x8a) };
    NSDictionary *row = @{ NSFontAttributeName: font(@"Inter-Regular", 13), NSForegroundColorAttributeName: rgb(0x1b, 0x1b, 0x1b) };
    CGFloat y = SIDE_TOP - 10;

    [rgb(0xe8, 0xe6, 0xe6) setFill];
    NSRectFill(side);
    [rgb(0xd6, 0xd6, 0xd6) setFill];
    NSRectFill(NSMakeRect(NSMaxX(side), 0, 1, NSHeight(side)));

    for (NSArray *place in [self sidebarPlaces]) {
        if ([place count] == 1) {
            y += 10;
            [place[0] drawAtPoint:NSMakePoint(SIDE_INSET, y) withAttributes:head];
            y += 14 + 4;
            continue;
        }
        NSRect r = NSMakeRect(SIDE_INSET - 8, y, SIDE_W - 2 * (SIDE_INSET - 8), ROW_H);

        if ([place[1] isEqualToString:_path] && PDThemeDrawPart(@"sidebarSelection", nil, r, [self isFlipped], darkNow()))
            ;
        else if ([place[1] isEqualToString:_path]) {
            [[NSColor colorWithCalibratedWhite:darkNow() ? 1 : 0 alpha:0.1] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:r xRadius:6 yRadius:6] fill];
        }
        [iconImage(iconForPath(place[1]), YES) drawInRect:NSMakeRect(NSMinX(r) + 8, NSMinY(r) + 3, 16, 16)
                                                 fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        [fitted(place[0], row, NSWidth(r) - 8 - 16 - 7 - ([place count] > 2 ? 24 : 4))
            drawAtPoint:NSMakePoint(NSMinX(r) + 8 + 16 + 7, NSMinY(r) + 3) withAttributes:row];
        if ([place count] > 2)
            drawEject([self ejectRectInRow:r], rgb(0x77, 0x77, 0x77));
        y += ROW_H;
    }
}

- (void)drawToolbar
{
    NSRect b = [self bounds];
    CGFloat x = [self mainX];
    NSDictionary *title = @{ NSFontAttributeName: font(@"Inter-Bold", 14), NSForegroundColorAttributeName: rgb(0x1b, 0x1b, 0x1b) };
    NSString *name = [_path isEqualToString:@"/"] ? @"PureDarwin" : [self inTrash] ? NSLocalizedString(@"Trash", @"") : [_path lastPathComponent];
    NSSize size = [name sizeWithAttributes:title];
    CGFloat tx = NSMaxX([self forwardButtonRect]) + 4 + 6;

    // the demo's gradient from #f9f9f9 to #f1f1f1 a row at a time, flat #f6f6f6 while inactive
    // a theme's toolbar art stands in for the gradient
    BOOL themedBar = PDThemeDrawPart(@"finderToolbar", [[self window] isKeyWindow] ? nil : @"inactive",
                                     NSMakeRect(x, 0, NSWidth(b) - x, TB_H), [self isFlipped], darkNow());

    for (int row = 0; row < TB_H && !themedBar; row++) {
        if (![[self window] isKeyWindow]) {
            [rgb(0xf6, 0xf6, 0xf6) setFill];
            NSRectFill(NSMakeRect(x, 0, NSWidth(b) - x, TB_H));
            break;
        }
        [[NSColor colorWithCalibratedWhite:((darkNow() ? 0x33 : 0xf9) - (darkNow() ? 7.0 : 8.0) * row / (TB_H - 1)) / 255.0 alpha:1] setFill];
        NSRectFill(NSMakeRect(x, row, NSWidth(b) - x, 1));
    }
    [rgb(0xe2, 0xe2, 0xe2) setFill];
    NSRectFill(NSMakeRect(x, TB_H, NSWidth(b) - x, 1));

    [self drawChevron:[self backButtonRect] left:YES enabled:[_back count] > 0];
    [self drawChevron:[self forwardButtonRect] left:NO enabled:[_forward count] > 0];
    [fitted(name, title, NSWidth(b) - tx - 12) drawAtPoint:NSMakePoint(tx, floor((TB_H - size.height) / 2)) withAttributes:title];
}

// a plain page with a folded corner and the extension, like the demo's documents
- (void)drawDocument:(NSRect)r extension:(NSString *)ext
{
    NSImage *themed = PDThemeIcon([@"document-" stringByAppendingString:[ext lowercaseString]]) ?: PDThemeIcon(@"document");

    if (themed != nil) {
        [themed drawInRect:r fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        return;
    }
    NSRect page = NSMakeRect(NSMidX(r) - 24, NSMinY(r) + 4, 48, 56);
    NSDictionary *attrs = @{ NSFontAttributeName: font(@"SourceCodePro-Bold", 9), NSForegroundColorAttributeName: rgb(0x77, 0x77, 0x77) };
    NSSize size;

    ext = [[ext uppercaseString] length] > 0 ? fitted([ext uppercaseString], attrs, 40) : @"";
    size = [ext sizeWithAttributes:attrs];
    [rgb(0xc8, 0xc8, 0xc8) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:page xRadius:2 yRadius:2] fill];
    [rgb(0xfa, 0xfa, 0xfa) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(page, 1, 1) xRadius:1.5 yRadius:1.5] fill];
    [ext drawAtPoint:NSMakePoint(floor(NSMidX(page) - size.width / 2), NSMaxY(page) - 8 - size.height) withAttributes:attrs];
}

- (void)drawGrid
{
    NSRect grid = [self gridRect];
    NSDictionary *label = @{ NSFontAttributeName: font(@"Inter-Regular", 12), NSForegroundColorAttributeName: rgb(0x1b, 0x1b, 0x1b) };
    NSDictionary *picked = @{ NSFontAttributeName: font(@"Inter-Regular", 12), NSForegroundColorAttributeName: [NSColor whiteColor] };
    NSUInteger i;

    [paper() setFill];
    NSRectFill(grid);
    [NSGraphicsContext saveGraphicsState];
    [NSBezierPath clipRect:grid];
    for (i = 0; i < [_entries count]; i++) {
        FinderEntry *e = [_entries objectAtIndex:i];
        NSRect cell = [self itemRect:i];
        NSRect iconRect = NSMakeRect(floor(NSMidX(cell) - ICON / 2), NSMinY(cell) + 4, ICON, ICON);
        BOOL sel = [_selection containsIndex:i];
        NSDictionary *attrs = sel ? picked : label;
        NSString *text;
        NSSize size;
        NSRect pill;

        if (NSMaxY(cell) < NSMinY(grid) || NSMinY(cell) > NSMaxY(grid))
            continue;
        if (sel && PDThemeDrawPart(@"finderIconSelection", nil, NSInsetRect(iconRect, -4, -4), [self isFlipped], darkNow()))
            ;
        else if (sel) {
            [[NSColor colorWithCalibratedWhite:darkNow() ? 1 : 0 alpha:0.08] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(iconRect, -4, -4) xRadius:6 yRadius:6] fill];
        }
        if (e->kind == KindFile)
            [self drawDocument:iconRect extension:[e->name pathExtension]];
        else
            [iconImage(e->icon, NO) drawInRect:iconRect fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        if (e->alias)
            drawAliasBadge(iconRect, YES);

        text = fitted(e->name, attrs, NSWidth(cell) - 10);
        size = [text sizeWithAttributes:attrs];
        pill = NSMakeRect(floor(NSMidX(cell) - size.width / 2) - 5, NSMaxY(iconRect) + 4, ceil(size.width) + 10, LABEL_H);
        if (sel && PDThemeDrawPart(@"finderLabelSelection", nil, pill, [self isFlipped], darkNow()))
            ;
        else if (sel) {
            [[NSColor controlAccentColor] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:pill xRadius:4 yRadius:4] fill];
        }
        [text drawAtPoint:NSMakePoint(NSMinX(pill) + 5, NSMinY(pill) + floor((LABEL_H - size.height) / 2)) withAttributes:attrs];
    }

    // a thin overlay scroller while the folder is taller than the window
    if ([self contentHeight] > NSHeight(grid)) {
        CGFloat h = MAX(24, NSHeight(grid) * NSHeight(grid) / [self contentHeight]);
        CGFloat y = NSMinY(grid) + (NSHeight(grid) - h) * _scroll / ([self contentHeight] - NSHeight(grid));

        [[NSColor colorWithCalibratedWhite:0 alpha:0.28] setFill];
        [[NSBezierPath bezierPathWithRoundedRect:NSMakeRect(NSMaxX(grid) - 8, y + 2, 5, h - 4) xRadius:2.5 yRadius:2.5] fill];
    }
    [NSGraphicsContext restoreGraphicsState];
}

- (void)drawStatus
{
    NSRect b = [self bounds];
    CGFloat x = [self mainX];
    NSDictionary *attrs = @{ NSFontAttributeName: font(@"Inter-Regular", 11), NSForegroundColorAttributeName: rgb(0x77, 0x77, 0x77) };
    NSUInteger n = [_entries count];
    NSString *text = [NSString stringWithFormat:n == 1 ? NSLocalizedString(@"%lu item", @"") : NSLocalizedString(@"%lu items", @""), (unsigned long)n];
    NSSize size = [text sizeWithAttributes:attrs];
    CGFloat top = NSHeight(b) - STATUS_H;

    [paper() setFill];
    NSRectFill(NSMakeRect(x, top - 1, NSWidth(b) - x, STATUS_H + 1));
    [rgb(0xe2, 0xe2, 0xe2) setFill];
    NSRectFill(NSMakeRect(x, top - 1, NSWidth(b) - x, 1));
    [text drawAtPoint:NSMakePoint(floor(x + (NSWidth(b) - x - size.width) / 2), top + floor((STATUS_H - size.height) / 2))
       withAttributes:attrs];
}

- (void)drawRect:(NSRect)dirty
{
    // the content runs under the title bar, so it keeps to the frame's rounded corners
    [[NSBezierPath bezierPathWithRoundedRect:[self bounds] xRadius:8 yRadius:8] addClip];
    [self clampScroll];
    if (!_sidebarHidden)
        [self drawSidebar];
    [self drawToolbar];
    [self drawGrid];
    [self drawStatus];
}

- (NSInteger)itemAtPoint:(NSPoint)p
{
    NSUInteger i;

    if (!NSPointInRect(p, [self gridRect]))
        return -1;
    for (i = 0; i < [_entries count]; i++) {
        if (NSPointInRect(p, NSInsetRect([self itemRect:i], 6, 0)))
            return i;
    }
    return -1;
}

// the sidebar row under p, with its rect
- (NSArray *)placeRowAtPoint:(NSPoint)p rect:(NSRect *)rect
{
    CGFloat y = SIDE_TOP - 10;

    if (_sidebarHidden || p.x < SIDE_INSET - 8 || p.x >= SIDE_W - (SIDE_INSET - 8))
        return nil;
    for (NSArray *place in [self sidebarPlaces]) {
        if ([place count] == 1) {
            y += 10 + 14 + 4;
            continue;
        }
        if (p.y >= y && p.y < y + ROW_H) {
            if (rect != NULL)
                *rect = NSMakeRect(SIDE_INSET - 8, y, SIDE_W - 2 * (SIDE_INSET - 8), ROW_H);
            return place;
        }
        y += ROW_H;
    }
    return nil;
}

- (NSString *)placeAtPoint:(NSPoint)p
{
    return [[self placeRowAtPoint:p rect:NULL] objectAtIndex:1];
}

- (void)openEntry:(FinderEntry *)e
{
    if (e->kind == KindFolder)
        [self goToPath:e->full];
    else if (e->kind == KindApp)
        [_delegate finderView:self openApplication:e->full];
    else if (![[NSWorkspace sharedWorkspace] openFile:e->full])
        NSBeep();
}

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    NSRect row;
    NSArray *place = [self placeRowAtPoint:p rect:&row];
    NSInteger i;

    _mayDrag = NO;
    if (place != nil) {
        if ([place count] > 2 && NSPointInRect(p, NSInsetRect([self ejectRectInRow:row], -3, -3)))
            [self ejectVolume:place[1]];
        else
            [self goToPath:place[1]];
        return;
    }
    if (NSPointInRect(p, [self backButtonRect])) {
        [self goBack:nil];
        return;
    }
    if (NSPointInRect(p, [self forwardButtonRect])) {
        [self goForward:nil];
        return;
    }
    // the toolbar and the sidebar's top stand in for the title bar
    if (p.y < TB_H || (!_sidebarHidden && p.x < SIDE_W && p.y < SIDE_TOP)) {
        [[self window] performWindowDragWithEvent:event];
        return;
    }
    if (!NSPointInRect(p, [self gridRect]))
        return;

    i = [self itemAtPoint:p];
    // command toggles one item, shift extends from the first selected, a plain click picks one
    if (([event modifierFlags] & NSCommandKeyMask) && i >= 0) {
        if ([_selection containsIndex:i])
            [_selection removeIndex:i];
        else
            [_selection addIndex:i];
    } else if (([event modifierFlags] & NSShiftKeyMask) && i >= 0 && [_selection count] > 0) {
        NSUInteger from = MIN((NSUInteger)i, [_selection firstIndex]), to = MAX((NSUInteger)i, [_selection lastIndex]);

        [_selection addIndexesInRange:NSMakeRange(from, to - from + 1)];
    } else {
        [_selection removeAllIndexes];
        if (i >= 0)
            [_selection addIndex:i];
    }
    [self setNeedsDisplay:YES];
    if (i >= 0 && [event clickCount] == 2) {
        [self openEntry:[_entries objectAtIndex:i]];
    } else if (i >= 0 && [_selection containsIndex:i]) {
        _mayDrag = YES;
        _dragStart = p;
    }
}

- (void)mouseDragged:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (!_mayDrag || (fabs(p.x - _dragStart.x) < 4 && fabs(p.y - _dragStart.y) < 4))
        return;

    _mayDrag = NO;
    NSArray *paths = [self selectedPaths];
    if ([paths count] == 0)
        return;

    NSPasteboard *pb = [NSPasteboard pasteboardWithName:NSDragPboard];
    [pb declareTypes:@[ NSFilenamesPboardType ] owner:nil];
    [pb setPropertyList:paths forType:NSFilenamesPboardType];
    NSImage *image = [[[NSWorkspace sharedWorkspace] iconForFile:[paths firstObject]] copy];
    [image setSize:NSMakeSize(ICON, ICON)];
    [self dragImage:image at:NSMakePoint(p.x - ICON / 2, p.y + ICON / 2) offset:NSZeroSize
              event:event pasteboard:pb source:self slideBack:YES];
    [image release];
}

- (void)mouseUp:(NSEvent *)event
{
    _mayDrag = NO;
}

// inside Finder the drop decides between copy and move, other apps get a copy
- (NSDragOperation)draggingSourceOperationMaskForLocal:(BOOL)local
{
    return local ? NSDragOperationCopy | NSDragOperationMove | NSDragOperationGeneric | NSDragOperationLink : NSDragOperationCopy;
}

- (void)scrollWheel:(NSEvent *)event
{
    // deltaY counts lines and is positive when scrolling up
    _scroll -= [event deltaY] * LINE_SCROLL;
    [self clampScroll];
    [self setNeedsDisplay:YES];
}

- (void)resizeWithOldSuperviewSize:(NSSize)old
{
    [super resizeWithOldSuperviewSize:old];
    [self clampScroll];
}

- (IBAction)goBack:(id)sender
{
    if ([_back count] == 0)
        return;
    [_forward addObject:_path];
    NSString *path = [[[_back lastObject] retain] autorelease];
    [_back removeLastObject];
    [self showPath:path];
}

- (IBAction)goForward:(id)sender
{
    if ([_forward count] == 0)
        return;
    [_back addObject:_path];
    NSString *path = [[[_forward lastObject] retain] autorelease];
    [_forward removeLastObject];
    [self showPath:path];
}

- (IBAction)goEnclosingFolder:(id)sender
{
    if (![_path isEqualToString:@"/"])
        [self goToPath:[_path stringByDeletingLastPathComponent]];
}

// Go menu items carry their folder as the represented object
- (IBAction)goToPlace:(id)sender
{
    [self goToPath:[sender representedObject]];
}

- (IBAction)openSelection:(id)sender
{
    NSUInteger i = [_selection firstIndex];

    if (i != NSNotFound)
        [self openEntry:[_entries objectAtIndex:i]];
}

- (IBAction)selectAll:(id)sender
{
    [_selection addIndexesInRange:NSMakeRange(0, [_entries count])];
    [self setNeedsDisplay:YES];
}

// "untitled folder", then "untitled folder 2" and on, selected once made
- (IBAction)newFolder:(id)sender
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSString *name = NSLocalizedString(@"untitled folder", @"");
    NSString *full = [_path stringByAppendingPathComponent:name];
    NSUInteger i;
    int n = 2;

    while ([fm fileExistsAtPath:full])
        full = [_path stringByAppendingPathComponent:[NSString stringWithFormat:@"%@ %d", name, n++]];
    if (![fm createDirectoryAtPath:full withIntermediateDirectories:NO attributes:nil error:NULL]) {
        NSBeep();
        return;
    }
    [_entries release];
    _entries = [[self entriesAtPath:_path] retain];
    [_selection removeAllIndexes];
    for (i = 0; i < [_entries count]; i++) {
        if ([((FinderEntry *)[_entries objectAtIndex:i])->full isEqualToString:full])
            [_selection addIndex:i];
    }
    [self setNeedsDisplay:YES];
}

// Return renames the selected item, as in Finder
- (void)keyDown:(NSEvent *)event
{
    NSString *chars = [event charactersIgnoringModifiers];
    NSUInteger mods = [event modifierFlags] & (NSCommandKeyMask | NSAlternateKeyMask | NSShiftKeyMask);
    unichar c = [chars length] == 1 ? [chars characterAtIndex:0] : 0;

    // the Delete key sends 0x7f, which PD's menus don't match against the \b equivalents
    if ((c == 0x7f || c == '\b') && mods == NSCommandKeyMask && [_selection count] > 0)
        [self moveToTrash:nil];
    else if ((c == 0x7f || c == '\b') && mods == (NSCommandKeyMask | NSAlternateKeyMask) && [_selection count] > 0)
        [self deleteImmediately:nil];
    else if ((c == 0x7f || c == '\b') && mods == (NSCommandKeyMask | NSShiftKeyMask))
        [NSApp sendAction:@selector(emptyTrash:) to:nil from:self];
    else if ([chars length] == 1 && ([chars characterAtIndex:0] == '\r' || [chars characterAtIndex:0] == 3) &&
        ([event modifierFlags] & NSCommandKeyMask) == 0 && [_selection count] == 1)
        [self renameSelection:nil];
    else
        [super keyDown:event];
}

- (NSArray *)selectedPaths
{
    NSMutableArray *paths = [NSMutableArray array];

    [_selection enumerateIndexesUsingBlock:^(NSUInteger i, BOOL *stop) {
        [paths addObject:((FinderEntry *)[_entries objectAtIndex:i])->full];
    }];
    return paths;
}

// rereads the folder after a change, keeping the given items selected
- (void)reloadSelecting:(NSArray *)paths
{
    NSError *error = nil;
    NSArray *entries = [self entriesAtPath:_path error:&error];
    NSUInteger i;

    // the folder itself went away or became unreadable, step out to the nearest one that works
    if (entries == nil) {
        NSString *up = _path;

        while (![up isEqualToString:@"/"] && (entries = [self entriesAtPath:(up = [up stringByDeletingLastPathComponent]) error:NULL]) == nil)
            ;
        [_path release];
        _path = [up copy];
        [_delegate finderView:self didChangePath:_path];
    }
    [_entries release];
    _entries = [entries ?: @[] retain];
    [_selection removeAllIndexes];
    for (i = 0; i < [_entries count]; i++) {
        if ([paths containsObject:((FinderEntry *)[_entries objectAtIndex:i])->full])
            [_selection addIndex:i];
    }
    [self setNeedsDisplay:YES];
}

- (void)reload
{
    [self reloadSelecting:[self selectedPaths]];
}

- (BOOL)inTrash
{
    return [[_path stringByStandardizingPath] isEqualToString:[FinderTrashPath() stringByStandardizingPath]];
}

- (IBAction)moveToTrash:(id)sender
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSMutableDictionary *putBack = readPutBackList();
    NSString *trash = FinderTrashPath();

    // already in the Trash, or in a folder only an administrator may change (/Applications): the Trash is
    // out of reach there, the way further is deleting for good, after the confirmation and the password
    if ([self inTrash] || needsHelper(_path)) {
        [self deleteImmediately:sender];
        return;
    }
    for (NSString *path in [self selectedPaths]) {
        NSString *dest = freeName(trash, [path lastPathComponent], nil);
        NSError *error = nil;

        if (![fm moveItemAtPath:path toPath:dest error:&error]) {
            FinderShowError([self window], [NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be moved to the Trash.", @""),
                                            [path lastPathComponent]], error);
            break;
        }
        [putBack setObject:path forKey:[dest lastPathComponent]];
    }
    [putBack writeToFile:putBackListPath() atomically:YES];
    [self reloadSelecting:@[]];
}

- (IBAction)putBack:(id)sender
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSMutableDictionary *putBack = readPutBackList();

    for (NSString *path in [self selectedPaths]) {
        NSString *origin = [putBack objectForKey:[path lastPathComponent]];
        NSError *error = nil;

        if (origin == nil)
            continue;
        // the original place may have a new item of the same name by now
        if ([fm fileExistsAtPath:origin])
            origin = freeName([origin stringByDeletingLastPathComponent], [origin lastPathComponent], nil);
        if (![fm moveItemAtPath:path toPath:origin error:&error]) {
            FinderShowError([self window], [NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be put back.", @""),
                                            [path lastPathComponent]], error);
            break;
        }
        [putBack removeObjectForKey:[path lastPathComponent]];
    }
    [putBack writeToFile:putBackListPath() atomically:YES];
    [self reloadSelecting:@[]];
}

- (IBAction)deleteImmediately:(id)sender
{
    NSArray *paths = [self selectedPaths];
    NSAlert *alert;
    NSMutableDictionary *putBack = readPutBackList();

    if ([paths count] == 0)
        return;
    alert = [[[NSAlert alloc] init] autorelease];
    [alert setAlertStyle:NSWarningAlertStyle];
    [alert setMessageText:[paths count] == 1
        ? [NSString stringWithFormat:NSLocalizedString(@"Are you sure you want to delete “%@”?", @""), [paths[0] lastPathComponent]]
        : [NSString stringWithFormat:NSLocalizedString(@"Are you sure you want to delete these %lu items?", @""), (unsigned long)[paths count]]];
    [alert setInformativeText:NSLocalizedString(@"This item will be deleted immediately. You can’t undo this action.", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Delete", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    FinderRunSheet(alert, [self window], ^(NSInteger code) {
        NSString *failed = nil;
        NSError *error = nil;

        if (code != NSAlertFirstButtonReturn)
            return;
        InstallJob job = { NULL, 0 };

        for (NSString *path in paths) {
            BOOL removed = needsHelper([path stringByDeletingLastPathComponent])
                ? helperRemove(&job, path, &error)
                : [[NSFileManager defaultManager] removeItemAtPath:path error:&error];

            if (!removed) {
                // a cancelled password dialog is an answer, not an error
                if (!job.cancelled)
                    failed = path;
                break;
            }
            [putBack removeObjectForKey:[path lastPathComponent]];
        }
        jobClose(&job);
        if ([self inTrash])
            [putBack writeToFile:putBackListPath() atomically:YES];
        [self reloadSelecting:@[]];
        // the confirmation sheet is still closing, the error gets the window next turn
        if (failed != nil) {
            NSString *message = [NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be deleted.", @""), [failed lastPathComponent]];
            [error retain];
            dispatch_async(dispatch_get_main_queue(), ^{
                FinderShowError([self window], message, error);
                [error release];
            });
        }
    });
}

- (IBAction)renameSelection:(id)sender
{
    NSString *path = [[self selectedPaths] firstObject], *name, *dest;
    NSTextField *field;
    NSAlert *alert;
    NSError *error = nil;

    if (path == nil || [_selection count] != 1)
        return;
    field = [[[NSTextField alloc] initWithFrame:NSMakeRect(0, 0, 260, 22)] autorelease];
    // starts empty with the old name as placeholder, focusing a field holding text crashes
    // NSTextStorage_concrete, which lacks addAttributes:range:
    [[field cell] setPlaceholderString:[path lastPathComponent]];
    [field setFont:[NSFont systemFontOfSize:13]];
    alert = [[[NSAlert alloc] init] autorelease];
    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"Rename “%@”", @""), [path lastPathComponent]]];
    [alert setInformativeText:NSLocalizedString(@"Enter a new name.", @"")];
    [alert setAccessoryView:field];
    [alert addButtonWithTitle:NSLocalizedString(@"Rename", @"")];
    [alert addButtonWithTitle:NSLocalizedString(@"Cancel", @"")];
    FinderRunSheet(alert, [self window], ^(NSInteger code) {
        if (code != NSAlertFirstButtonReturn)
            return;
        // the result shows after the rename sheet has gone
        NSString *wanted = [[field stringValue] copy];
        dispatch_async(dispatch_get_main_queue(), ^{
            [self finishRename:path to:wanted];
            [wanted release];
        });
    });
}

- (void)finishRename:(NSString *)path to:(NSString *)wanted
{
    NSString *name = [wanted stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]], *dest;
    NSError *error = nil;

    if ([name length] == 0 || [name isEqualToString:[path lastPathComponent]])
        return;
    if ([name rangeOfString:@"/"].location != NSNotFound || [name isEqualToString:@"."] || [name isEqualToString:@".."] ||
        ([name hasPrefix:@"."] && !FinderShowsHidden())) {
        NSAlert *bad = [[[NSAlert alloc] init] autorelease];

        [bad setMessageText:[NSString stringWithFormat:NSLocalizedString(@"The name “%@” can’t be used.", @""), name]];
        [bad setInformativeText:NSLocalizedString(@"Names can’t contain “/” or start with a dot.", @"")];
        [bad addButtonWithTitle:NSLocalizedString(@"OK", @"")];
        FinderRunSheet(bad, [self window], nil);
        return;
    }
    dest = [[path stringByDeletingLastPathComponent] stringByAppendingPathComponent:name];
    if ([[NSFileManager defaultManager] fileExistsAtPath:dest]) {
        error = [NSError errorWithDomain:NSPOSIXErrorDomain code:EEXIST userInfo:nil];
    } else if ([[NSFileManager defaultManager] moveItemAtPath:path toPath:dest error:&error]) {
        [self reloadSelecting:@[ dest ]];
        return;
    }
    FinderShowError([self window], [NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be renamed.", @""),
                                    [path lastPathComponent]], error);
}

// copies paths into the current folder, a name already there gets a number, or "copy" for a duplicate
- (NSArray *)copyPaths:(NSArray *)paths into:(NSString *)folder suffix:(NSString *)suffix move:(BOOL)move
{
    NSFileManager *fm = [NSFileManager defaultManager];
    NSMutableArray *made = [NSMutableArray array];
    InstallJob job = { NULL, 0 };
    BOOL helper = needsHelper(folder);

    for (NSString *path in paths) {
        NSString *dest = [folder stringByAppendingPathComponent:[path lastPathComponent]];
        NSError *error = nil;
        BOOL ok;

        if (move && [[path stringByDeletingLastPathComponent] isEqualToString:folder])
            continue;
        // a folder can't go inside itself
        if ([[folder stringByAppendingString:@"/"] hasPrefix:[path stringByAppendingString:@"/"]]) {
            FinderShowError([self window], [NSString stringWithFormat:NSLocalizedString(@"“%@” can’t be copied into itself.", @""),
                                            [path lastPathComponent]], nil);
            break;
        }
        if (suffix != nil || [fm fileExistsAtPath:dest])
            dest = freeName(folder, [path lastPathComponent], suffix);
        if (helper)
            ok = helperCopy(&job, path, dest, &error) && (!move || [fm removeItemAtPath:path error:&error]);
        else
            ok = move ? [fm moveItemAtPath:path toPath:dest error:&error] : [fm copyItemAtPath:path toPath:dest error:&error];
        if (!ok && job.cancelled)
            break;
        if (!ok) {
            FinderShowError([self window], [NSString stringWithFormat:move ? NSLocalizedString(@"“%@” couldn’t be moved.", @"")
                                                                           : NSLocalizedString(@"“%@” couldn’t be copied.", @""),
                                            [path lastPathComponent]], error);
            // a half-written copy is worse than none
            if (!move && !helper)
                [fm removeItemAtPath:dest error:NULL];
            break;
        }
        [made addObject:dest];
    }
    jobClose(&job);
    return made;
}

// DMG installers use a directory symlink as their Applications drop target.
- (NSString *)dropFolder:(id<NSDraggingInfo>)info
{
    NSPoint point = [self convertPoint:[info draggingLocation] fromView:nil];
    NSString *folder = [self placeAtPoint:point];
    BOOL directory = NO;
    NSFileManager *fm = [NSFileManager defaultManager];
    NSArray *paths = [[info draggingPasteboard] propertyListForType:NSFilenamesPboardType];

    if (![paths isKindOfClass:[NSArray class]] || [paths count] == 0)
        return nil;
    if (folder == nil && NSPointInRect(point, [self gridRect])) {
        NSInteger index = [self itemAtPoint:point];
        if (index < 0) {
            folder = _path;
        } else {
            FinderEntry *entry = [_entries objectAtIndex:index];
            if (entry->kind == KindFolder)
                folder = entry->full;
        }
    }
    if (folder == nil || ![fm fileExistsAtPath:folder isDirectory:&directory] || !directory)
        return nil;
    folder = [folder stringByResolvingSymlinksInPath];
    for (id path in paths) {
        if (![path isKindOfClass:[NSString class]] || ![path isAbsolutePath])
            return nil;
        NSString *source = [path stringByResolvingSymlinksInPath];
        if ([[source stringByDeletingLastPathComponent] isEqualToString:folder] ||
            [[folder stringByAppendingString:@"/"] hasPrefix:[source stringByAppendingString:@"/"]])
            return nil;
    }
    return folder;
}

// Option copies and Command moves, with neither a drop on the same disk moves and onto another copies
- (NSDragOperation)dropOperation:(id<NSDraggingInfo>)info folder:(NSString *)folder
{
    NSDragOperation mask = [info draggingSourceOperationMask];
    BOOL canCopy = (mask & NSDragOperationCopy) != 0, canMove = (mask & (NSDragOperationMove | NSDragOperationGeneric)) != 0;

    if (folder != nil && !canCopy && !canMove && (mask & NSDragOperationLink))
        return NSDragOperationLink;
    if (folder == nil || (!canCopy && !canMove))
        return NSDragOperationNone;
    if (!canMove)
        return NSDragOperationCopy;
    if (!canCopy)
        return NSDragOperationMove;
    for (NSString *path in [[info draggingPasteboard] propertyListForType:NSFilenamesPboardType]) {
        if (!sameVolume([path stringByDeletingLastPathComponent], folder))
            return NSDragOperationCopy;
    }
    return NSDragOperationMove;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info
{
    return [self dropOperation:info folder:[self dropFolder:info]];
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)info
{
    return [self draggingEntered:info];
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)info
{
    NSString *folder = [self dropFolder:info];
    if (folder == nil)
        return NO;
    NSArray *paths = [[info draggingPasteboard] propertyListForType:NSFilenamesPboardType];
    NSDragOperation op = [self dropOperation:info folder:folder];
    BOOL move = op == NSDragOperationMove;

    // the drag loop is still running, the copy starts once it has finished
    dispatch_async(dispatch_get_main_queue(), ^{
        if (op == NSDragOperationLink)
            reloadWindowsShowing(folder, [self makeAliases:paths into:folder]);
        else
            [self transferPaths:paths into:folder move:move];
    });
    return YES;
}

// every Finder window showing folder reads it again, selecting what arrived
static void reloadWindowsShowing(NSString *folder, NSArray *made)
{
    for (NSWindow *w in [NSApp windows]) {
        FinderView *v = (FinderView *)[w contentView];

        if (![v isKindOfClass:[FinderView class]])
            continue;
        if ([[[v path] stringByResolvingSymlinksInPath] isEqualToString:[folder stringByResolvingSymlinksInPath]])
            [v reloadSelecting:made];
        else
            [v reload];
    }
}

// a move on one disk is a rename and happens now, copies and moves between disks run in the background
- (void)transferPaths:(NSArray *)paths into:(NSString *)folder move:(BOOL)move
{
    NSMutableArray *sources = [NSMutableArray array], *dests = [NSMutableArray array];
    NSFileManager *fm = [NSFileManager defaultManager];
    BOOL quick = move;
    NSString *message;
    FinderProgress *progress;

    for (NSString *path in paths) {
        NSString *dest = [folder stringByAppendingPathComponent:[path lastPathComponent]];

        if (move && [[path stringByDeletingLastPathComponent] isEqualToString:folder])
            continue;
        if ([[folder stringByAppendingString:@"/"] hasPrefix:[path stringByAppendingString:@"/"]]) {
            FinderShowError([self window], [NSString stringWithFormat:NSLocalizedString(@"“%@” can’t be copied into itself.", @""),
                                            [path lastPathComponent]], nil);
            return;
        }
        if ([fm fileExistsAtPath:dest] || [dests containsObject:dest])
            dest = freeName(folder, [path lastPathComponent], nil);
        if (move && !sameVolume([path stringByDeletingLastPathComponent], folder))
            quick = NO;
        // a move into /Applications is a copy by the helper, then the original goes
        [sources addObject:path];
        [dests addObject:dest];
    }
    if ([sources count] == 0)
        return;
    BOOL helper = needsHelper(folder);
    if (helper)
        quick = NO;
    if (quick) {
        reloadWindowsShowing(folder, [self copyPaths:sources into:folder suffix:nil move:YES]);
        return;
    }
    message = [sources count] == 1
        ? [NSString stringWithFormat:move ? NSLocalizedString(@"Moving “%@” to “%@”", @"") : NSLocalizedString(@"Copying “%@” to “%@”", @""),
                                     [sources[0] lastPathComponent], [folder lastPathComponent]]
        : [NSString stringWithFormat:move ? NSLocalizedString(@"Moving %lu items to “%@”", @"") : NSLocalizedString(@"Copying %lu items to “%@”", @""),
                                     (unsigned long)[sources count], [folder lastPathComponent]];
    // the helper builds in a hidden folder next to the final name, which is what the meter watches
    NSMutableArray *watched = [NSMutableArray array];
    for (NSString *d in dests) {
        char temp[PATH_MAX];

        pdai_temp_path([d fileSystemRepresentation], temp, sizeof(temp));
        [watched addObject:helper ? [NSString stringWithUTF8String:temp] : d];
    }
    progress = [showProgress([self window], message, watched) retain];
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        NSFileManager *own = [[NSFileManager alloc] init];
        NSMutableArray *made = [NSMutableArray array];
        unsigned long long total = 0;
        NSString *failed = nil;
        NSError *error = nil;
        InstallJob job = { NULL, 0 };

        for (NSString *src in sources)
            total += sizeOfPath(src);
        dispatch_async(dispatch_get_main_queue(), ^{
            progress->total = total;
        });
        for (NSUInteger i = 0; i < [sources count]; i++) {
            NSString *src = sources[i], *dest = dests[i];
            BOOL ok = helper ? helperCopy(&job, src, dest, &error) : [own copyItemAtPath:src toPath:dest error:&error];

            // a move between disks is a copy, then the original goes
            if (ok && move)
                ok = [own removeItemAtPath:src error:&error];
            if (!ok) {
                // a half-written copy is worse than none (the helper leaves nothing of its own)
                if (!move && !helper)
                    [own removeItemAtPath:dest error:NULL];
                // a cancelled password dialog is an answer, not an error
                if (!job.cancelled) {
                    failed = src;
                    [error retain];
                }
                break;
            }
            [made addObject:dest];
        }
        jobClose(&job);
        [own release];
        dispatch_async(dispatch_get_main_queue(), ^{
            [progress finish];
            [progress release];
            reloadWindowsShowing(folder, made);
            if (failed != nil) {
                FinderShowError([self window], [NSString stringWithFormat:move ? NSLocalizedString(@"“%@” couldn’t be moved.", @"")
                                                                               : NSLocalizedString(@"“%@” couldn’t be copied.", @""),
                                                [failed lastPathComponent]], error);
                [error release];
            }
        });
    });
}

// an alias is a symbolic link, named for the original, with "alias" added in the original's own folder
- (NSArray *)makeAliases:(NSArray *)paths into:(NSString *)folder
{
    NSMutableArray *made = [NSMutableArray array];

    for (NSString *path in paths) {
        BOOL here = [[[path stringByDeletingLastPathComponent] stringByResolvingSymlinksInPath] isEqualToString:[folder stringByResolvingSymlinksInPath]];
        NSString *name = [path lastPathComponent], *dest = [folder stringByAppendingPathComponent:name];
        int n = 1;

        // "name alias" keeps the extension inside, as Finder names them
        while (here || [[NSFileManager defaultManager] fileExistsAtPath:dest] ||
               [[NSFileManager defaultManager] destinationOfSymbolicLinkAtPath:dest error:NULL] != nil) {
            here = NO;
            dest = [folder stringByAppendingPathComponent:n++ == 1 ? [NSString stringWithFormat:@"%@ %@", name, NSLocalizedString(@"alias", @"")]
                                                                   : [NSString stringWithFormat:@"%@ %@ %d", name, NSLocalizedString(@"alias", @""), n - 1]];
        }
        NSError *error = nil;

        if (![[NSFileManager defaultManager] createSymbolicLinkAtPath:dest withDestinationPath:path error:&error]) {
            FinderShowError([self window], [NSString stringWithFormat:NSLocalizedString(@"An alias to “%@” couldn’t be made.", @""),
                                            [path lastPathComponent]], error);
            break;
        }
        [made addObject:dest];
    }
    return made;
}

- (IBAction)makeAlias:(id)sender
{
    [self reloadSelecting:[self makeAliases:[self selectedPaths] into:_path]];
}

- (IBAction)duplicate:(id)sender
{
    [self reloadSelecting:[self copyPaths:[self selectedPaths] into:_path suffix:NSLocalizedString(@"copy", @"") move:NO]];
}

// the selected items go on the pasteboard as file names, as Finder puts them
- (IBAction)copy:(id)sender
{
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    NSArray *paths = [self selectedPaths];

    if ([paths count] == 0)
        return;
    [pb declareTypes:@[ NSFilenamesPboardType, NSStringPboardType ] owner:nil];
    [pb setPropertyList:paths forType:NSFilenamesPboardType];
    [pb setString:[paths componentsJoinedByString:@"\n"] forType:NSStringPboardType];
    // Paste becomes available
    [self setNeedsDisplay:YES];
}

- (NSArray *)pasteboardPaths
{
    NSPasteboard *pb = [NSPasteboard generalPasteboard];
    id list;

    // asking for a type the pasteboard doesn't hold logs an error, so look first
    if (![[pb types] containsObject:NSFilenamesPboardType])
        return nil;
    list = [pb propertyListForType:NSFilenamesPboardType];
    return [list isKindOfClass:[NSArray class]] ? list : nil;
}

- (IBAction)paste:(id)sender
{
    [self transferPaths:[self pasteboardPaths] into:_path move:NO];
}

// Move Item Here, option-command-V, moves what was copied
- (IBAction)moveItemsHere:(id)sender
{
    [self transferPaths:[self pasteboardPaths] into:_path move:YES];
}

static unsigned long long sizeOfPath(NSString *path)
{
    NSFileManager *fm = [[[NSFileManager alloc] init] autorelease];
    NSDictionary *attrs = [fm attributesOfItemAtPath:path error:NULL];
    unsigned long long total;

    if (attrs == nil)
        return 0;
    total = [attrs fileSize];
    if ([[attrs fileType] isEqualToString:NSFileTypeDirectory]) {
        for (NSString *child in [fm contentsOfDirectoryAtPath:path error:NULL])
            total += sizeOfPath([path stringByAppendingPathComponent:child]);
    }
    return total;
}

- (IBAction)getInfo:(id)sender
{
    NSString *path = [[self selectedPaths] firstObject] ?: _path;
    NSDictionary *attrs = [[NSFileManager defaultManager] attributesOfItemAtPath:path error:NULL];
    NSDateFormatter *dates = [[[NSDateFormatter alloc] init] autorelease];
    NSAlert *alert = [[[NSAlert alloc] init] autorelease];
    BOOL dir = [[attrs fileType] isEqualToString:NSFileTypeDirectory];
    unsigned long long size = dir ? sizeOfPath(path) : [attrs fileSize];
    NSString *kind = dir ? ([[path pathExtension] isEqualToString:@"app"] ? NSLocalizedString(@"Application", @"") : NSLocalizedString(@"Folder", @""))
                         : NSLocalizedString(@"Document", @"");

    // dates, owner and mode come from lstat, PD's attributesOfItemAtPath: leaves them out. ext4 has no birth time
    struct stat st;
    BOOL haveStat = lstat([path fileSystemRepresentation], &st) == 0;
    struct passwd *owner = haveStat ? getpwuid(st.st_uid) : NULL;

    [dates setDateStyle:NSDateFormatterLongStyle];
    [dates setTimeStyle:NSDateFormatterShortStyle];
    [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"%@ Info", @""), [path lastPathComponent]]];
    [alert setInformativeText:[NSString stringWithFormat:NSLocalizedString(@"Kind: %1$@\nSize: %2$@\nWhere: %3$@\nCreated: %4$@\nModified: %5$@\nOwner: %6$@\nPermissions: %7$@", @""),
        kind,
        [NSString stringWithFormat:NSLocalizedString(@"%llu bytes", @""), size],
        [path stringByDeletingLastPathComponent],
        haveStat && st.st_birthtimespec.tv_sec > 0 ? [dates stringFromDate:[NSDate dateWithTimeIntervalSince1970:st.st_birthtimespec.tv_sec]] : @"—",
        haveStat ? [dates stringFromDate:[NSDate dateWithTimeIntervalSince1970:st.st_mtimespec.tv_sec]] : @"—",
        owner ? [NSString stringWithUTF8String:owner->pw_name] : haveStat ? [NSString stringWithFormat:@"%u", st.st_uid] : @"—",
        haveStat ? [NSString stringWithFormat:@"%03o", st.st_mode & 07777] : @"—"]];
    [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
    FinderRunSheet(alert, [self window], nil);
}

- (void)ejectVolume:(NSString *)volume
{
    if (![[NSWorkspace sharedWorkspace] unmountAndEjectDeviceAtPath:volume]) {
        NSAlert *alert = [[[NSAlert alloc] init] autorelease];

        [alert setAlertStyle:NSWarningAlertStyle];
        [alert setMessageText:[NSString stringWithFormat:NSLocalizedString(@"“%@” couldn’t be ejected.", @""), [volume lastPathComponent]]];
        [alert setInformativeText:NSLocalizedString(@"Quit any apps that are using it and try again.", @"")];
        [alert addButtonWithTitle:NSLocalizedString(@"OK", @"")];
        FinderRunSheet(alert, [self window], nil);
        return;
    }
    // windows showing the disk step out to the home folder
    for (NSWindow *w in [NSApp windows]) {
        FinderView *v = (FinderView *)[w contentView];

        if ([v isKindOfClass:[FinderView class]]) {
            [v refreshVolumes];
            if ([[[v path] stringByAppendingString:@"/"] hasPrefix:[volume stringByAppendingString:@"/"]])
                [v goToPath:NSHomeDirectory()];
            else
                [v reload];
        }
    }
}

// the disks an Eject command means: a sidebar row's, the selected ones, else the one this window shows
- (NSArray *)ejectTargets:(id)sender
{
    NSMutableArray *list = [NSMutableArray array];
    NSString *v;

    if ([sender respondsToSelector:@selector(representedObject)] && [[sender representedObject] isKindOfClass:[NSString class]])
        return @[ [sender representedObject] ];
    for (NSString *path in [self selectedPaths]) {
        if ([_volumes containsObject:path])
            [list addObject:path];
    }
    if ([list count] == 0 && [_selection count] == 0 && (v = [self volumeForPath:_path]) != nil)
        [list addObject:v];
    return list;
}

- (IBAction)eject:(id)sender
{
    for (NSString *v in [self ejectTargets:sender])
        [self ejectVolume:v];
}

static NSMenuItem *contextItem(NSMenu *menu, NSString *title, SEL action, id target, id object)
{
    NSMenuItem *item = [menu addItemWithTitle:title action:action keyEquivalent:@""];

    [item setTarget:target];
    [item setRepresentedObject:object];
    return item;
}

// right click: a sidebar disk, the items under the pointer, or the folder itself
- (NSMenu *)menuForEvent:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    NSArray *place = [self placeRowAtPoint:p rect:NULL];
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    NSInteger i;

    if (place != nil) {
        contextItem(menu, NSLocalizedString(@"Open", @""), @selector(goToPlace:), self, place[1]);
        if ([place count] > 2) {
            [menu addItem:[NSMenuItem separatorItem]];
            contextItem(menu, [NSString stringWithFormat:NSLocalizedString(@"Eject “%@”", @""), place[0]], @selector(eject:), self, place[1]);
        }
        return menu;
    }
    if (!NSPointInRect(p, [self gridRect]))
        return nil;
    i = [self itemAtPoint:p];
    // the click picks the item under it unless it is already part of the selection
    if (i >= 0 && ![_selection containsIndex:i]) {
        [_selection removeAllIndexes];
        [_selection addIndex:i];
    } else if (i < 0) {
        [_selection removeAllIndexes];
    }
    [self display];
    if (i >= 0) {
        contextItem(menu, NSLocalizedString(@"Open", @""), @selector(openSelection:), self, nil);
        [menu addItem:[NSMenuItem separatorItem]];
        contextItem(menu, [self inTrash] ? NSLocalizedString(@"Delete Immediately…", @"") : NSLocalizedString(@"Move to Trash", @""),
                    [self inTrash] ? @selector(deleteImmediately:) : @selector(moveToTrash:), self, nil);
        if ([self inTrash])
            contextItem(menu, NSLocalizedString(@"Put Back", @""), @selector(putBack:), self, nil);
        [menu addItem:[NSMenuItem separatorItem]];
        contextItem(menu, NSLocalizedString(@"Get Info", @""), @selector(getInfo:), self, nil);
        contextItem(menu, NSLocalizedString(@"Rename…", @""), @selector(renameSelection:), self, nil);
        contextItem(menu, NSLocalizedString(@"Duplicate", @""), @selector(duplicate:), self, nil);
        contextItem(menu, NSLocalizedString(@"Make Alias", @""), @selector(makeAlias:), self, nil);
        [menu addItem:[NSMenuItem separatorItem]];
        contextItem(menu, NSLocalizedString(@"Copy", @""), @selector(copy:), self, nil);
        if ([[self ejectTargets:nil] count] > 0) {
            [menu addItem:[NSMenuItem separatorItem]];
            contextItem(menu, NSLocalizedString(@"Eject", @""), @selector(eject:), self, nil);
        }
    } else {
        contextItem(menu, NSLocalizedString(@"New Folder", @""), @selector(newFolder:), self, nil);
        [menu addItem:[NSMenuItem separatorItem]];
        contextItem(menu, NSLocalizedString(@"Get Info", @""), @selector(getInfo:), self, nil);
        [menu addItem:[NSMenuItem separatorItem]];
        contextItem(menu, NSLocalizedString(@"Paste", @""), @selector(paste:), self, nil);
        if ([self volumeForPath:_path] != nil) {
            [menu addItem:[NSMenuItem separatorItem]];
            contextItem(menu, [NSString stringWithFormat:NSLocalizedString(@"Eject “%@”", @""), [[self volumeForPath:_path] lastPathComponent]],
                        @selector(eject:), self, [self volumeForPath:_path]);
        }
    }
    return menu;
}

- (IBAction)toggleSidebar:(id)sender
{
    _sidebarHidden = !_sidebarHidden;
    [self setNeedsDisplay:YES];
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    SEL action = [item action];

    if (action == @selector(goBack:))
        return [_back count] > 0;
    if (action == @selector(goForward:))
        return [_forward count] > 0;
    if (action == @selector(goEnclosingFolder:))
        return ![_path isEqualToString:@"/"];
    if (action == @selector(openSelection:) || action == @selector(moveToTrash:) || action == @selector(deleteImmediately:) ||
        action == @selector(duplicate:) || action == @selector(copy:) || action == @selector(makeAlias:))
        return [_selection count] > 0;
    if (action == @selector(renameSelection:))
        return [_selection count] == 1;
    if (action == @selector(putBack:))
        return [self inTrash] && [_selection count] > 0;
    if (action == @selector(paste:) || action == @selector(moveItemsHere:))
        return [[self pasteboardPaths] count] > 0;
    if (action == @selector(eject:))
        return [[self ejectTargets:item] count] > 0;
    if (action == @selector(toggleSidebar:))
        [item setTitle:_sidebarHidden ? NSLocalizedString(@"Show Sidebar", @"") : NSLocalizedString(@"Hide Sidebar", @"")];
    return YES;
}

@end

// ---- the desktop ----

// macOS's desktop: 64 pt icons in a 100 by 104 grid, filled from the top right corner downwards
#define DESK_ICON 64
#define DESK_CELL_W 100
#define DESK_CELL_H 104
#define DESK_MARGIN 10
#define DESK_LABEL_W 92

static CFStringRef const FinderDomain = CFSTR("org.puredarwin.Finder");

id FinderPref(NSString *key)
{
    CFPreferencesAppSynchronize(FinderDomain);
    return [(id)CFPreferencesCopyAppValue((CFStringRef)key, FinderDomain) autorelease];
}

void FinderSetPref(NSString *key, id value)
{
    CFPreferencesSetAppValue((CFStringRef)key, (CFPropertyListRef)value, FinderDomain);
    CFPreferencesAppSynchronize(FinderDomain);
}

static BOOL finderBool(NSString *key, BOOL fallback)
{
    id v = FinderPref(key);

    return [v respondsToSelector:@selector(boolValue)] ? [v boolValue] : fallback;
}

BOOL FinderShowsHidden(void)
{
    return finderBool(@"ShowHiddenFiles", NO);
}

// the Finder setting that decides whether a disk shows on the desktop
static NSString *volumeSetting(NSString *path)
{
    struct statfs sf;

    if (statfs([path fileSystemRepresentation], &sf) != 0)
        return @"ShowExternalHardDrivesOnDesktop";
    if (!(sf.f_flags & MNT_LOCAL))
        return @"ShowMountedServersOnDesktop";
    if (!strcmp(sf.f_fstypename, "cd9660") || !strcmp(sf.f_fstypename, "udf") || !strcmp(sf.f_fstypename, "cddafs"))
        return @"ShowRemovableMediaOnDesktop";
#ifdef MNT_REMOVABLE
    if (sf.f_flags & MNT_REMOVABLE)
        return @"ShowRemovableMediaOnDesktop";
#endif
    return @"ShowExternalHardDrivesOnDesktop";
}

// macOS's defaults: external disks and removable media on, the startup disk and servers off
static BOOL volumeShown(NSString *path)
{
    NSString *key = [path isEqualToString:@"/"] ? @"ShowHardDrivesOnDesktop" : volumeSetting(path);

    return finderBool(key, [key isEqualToString:@"ShowExternalHardDrivesOnDesktop"] || [key isEqualToString:@"ShowRemovableMediaOnDesktop"]);
}

static NSString *entryKey(FinderEntry *e)
{
    return e->volume ? e->full : [e->full lastPathComponent];
}

@interface FinderDesktopWindow : NSWindow
@end

@implementation FinderDesktopWindow

// borderless windows refuse key status, the desktop takes keys like any Finder window
- (BOOL)canBecomeKeyWindow
{
    return YES;
}

- (BOOL)canBecomeMainWindow
{
    return YES;
}

@end

@interface FinderView (Shared)
- (void)showPath:(NSString *)path;
- (void)openEntry:(FinderEntry *)e;
- (void)refreshVolumes;
- (void)reloadSelecting:(NSArray *)paths;
- (void)finishRename:(NSString *)path to:(NSString *)wanted;
- (NSArray *)ejectTargets:(id)sender;
- (NSArray *)copyPaths:(NSArray *)paths into:(NSString *)folder suffix:(NSString *)suffix move:(BOOL)move;
- (NSArray *)makeAliases:(NSArray *)paths into:(NSString *)folder;
- (void)drawDocument:(NSRect)r extension:(NSString *)ext;
@end

@implementation FinderDesktopView

- (instancetype)initWithFrame:(NSRect)frame delegate:(id<FinderViewDelegate>)delegate
{
    NSString *desktop = [NSHomeDirectory() stringByAppendingPathComponent:@"Desktop"];
    NSDictionary *saved = FinderPref(@"DesktopIconPositions");

    [[NSFileManager defaultManager] createDirectoryAtPath:desktop withIntermediateDirectories:YES attributes:nil error:NULL];
    _positions = [[NSMutableDictionary alloc] initWithDictionary:[saved isKindOfClass:[NSDictionary class]] ? saved : @{}];
    _slots = [[NSMutableDictionary alloc] init];
    if ((self = [super initWithFrame:frame path:desktop delegate:delegate]) == nil)
        return nil;
    _sidebarHidden = YES;
    return self;
}

- (void)dealloc
{
    [_positions release];
    [_slots release];
    [_picture release];
    [_pictureName release];
    [_pictureColor release];
    [_prefState release];
    [_laidOut release];
    [super dealloc];
}

// the Desktop folder, with the disks the settings ask for ahead of it
- (NSArray *)entriesAtPath:(NSString *)path error:(NSError **)error
{
    NSArray *files = [super entriesAtPath:path error:error];
    NSMutableArray *all = [NSMutableArray array];
    NSMutableArray *disks = [NSMutableArray arrayWithObject:@"/"];

    [disks addObjectsFromArray:currentVolumes()];
    for (NSString *v in disks) {
        FinderEntry *e;

        if (!volumeShown(v))
            continue;
        e = [[[FinderEntry alloc] init] autorelease];
        e->name = [([v isEqualToString:@"/"] ? @"PureDarwin" : [v lastPathComponent]) retain];
        e->full = [v retain];
        e->icon = [@"volume" retain];
        e->kind = KindFolder;
        e->volume = YES;
        [all addObject:e];
    }
    [all addObjectsFromArray:files ?: @[]];
    return all;
}

// folders open in a Finder window, the desktop itself stays where it is
- (void)goToPath:(NSString *)path
{
    [_delegate finderView:self openFolder:[path stringByStandardizingPath]];
}

// the area below the menu bar and beside the Dock
- (NSRect)gridRect
{
    NSScreen *screen = [[self window] screen] ?: [NSScreen mainScreen];
    NSRect b = [self bounds], full = [screen frame], visible = [screen visibleFrame];
    CGFloat top = NSWidth(full) > 0 ? MAX(0, NSMaxY(full) - NSMaxY(visible)) : 0;
    CGFloat bottom = NSWidth(full) > 0 ? MAX(0, NSMinY(visible) - NSMinY(full)) : 0;

    if (top < 1)
        top = 24;
    return NSMakeRect(DESK_MARGIN, top + 4, NSWidth(b) - 2 * DESK_MARGIN, MAX(DESK_CELL_H, NSHeight(b) - top - 4 - bottom - DESK_MARGIN));
}

- (NSInteger)rows
{
    return MAX(1, (NSInteger)floor(NSHeight([self gridRect]) / DESK_CELL_H));
}

- (NSPoint)slotOrigin:(NSInteger)slot
{
    NSRect area = [self gridRect];
    NSInteger rows = [self rows];

    return NSMakePoint(NSMaxX(area) - (slot / rows + 1) * DESK_CELL_W, NSMinY(area) + (slot % rows) * DESK_CELL_H);
}

- (NSInteger)slotNear:(NSPoint)p
{
    NSRect area = [self gridRect];
    NSInteger col = MAX(0, (NSInteger)floor((NSMaxX(area) - p.x - DESK_CELL_W / 2) / DESK_CELL_W + 0.5));
    NSInteger row = MIN([self rows] - 1, MAX(0, (NSInteger)floor((p.y - NSMinY(area)) / DESK_CELL_H + 0.5)));

    return col * [self rows] + row;
}

- (NSString *)sortKey
{
    NSString *sort = FinderPref(@"DesktopSortBy");

    return [sort isKindOfClass:[NSString class]] ? sort : @"None";
}

static NSComparisonResult compareEntries(FinderEntry *a, FinderEntry *b, NSString *sort)
{
    struct stat sa, sb;

    if (a->volume != b->volume)
        return a->volume ? NSOrderedAscending : NSOrderedDescending;
    if (![sort isEqualToString:@"Name"] && !a->volume && stat([a->full fileSystemRepresentation], &sa) == 0 &&
        stat([b->full fileSystemRepresentation], &sb) == 0) {
        if ([sort isEqualToString:@"Kind"] && a->kind != b->kind)
            return a->kind < b->kind ? NSOrderedAscending : NSOrderedDescending;
        if ([sort isEqualToString:@"Kind"]) {
            NSComparisonResult r = [[a->full pathExtension] caseInsensitiveCompare:[b->full pathExtension]];
            if (r != NSOrderedSame)
                return r;
        }
        if ([sort isEqualToString:@"DateModified"] && sa.st_mtime != sb.st_mtime)
            return sa.st_mtime > sb.st_mtime ? NSOrderedAscending : NSOrderedDescending;
        if ([sort isEqualToString:@"DateCreated"] && sa.st_birthtime != sb.st_birthtime)
            return sa.st_birthtime > sb.st_birthtime ? NSOrderedAscending : NSOrderedDescending;
        if ([sort isEqualToString:@"Size"] && sa.st_size != sb.st_size)
            return sa.st_size > sb.st_size ? NSOrderedAscending : NSOrderedDescending;
    }
    return [a->name localizedStandardCompare:b->name];
}

// saved spots first, then the free grid slots in order, disks before files. A sort order places everything
- (void)layout
{
    NSString *sort = [self sortKey];
    BOOL sorted = ![sort isEqualToString:@"None"];
    NSMutableIndexSet *used = [NSMutableIndexSet indexSet];
    NSMutableArray *rest = [NSMutableArray array];
    NSInteger slot = 0;

    if (_laidOut == _entries && NSEqualSizes(_laidOutSize, [self bounds].size))
        return;
    [_laidOut release];
    _laidOut = [_entries retain];
    _laidOutSize = [self bounds].size;
    [_slots removeAllObjects];
    for (FinderEntry *e in _entries) {
        NSString *saved = sorted ? nil : [_positions objectForKey:entryKey(e)];

        if (![saved isKindOfClass:[NSString class]]) {
            [rest addObject:e];
            continue;
        }
        NSPoint p = NSPointFromString(saved);
        [_slots setObject:[NSValue valueWithPoint:p] forKey:entryKey(e)];
        [used addIndex:[self slotNear:p]];
    }
    [rest sortUsingComparator:^NSComparisonResult(id a, id b) {
        return compareEntries(a, b, sorted ? sort : @"Name");
    }];
    for (FinderEntry *e in rest) {
        while ([used containsIndex:slot])
            slot++;
        [used addIndex:slot];
        [_slots setObject:[NSValue valueWithPoint:[self slotOrigin:slot]] forKey:entryKey(e)];
    }
}

- (NSRect)itemRect:(NSUInteger)i
{
    NSPoint p;

    [self layout];
    p = [[_slots objectForKey:entryKey([_entries objectAtIndex:i])] pointValue];
    return NSMakeRect(p.x, p.y, DESK_CELL_W, DESK_CELL_H);
}

- (NSRect)iconRectInCell:(NSRect)cell
{
    return NSMakeRect(floor(NSMidX(cell) - DESK_ICON / 2), NSMinY(cell) + 4, DESK_ICON, DESK_ICON);
}

// the name on up to two lines, broken at a space when it can be
- (NSArray *)labelLines:(NSString *)name attrs:(NSDictionary *)attrs
{
    NSUInteger n = [name length], cut;

    if ([name sizeWithAttributes:attrs].width <= DESK_LABEL_W - 8)
        return @[ name ];
    for (cut = n - 1; cut > 0 && [[name substringToIndex:cut] sizeWithAttributes:attrs].width > DESK_LABEL_W - 8; cut--)
        ;
    if (cut == 0)
        return @[ fitted(name, attrs, DESK_LABEL_W - 8) ];
    NSRange space = [name rangeOfString:@" " options:NSBackwardsSearch range:NSMakeRange(0, cut + 1)];
    if (space.location != NSNotFound && space.location > 0)
        cut = space.location + 1;
    return @[ [[name substringToIndex:cut] stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]],
              fitted([name substringFromIndex:cut], attrs, DESK_LABEL_W - 8) ];
}

- (NSRect)labelRectInCell:(NSRect)cell lines:(NSArray *)lines attrs:(NSDictionary *)attrs
{
    CGFloat w = 0, lineH = ceil([@"Ag" sizeWithAttributes:attrs].height);

    for (NSString *line in lines)
        w = MAX(w, ceil([line sizeWithAttributes:attrs].width));
    return NSMakeRect(floor(NSMidX(cell) - w / 2) - 4, NSMinY(cell) + 4 + DESK_ICON + 4, w + 8, lineH * [lines count] + 2);
}

- (NSDictionary *)labelAttrs
{
    NSShadow *shadow = PDThemeTextShadow(@"desktopLabel");

    if (shadow == nil) {
        shadow = [[[NSShadow alloc] init] autorelease];
        [shadow setShadowOffset:NSMakeSize(0, -1)];
        [shadow setShadowBlurRadius:2];
        [shadow setShadowColor:[NSColor colorWithCalibratedWhite:0 alpha:0.75]];
    }
    return @{ NSFontAttributeName: font(@"Inter-Medium", 12),
              NSForegroundColorAttributeName: PDThemeColor(@"desktopLabel", darkNow()) ?: [NSColor whiteColor],
              NSShadowAttributeName: shadow };
}

- (NSInteger)itemAtPoint:(NSPoint)p
{
    NSDictionary *attrs = [self labelAttrs];

    for (NSInteger i = (NSInteger)[_entries count] - 1; i >= 0; i--) {
        FinderEntry *e = [_entries objectAtIndex:i];
        NSRect cell = [self itemRect:i];

        if (NSPointInRect(p, NSInsetRect([self iconRectInCell:cell], -2, -2)) ||
            NSPointInRect(p, [self labelRectInCell:cell lines:[self labelLines:e->name attrs:attrs] attrs:attrs]))
            return i;
    }
    return -1;
}

// ---- the desktop picture, the Dock's choice, drawn here too so the icons need no compositor ----

static id dockPref(CFStringRef key)
{
    return [(id)CFPreferencesCopyAppValue(key, CFSTR("org.puredarwin.Dock")) autorelease];
}

// the picture, its mode and its colour in one string, so a change to any of them reloads
- (NSString *)pictureName
{
    NSString *name;

    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Dock"));
    name = dockPref(CFSTR("DesktopPicture"));
    if (![name isKindOfClass:[NSString class]] || [name length] == 0)
        name = PDDesktopDefaultPicture;
    return [NSString stringWithFormat:@"%@|%@|%@", name, dockPref(CFSTR("DesktopPictureMode")), dockPref(CFSTR("DesktopColor"))];
}

- (void)loadPicture
{
    NSString *path;

    [_pictureName release];
    _pictureName = [[self pictureName] copy];
    path = PDDesktopPicturePath(dockPref(CFSTR("DesktopPicture")));
    _pictureMode = PDDesktopModeNamed(dockPref(CFSTR("DesktopPictureMode")));
    [_pictureColor release];
    _pictureColor = [PDDesktopColorNamed(dockPref(CFSTR("DesktopColor"))) retain];
    [_picture release];
    _picture = path != nil ? [[NSImage alloc] initWithContentsOfFile:path] : nil;
}

- (void)drawRect:(NSRect)dirty
{
    NSDictionary *attrs = [self labelAttrs];
    NSDictionary *picked = nil;

    // drawn straight from the picture: an NSImage cache made with lockFocus came back holding the window's own icons, upside down
    if (_pictureName == nil)
        [self loadPicture];
    PDDesktopDraw(_picture, (PDDesktopMode)_pictureMode, _pictureColor, [self bounds], dirty, [self isFlipped]);

    for (NSUInteger i = 0; i < [_entries count]; i++) {
        FinderEntry *e = [_entries objectAtIndex:i];
        NSRect cell = [self itemRect:i], iconRect = [self iconRectInCell:cell];
        BOOL sel = [_selection containsIndex:i];
        NSArray *lines;
        NSRect pill;
        CGFloat y;

        if (!NSIntersectsRect(cell, dirty))
            continue;
        if (sel && !PDThemeDrawPart(@"desktopIconSelection", nil, NSInsetRect(iconRect, -4, -4), YES, darkNow())) {
            [[NSColor colorWithCalibratedWhite:0 alpha:0.28] setFill];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(iconRect, -4, -4) xRadius:5 yRadius:5] fill];
            [[NSColor colorWithCalibratedWhite:1 alpha:0.35] setStroke];
            [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(iconRect, -3.5, -3.5) xRadius:5 yRadius:5] stroke];
        }
        if (e->kind == KindFile)
            [self drawDocument:iconRect extension:[e->name pathExtension]];
        else
            [iconImage(e->icon, NO) drawInRect:iconRect fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
        if (e->alias)
            drawAliasBadge(iconRect, YES);

        lines = [self labelLines:e->name attrs:attrs];
        pill = [self labelRectInCell:cell lines:lines attrs:attrs];
        if (sel) {
            if (picked == nil) {
                NSMutableDictionary *m = [[attrs mutableCopy] autorelease];

                [m removeObjectForKey:NSShadowAttributeName];
                [m setObject:[NSColor whiteColor] forKey:NSForegroundColorAttributeName];
                picked = m;
            }
            if (!PDThemeDrawPart(@"desktopLabelSelection", nil, pill, YES, darkNow()) &&
                !PDThemeDrawPart(@"finderLabelSelection", nil, pill, YES, darkNow())) {
                [[NSColor controlAccentColor] setFill];
                [[NSBezierPath bezierPathWithRoundedRect:pill xRadius:4 yRadius:4] fill];
            }
        }
        y = NSMinY(pill) + 1;
        for (NSString *line in lines) {
            NSSize size = [line sizeWithAttributes:attrs];

            [line drawAtPoint:NSMakePoint(floor(NSMidX(pill) - size.width / 2), y) withAttributes:sel ? picked : attrs];
            y += ceil([@"Ag" sizeWithAttributes:attrs].height);
        }
    }
    if (_banding && NSWidth(_band) > 0 && NSHeight(_band) > 0) {
        [[NSColor colorWithCalibratedWhite:1 alpha:0.18] setFill];
        NSRectFillUsingOperation(_band, NSCompositeSourceOver);
        [[NSColor colorWithCalibratedWhite:1 alpha:0.7] setStroke];
        [NSBezierPath strokeRect:NSInsetRect(_band, 0.5, 0.5)];
    }
}

// ---- mouse ----

- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    NSInteger i = [self itemAtPoint:p];
    NSUInteger mods = [event modifierFlags];
    NSIndexSet *was = [[_selection copy] autorelease];

    _mayDrag = NO;
    _banding = NO;
    if ((mods & NSCommandKeyMask) && i >= 0) {
        if ([_selection containsIndex:i])
            [_selection removeIndex:i];
        else
            [_selection addIndex:i];
    } else if ((mods & NSShiftKeyMask) && i >= 0) {
        [_selection addIndex:i];
    } else if (i < 0 || ![_selection containsIndex:i]) {
        if (!(mods & (NSShiftKeyMask | NSCommandKeyMask)))
            [_selection removeAllIndexes];
        if (i >= 0)
            [_selection addIndex:i];
    }
    for (NSUInteger k = 0; k < [_entries count]; k++) {
        if ([was containsIndex:k] != [_selection containsIndex:k])
            [self setNeedsDisplayInRect:NSInsetRect([self itemRect:k], -4, -4)];
    }
    if (![was isEqualToIndexSet:_selection])
        [self scheduleMenuUpdate];
    if (i >= 0 && [event clickCount] == 2) {
        [self openSelection:nil];
    } else if (i >= 0 && [_selection containsIndex:i]) {
        _mayDrag = YES;
        _dragStart = p;
    } else if (i < 0) {
        _banding = YES;
        _bandStart = p;
        _band = NSZeroRect;
    }
}

- (void)mouseDragged:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (!_banding) {
        [super mouseDragged:event];
        return;
    }
    NSIndexSet *was = [[_selection copy] autorelease];

    // only the old and new band and the icons whose selection changed are redrawn. Redrawing the whole desktop
    // on every move sent a full-screen frame per mouse event, slow, and it ran WindowServer out of frames
    [self setNeedsDisplayInRect:NSInsetRect(_band, -2, -2)];
    _band = NSMakeRect(MIN(p.x, _bandStart.x), MIN(p.y, _bandStart.y), fabs(p.x - _bandStart.x), fabs(p.y - _bandStart.y));
    [self setNeedsDisplayInRect:NSInsetRect(_band, -2, -2)];
    [_selection removeAllIndexes];
    for (NSUInteger i = 0; i < [_entries count]; i++) {
        NSRect cell = [self itemRect:i];

        if (NSIntersectsRect(_band, [self iconRectInCell:cell]))
            [_selection addIndex:i];
        if ([was containsIndex:i] != [_selection containsIndex:i])
            [self setNeedsDisplayInRect:NSInsetRect(cell, -2, -2)];
    }
}

- (void)mouseUp:(NSEvent *)event
{
    _mayDrag = NO;
    if (_banding) {
        _banding = NO;
        [self setNeedsDisplayInRect:NSInsetRect(_band, -2, -2)];
    }
}

- (void)scrollWheel:(NSEvent *)event
{
}

- (void)openSelection:(id)sender
{
    NSArray *chosen = [_entries objectsAtIndexes:_selection];

    for (FinderEntry *e in chosen)
        [self openEntry:e];
}

// ---- drops: a drag of the desktop's own items moves them on the desktop, anything else goes into the folder ----

- (BOOL)dropMovesIcons:(id<NSDraggingInfo>)info
{
    NSPoint p = [self convertPoint:[info draggingLocation] fromView:nil];
    NSInteger i = [self itemAtPoint:p];

    if ([info draggingSource] != self)
        return NO;
    return i < 0 || [_selection containsIndex:i] || ((FinderEntry *)[_entries objectAtIndex:i])->kind != KindFolder;
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)info
{
    NSDragOperation mask = [info draggingSourceOperationMask];

    if ([self dropMovesIcons:info]) {
        if (mask & (NSDragOperationMove | NSDragOperationGeneric))
            return NSDragOperationMove;
        // option copies and command-option makes aliases, beside the originals
        return mask & NSDragOperationCopy ? NSDragOperationCopy : mask & NSDragOperationLink ? NSDragOperationLink : NSDragOperationNone;
    }
    return [super draggingEntered:info];
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)info
{
    NSPoint p = [self convertPoint:[info draggingLocation] fromView:nil];
    NSDragOperation op = [self draggingEntered:info];

    if (op == NSDragOperationNone)
        return NO;
    if (![self dropMovesIcons:info]) {
        _dropPoint = p;
        _haveDrop = YES;
        return [super performDragOperation:info];
    }
    if (op == NSDragOperationMove) {
        NSPoint delta = NSMakePoint(p.x - _dragStart.x, p.y - _dragStart.y);
        NSMutableArray *moved = [NSMutableArray array];

        [_selection enumerateIndexesUsingBlock:^(NSUInteger i, BOOL *stop) {
            NSRect cell = [self itemRect:i];
            NSPoint to = NSMakePoint(NSMinX(cell) + delta.x, NSMinY(cell) + delta.y);

            [self keepPosition:to forKey:entryKey([_entries objectAtIndex:i])];
            [moved addObject:entryKey([_entries objectAtIndex:i])];
        }];
        _moved = moved;
        [self savePositions];
        _moved = nil;
        return YES;
    }
    NSArray *paths = [self selectedFilePaths];
    dispatch_async(dispatch_get_main_queue(), ^{
        _dropPoint = NSMakePoint(p.x - DESK_CELL_W / 2, p.y - DESK_ICON / 2);
        _haveDrop = YES;
        if (op == NSDragOperationLink)
            [self reloadSelecting:[self makeAliases:paths into:_path]];
        else
            [self reloadSelecting:[self copyPaths:paths into:_path suffix:NSLocalizedString(@"copy", @"") move:NO]];
    });
    return YES;
}

// a drop point names the cell's top left corner, kept on the screen
- (void)keepPosition:(NSPoint)p forKey:(NSString *)key
{
    NSRect b = [self bounds];

    p.x = MIN(MAX(p.x, 0), NSWidth(b) - DESK_CELL_W);
    p.y = MIN(MAX(p.y, NSMinY([self gridRect])), NSHeight(b) - DESK_CELL_H);
    [_positions setObject:NSStringFromPoint(NSMakePoint(floor(p.x), floor(p.y))) forKey:key];
}

// the others stay where they stood, and a free move ends any sort order, as on macOS
- (void)savePositions
{
    NSFileManager *fm = [NSFileManager defaultManager];
    BOOL sorted = ![[self sortKey] isEqualToString:@"None"];

    [self layout];
    for (NSUInteger i = 0; i < [_entries count]; i++) {
        NSString *key = entryKey([_entries objectAtIndex:i]);

        if ([_slots objectForKey:key] != nil && [_positions objectForKey:key] == nil || (sorted && ![_moved containsObject:key]))
            [_positions setObject:NSStringFromPoint([[_slots objectForKey:key] pointValue]) forKey:key];
    }
    // names that left the Desktop folder are forgotten, disks are kept for when they come back
    for (NSString *key in [_positions allKeys]) {
        if (![key isAbsolutePath] && ![fm fileExistsAtPath:[_path stringByAppendingPathComponent:key]] &&
            [[fm destinationOfSymbolicLinkAtPath:[_path stringByAppendingPathComponent:key] error:NULL] length] == 0)
            [_positions removeObjectForKey:key];
    }
    if (sorted)
        FinderSetPref(@"DesktopSortBy", @"None");
    FinderSetPref(@"DesktopIconPositions", _positions);
    [_laidOut release];
    _laidOut = nil;
    [self setNeedsDisplay:YES];
}

- (NSArray *)selectedFilePaths
{
    NSMutableArray *paths = [NSMutableArray array];

    [_selection enumerateIndexesUsingBlock:^(NSUInteger i, BOOL *stop) {
        FinderEntry *e = [_entries objectAtIndex:i];

        if (!e->volume)
            [paths addObject:e->full];
    }];
    return paths;
}

- (BOOL)selectionHasVolume
{
    __block BOOL any = NO;

    [_selection enumerateIndexesUsingBlock:^(NSUInteger i, BOOL *stop) {
        any = any || ((FinderEntry *)[_entries objectAtIndex:i])->volume;
    }];
    return any;
}

// what arrived by a drop or a paste lands where it was dropped, the rest keeps its place
- (void)reloadSelecting:(NSArray *)paths
{
    NSString *desktop = [_path stringByResolvingSymlinksInPath];

    if (_haveDrop) {
        NSUInteger n = 0;

        for (NSString *path in paths) {
            if (![[[path stringByDeletingLastPathComponent] stringByResolvingSymlinksInPath] isEqualToString:desktop])
                continue;
            [self keepPosition:NSMakePoint(_dropPoint.x, _dropPoint.y + n++ * DESK_CELL_H) forKey:[path lastPathComponent]];
        }
        if (n > 0) {
            _haveDrop = NO;
            _moved = paths;
            [self savePositions];
            _moved = nil;
        }
    }
    [super reloadSelecting:paths];
    [_laidOut release];
    _laidOut = nil;
}

- (void)finishRename:(NSString *)path to:(NSString *)wanted
{
    NSString *old = [_positions objectForKey:[path lastPathComponent]];
    NSString *name = [wanted stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];

    if (old != nil && [name length] > 0)
        [_positions setObject:old forKey:name];
    [super finishRename:path to:wanted];
}

// a disk dragged to the Trash or sent there by the menu is ejected
- (IBAction)moveToTrash:(id)sender
{
    if ([self selectionHasVolume]) {
        [self eject:sender];
        return;
    }
    [super moveToTrash:sender];
}

// ---- watching the folder, the disks and the settings ----

- (NSString *)watchedState
{
    struct stat st;
    NSString *desktop = _path;

    stat([desktop fileSystemRepresentation], &st);
    return [NSString stringWithFormat:@"%ld.%ld %@ %d%d%d%d %@ %@", (long)st.st_mtimespec.tv_sec, (long)st.st_mtimespec.tv_nsec,
            [currentVolumes() componentsJoinedByString:@":"],
            finderBool(@"ShowHardDrivesOnDesktop", NO), finderBool(@"ShowExternalHardDrivesOnDesktop", YES),
            finderBool(@"ShowRemovableMediaOnDesktop", YES), finderBool(@"ShowMountedServersOnDesktop", NO),
            [self sortKey], [self pictureName]];
}

- (void)refreshVolumes
{
    NSString *state = [self watchedState];

    [super refreshVolumes];
    if ([state isEqualToString:_prefState])
        return;
    if (_prefState != nil && ![[self pictureName] isEqualToString:_pictureName])
        [self loadPicture];
    [_prefState release];
    _prefState = [state retain];
    [self reload];
}

- (void)resizeWithOldSuperviewSize:(NSSize)old
{
    [super resizeWithOldSuperviewSize:old];
    [_laidOut release];
    _laidOut = nil;
    [self setNeedsDisplay:YES];
}

// ---- Clean Up and Sort By ----

// every icon to the nearest free grid slot, in the order they stand
- (IBAction)cleanUp:(id)sender
{
    NSMutableArray *order = [NSMutableArray array];
    NSMutableIndexSet *used = [NSMutableIndexSet indexSet];

    for (NSUInteger i = 0; i < [_entries count]; i++)
        [order addObject:@(i)];
    [order sortUsingComparator:^NSComparisonResult(NSNumber *a, NSNumber *b) {
        NSInteger sa = [self slotNear:[self itemRect:[a unsignedIntegerValue]].origin];
        NSInteger sb = [self slotNear:[self itemRect:[b unsignedIntegerValue]].origin];
        return sa < sb ? NSOrderedAscending : sa > sb ? NSOrderedDescending : NSOrderedSame;
    }];
    for (NSNumber *n in order) {
        NSUInteger i = [n unsignedIntegerValue];
        NSInteger slot = [self slotNear:[self itemRect:i].origin];

        while ([used containsIndex:slot])
            slot++;
        [used addIndex:slot];
        [_positions setObject:NSStringFromPoint([self slotOrigin:slot]) forKey:entryKey([_entries objectAtIndex:i])];
    }
    FinderSetPref(@"DesktopSortBy", @"None");
    FinderSetPref(@"DesktopIconPositions", _positions);
    [_laidOut release];
    _laidOut = nil;
    [self setNeedsDisplay:YES];
}

- (IBAction)sortBy:(id)sender
{
    NSString *sort = [sender representedObject];

    if ([sort isEqualToString:@"None"]) {
        for (NSUInteger i = 0; i < [_entries count]; i++)
            [_positions setObject:NSStringFromPoint([self itemRect:i].origin) forKey:entryKey([_entries objectAtIndex:i])];
        FinderSetPref(@"DesktopIconPositions", _positions);
    }
    FinderSetPref(@"DesktopSortBy", sort);
    [_laidOut release];
    _laidOut = nil;
    [self setNeedsDisplay:YES];
}

- (IBAction)changeDesktopBackground:(id)sender
{
    CFPreferencesSetAppValue(CFSTR("OpenPane"), CFSTR("wallpaper"), CFSTR("org.puredarwin.Settings"));
    CFPreferencesAppSynchronize(CFSTR("org.puredarwin.Settings"));
    [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Settings.app"];
}

- (NSMenu *)menuForEvent:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];
    NSMenu *menu = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    NSInteger i = [self itemAtPoint:p];

    if (i >= 0 && ![_selection containsIndex:i]) {
        [_selection removeAllIndexes];
        [_selection addIndex:i];
    } else if (i < 0) {
        [_selection removeAllIndexes];
    }
    [self display];
    if (i >= 0) {
        BOOL disk = [self selectionHasVolume];

        contextItem(menu, NSLocalizedString(@"Open", @""), @selector(openSelection:), self, nil);
        [menu addItem:[NSMenuItem separatorItem]];
        if (!disk) {
            contextItem(menu, NSLocalizedString(@"Move to Trash", @""), @selector(moveToTrash:), self, nil);
            [menu addItem:[NSMenuItem separatorItem]];
        }
        contextItem(menu, NSLocalizedString(@"Get Info", @""), @selector(getInfo:), self, nil);
        if (!disk) {
            contextItem(menu, NSLocalizedString(@"Rename…", @""), @selector(renameSelection:), self, nil);
            contextItem(menu, NSLocalizedString(@"Duplicate", @""), @selector(duplicate:), self, nil);
        }
        contextItem(menu, NSLocalizedString(@"Make Alias", @""), @selector(makeAlias:), self, nil);
        [menu addItem:[NSMenuItem separatorItem]];
        contextItem(menu, NSLocalizedString(@"Copy", @""), @selector(copy:), self, nil);
        if ([[self ejectTargets:nil] count] > 0) {
            [menu addItem:[NSMenuItem separatorItem]];
            contextItem(menu, [_selection count] == 1
                ? [NSString stringWithFormat:NSLocalizedString(@"Eject “%@”", @""), ((FinderEntry *)[_entries objectAtIndex:i])->name]
                : NSLocalizedString(@"Eject", @""), @selector(eject:), self, nil);
        }
        return menu;
    }
    contextItem(menu, NSLocalizedString(@"New Folder", @""), @selector(newFolder:), self, nil);
    [menu addItem:[NSMenuItem separatorItem]];
    contextItem(menu, NSLocalizedString(@"Get Info", @""), @selector(getInfo:), self, nil);
    [menu addItem:[NSMenuItem separatorItem]];
    contextItem(menu, NSLocalizedString(@"Paste", @""), @selector(paste:), self, nil);
    [menu addItem:[NSMenuItem separatorItem]];
    contextItem(menu, NSLocalizedString(@"Change Wallpaper...", @""), @selector(changeDesktopBackground:), self, nil);
    [menu addItem:[NSMenuItem separatorItem]];
    contextItem(menu, NSLocalizedString(@"Clean Up", @""), @selector(cleanUp:), self, nil);
    NSMenu *sort = [[[NSMenu alloc] initWithTitle:@""] autorelease];
    for (NSArray *choice in @[ @[ @"None", NSLocalizedString(@"None", @"") ], @[ @"Name", NSLocalizedString(@"Name", @"") ],
                               @[ @"Kind", NSLocalizedString(@"Kind", @"") ], @[ @"DateModified", NSLocalizedString(@"Date Modified", @"") ],
                               @[ @"DateCreated", NSLocalizedString(@"Date Created", @"") ], @[ @"Size", NSLocalizedString(@"Size", @"") ] ]) {
        NSMenuItem *item = contextItem(sort, choice[1], @selector(sortBy:), self, choice[0]);

        [item setState:[[self sortKey] isEqualToString:choice[0]] ? NSOnState : NSOffState];
    }
    [[menu addItemWithTitle:NSLocalizedString(@"Sort By", @"") action:NULL keyEquivalent:@""] setSubmenu:sort];
    return menu;
}

- (BOOL)validateMenuItem:(NSMenuItem *)item
{
    SEL action = [item action];

    if (action == @selector(renameSelection:) || action == @selector(duplicate:))
        return [_selection count] > 0 && ![self selectionHasVolume] && (action != @selector(renameSelection:) || [_selection count] == 1);
    if (action == @selector(goBack:) || action == @selector(goForward:) || action == @selector(goEnclosingFolder:) ||
        action == @selector(putBack:) || action == @selector(toggleSidebar:))
        return NO;
    if (action == @selector(cleanUp:) || action == @selector(changeDesktopBackground:))
        return YES;
    if (action == @selector(sortBy:)) {
        [item setState:[[self sortKey] isEqualToString:[item representedObject]] ? NSOnState : NSOffState];
        return YES;
    }
    return [super validateMenuItem:item];
}

@end
