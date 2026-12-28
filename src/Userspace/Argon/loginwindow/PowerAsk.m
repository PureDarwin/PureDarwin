// PowerAsk.m - the question before the machine goes down, for the power button and the menu bar
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// The question is a program of its own, PowerDialog, run as _securityagent: a program of the person's can neither
// stop nor kill it. It shows that it and the compositor are alive once a second, and when that ends without an answer
// the machine goes down as asked. pdpowerd watches this process in the same way.
// A press comes from pdpowerd, which has it from the kernel. The menu bar is known by its peer token, the kernel's own
// word on which program holds the other end of the socket

#import "PowerAsk.h"
#include "pdaccounts.h"
#include "pdauthd.h"
#include <bsm/audit.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define DIALOG "/System/Library/CoreServices/PowerDialog.app/Contents/MacOS/PowerDialog"
#define MENU_BAR "/System/Library/CoreServices/MenuBar.app/Contents/MacOS/MenuBar"
#define COUNTDOWN "60"
// shorter than pdpowerd's own, so the session still ends properly when only the question hangs
#define FIRST_SIGN 6.0
#define NEXT_SIGN 5.0
#define MAX_MENU 8

int proc_pidpath_audittoken(audit_token_t *token, void *buffer, uint32_t size);
uint32_t notify_register_check(const char *name, int *out_token);
uint32_t notify_get_state(int token, uint64_t *state64);

@interface PowerAsk () {
    id<PowerAskOwner> _owner;
    dispatch_source_t _press, _menu, _answer, _signs;
    // pdpowerd while a press is being dealt with, -1 otherwise
    int _button;
    pid_t _dialog;
    BOOL _restart, _down;
    int _menus;
    NSTimeInterval _due;
}
@end

@implementation PowerAsk

static NSTimeInterval uptime(void)
{
    return [[NSProcessInfo processInfo] systemUptime];
}

static void quiet(int fd)
{
    int one = 1;

    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
}

- (id)initWithOwner:(id<PowerAskOwner>)owner
{
    self = [super init];
    _owner = owner;
    _button = -1;
    _press = [self listen:POWER_SOCKET mode:0600 accept:^(int fd) { [self pressFrom:fd]; }];
    _menu = [self listen:POWER_MENU_SOCKET mode:0666 accept:^(int fd) { [self menuFrom:fd]; }];
    return self;
}

- (dispatch_source_t)listen:(const char *)path mode:(mode_t)mode accept:(void (^)(int))accepted
{
    struct sockaddr_un sun = { .sun_family = AF_UNIX };
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    dispatch_source_t source;
    mode_t was;

    if (fd < 0)
        return NULL;
    strlcpy(sun.sun_path, path, sizeof(sun.sun_path));
    quiet(fd);
    unlink(path);
    // nobody connects between the bind and the chmod
    was = umask(0777);
    int bound = bind(fd, (struct sockaddr *)&sun, sizeof(sun));
    umask(was);
    if (bound != 0 || chmod(path, mode) != 0 || listen(fd, 8) != 0) {
        fprintf(stderr, "loginwindow: can't listen on %s, errno %d\n", path, errno);
        close(fd);
        return NULL;
    }
    source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, fd, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(source, ^{
        int peer = accept(fd, NULL, NULL);

        if (peer < 0)
            return;
        quiet(peer);
        accepted(peer);
    });
    dispatch_resume(source);
    return source;
}

// calls line for every line that arrives, and with nil at the end
- (void)read:(int)fd lines:(void (^)(NSString *))line
{
    dispatch_source_t source = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, fd, 0, dispatch_get_main_queue());
    __block size_t have = 0;
    char *buf = calloc(1, 64);

    dispatch_source_set_event_handler(source, ^{
        ssize_t n = read(fd, buf + have, 63 - have);
        char *end;

        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        if (n <= 0 || have + (size_t)n >= 63) {
            dispatch_source_cancel(source);
            return;
        }
        have += (size_t)n;
        while ((end = memchr(buf, '\n', have)) != NULL) {
            NSString *one = [[[NSString alloc] initWithBytes:buf length:end - buf encoding:NSASCIIStringEncoding] autorelease];
            size_t used = (size_t)(end - buf) + 1;

            memmove(buf, buf + used, have - used);
            have -= used;
            line(one ?: @"");
        }
    });
    dispatch_source_set_cancel_handler(source, ^{
        line(nil);
        close(fd);
        free(buf);
        dispatch_release(source);
    });
    dispatch_resume(source);
}

// pdpowerd's connection. The socket's mode keeps others out, the uid is checked all the same
- (void)pressFrom:(int)fd
{
    uid_t uid = (uid_t)-1;
    gid_t gid;

    if (getpeereid(fd, &uid, &gid) != 0 || uid != 0) {
        close(fd);
        return;
    }
    _button = fd;
    [self read:fd lines:^(NSString *line) {
        if (line == nil) {
            if (_button == fd)
                _button = -1;
        } else if ([line isEqualToString:@"ask"] && _dialog == 0) {
            [self askForRestart:NO];
        } else {
            // no question wanted, or a press while one is open
            [self goDown:NO];
        }
    }];
}

// only the menu bar of the person at the screen, by the kernel's token of the program that connected. The token does
// not outlive an exec, so a program cannot connect and then become the menu bar
- (BOOL)isMenuBar:(int)fd
{
    audit_token_t token;
    socklen_t len = sizeof(token);
    char path[PROC_PIDPATHINFO_MAXSIZE];
    struct stat theirs, real;
    uid_t person = [_owner sessionPerson];

    // the layout: [1] effective uid
    if (person == 0 || getsockopt(fd, SOL_LOCAL, LOCAL_PEERTOKEN, &token, &len) != 0 || len != sizeof(token) || token.val[1] != person)
        return NO;
    if (proc_pidpath_audittoken(&token, path, sizeof(path)) <= 0)
        return NO;
    // the file itself, the system may live behind a link
    return stat(path, &theirs) == 0 && stat(MENU_BAR, &real) == 0 && theirs.st_dev == real.st_dev && theirs.st_ino == real.st_ino &&
        real.st_uid == 0;
}

- (void)menuFrom:(int)fd
{
    // while the other end is still there, the kernel cannot name one that has closed
    if (_menus >= MAX_MENU || ![self isMenuBar:fd]) {
        fprintf(stderr, "loginwindow: a request to go down that is not the menu bar's, ignored\n");
        close(fd);
        return;
    }
    _menus++;
    [self read:fd lines:^(NSString *line) {
        if (line == nil) {
            _menus--;
            return;
        }
        if (_dialog == 0 && !_down)
            [self askForRestart:[line isEqualToString:@"restart"]];
    }];
}

- (void)tellButton:(char)letter
{
    if (_button >= 0)
        (void)!write(_button, &letter, 1);
}

- (int)connectDisplay
{
    struct sockaddr_un sun = { .sun_family = AF_UNIX };
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);

    if (fd < 0)
        return -1;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    strlcpy(sun.sun_path, [[_owner socketPath] fileSystemRepresentation], sizeof(sun.sun_path));
    // a stopped compositor still takes connections until its queue is full, the signs of life find that one out
    fcntl(fd, F_SETFL, O_NONBLOCK);
    if (connect(fd, (struct sockaddr *)&sun, sizeof(sun)) != 0) {
        close(fd);
        return -1;
    }
    fcntl(fd, F_SETFL, 0);
    return fd;
}

- (void)askForRestart:(BOOL)restart
{
    int answer[2] = { -1, -1 }, display, echo, token;
    char dark[32], accent[32], contrast[32];
    uint64_t state = 0;

    if (_down)
        return;
    _restart = restart;
    if (notify_register_check("org.puredarwin.WindowServer.accessibility", &token) == 0)
        notify_get_state(token, &state);
    snprintf(dark, sizeof(dark), "PDPOWER_DARK=%d", [_owner darkLook]);
    snprintf(accent, sizeof(accent), "PDPOWER_ACCENT=%d", [_owner accentNumber]);
    // PDAccessibilityState.h's bit for more contrast
    snprintf(contrast, sizeof(contrast), "PDPOWER_CONTRAST=%d", (state & 0x8) != 0);

    display = [self connectDisplay];
    echo = [self connectDisplay];
    if (display < 0 || echo < 0 || !pdauth_agent_account_ok() || pipe(answer) != 0) {
        fprintf(stderr, "loginwindow: no way to ask, going down\n");
        close(display);
        close(echo);
        [self goDown:restart];
        return;
    }
    char *argv[] = { (char *)DIALOG, (char *)(restart ? "restart" : "shutdown"), (char *)COUNTDOWN, NULL };
    char *envp[] = { (char *)"WAYLAND_SOCKET=4", (char *)"HOME=/var/empty", (char *)"USER=" PDAUTH_AGENT_USER,
                     (char *)"PATH=/usr/bin:/bin:/usr/sbin:/sbin", dark, accent, contrast, NULL };
    gid_t gid = PDAUTH_AGENT_GID;
    int maxfd = getdtablesize();

    pid_t pid = fork();
    if (pid == 0) {
        sigset_t none;
        // above the numbers they get, so none is closed under another
        int a = fcntl(answer[1], F_DUPFD, 10), d = fcntl(display, F_DUPFD, 10), e = fcntl(echo, F_DUPFD, 10);
        int null = open("/dev/null", O_RDWR);

        dup2(null, 0);
        dup2(null, 1);
        // the answer on 3, the display on 4, a second connection to the compositor on 5, our stderr stays
        if (dup2(a, 3) < 0 || dup2(d, 4) < 0 || dup2(e, 5) < 0)
            _exit(127);
        for (int fd = 6; fd < maxfd; fd++)
            close(fd);
        setsid();
        if (setgroups(1, &gid) != 0 || setgid(gid) != 0 || setuid(PDAUTH_AGENT_UID) != 0 || getuid() != PDAUTH_AGENT_UID)
            _exit(127);
        sigemptyset(&none);
        sigprocmask(SIG_SETMASK, &none, NULL);
        signal(SIGPIPE, SIG_DFL);
        execve(DIALOG, argv, envp);
        _exit(127);
    }
    close(answer[1]);
    close(display);
    close(echo);
    if (pid < 0) {
        close(answer[0]);
        [self goDown:restart];
        return;
    }
    fprintf(stderr, "loginwindow: asking before a %s, dialog pid %d\n", restart ? "restart" : "shutdown", pid);
    _dialog = pid;
    _due = uptime() + FIRST_SIGN;
    [self watchAnswer:answer[0]];
}

- (void)watchAnswer:(int)fd
{
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    _answer = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, fd, 0, dispatch_get_main_queue());
    dispatch_source_set_event_handler(_answer, ^{
        char got[32];
        ssize_t n = read(fd, got, sizeof(got));

        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        if (n <= 0) {
            fprintf(stderr, "loginwindow: the question ended without an answer\n");
            [self goDown:_restart];
            return;
        }
        for (ssize_t i = 0; i < n && _dialog != 0; i++) {
            if (got[i] == 't') {
                _due = uptime() + NEXT_SIGN;
                [self tellButton:'t'];
            } else if (got[i] == 'c') {
                [self tellButton:'c'];
                [self closeDialog];
            } else if (got[i] == 's' || got[i] == 'r') {
                [self goDown:got[i] == 'r'];
            }
        }
    });
    dispatch_source_set_cancel_handler(_answer, ^{ close(fd); });
    dispatch_resume(_answer);

    _signs = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    dispatch_source_set_timer(_signs, dispatch_time(DISPATCH_TIME_NOW, NSEC_PER_SEC), NSEC_PER_SEC / 2, NSEC_PER_SEC / 10);
    dispatch_source_set_event_handler(_signs, ^{
        if (_dialog != 0 && uptime() > _due) {
            fprintf(stderr, "loginwindow: the question does not answer\n");
            [self goDown:_restart];
        }
    });
    dispatch_resume(_signs);
}

- (void)closeDialog
{
    pid_t pid = _dialog;

    if (pid == 0)
        return;
    _dialog = 0;
    dispatch_source_cancel(_answer);
    dispatch_release(_answer);
    _answer = NULL;
    dispatch_source_cancel(_signs);
    dispatch_release(_signs);
    _signs = NULL;
    // KILL also ends a stopped one
    kill(pid, SIGKILL);
    dispatch_async(dispatch_get_global_queue(DISPATCH_QUEUE_PRIORITY_DEFAULT, 0), ^{
        int status;

        while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
            ;
    });
}

- (void)goDown:(BOOL)restart
{
    if (_down)
        return;
    _down = YES;
    [self tellButton:restart ? 'r' : 's'];
    [self closeDialog];
    [_owner goDown:restart];
    // the machine is off long before, unless shutdown could not run, then it can be asked again
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 60 * NSEC_PER_SEC), dispatch_get_main_queue(), ^{ _down = NO; });
}

@end
