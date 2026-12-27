// events.c - epoll, eventfd, timerfd and select for an elftrans guest, on kqueue, socket pairs and poll
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <mach/mach.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/ttycom.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "elftrans.h"

// PDEventFD's setup ioctl, matching src/Kernel/Extensions/Core/PDEventFD/PDEventFD.h
typedef struct {
    uint64_t initial;
    uint32_t flags, pad;
} PDEventFDSetup;
#define PD_EVENTFD_SETUP _IOW('E', 1, PDEventFDSetup)

#define EPOLLIN 0x001u
#define EPOLLPRI 0x002u
#define EPOLLOUT 0x004u
#define EPOLLERR 0x008u
#define EPOLLHUP 0x010u
#define EPOLLRDHUP 0x2000u
// poll's name for room to write, a number of its own on Linux
#define LINUX_POLLWRNORM 0x100
#define EPOLLONESHOT (1u << 30)
#define EPOLLET (1u << 31)

// Linux's struct epoll_event is packed on x86-64 (12 bytes), naturally aligned on AArch64 (16 bytes)
#ifdef ELFTRANS_GUEST_ARM64
typedef struct {
    uint32_t events;
    uint32_t pad;
    uint64_t data;
} LinuxEpollEvent;
#else
typedef struct __attribute__((packed)) {
    uint32_t events;
    uint64_t data;
} LinuxEpollEvent;
#endif

enum { SPECIAL_NONE, SPECIAL_EPOLL, SPECIAL_EVENT, SPECIAL_TIMER, SPECIAL_SIGNAL, SPECIAL_INOTIFY, SPECIAL_PID, SPECIAL_NETLINK };

typedef struct {
    int fd;
    uint32_t events;
    uint64_t data;
    // closed for reading, which the guest did not ask about: the rest of the hang-up is waited for by edge
    int half;
} Watch;

typedef struct Special {
    int kind;
    // how many descriptors are this one: dup makes another
    int refs;
    // eventfd and timerfd: the end elftrans writes a byte to while the count is nonzero
    int other;
    uint64_t count;
    int semaphore;
    // timerfd
    int clock;
    uint64_t interval_ns, deadline_ns;
    // armed one-shot for a first expiry unlike the interval: periodic from the first time it fires
    int rearm;
    // the timer's name in timer_queue, and the next timer
    uintptr_t id;
    struct Special *next;
    // epoll: what is watched, with the guest's data
    Watch *watches;
    unsigned nwatches, cap;
    // inotify, netlink
    void *inotify, *netlink;
    // pidfd: the process, whose count is 1 once it has ended
    int pid;
} Special;

// signalfd: a record waits on the fd for each signal that arrives. Its size divides a socket's buffer, so none
// is cut in two when that is full
#define MAX_SIGNALFDS 256
typedef struct {
    uint32_t signo;
    int32_t code;
    uint32_t pid, uid;
    int32_t status;
    uint32_t pad[3];
} SignalRecord;
_Static_assert(sizeof(SignalRecord) == 32, "a record's size");
typedef struct {
    _Atomic int other;
    _Atomic uint64_t mask;
} SignalFd;
static SignalFd signalfds[MAX_SIGNALFDS];

#define MAX_SPECIAL 65536
static Special *specials[MAX_SPECIAL];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static int timer_queue = -1;
static Special *timers;
static uintptr_t next_timer = 1;
static int pid_queue = -1;
static int timers_started;
// one past the highest descriptor in specials
static int specials_end;

static Special *
special(int fd, int kind)
{
    Special *s = fd >= 0 && fd < MAX_SPECIAL ? specials[fd] : NULL;

    return s && (!kind || s->kind == kind) ? s : NULL;
}

// specials[fd] is s from now on, lock held
static void
set_special(int fd, Special *s)
{
    specials[fd] = s;
    s->refs++;
    if (fd >= specials_end)
        specials_end = fd + 1;
}

static uint64_t
clock_ns(int linux_clock)
{
    struct timespec ts;

    clock_gettime(linux_clock == 0 ? CLOCK_REALTIME : CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

// the counted fds: one end of a socket pair for the guest, a byte waits on it while the count is nonzero
static long
counted_new(int kind, int flags, uint64_t initial)
{
    int pair[2];
    Special *s;

    // the records of inotify and netlink keep their bounds
    if (socketpair(AF_UNIX, kind == SPECIAL_INOTIFY || kind == SPECIAL_NETLINK ? SOCK_DGRAM : SOCK_STREAM, 0, pair))
        return -linux_error(errno);
    if (pair[0] >= MAX_SPECIAL || !(s = calloc(1, sizeof(*s)))) {
        close(pair[0]), close(pair[1]);
        return -24;
    }
    pair[1] = fds_hide(pair[1]);
    fcntl(pair[1], F_SETFD, FD_CLOEXEC);
    fcntl(pair[1], F_SETFL, O_NONBLOCK);
    if (flags & 0x80000)
        fcntl(pair[0], F_SETFD, FD_CLOEXEC);
    if (flags & 0x800)
        fcntl(pair[0], F_SETFL, O_NONBLOCK);
    s->kind = kind, s->other = pair[1], s->count = initial;
    if (initial)
        send(pair[1], "", 1, 0);
    pthread_mutex_lock(&lock);
    set_special(pair[0], s);
    pthread_mutex_unlock(&lock);
    return pair[0];
}

long
events_eventfd(unsigned initial, int flags)
{
    PDEventFDSetup setup = { initial, flags & 1, 0 };
    long fd;

    if (flags & ~(1 | 0x800 | 0x80000))
        return -22;
    // PDEventFD's device is a real kernel fd, so it survives SCM_RIGHTS. The socket pair is only a fallback
    fd = open("/dev/eventfd", O_RDWR | (flags & 0x800 ? O_NONBLOCK : 0) | (flags & 0x80000 ? O_CLOEXEC : 0));
    if (fd >= 0) {
        if (ioctl((int)fd, PD_EVENTFD_SETUP, &setup) == 0)
            return fd;
        close((int)fd);
    }
    fd = counted_new(SPECIAL_EVENT, flags, initial);
    if (fd >= 0)
        specials[fd]->semaphore = flags & 1;
    return fd;
}

long
events_inotify(int flags)
{
    long fd;

    if (flags & ~(0x800 | 0x80000))
        return -22;
    fd = counted_new(SPECIAL_INOTIFY, flags, 0);
    if (fd >= 0) {
        int room = 512 << 10;

        setsockopt((int)fd, SOL_SOCKET, SO_RCVBUF, &room, sizeof(room));
        setsockopt(specials[fd]->other, SOL_SOCKET, SO_SNDBUF, &room, sizeof(room));
        if (!(specials[fd]->inotify = inotify_new(specials[fd]->other))) {
            events_close((int)fd);
            close((int)fd);
            return -12;
        }
    }
    return fd;
}

long
events_netlink(int flags, int protocol)
{
    long fd = counted_new(SPECIAL_NETLINK, flags, 0);

    if (fd >= 0) {
        int room = 512 << 10;

        setsockopt((int)fd, SOL_SOCKET, SO_RCVBUF, &room, sizeof(room));
        setsockopt(specials[fd]->other, SOL_SOCKET, SO_SNDBUF, &room, sizeof(room));
        if (!(specials[fd]->netlink = netlink_new(specials[fd]->other, protocol))) {
            events_close((int)fd);
            close((int)fd);
            return -12;
        }
    }
    return fd;
}

// eventfd, timerfd and the others are sockets here and none on Linux, where a program may try send() to see
// what it has
int
events_not_socket(int fd)
{
    Special *s = special(fd, SPECIAL_NONE);

    return s && s->kind != SPECIAL_NETLINK;
}

// the netlink socket fd is, or NULL
void *
events_netlink_of(int fd)
{
    Special *s = special(fd, SPECIAL_NETLINK);

    return s ? s->netlink : NULL;
}

// the inotify instance fd is, or NULL
void *
events_inotify_of(int fd)
{
    Special *s = special(fd, SPECIAL_INOTIFY);

    return s ? s->inotify : NULL;
}

// takes the byte that waits while the count is nonzero, lock held
static void
counted_drain(int fd)
{
    char byte;

    while (recv(fd, &byte, 1, MSG_DONTWAIT) == 1) {
    }
}

// a read of a counted fd: 8 bytes of count, blocking (unless O_NONBLOCK) while it is zero
static long
counted_read(int fd, Special *s, void *buf, size_t n)
{
    uint64_t value;

    if (n < 8)
        return -22;
    for (;;) {
        char byte;
        int flags;

        pthread_mutex_lock(&lock);
        if (s->count) {
            value = s->kind == SPECIAL_EVENT && s->semaphore ? 1 : s->count;
            s->count -= value;
            if (!s->count)
                counted_drain(fd);
            pthread_mutex_unlock(&lock);
            memcpy(buf, &value, 8);
            return 8;
        }
        pthread_mutex_unlock(&lock);
        flags = fcntl(fd, F_GETFL);
        if (flags >= 0 && (flags & O_NONBLOCK))
            return -11;
        // waits for the byte, without taking it
        if (recv(fd, &byte, 1, MSG_PEEK) < 0)
            return -linux_error(errno);
    }
}

static long
counted_add(Special *s, uint64_t add)
{
    pthread_mutex_lock(&lock);
    if (add > UINT64_MAX - 1 - s->count) {
        pthread_mutex_unlock(&lock);
        return -11;
    }
    if (!s->count && add)
        send(s->other, "", 1, 0);
    s->count += add;
    pthread_mutex_unlock(&lock);
    return 0;
}


static void
signalfd_host_signal(int native, siginfo_t *si, void *context)
{
    int saved = errno;
    int sig = signals_linux_number(native);
    SignalRecord record = { .signo = (uint32_t)sig, .code = signals_linux_code(si->si_code),
        .pid = (uint32_t)si->si_pid, .uid = si->si_uid };

    (void)context;
    // the converter elftrans runs is no child of the guest's
    if (native == SIGCHLD && !elftrans_guest_child(si->si_pid))
        return;
    if (native == SIGCHLD)
        record.status = si->si_code == CLD_EXITED ? si->si_status : signals_linux_number(si->si_status);

    for (int i = 0; i < MAX_SIGNALFDS; i++) {
        int other = atomic_load(&signalfds[i].other);

        if (other > 0 && (atomic_load(&signalfds[i].mask) & (1ull << (sig - 1))))
            send(other, &record, sizeof(record), MSG_DONTWAIT);
    }
    errno = saved;
}

// a signal for a thread that blocks it, which Linux leaves for a signalfd to take. 0 when none asked for it
int
events_signal(int sig, int code, int pid, int uid)
{
    SignalRecord record = { .signo = (uint32_t)sig, .code = code, .pid = (uint32_t)pid, .uid = (uint32_t)uid };
    int taken = 0;

    for (int i = 0; i < MAX_SIGNALFDS; i++) {
        int other = atomic_load(&signalfds[i].other);

        if (other > 0 && (atomic_load(&signalfds[i].mask) & (1ull << (sig - 1))))
            taken |= send(other, &record, sizeof(record), MSG_DONTWAIT) == (ssize_t)sizeof(record);
    }
    return taken;
}

// signals aimed at the process while every guest thread blocks them land here: a thread that blocks all the others
typedef struct {
    uint64_t mask;
    semaphore_t ready;
} SignalTaker;

static void *
signalfd_thread(void *arg)
{
    SignalTaker *taker = arg;
    uint64_t mask = taker->mask;
    sigset_t set;
    // a handler's prologue looks for its GsBlock at the base of the signal stack
    elftrans_signal_stack();
    sigfillset(&set);
    for (int native = 1; native < 32; native++) {
        int sig = signals_linux_number(native);

        if (native != SIGKILL && native != SIGSTOP && sig < 64 && (mask & (1ull << (sig - 1))))
            sigdelset(&set, native);
    }
    pthread_sigmask(SIG_SETMASK, &set, NULL);
    semaphore_signal(taker->ready);
    for (;;)
        pause();
    return NULL;
}

// the signals that a thread of signalfd_thread takes already
static uint64_t signalfd_covered;

static void
signalfd_watch(uint64_t mask)
{
    struct sigaction sa = {0};
    SignalTaker taker = { 0 };
    pthread_t t;
    sa.sa_sigaction = signalfd_host_signal;
    sa.sa_flags = SA_RESTART | SA_SIGINFO;
    sigfillset(&sa.sa_mask);
    for (int native = 1; native < 32; native++) {
        int sig = signals_linux_number(native);

        if (native != SIGKILL && native != SIGSTOP && sig < 64 && (mask & (1ull << (sig - 1))))
            sigaction(native, &sa, NULL);
    }
    // one more thread only for signals no other takes, they are never told to stop
    pthread_mutex_lock(&lock);
    if ((mask & ~signalfd_covered) &&
        semaphore_create(mach_task_self(), &taker.ready, SYNC_POLICY_FIFO, 0) == KERN_SUCCESS) {
        taker.mask = mask & ~signalfd_covered;
        if (!pthread_create(&t, NULL, signalfd_thread, &taker)) {
            pthread_detach(t);
            signalfd_covered |= mask;
            // a signal sent right after signalfd returns has to find it
            while (semaphore_wait(taker.ready) == KERN_ABORTED) {
            }
        }
        semaphore_destroy(mach_task_self(), taker.ready);
    }
    pthread_mutex_unlock(&lock);
}

long
events_signalfd(int fd, const void *mask_arg, size_t size, int flags)
{
    uint64_t mask;
    long result;

    if (size != 8 || (flags & ~(0x800 | 0x80000)))
        return -22;
    memcpy(&mask, mask_arg, 8);
    // SIGKILL and SIGSTOP cannot be taken
    mask &= ~((1ull << 8) | (1ull << 18));
    pthread_mutex_lock(&lock);
    if (fd >= 0) {
        Special *s = special(fd, SPECIAL_SIGNAL);

        for (int i = 0; s && i < MAX_SIGNALFDS; i++)
            if (atomic_load(&signalfds[i].other) == s->other)
                atomic_store(&signalfds[i].mask, mask);
        pthread_mutex_unlock(&lock);
        if (!s)
            return -22;
        signalfd_watch(mask);
        return fd;
    }
    pthread_mutex_unlock(&lock);
    result = counted_new(SPECIAL_SIGNAL, flags, 0);
    if (result < 0)
        return result;
    pthread_mutex_lock(&lock);
    int slot = 0;
    while (slot < MAX_SIGNALFDS && atomic_load(&signalfds[slot].other))
        slot++;
    if (slot < MAX_SIGNALFDS) {
        atomic_store(&signalfds[slot].mask, mask);
        atomic_store(&signalfds[slot].other, specials[result]->other);
    }
    pthread_mutex_unlock(&lock);
    if (slot == MAX_SIGNALFDS) {
        events_close((int)result);
        close((int)result);
        return -24;
    }
    signalfd_watch(mask);
    return result;
}

// every pidfd of a process that ended becomes readable
static void
pidfd_ended(int pid)
{
    siginfo_t si;

    // Darwin tells before a child can be waited for, Linux after
    for (int tries = 0; tries < 2000; tries++) {
        memset(&si, 0, sizeof(si));
        if (waitid(P_PID, (id_t)pid, &si, WEXITED | WNOWAIT | WNOHANG) || si.si_pid)
            break;
        usleep(tries < 100 ? 50 : 1000);
    }
    pthread_mutex_lock(&lock);
    for (int i = 0; i < specials_end; i++) {
        Special *s = specials[i];

        if (s && s->kind == SPECIAL_PID && s->pid == pid && !s->count) {
            s->count = 1;
            send(s->other, "", 1, 0);
        }
    }
    pthread_mutex_unlock(&lock);
}

static void *
pidfd_thread(void *arg)
{
    int queue = (int)(intptr_t)arg;
    struct kevent ev;
    sigset_t all;

    sigfillset(&all);
    pthread_sigmask(SIG_SETMASK, &all, NULL);
    for (;;) {
        int n = kevent(queue, NULL, 0, &ev, 1, NULL);

        if (n > 0)
            pidfd_ended((int)ev.ident);
        else if (n < 0 && errno != EINTR)
            return NULL;
    }
}

// asks for the end of a process, lock held. An errno, ESRCH for one that ended already
static int
pidfd_watch(int pid)
{
    struct kevent ev;

    if (pid_queue < 0) {
        pthread_t t;
        int queue = kqueue();

        if (queue < 0)
            return errno;
        queue = fds_hide(queue);
        if (pthread_create(&t, NULL, pidfd_thread, (void *)(intptr_t)queue)) {
            close(queue);
            return EAGAIN;
        }
        pthread_detach(t);
        pid_queue = queue;
    }
    EV_SET(&ev, pid, EVFILT_PROC, EV_ADD | EV_ONESHOT, NOTE_EXIT, 0, NULL);
    return kevent(pid_queue, &ev, 1, NULL, 0, NULL) ? errno : 0;
}

// a descriptor for a process, readable once it has ended. It belongs to this process and its forks, passed on in a
// message or through an exec it is only a socket
long
events_pidfd_open(int pid, int flags)
{
    long fd;
    int error;

    // PIDFD_NONBLOCK. PIDFD_THREAD (0x80) has nothing to stand for a thread here
    if (pid <= 0 || (flags & ~0x800))
        return -22;
    if (kill(pid, 0) && errno == ESRCH)
        return signals_has_thread(pid) ? -22 : -3;
    fd = counted_new(SPECIAL_PID, 0x80000 | flags, 0);
    if (fd < 0)
        return fd;
    pthread_mutex_lock(&lock);
    specials[fd]->pid = pid;
    error = pidfd_watch(pid);
    pthread_mutex_unlock(&lock);
    if (error == ESRCH) {
        // ended and not waited for yet
        pidfd_ended(pid);
    } else if (error) {
        events_close((int)fd);
        close((int)fd);
        return -linux_error(error);
    }
    return fd;
}

// the process a pidfd stands for, -1 when it is none
int
events_pidfd(int fd, int *ended)
{
    Special *s;
    int pid = -1;

    pthread_mutex_lock(&lock);
    if ((s = special(fd, SPECIAL_PID))) {
        pid = s->pid;
        *ended = s->count != 0;
    }
    pthread_mutex_unlock(&lock);
    return pid;
}

// 128-byte signalfd_siginfo records, one per signal that arrived
static long
signal_read(int fd, void *buf, size_t n)
{
    SignalRecord records[64];
    ssize_t got;
    size_t count = n / 128;

    if (!count)
        return -22;
    if (count > 64)
        count = 64;
    got = recv(fd, records, count * sizeof(records[0]), (fcntl(fd, F_GETFL) & O_NONBLOCK) ? MSG_DONTWAIT : 0);
    if (got < 0)
        return -linux_error(errno);
    got /= (ssize_t)sizeof(records[0]);
    memset(buf, 0, (size_t)got * 128);
    for (ssize_t i = 0; i < got; i++) {
        uint32_t *out = (uint32_t *)(void *)((char *)buf + i * 128);

        out[0] = records[i].signo, out[2] = (uint32_t)records[i].code;
        out[3] = records[i].pid, out[4] = records[i].uid, out[10] = (uint32_t)records[i].status;
    }
    return got * 128;
}

int
events_read(int fd, void *buf, size_t n, long *result)
{
    Special *s = special(fd, 0);

    if (s && s->kind == SPECIAL_SIGNAL) {
        *result = signal_read(fd, buf, n);
        return 1;
    }
    if (s && s->kind == SPECIAL_INOTIFY) {
        *result = inotify_read(fd, buf, n);
        return 1;
    }
    if (s && s->kind == SPECIAL_PID) {
        *result = -22;
        return 1;
    }
    if (!s || (s->kind != SPECIAL_EVENT && s->kind != SPECIAL_TIMER))
        return 0;
    *result = counted_read(fd, s, buf, n);
    return 1;
}

int
events_write(int fd, const void *buf, size_t n, long *result)
{
    Special *s = special(fd, SPECIAL_EVENT);
    uint64_t add;

    if (!s && (s = special(fd, SPECIAL_NETLINK))) {
        struct iovec v = { (void *)(uintptr_t)buf, n };

        *result = netlink_send(s->netlink, &v, 1);
        return 1;
    }
    if (!s)
        return special(fd, 0) ? (*result = -22, 1) : 0;
    if (n < 8) {
        *result = -22;
        return 1;
    }
    memcpy(&add, buf, 8);
    if (add == UINT64_MAX) {
        *result = -22;
        return 1;
    }
    *result = counted_add(s, add);
    if (!*result)
        *result = 8;
    return 1;
}

// a one-shot first expiry of a periodic timer re-arms it periodic, from the timer thread's point of view
static void
timer_rearm(Special *s)
{
    struct kevent ev;

    EV_SET(&ev, s->id, EVFILT_TIMER, EV_ADD, NOTE_NSECONDS, (int64_t)s->interval_ns, NULL);
    kevent(timer_queue, &ev, 1, NULL, 0, NULL);
}

// timers fire on one thread, through a kqueue
static void *
timer_thread(void *arg)
{
    sigset_t all;

    (void)arg;
    elftrans_signal_stack();
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    for (;;) {
        struct kevent ev;
        Special *s;

        if (kevent(timer_queue, NULL, 0, &ev, 1, NULL) != 1)
            continue;
        pthread_mutex_lock(&lock);
        for (s = timers; s && s->id != ev.ident; s = s->next)
            ;
        if (s && s->deadline_ns) {
            uint64_t fired = ev.data > 0 ? (uint64_t)ev.data : 1, now = clock_ns(s->clock);

            // Darwin repeats the first expiry until it is taken and counts that, the guest asked for it once
            if (!s->interval_ns)
                fired = 1;
            else if (s->rearm)
                fired = 1 + (now > s->deadline_ns ? (now - s->deadline_ns) / s->interval_ns : 0);
            if (!s->count)
                send(s->other, "", 1, 0);
            s->count += fired;
            if (s->interval_ns) {
                s->deadline_ns += (s->rearm ? fired - 1 : fired) * s->interval_ns + (s->rearm ? s->interval_ns : 0);
                if (s->rearm) {
                    s->rearm = 0;
                    timer_rearm(s);
                }
            } else {
                s->deadline_ns = 0;
            }
        }
        pthread_mutex_unlock(&lock);
    }
    return NULL;
}

// the queue and its thread, lock held
static int
timers_start(void)
{
    pthread_t t;

    if (timers_started)
        return 0;
    if (timer_queue < 0) {
        timer_queue = fds_hide(kqueue());
        if (timer_queue < 0)
            return -1;
        fcntl(timer_queue, F_SETFD, FD_CLOEXEC);
    }
    if (pthread_create(&t, NULL, timer_thread, NULL))
        return -1;
    pthread_detach(t);
    timers_started = 1;
    return 0;
}

long
events_timerfd_create(int clock, int flags)
{
    long fd;

    // CLOCK_REALTIME, CLOCK_MONOTONIC, CLOCK_BOOTTIME and the alarm clocks
    if ((clock != 0 && clock != 1 && clock != 7 && clock != 8 && clock != 9) || (flags & ~(0x800 | 0x80000)))
        return -22;
    fd = counted_new(SPECIAL_TIMER, flags, 0);
    if (fd >= 0) {
        Special *s = specials[fd];

        s->clock = clock == 0 || clock == 8 ? 0 : 1;
        pthread_mutex_lock(&lock);
        s->id = next_timer++, s->next = timers, timers = s;
        pthread_mutex_unlock(&lock);
    }
    return fd;
}

typedef struct {
    int64_t interval_sec, interval_nsec, value_sec, value_nsec;
} LinuxItimerspec;

static void
timer_get(Special *s, LinuxItimerspec *out)
{
    uint64_t now = clock_ns(s->clock), left = s->deadline_ns > now ? s->deadline_ns - now : (s->deadline_ns ? 1 : 0);

    out->interval_sec = (int64_t)(s->interval_ns / 1000000000ull);
    out->interval_nsec = (int64_t)(s->interval_ns % 1000000000ull);
    out->value_sec = (int64_t)(left / 1000000000ull), out->value_nsec = (int64_t)(left % 1000000000ull);
}

long
events_timerfd_settime(int fd, int flags, const void *value_arg, void *old_arg)
{
    const LinuxItimerspec *value = value_arg;
    LinuxItimerspec *old = old_arg;
    Special *s = special(fd, SPECIAL_TIMER);
    struct kevent ev;
    uint64_t now, start, interval;

    if (!s)
        return -9;
    if (!value || (flags & ~3) || value->value_nsec < 0 || value->value_nsec >= 1000000000 || value->interval_nsec < 0 ||
        value->interval_nsec >= 1000000000 || value->value_sec < 0 || value->interval_sec < 0)
        return -22;
    if (old)
        guest_writable(old, sizeof(*old));
    pthread_mutex_lock(&lock);
    if (timers_start()) {
        pthread_mutex_unlock(&lock);
        return -12;
    }
    if (old)
        timer_get(s, old);
    now = clock_ns(s->clock);
    start = guest_ns(value->value_sec, value->value_nsec);
    interval = guest_ns(value->interval_sec, value->interval_nsec);
    EV_SET(&ev, s->id, EVFILT_TIMER, EV_DELETE, 0, 0, NULL);
    kevent(timer_queue, &ev, 1, NULL, 0, NULL);
    s->interval_ns = interval, s->deadline_ns = 0, s->rearm = 0;
    // what expired before and nobody read is gone, and an expiry the timer thread already holds finds no timer
    s->id = next_timer++, s->count = 0;
    counted_drain(fd);
    if (start) {
        uint64_t first = flags & 1 ? (start > now ? start - now : 1) : start;

        s->deadline_ns = now + first;
        // the first expiry, then the interval: a periodic timer the first time it is armed is late by
        // nothing, Darwin's periodic timers start one interval out
        if (interval && first == interval) {
            EV_SET(&ev, s->id, EVFILT_TIMER, EV_ADD, NOTE_NSECONDS, (int64_t)interval, NULL);
        } else {
            EV_SET(&ev, s->id, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_NSECONDS, (int64_t)first, NULL);
        }
        if (kevent(timer_queue, &ev, 1, NULL, 0, NULL)) {
            pthread_mutex_unlock(&lock);
            return -linux_error(errno);
        }
        s->rearm = interval && first != interval;
    }
    pthread_mutex_unlock(&lock);
    return 0;
}

long
events_timerfd_gettime(int fd, void *out_arg)
{
    LinuxItimerspec *out = out_arg;
    Special *s = special(fd, SPECIAL_TIMER);

    if (!s)
        return -9;
    guest_writable(out, sizeof(*out));
    pthread_mutex_lock(&lock);
    timer_get(s, out);
    pthread_mutex_unlock(&lock);
    return 0;
}

long
events_epoll_create(int flags)
{
    int kq;
    Special *s;

    if (flags & ~0x80000)
        return -22;
    if ((kq = kqueue()) < 0)
        return -linux_error(errno);
    if (kq >= MAX_SPECIAL || !(s = calloc(1, sizeof(*s)))) {
        close(kq);
        return -24;
    }
    // Darwin makes every kqueue close on exec
    fcntl(kq, F_SETFD, flags & 0x80000 ? FD_CLOEXEC : 0);
    s->kind = SPECIAL_EPOLL;
    pthread_mutex_lock(&lock);
    set_special(kq, s);
    pthread_mutex_unlock(&lock);
    return kq;
}

static Watch *
watch_of(Special *e, int fd)
{
    for (unsigned i = 0; i < e->nwatches; i++) {
        if (e->watches[i].fd == fd)
            return &e->watches[i];
    }
    return NULL;
}

// whether the other end of fd can go away, which Linux tells even those who asked for nothing
static int
can_hang_up(int fd)
{
    struct stat st;

    return !fstat(fd, &st) && (S_ISSOCK(st.st_mode) || S_ISFIFO(st.st_mode) || (S_ISCHR(st.st_mode) && isatty(fd)));
}

// waits for the end of what fd reads and not for data: more than any buffer holds
static void
watch_end(int kq, int fd, unsigned short flags, void *data)
{
    struct kevent ev;

    EV_SET(&ev, (uintptr_t)fd, EVFILT_READ, EV_ADD | flags, NOTE_LOWAT, INT32_MAX, data);
    kevent(kq, &ev, 1, NULL, 0, NULL);
}

// what Linux says of an fd that Darwin calls hung up, which it does for either half of a socket: EPOLLHUP only with both
// closed, a peer that has sent its last is EPOLLIN and EPOLLRDHUP. poll's bits are the same ones
static uint32_t
hang_up_events(int fd)
{
    struct pollfd in = { fd, POLLIN, 0 }, out = { fd, POLLOUT, 0 };
    struct stat st;
    uint32_t bits = 0;
    int flags = fcntl(fd, F_GETFL), waiting = 0;

    if (flags < 0 || fstat(fd, &st))
        return 0;
    if (!S_ISSOCK(st.st_mode)) {
        char name[128];

        // a terminal has its end to read, EIO for a master. That matters where Darwin hangs one up and Linux does not:
        // when the session's leader ends and the master's process has the terminal open too
        if (S_ISCHR(st.st_mode))
            return EPOLLHUP | EPOLLIN | (ioctl(fd, TIOCPTYGNAME, name) ? EPOLLOUT | EPOLLERR : 0);
        if ((flags & O_ACCMODE) == O_WRONLY)
            return EPOLLOUT | EPOLLERR;
        return EPOLLHUP | (!ioctl(fd, FIONREAD, &waiting) && waiting > 0 ? EPOLLIN : 0);
    }
    poll(&in, 1, 0), poll(&out, 1, 0);
    if (in.revents & (POLLIN | POLLHUP))
        bits |= EPOLLIN | (in.revents & POLLHUP ? EPOLLRDHUP : 0);
    if (out.revents & (POLLOUT | POLLHUP))
        bits |= EPOLLOUT;
    return bits | (in.revents & out.revents & POLLHUP ? EPOLLHUP : 0);
}

// the kqueue filters for a watch: read and write, level or edge triggered, one-shot
static int
watch_apply(int kq, int fd, uint32_t events, int add)
{
    struct kevent ev[2];
    unsigned short flags = (events & EPOLLET ? EV_CLEAR : 0) | (events & EPOLLONESHOT ? EV_ONESHOT : 0);
    int n = 0;

    EV_SET(&ev[n++], (uintptr_t)fd, EVFILT_READ, add && (events & EPOLLIN) ? EV_ADD | flags : EV_DELETE, 0, 0, NULL);
    EV_SET(&ev[n++], (uintptr_t)fd, EVFILT_WRITE, add && (events & EPOLLOUT) ? EV_ADD | flags : EV_DELETE, 0, 0, NULL);
    // deleting a filter that was never added fails with ENOENT, which says nothing: each change on its own
    for (int i = 0; i < n; i++) {
        // a file that cannot be waited on: EINVAL here, EPERM on Linux
        if (kevent(kq, &ev[i], 1, NULL, 0, NULL) && !(ev[i].flags & EV_DELETE))
            return errno == EINVAL ? -1 : -linux_error(errno);
    }
    // EPOLLOUT alone sees both halves closed by itself
    if (add && !(events & EPOLLIN) && (!(events & EPOLLOUT) || (events & EPOLLRDHUP)) && can_hang_up(fd))
        watch_end(kq, fd, flags, NULL);
    return 0;
}

long
events_epoll_ctl(int epfd, int op, int fd, const void *event_arg)
{
    const LinuxEpollEvent *event = event_arg;
    Special *e = special(epfd, SPECIAL_EPOLL);
    Watch *w;
    long rc = 0;

    if (!e)
        return special(epfd, 0) || fcntl(epfd, F_GETFD) >= 0 ? -22 : -9;
    if (fd == epfd)
        return -22;
    if (fcntl(fd, F_GETFD) < 0)
        return -9;
    if (op == 1 || op == 3)
        guest_readable(event, sizeof(*event));
    pthread_mutex_lock(&lock);
    w = watch_of(e, fd);
    if (op == 1) {
        if (w) {
            rc = -17;
        } else if (e->nwatches == e->cap &&
                   !(e->watches = realloc(e->watches, (e->cap = e->cap ? e->cap * 2 : 16) * sizeof(Watch)))) {
            rc = -12;
        } else {
            w = &e->watches[e->nwatches++];
            w->fd = fd, w->events = event->events, w->data = event->data, w->half = 0;
            if ((rc = watch_apply(epfd, fd, event->events, 1)))
                e->nwatches--;
        }
    } else if (op == 3) {
        if (!w) {
            rc = -2;
        } else {
            w->events = event->events, w->data = event->data, w->half = 0;
            watch_apply(epfd, fd, 0, 0);
            rc = watch_apply(epfd, fd, event->events, 1);
        }
    } else if (op == 2) {
        if (!w) {
            rc = -2;
        } else {
            watch_apply(epfd, fd, 0, 0);
            *w = e->watches[--e->nwatches];
        }
    } else {
        rc = -22;
    }
    pthread_mutex_unlock(&lock);
    return rc;
}

static int
epoll_collect(int epfd, Special *e, LinuxEpollEvent *out, int max, struct kevent *ev, int n);

long
events_epoll_wait(int epfd, void *out, int max, int64_t timeout_ns, const uint64_t *mask)
{
    Special *e = special(epfd, SPECIAL_EPOLL);
    struct kevent ev[256];
    uint64_t end = timeout_ns > 0 ? clock_ns(1) + (uint64_t)timeout_ns : 0;

    if (!e)
        return fcntl(epfd, F_GETFD) < 0 ? -9 : -22;
    if (max <= 0)
        return -22;
    for (;;) {
        struct timespec ts = {0}, *tp = NULL;
        int64_t left = timeout_ns;
        int n;

        if (timeout_ns > 0) {
            uint64_t now = clock_ns(1);
            left = now < end ? (int64_t)(end - now) : 0;
        }
        if (mask) {
            // under a mask of its own the wait is a poll of the kqueue, the events are then there to take
            struct pollfd p = { epfd, POLLIN, 0 };
            long ready = events_poll(&p, 1, left, mask);
            if (ready <= 0)
                return ready;
            tp = &ts;
        } else if (left >= 0) {
            ts.tv_sec = left / 1000000000, ts.tv_nsec = left % 1000000000;
            tp = &ts;
        }
        // no more than the guest has room for: one taken and not told, edge-triggered or one-shot, would be lost
        n = kevent(epfd, NULL, 0, ev, max < 256 ? max : 256, tp);
        if (n < 0) {
            if (errno == EINTR && !signals_pending())
                continue;
            return -linux_error(errno);
        }
        int count = epoll_collect(epfd, e, out, max, ev, n);
        // events the guest did not ask for are none: the rest of the wait
        if (count || (!n && !mask) || !left)
            return count;
    }
}

// kqueue's events as epoll's, how many there are
static int
epoll_collect(int epfd, Special *e, LinuxEpollEvent *out, int max, struct kevent *ev, int n)
{
    int count = 0, owner[256];

    if (n > 0)
        guest_writable(out, (size_t)(n < max ? n : max) * sizeof(*out));
    pthread_mutex_lock(&lock);
    for (int i = 0; i < n; i++) {
        int fd = (int)ev[i].ident, j;
        Watch *w = watch_of(e, fd);
        uint32_t bits = 0;

        if (!w)
            continue;
        if (ev[i].flags & EV_ERROR) {
            bits = EPOLLERR;
        } else if (ev[i].flags & EV_EOF) {
            bits = hang_up_events(fd) | (ev[i].fflags ? EPOLLERR : 0);
        } else {
            bits = ev[i].filter == EVFILT_READ ? EPOLLIN : EPOLLOUT;
            // its other half may be ready too and not have fitted, or have had its edge before: Linux says both
            struct pollfd both = { fd, POLLIN | POLLOUT, 0 };
            if ((n >= max || (w->events & EPOLLET)) && (w->events & EPOLLIN) && (w->events & EPOLLOUT) &&
                poll(&both, 1, 0) == 1)
                bits |= both.revents & POLLHUP ? hang_up_events(fd) : (uint32_t)(both.revents & (POLLIN | POLLOUT));
        }
        bits &= w->events | EPOLLERR | EPOLLHUP;
        if (!bits) {
            if (ev[i].filter == EVFILT_READ && !w->half) {
                struct kevent level;

                w->half = 1;
                EV_SET(&level, (uintptr_t)fd, EVFILT_READ, EV_DELETE, 0, 0, NULL);
                kevent(epfd, &level, 1, NULL, 0, NULL);
                watch_end(epfd, fd, EV_CLEAR, NULL);
            }
            continue;
        }
        // the read and write filters of one fd are one Linux event
        for (j = 0; j < count && owner[j] != fd; j++) {
        }
        if (j < count) {
            out[j].events |= bits;
        } else if (count < max && count < 256) {
            out[count].events = bits, out[count].data = w->data;
            owner[count++] = fd;
        }
        // one-shot: disabled until rearmed with EPOLL_CTL_MOD, as Linux does
        if (w->events & EPOLLONESHOT)
            watch_apply(epfd, fd, 0, 0);
    }
    pthread_mutex_unlock(&lock);
    return count;
}

// the last descriptor of it went: its state and its hidden end, lock held
static void
special_free(Special *s)
{
    if (s->kind == SPECIAL_TIMER) {
        struct kevent ev;

        EV_SET(&ev, s->id, EVFILT_TIMER, EV_DELETE, 0, 0, NULL);
        kevent(timer_queue, &ev, 1, NULL, 0, NULL);
        for (Special **link = &timers; *link; link = &(*link)->next)
            if (*link == s) {
                *link = s->next;
                break;
            }
    }
    if (s->kind == SPECIAL_SIGNAL) {
        for (int i = 0; i < MAX_SIGNALFDS; i++) {
            if (atomic_load(&signalfds[i].other) == s->other) {
                atomic_store(&signalfds[i].mask, 0);
                atomic_store(&signalfds[i].other, 0);
            }
        }
    }
    if (s->inotify)
        inotify_free(s->inotify);
    if (s->netlink)
        netlink_free(s->netlink);
    if (s->other > 0)
        close(s->other);
    free(s->watches);
    free(s);
}

// a descriptor that arrived over SCM_RIGHTS
void
events_adopt(int fd)
{
    Special *s;

    // the kernel just handed this number out, so whatever special had it is gone
    pthread_mutex_lock(&lock);
    if ((s = special(fd, 0))) {
        specials[fd] = NULL;
        if (!--s->refs)
            special_free(s);
    }
    pthread_mutex_unlock(&lock);
}

// the epolls a program run by exec keeps, a kqueue ends there. For each its descriptors, then what it watches:
// "4,6:5/1/2a,7/1/0;" in hex. NULL for none
char *
events_exec_state(void)
{
    char *text = NULL;
    size_t size = 0;
    FILE *f = NULL;

    pthread_mutex_lock(&lock);
    for (int i = 0; i < specials_end; i++) {
        Special *s = specials[i];
        const char *between = "";

        if (!s || s->kind != SPECIAL_EPOLL || fcntl(i, F_GETFD))
            continue;
        int first = 0;
        while (specials[first] != s || fcntl(first, F_GETFD))
            first++;
        if (first < i || (!f && !(f = open_memstream(&text, &size))))
            continue;
        for (int k = i; k < specials_end; k++)
            if (specials[k] == s && !fcntl(k, F_GETFD))
                fprintf(f, "%s%x", between, (unsigned)k), between = ",";
        between = ":";
        for (unsigned w = 0; w < s->nwatches; w++)
            if (!fcntl(s->watches[w].fd, F_GETFD))
                fprintf(f, "%s%x/%x/%llx", between, (unsigned)s->watches[w].fd, s->watches[w].events,
                    (unsigned long long)s->watches[w].data), between = ",";
        fputc(';', f);
    }
    pthread_mutex_unlock(&lock);
    if (f)
        fclose(f);
    return text;
}

void
events_exec_restore(const char *state)
{
    char *p = (char *)(uintptr_t)state;

    while (*p) {
        int first = -1;

        for (;; p++) {
            int fd = (int)strtoul(p, &p, 16);

            if (first < 0) {
                int made = (int)events_epoll_create(0);

                if (made < 0)
                    return;
                if ((first = fd) != made) {
                    dup2(made, fd);
                    events_dup(made, fd);
                    events_close(made);
                    close(made);
                }
            } else {
                dup2(first, fd);
                events_dup(first, fd);
            }
            if (*p != ',')
                break;
        }
        while (*p == ':' || *p == ',') {
            LinuxEpollEvent event = {0};
            int fd = (int)strtoul(p + 1, &p, 16);

            event.events = *p ? (uint32_t)strtoul(p + 1, &p, 16) : 0;
            event.data = *p ? strtoull(p + 1, &p, 16) : 0;
            events_epoll_ctl(first, 1, fd, &event);
        }
        if (*p != ';')
            return;
        p++;
    }
}

// which epolls close on exec, to be asked before a fork: a child does not have them
static unsigned char epoll_cloexec[MAX_SPECIAL];

// the child of a fork: kqueues do not cross, so each epoll gets a new one at its old number with the same watches,
// pidfds are watched again,
// and the thread that timers fire on is made again when one is next set
void
events_fork_prepare(void)
{
    pthread_mutex_lock(&lock);
    for (int i = 0; i < specials_end; i++)
        if (special(i, SPECIAL_EPOLL))
            epoll_cloexec[i] = fcntl(i, F_GETFD) == FD_CLOEXEC;
}

void
events_fork_parent(void)
{
    pthread_mutex_unlock(&lock);
}

// the parent's thread tells only the parent. A child's timerfds get a socket pair and expiries of their own, counted
// for each process apart where Linux has one count for both
static void
timerfds_fork_child(void)
{
    for (Special *s = timers; s; s = s->next) {
        int pair[2], moved = 0;

        if (s->kind != SPECIAL_TIMER || socketpair(AF_UNIX, SOCK_STREAM, 0, pair))
            continue;
        for (int i = 0; i < specials_end; i++) {
            if (specials[i] != s)
                continue;
            int on = fcntl(i, F_GETFD), flags = fcntl(i, F_GETFL);

            if (dup2(pair[0], i) < 0)
                continue;
            fcntl(i, F_SETFD, on), fcntl(i, F_SETFL, flags & O_NONBLOCK);
            moved = 1;
        }
        close(pair[0]);
        if (!moved) {
            close(pair[1]);
            continue;
        }
        close(s->other);
        s->other = fds_hide(pair[1]);
        fcntl(s->other, F_SETFD, FD_CLOEXEC);
        fcntl(s->other, F_SETFL, O_NONBLOCK);
        if (s->count)
            send(s->other, "", 1, 0);
        if (s->deadline_ns && !timers_start()) {
            uint64_t now = clock_ns(s->clock);
            struct kevent ev;

            // one shot to the next expiry, then the interval
            EV_SET(&ev, s->id, EVFILT_TIMER, EV_ADD | EV_ONESHOT, NOTE_NSECONDS,
                (int64_t)(s->deadline_ns > now ? s->deadline_ns - now : 1), NULL);
            s->rearm = s->interval_ns != 0;
            kevent(timer_queue, &ev, 1, NULL, 0, NULL);
        }
    }
}

void
events_fork_child(void)
{
    uint64_t signals = 0;

    pthread_mutex_unlock(&lock);
    timers_started = 0, timer_queue = -1, pid_queue = -1;
    timerfds_fork_child();
    // the threads that take signals for signalfds stayed with the parent
    signalfd_covered = 0;
    for (int i = 0; i < MAX_SIGNALFDS; i++)
        if (atomic_load(&signalfds[i].other))
            signals |= atomic_load(&signalfds[i].mask);
    if (signals)
        signalfd_watch(signals);
    for (int i = 0; i < specials_end; i++) {
        Special *s = specials[i];
        int kq, same = -1;

        if (s && s->kind == SPECIAL_PID && !s->count && pidfd_watch(s->pid) == ESRCH) {
            s->count = 1;
            send(s->other, "", 1, 0);
        }
        if (!s || s->kind != SPECIAL_EPOLL)
            continue;
        for (int k = 0; k < i && same < 0; k++)
            if (specials[k] == s)
                same = k;
        if (same >= 0) {
            dup2(same, i);
            fcntl(i, F_SETFD, epoll_cloexec[i] ? FD_CLOEXEC : 0);
            continue;
        }
        if ((kq = kqueue()) < 0)
            continue;
        if (kq != i) {
            dup2(kq, i);
            close(kq);
        }
        fcntl(i, F_SETFD, epoll_cloexec[i] ? FD_CLOEXEC : 0);
        for (unsigned w = 0; w < s->nwatches; w++)
            watch_apply(i, s->watches[w].fd, s->watches[w].events, 1);
    }
}

// newfd is the same open file as fd from now on
void
events_dup(int fd, int newfd)
{
    pthread_mutex_lock(&lock);
    if (newfd >= 0 && newfd < MAX_SPECIAL && special(fd, 0) && !specials[newfd])
        set_special(newfd, specials[fd]);
    pthread_mutex_unlock(&lock);
}

// the fd goes: its state, and every epoll's watch on it
void
events_close(int fd)
{
    Special *s;

    pthread_mutex_lock(&lock);
    for (int i = 0; i < specials_end; i++) {
        Special *e = specials[i];
        Watch *w;

        if (!e || e->kind != SPECIAL_EPOLL || !(w = watch_of(e, fd)))
            continue;
        *w = e->watches[--e->nwatches];
    }
    if ((s = special(fd, 0))) {
        specials[fd] = NULL;
        if (!--s->refs)
            special_free(s);
    }
    pthread_mutex_unlock(&lock);
}

// an fd whose hang-up is waited for by itself: neither data nor room is asked for, or EPOLLRDHUP without data
static int
waits_for_end(short events)
{
    return !(events & (POLLIN | POLLRDNORM)) &&
        (!(events & (POLLOUT | LINUX_POLLWRNORM)) || (events & EPOLLRDHUP));
}

// a timerfd, signalfd, inotify instance or pidfd is never ready for writing
static int
only_read(int fd)
{
    Special *s = special(fd, 0);

    return s && (s->kind == SPECIAL_TIMER || s->kind == SPECIAL_SIGNAL || s->kind == SPECIAL_INOTIFY || s->kind == SPECIAL_PID);
}

// only a socket has urgent data. Darwin says it of a pipe or a terminal whenever there is anything to read
static int
never_urgent(int fd)
{
    struct stat st;

    return !fstat(fd, &st) && !S_ISSOCK(st.st_mode);
}

// poll with a timeout in nanoseconds, -1 for none, and the signal mask to wait under when there is one. Linux's bits
// are Darwin's but for POLLWRNORM and the ones past it, and POLLRDHUP, which Darwin does not have
long
events_poll(struct pollfd *fds, unsigned count, int64_t timeout_ns, const uint64_t *mask)
{
    const short same = POLLIN | POLLPRI | POLLOUT | POLLRDNORM | POLLRDBAND;
    struct pollfd small[64], *all = fds;
    uint64_t end = timeout_ns > 0 ? clock_ns(1) + (uint64_t)timeout_ns : 0;
    unsigned n = count;
    int copied = mask != NULL, ends = -1;
    long result;

    for (unsigned i = 0; i < count; i++)
        copied |= (fds[i].events & (~same | POLLPRI | POLLRDBAND)) || waits_for_end(fds[i].events) || only_read(fds[i].fd);
    if (count)
        guest_writable(fds, count * sizeof(*fds));
    if (copied) {
        if (count + 2 > sizeof(small) / sizeof(small[0])) {
            if (!(all = malloc((count + 2) * sizeof(*all))))
                return -12;
        } else {
            all = small;
        }
        for (unsigned i = 0; i < count; i++) {
            short want = fds[i].events;

            all[i].fd = fds[i].fd, all[i].revents = 0;
            all[i].events = (short)((want & same) | (want & LINUX_POLLWRNORM ? POLLOUT : 0));
            // the socket below it always has room
            if (only_read(all[i].fd))
                all[i].events &= ~POLLOUT;
            if ((want & (POLLPRI | POLLRDBAND)) && never_urgent(all[i].fd))
                all[i].events &= ~(POLLPRI | POLLRDBAND);
            if (all[i].fd < 0 || !waits_for_end(want))
                continue;
            if (fcntl(all[i].fd, F_GETFD) < 0) {
                // with nothing to wait for Darwin does not look whether it is open
                all[i].events = POLLIN;
            } else if (can_hang_up(all[i].fd) && (ends >= 0 || (ends = kqueue()) >= 0)) {
                watch_end(ends, all[i].fd, EV_CLEAR, (void *)(uintptr_t)i);
            }
        }
        // slot count is the wake-up of a wait under a mask, the one after it the hang-ups
        all[count].fd = mask ? signals_wake_begin(*mask) : -1, all[count].events = POLLIN, all[count].revents = 0;
        all[count + 1].fd = ends, all[count + 1].events = POLLIN, all[count + 1].revents = 0;
        n = count + 2;
    }
    for (;;) {
        int64_t left = timeout_ns;
        int timeout, ready;

        if (timeout_ns > 0) {
            uint64_t now = clock_ns(1);
            left = now < end ? (int64_t)(end - now) : 0;
        }
        if (mask && signals_pending()) {
            result = -4;
            break;
        }
        timeout = left < 0 ? -1 : left / 1000000 >= INT32_MAX ? INT32_MAX : (int)((left + 999999) / 1000000);
        ready = poll(all, n, timeout);
        // interrupted by nothing the guest knows of: the rest of the wait
        if (ready < 0 && errno == EINTR && !signals_pending())
            continue;
        result = ready < 0 ? -linux_error(errno) : 0;
        if (ready > 0) {
            struct kevent ev;
            const struct timespec none = {0};

            // two fds of one number share a kqueue's event, each looks for itself. A terminal's comes for data too
            while (ends >= 0 && all[count + 1].revents && kevent(ends, NULL, 0, &ev, 1, &none) == 1)
                for (unsigned i = 0; i < count; i++)
                    if ((ev.flags & EV_EOF) && all[i].fd == (int)ev.ident && waits_for_end(fds[i].events))
                        all[i].revents |= POLLHUP;
            for (unsigned i = 0; i < count; i++) {
                short want = fds[i].events, got = all[i].revents;

                if (!got)
                    continue;
                // open, so it is a device or a directory that Darwin cannot wait for: always ready
                if ((got & POLLNVAL) && fcntl(all[i].fd, F_GETFD) >= 0)
                    got = POLLIN | POLLOUT;
                if (got & POLLHUP)
                    got = (short)((got & (POLLERR | POLLNVAL)) | (short)hang_up_events(all[i].fd));
                if (got & POLLIN)
                    got |= POLLRDNORM;
                if (got & POLLOUT)
                    got |= LINUX_POLLWRNORM;
                all[i].revents = got & (want | POLLERR | POLLHUP | POLLNVAL);
                // half closed, which Darwin would say again at once: no urgent data comes any more
                if (!all[i].revents && waits_for_end(want))
                    all[i].events &= ~(POLLPRI | POLLRDBAND);
                result += all[i].revents != 0;
            }
            if (!result) {
                if (signals_pending()) {
                    result = -4;
                    break;
                }
                if (mask) {
                    signals_wake_end();
                    signals_wake_begin(*mask);
                }
                continue;
            }
        }
        break;
    }
    if (mask)
        signals_wake_end();
    if (ends >= 0)
        close(ends);
    if (copied && result >= 0)
        for (unsigned i = 0; i < count; i++)
            fds[i].revents = all[i].revents;
    if (all != fds && all != small)
        free(all);
    return result;
}

// select through poll: Linux's fd_set is a bitmap of longs like Darwin's. More descriptors than a process may have are
// not looked at
long
events_select(int nfds, uint64_t *rd, uint64_t *wr, uint64_t *ex, int64_t timeout_ns, const uint64_t *mask)
{
    struct pollfd few[1024], *fds = few;
    unsigned n = 0;
    long ready;

    if (nfds < 0)
        return -22;
    if (nfds > getdtablesize())
        nfds = getdtablesize();
    size_t bytes = ((size_t)nfds + 63) / 64 * 8;
    for (int k = 0; bytes && k < 3; k++) {
        uint64_t *set = k == 0 ? rd : k == 1 ? wr : ex;
        if (set)
            guest_writable(set, bytes);
    }
    if (nfds > 1024 && !(fds = malloc((size_t)nfds * sizeof(*fds))))
        return -12;
    for (int fd = 0; fd < nfds; fd++) {
        uint64_t bit = 1ull << (fd % 64);
        short want = (rd && (rd[fd / 64] & bit) ? POLLIN : 0) | (wr && (wr[fd / 64] & bit) ? POLLOUT : 0) |
                     (ex && (ex[fd / 64] & bit) ? POLLPRI : 0);

        if (want)
            fds[n].fd = fd, fds[n].events = want, fds[n].revents = 0, n++;
    }
    ready = events_poll(fds, n, timeout_ns, mask);
    for (unsigned i = 0; ready > 0 && i < n; i++)
        if (fds[i].revents & POLLNVAL)
            ready = -9;
    if (ready >= 0) {
        ready = 0;
        if (rd)
            memset(rd, 0, bytes);
        if (wr)
            memset(wr, 0, bytes);
        if (ex)
            memset(ex, 0, bytes);
        for (unsigned i = 0; i < n; i++) {
            uint64_t bit = 1ull << (fds[i].fd % 64);
            short got = fds[i].revents;

            if (rd && (fds[i].events & POLLIN) && (got & (POLLIN | POLLHUP | POLLERR)))
                rd[fds[i].fd / 64] |= bit, ready++;
            if (wr && (fds[i].events & POLLOUT) && (got & (POLLOUT | POLLERR)))
                wr[fds[i].fd / 64] |= bit, ready++;
            if (ex && (fds[i].events & POLLPRI) && (got & POLLPRI))
                ex[fds[i].fd / 64] |= bit, ready++;
        }
    }
    if (fds != few)
        free(fds);
    return ready;
}
