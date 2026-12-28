// net.c - Linux sockets on Darwin's: addresses, families, options and the calls that take them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include <sys/uio.h>
#include <sys/ucred.h>
#include <sys/un.h>
#include <unistd.h>
#include "elftrans.h"

#define LINUX_AF_UNIX 1
#define LINUX_AF_INET 2
#define LINUX_AF_INET6 10
#define LINUX_AF_NETLINK 16

// a Linux sockaddr as Darwin's: the family is a 16-bit field there, a length and an 8-bit family here
// Linux's abstract socket names (a leading NUL, no file behind them) have no Darwin counterpart: each is a socket file
// in one directory (fds_shared_dir), named by the abstract name in hex, or by a hash of it when the hex would not fit
// sun_path
#define ABSTRACT_DIR ".elftrans-abstract"

// the file's name when path is one of them, else NULL
static const char *
abstract_file(const char *path)
{
    static const char dir[] = "/tmp/" ABSTRACT_DIR;

    if (strncmp(path, dir, sizeof(dir) - 1))
        return NULL;
    path += sizeof(dir) - 1;
    path += *path == '-' ? 1 + strspn(path + 1, "0123456789") : 0;
    return *path == '/' ? path + 1 : NULL;
}

static int
abstract_path(const uint8_t *name, size_t n, char *out, size_t size)
{
    static const char hex[] = "0123456789abcdef";

    if (fds_shared_dir(ABSTRACT_DIR, out, size - 1))
        return -1;
    size_t used = strlen(out);
    out[used++] = '/';
    if (used + 2 * n + 1 <= size) {
        for (size_t i = 0; i < n; i++) {
            out[used++] = hex[name[i] >> 4];
            out[used++] = hex[name[i] & 15];
        }
        out[used] = 0;
        return 0;
    }
    // FNV-1a over the name, marked so it is never read back as hex
    uint64_t h = 0xcbf29ce484222325ull;
    for (size_t i = 0; i < n; i++)
        h = (h ^ name[i]) * 0x100000001b3ull;
    snprintf(out + used, size - used, "h%016llx", (unsigned long long)h);
    return 0;
}

// the abstract name behind a path abstract_path made, back into out (without the leading NUL); its length, or 0
static size_t
abstract_name(const char *path, uint8_t *out, size_t size)
{
    const char *p = abstract_file(path);
    size_t n = 0;

    if (!p || *p == 'h')
        return 0;
    for (; p[0] && p[1] && n < size; p += 2) {
        int hi = p[0] <= '9' ? p[0] - '0' : p[0] - 'a' + 10, lo = p[1] <= '9' ? p[1] - '0' : p[1] - 'a' + 10;
        out[n++] = (uint8_t)(hi << 4 | lo);
    }
    return n;
}

int
net_to_native(const void *guest, uint32_t length, struct sockaddr_storage *native, socklen_t *native_length)
{
    const uint8_t *in = guest;
    uint16_t family;

    if (!guest || length < 2)
        return EINVAL;
    memcpy(&family, in, 2);
    memset(native, 0, sizeof(*native));
    if (family == LINUX_AF_UNIX) {
        struct sockaddr_un *un = (struct sockaddr_un *)native;
        // the name runs to its first NUL: callers often pass the whole 110-byte structure
        size_t path = length > 2 && in[2] ? strnlen((const char *)in + 2, length - 2) : length - 2;

        // the abstract namespace (a leading NUL): its name is every byte after the NUL, kept as a file
        if (path && !in[2]) {
            un->sun_family = AF_UNIX;
            if (abstract_path(in + 3, length - 3, un->sun_path, sizeof(un->sun_path)))
                return EACCES;
            un->sun_len = (uint8_t)(offsetof(struct sockaddr_un, sun_path) + strlen(un->sun_path));
            *native_length = un->sun_len;
            return 0;
        }
        if (path && ns_active()) {
            char name[128], host[PATH_MAX];

            if (path >= sizeof(name))
                return ENAMETOOLONG;
            memcpy(name, in + 2, path);
            name[path] = 0;
            long found = ns_path(AT_FDCWD, name, 0, host);
            if (found < 0)
                return found == -13 ? EACCES : found == -20 ? ENOTDIR : ENOENT;
            if (found) {
                if ((path = strlen(host)) > sizeof(un->sun_path))
                    return ENAMETOOLONG;
                un->sun_family = AF_UNIX;
                memcpy(un->sun_path, host, path);
                un->sun_len = (uint8_t)(offsetof(struct sockaddr_un, sun_path) + path);
                *native_length = un->sun_len;
                return 0;
            }
        }
        if (path > sizeof(un->sun_path))
            return ENAMETOOLONG;
        un->sun_family = AF_UNIX;
        memcpy(un->sun_path, in + 2, path);
        un->sun_len = (uint8_t)(offsetof(struct sockaddr_un, sun_path) + path);
        *native_length = un->sun_len;
        return 0;
    }
    if (family == LINUX_AF_INET) {
        struct sockaddr_in *sin = (struct sockaddr_in *)native;

        if (length < 16)
            return EINVAL;
        sin->sin_len = sizeof(*sin), sin->sin_family = AF_INET;
        memcpy(&sin->sin_port, in + 2, 2);
        memcpy(&sin->sin_addr, in + 4, 4);
        *native_length = sizeof(*sin);
        return 0;
    }
    if (family == LINUX_AF_INET6) {
        struct sockaddr_in6 *sin6 = (struct sockaddr_in6 *)native;

        if (length < 24)
            return EINVAL;
        sin6->sin6_len = sizeof(*sin6), sin6->sin6_family = AF_INET6;
        memcpy(&sin6->sin6_port, in + 2, 2);
        memcpy(&sin6->sin6_flowinfo, in + 4, 4);
        memcpy(&sin6->sin6_addr, in + 8, 16);
        if (length >= 28)
            memcpy(&sin6->sin6_scope_id, in + 24, 4);
        *native_length = sizeof(*sin6);
        return 0;
    }
    return EAFNOSUPPORT;
}

// a Darwin sockaddr back as Linux's, truncated to *length as the kernel does, *length set to its full size
void
net_to_linux(const struct sockaddr *native, socklen_t native_length, void *guest, uint32_t *length)
{
    uint8_t out[128] = { 0 };
    uint32_t full = 0;
    uint16_t family = 0;

    if (!native_length) {
        full = 0;
    } else if (native->sa_family == AF_UNIX) {
        const struct sockaddr_un *un = (const struct sockaddr_un *)native;
        size_t path = native_length > offsetof(struct sockaddr_un, sun_path) ?
                          strnlen(un->sun_path, native_length - offsetof(struct sockaddr_un, sun_path)) : 0;

        uint8_t name[sizeof(out) - 3];
        size_t abstract = path ? abstract_name(un->sun_path, name, sizeof(name)) : 0;

        family = LINUX_AF_UNIX;
        if (abstract) {
            // an abstract name read back: the leading NUL and the name, no terminator, as Linux gives it
            memcpy(out + 3, name, abstract);
            full = (uint32_t)(3 + abstract);
        } else {
            char shown[PATH_MAX];

            memcpy(shown, un->sun_path, path);
            shown[path] = 0;
            ns_guest_name(shown, sizeof(shown));
            path = strlen(shown) < sizeof(out) - 3 ? strlen(shown) : sizeof(out) - 3;
            memcpy(out + 2, shown, path);
            // a named socket's length counts its terminating NUL, an unnamed one is just the family
            full = (uint32_t)(2 + (path ? path + 1 : 0));
        }
    } else if (native->sa_family == AF_INET) {
        const struct sockaddr_in *sin = (const struct sockaddr_in *)native;

        family = LINUX_AF_INET;
        memcpy(out + 2, &sin->sin_port, 2), memcpy(out + 4, &sin->sin_addr, 4);
        full = 16;
    } else if (native->sa_family == AF_INET6) {
        const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *)native;

        family = LINUX_AF_INET6;
        memcpy(out + 2, &sin6->sin6_port, 2), memcpy(out + 4, &sin6->sin6_flowinfo, 4);
        memcpy(out + 8, &sin6->sin6_addr, 16), memcpy(out + 24, &sin6->sin6_scope_id, 4);
        full = 28;
    }
    memcpy(out, &family, 2);
    if (guest && length)
        memcpy(guest, out, *length < full ? *length : full);
    if (length)
        *length = full;
}

static int
native_family(int linux_family)
{
    return linux_family == LINUX_AF_UNIX ? AF_UNIX : linux_family == LINUX_AF_INET ? AF_INET :
           linux_family == LINUX_AF_INET6 ? AF_INET6 : -1;
}

// SOCK_NONBLOCK and SOCK_CLOEXEC on a new fd, and no SIGPIPE: Linux raises it only without MSG_NOSIGNAL,
// which the send paths turn into the signal themselves
static long
finish_fd(int fd, int linux_flags)
{
    int on = 1;

    if (fd < 0)
        return -linux_error(errno);
    if ((linux_flags & 0x800) && fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK))
        goto fail;
    if ((linux_flags & 0x80000) && fcntl(fd, F_SETFD, FD_CLOEXEC))
        goto fail;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
    return fd;
fail:;
    int error = errno;

    close(fd);
    return -linux_error(error);
}

// Darwin has no seqpacket unix sockets: a stream socket stands in, one message being a 4-byte length and
// its bytes. Which sockets are seqpacket is kept on the socket itself, as SO_DONTTRUNC: Linux programs cannot
// set it (it has no Linux number), it only changes datagram receives, and it lives in the kernel's socket,
// so fork, exec, dup and descriptors passed over SCM_RIGHTS all carry it, and accept() copies it from the
// listener. Not covered: two processes receiving on one socket at once can split a message between them
// (threads of one process are serialized), and a sender in another process that is cut off midway through a
// message (non-blocking and killed) leaves a torn one.
void
net_mark_seqpacket(int fd)
{
    int on = 1;
    setsockopt(fd, SOL_SOCKET, SO_DONTTRUNC, &on, sizeof(on));
}

int
net_is_seqpacket(int fd)
{
    int on = 0;
    socklen_t n = sizeof(on);
    return !getsockopt(fd, SOL_SOCKET, SO_DONTTRUNC, &on, &n) && on;
}

// one lock per descriptor number for the senders and one for the receivers, so a message goes in and
// comes out whole among threads
#define SEQ_LOCKS 4096
static pthread_mutex_t seq_send_locks[SEQ_LOCKS], seq_recv_locks[SEQ_LOCKS];
static pthread_once_t seq_once = PTHREAD_ONCE_INIT;

static void
seq_init_locks(void)
{
    for (int i = 0; i < SEQ_LOCKS; i++) {
        pthread_mutex_init(&seq_send_locks[i], NULL);
        pthread_mutex_init(&seq_recv_locks[i], NULL);
    }
}

static void
seq_init(void)
{
    seq_init_locks();
    // a lock another thread held at fork stays locked in the child
    pthread_atfork(NULL, NULL, seq_init_locks);
}

static pthread_mutex_t *
seq_lock(pthread_mutex_t *locks, int fd)
{
    pthread_once(&seq_once, seq_init);
    return &locks[(unsigned)fd % SEQ_LOCKS];
}

// the entries of in that cover bytes [skip, limit) of the whole, copied to out
static int
iov_window(const struct iovec *in, int count, size_t skip, size_t limit, struct iovec *out)
{
    int n = 0;
    size_t at = 0;

    for (int i = 0; i < count && at < limit; i++) {
        size_t len = in[i].iov_len, from = skip > at ? skip - at : 0;

        if (from < len) {
            size_t to = limit - at < len ? limit - at : len;

            out[n].iov_base = (char *)in[i].iov_base + from;
            out[n].iov_len = to - from;
            n++;
        }
        at += len;
    }
    return n;
}

// a guest's buffers, the first MOST_BYTES of them when they hold more. fewer has room for 1024
const struct iovec *
guest_iov(const struct iovec *iov, int *count, struct iovec *fewer)
{
    size_t total = 0;

    if (*count < 0 || *count > 1024)
        return iov;
    for (int i = 0; i < *count; i++) {
        if (iov[i].iov_len > INT64_MAX)
            return iov;
        total = total + iov[i].iov_len > INT64_MAX ? INT64_MAX : total + iov[i].iov_len;
    }
    if (total <= MOST_BYTES)
        return iov;
    *count = iov_window(iov, *count, 0, MOST_BYTES, fewer);
    return fewer;
}

static void
wait_fd(int fd, short events)
{
    struct pollfd p = { fd, events, 0 };
    poll(&p, 1, -1);
}

// reads want bytes into iov, waiting for the rest once part of a message is in. The first call may bring
// the message's control data, into control (capacity *control_len, then the length received). A short count
// means the peer closed. -1 means nothing of the message was taken
static ssize_t
seq_fill(int fd, const struct iovec *iov, int count, size_t want, int flags, int committed, void *control,
         socklen_t *control_len)
{
    struct iovec v[1025];
    socklen_t capacity = control ? *control_len : 0;
    size_t got = 0;

    if (control_len)
        *control_len = 0;
    while (got < want) {
        struct msghdr m = {0};
        ssize_t r;

        m.msg_iov = v;
        m.msg_iovlen = iov_window(iov, count, got, want, v);
        if (control && !*control_len)
            m.msg_control = control, m.msg_controllen = capacity;
        r = recvmsg(fd, &m, got || committed ? 0 : flags);
        if (r < 0) {
            if (errno == EINTR && (got || committed))
                continue;
            if (errno == EAGAIN && (got || committed)) {
                wait_fd(fd, POLLIN);
                continue;
            }
            return got ? (ssize_t)got : -1;
        }
        if (!r)
            break;
        got += r;
        if (control && m.msg_controllen)
            *control_len = m.msg_controllen;
    }
    return got;
}

// one message out: the length and the bytes in one sendmsg, so the control data travels with the header
ssize_t
net_seq_send(int fd, const struct iovec *iov, int count, const void *control, socklen_t control_len, int flags)
{
    struct iovec v[1025];
    pthread_mutex_t *lock;
    size_t total = 0, done, want;
    uint32_t length;
    struct msghdr m = {0};
    ssize_t r;

    if (count < 0 || count > 1024) {
        errno = EMSGSIZE;
        return -1;
    }
    for (int i = 0; i < count; i++)
        total += iov[i].iov_len;
    if (total > UINT32_MAX) {
        errno = EMSGSIZE;
        return -1;
    }
    length = (uint32_t)total;
    v[0].iov_base = &length;
    v[0].iov_len = 4;
    memcpy(v + 1, iov, count * sizeof(*iov));
    want = total + 4;
    m.msg_iov = v;
    m.msg_iovlen = count + 1;
    m.msg_control = (void *)control;
    m.msg_controllen = control_len;
    lock = seq_lock(seq_send_locks, fd);
    pthread_mutex_lock(lock);
    r = sendmsg(fd, &m, flags);
    if (r < 0) {
        int error = errno;

        pthread_mutex_unlock(lock);
        errno = error;
        return -1;
    }
    done = r;
    // a non-blocking socket took part of it: the message is begun, so finish it
    while (done < want) {
        struct iovec rest[1025];
        struct msghdr m2 = {0};

        m2.msg_iov = rest;
        m2.msg_iovlen = iov_window(v, count + 1, done, want, rest);
        r = sendmsg(fd, &m2, flags);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN) {
                wait_fd(fd, POLLOUT);
                continue;
            }
            break;
        }
        done += r;
    }
    {
        int error = errno;

        pthread_mutex_unlock(lock);
        errno = error;
    }
    return done < want ? -1 : (ssize_t)total;
}

// one message in. A buffer shorter than the message takes its start and drops the rest, with MSG_TRUNC in
// *msg_flags. With want_real it returns the message's full length instead (Linux's MSG_TRUNC flag). 0 means
// the peer is gone.
// MSG_PEEK looks at the bytes already queued and brings no control data
ssize_t
net_seq_recv(int fd, const struct iovec *iov, int count, void *control, socklen_t *control_len, int flags,
             int *msg_flags, int want_real)
{
    struct iovec v[1025];
    pthread_mutex_t *lock;
    size_t capacity = 0, take;
    uint32_t length = 0;
    ssize_t got;
    int error = 0;

    if (count < 0 || count > 1024) {
        errno = EMSGSIZE;
        return -1;
    }
    for (int i = 0; i < count; i++)
        capacity += iov[i].iov_len;
    *msg_flags = 0;
    lock = seq_lock(seq_recv_locks, fd);
    pthread_mutex_lock(lock);
    if (flags & MSG_PEEK) {
        struct msghdr m = {0};

        if (control_len)
            *control_len = 0;

        v[0].iov_base = &length;
        v[0].iov_len = 4;
        memcpy(v + 1, iov, count * sizeof(*iov));
        m.msg_iov = v;
        m.msg_iovlen = count + 1;
        // the length field may have only partly arrived, so retry for the few microseconds the rest takes
        for (int tries = 0;; tries++) {
            got = recvmsg(fd, &m, flags & (MSG_PEEK | MSG_DONTWAIT));
            if (got < 0 || got == 0 || got >= 4 || tries > 1000)
                break;
            usleep(1000);
        }
        if (got < 0)
            error = errno;
        else if (got < 4)
            got = 0;
        else {
            take = (size_t)got - 4;
            if (take > length)
                take = length;
            if (length > capacity)
                *msg_flags |= MSG_TRUNC;
            got = want_real ? (ssize_t)length : (ssize_t)take;
        }
        goto out;
    }
    {
        struct iovec head = { &length, 4 };

        got = seq_fill(fd, &head, 1, 4, flags & MSG_DONTWAIT, 0, control, control_len);
    }
    if (got < 0) {
        error = errno;
        goto out;
    }
    if (got < 4) {
        got = 0;
        goto out;
    }
    take = length < capacity ? length : capacity;
    got = seq_fill(fd, iov, count, take, 0, 1, NULL, NULL);
    if (got < 0)
        error = errno, got = 0;
    if ((size_t)got == take && length > take) {
        char scratch[16384];
        struct iovec drop = { scratch, 0 };
        size_t left = length - take;

        while (left) {
            drop.iov_len = left < sizeof(scratch) ? left : sizeof(scratch);
            ssize_t r = seq_fill(fd, &drop, 1, drop.iov_len, 0, 1, NULL, NULL);

            if (r <= 0)
                break;
            left -= r;
        }
    }
    if (length > capacity)
        *msg_flags |= MSG_TRUNC;
    if (want_real && got >= 0 && (size_t)got == take)
        got = length;
out:
    pthread_mutex_unlock(lock);
    if (error) {
        errno = error;
        return -1;
    }
    return got;
}

long
net_socket(int domain, int linux_type, int protocol)
{
    int family = native_family(domain), type = linux_type & 0xf;

    if (domain == LINUX_AF_NETLINK) {
        if (type != SOCK_RAW && type != SOCK_DGRAM)
            return -94;
        // NETLINK_ROUTE and the silent uevents are the ones there are
        return protocol && protocol != NETLINK_UEVENT ? -93 : events_netlink(linux_type & ~0xf, protocol);
    }
    if (family < 0)
        return -97;
    if (linux_type & ~(0xf | 0x800 | 0x80000))
        return -22;
    if (type != SOCK_STREAM && type != SOCK_DGRAM && type != SOCK_SEQPACKET && type != SOCK_RAW)
        return -94;
    if (type == SOCK_SEQPACKET && family == AF_UNIX) {
        long fd = finish_fd(socket(AF_UNIX, SOCK_STREAM, 0), linux_type);
        if (fd >= 0) net_mark_seqpacket((int)fd);
        return fd;
    }
    // IPPROTO_IP and the protocols both number the same
    return finish_fd(socket(family, type, family == AF_UNIX ? 0 : protocol), linux_type);
}

long
net_bind_connect(int fd, const void *address, uint32_t length, int connecting)
{
    struct sockaddr_storage native;
    socklen_t native_length;
    uint16_t family = 1;
    int error, type = 0;

    void *netlink = events_netlink_of(fd);
    if (netlink) {
        // family, padding, pid and groups. Connected to the kernel is what it always is
        uint32_t name[3] = {0};
        if (!address || length < sizeof(name))
            return -22;
        memcpy(name, address, sizeof(name));
        if ((name[0] & 0xffff) != LINUX_AF_NETLINK)
            return -22;
        if (connecting && netlink_destination(netlink, address, length))
            return -1;
        if (connecting)
            return name[1] ? -111 : 0;
        netlink_bind(netlink, name[1], name[2]);
        return 0;
    }
    if (connecting && address && length >= 2)
        memcpy(&family, address, 2);
    if (!family) {
        // AF_UNSPEC takes a datagram socket's peer away, whether it had one or not
        native_length = sizeof(type);
        if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &native_length))
            return -linux_error(errno);
        if (type != SOCK_DGRAM)
            return -97;
        return disconnectx(fd, SAE_ASSOCID_ANY, SAE_CONNID_ANY) && errno != ENOTCONN ? -linux_error(errno) : 0;
    }
    error = net_to_native(address, length, &native, &native_length);
    if (error)
        return -linux_error(error);
    int abstract = native.ss_family == AF_UNIX && abstract_file(((struct sockaddr_un *)&native)->sun_path);
    if (connecting) {
        if (!connect(fd, (struct sockaddr *)&native, native_length))
            return 0;
        // an interrupted connect goes on by itself, and the kernel refuses to be asked twice: wait for the first
        struct sockaddr_storage peer;
        socklen_t peer_length = sizeof(peer);
        int why = errno, flags = fcntl(fd, F_GETFL);
        if (flags >= 0 && !(flags & O_NONBLOCK) &&
            (why == EINTR || (why == EISCONN && getpeername(fd, (struct sockaddr *)&peer, &peer_length)))) {
            struct pollfd ready = { .fd = fd, .events = POLLOUT };
            int ended;
            while ((ended = poll(&ready, 1, -1)) < 0 && errno == EINTR && !signals_pending()) {}
            if (ended < 0)
                return -linux_error(errno);
            native_length = sizeof(type);
            if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &type, &native_length))
                return -linux_error(errno);
            return type ? -linux_error(type) : 0;
        }
        errno = why;
        // nobody has an abstract name: there is no file to miss
        return errno == ENOENT && abstract ? -111 : -linux_error(errno);
    }
    if (!bind(fd, (struct sockaddr *)&native, native_length))
        return 0;
    // an abstract name goes when its socket closes, its file here does not: one nobody listens on is taken over
    if (errno != EADDRINUSE || !abstract)
        return -linux_error(errno);
    int probe, left;
    socklen_t size = sizeof(type);
    getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size);
    if ((probe = socket(AF_UNIX, type, 0)) < 0)
        return -linux_error(errno);
    fcntl(probe, F_SETFL, O_NONBLOCK);
    left = connect(probe, (struct sockaddr *)&native, native_length) && errno == ECONNREFUSED;
    close(probe);
    if (left)
        unlink(((struct sockaddr_un *)&native)->sun_path);
    return left && !bind(fd, (struct sockaddr *)&native, native_length) ? 0 : -98;
}

long
net_accept(int fd, void *address, uint32_t *length, int linux_flags)
{
    struct sockaddr_storage native;
    socklen_t native_length = sizeof(native);
    int out;

    if (linux_flags & ~(0x800 | 0x80000))
        return -22;
    out = accept(fd, (struct sockaddr *)&native, &native_length);
    if (out < 0)
        return -linux_error(errno);
    if (address && length)
        net_to_linux((struct sockaddr *)&native, native_length, address, length);
    // a listener's O_NONBLOCK comes along on Darwin and not on Linux, its SO_PASSCRED on Linux and not on Darwin
    if (!(linux_flags & 0x800))
        fcntl(out, F_SETFL, fcntl(out, F_GETFL) & ~O_NONBLOCK);
    net_pass_credentials(out, net_passes_credentials(fd));
    return finish_fd(out, linux_flags);
}

long
net_name(int fd, void *address, uint32_t *length, int peer)
{
    struct sockaddr_storage native;
    socklen_t native_length = sizeof(native);

    if (!length)
        return -14;
    void *netlink = events_netlink_of(fd);
    if (netlink) {
        netlink_name(peer ? NULL : netlink, address, length);
        return 0;
    }
    if ((peer ? getpeername : getsockname)(fd, (struct sockaddr *)&native, &native_length))
        return -linux_error(errno);
    net_to_linux((struct sockaddr *)&native, native_length, address, length);
    return 0;
}

static int
send_flags(int linux_flags)
{
    int flags = 0;

    // MSG_MORE and the ones Linux passes over have nothing here
    flags |= linux_flags & 0x1 ? MSG_OOB : 0;
    flags |= linux_flags & 0x2 ? MSG_PEEK : 0;
    flags |= linux_flags & 0x4 ? MSG_DONTROUTE : 0;
    flags |= linux_flags & 0x40 ? MSG_DONTWAIT : 0;
    flags |= linux_flags & 0x80 ? MSG_EOR : 0;
    flags |= linux_flags & 0x100 ? MSG_WAITALL : 0;
    return flags;
}

// what a write to a socket or another file returns. Linux's SIGPIPE is for the thread that wrote, sockets of the
// guest's have none of their own from Darwin (finish_fd)
long
net_sent(int fd, ssize_t sent, int linux_flags)
{
    int error = errno, quiet = 0;
    socklen_t size = sizeof(quiet);

    if (sent >= 0)
        return sent;
    if (error == EPIPE && !(linux_flags & 0x4000) && !getsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &quiet, &size) && quiet)
        signals_raise(13);
    return -linux_error(error);
}

long
net_sendto(int fd, const void *buf, size_t n, int linux_flags, const void *address, uint32_t length)
{
    struct sockaddr_storage native;
    socklen_t native_length = 0;
    int flags = send_flags(linux_flags);
    if (flags < 0)
        return -22;
    void *netlink = events_netlink_of(fd);
    if (netlink) {
        struct iovec v = { (void *)(uintptr_t)buf, n };
        long refused = netlink_destination(netlink, address, length);

        return refused ? refused : netlink_send(netlink, &v, 1);
    }
    if (net_is_seqpacket(fd)) {
        struct iovec v = { (void *)buf, n };

        return net_sent(fd, net_seq_send(fd, &v, 1, NULL, 0, flags), linux_flags);
    }
    if (address) {
        int error = net_to_native(address, length, &native, &native_length);

        if (error)
            return -linux_error(error);
    }
    return net_sent(fd, sendto(fd, buf, guest_count(n), flags, address ? (struct sockaddr *)&native : NULL, native_length), linux_flags);
}

// the length of the next datagram, once there is one: Linux's MSG_TRUNC asks for that. -1 when it is not known, -2 with
// errno when SO_RCVTIMEO passed or a signal came first
int
net_datagram_size(int fd, int flags)
{
    int type = 0, whole = -1;
    socklen_t size = sizeof(type);
    struct pollfd p = { fd, POLLIN, 0 };

    if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) || type != SOCK_DGRAM)
        return -1;
    if (!(flags & MSG_DONTWAIT) && !(fcntl(fd, F_GETFL) & O_NONBLOCK)) {
        struct timeval limit = {0};
        int wait = -1, ready;

        size = sizeof(limit);
        if (!getsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &limit, &size) && (limit.tv_sec || limit.tv_usec))
            wait = limit.tv_sec > INT_MAX / 1000 - 1 ? INT_MAX : (int)limit.tv_sec * 1000 + (limit.tv_usec + 999) / 1000;
        if ((ready = poll(&p, 1, wait)) <= 0) {
            if (!ready)
                errno = EAGAIN;
            return -2;
        }
    }
    size = sizeof(whole);
    return getsockopt(fd, SOL_SOCKET, SO_NREAD, &whole, &size) ? -1 : whole;
}

long
net_recvfrom(int fd, void *buf, size_t n, int linux_flags, void *address, uint32_t *length)
{
    struct sockaddr_storage native;
    socklen_t native_length = sizeof(native);
    int seq = net_is_seqpacket(fd), real = seq && (linux_flags & 0x20);
    int flags = send_flags((linux_flags & ~0x40000000) & ~(seq ? 0x20 : 0));
    ssize_t got;

    if (flags < 0)
        return -22;
    if (seq) {
        struct iovec v = { buf, n };
        int ignored;

        got = net_seq_recv(fd, &v, 1, NULL, NULL, flags, &ignored, real);
        if (address && length)
            *length = 0;
        return got < 0 ? -linux_error(errno) : got;
    }
    int whole = linux_flags & 0x20 ? net_datagram_size(fd, flags) : -1;
    if (whole == -2)
        return -linux_error(errno);
    got = recvfrom(fd, buf, guest_count(n), flags, address ? (struct sockaddr *)&native : NULL, address ? &native_length : NULL);
    if (got < 0)
        return -linux_error(errno);
    if (whole > got)
        got = whole;
    if (address && length && events_netlink_of(fd))
        netlink_name(NULL, address, length);
    else if (address && length)
        net_to_linux((struct sockaddr *)&native, native_length, address, length);
    return got;
}

// a Linux socket option as Darwin's level and number, 0 when there is none
int
net_option(int level, int option, int *native_level, int *native_option)
{
    static const int sol_socket[][2] = {
        { 2, SO_REUSEADDR }, { 3, SO_TYPE }, { 4, SO_ERROR }, { 5, SO_DONTROUTE }, { 6, SO_BROADCAST },
        { 7, SO_SNDBUF }, { 8, SO_RCVBUF }, { 9, SO_KEEPALIVE }, { 10, SO_OOBINLINE }, { 13, SO_LINGER },
        { 15, SO_REUSEPORT }, { 18, SO_RCVLOWAT }, { 19, SO_SNDLOWAT }, { 20, SO_RCVTIMEO }, { 21, SO_SNDTIMEO },
        { 30, SO_ACCEPTCONN }, { 32, SO_SNDBUF }, { 33, SO_RCVBUF },
    };
    static const int ip[][2] = {
        { 1, IP_TOS }, { 2, IP_TTL }, { 3, IP_HDRINCL }, { 4, IP_OPTIONS }, { 8, IP_RECVTTL }, { 32, IP_MULTICAST_IF },
        { 33, IP_MULTICAST_TTL }, { 34, IP_MULTICAST_LOOP }, { 35, IP_ADD_MEMBERSHIP }, { 36, IP_DROP_MEMBERSHIP },
    };
    static const int ip6[][2] = {
        { 16, IPV6_UNICAST_HOPS }, { 17, IPV6_MULTICAST_IF }, { 18, IPV6_MULTICAST_HOPS }, { 19, IPV6_MULTICAST_LOOP },
        { 20, IPV6_JOIN_GROUP }, { 21, IPV6_LEAVE_GROUP }, { 26, IPV6_V6ONLY }, { 67, IPV6_TCLASS },
    };
    static const int tcp[][2] = {
        { 1, TCP_NODELAY }, { 2, TCP_MAXSEG }, { 4, TCP_KEEPALIVE }, { 5, TCP_KEEPINTVL }, { 6, TCP_KEEPCNT },
    };
    const int (*table)[2] = NULL;
    unsigned n = 0;

    switch (level) {
    case 1: table = sol_socket, n = sizeof(sol_socket) / sizeof(sol_socket[0]), *native_level = SOL_SOCKET; break;
    case 0: table = ip, n = sizeof(ip) / sizeof(ip[0]), *native_level = IPPROTO_IP; break;
    case 41: table = ip6, n = sizeof(ip6) / sizeof(ip6[0]), *native_level = IPPROTO_IPV6; break;
    case 6: table = tcp, n = sizeof(tcp) / sizeof(tcp[0]), *native_level = IPPROTO_TCP; break;
    default: return 0;
    }
    for (unsigned i = 0; i < n; i++) {
        if (table[i][0] == option) {
            *native_option = table[i][1];
            return 1;
        }
    }
    return 0;
}

// options Linux has and Darwin does not, that programs set and move on from: accepted, nothing changes
int
net_option_ignored(int level, int option)
{
    return (level == 1 && (option == 12 || option == 25 || option == 47)) ||
           (level == 0 && (option == 10 || option == 11)) ||
           // glibc's resolver leaves a name server out when it can't have its errors reported
           (level == 41 && (option == 23 || option == 25)) ||
           (level == 6 && (option == 9 || option == 12 || option == 18 || option == 23));
}

// SO_PASSCRED per descriptor number: Darwin's sockets have no such flag
static _Atomic uint8_t passes[65536];

void
net_pass_credentials(int fd, int on)
{
    if (fd >= 0 && fd < (int)sizeof(passes))
        passes[fd] = on != 0;
}

// the descriptor goes, its number may be another socket's next
void
net_forget(int fd)
{
    net_pass_credentials(fd, 0);
}

int
net_passes_credentials(int fd)
{
    return fd >= 0 && fd < (int)sizeof(passes) && passes[fd];
}

// the process at the other end of a unix socket, the one that used it last: pid, uid and gid
long
net_peer_credentials(int fd, int32_t *out)
{
    struct xucred cred;
    pid_t pid;
    socklen_t size = sizeof(cred), pid_size = sizeof(pid);

    if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERCRED, &cred, &size) ||
        getsockopt(fd, SOL_LOCAL, LOCAL_PEERPID, &pid, &pid_size))
        return -linux_error(errno);
    out[0] = ns_pid(pid), out[1] = (int32_t)ns_uid(cred.cr_uid);
    out[2] = cred.cr_ngroups ? (int32_t)ns_gid(cred.cr_groups[0]) : 0;
    return 0;
}
