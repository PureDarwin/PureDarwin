// tty.c - terminals: Linux's termios, its terminal ioctls and /dev/pts on Darwin's
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/ttycom.h>
#include <termios.h>
#include <unistd.h>
#include "elftrans.h"

// the kernel's struct termios (TCGETS), and termios2 with its two speeds at the end (TCGETS2)
typedef struct {
    uint32_t iflag, oflag, cflag, lflag;
    uint8_t line, cc[19];
    uint32_t ispeed, ospeed;
} LinuxTermios;
#define TERMIOS_SIZE 36

typedef struct { uint32_t linux_bit; tcflag_t native; } Bit;
static const Bit iflags[] = {
    { 0x1, IGNBRK }, { 0x2, BRKINT }, { 0x4, IGNPAR }, { 0x8, PARMRK }, { 0x10, INPCK }, { 0x20, ISTRIP },
    { 0x40, INLCR }, { 0x80, IGNCR }, { 0x100, ICRNL }, { 0x400, IXON }, { 0x800, IXANY }, { 0x1000, IXOFF },
    { 0x2000, IMAXBEL }, { 0x4000, IUTF8 },
};
static const Bit oflags[] = {
    { 0x1, OPOST }, { 0x4, ONLCR }, { 0x8, OCRNL }, { 0x10, ONOCR }, { 0x20, ONLRET }, { 0x1800, OXTABS },
};
static const Bit cflags[] = {
    { 0x40, CSTOPB }, { 0x80, CREAD }, { 0x100, PARENB }, { 0x200, PARODD }, { 0x400, HUPCL }, { 0x800, CLOCAL },
    { 0x80000000, CRTSCTS },
};
static const Bit lflags[] = {
    { 0x1, ISIG }, { 0x2, ICANON }, { 0x8, ECHO }, { 0x10, ECHOE }, { 0x20, ECHOK }, { 0x40, ECHONL }, { 0x80, NOFLSH },
    { 0x100, TOSTOP }, { 0x200, ECHOCTL }, { 0x400, ECHOPRT }, { 0x800, ECHOKE }, { 0x1000, FLUSHO }, { 0x4000, PENDIN },
    { 0x8000, IEXTEN },
};
// indexed by Linux's place of each control character, -1 for one Darwin does not have (VSWTC)
static const signed char cc_native[] = {
    VINTR, VQUIT, VERASE, VKILL, VEOF, VTIME, VMIN, -1, VSTART, VSTOP, VSUSP, VEOL, VREPRINT, VDISCARD, VWERASE, VLNEXT,
    VEOL2,
};
// CBAUD's codes in order: 0 to 15, then with CBAUDEX (0x1000) 1 to 4
static const speed_t speeds[] = {
    0, 50, 75, 110, 134, 150, 200, 300, 600, 1200, 1800, 2400, 4800, 9600, 19200, 38400,
};
static const speed_t high_speeds[] = { 0, 57600, 115200, 230400, 460800, 500000, 576000, 921600, 1000000 };
#define BOTHER 0x1000u
#define CBAUD 0x100fu
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static uint32_t
to_linux(const Bit *table, size_t n, tcflag_t native)
{
    uint32_t out = 0;

    for (size_t i = 0; i < n; i++)
        if (native & table[i].native)
            out |= table[i].linux_bit;
    return out;
}

// Darwin's own bits that Linux has no name for stay as they are
static tcflag_t
to_native(const Bit *table, size_t n, uint32_t from, tcflag_t now)
{
    for (size_t i = 0; i < n; i++)
        now = (from & table[i].linux_bit) == table[i].linux_bit ? now | table[i].native : now & ~table[i].native;
    return now;
}

static uint32_t
speed_code(speed_t speed)
{
    for (unsigned i = 0; i < COUNT(speeds); i++)
        if (speeds[i] == speed)
            return i;
    for (unsigned i = 1; i < COUNT(high_speeds); i++)
        if (high_speeds[i] == speed)
            return 0x1000 | i;
    return BOTHER;
}

// Darwin's master has no size and no settings until its terminal was opened once, Linux's has them from the start.
// That terminal, opened, or -1 with errno as it was
static int
open_terminal(int master)
{
    char name[128];
    int slave = -1, error = errno;

    if (error == ENOTTY && !ioctl(master, TIOCPTYGNAME, name) && !ioctl(master, TIOCPTYGRANT) &&
        !ioctl(master, TIOCPTYUNLK))
        slave = open(name, O_RDWR | O_NOCTTY | O_CLOEXEC);
    errno = error;
    return slave;
}

static int
read_termios(int fd, struct termios *t)
{
    int rc = tcgetattr(fd, t), slave;

    if (rc && (slave = open_terminal(fd)) >= 0) {
        rc = tcgetattr(slave, t);
        close(slave);
    }
    return rc;
}

static long
get_termios(int fd, void *out, int two)
{
    LinuxTermios l = {0};
    struct termios t;

    if (read_termios(fd, &t))
        return errno == ENODEV || errno == EOPNOTSUPP ? -25 : -linux_error(errno);
    l.iflag = to_linux(iflags, COUNT(iflags), t.c_iflag);
    l.oflag = to_linux(oflags, COUNT(oflags), t.c_oflag);
    l.lflag = to_linux(lflags, COUNT(lflags), t.c_lflag);
    l.ispeed = (uint32_t)cfgetispeed(&t), l.ospeed = (uint32_t)cfgetospeed(&t);
    // the character size is the same two bits, four places lower
    l.cflag = to_linux(cflags, COUNT(cflags), t.c_cflag) | (uint32_t)((t.c_cflag & CSIZE) >> 4) | speed_code(l.ospeed);
    for (unsigned i = 0; i < COUNT(cc_native); i++)
        if (cc_native[i] >= 0) {
            cc_t c = t.c_cc[(int)cc_native[i]];
            // a character that is off is 0 on Linux, 255 here. VMIN and VTIME are counts
            l.cc[i] = c == _POSIX_VDISABLE && i != 5 && i != 6 ? 0 : c;
        }
    memcpy(out, &l, two ? sizeof(l) : TERMIOS_SIZE);
    return 0;
}

static long
set_termios(int fd, const void *in, int two, int when)
{
    LinuxTermios l = {0};
    struct termios t;
    speed_t speed;

    memcpy(&l, in, two ? sizeof(l) : TERMIOS_SIZE);
    if (read_termios(fd, &t))
        return errno == ENODEV || errno == EOPNOTSUPP ? -25 : -linux_error(errno);
    t.c_iflag = to_native(iflags, COUNT(iflags), l.iflag, t.c_iflag);
    t.c_oflag = to_native(oflags, COUNT(oflags), l.oflag, t.c_oflag);
    t.c_lflag = to_native(lflags, COUNT(lflags), l.lflag, t.c_lflag);
    t.c_cflag = to_native(cflags, COUNT(cflags), l.cflag, t.c_cflag & ~(tcflag_t)CSIZE) | ((tcflag_t)(l.cflag & 0x30) << 4);
    for (unsigned i = 0; i < COUNT(cc_native); i++)
        if (cc_native[i] >= 0)
            t.c_cc[(int)cc_native[i]] = !l.cc[i] && i != 5 && i != 6 ? _POSIX_VDISABLE : l.cc[i];
    uint32_t code = l.cflag & CBAUD;
    if (code == BOTHER)
        speed = two ? l.ospeed : cfgetospeed(&t);
    else
        speed = code & 0x1000 ? ((code & 15) < COUNT(high_speeds) ? high_speeds[code & 15] : 0) : speeds[code & 15];
    if (speed != cfgetospeed(&t))
        cfsetspeed(&t, speed);
    return tcsetattr(fd, when, &t) ? -linux_error(errno) : 0;
}

// the number in a Darwin terminal's name, "/dev/ttys003", or -1
static int
pts_number(const char *path)
{
    char *end;
    long n;

    if (strncmp(path, "/dev/ttys", 9) || path[9] < '0' || path[9] > '9')
        return -1;
    n = strtol(path + 9, &end, 10);
    return *end || n > INT_MAX ? -1 : (int)n;
}

const char *
tty_host_path(const char *guest, char *out)
{
    char *end;
    long n;

    if (strncmp(guest, "/dev/pts/", 9) || guest[9] < '0' || guest[9] > '9')
        return guest;
    n = strtol(guest + 9, &end, 10);
    if (*end || n > 999999)
        return guest;
    snprintf(out, PATH_MAX, "/dev/ttys%03ld", n);
    return out;
}

// the name Linux has for a terminal's device, path itself for anything else
void
tty_guest_path(char *path, size_t size)
{
    int n = pts_number(path);

    if (n >= 0)
        snprintf(path, size, "/dev/pts/%d", n);
}

// a master's terminal: its number, and with it ready to open
static int
pty_number(int fd)
{
    char name[128];

    if (ioctl(fd, TIOCPTYGNAME, name))
        return -1;
    return pts_number(name);
}

// 1 when the request is one of these
int
tty_ioctl(int fd, unsigned long request, void *argument, long *result)
{
    static const int when[] = { TCSANOW, TCSADRAIN, TCSAFLUSH };
    int value = (int)(intptr_t)argument, rc = 0;

    switch (request) {
    case 0x5401: *result = get_termios(fd, argument, 0); return 1;
    case 0x5402: case 0x5403: case 0x5404: *result = set_termios(fd, argument, 0, when[request - 0x5402]); return 1;
    case 0x802c542a: *result = get_termios(fd, argument, 1); return 1;
    case 0x402c542b: case 0x402c542c: case 0x402c542d:
        *result = set_termios(fd, argument, 1, when[request - 0x402c542b]);
        return 1;
    // TCSBRK sends a break for 0 and waits for the output to drain for the rest, TCSBRKP always breaks
    case 0x5409: rc = value ? tcdrain(fd) : tcsendbreak(fd, 0); break;
    case 0x5425: rc = tcsendbreak(fd, value); break;
    case 0x540a: {
        static const int flow[] = { TCOOFF, TCOON, TCIOFF, TCION };
        if (value < 0 || value > 3) { *result = -22; return 1; }
        rc = tcflow(fd, flow[value]);
        break;
    }
    case 0x540b: {
        static const int queue[] = { TCIFLUSH, TCOFLUSH, TCIOFLUSH };
        if (value < 0 || value > 2) { *result = -22; return 1; }
        rc = tcflush(fd, queue[value]);
        break;
    }
    case 0x540c: rc = ioctl(fd, TIOCEXCL); break;
    case 0x540d: rc = ioctl(fd, TIOCNXCL); break;
    case 0x540e: rc = ioctl(fd, TIOCSCTTY, 0); break;
    case 0x540f: rc = ioctl(fd, TIOCGPGRP, argument); break;
    case 0x5410: rc = ioctl(fd, TIOCSPGRP, argument); break;
    case 0x5411: rc = ioctl(fd, TIOCOUTQ, argument); break;
    case 0x5413: case 0x5414: {
        unsigned long native = request == 0x5413 ? TIOCGWINSZ : TIOCSWINSZ;
        int slave;
        rc = ioctl(fd, native, argument);
        if (rc && (slave = open_terminal(fd)) >= 0) {
            rc = ioctl(slave, native, argument);
            close(slave);
        } else if (rc) {
            errno = errno == EPERM ? ENOTTY : errno;
        }
        break;
    }
    case 0x5422: rc = ioctl(fd, TIOCNOTTY); break;
    case 0x5429: {
        pid_t sid = tcgetsid(fd);
        if (sid < 0) rc = -1;
        else *(int *)argument = sid;
        break;
    }
    case 0x80045430: {
        int n = pty_number(fd);
        if (n < 0) { *result = -25; return 1; }
        *(int *)argument = n;
        break;
    }
    case 0x40045431:
        // TIOCSPTLCK: unlocking is Darwin's grant and unlock, there is no locking again
        if (pty_number(fd) < 0) { *result = -25; return 1; }
        if (!*(int *)argument)
            rc = ioctl(fd, TIOCPTYGRANT) || ioctl(fd, TIOCPTYUNLK) ? -1 : 0;
        break;
    case 0x5441: {
        // TIOCGPTPEER: the terminal of this master, opened
        char name[128];
        int flags = (value & 3) | (value & 0x100 ? O_NOCTTY : 0) | (value & 0x800 ? O_NONBLOCK : 0) |
            (value & 0x80000 ? O_CLOEXEC : 0);
        if (ioctl(fd, TIOCPTYGNAME, name)) { *result = -25; return 1; }
        int peer = open(name, flags);
        *result = peer < 0 ? -linux_error(errno) : peer;
        return 1;
    }
    default:
        return 0;
    }
    // a device that takes no ioctl says so its own way, Linux says it is no terminal
    *result = !rc ? 0 : errno == ENODEV || errno == EOPNOTSUPP ? -25 : -linux_error(errno);
    return 1;
}

// a terminal just opened without O_NOCTTY becomes the controlling one of a session that has none, which Darwin leaves
// to TIOCSCTTY
void
tty_opened(int fd, const char *path, int no_ctty)
{
    int saved = errno, current;

    if (no_ctty || strncmp(path, "/dev/tty", 8) || !strcmp(path, "/dev/tty") || getsid(0) != getpid() || !isatty(fd)) {
        errno = saved;
        return;
    }
    if ((current = open("/dev/tty", O_RDWR | O_NOCTTY)) >= 0)
        close(current);
    else
        ioctl(fd, TIOCSCTTY, 0);
    errno = saved;
}

// a write to a master whose terminal nobody has open any more succeeds on Linux, the bytes wait in the terminal's
// input for whoever opens it next. Darwin refuses it with EIO
int
tty_write_closed(int fd)
{
    char name[128];
    int saved = errno, master = saved == EIO && !ioctl(fd, TIOCPTYGNAME, name);

    errno = saved;
    return master;
}

// what a read of nothing is: a master whose terminal nobody has open any more reads as EIO on Linux, as the end of
// the file on Darwin
long
tty_end(int fd)
{
    char name[128];
    int saved = errno;
    long result = !ioctl(fd, TIOCPTYGNAME, name) ? -5 : 0;

    errno = saved;
    return result;
}
