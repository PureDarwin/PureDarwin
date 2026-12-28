// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// power policy: what a press of the power button does
//
// PowerButton in /Library/Preferences/org.puredarwin.power.plist, which only root can change, picks it:
//   ask       the desktop asks and shuts down after a minute without an answer (the default)
//   shutdown  shuts down without a question
//   nothing   the press is ignored
// An administrator sets it in Settings under Power or with
//   sudo defaults write /Library/Preferences/org.puredarwin.power PowerButton nothing
// Some laptops only react when the button is held for about a second, and the press arrives when it is let go. That goes
// for the second press too. Held for several seconds the hardware cuts the power, whatever is set here
//
// loginwindow shows the question and ends the session. pdpowerd does not rely on it: without a login window, or when
// no sign of life comes from the question for a few seconds, it shuts down through launchd itself
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/kern_event.h>
#include <sys/reboot.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

// PDACPIPlatformExpert.h's kernel event for a press
#define kPDACPIEventVendor        "org.puredarwin.acpi"
#define kPDACPIEventClass         1
#define kPDACPIEventSubclass      1
#define kPDACPIEventPowerButton   1

#define POWER_PREFS "/Library/Preferences/org.puredarwin.power.plist"

// loginwindow's side is PowerAsk.m. We send a line: "ask", "down" for no question, "now" for a press while it is open.
// It sends single letters: t the question is alive, c cancelled, s shutting down, r restarting
#define POWER_SOCKET "/var/run/org.puredarwin.loginwindow.power"
#define FIRST_SIGN 9    // seconds for the question to come up
#define NEXT_SIGN 7     // between two signs of life
#define WHOLE 80        // for the question as a whole, it counts down 60
#define ENDING 25       // for the session to end and the machine to go down

// launchd's reboot2 mig routine, as pd_shutdown uses
extern void *reboot2(uint64_t flags);

enum choice { Ask, ShutDown, Nothing };

static void note(const char *what)
{
    syslog(LOG_NOTICE, "%s", what);
    fprintf(stderr, "pdpowerd: %s\n", what);
}

static void go_down(const char *why, int how)
{
    note(why);
    sync();
    reboot2(how);
}

static time_t now(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec;
}

static uint32_t event_vendor;

// CoreFoundation is loaded only to read the setting, a system without it has no defaults to set one with
static enum choice chosen(void)
{
    enum choice c = Ask;
    struct stat st;
    char *bytes = NULL;
    int fd = open(POWER_PREFS, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);

    if (fd < 0)
        return Ask;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 && (st.st_mode & 022) == 0 && st.st_size > 0 &&
        st.st_size < 65536 && (bytes = malloc((size_t)st.st_size)) != NULL && read(fd, bytes, (size_t)st.st_size) == st.st_size) {
        void *cf = dlopen("/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", RTLD_LAZY | RTLD_LOCAL);
#define CF(name) __typeof__(&name) p##name = cf != NULL ? (__typeof__(&name))dlsym(cf, #name) : NULL
        CF(CFDataCreate);
        CF(CFPropertyListCreateWithData);
        CF(CFDictionaryGetValue);
        CF(CFDictionaryGetTypeID);
        CF(CFStringGetTypeID);
        CF(CFStringCreateWithCString);
        CF(CFStringGetCString);
        CF(CFGetTypeID);
        CF(CFRelease);
#undef CF
        if (pCFDataCreate && pCFPropertyListCreateWithData && pCFDictionaryGetValue && pCFDictionaryGetTypeID && pCFStringGetTypeID &&
            pCFStringCreateWithCString && pCFStringGetCString && pCFGetTypeID && pCFRelease) {
            CFDataRef data = pCFDataCreate(NULL, (const UInt8 *)bytes, (CFIndex)st.st_size);
            CFPropertyListRef plist = data ? pCFPropertyListCreateWithData(NULL, data, kCFPropertyListImmutable, NULL, NULL) : NULL;
            CFStringRef key = pCFStringCreateWithCString(NULL, "PowerButton", kCFStringEncodingUTF8);
            CFTypeRef v = plist && key && pCFGetTypeID(plist) == pCFDictionaryGetTypeID() ? pCFDictionaryGetValue(plist, key) : NULL;
            char word[16];

            if (v && pCFGetTypeID(v) == pCFStringGetTypeID() && pCFStringGetCString(v, word, sizeof(word), kCFStringEncodingUTF8))
                c = strcmp(word, "shutdown") == 0 ? ShutDown : strcmp(word, "nothing") == 0 ? Nothing : Ask;
            if (key)
                pCFRelease(key);
            if (plist)
                pCFRelease(plist);
            if (data)
                pCFRelease(data);
        }
    }
    free(bytes);
    close(fd);
    return c;
}

// the login window's socket, -1 without one. /var/run is root's and so is the socket, nobody else can stand in for it
static int desktop(void)
{
    struct sockaddr_un sun = { .sun_family = AF_UNIX };
    int fd = socket(AF_UNIX, SOCK_STREAM, 0), one = 1;
    uid_t uid = (uid_t)-1;
    gid_t gid;

    if (fd < 0)
        return -1;
    strlcpy(sun.sun_path, POWER_SOCKET, sizeof(sun.sun_path));
    fcntl(fd, F_SETFL, O_NONBLOCK);
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
    if (connect(fd, (struct sockaddr *)&sun, sizeof(sun)) != 0 || getpeereid(fd, &uid, &gid) != 0 || uid != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int say(int fd, const char *line)
{
    return write(fd, line, strlen(line)) == (ssize_t)strlen(line);
}

static int is_press(int events)
{
    uint8_t buf[1024];
    ssize_t n = read(events, buf, sizeof(buf));
    struct kern_event_msg *ev = (struct kern_event_msg *)buf;

    // an event without data is only KEV_MSG_HEADER_SIZE long, shorter than struct kern_event_msg
    return n >= (ssize_t)KEV_MSG_HEADER_SIZE && ev->vendor_code == event_vendor && ev->event_code == kPDACPIEventPowerButton;
}

static void pressed(int events)
{
    enum choice c = chosen();
    int how = RB_HALT, ending = 0, fd;
    time_t sign, whole;

    if (c == Nothing) {
        note("power button pressed, set to do nothing");
        return;
    }
    if ((fd = desktop()) < 0) {
        go_down("power button pressed, no login window, shutting down", RB_HALT);
        return;
    }
    if (!say(fd, c == Ask ? "ask\n" : "down\n")) {
        close(fd);
        go_down("power button pressed, the login window does not listen, shutting down", RB_HALT);
        return;
    }
    note(c == Ask ? "power button pressed, asking" : "power button pressed, ending the session");
    sign = now() + FIRST_SIGN;
    whole = now() + WHOLE;
    if (c == ShutDown) {
        ending = 1;
        sign = now() + ENDING;
    }

    for (;;) {
        // once the machine is going down only the time counts, the login window ends on the way
        struct pollfd p[2] = { { ending ? -1 : fd, POLLIN, 0 }, { events, POLLIN, 0 } };
        time_t t = now(), end = !ending && whole < sign ? whole : sign;
        char got[64];
        ssize_t n;

        if (t >= end) {
            go_down(ending ? "the session did not end in time" : "the question does not answer, shutting down", how);
            // launchd did not take it, it is asked again until it does
            sleep(5);
            continue;
        }
        if (poll(p, 2, (int)(end - t) * 1000) <= 0)
            continue;
        if ((p[1].revents & POLLIN) && is_press(events) && !ending) {
            note("power button pressed again, shutting down at once");
            how = RB_HALT;
            ending = 1;
            sign = now() + (say(fd, "now\n") ? ENDING : 0);
            continue;
        }
        if (p[0].revents == 0)
            continue;
        if ((n = read(fd, got, sizeof(got))) <= 0) {
            if (n < 0 && (errno == EAGAIN || errno == EINTR))
                continue;
            ending = 1;
            sign = now();
            note("the login window went away");
            continue;
        }
        for (ssize_t i = 0; i < n && !ending; i++) {
            if (got[i] == 't') {
                sign = now() + NEXT_SIGN;
            } else if (got[i] == 'c') {
                note("cancelled");
                close(fd);
                return;
            } else if (got[i] == 's' || got[i] == 'r') {
                how = got[i] == 'r' ? RB_AUTOBOOT : RB_HALT;
                ending = 1;
                sign = now() + ENDING;
            }
        }
    }
}

int main(void)
{
    int fd = socket(PF_SYSTEM, SOCK_RAW, SYSPROTO_EVENT);
    if (fd < 0) {
        fprintf(stderr, "pdpowerd: no kernel event socket, errno %d\n", errno);
        return 1;
    }

    // the vendor code exists once PDACPIPlatform's namespace is up, a few seconds into boot
    struct kev_vendor_code vendor = {};
    strlcpy(vendor.vendor_string, kPDACPIEventVendor, sizeof(vendor.vendor_string));
    for (int i = 0; ioctl(fd, SIOCGKEVVENDOR, &vendor) != 0; i++) {
        if (i == 120) {
            fprintf(stderr, "pdpowerd: no %s events, nothing to watch\n", kPDACPIEventVendor);
            return 0;
        }
        sleep(1);
    }
    event_vendor = vendor.vendor_code;

    struct kev_request filter = { vendor.vendor_code, kPDACPIEventClass, kPDACPIEventSubclass };
    if (ioctl(fd, SIOCSKEVFILT, &filter) != 0) {
        fprintf(stderr, "pdpowerd: cannot filter kernel events, errno %d\n", errno);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    fprintf(stderr, "pdpowerd: watching the power button\n");

    for (;;) {
        if (is_press(fd))
            pressed(fd);
    }
}
