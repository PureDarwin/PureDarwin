// SecurityAgent - the password dialog pdauthd shows when a process asks for an administrator's rights
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Usage (pdauthd only): SecurityAgent <attempt> <program> <right>...
// pdauthd starts it as its own user (_securityagent), in a new session, on a display pdauthd connected (fd 4,
// WAYLAND_SOCKET), with fd 3 a pipe back to pdauthd. It shows the
// requesting program (pdauthd took the path from the kernel's audit token) and every right that will be
// granted, then writes the name, a NUL, the password and a NUL to fd 3 and exits 0. Cancel, or no screen to
// show it on, exits 1 with nothing written. The requesting app never sees the answer: it is not this
// process's parent and holds no end of the pipe. pdauthd checks the password and the admin group.

#import <AppKit/AppKit.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ptrace.h>
#include <unistd.h>

@interface FieldStep : NSObject {
@public
	NSView *next;
}
- (void)advance:(id)sender;
@end

@implementation FieldStep
- (void)advance:(id)sender
{
	[[next window] makeFirstResponder:next];
}
@end

static int
writeAll(const char *s, size_t len)
{
	while (len > 0) {
		ssize_t n = write(3, s, len);
		if (n <= 0)
			return -1;
		s += n;
		len -= (size_t)n;
	}
	return 0;
}

int
main(int argc, char *argv[])
{
	// no debugger may attach to read the password out of this process
	ptrace(PT_DENY_ATTACH, 0, 0, 0);
	if (argc < 4)
		return 1;
	@autoreleasepool {
		int attempt = atoi(argv[1]);
		NSString *program = [NSString stringWithUTF8String:argv[2]];
		NSMutableString *list = [NSMutableString string];
		for (int i = 3; i < argc; i++)
			[list appendFormat:@"\n%s", argv[i]];

		[NSApplication sharedApplication];
		if (NSApp == nil)
			return 1;

		NSAlert *alert = [[NSAlert alloc] init];
		// the title never comes from the program: a program can be named anything (see the Finder exception below)
		// only the system's own Finder, at the one path only root can put a program, is named in the title
		// and Settings, at the path under /Applications only root can change
		BOOL finder = [program isEqualToString:@"/System/Library/CoreServices/Finder.app/Contents/MacOS/Finder"];
		BOOL settings = [program isEqualToString:@"/Applications/Settings.app/Contents/MacOS/Settings"];
		[alert setMessageText:finder ? @"Finder wants to make changes." :
		    settings ? @"Settings wants to change a system-wide setting." : @"Administrator authorization"];
		[alert setInformativeText:[NSString stringWithFormat:
		    @"%@A program asks for an administrator's name and password to make changes.\n\nProgram (full path):\n%@\n\nRights:%@",
		    attempt > 0 ? @"The name or password was not right. " : @"", program, list]];
		[alert addButtonWithTitle:@"OK"];
		[alert addButtonWithTitle:@"Cancel"];

		NSView *fields = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, 280, 58)];
		NSTextField *name = [[NSTextField alloc] initWithFrame:NSMakeRect(0, 32, 280, 24)];
		NSSecureTextField *password = [[NSSecureTextField alloc] initWithFrame:NSMakeRect(0, 0, 280, 24)];
		[fields addSubview:name];
		[fields addSubview:password];
		[alert setAccessoryView:fields];
		[[alert window] setInitialFirstResponder:name];
		// Return in the password field, or on the button, is OK; Escape is Cancel
		NSButton *ok = [[alert buttons] objectAtIndex:0];
		[ok setKeyEquivalent:@"\r"];
		[[[alert buttons] objectAtIndex:1] setKeyEquivalent:@"\033"];
		[password setTarget:ok];
		[password setAction:@selector(performClick:)];
		// Return in the name field goes on to the password
		FieldStep *step = [[FieldStep alloc] init];
		step->next = password;
		[name setTarget:step];
		[name setAction:@selector(advance:)];

		NSInteger answer = [alert runModal];
		if (answer != NSAlertFirstButtonReturn)
			return 1;

		const char *u = [[name stringValue] UTF8String], *p = [[password stringValue] UTF8String];
		if (u == NULL || p == NULL || u[0] == '\0')
			return 1;
		if (writeAll(u, strlen(u) + 1) != 0 || writeAll(p, strlen(p) + 1) != 0)
			return 1;
		close(3);
		return 0;
	}
}
