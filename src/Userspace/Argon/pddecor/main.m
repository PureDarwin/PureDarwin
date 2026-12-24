/*
 * main.m - pddecor: title bars for Wayland windows that are not AppKit's, drawn by AppKit.
 *
 * The compositor reports each window that asked for server side decorations over
 * pd-decoration-v1. pddecor draws the top of an NSThemeFrame for it, the same code
 * that frames AppKit's own windows, into a wl_shm buffer and hands it back. The
 * compositor shows it above the window and handles drags and the window buttons.
 *
 * Those programs, X11 ones among them, know nothing of the menu bar and the Dock either,
 * so pddecor speaks for them: a small menu with the program's name, and the list the Dock
 * makes its tiles from.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import <AppKit/AppKit.h>
#import <Onyx2D/O2Context.h>
#import "PDMenuServer.h"
#include <libproc.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <dispatch/dispatch.h>
#include <wayland-client.h>
#include "pd-decoration-v1-client-protocol.h"

#import <AppKit/NSInterfaceTheme.h>

// the frame's measurements come from the current theme, so the strip and the buttons land
// where the compositor is told they are

@interface NSThemeFrame : NSView
- (void)_pdDrawFrameInContext:(void *)context;
- (NSRect)_pdButtonRect:(int)which;
@end

// never shown, it only carries the state the frame draws from
@interface DecorWindow : NSWindow {
@public
    BOOL _decorActive;
}
@end

@implementation DecorWindow
- (BOOL)isKeyWindow
{
    return _decorActive;
}
@end

// the Dock's list of programs that are not AppKit's: posted on every change and when a Dock asks for it.
// activate and quit come back with the program's key
#define ForeignAppsChanged @"org.puredarwin.foreignApps.changed"
#define ForeignAppsRequest @"org.puredarwin.foreignApps.request"
#define ForeignAppsActivate @"org.puredarwin.foreignApps.activate"
#define ForeignAppsQuit @"org.puredarwin.foreignApps.quit"

// the windows of one program, and its menu in the menu bar
@interface Program : NSObject <PDMenuClient> {
@public
    NSString *key, *name, *icon, *clientName, *published;
    int number;
    pid_t pid;
    NSConnection *connection;
    // newest focus first
    NSMutableArray *windows;
}
@end

// one compositor window and the strip last sent for it
@interface Decorated : NSObject {
@public
    uint32_t wid;
    NSString *title;
    uint32_t width;
    BOOL active;
    NSString *drawn;
    DecorWindow *window;
    BOOL framed, hidden, activated;
    NSString *appID;
    pid_t pid;
    NSImage *icon;
    // not retained, a program keeps its windows
    Program *program;
}
@end

@implementation Decorated
- (void)dealloc
{
    [title release];
    [drawn release];
    [window release];
    [appID release];
    [icon release];
    [super dealloc];
}
@end

static struct wl_display *display;
static struct wl_shm *shm;
static struct pd_decorator_v1 *decorator;
static NSMutableDictionary *windows;
static NSMutableDictionary *programs;

static BOOL dark(void)
{
    CFPropertyListRef style = CFPreferencesCopyAppValue(CFSTR("AppleInterfaceStyle"), kCFPreferencesAnyApplication);

    if (style == NULL)
        return NO;
    CFRelease(style);
    return YES;
}

// the compositor is done reading a strip once it releases it
static void buffer_release(void *data, struct wl_buffer *buffer)
{
    wl_buffer_destroy(buffer);
}

static const struct wl_buffer_listener buffer_listener = { buffer_release };

// a shared memory file nobody else can open, the compositor gets it through the pool
static int shm_file(size_t size)
{
    char name[64];
    int fd;

    for (int i = 0; i < 100; i++) {
        snprintf(name, sizeof(name), "/pddecor-%d-%d", getpid(), arc4random() & 0xffffff);
        fd = shm_open(name, O_RDWR | O_CREAT | O_EXCL, 0600);
        if (fd >= 0) {
            shm_unlink(name);
            if (ftruncate(fd, (off_t)size) == 0)
                return fd;
            close(fd);
            return -1;
        }
    }
    return -1;
}

// the stand-in frame is taller than the strip so its rounded bottom corners fall outside it
static const int kBodyHeight = 64;

static void render(Decorated *d)
{
    BOOL isDark = dark();
    NSString *key = [NSString stringWithFormat:@"%@|%u|%d|%d", d->title ?: @"", d->width, d->active, isDark];
    int w = (int)d->width, h = (int)PDThemeMetric(@"windowTitleBarHeight");
    size_t stride = (size_t)w * 4, size = stride * h;

    if (w <= 0 || [key isEqualToString:d->drawn])
        return;
    if (d->window == nil) {
        d->window = [[DecorWindow alloc] initWithContentRect:NSMakeRect(0, 0, w, kBodyHeight)
            styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask | NSResizableWindowMask
            backing:NSBackingStoreBuffered defer:YES];
    }
    d->window->_decorActive = d->active;
    [d->window setTitle:d->title ?: @""];
    [d->window setAppearance:[NSAppearance appearanceNamed:isDark ? NSAppearanceNameDarkAqua : NSAppearanceNameAqua]];
    [d->window setContentSize:NSMakeSize(w, kBodyHeight)];

    NSView *frame = [[d->window contentView] superview];
    int fh = (int)NSHeight([frame bounds]);
    unsigned char *rgba = calloc(size, 1);
    unsigned char *planes[1] = { rgba };
    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:planes pixelsWide:w pixelsHigh:h
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:(int)stride bitsPerPixel:32];
    NSGraphicsContext *ctx = [NSGraphicsContext graphicsContextWithBitmapImageRep:rep];

    [NSGraphicsContext saveGraphicsState];
    [NSGraphicsContext setCurrentContext:ctx];
    // only the top of the frame lands in the strip
    O2ContextTranslateCTM((O2ContextRef)[ctx graphicsPort], 0, -(fh - h));
    [(NSThemeFrame *)frame _pdDrawFrameInContext:[ctx graphicsPort]];
    [ctx flushGraphics];
    [NSGraphicsContext restoreGraphicsState];

    int fd = shm_file(size);
    if (fd < 0) {
        [rep release];
        free(rgba);
        return;
    }
    unsigned char *map = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (map == MAP_FAILED) {
        close(fd);
        [rep release];
        free(rgba);
        return;
    }
    // the bitmap is premultiplied rgba, wl_shm argb8888 is premultiplied bgra in memory
    for (size_t i = 0; i < size; i += 4) {
        map[i] = rgba[i + 2];
        map[i + 1] = rgba[i + 1];
        map[i + 2] = rgba[i];
        map[i + 3] = rgba[i + 3];
    }
    munmap(map, size);
    [rep release];
    free(rgba);

    struct wl_shm_pool *pool = wl_shm_create_pool(shm, fd, (int32_t)size);
    struct wl_buffer *buffer = wl_shm_pool_create_buffer(pool, 0, w, h, (int32_t)stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);
    wl_buffer_add_listener(buffer, &buffer_listener, NULL);

    // where the frame drew each button, so the hit areas follow the drawing. A button the theme's layout
    // leaves out goes at the strip's width, where no press lands
    uint32_t x[3], dia = (uint32_t)PDThemeMetric(@"windowControlDiameter");
    for (int i = 0; i < 3; i++) {
        NSRect r = [(NSThemeFrame *)frame _pdButtonRect:i];
        x[i] = NSIsEmptyRect(r) ? (uint32_t)w : (uint32_t)NSMinX(r);
    }
    pd_decorator_v1_set_frame(decorator, d->wid, buffer, (uint32_t)h, (uint32_t)(h / 2 - dia / 2), dia, x[0], x[1], x[2]);
    wl_display_flush(display);
    [d->drawn release];
    d->drawn = [key retain];
}

static Decorated *find(uint32_t wid)
{
    return windows[@(wid)];
}

// the .app a program runs from, nil for a plain executable
static NSString *bundlePath(pid_t pid)
{
    char path[PROC_PIDPATHINFO_MAXSIZE];

    if (pid <= 0 || proc_pidpath(pid, path, sizeof(path)) <= 0)
        return nil;
    NSString *exe = [NSString stringWithUTF8String:path];
    NSRange r = [exe rangeOfString:@".app/Contents/MacOS/"];

    return r.location == NSNotFound ? nil : [exe substringToIndex:r.location + 4];
}

// the bundle's name, or the end of an app id such as org.gnome.Maps, or the X11 class as it is
static NSString *programName(Decorated *d)
{
    NSString *bundle = bundlePath(d->pid);
    NSArray *parts = [d->appID componentsSeparatedByString:@"."];
    char name[2 * MAXCOMLEN + 1] = "";

    if (bundle != nil) {
        NSString *own = [[[NSBundle bundleWithPath:bundle] infoDictionary] objectForKey:@"CFBundleName"];

        return [own isKindOfClass:[NSString class]] ? own : [[bundle lastPathComponent] stringByDeletingPathExtension];
    }
    if ([parts count] > 2 && [[parts lastObject] length] > 0)
        return [parts lastObject];
    if ([d->appID length] > 0)
        return d->appID;
    if (d->pid > 0 && proc_name(d->pid, name, sizeof(name)) > 0)
        return [NSString stringWithUTF8String:name] ?: @"";
    return [d->title length] > 0 ? d->title : NSLocalizedString(@"Untitled", @"");
}

// a file only the user can read, the notification carries its path instead of the pixels
static NSString *saveIcon(NSImage *image, int number)
{
    NSBitmapImageRep *rep = [[image representations] lastObject];
    NSData *png = [rep isKindOfClass:[NSBitmapImageRep class]] ? [rep representationUsingType:NSPNGFileType properties:nil] : nil;
    const char *dir = getenv("XDG_RUNTIME_DIR");
    static int serial;

    if (png == nil || dir == NULL)
        return nil;
    // a new name each time, the Dock sees by it that the icon changed
    NSString *path = [NSString stringWithFormat:@"%s/pddecor-icon-%d-%d.png", dir, number, ++serial];

    return [png writeToFile:path atomically:YES] ? path : nil;
}

// an installed icon with the program's name, for windows that bring none
static NSString *themeIcon(NSString *appID)
{
    if ([appID length] == 0 || [appID rangeOfString:@"/"].location != NSNotFound)
        return nil;
    for (NSString *size in @[ @"128x128", @"96x96", @"64x64", @"256x256", @"48x48" ]) {
        for (NSString *name in @[ appID, [appID lowercaseString] ]) {
            NSString *path = [NSString stringWithFormat:@"/usr/share/icons/hicolor/%@/apps/%@.png", size, name];

            if ([[NSFileManager defaultManager] fileExistsAtPath:path])
                return path;
        }
    }
    return nil;
}

static id<PDMenuServer> menuServer(void)
{
    static id proxy;
    static NSConnection *connection;

    if (proxy != nil && [connection isValid])
        return proxy;
    [proxy release];
    [connection release];
    proxy = nil;
    connection = [[NSConnection connectionWithRegisteredName:PDMenuServerName host:nil] retain];
    // a menu bar that hangs must not keep the title bars from being drawn
    [connection setRequestTimeout:1];
    [connection setReplyTimeout:1];
    if (connection != nil && [connection isValid]) {
        proxy = [[connection rootProxy] retain];
        [proxy setProtocolForProxy:@protocol(PDMenuServer)];
    }
    return proxy;
}

static NSDictionary *item(NSString *title, BOOL enabled, int state, NSArray *submenu)
{
    NSMutableDictionary *d = [NSMutableDictionary dictionaryWithObjectsAndKeys:title, @"title", @([title length] == 0),
        @"isSeparator", @(enabled), @"enabled", @(state), @"state", @"", @"keyEquivalent", @0, @"keyEquivalentModifierMask", nil];

    if (submenu != nil)
        [d setObject:@{ @"title": title, @"items": submenu } forKey:@"submenu"];
    return d;
}

// the order here is what activateMenuItemAtPath: counts by
enum { MenuProgram, MenuWindow };
enum { ItemMinimize, ItemZoom, ItemClose, ItemSeparator, ItemFirstWindow };

@implementation Program

- (id)init
{
    if ((self = [super init]) != nil)
        windows = [[NSMutableArray alloc] init];
    return self;
}

- (void)dealloc
{
    if (icon != nil && [icon rangeOfString:@"/pddecor-icon-"].location != NSNotFound)
        unlink([icon fileSystemRepresentation]);
    [key release];
    [name release];
    [icon release];
    [clientName release];
    [published release];
    [windows release];
    [super dealloc];
}

// windows in the order they opened, so the menu does not shuffle
- (NSArray *)ordered
{
    return [windows sortedArrayUsingComparator:^NSComparisonResult(Decorated *a, Decorated *b) {
        return a->wid < b->wid ? NSOrderedAscending : a->wid > b->wid ? NSOrderedDescending : NSOrderedSame;
    }];
}

- (NSNumber *)menuWindow
{
    return [NSNumber numberWithUnsignedLong:0x70000000ul + (unsigned)number];
}

- (NSArray *)menus
{
    Decorated *front = [windows count] > 0 ? windows[0] : nil;
    BOOL up = front != nil && !front->hidden;
    NSMutableArray *list = [NSMutableArray arrayWithObjects:item(NSLocalizedString(@"Minimize", @""), up, 0, nil),
        item(NSLocalizedString(@"Zoom", @""), up, 0, nil), item(NSLocalizedString(@"Close", @""), front != nil, 0, nil),
        item(@"", NO, 0, nil), nil];

    for (Decorated *d in [self ordered])
        [list addObject:item([d->title length] > 0 ? d->title : name, YES, d == front && d->active, nil)];
    return @[ item(name, YES, 0, @[ item([NSString stringWithFormat:NSLocalizedString(@"Quit %@", @""), name], YES, 0, nil) ]),
              item(NSLocalizedString(@"Window", @""), YES, 0, list) ];
}

- (void)publish:(BOOL)activate
{
    if (clientName == nil) {
        // the menu bar reads our pid from the front of the name, the number tells the programs apart
        NSString *client = [[NSString stringWithFormat:PDMenuClientNameFormat, getpid()] stringByAppendingFormat:@".%d", number];

        connection = [[NSConnection alloc] init];
        [connection setRootObject:self];
        if (![connection registerName:client]) {
            [connection release];
            connection = nil;
            return;
        }
        clientName = [client retain];
    }
    NSArray *menus = [self menus];
    NSString *now = [menus description];

    NS_DURING
        id<PDMenuServer> server = menuServer();

        if (server != nil && ![now isEqualToString:published]) {
            [server updateMenuForWindow:[self menuWindow] menuData:@{ @"title": name, @"items": menus } clientName:clientName];
            [published release];
            published = [now copy];
        }
        if (activate)
            [server activateClient:clientName forWindow:[self menuWindow]];
    NS_HANDLER
        // the menu bar asks again when it is back
        [published release];
        published = nil;
    NS_ENDHANDLER
}

- (void)withdraw
{
    if (clientName == nil)
        return;
    NS_DURING
        [menuServer() updateMenuForWindow:[self menuWindow] menuData:@{ @"title": name, @"items": @[] } clientName:clientName];
    NS_HANDLER
    NS_ENDHANDLER
    [connection registerName:nil];
    [connection invalidate];
    // it holds its root object
    [connection setRootObject:nil];
    [connection release];
    connection = nil;
}

- (void)activate
{
    if ([windows count] > 0)
        pd_decorator_v1_activate(decorator, ((Decorated *)windows[0])->wid);
    wl_display_flush(display);
}

- (void)quit
{
    for (Decorated *d in [NSArray arrayWithArray:windows])
        pd_decorator_v1_close(decorator, d->wid);
    wl_display_flush(display);
}

- (void)picked:(NSArray *)path
{
    int menu = [path count] == 2 ? [path[0] intValue] : -1, choice = [path count] == 2 ? [path[1] intValue] : -1;
    NSArray *ordered = [self ordered];
    Decorated *front = [windows count] > 0 ? windows[0] : nil;

    if (menu == MenuProgram && choice == 0) {
        [self quit];
    } else if (menu == MenuWindow && front != nil) {
        if (choice == ItemMinimize)
            pd_decorator_v1_minimize(decorator, front->wid);
        else if (choice == ItemZoom)
            pd_decorator_v1_zoom(decorator, front->wid);
        else if (choice == ItemClose)
            pd_decorator_v1_close(decorator, front->wid);
        else if (choice >= ItemFirstWindow && choice - ItemFirstWindow < (int)[ordered count])
            pd_decorator_v1_activate(decorator, ((Decorated *)ordered[choice - ItemFirstWindow])->wid);
    }
    wl_display_flush(display);
}

// these come in on the connection's own thread
- (oneway void)activateMenuItemAtPath:(NSArray *)indexPath forWindow:(NSNumber *)windowId
{
    NSArray *path = [NSArray arrayWithArray:indexPath];

    dispatch_async(dispatch_get_main_queue(), ^{ [self picked:path]; });
}

- (oneway void)activateApplicationFromDock
{
    dispatch_async(dispatch_get_main_queue(), ^{ [self activate]; });
}

- (oneway void)requestMenuUpdateForWindow:(NSNumber *)windowId
{
}

- (bycopy id)validateMenuStateForWindow:(NSNumber *)windowId
{
    return nil;
}

- (oneway void)activateStatusItem:(NSNumber *)itemId menuPath:(NSArray *)indexPath
{
}

- (bycopy id)menuForStatusItem:(NSNumber *)itemId
{
    return nil;
}

@end

// the Dock gets the whole list, many windows can change at once so it goes out when the queue is empty
static void postPrograms(void)
{
    static BOOL pending;

    if (pending)
        return;
    pending = YES;
    dispatch_async(dispatch_get_main_queue(), ^{
        NSMutableArray *list = [NSMutableArray array];

        pending = NO;
        for (Program *p in [[programs allValues] sortedArrayUsingComparator:^NSComparisonResult(Program *a, Program *b) {
                 return a->number < b->number ? NSOrderedAscending : NSOrderedDescending;
             }])
            [list addObject:@{ @"key": p->key, @"name": p->name, @"pid": @(p->pid), @"icon": p->icon ?: @"",
                               @"bundle": bundlePath(p->pid) ?: @"" }];
        [[NSDistributedNotificationCenter defaultCenter] postNotificationName:ForeignAppsChanged object:nil
                                                                     userInfo:@{ @"apps": list } deliverImmediately:YES];
    });
}

static void leaveProgram(Decorated *d)
{
    Program *p = d->program;

    if (p == nil)
        return;
    d->program = nil;
    [p->windows removeObjectIdenticalTo:d];
    if ([p->windows count] > 0) {
        [p publish:NO];
        return;
    }
    [p withdraw];
    [programs removeObjectForKey:p->key];
    postPrograms();
}

static void setProgramIcon(Program *p, Decorated *d)
{
    NSString *path = d->icon != nil ? saveIcon(d->icon, p->number) : p->icon == nil ? themeIcon(d->appID) : nil;

    if (path == nil)
        return;
    if (p->icon != nil && [p->icon rangeOfString:@"/pddecor-icon-"].location != NSNotFound)
        unlink([p->icon fileSystemRepresentation]);
    [p->icon release];
    p->icon = [path retain];
    postPrograms();
}

// windows with the same app id are one program, without one those of the same process are
static void joinProgram(Decorated *d)
{
    NSString *key = [d->appID length] > 0 ? [d->appID lowercaseString] : [NSString stringWithFormat:@"pid %d", d->pid];
    Program *p = programs[key];
    static int number;

    if (d->program != nil && d->program == p)
        return;
    leaveProgram(d);
    p = programs[key];
    if (p == nil) {
        p = [[[Program alloc] init] autorelease];
        p->key = [key copy];
        p->name = [programName(d) copy];
        p->number = ++number;
        p->pid = d->pid;
        programs[key] = p;
        postPrograms();
    }
    d->program = p;
    [p->windows addObject:d];
    if (d->icon != nil || p->icon == nil)
        setProgramIcon(p, d);
}

static void updateProgram(Decorated *d)
{
    BOOL came = d->active && !d->activated;

    joinProgram(d);
    d->activated = d->active;
    if (came) {
        [d retain];
        [d->program->windows removeObjectIdenticalTo:d];
        [d->program->windows insertObject:d atIndex:0];
        [d release];
    }
    [d->program publish:came];
}

static void on_window(void *data, struct pd_decorator_v1 *dec, uint32_t wid)
{
    Decorated *d = [[[Decorated alloc] init] autorelease];

    // a compositor from before version 2 only reports windows with a frame
    d->framed = YES;
    d->wid = wid;
    windows[@(wid)] = d;
}

static void on_title(void *data, struct pd_decorator_v1 *dec, uint32_t wid, const char *title)
{
    Decorated *d = find(wid);

    if (d == nil)
        return;
    [d->title release];
    d->title = [[NSString alloc] initWithUTF8String:title ?: ""];
}

static void on_width(void *data, struct pd_decorator_v1 *dec, uint32_t wid, uint32_t width)
{
    Decorated *d = find(wid);

    if (d != nil)
        d->width = width;
}

static void on_active(void *data, struct pd_decorator_v1 *dec, uint32_t wid, uint32_t active)
{
    Decorated *d = find(wid);

    if (d != nil)
        d->active = active != 0;
}

// a press on a window that kept the focus while the menu bar went to another program, say to the desktop
static void on_pressed(void *data, struct pd_decorator_v1 *dec, uint32_t wid)
{
    Decorated *d = find(wid);

    if (d != nil && d->active && d->program != nil)
        [d->program publish:YES];
}

static void on_done(void *data, struct pd_decorator_v1 *dec, uint32_t wid)
{
    Decorated *d = find(wid);

    if (d == nil)
        return;
    if (d->framed) {
        render(d);
    } else {
        // the compositor has dropped the strip
        [d->drawn release];
        d->drawn = nil;
    }
    updateProgram(d);
}

static void on_removed(void *data, struct pd_decorator_v1 *dec, uint32_t wid)
{
    Decorated *d = find(wid);

    if (d != nil)
        leaveProgram(d);
    [windows removeObjectForKey:@(wid)];
}

static void on_app(void *data, struct pd_decorator_v1 *dec, uint32_t wid, const char *appID, int32_t pid)
{
    Decorated *d = find(wid);

    if (d == nil)
        return;
    [d->appID release];
    d->appID = [[NSString alloc] initWithUTF8String:appID ?: ""];
    d->pid = pid;
}

static void on_framed(void *data, struct pd_decorator_v1 *dec, uint32_t wid, uint32_t framed)
{
    Decorated *d = find(wid);

    if (d != nil)
        d->framed = framed != 0;
}

static void on_hidden(void *data, struct pd_decorator_v1 *dec, uint32_t wid, uint32_t hidden)
{
    Decorated *d = find(wid);

    if (d != nil)
        d->hidden = hidden != 0;
}

static void on_icon(void *data, struct pd_decorator_v1 *dec, uint32_t wid, int32_t fd, uint32_t width, uint32_t height)
{
    Decorated *d = find(wid);
    size_t size = (size_t)width * height * 4;
    uint32_t *argb = d != nil && width > 0 && height > 0 && width <= 1024 && height <= 1024 ? malloc(size) : NULL;

    if (argb == NULL || pread(fd, argb, size, 0) != (ssize_t)size) {
        free(argb);
        close(fd);
        return;
    }
    close(fd);

    NSBitmapImageRep *rep = [[NSBitmapImageRep alloc] initWithBitmapDataPlanes:NULL pixelsWide:width pixelsHigh:height
        bitsPerSample:8 samplesPerPixel:4 hasAlpha:YES isPlanar:NO colorSpaceName:NSDeviceRGBColorSpace
        bytesPerRow:(int)width * 4 bitsPerPixel:32];
    unsigned char *out = [rep bitmapData];

    // a bitmap's alpha is multiplied in, the window's is not
    for (size_t i = 0; out != NULL && i < (size_t)width * height; i++) {
        uint32_t a = argb[i] >> 24;

        out[4 * i] = (argb[i] >> 16 & 0xff) * a / 255;
        out[4 * i + 1] = (argb[i] >> 8 & 0xff) * a / 255;
        out[4 * i + 2] = (argb[i] & 0xff) * a / 255;
        out[4 * i + 3] = a;
    }
    free(argb);
    [d->icon release];
    d->icon = [[NSImage alloc] initWithSize:NSMakeSize(width, height)];
    [d->icon addRepresentation:rep];
    [rep release];
    if (d->program != nil)
        setProgramIcon(d->program, d);
}

static const struct pd_decorator_v1_listener decorator_listener = {
    on_window, on_title, on_width, on_active, on_done, on_removed, on_app, on_framed, on_hidden, on_icon, on_pressed,
};

static void global(void *data, struct wl_registry *registry, uint32_t name, const char *interface, uint32_t version)
{
    if (strcmp(interface, wl_shm_interface.name) == 0)
        shm = wl_registry_bind(registry, name, &wl_shm_interface, 1);
    else if (strcmp(interface, pd_decorator_v1_interface.name) == 0)
        decorator = wl_registry_bind(registry, name, &pd_decorator_v1_interface, version < 2 ? version : 2);
}

static void global_remove(void *data, struct wl_registry *registry, uint32_t name)
{
}

static const struct wl_registry_listener registry_listener = { global, global_remove };

@interface Decor : NSObject <NSApplicationDelegate>
@end

@implementation Decor

// a change of appearance redraws every strip
- (void)themeChanged:(NSNotification *)note
{
    for (Decorated *d in [windows allValues]) {
        [d->drawn release];
        d->drawn = nil;
        if (d->framed)
            render(d);
    }
}

- (void)menuBarStarted:(NSNotification *)note
{
    for (Program *p in [programs allValues]) {
        [p->published release];
        p->published = nil;
        [p publish:[p->windows count] > 0 && ((Decorated *)p->windows[0])->active];
    }
}

- (void)dockAsks:(NSNotification *)note
{
    postPrograms();
}

- (void)dockActivates:(NSNotification *)note
{
    id key = [[note userInfo] objectForKey:@"key"];

    if ([key isKindOfClass:[NSString class]])
        [(Program *)programs[key] activate];
}

- (void)dockQuits:(NSNotification *)note
{
    id key = [[note userInfo] objectForKey:@"key"];

    if ([key isKindOfClass:[NSString class]])
        [(Program *)programs[key] quit];
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSDistributedNotificationCenter *center = [NSDistributedNotificationCenter defaultCenter];

    [center addObserver:self selector:@selector(themeChanged:) name:@"AppleInterfaceThemeChangedNotification" object:nil];
    [center addObserver:self selector:@selector(menuBarStarted:) name:PDMenuServerStartedNotification object:nil];
    [center addObserver:self selector:@selector(dockAsks:) name:ForeignAppsRequest object:nil];
    [center addObserver:self selector:@selector(dockActivates:) name:ForeignAppsActivate object:nil];
    [center addObserver:self selector:@selector(dockQuits:) name:ForeignAppsQuit object:nil];
    // a new PDTheme changes the colours and the measurements, NSInterfaceTheme has switched by the time this runs
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(themeChanged:)
                                                 name:NSInterfaceThemeDidChangeNotification object:nil];
    dispatch_source_t src = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)wl_display_get_fd(display), 0,
                                                   dispatch_get_main_queue());
    dispatch_source_set_event_handler(src, ^{
        if (wl_display_dispatch(display) < 0)
            exit(1);
        wl_display_flush(display);
    });
    dispatch_resume(src);
    wl_display_flush(display);
}

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    struct wl_registry *registry;

    // the session starts this alongside the compositor, so the display may not be listening yet
    for (int i = 0; i < 80 && (display = wl_display_connect(NULL)) == NULL; i++)
        usleep(250000);
    if (display == NULL) {
        fprintf(stderr, "pddecor: no wayland display\n");
        return 1;
    }
    registry = wl_display_get_registry(display);
    wl_registry_add_listener(registry, &registry_listener, NULL);
    wl_display_roundtrip(display);
    if (decorator == NULL || shm == NULL) {
        fprintf(stderr, "pddecor: the compositor has no pd_decorator_v1\n");
        return 1;
    }
    windows = [[NSMutableDictionary alloc] init];
    programs = [[NSMutableDictionary alloc] init];
    pd_decorator_v1_add_listener(decorator, &decorator_listener, NULL);
    wl_display_roundtrip(display);

    NSApplication *app = [NSApplication sharedApplication];
    Decor *delegate = [[Decor alloc] init];
    // a helper with no windows, kept out of the Dock and the menu bar
    [app setActivationPolicy:NSApplicationActivationPolicyAccessory];
    [app setDelegate:delegate];
    [app run];
    [pool release];
    return 0;
}
