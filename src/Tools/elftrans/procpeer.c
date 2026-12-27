// procpeer.c - /proc/<pid> and process_vm_readv/writev for other elftrans processes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Darwin gives a process no way into another's memory short of task_for_pid, which wants root or an
// entitlement. Each elftrans process instead answers for itself: a thread listens on a socket named by its pid,
// opens /proc/self/... with its own procfs and passes the descriptor back, and reads or writes its own memory
// through the VM, so an unmapped address is an error and not a fault. A guest such as pdlinux looks at its other
// processes this way, all of them elftrans processes of the same user.

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

#include "elftrans.h"

enum { PEER_OPEN = 1, PEER_STAT, PEER_READLINK, PEER_READ, PEER_WRITE, PEER_MAP, PEER_SIGNAL };

typedef struct {
    uint32_t op, flags;
    uint64_t addr, size;
    char path[512];
} PeerRequest;

typedef struct {
    int64_t result;
    uint64_t n;
    struct stat st;
} PeerReply;

#define PEER_CHUNK (1024 * 1024)

static char peer_dir[200];
static int listener = -1;

static void
peer_socket_path(pid_t pid, struct sockaddr_un *sa)
{
    memset(sa, 0, sizeof(*sa));
    sa->sun_family = AF_UNIX;
    snprintf(sa->sun_path, sizeof(sa->sun_path), "%s/%d", peer_dir, (int)pid);
}

static int
peer_dir_setup(void)
{
    if (peer_dir[0])
        return 0;
    const char *dir = getenv("ELFTRANS_PEER_DIR");
    if (dir)
        snprintf(peer_dir, sizeof(peer_dir), "%s", dir);
    else
        snprintf(peer_dir, sizeof(peer_dir), "%s/elftrans-peer-%u", elftrans_tmp(),
            (unsigned)getuid());
    mkdir(peer_dir, 0700);
    return 0;
}

const char *
procpeer_dir(void)
{
    peer_dir_setup();
    return peer_dir;
}

static int
full_read(int fd, void *buf, size_t n)
{
    for (size_t done = 0; done < n;) {
        ssize_t r = read(fd, (char *)buf + done, n - done);
        if (r <= 0) {
            if (r < 0 && errno == EINTR)
                continue;
            return -1;
        }
        done += (size_t)r;
    }
    return 0;
}

static int
full_write(int fd, const void *buf, size_t n)
{
    for (size_t done = 0; done < n;) {
        ssize_t r = write(fd, (const char *)buf + done, n - done);
        if (r <= 0) {
            if (r < 0 && errno == EINTR)
                continue;
            return -1;
        }
        done += (size_t)r;
    }
    return 0;
}

// a reply, with a descriptor riding along when there is one
static void
send_reply(int conn, const PeerReply *reply, int fd, const void *data)
{
    struct iovec iov = { (void *)reply, sizeof(*reply) };
    union {
        struct cmsghdr h;
        char space[CMSG_SPACE(sizeof(int))];
    } control;
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1 };

    if (fd >= 0) {
        memset(&control, 0, sizeof(control));
        msg.msg_control = control.space;
        msg.msg_controllen = sizeof(control.space);
        struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
        c->cmsg_level = SOL_SOCKET, c->cmsg_type = SCM_RIGHTS, c->cmsg_len = CMSG_LEN(sizeof(int));
        memcpy(CMSG_DATA(c), &fd, sizeof(int));
    }
    if (sendmsg(conn, &msg, 0) == (ssize_t)sizeof(*reply) && reply->n && data)
        full_write(conn, data, reply->n);
}

static void
serve(int conn)
{
    PeerRequest q;
    PeerReply reply = { 0 };
    char path[PATH_MAX];

    if (full_read(conn, &q, sizeof(q)))
        return;
    q.path[sizeof(q.path) - 1] = 0;
    switch (q.op) {
    case PEER_OPEN: {
        long result = -2;
        if (!procfs_open(q.path, (int)q.flags, &result))
            result = -2;
        reply.result = result;
        send_reply(conn, &reply, result >= 0 ? (int)result : -1, NULL);
        if (result >= 0)
            procfs_close((int)result), close((int)result);
        return;
    }
    case PEER_STAT: {
        long result = -2;
        if (!procfs_stat(q.path, (int)q.flags, &reply.st, &result))
            result = -2;
        reply.result = result;
        send_reply(conn, &reply, -1, NULL);
        return;
    }
    case PEER_READLINK: {
        long result = -2;
        if (!procfs_readlink(q.path, path, sizeof(path), &result))
            result = -2;
        reply.result = result;
        reply.n = result > 0 ? (uint64_t)result : 0;
        send_reply(conn, &reply, -1, path);
        return;
    }
    case PEER_MAP:
        reply.result = ns_map_write((int)q.flags, q.path);
        send_reply(conn, &reply, -1, NULL);
        return;
    // addr is the thread and size who sent it, of the same user as the socket
    case PEER_SIGNAL:
        reply.result = signals_post_peer((int)q.addr, (int)q.flags, (int)q.size, (unsigned)getuid());
        send_reply(conn, &reply, -1, NULL);
        if (!reply.result && q.flags)
            signals_nudge_peer((int)q.addr, (int)q.flags);
        return;
    case PEER_READ: {
        if (q.size > PEER_CHUNK)
            q.size = PEER_CHUNK;
        char *buf = malloc(q.size ? q.size : 1);
        mach_vm_size_t copied = 0;
        if (!buf) {
            reply.result = -12;
        } else if (mach_vm_read_overwrite(mach_task_self(), q.addr, q.size, (mach_vm_address_t)(uintptr_t)buf,
                       &copied) != KERN_SUCCESS) {
            reply.result = -14;
        } else {
            reply.result = (int64_t)q.size, reply.n = q.size;
        }
        send_reply(conn, &reply, -1, buf);
        free(buf);
        return;
    }
    case PEER_WRITE: {
        if (q.size > PEER_CHUNK) {
            reply.result = -22;
            send_reply(conn, &reply, -1, NULL);
            return;
        }
        char *buf = malloc(q.size ? q.size : 1);
        if (!buf || full_read(conn, buf, q.size)) {
            free(buf);
            return;
        }
        // through the VM as well, so a protected or missing page is an error
        reply.result = mach_vm_write(mach_task_self(), q.addr, (vm_offset_t)(uintptr_t)buf,
                           (mach_msg_type_number_t)q.size) == KERN_SUCCESS ? (int64_t)q.size : -14;
        send_reply(conn, &reply, -1, NULL);
        free(buf);
        return;
    }
    default:
        reply.result = -22;
        send_reply(conn, &reply, -1, NULL);
    }
}

static void *
server(void *unused)
{
    sigset_t all;

    (void)unused;
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    elftrans_signal_stack();
    for (;;) {
        int conn = accept(listener, NULL, NULL);
        if (conn < 0) {
            if (errno == EINTR || errno == ECONNABORTED)
                continue;
            return NULL;
        }
        serve(conn);
        close(conn);
    }
}

// this process answers no more, called where it ends: guests leave through _exit, past any atexit handler
void
procpeer_end(void)
{
    struct sockaddr_un sa;

    if (listener >= 0) {
        peer_socket_path(getpid(), &sa);
        unlink(sa.sun_path);
    }
}

// the listener for this process, again in a forked child, which has a pid of its own
void
procpeer_start(void)
{
    struct sockaddr_un sa;
    pthread_t thread;

    peer_dir_setup();
    if (listener >= 0)
        close(listener);
    listener = fds_hide(socket(AF_UNIX, SOCK_STREAM, 0));
    if (listener < 0)
        return;
    fcntl(listener, F_SETFD, FD_CLOEXEC);
    peer_socket_path(getpid(), &sa);
    unlink(sa.sun_path);
    if (bind(listener, (struct sockaddr *)&sa, sizeof(sa)) || listen(listener, 16) ||
        pthread_create(&thread, NULL, server, NULL)) {
        close(listener);
        listener = -1;
        return;
    }
    pthread_detach(thread);
}

// another process's /proc path: its pid, and the same path as that process names it for itself
int
procpeer_route(const char *path, pid_t *pid, char *self_path, size_t size)
{
    char *end;

    if (!path)
        return 0;
    while (path[0] == '/' && path[1] == '/')
        path++;
    if (strncmp(path, "/proc/", 6) || path[6] < '1' || path[6] > '9')
        return 0;
    long n = strtol(path + 6, &end, 10);
    n = ns_host_pid((int)n);
    if ((*end && *end != '/') || n <= 0 || n == getpid())
        return 0;
    *pid = (pid_t)n;
    snprintf(self_path, size, "/proc/self%s", end);
    return 1;
}

// this process and the others that have a socket here
int
procpeer_pids(pid_t *out, int max)
{
    struct dirent *e;
    DIR *d;
    int n = 0;

    out[n++] = getpid();
    peer_dir_setup();
    if (!(d = opendir(peer_dir)))
        return n;
    while (n < max && (e = readdir(d))) {
        long pid = strtol(e->d_name, NULL, 10);

        // one that was killed leaves its socket behind
        if (pid > 0 && pid != getpid() && !kill((pid_t)pid, 0))
            out[n++] = (pid_t)pid;
    }
    closedir(d);
    return n;
}

static int
peer_connect(pid_t pid)
{
    struct sockaddr_un sa;

    peer_dir_setup();
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    peer_socket_path(pid, &sa);
    // a child that was just made listens in a moment, its parent may look at it right away
    for (int tries = 0; connect(fd, (struct sockaddr *)&sa, sizeof(sa)); tries++) {
        if (tries == 100 || !elftrans_guest_child(pid) || kill(pid, 0)) {
            close(fd);
            return -1;
        }
        usleep(2000);
    }
    return fd;
}

// one request and its reply; data_in goes after the request, data_out takes the reply's bytes
static long
peer_call(pid_t pid, const PeerRequest *q, const void *data_in, void *data_out, size_t out_size, struct stat *st,
    int *fd_out)
{
    PeerReply reply;
    int conn = peer_connect(pid);
    union {
        struct cmsghdr h;
        char space[CMSG_SPACE(sizeof(int))];
    } control;
    struct iovec iov = { &reply, sizeof(reply) };
    struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1, .msg_control = control.space,
        .msg_controllen = sizeof(control.space) };

    if (fd_out)
        *fd_out = -1;
    // no elftrans process answers for that pid: as if it did not exist
    if (conn < 0)
        return -3;
    // a stopped process takes the signal when it goes on, its sender doesn't wait for that
    if (q->op == PEER_SIGNAL)
        setsockopt(conn, SOL_SOCKET, SO_RCVTIMEO, &(struct timeval){ 1, 0 }, sizeof(struct timeval));
    if (full_write(conn, q, sizeof(*q)) || (q->op == PEER_WRITE && full_write(conn, data_in, q->size)) ||
        recvmsg(conn, &msg, MSG_WAITALL) != (ssize_t)sizeof(reply)) {
        close(conn);
        return -5;
    }
    struct cmsghdr *c = CMSG_FIRSTHDR(&msg);
    if (c && c->cmsg_type == SCM_RIGHTS) {
        int fd;
        memcpy(&fd, CMSG_DATA(c), sizeof(int));
        if (fd_out)
            *fd_out = fd;
        else
            close(fd);
    }
    if (reply.n && (reply.n > out_size || !data_out || full_read(conn, data_out, reply.n))) {
        close(conn);
        return -5;
    }
    if (st)
        *st = reply.st;
    close(conn);
    return (long)reply.result;
}

long
procpeer_open(pid_t pid, const char *self_path, int linux_flags)
{
    PeerRequest q = { .op = PEER_OPEN, .flags = (uint32_t)linux_flags };
    int fd;

    snprintf(q.path, sizeof(q.path), "%s", self_path);
    long result = peer_call(pid, &q, NULL, NULL, 0, NULL, &fd);
    if (result == -3)
        return -2;
    if (result >= 0) {
        if (fd < 0)
            return -5;
        fcntl(fd, F_SETFD, FD_CLOEXEC);
        return fd;
    }
    if (fd >= 0)
        close(fd);
    return result;
}

long
procpeer_stat(pid_t pid, const char *self_path, int follow, struct stat *st)
{
    PeerRequest q = { .op = PEER_STAT, .flags = (uint32_t)follow };

    snprintf(q.path, sizeof(q.path), "%s", self_path);
    long result = peer_call(pid, &q, NULL, NULL, 0, st, NULL);
    return result == -3 ? -2 : result;
}

long
procpeer_readlink(pid_t pid, const char *self_path, char *buf, size_t size)
{
    PeerRequest q = { .op = PEER_READLINK };
    char target[PATH_MAX];

    snprintf(q.path, sizeof(q.path), "%s", self_path);
    long result = peer_call(pid, &q, NULL, target, sizeof(target), NULL, NULL);
    if (result == -3)
        return -2;
    if (result > 0) {
        if ((size_t)result > size)
            result = (long)size;
        memcpy(buf, target, (size_t)result);
    }
    return result;
}

// a user namespace's map written from outside, by the parent of the process in it
long
procpeer_map(pid_t pid, int kind, const char *text)
{
    PeerRequest q = { .op = PEER_MAP, .flags = (uint32_t)kind };

    if (strlcpy(q.path, text, sizeof(q.path)) >= sizeof(q.path))
        return -22;
    return peer_call(pid, &q, NULL, NULL, 0, NULL, NULL);
}

// a signal for one thread of another process
long
procpeer_signal(pid_t pid, int tid, int sig)
{
    PeerRequest q = { .op = PEER_SIGNAL, .flags = (uint32_t)sig, .addr = (uint64_t)tid, .size = (uint64_t)getpid() };

    return peer_call(pid, &q, NULL, NULL, 0, NULL, NULL);
}

// bytes from or to another process's memory, in chunks: the count done, else a negative Linux errno
long
procpeer_memory(pid_t pid, int write, uint64_t remote, void *local, size_t n)
{
    size_t done = 0;

    while (done < n) {
        size_t chunk = n - done > PEER_CHUNK ? PEER_CHUNK : n - done;
        PeerRequest q = { .op = write ? PEER_WRITE : PEER_READ, .addr = remote + done, .size = chunk };
        long r = peer_call(pid, &q, (char *)local + done, write ? NULL : (char *)local + done, chunk, NULL, NULL);
        if (r == -3)
            return done ? (long)done : -3;
        if (r < 0)
            return done ? (long)done : r;
        done += chunk;
    }
    return (long)done;
}
