/*
 * main.m - MenuBar: the system menu bar, showing the menus of the app in front.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <dispatch/dispatch.h>
#include <pthread.h>
#import <AppKit/AppKit.h>
#import <AppKit/NSInterfaceTheme.h>
#import "PDMenuServer.h"
#import "MenuBarView.h"
#import "PDAccessibilityState.h"
#import "StickyKeys.h"
#include <dlfcn.h>
#include <errno.h>
#include <dispatch/dispatch.h>
#include <pthread.h>
#include <stdint.h>
#if __has_include(<notify.h>)
#include <notify.h>
#else
// libSystem exports notify(3) but this sdk does not ship its header
#define NOTIFY_STATUS_OK 0
uint32_t notify_post(const char *name);
uint32_t notify_register_check(const char *name, int *out_token);
uint32_t notify_register_file_descriptor(const char *name, int *notify_fd, int flags, int *out_token);
uint32_t notify_set_state(int token, uint64_t state64);
uint32_t notify_get_state(int token, uint64_t *state64);
uint32_t notify_cancel(int token);
uint32_t notify_check(int token, int *check);
uint32_t notify_register_dispatch(const char *name, int *out_token, dispatch_queue_t queue, void (^handler)(int token));
#endif
#include <execinfo.h>
#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/sysctl.h>
#include <sys/ucontext.h>
#include <unistd.h>

@interface NSMenu (PDCancelTracking)
+ (void)_pdCancelTracking;
@end

@interface NSWindow (PDBlur)
- (void)_setBackgroundBlurInset:(CGFloat)inset radius:(CGFloat)radius;
@end

// the server keeps each client's published menu and shows the one whose window has focus
@interface MenuBarServer : NSObject <PDMenuServer, MenuBarViewDelegate> {
    NSConnection *_connection;
    NSMutableDictionary *_menus;
    NSMutableDictionary *_windows;
    NSString *_active;
    NSNumber *_activeWindow;
    // Finder's client, whose menus the bar shows when no other app is in front, as on macOS
    NSString *_finder;
    // each client's status items, and the clients in the order their first item came
    NSMutableDictionary *_statusItems;
    NSMutableArray *_statusOrder;
    NSWindow *_window;
    MenuBarView *_view;
    NSTimer *_clock;
    int _lookoutToken;
}
@end

@implementation MenuBarServer

// spans the top of the main screen, retried until the compositor has reported its size
- (void)placeBar:(NSTimer *)timer
{
    NSRect screen = [[NSScreen mainScreen] frame];

    if (NSWidth(screen) < 100) {
        [NSTimer scheduledTimerWithTimeInterval:0.25 target:self selector:@selector(placeBar:) userInfo:nil repeats:NO];
        return;
    }
    NSLog(@"MenuBar: screen %@", NSStringFromRect(screen));
    [_window setFrame:NSMakeRect(NSMinX(screen), NSMaxY(screen) - MenuBarHeight, NSWidth(screen), MenuBarHeight) display:YES];
    [_window orderFront:nil];
    [_window _setBackgroundBlurInset:0 radius:0];
}

// the compositor starts with rounded, shadowed windows, a login applies the saved choice
static void pushWindowStyle(void)
{
    NSUserDefaults *defaults = [NSUserDefaults standardUserDefaults];
    id round = [defaults objectForKey:@"PDWindowRoundedCorners"], shadow = [defaults objectForKey:@"PDWindowShadows"];
    id size = [defaults objectForKey:@"PDWindowShadowSize"];
    uint64_t style = (round && ![round boolValue] ? 1 : 0) | (shadow && ![shadow boolValue] ? 2 : 0);

    // blur, offset and alpha in bytes 1 to 3, as Settings' PDPushWindowStyle writes them
    if ([size isEqual:@"Subtle"])
        style |= (16ull << 8) | (5ull << 16) | (55ull << 24);
    else if ([size isEqual:@"Strong"])
        style |= (40ull << 8) | (14ull << 16) | (150ull << 24);
    int token;

    // a theme with square windows squares the compositor's corners too
    if (PDThemeMetric(@"windowCornerRadius") <= 0)
        style |= 1;
    // and windowFlat takes the shadows away
    if (PDThemeMetric(@"windowFlat") > 0)
        style |= 2;
    // pushed even when it is the default, a theme the last session had may have changed it
    if (notify_register_check("org.puredarwin.WindowServer.windowstyle", &token) != NOTIFY_STATUS_OK)
        return;
    notify_set_state(token, style);
    notify_post("org.puredarwin.WindowServer.windowstyle");
    notify_cancel(token);
}

// the compositor outlives a login and may hold the last person's choices, so theirs are sent even when none is on
static void pushAccessibility(void)
{
    uint64_t state = PDAccessibilityState(), old = 0;
    int token;

    if (notify_register_check(PDAccessibilityStateName, &token) != NOTIFY_STATUS_OK)
        return;
    notify_get_state(token, &old);
    if (state != old) {
        notify_set_state(token, state);
        notify_post(PDAccessibilityStateName);
    }
    notify_cancel(token);
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSRect frame = NSMakeRect(0, 0, 1024, MenuBarHeight);

    pushWindowStyle();
    pushAccessibility();

    // a display mode change moves the screen edges
    [[NSNotificationCenter defaultCenter] addObserver:self selector:@selector(placeBar:)
                                                 name:NSApplicationDidChangeScreenParametersNotification object:nil];
    _menus = [[NSMutableDictionary alloc] init];
    _windows = [[NSMutableDictionary alloc] init];
    _statusItems = [[NSMutableDictionary alloc] init];
    _statusOrder = [[NSMutableArray alloc] init];

    _window = [[NSWindow alloc] initWithContentRect:frame
                                          styleMask:NSBorderlessWindowMask
                                            backing:NSBackingStoreBuffered
                                              defer:NO];
    [_window setLevel:NSMainMenuWindowLevel];
    // translucent over a blurred desktop, as in the demo
    [_window setOpaque:NO];
    [_window setBackgroundColor:[NSColor clearColor]];
    _view = [[MenuBarView alloc] initWithFrame:NSMakeRect(0, 0, NSWidth(frame), MenuBarHeight)];
    [_view setDelegate:self];
    [_view setAutoresizingMask:NSViewWidthSizable];
    [_window setContentView:_view];
    [self placeBar:nil];

    _connection = [[NSConnection alloc] init];
    [_connection setRootObject:self];
    if (![_connection registerName:PDMenuServerName])
        NSLog(@"MenuBar: could not register %@", PDMenuServerName);
    else {
        NSLog(@"MenuBar: serving %@", PDMenuServerName);
        [[NSDistributedNotificationCenter defaultCenter] postNotificationName:PDMenuServerStartedNotification
                                                                       object:nil userInfo:nil deliverImmediately:YES];
    }

    _clock = [[NSTimer scheduledTimerWithTimeInterval:10 target:_view selector:@selector(tick:)
                                             userInfo:nil repeats:YES] retain];
    [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(dropExitedClients:) userInfo:nil repeats:YES];

    PDWatchStickyKeys();

    int token;

    // the compositor posts it for Control-F2 once keyboard navigation is on
    notify_register_dispatch("org.puredarwin.MenuBar.keyboard", &token, dispatch_get_main_queue(), ^(int t) { [_view toggleKeys]; });

    // the compositor posts this for Command-Space. notify_check reads shared memory, so a tenth of a
    // second costs next to nothing
    // the first notify_check after registering always reports a post, so it is read once here, or Lookout
    // would open at every login
    if (notify_register_check("org.puredarwin.lookout.toggle", &_lookoutToken) == NOTIFY_STATUS_OK) {
        int first = 0;

        notify_check(_lookoutToken, &first);
        [NSTimer scheduledTimerWithTimeInterval:0.1 target:self selector:@selector(checkLookoutShortcut:)
                                       userInfo:nil repeats:YES];
    }
}

- (void)checkLookoutShortcut:(NSTimer *)timer
{
    int posted = 0;

    if (notify_check(_lookoutToken, &posted) == NOTIFY_STATUS_OK && posted)
        [_view toggleLookout];
}

static pid_t clientPID(NSString *client)
{
    NSString *prefix = [PDMenuClientNameFormat stringByReplacingOccurrencesOfString:@"%d" withString:@""];

    return [client hasPrefix:prefix] ? (pid_t)[[client substringFromIndex:[prefix length]] intValue] : 0;
}

// the process behind a client, NO once it has exited, a zombie its parent has not reaped yet included
static BOOL clientProcess(NSString *client, struct kinfo_proc *info)
{
    pid_t pid = clientPID(client);
    int mib[4] = { CTL_KERN, KERN_PROC, KERN_PROC_PID, (int)pid };
    size_t size = sizeof(*info);

    if (pid <= 0)
        return NO;
    memset(info, 0, sizeof(*info));
    if (sysctl(mib, 4, info, &size, NULL, 0) != 0)
        return errno != ESRCH;
    return size == sizeof(*info) && info->kp_proc.p_pid == pid && info->kp_proc.p_stat != SZOMB;
}

static BOOL clientIsFinder(NSString *client)
{
    struct kinfo_proc info;

    return clientProcess(client, &info) && strcmp(info.kp_proc.p_comm, "Finder") == 0;
}

// with no app in front the bar shows Finder's menus, the desktop's owner, rather than nothing
- (void)fallBackToFinder
{
    [_active release];
    [_activeWindow release];
    _active = nil;
    _activeWindow = nil;
    if (_finder != nil && [_menus objectForKey:_finder] != nil) {
        _active = [_finder copy];
        _activeWindow = [[[_windows allKeysForObject:_finder] lastObject] retain];
    }
    [self showActive];
}

- (void)showStatusItems
{
    NSMutableArray *all = [NSMutableArray array];

    for (NSString *client in _statusOrder) {
        for (NSDictionary *item in [_statusItems objectForKey:client]) {
            NSMutableDictionary *d = [[item mutableCopy] autorelease];

            [d setObject:client forKey:@"client"];
            [all addObject:d];
        }
    }
    [_view setStatusItems:all];
}

- (void)dropClient:(NSString *)client
{
    [client retain];
    if ([_statusItems objectForKey:client] != nil) {
        [_statusItems removeObjectForKey:client];
        [_statusOrder removeObject:client];
        [self showStatusItems];
    }
    [_menus removeObjectForKey:client];
    [_windows removeObjectsForKeys:[_windows allKeysForObject:client]];
    if ([_finder isEqualToString:client]) {
        [_finder release];
        _finder = nil;
    }
    if ([_active isEqualToString:client])
        [self fallBackToFinder];
    [client release];
}

// an app that exits without a word, quit, killed or crashed, takes its menus with it
- (void)dropExitedClients:(NSTimer *)timer
{
    NSMutableSet *clients = [NSMutableSet setWithArray:[_menus allKeys]];

    // an agent may have status items and no menus
    [clients addObjectsFromArray:_statusOrder];
    for (NSString *client in clients) {
        struct kinfo_proc info;

        if (clientPID(client) <= 0 || clientProcess(client, &info))
            continue;
        [self dropClient:client];
    }
}

- (void)showActive
{
    [_view setMenuData:_active ? [_menus objectForKey:_active] : nil];
}

// distributed objects calls arrive on the connection's queue, the bar draws on the main thread,
// so the menus change there. Swapping them mid-draw indexed a shorter array (CFArray HALT)
- (oneway void)updateMenuForWindow:(bycopy NSNumber *)windowId
                          menuData:(bycopy NSDictionary *)menuData
                        clientName:(bycopy NSString *)clientName
{
    // the connection delivers on its own thread, the menus and the bar belong to the main one
    if (!pthread_main_np()) {
        dispatch_async(dispatch_get_main_queue(), ^{ [self updateMenuForWindow:windowId menuData:menuData clientName:clientName]; });
        return;
    }
    if (clientName == nil || menuData == nil)
        return;
    // pddecor, which speaks for programs that are not AppKit's, takes a menu back this way
    if ([[menuData objectForKey:@"items"] count] == 0) {
        [self dropClient:clientName];
        return;
    }
    BOOL first = [_menus objectForKey:clientName] == nil;
    BOOL finder = first && clientIsFinder(clientName);

    NSLog(@"MenuBar: %@ published %lu menus", clientName, (unsigned long)[[menuData objectForKey:@"items"] count]);
    [_menus setObject:menuData forKey:clientName];
    [_windows setObject:clientName forKey:windowId];
    if (finder) {
        [_finder release];
        _finder = [clientName copy];
    }

    // an app just launched comes to the front as on macOS, its own focus message may be late or lost,
    // Finder only takes an empty bar
    if (_active == nil || (first && !finder)) {
        [_active release];
        [_activeWindow release];
        _active = [clientName copy];
        _activeWindow = [windowId retain];
    }
    if ([_active isEqualToString:clientName])
        [self showActive];
}

- (oneway void)updateStatusItems:(bycopy NSArray *)items clientName:(bycopy NSString *)clientName
{
    if (!pthread_main_np()) {
        dispatch_async(dispatch_get_main_queue(), ^{ [self updateStatusItems:items clientName:clientName]; });
        return;
    }
    if (clientName == nil || ![items isKindOfClass:[NSArray class]])
        return;
    NSLog(@"MenuBar: %@ has %lu status items", clientName, (unsigned long)[items count]);
    if ([items count] == 0) {
        [_statusItems removeObjectForKey:clientName];
        [_statusOrder removeObject:clientName];
    } else {
        if ([_statusItems objectForKey:clientName] == nil)
            [_statusOrder addObject:clientName];
        [_statusItems setObject:items forKey:clientName];
    }
    [self showStatusItems];
}

- (id)statusClient:(NSDictionary *)item
{
    NSConnection *connection = [NSConnection connectionWithRegisteredName:[item objectForKey:@"client"] host:nil];
    id client;

    // an app that hangs must not hang the bar
    [connection setRequestTimeout:1];
    [connection setReplyTimeout:1];
    client = [connection rootProxy];
    [client setProtocolForProxy:@protocol(PDMenuClient)];
    return client;
}

// asked when the menu opens, so a delegate that fills it lazily has done so, the published one if the app does not answer
- (NSDictionary *)menuBarView:(MenuBarView *)view menuForStatusItem:(NSDictionary *)item
{
    id menu = nil;

    NS_DURING
        menu = [(id<PDMenuClient>)[self statusClient:item] menuForStatusItem:[item objectForKey:@"id"]];
    NS_HANDLER
        menu = nil;
    NS_ENDHANDLER
    return [menu isKindOfClass:[NSDictionary class]] ? menu : nil;
}

- (void)menuBarView:(MenuBarView *)view activateStatusItem:(NSDictionary *)item path:(NSArray *)path
{
    NSString *client = [item objectForKey:@"client"];

    NS_DURING
        [(id<PDMenuClient>)[self statusClient:item] activateStatusItem:[item objectForKey:@"id"] menuPath:path];
    NS_HANDLER
        [self dropClient:client];
    NS_ENDHANDLER
}

- (oneway void)activateClient:(bycopy NSString *)clientName forWindow:(bycopy NSNumber *)windowId
{
    if (!pthread_main_np()) {
        // the open menu's tracking loop polls this flag, so it closes without waiting for the main queue
        [NSMenu _pdCancelTracking];
        dispatch_async(dispatch_get_main_queue(), ^{ [self activateClient:clientName forWindow:windowId]; });
        return;
    }
    // a click in another app's window ends any open menu, as on macOS
    [NSMenu _pdCancelTracking];
    if (clientName == nil || [_active isEqualToString:clientName])
        return;
    [_active release];
    [_activeWindow release];
    _active = [clientName copy];
    _activeWindow = [windowId retain];
    [self showActive];
}

// the clicked item is sent back to its app, which runs the action itself
- (void)menuBarView:(MenuBarView *)view pickedPath:(NSArray *)path
{
    id client;

    if (_active == nil)
        return;
    NS_DURING
        client = [NSConnection rootProxyForConnectionWithRegisteredName:_active host:nil];
        [client setProtocolForProxy:@protocol(PDMenuClient)];
        [(id<PDMenuClient>)client activateMenuItemAtPath:path forWindow:_activeWindow];
    NS_HANDLER
        // the app has gone, so drop its menus
        [self dropClient:_active];
    NS_ENDHANDLER
}

@end

// a crash prints where it happened, the kernel alone only reports the signal
static void crashed(int sig, siginfo_t *info, void *context)
{
    void *frames[48];
    int count = backtrace(frames, 48);

    ucontext_t *uc = context;
    // glibc keeps the registers in an array, Darwin in the thread state
#if defined(__linux__)
    void *pc = (void *)uc->uc_mcontext.gregs[REG_RIP];
#elif defined(__x86_64__)
    void *pc = (void *)uc->uc_mcontext->__ss.__rip;
#else
    // arm64 names them pc and fp
    void *pc = (void *)uc->uc_mcontext->__ss.__pc;
#endif
    Dl_info at;

    fprintf(stderr, "MenuBar: signal %d at %p\n", sig, info->si_addr);
    // the faulting instruction first, the backtrace below may not survive a corrupted stack
    if (dladdr(pc, &at) && at.dli_sname != NULL)
        fprintf(stderr, "  pc %s + %ld (%s)\n", at.dli_sname, (long)((char *)pc - (char *)at.dli_saddr), at.dli_fname);
    else
        fprintf(stderr, "  pc %p\n", pc);
    // callers from the saved frame pointers
#if defined(__linux__)
    void **fp = (void **)uc->uc_mcontext.gregs[REG_RBP];
#elif defined(__x86_64__)
    void **fp = (void **)uc->uc_mcontext->__ss.__rbp;
#else
    void **fp = (void **)uc->uc_mcontext->__ss.__fp;
#endif

    for (int i = 0; i < 16 && fp != NULL && ((uintptr_t)fp & 7) == 0; i++) {
        void *ret = fp[1];

        if (dladdr(ret, &at) && at.dli_sname != NULL)
            fprintf(stderr, "  fp%-2d %s + %ld\n", i, at.dli_sname, (long)((char *)ret - (char *)at.dli_saddr));
        else
            fprintf(stderr, "  fp%-2d %p\n", i, ret);
        if ((void **)fp[0] <= fp)
            break;
        fp = (void **)fp[0];
    }
    fflush(stderr);
    for (int i = 0; i < count; i++) {
        Dl_info where;

        if (dladdr(frames[i], &where) && where.dli_sname != NULL)
            fprintf(stderr, "  %2d %s + %ld (%s)\n", i, where.dli_sname, (long)((char *)frames[i] - (char *)where.dli_saddr),
                    where.dli_fname ? where.dli_fname : "?");
        else
            fprintf(stderr, "  %2d %p\n", i, frames[i]);
    }
    signal(sig, SIG_DFL);
    raise(sig);
}

int main(int argc, const char *argv[])
{
    struct sigaction action = { 0 };
    // its own stack, so a stack overflow can still be reported
    stack_t altstack = { .ss_sp = malloc(1 << 16), .ss_size = 1 << 16 };

    sigaltstack(&altstack, NULL);
    action.sa_sigaction = crashed;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigaction(SIGSEGV, &action, NULL);
    sigaction(SIGBUS, &action, NULL);
    sigaction(SIGABRT, &action, NULL);
    // CF's HALT and __builtin_trap raise SIGILL, they were the crashes that went unreported
    sigaction(SIGILL, &action, NULL);
    sigaction(SIGTRAP, &action, NULL);
    sigaction(SIGFPE, &action, NULL);
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    MenuBarServer *server;

    [NSApplication sharedApplication];
    server = [[MenuBarServer alloc] init];
    [NSApp setDelegate:server];
    [NSApp run];
    [pool release];
    return 0;
}
