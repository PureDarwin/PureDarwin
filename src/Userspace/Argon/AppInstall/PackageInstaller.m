// PackageInstaller.m - the window that installs a .pkg through installer(8), as root with an administrator's password
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

#include "pdai.h"
#include "sha.h"

extern char **environ;

@interface PackageInstaller : NSObject {
    NSWindow *_window;
    NSTextField *_title;
    NSTextField *_status;
    NSTextView *_log;
    NSButton *_button;
    NSString *_package;
    NSMutableData *_pending;
    NSString *_digest;
    dispatch_group_t _hashing;
    dispatch_source_t _source;
    pid_t _pid;
    BOOL _busy, _done;
}
@end

@implementation PackageInstaller

static NSTextField *label(NSRect frame, CGFloat size, BOOL bold)
{
    NSTextField *t = [[[NSTextField alloc] initWithFrame:frame] autorelease];

    [t setEditable:NO];
    [t setBordered:NO];
    [t setDrawsBackground:NO];
    [t setFont:bold ? [NSFont boldSystemFontOfSize:size] : [NSFont systemFontOfSize:size]];
    return t;
}

- (void)makeWindow
{
    NSView *content;
    NSScrollView *scroll;

    _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, 620, 420)
                                          styleMask:NSTitledWindowMask | NSClosableWindowMask | NSMiniaturizableWindowMask
                                            backing:NSBackingStoreBuffered
                                              defer:NO];
    [_window setTitle:NSLocalizedString(@"Installer", @"")];
    content = [_window contentView];

    _title = label(NSMakeRect(20, 370, 580, 28), 18, YES);
    [content addSubview:_title];
    _status = label(NSMakeRect(20, 342, 580, 20), 13, NO);
    [content addSubview:_status];

    scroll = [[[NSScrollView alloc] initWithFrame:NSMakeRect(20, 64, 580, 266)] autorelease];
    [scroll setHasVerticalScroller:YES];
    [scroll setBorderType:NSBezelBorder];
    _log = [[[NSTextView alloc] initWithFrame:NSMakeRect(0, 0, 562, 266)] autorelease];
    [_log setEditable:NO];
    [_log setFont:[NSFont userFixedPitchFontOfSize:11]];
    [scroll setDocumentView:_log];
    [content addSubview:scroll];

    _button = [[[NSButton alloc] initWithFrame:NSMakeRect(480, 16, 120, 32)] autorelease];
    [_button setBezelStyle:NSRoundedBezelStyle];
    [_button setTarget:self];
    [_button setAction:@selector(buttonPressed:)];
    [content addSubview:_button];
    [_window center];
}

// the SHA-256 of what the file holds now, NULL when it can't be read
static NSString *digestOf(NSString *path)
{
    static const char hex[] = "0123456789abcdef";
    char text[PDAI_DIGEST_LEN + 1] = "";
    uint8_t sum[32];
    struct sha h;
    ssize_t n;
    int fd = open([path fileSystemRepresentation], O_RDONLY);
    char *buf = malloc(1 << 20);

    if (fd < 0 || buf == NULL) {
        free(buf);
        if (fd >= 0)
            close(fd);
        return nil;
    }
    shaInit(&h, 256);
    while ((n = read(fd, buf, 1 << 20)) > 0)
        shaUpdate(&h, buf, (size_t)n);
    close(fd);
    free(buf);
    if (n < 0)
        return nil;
    shaFinal(&h, sum);
    for (int i = 0; i < 32; i++) {
        text[2 * i] = hex[sum[i] >> 4];
        text[2 * i + 1] = hex[sum[i] & 15];
    }
    return [NSString stringWithUTF8String:text];
}

// the package is what it holds when it is opened here: the password is asked for that content, and the root helper
// installs nothing else, so a file changed later is refused
- (void)rememberContent
{
    NSString *path = [[_package copy] autorelease];

    if (_hashing == NULL)
        _hashing = dispatch_group_create();
    [_digest release];
    _digest = nil;
    dispatch_group_async(_hashing, dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        @autoreleasepool {
            NSString *digest = [digestOf(path) retain];

            dispatch_async(dispatch_get_main_queue(), ^{
                if ([path isEqualToString:_package]) {
                    [_digest release];
                    _digest = [digest retain];
                }
                [digest release];
            });
        }
    });
}

- (void)showPackage:(NSString *)path
{
    if (_busy)
        return;
    [_package release];
    _package = [path retain];
    _done = NO;
    [_title setStringValue:[NSString stringWithFormat:NSLocalizedString(@"Install “%@”", @""),
                                        [[path lastPathComponent] stringByDeletingPathExtension]]];
    [_status setStringValue:NSLocalizedString(@"This package will be installed on the startup disk.", @"")];
    [_log setString:@""];
    [_button setTitle:NSLocalizedString(@"Install", @"")];
    [_button setEnabled:YES];
    [self rememberContent];
    [_window makeKeyAndOrderFront:nil];
}

// output comes in pieces that may end inside a character, the rest of it is in the next one
- (void)appendBytes:(const void *)bytes length:(size_t)length
{
    if (_pending == nil)
        _pending = [[NSMutableData alloc] init];
    [_pending appendBytes:bytes length:length];
    for (NSUInteger cut = 0; cut < 4 && cut < [_pending length]; cut++) {
        NSUInteger n = [_pending length] - cut;
        NSString *text = [[[NSString alloc] initWithBytes:[_pending bytes] length:n encoding:NSUTF8StringEncoding] autorelease];

        if (text != nil) {
            [self append:text];
            [_pending replaceBytesInRange:NSMakeRange(0, n) withBytes:NULL length:0];
            return;
        }
    }
    // not UTF-8 at all, shown byte for byte
    if ([_pending length] >= 4) {
        [self append:[[[NSString alloc] initWithData:_pending encoding:NSISOLatin1StringEncoding] autorelease]];
        [_pending setLength:0];
    }
}

- (void)append:(NSString *)text
{
    [[_log textStorage] appendAttributedString:[[[NSAttributedString alloc] initWithString:text] autorelease]];
    [_log scrollRangeToVisible:NSMakeRange([[_log string] length], 0)];
}

- (void)finished:(int)status
{
    _done = YES;
    _busy = NO;
    _pid = 0;
    [_status setStringValue:status == 0 ? NSLocalizedString(@"The installation was completed successfully.", @"")
                                        : NSLocalizedString(@"The installation failed.", @"")];
    [_button setTitle:NSLocalizedString(@"Close", @"")];
    [_button setEnabled:YES];
    // the window was closed while the install ran
    if (![_window isVisible] && ![_window isMiniaturized])
        [NSApp terminate:nil];
}

// nothing was installed, the person may try again
- (void)stopped:(NSString *)why
{
    _busy = NO;
    [_status setStringValue:why];
    [_button setEnabled:YES];
    if (![_window isVisible] && ![_window isMiniaturized])
        [NSApp terminate:nil];
}

static void installerOutput(void *ctx, const char *text, size_t len)
{
    PackageInstaller *me = ctx;
    NSData *data = [[NSData alloc] initWithBytes:text length:len];

    dispatch_async(dispatch_get_main_queue(), ^{
        [me appendBytes:[data bytes] length:[data length]];
        [data release];
    });
}

// the helper's result, on the main thread
- (void)helperEnded:(int)err opened:(BOOL)opened
{
    if (err == 0 || err == PDAI_EINSTALLER) {
        [self finished:err];
        return;
    }
    switch (err) {
    case ECANCELED:
        [self stopped:NSLocalizedString(@"The installation was cancelled. Nothing was installed.", @"")];
        break;
    case EAUTH:
        [self stopped:NSLocalizedString(@"An administrator's password is needed. Nothing was installed.", @"")];
        break;
    case ESTALE:
        [self stopped:NSLocalizedString(@"The package changed after it was opened. Nothing was installed.", @"")];
        [self rememberContent];
        break;
    case EBUSY:
        [self stopped:NSLocalizedString(@"Another package is being installed. Try again when it is done.", @"")];
        break;
    default:
        [self append:[NSString stringWithFormat:@"installer: %s\n", strerror(err)]];
        // a helper that went away in the middle may have written files already
        if (opened && err == ENXIO)
            [self finished:err];
        else
            [self stopped:NSLocalizedString(@"The package could not be installed.", @"")];
    }
}

// asks for an administrator's password and has the root helper run installer(8), everything that waits is off the
// main thread
- (void)installWithHelper
{
    _busy = YES;
    [_button setEnabled:NO];
    [_log setString:@""];
    [_pending setLength:0];
    [_status setStringValue:NSLocalizedString(@"Waiting for an administrator's password…", @"")];
    dispatch_group_notify(_hashing, dispatch_get_main_queue(), ^{
        // the digest is set by a block queued before this one
        NSString *path = [_package copy], *digest = [_digest copy];

        if (digest == nil) {
            [path release];
            [self rememberContent];
            [self stopped:NSLocalizedString(@"The package can't be read.", @"")];
            return;
        }
        dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
            @autoreleasepool {
                pdai_session *session = NULL;
                int err = pdai_open_package(&session, [digest UTF8String]);
                BOOL opened = err == 0;

                if (opened) {
                    dispatch_async(dispatch_get_main_queue(), ^{
                        [_status setStringValue:NSLocalizedString(@"Installing…", @"")];
                    });
                    err = pdai_install(session, [path fileSystemRepresentation], [digest UTF8String], installerOutput, self);
                    pdai_close(session);
                }
                dispatch_async(dispatch_get_main_queue(), ^{
                    [self helperEnded:err opened:opened];
                });
                [path release];
                [digest release];
            }
        });
    });
}

- (void)install
{
    if (geteuid() == 0)
        [self installDirectly];
    else
        [self installWithHelper];
}

// for an Installer that is root already
- (void)installDirectly
{
    int fds[2];
    posix_spawn_file_actions_t fa;
    const char *argv[] = { "/usr/sbin/installer", "-pkg", [_package fileSystemRepresentation], "-target", "/", NULL };

    if (pipe(fds) != 0)
        return;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
    posix_spawn_file_actions_adddup2(&fa, fds[1], 2);
    posix_spawn_file_actions_addclose(&fa, fds[0]);
    if (posix_spawn(&_pid, argv[0], &fa, NULL, (char *const *)argv, environ) != 0) {
        posix_spawn_file_actions_destroy(&fa);
        close(fds[0]);
        close(fds[1]);
        [self append:@"installer could not be started\n"];
        [self finished:1];
        return;
    }
    posix_spawn_file_actions_destroy(&fa);
    close(fds[1]);
    _busy = YES;
    [_button setEnabled:NO];
    [_status setStringValue:NSLocalizedString(@"Installing…", @"")];

    int fd = fds[0];
    _source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)fd, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(_source, ^{
        char buf[4096];
        ssize_t n = read(fd, buf, sizeof(buf));

        if (n > 0) {
            [self appendBytes:buf length:(size_t)n];
            return;
        }
        int status = 1;
        waitpid(_pid, &status, 0);
        dispatch_source_cancel(_source);
        dispatch_release(_source);
        _source = NULL;
        close(fd);
        [self finished:WIFEXITED(status) ? WEXITSTATUS(status) : 1];
    });
    dispatch_resume(_source);
}

- (void)buttonPressed:(id)sender
{
    if (_done)
        [NSApp terminate:nil];
    else
        [self install];
}

- (BOOL)application:(NSApplication *)app openFile:(NSString *)path
{
    if (_window == nil)
        [self makeWindow];
    [self showPackage:path];
    return YES;
}

- (void)applicationDidFinishLaunching:(NSNotification *)note
{
    NSArray *args = [[NSProcessInfo processInfo] arguments];

    if (_window == nil)
        [self makeWindow];
    for (NSString *a in [args subarrayWithRange:NSMakeRange(1, [args count] - 1)]) {
        if ([[[a pathExtension] lowercaseString] hasSuffix:@"pkg"] && _package == nil)
            [self showPackage:a];
    }
    if (_package == nil) {
        NSOpenPanel *panel = [NSOpenPanel openPanel];

        [panel setAllowedFileTypes:@[ @"pkg", @"mpkg" ]];
        if ([panel runModal] == NSOKButton && [[panel filenames] count] > 0)
            [self showPackage:[[panel filenames] objectAtIndex:0]];
        else
            [NSApp terminate:nil];
    }
}

- (BOOL)applicationShouldTerminateAfterLastWindowClosed:(NSApplication *)app
{
    return !_busy;
}

@end

int main(int argc, const char *argv[])
{
    NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
    NSApplication *app = [NSApplication sharedApplication];
    PackageInstaller *controller = [[PackageInstaller alloc] init];

    [app setDelegate:controller];
    [app run];
    [controller release];
    [pool release];
    return 0;
}
