// PackageInstaller.m - the window that installs a .pkg through installer(8)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#import <AppKit/AppKit.h>
#include <dispatch/dispatch.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

@interface PackageInstaller : NSObject {
    NSWindow *_window;
    NSTextField *_title;
    NSTextField *_status;
    NSTextView *_log;
    NSButton *_button;
    NSString *_package;
    dispatch_source_t _source;
    pid_t _pid;
    BOOL _done;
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

- (void)showPackage:(NSString *)path
{
    [_package release];
    _package = [path retain];
    _done = NO;
    [_title setStringValue:[NSString stringWithFormat:NSLocalizedString(@"Install “%@”", @""),
                                        [[path lastPathComponent] stringByDeletingPathExtension]]];
    [_status setStringValue:NSLocalizedString(@"This package will be installed on the startup disk.", @"")];
    [_log setString:@""];
    [_button setTitle:NSLocalizedString(@"Install", @"")];
    [_button setEnabled:YES];
    [_window makeKeyAndOrderFront:nil];
}

- (void)append:(NSString *)text
{
    [[_log textStorage] appendAttributedString:[[[NSAttributedString alloc] initWithString:text] autorelease]];
    [_log scrollRangeToVisible:NSMakeRange([[_log string] length], 0)];
}

- (void)finished:(int)status
{
    _done = YES;
    _pid = 0;
    [_status setStringValue:status == 0 ? NSLocalizedString(@"The installation was completed successfully.", @"")
                                        : NSLocalizedString(@"The installation failed.", @"")];
    [_button setTitle:NSLocalizedString(@"Close", @"")];
    [_button setEnabled:YES];
}

- (void)install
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
    [_button setEnabled:NO];
    [_status setStringValue:NSLocalizedString(@"Installing…", @"")];

    int fd = fds[0];
    _source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, (uintptr_t)fd, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(_source, ^{
        char buf[4096];
        ssize_t n = read(fd, buf, sizeof(buf));

        if (n > 0) {
            [self append:[[[NSString alloc] initWithBytes:buf length:n encoding:NSUTF8StringEncoding] autorelease]];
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
    return _pid == 0;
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
