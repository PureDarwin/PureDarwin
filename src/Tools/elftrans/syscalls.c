// syscalls.c - Linux x86-64 syscalls on Darwin: the way in from the guest, translation, the way back
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _GNU_SOURCE
#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <ucontext.h>
#include <time.h>
#include <sys/ucred.h>
#include <sys/ioctl.h>
#include <sched.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach-o/dyld.h>
#include <mach/exception_types.h>
#include <mach/thread_status.h>
#ifndef ELFTRANS_FEX
#include "mach_exc.h"
#endif
#include "elfaot_format.h"
#include "elftrans.h"
#include "linux_nr.h"
#include "compat32.h"

// PDNVUVM's wrapper for nvidia-uvm's ioctls, as src/Kernel/Extensions/Graphics/PDNVUVM/pd_uvm_ioctl.h defines it: the two
// must stay the same
struct pd_uvm_ioctl {
    uint32_t cmd;
    uint32_t reserved;
    uint64_t arg;
};
#define PD_UVM_IOCTL _IOW('U', 0x01, struct pd_uvm_ioctl)

#define LINUX_MAP_NORESERVE 0x4000UL

uintptr_t guest_library_bias;
static volatile unsigned traced_syscalls;
static const char *trace_path(long nr, const GuestRegs *r);
static unsigned trace_limit;
#define BRK_SIZE (256UL * 1024 * 1024)
static uintptr_t brk_base, brk_current;
static int brk_reserved;
// a directory stream per descriptor: a guest with many descriptors open (pdlinux under Xcode has over a thousand) reads
// directories on high ones
static DIR *guest_dirs[65536];
static volatile int next_guest_tid = 1000;
// where the guest's own commpage is, once it has mapped one; 0 while Darwin code reads the host's
uintptr_t elftrans_commpage;
static __thread int guest_tid;
static __thread int *guest_clear_tid;
static __thread LinuxRobustHead *guest_robust_head;
static __thread uint64_t guest_fs_base;
// Syscall User Dispatch's settings for the thread: on, the allowed range, the selector byte
static __thread struct {
    int on;
    uintptr_t lo, hi;
    const volatile uint8_t *selector;
} sud;

// the calling thread's guest FS base, for crash_dump
uint64_t
elftrans_guest_fs_base(void)
{
    return guest_fs_base;
}
static mach_port_t syscall_port;
// this executable, for an exec of another Linux program
static char elftrans_self[PATH_MAX];

typedef struct {
    GuestRegs regs;
    uintptr_t tls;
    // the parent's GS base, whose block may be gone with the parent when the child looks
    uint64_t gs;
    uint64_t signal_mask;
    void *signals;
    int tid;
    int *child_tid;
    int *clear_tid;
    // a 32-bit thread's segments
    void *segments;
} GuestClone;

uint64_t xsave_size = 512;
uint8_t elftrans_have_xsave;
static uint64_t signal_reserve;

// Darwin errno values from 35 on to Linux ones, 1-34 are the same on both
static const unsigned char linux_errno[] = {
    [35] = 11, [36] = 115, [37] = 114, [38] = 88, [39] = 89, [40] = 90, [41] = 91, [42] = 92,
    [43] = 93, [44] = 94, [45] = 95, [46] = 96, [47] = 97, [48] = 98, [49] = 99, [50] = 100,
    [51] = 101, [52] = 102, [53] = 103, [54] = 104, [55] = 105, [56] = 106, [57] = 107, [58] = 108,
    [59] = 109, [60] = 110, [61] = 111, [62] = 40, [63] = 36, [64] = 112, [65] = 113, [66] = 39,
    [67] = 11, [68] = 87, [69] = 122, [70] = 116, [71] = 66, [72] = 5, [73] = 5, [74] = 5,
    [75] = 5, [76] = 5, [77] = 37, [78] = 38, [79] = 22, [80] = 13, [81] = 13, [82] = 5,
    [83] = 5, [84] = 75, [85] = 8, [86] = 8, [87] = 8, [88] = 8, [89] = 125, [90] = 43,
    [91] = 42, [92] = 84, [93] = 61, [94] = 74, [95] = 72, [96] = 61, [97] = 67, [98] = 63,
    [99] = 60, [100] = 71, [101] = 62, [102] = 95, [103] = 5, [104] = 131, [105] = 130, [106] = 105,
};

long
linux_error(int error)
{
    if (error > 0 && error <= 34) return error;
    if (error > 0 && error < (int)sizeof(linux_errno) && linux_errno[error]) return linux_errno[error];
    return 5;
}

// no limit is 2^64-1 on Linux and 2^63-1 on Darwin
static uint64_t
linux_limit(rlim_t limit)
{
    return limit == RLIM_INFINITY ? UINT64_MAX : limit;
}

static rlim_t
native_limit(uint64_t limit)
{
    return limit > (uint64_t)RLIM_INFINITY ? RLIM_INFINITY : (rlim_t)limit;
}

static long
linux_prlimit64(int pid, int resource, const LinuxRlimit *requested,
    LinuxRlimit *previous)
{
    // DATA, RSS, LOCKS, SIGPENDING, MSGQUEUE, NICE, RTPRIO and RTTIME, kept for the program that set them, nothing
    // enforces them. Darwin takes no data limit in the gigabytes, which is what a browser's sandbox sets
    static LinuxRlimit kept[] = {
        [2] = { UINT64_MAX, UINT64_MAX }, [9] = { UINT64_MAX, UINT64_MAX },
        [5] = { UINT64_MAX, UINT64_MAX }, [10] = { UINT64_MAX, UINT64_MAX }, [11] = { 65536, 65536 },
        [12] = { 819200, 819200 }, [13] = { 0, 0 }, [14] = { 0, 0 }, [15] = { UINT64_MAX, UINT64_MAX },
    };
    LinuxRlimit wanted = {0};

    if (pid && pid != getpid()) return -3;
    // both may be the same structure
    if (requested) {
        wanted = *requested;
        if (wanted.current > wanted.maximum) return -22;
    }
    int native;
    switch (resource) {
    case 9:
        // the address space is counted with elftrans's own, always more than a 32-bit guest may ask for
        if (!elftrans_guest32) {
            native = RLIMIT_AS;
            break;
        }
        // fall through
    case 2: case 5: case 10: case 11: case 12: case 13: case 14: case 15:
        if (requested && geteuid() && wanted.maximum > kept[resource].maximum) return -1;
        if (previous) *previous = kept[resource];
        if (requested) kept[resource] = wanted;
        return 0;
    case 0: native = RLIMIT_CPU; break;
    case 1: native = RLIMIT_FSIZE; break;
    case 3: native = RLIMIT_STACK; break;
    case 4: native = RLIMIT_CORE; break;
    case 6: native = RLIMIT_NPROC; break;
    case 7:
        if (previous) fds_limit(previous);
        return requested ? fds_set_limit(&wanted) : 0;
    case 8: native = RLIMIT_MEMLOCK; break;
    default: return -22;
    }
    struct rlimit current;
    if (getrlimit(native, &current)) return -linux_error(errno);
    int most = 0;
    size_t most_size = sizeof(most);
    // Darwin cuts what is set to this, a program that puts the old limit back must not find it raised
    if (native == RLIMIT_NPROC && geteuid() && !sysctlbyname("kern.maxprocperuid", &most, &most_size, NULL, 0) && most > 0) {
        if (current.rlim_cur > (rlim_t)most) current.rlim_cur = (rlim_t)most;
        if (current.rlim_max > (rlim_t)most) current.rlim_max = (rlim_t)most;
    }
    if (previous) {
        previous->current = linux_limit(current.rlim_cur);
        previous->maximum = linux_limit(current.rlim_max);
    }
    if (requested) {
        struct rlimit next = { .rlim_cur = native_limit(wanted.current), .rlim_max = native_limit(wanted.maximum) };
        if (setrlimit(native, &next)) return -linux_error(errno);
    }
    return 0;
}

static int
open_flags(unsigned long linux_flags)
{
    int flags;
#ifdef ELFTRANS_GUEST_ARM64
    // O_DIRECTORY, O_NOFOLLOW, O_DIRECT and O_LARGEFILE have the numbers of 32-bit ARM
    linux_flags = (linux_flags & ~0x3c000UL) | (linux_flags & 0x4000 ? 0x10000 : 0) |
        (linux_flags & 0x8000 ? 0x20000 : 0) | (linux_flags & 0x10000 ? 0x4000 : 0) | (linux_flags & 0x20000 ? 0x8000 : 0);
#endif
    // O_PATH (0x200000): a descriptor only to name the file by, a read-only open here, the link itself with
    // O_NOFOLLOW, and non-blocking so a FIFO does not wait for a writer. O_NOATIME (0x40000) and O_DIRECT
    // (0x4000) have nothing to do on Darwin
    int path_only = (linux_flags & 0x200000) != 0;
    linux_flags &= ~(0x200000UL | 0x40000UL | 0x4000UL);
    if (path_only)
        linux_flags &= ~(3UL | 0x40 | 0x80 | 0x200 | 0x400);
    // O_TMPFILE is not made here. Any other flag that is not known is ignored, only openat2 refuses those
    if (linux_flags & 0x400000) return -1;
    switch (linux_flags & 3) {
    case 0: flags = O_RDONLY; break;
    case 1: flags = O_WRONLY; break;
    case 2: flags = O_RDWR; break;
    default: return -1;
    }
    if (linux_flags & 0x40) flags |= O_CREAT;
    if (linux_flags & 0x80) flags |= O_EXCL;
    if (linux_flags & 0x100) flags |= O_NOCTTY;
    if (linux_flags & 0x200) flags |= O_TRUNC;
    if (linux_flags & 0x400) flags |= O_APPEND;
    if (linux_flags & 0x800) flags |= O_NONBLOCK;
    if (linux_flags & 0x1000) flags |= linux_flags & 0x100000 ? O_SYNC : O_DSYNC;
    if (linux_flags & 0x10000) flags |= O_DIRECTORY;
    if (linux_flags & 0x20000) flags |= path_only ? O_SYMLINK : O_NOFOLLOW;
    if (linux_flags & 0x80000) flags |= O_CLOEXEC;
    if (path_only) flags |= O_NONBLOCK;
    return flags;
}

static int
socket_type(int linux_type)
{
    if (linux_type & ~(0xf | 0x800 | 0x80000)) return -1;
    int type = linux_type & 0xf;
    // no native seqpacket for unix sockets: a framed stream, see net.c
    if (type == 5) return SOCK_STREAM;
    if (type != SOCK_STREAM && type != SOCK_DGRAM) return -1;
    return type;
}

static int
socket_flags(int fd, int linux_type)
{
    if (fd < 0) return fd;
    if ((linux_type & 0x800) && fcntl(fd, F_SETFL,
        fcntl(fd, F_GETFL) | O_NONBLOCK)) goto fail;
    if ((linux_type & 0x80000) && fcntl(fd, F_SETFD, FD_CLOEXEC))
        goto fail;
    return fd;
fail:;
    int error = errno;
    close(fd);
    errno = error;
    return -1;
}


// Linux's struct flock: type and whence come first and the types are numbered 0 read, 1 write, 2 unlock
typedef struct {
    int16_t type, whence;
    int32_t pad;
    int64_t start, len;
    int32_t pid, pad2;
} LinuxFlock;

// F_GETLK, F_SETLK and F_SETLKW (5, 6, 7), and the same for locks of the open file (36, 37, 38), with the lock turned into Darwin's layout and back
static long
linux_fcntl_lock(int fd, int command, LinuxFlock *guest)
{
    static const short to_native[] = { F_RDLCK, F_WRLCK, F_UNLCK };
    struct flock lock;

    if (!guest) return -14;
    if (guest->type < 0 || guest->type > 2) return -22;
    memset(&lock, 0, sizeof(lock));
    lock.l_type = to_native[guest->type], lock.l_whence = guest->whence;
    lock.l_start = guest->start, lock.l_len = guest->len, lock.l_pid = guest->pid;
    static const int native[] = { F_GETLK, F_SETLK, F_SETLKW, F_OFD_GETLK, F_OFD_SETLK, F_OFD_SETLKW };
    int shared = command >= 36;

    // Linux wants no pid named for a lock of the open file, which no process has
    if (shared && guest->pid) return -22;
    if (fcntl(fd, native[shared ? command - 36 + 3 : command - 5], &lock) < 0)
        return -linux_error(errno);
    if (command == 5 || command == 36) {
        guest->type = lock.l_type == F_RDLCK ? 0 : lock.l_type == F_WRLCK ? 1 : 2;
        guest->whence = lock.l_whence, guest->start = lock.l_start, guest->len = lock.l_len;
        guest->pid = shared && lock.l_type != F_UNLCK ? -1 : lock.l_pid;
    }
    return 0;
}

// the flags F_GETFL gives. Darwin's own state is in there too: only what Linux has a name for
int
linux_status_flags(int native)
{
    return (native & O_ACCMODE) | (native & O_NONBLOCK ? 0x800 : 0) | (native & O_APPEND ? 0x400 : 0) |
        (native & O_ASYNC ? 0x2000 : 0) | (native & O_SYNC ? 0x101000 : native & O_DSYNC ? 0x1000 : 0);
}

// a socket has the inode number that /proc/net shows for it
static int
stat_descriptor(int fd, struct stat *st)
{
    int rc;

    if (ns_fd_stat(fd, st, &rc))
        return rc;
    rc = fstat(fd, st);

    if (!rc && S_ISSOCK(st->st_mode)) st->st_ino = procnet_inode(fd);
    return rc;
}

static long
linux_fcntl(int fd, int command, long argument)
{
    int native_command = command;
    if ((command >= 5 && command <= 7) || (command >= 36 && command <= 38))
        return linux_fcntl_lock(fd, command, (LinuxFlock *)(uintptr_t)argument);
    // F_SETOWN and F_GETOWN, numbered 6 and 5 on Darwin
    if (command == 8 || command == 9) {
        int result = fcntl(fd, command == 8 ? F_SETOWN : F_GETOWN, (int)argument);
        return result < 0 ? -linux_error(errno) : result;
    }
    // F_GETPIPE_SZ, F_SETPIPE_SZ: a Darwin pipe grows to 64 KB as it fills and its size cannot be set, a
    // request up to that is already met and a larger one is refused as Linux does past its limit
    if (command == 1031 || command == 1032) {
        struct stat st;
        if (fstat(fd, &st)) return -linux_error(errno);
        if (!S_ISFIFO(st.st_mode)) return -9;
        if (command == 1031 && (argument < 0 || argument > 65536)) return -1;
        return 65536;
    }
    if (command == 1030) native_command = F_DUPFD_CLOEXEC;
    // seals are accepted and not enforced
    else if (command == 1033 || command == 1034) return fcntl(fd, F_GETFL) < 0 ? -linux_error(errno) : 0;
    else if (command < 0 || command > 4) return -38;
    if (command == 4) {
        int old = fcntl(fd, F_GETFL);
        if (old < 0) return -linux_error(errno);
        argument = (old & ~(O_NONBLOCK | O_APPEND)) |
            (argument & 0x800 ? O_NONBLOCK : 0) |
            (argument & 0x400 ? O_APPEND : 0);
    }
    if ((command == 0 || command == 1030) && (argument < 0 || argument > INT_MAX || fds_hidden((int)argument)))
        return -22;
    int result = fcntl(fd, native_command, argument);
    if (result < 0) return -linux_error(errno);
    if ((command == 0 || command == 1030) && result >= 0)
        events_dup(fd, result), procfs_dup(fd, result), ns_dup_fd(fd, result), net_pass_credentials(result, net_passes_credentials(fd));
    if (command == 3) result = linux_status_flags(result);
    return result;
}

// MSG_OOB, MSG_PEEK, MSG_DONTROUTE, MSG_DONTWAIT, MSG_EOR, MSG_WAITALL and MSG_NOSIGNAL. Linux passes over the ones
// it does not know, so MSG_MORE, MSG_CONFIRM and the rest are only not acted on. MSG_ZEROCOPY and MSG_FASTOPEN
// are asked for by a socket option or are an error first
static int
message_flags(int linux_flags)
{
    return (linux_flags & 0x7) | (linux_flags & 0x40 ? MSG_DONTWAIT : 0) | (linux_flags & 0x80 ? MSG_EOR : 0) |
        (linux_flags & 0x100 ? MSG_WAITALL : 0) | (linux_flags & 0x4000 ? MSG_NOSIGNAL : 0);
}

// the msg_flags a receive reports, from Darwin's numbers to Linux's
static int
linux_msg_flags(int native)
{
    return (native & MSG_OOB ? 0x1 : 0) | (native & MSG_EOR ? 0x80 : 0) | (native & MSG_TRUNC ? 0x20 : 0) |
        (native & MSG_CTRUNC ? 0x8 : 0);
}

static long
linux_sendmsg(int fd, const LinuxMsgHdr *guest, int linux_flags)
{
    void *netlink = events_netlink_of(fd);
    if (netlink && netlink_destination(netlink, guest->name, guest->name_length))
        return -1;
    if (netlink)
        return netlink_send(netlink, guest->iov, guest->iov_count > 1024 ? 1025 : (int)guest->iov_count);
    int flags = message_flags(linux_flags & ~0x2);
    struct sockaddr_storage address;
    socklen_t address_length = 0;
    if (guest->name) {
        int error = net_to_native(guest->name, guest->name_length, &address, &address_length);
        if (error) return -linux_error(error);
    }
    if (guest->iov_count > 1024)
        return -90;
    if (guest->control_length > 4096)
        return -105;

    unsigned char control[4096] = {0};
    size_t used = 0;
    const unsigned char *input = guest->control;
    for (size_t offset = 0; offset < guest->control_length;) {
        if (guest->control_length - offset < sizeof(LinuxCmsg)) return -22;
        LinuxCmsg source;
        memcpy(&source, input + offset, sizeof(source));
        if (source.length < sizeof(source) || source.length > guest->control_length - offset || source.level != 1)
            return -22;
        if (source.type == 2) {
            // SCM_CREDENTIALS: only a process's own may be sent, and those the receiver has from the kernel
            int32_t cred[3];
            if (source.length != sizeof(source) + sizeof(cred)) return -22;
            memcpy(cred, input + offset + sizeof(source), sizeof(cred));
            if (geteuid() && (cred[0] != ns_pid(getpid()) || ((uid_t)cred[1] != getuid() && (uid_t)cred[1] != geteuid()) ||
                ((gid_t)cred[2] != getgid() && (gid_t)cred[2] != getegid()))) return -1;
            offset += (source.length + 7) & ~(size_t)7;
            continue;
        }
        if (source.type != 1) return -22;
        size_t payload = source.length - sizeof(source);
        size_t space = CMSG_SPACE(payload);
        if (space > sizeof(control) - used) return -22;
        struct cmsghdr *native = (struct cmsghdr *)(void *)(control + used);
        native->cmsg_len = CMSG_LEN(payload);
        native->cmsg_level = SOL_SOCKET;
        native->cmsg_type = SCM_RIGHTS;
        memcpy(CMSG_DATA(native), input + offset + sizeof(source), payload);
        used += space;
        offset += (source.length + 7) & ~(size_t)7;
    }

    struct msghdr native = {0};
    native.msg_name = guest->name ? &address : NULL;
    native.msg_namelen = address_length;
    native.msg_iov = guest->iov;
    native.msg_iovlen = (int)guest->iov_count;
    native.msg_control = used ? control : NULL;
    native.msg_controllen = (socklen_t)used;
    if (net_is_seqpacket(fd))
        return net_sent(fd, net_seq_send(fd, guest->iov, (int)guest->iov_count, native.msg_control, native.msg_controllen, flags),
            linux_flags);
    struct iovec fewer[1024];
    native.msg_iov = (struct iovec *)(uintptr_t)guest_iov(guest->iov, &native.msg_iovlen, fewer);
    return net_sent(fd, sendmsg(fd, &native, flags), linux_flags);
}

static long
linux_recvmsg(int fd, LinuxMsgHdr *guest, int linux_flags)
{
    int seq = net_is_seqpacket(fd);
    int flags = message_flags(linux_flags & ~0x84), whole = -1;
    if (guest->iov_count > 1024) return -90;
    // Linux's MSG_TRUNC asks for the real length of the message. A datagram's is known while it is the next one
    if ((linux_flags & 0x20) && !seq && (whole = net_datagram_size(fd, flags)) == -2)
        return -linux_error(errno);

    unsigned char control[4096] = {0};
    struct sockaddr_storage from = {0};
    struct msghdr native = {0};
    native.msg_name = guest->name ? &from : NULL;
    native.msg_namelen = guest->name ? sizeof(from) : 0;
    native.msg_iov = guest->iov;
    native.msg_iovlen = (int)guest->iov_count;
    native.msg_control = guest->control_length ? control : NULL;
    native.msg_controllen = guest->control_length ? sizeof(control) : 0;
    ssize_t received;
    if (seq) {
        socklen_t control_length = native.msg_controllen;
        int out_flags;
        received = net_seq_recv(fd, guest->iov, (int)guest->iov_count, native.msg_control, &control_length,
            flags, &out_flags, linux_flags & 0x20);
        native.msg_controllen = control_length;
        native.msg_flags = out_flags;
    } else {
        struct iovec fewer[1024];
        native.msg_iov = (struct iovec *)(uintptr_t)guest_iov(guest->iov, &native.msg_iovlen, fewer);
        received = recvmsg(fd, &native, flags);
    }
    if (received < 0) return -linux_error(errno);

    size_t used = 0;
    for (struct cmsghdr *item = CMSG_FIRSTHDR(&native); item;
        item = CMSG_NXTHDR(&native, item)) {
        if (item->cmsg_level != SOL_SOCKET || item->cmsg_type != SCM_RIGHTS)
            continue;
        size_t count = (item->cmsg_len - CMSG_LEN(0)) / sizeof(int), room = guest->control_length - used;
        int *descriptors = (int *)(void *)CMSG_DATA(item);
        for (size_t i = 0; i < count; ++i) {
            net_forget(descriptors[i]);
            events_adopt(descriptors[i]);
            if (linux_flags & 0x40000000)
                fcntl(descriptors[i], F_SETFD, FD_CLOEXEC);
        }
        // as many as there is room for, the padding after the last may be cut off
        size_t fits = room < sizeof(LinuxCmsg) + sizeof(int) ? 0 : (room - sizeof(LinuxCmsg)) / sizeof(int);
        if (fits < count) {
            for (size_t i = fits; i < count; ++i)
                close(descriptors[i]);
            native.msg_flags |= MSG_CTRUNC;
            count = fits;
        }
        if (!count)
            continue;
        LinuxCmsg output = { sizeof(output) + count * sizeof(int), 1, SCM_RIGHTS };
        unsigned char *target = (unsigned char *)guest->control + used;
        size_t space = (output.length + 7) & ~(size_t)7;
        if (space > room)
            space = room;
        memset(target, 0, space);
        memcpy(target, &output, sizeof(output));
        memcpy(target + sizeof(output), descriptors, count * sizeof(int));
        used += space;
    }
    // SO_PASSCRED: who sent it, first on Linux too when nothing else came
    if (net_passes_credentials(fd) && guest->control_length - used >= sizeof(LinuxCmsg) + 16) {
        struct { LinuxCmsg head; int32_t cred[3], pad; } sender = { { sizeof(LinuxCmsg) + 12, 1, 2 }, {0}, 0 };
        if (!net_peer_credentials(fd, sender.cred)) {
            memcpy((unsigned char *)guest->control + used, &sender, sizeof(sender));
            used += sizeof(sender);
        }
    }
    if (whole > received && (native.msg_flags & MSG_TRUNC)) received = whole;
    guest->control_length = (uint32_t)used;
    if (guest->name && events_netlink_of(fd))
        netlink_name(NULL, guest->name, &guest->name_length);
    else if (guest->name && native.msg_namelen)
        net_to_linux((const struct sockaddr *)&from, native.msg_namelen, guest->name, &guest->name_length);
    else
        guest->name_length = 0;
    guest->flags = linux_msg_flags(native.msg_flags);
    return received;
}

// PureDarwin's major for /dev/dri, -1 without a drm kext
static int
dri_major(void)
{
    static int major_number = -1;

    // asked again until it is there, the kext may attach after a daemon started
    if (major_number < 0) {
        int value;
        size_t size = sizeof(value);

        major_number = sysctlbyname("kern.pd_dri.major", &value, &size, NULL, 0) ? -1 : value;
    }
    return major_number;
}

// a device number as Linux code reads it. /dev/nvidiactl and /dev/nvidiaN are PDNVLoader's clone nodes:
// the clone slot goes and their major is NVIDIA's 195, as NVIDIA's libraries check. /dev/nvidia-uvm and
// -tools are PDNVUVM's clone nodes: the slot goes, the major stays the one /proc/devices lists. /dev/dri/*
// are PDDRMDri's clone nodes: the clone slot goes and the major is Linux's DRM major 226.
static void
linux_devnum(dev_t d, int is_rdev, uint32_t *major_out, uint32_t *minor_out)
{
    static int nvidia_major = -2, uvm_major = -2;
    uint32_t ma = (uint32_t)major(d), mi = (uint32_t)minor(d);

    // A filesystem's st_dev is independent of the character-device ABI.
    if (!is_rdev) {
        *major_out = ma;
        *minor_out = mi;
        return;
    }
    if (nvidia_major == -2) {
        struct stat st;

        nvidia_major = !stat("/dev/nvidiactl", &st) && S_ISCHR(st.st_mode) ? (int)major(st.st_rdev) : -1;
        uvm_major = !stat("/dev/nvidia-uvm", &st) && S_ISCHR(st.st_mode) ? (int)major(st.st_rdev) : -1;
    }
    if (nvidia_major >= 0 && ma == (uint32_t)nvidia_major)
        ma = 195, mi &= 0xff;
    else if (uvm_major >= 0 && ma == (uint32_t)uvm_major)
        mi &= 0xff;
    else if (dri_major() >= 0 && ma == (uint32_t)dri_major())
        ma = 226, mi &= 0xff;
    *major_out = ma;
    *minor_out = mi;
}

// glibc's makedev: minor's low byte, the major's 12 bits, the rest of the minor, the rest of the major
static uint64_t
linux_dev(dev_t d, int is_rdev)
{
    uint32_t ma, mi;

    linux_devnum(d, is_rdev, &ma, &mi);
    return (uint64_t)(mi & 0xff) | ((uint64_t)(ma & 0xfff) << 8) | ((uint64_t)(mi & ~0xffu) << 12) |
        ((uint64_t)(ma & ~0xfffu) << 32);
}

static void
copy_stat(LinuxStat *out, const struct stat *in)
{
    memset(out, 0, sizeof(*out));
    out->dev = linux_dev(in->st_dev, 0);
    out->ino = in->st_ino;
    out->nlink = in->st_nlink;
    out->mode = in->st_mode;
    out->uid = ns_uid(in->st_uid);
    out->gid = ns_gid(in->st_gid);
    out->rdev = S_ISCHR(in->st_mode) || S_ISBLK(in->st_mode) ? linux_dev(in->st_rdev, 1) : 0;
    out->size = in->st_size;
    out->blksize = in->st_blksize;
    out->blocks = in->st_blocks;
#ifdef __APPLE__
    out->atime = (LinuxTime){in->st_atimespec.tv_sec, in->st_atimespec.tv_nsec};
    out->mtime = (LinuxTime){in->st_mtimespec.tv_sec, in->st_mtimespec.tv_nsec};
    out->ctime = (LinuxTime){in->st_ctimespec.tv_sec, in->st_ctimespec.tv_nsec};
#else
    out->atime = (LinuxTime){in->st_atim.tv_sec, in->st_atim.tv_nsec};
    out->mtime = (LinuxTime){in->st_mtim.tv_sec, in->st_mtim.tv_nsec};
    out->ctime = (LinuxTime){in->st_ctim.tv_sec, in->st_ctim.tv_nsec};
#endif
}

static void
copy_statfs(LinuxStatfs *out, const struct statvfs *in)
{
    memset(out, 0, sizeof(*out));
    out->bsize = in->f_bsize;
    out->blocks = in->f_blocks;
    out->bfree = in->f_bfree;
    out->bavail = in->f_bavail;
    out->files = in->f_files;
    out->ffree = in->f_ffree;
    out->fsid[0] = (uint32_t)in->f_fsid;
    out->fsid[1] = (uint32_t)(in->f_fsid >> 32);
    out->namelen = in->f_namemax;
    out->frsize = in->f_frsize;
    out->flags = in->f_flag & 3;
}

static long
linux_getdents(int fd, void *buffer, size_t size)
{
    if (fd < 0 || fd >= (int)(sizeof(guest_dirs) / sizeof(*guest_dirs)))
        return -9;
    if (!guest_dirs[fd]) {
        int copy = fds_hide(dup(fd));
        if (copy < 0) return -linux_error(errno);
        guest_dirs[fd] = fdopendir(copy);
        if (!guest_dirs[fd]) {
            int error = errno;
            close(copy);
            return -linux_error(error);
        }
    }

    size_t used = 0;
    for (;;) {
        long previous = telldir(guest_dirs[fd]);
        errno = 0;
        struct dirent *entry = readdir(guest_dirs[fd]);
        if (!entry) return errno && !used ? -linux_error(errno) : (long)used;
        size_t name_size = strlen(entry->d_name) + 1;
        size_t length = (sizeof(LinuxDirent) + name_size + 7) & ~(size_t)7;
        if (length > size - used) {
            seekdir(guest_dirs[fd], previous);
            return used ? (long)used : -22;
        }
        LinuxDirent *out = (LinuxDirent *)((char *)buffer + used);
        out->ino = entry->d_ino;
        out->offset = telldir(guest_dirs[fd]);
        out->length = (uint16_t)length;
        out->type = entry->d_type;
        memcpy(out->name, entry->d_name, name_size);
        memset((char *)out + sizeof(*out) + name_size, 0,
            length - sizeof(*out) - name_size);
        used += length;
    }
}

static void
release_robust_node(uintptr_t node, long offset, int tid)
{
    if (!node || offset > 4096 || offset < -4096) return;
    int *futex = (int *)(uintptr_t)((intptr_t)node + offset);
    int value = *futex;
    if ((value & 0x3fffffff) != tid) return;
    *futex = (value & 0x80000000) | 0x40000000;
    futex_wake_all_kinds(futex, 1);
}

static void
release_robust_list(void)
{
#ifdef ELFTRANS_COMPAT32
    // next, offset and pending in 4 bytes each
    if (elftrans_guest32 && compat32_robust_head) {
        const uint32_t *list = (const uint32_t *)(uintptr_t)compat32_robust_head;
        uint32_t at = list[0] & ~1U, pending = list[2] & ~1U;
        long offset = (int32_t)list[1];

        for (unsigned i = 0; at && at != compat32_robust_head && i < 2048; ++i) {
            uint32_t next = *(const uint32_t *)(uintptr_t)at & ~1U;

            if (at != pending)
                release_robust_node(at, offset, ns_pid(guest_tid));
            at = next;
        }
        release_robust_node(pending, offset, ns_pid(guest_tid));
        return;
    }
#endif
    LinuxRobustHead *head = guest_robust_head;
    if (!head) return;
    uintptr_t current = head->list.next & ~(uintptr_t)1;
    uintptr_t end = (uintptr_t)&head->list;
    for (unsigned i = 0; current && current != end && i < 2048; ++i) {
        uintptr_t next = ((LinuxRobustNode *)current)->next & ~(uintptr_t)1;
        if (current != (head->pending & ~(uintptr_t)1))
            release_robust_node(current, head->futex_offset, ns_pid(guest_tid));
        current = next;
    }
    release_robust_node(head->pending & ~(uintptr_t)1,
        head->futex_offset, ns_pid(guest_tid));
}

static __thread GsBlock *gs_block;

GsBlock *
elftrans_gs_block(void)
{
    return gs_block;
}

#ifdef ELFTRANS_GUEST_ARM64
#define GS_THREADS 4096
static struct { mach_port_t port; GsBlock *gs; } thread_gs_map[GS_THREADS];
static pthread_mutex_t thread_gs_lock = PTHREAD_MUTEX_INITIALIZER;

static void
thread_gs_register(GsBlock *gs)
{
    mach_port_t self = mach_thread_self();
    pthread_mutex_lock(&thread_gs_lock);
    int free_slot = -1;
    for (unsigned i = 0; i < GS_THREADS; ++i) {
        if (thread_gs_map[i].port == self) { thread_gs_map[i].gs = gs; free_slot = -2; break; }
        if (free_slot < 0 && !thread_gs_map[i].port) free_slot = (int)i;
    }
    if (free_slot >= 0) {
        thread_gs_map[free_slot].port = self;
        thread_gs_map[free_slot].gs = gs;
    }
    pthread_mutex_unlock(&thread_gs_lock);
    mach_port_deallocate(mach_task_self(), self);
}

static void
thread_gs_forget(const GsBlock *gs)
{
    pthread_mutex_lock(&thread_gs_lock);
    for (unsigned i = 0; i < GS_THREADS; ++i)
        if (thread_gs_map[i].gs == gs)
            thread_gs_map[i].port = 0, thread_gs_map[i].gs = NULL;
    pthread_mutex_unlock(&thread_gs_lock);
}

static GsBlock *
thread_gs_lookup(mach_port_t port)
{
    GsBlock *found = NULL;
    pthread_mutex_lock(&thread_gs_lock);
    for (unsigned i = 0; i < GS_THREADS; ++i) {
        if (thread_gs_map[i].port == port) { found = thread_gs_map[i].gs; break; }
    }
    pthread_mutex_unlock(&thread_gs_lock);
    return found;
}
#endif

#ifdef ELFTRANS_FEX
static int
set_fs_base(uint64_t base)
{
    guest_fs_base = base;
    fex_set_fs_base(base);
    return 0;
}

static uint64_t
host_tsd_base(void)
{
    return 0;
}
#elif defined(ELFTRANS_GUEST_ARM64)
// On AArch64, elfaot rewrites mrs tpidr_el0 -> tpidrro_el0; TPIDRRO_EL0 is swapped between host TSD and
// guest TLS via gs_block on guest<->host entry/exit.
static int
set_fs_base(uint64_t base)
{
    guest_fs_base = base;
    if (gs_block)
        gs_block->guest = base;
    return 0;
}

static uint64_t
host_tsd_base(void)
{
    uint64_t self;
    __asm__ volatile("mrs %0, tpidrro_el0" : "=r"(self));
    return self;
}
#elif defined(ELFTRANS_HOST_MACOS)
#include <architecture/i386/table.h>
#include <i386/user_ldt.h>

static __thread int guest_ldt_slot = -1;

static int
set_fs_base(uint64_t base)
{
    union ldt_entry entry = {0};
    int slot;

    if (!base) {
        __asm__ volatile("movw %w0, %%fs" : : "r"(0));
        guest_fs_base = 0;
        return 0;
    }
    if (base >> 32)
        return -1;
    entry.data.base00 = base & 0xffff;
    entry.data.base16 = (base >> 16) & 0xff;
    entry.data.base24 = (base >> 24) & 0xff;
    entry.data.limit00 = 0xffff;
    entry.data.limit16 = 0xf;
    entry.data.type = DESC_DATA_WRITE;
    entry.data.dpl = 3;
    entry.data.present = 1;
    entry.data.stksz = 1;
    entry.data.granular = 1;
    slot = i386_set_ldt(guest_ldt_slot < 0 ? LDT_AUTO_ALLOC : guest_ldt_slot, &entry, 1);
    if (slot < 0)
        return -1;
    guest_ldt_slot = slot;
    __asm__ volatile("movw %w0, %%fs" : : "r"((slot << 3) | 7) : "memory");
    guest_fs_base = base;
    return 0;
}

static uint64_t
host_tsd_base(void)
{
    uint64_t self, slots[8];

    __asm__ volatile("movq %%gs:0, %0" : "=r"(self));
    for (int k = 0; k < 8; k++)
        __asm__ volatile("movq %%gs:(%1), %0" : "=r"(slots[k]) : "r"((long)k * 8));
    for (uint64_t a = self; a < self + 0x2000; a += 8)
        if (!memcmp((const void *)(uintptr_t)a, slots, sizeof(slots)))
            return a;
    return 0;
}
#else
static int
set_fs_base(uint64_t base)
{
    register uint64_t call __asm__("rax") = 0x03000002;
    register uint64_t value __asm__("rdi") = base;

    __asm__ volatile("syscall" : "+a"(call) : "D"(value) : "rcx", "r11", "memory");
    if (call)
        return -1;
    guest_fs_base = base;
    return 0;
}

static uint64_t
host_tsd_base(void)
{
    uint64_t self, slots[8];

    __asm__ volatile("movq %%gs:0, %0" : "=r"(self));
    for (int k = 0; k < 8; k++)
        __asm__ volatile("movq %%gs:(%1), %0" : "=r"(slots[k]) : "r"((long)k * 8));
    for (uint64_t a = self; a < self + 0x2000; a += 8)
        if (!memcmp((const void *)(uintptr_t)a, slots, sizeof(slots)))
            return a;
    return 0;
}
#endif

// elftrans's own stacks have a tag, which keeps the kernel from joining them with a mapping of the guest's next to them:
// a vfork shares that whole mapping (stack_share)
#define HOST_TAG VM_MAKE_TAG(VM_MEMORY_APPLICATION_SPECIFIC_1)

// a signal stack per thread: the trap handler must never run on the stack it writes the frame onto. It is
// 64 KB aligned, its lowest bytes the thread's GsBlock, which a handler's prologue finds from %rsp
int
elftrans_signal_stack(void)
{
    stack_t ss = {0};
    char *raw = mmap(NULL, 2 * SIGNAL_STACK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, HOST_TAG, 0);

    if (raw == MAP_FAILED)
        return -1;
    uintptr_t base = ((uintptr_t)raw + SIGNAL_STACK_SIZE - 1) & ~(SIGNAL_STACK_SIZE - 1);
    if (base > (uintptr_t)raw)
        munmap(raw, base - (uintptr_t)raw);
    if ((uintptr_t)raw + 2 * SIGNAL_STACK_SIZE > base + SIGNAL_STACK_SIZE)
        munmap((void *)(base + SIGNAL_STACK_SIZE), (uintptr_t)raw + 2 * SIGNAL_STACK_SIZE - base - SIGNAL_STACK_SIZE);
    GsBlock *block = (GsBlock *)base;
    block->host = host_tsd_base();
    block->guest = gs_block ? gs_block->guest : 0;
    block->active = 0;
    block->magic = GS_BLOCK_MAGIC;
    gs_block = block;
#ifdef ELFTRANS_GUEST_ARM64
    thread_gs_register(block);
#endif
    ss.ss_sp = (void *)(base + 64);
    ss.ss_size = SIGNAL_STACK_SIZE - 64;
    return sigaltstack(&ss, NULL);
}
#define signal_stack elftrans_signal_stack

// a guest thread ends, every signal blocked: nothing runs on the stack any more
static void
signal_stack_end(void)
{
    stack_t none = { .ss_flags = SS_DISABLE, .ss_size = MINSIGSTKSZ };
    GsBlock *block = gs_block;

    if (!block || sigaltstack(&none, NULL))
        return;
#ifdef ELFTRANS_GUEST_ARM64
    thread_gs_forget(block);
#endif
    gs_block = NULL;
    munmap(block, SIGNAL_STACK_SIZE);
}

// the top of the stack a thread's syscalls run on. A Linux syscall takes nothing from the caller's stack, and a guest's
// may be a few KB (a crash handler's sigaltstack), too small for the buffers a translation needs
static __thread uintptr_t host_stack;
#define HOST_STACK_SIZE (512U << 10)

static void *
run_guest_clone(void *argument)
{
    GuestClone clone = *(GuestClone *)argument;

    // the pthread's own stack: the guest runs on the one it brought, so what is below this frame is free
    host_stack = ((uintptr_t)__builtin_frame_address(0) - 8192) & ~(uintptr_t)63;

    free(argument);
    guest_tid = clone.tid;
    guest_clear_tid = clone.clear_tid;
    guest_robust_head = NULL;
    if (clone.child_tid) *clone.child_tid = clone.tid;
    // GS base carries over to the new thread on x86-64, on AArch64 gs_block->guest IS the thread's TLS
    if (signal_stack()) _exit(126);
#ifdef ELFTRANS_COMPAT32
    if (elftrans_guest32 ? compat32_thread_start(clone.segments) : set_fs_base(clone.tls)) _exit(126);
#else
    if (set_fs_base(clone.tls)) _exit(126);
#endif
#ifndef ELFTRANS_GUEST_ARM64
    gs_block->guest = clone.gs;
#endif
    clone.regs.gs = gs_block;
    signals_thread_start(clone.signals, clone.signal_mask);
    guest_in_host = 0;
#ifdef ELFTRANS_FEX
    fex_exec_thread(&clone.regs, clone.tls);
#else
    elftrans_restore(&clone.regs);
#endif
}

// what clone and clone3 ask for, the stack as the address the child starts at
typedef struct {
    uint64_t flags;
    uintptr_t stack, tls;
    int *parent_tid, *child_tid, *pidfd;
} CloneRequest;

// a new thread starts with the parent's registers, as a Linux clone leaves them: 0 in return reg, its own stack
static long
linux_clone(const GuestRegs *parent, const CloneRequest *want)
{
    uint64_t flags = want->flags;
    uintptr_t stack = want->stack, tls = flags & 0x80000 ? want->tls : guest_fs_base;
    int *parent_tid = want->parent_tid, *child_tid = want->child_tid;

    if ((flags & ~0x17d0f00ULL) || (flags & 0x10f00) != 0x10f00 || !stack || (!tls && !elftrans_guest32))
        return -22;
    GuestClone *clone = malloc(sizeof(*clone));
    if (!clone) return -12;
    clone->regs = *parent;
    SYS_RET(&clone->regs) = 0;
    GUEST_SP(&clone->regs) = stack;
#ifndef ELFTRANS_GUEST_ARM64
    if (!elftrans_guest32)
        clone->regs.rcx = parent->rip, clone->regs.r11 = parent->rflags;
#endif
    clone->segments = NULL;
#ifdef ELFTRANS_COMPAT32
    if (elftrans_guest32) {
        long error;

        clone->segments = compat32_tls_clone(&clone->regs, flags & 0x80000 ? (const LinuxUserDesc *)tls : NULL, &error);
        if (error) {
            free(clone);
            return error;
        }
    }
#endif
    clone->tls = tls, clone->gs = gs_block ? gs_block->guest : 0;
    clone->signal_mask = signals_mask();
    clone->tid = __sync_fetch_and_add(&next_guest_tid, 1);
    clone->child_tid = flags & 0x1000000 ? child_tid : NULL;
    clone->clear_tid = flags & 0x200000 ? child_tid : NULL;
    if (!(clone->signals = signals_thread_new(clone->tid, clone->signal_mask))) {
#ifdef ELFTRANS_COMPAT32
        compat32_tls_free(clone->segments);
#endif
        free(clone);
        return -12;
    }
    if (flags & 0x100000) *parent_tid = clone->tid;
    int tid = clone->tid;
    void *signals = clone->signals;
    pthread_t thread;
    int error = pthread_create(&thread, NULL, run_guest_clone, clone);
    if (error) {
        signals_thread_forget(signals);
        free(signals);
#ifdef ELFTRANS_COMPAT32
        compat32_tls_free(clone->segments);
#endif
        free(clone);
        return -linux_error(error);
    }
    pthread_detach(thread);
    return tid;
}

static long
sys_read(GuestRegs *r)
{
    long result = -38;
    if (events_read((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r), &result))
        return result;
    if (net_is_seqpacket((int)SYS_ARG0(r))) {
        struct iovec v = { (void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r) };
        int ignored;
        ssize_t got = net_seq_recv((int)SYS_ARG0(r), &v, 1, NULL, NULL, 0, &ignored, 0);
        return got < 0 ? -linux_error(errno) : got;
    }
    ssize_t n = read((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r),
        guest_count((size_t)SYS_ARG2(r)));
    result = n < 0 ? -linux_error(errno) : n || !SYS_ARG2(r) ? n : tty_end((int)SYS_ARG0(r));
    return result;
}

static long
sys_write(GuestRegs *r)
{
    long result = -38;
    if (events_write((int)SYS_ARG0(r), (const void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r), &result) ||
        ns_write((int)SYS_ARG0(r), (const void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r), &result))
        return result;
    if (net_is_seqpacket((int)SYS_ARG0(r))) {
        struct iovec v = { (void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r) };
        return net_sent((int)SYS_ARG0(r), net_seq_send((int)SYS_ARG0(r), &v, 1, NULL, 0, 0), 0);
    }
    ssize_t n = write((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r),
        guest_count((size_t)SYS_ARG2(r)));
    if (n < 0 && tty_write_closed((int)SYS_ARG0(r))) return (long)SYS_ARG2(r);
    return net_sent((int)SYS_ARG0(r), n, 0);
}

static long
sys_pread64(GuestRegs *r)
{
    long result = -38;
    ssize_t n = pread((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r),
        guest_count((size_t)SYS_ARG2(r)), (off_t)SYS_ARG3(r));
    result = n < 0 ? -linux_error(errno) : n;
    return result;
}

static long
sys_access(GuestRegs *r)
{
    struct stat st;
    long result;

    if (procfs_stat((const char *)(uintptr_t)SYS_ARG0(r), 1, &st, &result))
        return result ? result : ((SYS_ARG1(r) & 2) ? -13 : 0);
    return access((const char *)(uintptr_t)SYS_ARG0(r),
        (int)SYS_ARG1(r)) ? -linux_error(errno) : 0;
}

static long
sys_faccessat(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    int dirfd = (int)SYS_ARG0(r);
    int flags = nr == NR_faccessat2 ? (int)SYS_ARG3(r) : 0;
    if (dirfd == -100) dirfd = AT_FDCWD;
    struct stat st;
    if (procfs_stat((const char *)(uintptr_t)SYS_ARG1(r), 1, &st, &result))
        return result ? result : ((SYS_ARG2(r) & 2) ? -13 : 0);
    if (flags & ~(0x100 | 0x200)) result = -22;
    else result = faccessat(dirfd,
        (const char *)(uintptr_t)SYS_ARG1(r), (int)SYS_ARG2(r),
        flags & 0x100 ? AT_SYMLINK_NOFOLLOW : 0) ?
            -linux_error(errno) : 0;
    return result;
}

static long
sys_getuid(GuestRegs *r)
{
    (void)r;
    return ns_uid(getuid());
}

static long
sys_getgid(GuestRegs *r)
{
    (void)r;
    return ns_gid(getgid());
}

static long
sys_geteuid(GuestRegs *r)
{
    (void)r;
    return ns_uid(geteuid());
}

static long
sys_getegid(GuestRegs *r)
{
    (void)r;
    return ns_gid(getegid());
}

static long
sys_readlink(GuestRegs *r)
{
    long result = -38;
    // readlinkat (267) has the directory first
    int at = (long)SYS_NR(r) == NR_readlinkat;
    int dirfd = at ? ((int)SYS_ARG0(r) == -100 ? AT_FDCWD : (int)SYS_ARG0(r)) : AT_FDCWD;
    const char *path = (const char *)(uintptr_t)(at ? SYS_ARG1(r) : SYS_ARG0(r));
    char *buf = (char *)(uintptr_t)(at ? SYS_ARG2(r) : SYS_ARG1(r));
    size_t size = (size_t)(at ? SYS_ARG3(r) : SYS_ARG2(r));

    // no name: the link that an O_PATH descriptor has open
    char own[PATH_MAX];
    if (at && path && !*path) {
        if (!ns_below_fd(dirfd, "", own))
            return -9;
        ssize_t length = readlink(own, buf, size);
        return length >= 0 ? length : errno == EINVAL ? -2 : -linux_error(errno);
    }
    if (procfs_readlink(path, buf, size, &result))
        return result;
    ssize_t n = readlinkat(dirfd, path, buf, size);
    result = n < 0 ? -linux_error(errno) : n;
    return result;
}

static long
sys_unlink(GuestRegs *r)
{
    return unlink((const char *)(uintptr_t)SYS_ARG0(r)) ?
        -linux_error(errno) : 0;
}

static long
sys_link(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    int oldfd = nr == NR_link ? AT_FDCWD : (int)SYS_ARG0(r);
    int newfd = nr == NR_link ? AT_FDCWD : (int)SYS_ARG2(r);
    const char *oldpath = (const char *)(uintptr_t)(nr == NR_link ?
        SYS_ARG0(r) : SYS_ARG1(r));
    const char *newpath = (const char *)(uintptr_t)(nr == NR_link ?
        SYS_ARG1(r) : SYS_ARG3(r));
    int flags = nr == NR_link ? 0 : (int)SYS_ARG4(r);
    if (oldfd == -100) oldfd = AT_FDCWD;
    if (newfd == -100) newfd = AT_FDCWD;
    if (flags & ~0x400) result = -22;
    else result = linkat(oldfd, oldpath, newfd, newpath,
        flags & 0x400 ? AT_SYMLINK_FOLLOW : 0) ?
            -linux_error(errno) : 0;
    return result;
}

static long
sys_symlink(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    const char *target = (const char *)(uintptr_t)SYS_ARG0(r);
    int dirfd = nr == NR_symlink ? AT_FDCWD : (int)SYS_ARG1(r);
    const char *path = (const char *)(uintptr_t)(nr == NR_symlink ?
        SYS_ARG1(r) : SYS_ARG2(r));
    if (dirfd == -100) dirfd = AT_FDCWD;
    result = symlinkat(target, dirfd, path) ? -linux_error(errno) : 0;
    return result;
}

static long
sys_fsync(GuestRegs *r)
{
    return fsync((int)SYS_ARG0(r)) ? -linux_error(errno) : 0;
}

static long
sys_fchown(GuestRegs *r)
{
    uid_t uid = (uid_t)SYS_ARG1(r);
    gid_t gid = (gid_t)SYS_ARG2(r);

    if (!ns_host_id(0, &uid) || !ns_host_id(1, &gid)) return -22;
    return fchown((int)SYS_ARG0(r), uid, gid) ? -linux_error(errno) : 0;
}

// chown and lchown take the path first, fchownat a directory and the path, AT_SYMLINK_NOFOLLOW 0x100
static long
sys_chown(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);

    uid_t uid = (uid_t)(nr == NR_fchownat ? SYS_ARG2(r) : SYS_ARG1(r));
    gid_t gid = (gid_t)(nr == NR_fchownat ? SYS_ARG3(r) : SYS_ARG2(r));

    if (!ns_host_id(0, &uid) || !ns_host_id(1, &gid)) return -22;
    if (nr == NR_chown) return chown((const char *)(uintptr_t)SYS_ARG0(r), uid, gid) ? -linux_error(errno) : 0;
    if (nr == NR_lchown) return lchown((const char *)(uintptr_t)SYS_ARG0(r), uid, gid) ? -linux_error(errno) : 0;
    int dirfd = (int)SYS_ARG0(r) == -100 ? AT_FDCWD : (int)SYS_ARG0(r);
    return fchownat(dirfd, (const char *)(uintptr_t)SYS_ARG1(r), uid, gid,
        (SYS_ARG4(r) & 0x100) ? AT_SYMLINK_NOFOLLOW : 0) ? -linux_error(errno) : 0;
}

static long
sys_rename(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    int oldfd = nr == NR_rename ? AT_FDCWD : (int)SYS_ARG0(r);
    int newfd = nr == NR_rename ? AT_FDCWD : (int)SYS_ARG2(r);
    const char *oldpath = (const char *)(uintptr_t)(nr == NR_rename ?
        SYS_ARG0(r) : SYS_ARG1(r));
    const char *newpath = (const char *)(uintptr_t)(nr == NR_rename ?
        SYS_ARG1(r) : SYS_ARG3(r));
    // renameat2's flags: RENAME_NOREPLACE (1) and RENAME_EXCHANGE (2) are Darwin's RENAME_EXCL and RENAME_SWAP,
    // RENAME_WHITEOUT is for overlay filesystems
    unsigned flags = nr == NR_renameat2 ? (unsigned)SYS_ARG4(r) : 0;
    if (oldfd == -100) oldfd = AT_FDCWD;
    if (newfd == -100) newfd = AT_FDCWD;
    if ((flags & ~3U) || flags == 3) return -22;
    result = (flags ? renameatx_np(oldfd, oldpath, newfd, newpath,
        (flags & 1 ? RENAME_EXCL : 0) | (flags & 2 ? RENAME_SWAP : 0)) :
        renameat(oldfd, oldpath, newfd, newpath)) ? -linux_error(errno) : 0;
    return result;
}

static long
sys_mkdir(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    int dirfd = nr == NR_mkdir ? AT_FDCWD : (int)SYS_ARG0(r);
    const char *path = (const char *)(uintptr_t)(nr == NR_mkdir ?
        SYS_ARG0(r) : SYS_ARG1(r));
    mode_t mode = (mode_t)(nr == NR_mkdir ? SYS_ARG1(r) : SYS_ARG2(r));
    if (dirfd == -100) dirfd = AT_FDCWD;
    result = mkdirat(dirfd, path, mode) ? -linux_error(errno) : 0;
    // Darwin has EISDIR for the root directory, Linux says that it exists, as of any other
    if (result == -21)
        result = -17;
    return result;
}

// mknod and mknodat: FIFOs and empty regular files, which is what programs make with them (Python's
// os.mkfifo among them). Device nodes would need Linux numbers turned into Darwin ones and socket nodes a bind,
// they get EPERM as device nodes do for an unprivileged Linux process
static long
sys_mknod(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    int dirfd = nr == NR_mknod ? AT_FDCWD : (int)SYS_ARG0(r);
    const char *path = (const char *)(uintptr_t)(nr == NR_mknod ? SYS_ARG0(r) : SYS_ARG1(r));
    mode_t mode = (mode_t)(nr == NR_mknod ? SYS_ARG1(r) : SYS_ARG2(r));
    mode_t type = mode & S_IFMT, perm = mode & 07777;
    int fd;

    if (dirfd == -100) dirfd = AT_FDCWD;
    if (type == S_IFIFO)
        return mkfifoat(dirfd, path, perm) ? -linux_error(errno) : 0;
    if (type == 0 || type == S_IFREG) {
        if ((fd = openat(dirfd, path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, perm)) < 0)
            return -linux_error(errno);
        close(fd);
        return 0;
    }
    if (type == S_IFCHR || type == S_IFBLK || type == S_IFSOCK)
        return -1;
    return -22;
}

// waits until fd is ready, 1 when it is, -11 when it is not and should not be waited for
static long
splice_ready(int fd, short events, int nonblocking)
{
    struct pollfd p = { fd, events, 0 };

    for (;;) {
        int n = poll(&p, 1, nonblocking || (fcntl(fd, F_GETFL) & O_NONBLOCK) ? 0 : -1);
        if (n > 0)
            return 1;
        if (!n)
            return -11;
        if (errno != EINTR || signals_pending())
            return -linux_error(errno);
    }
}

// splice copied through a buffer. An offset pointer means pread or pwrite at it, moved on by what was copied. Nothing is
// taken before the other end has room, what was taken from a pipe cannot be put back and is written out in full
static long
sys_splice(GuestRegs *r)
{
    int in = (int)SYS_ARG0(r), out = (int)SYS_ARG2(r);
    int64_t *in_offset = (int64_t *)(uintptr_t)SYS_ARG1(r), *out_offset = (int64_t *)(uintptr_t)SYS_ARG3(r);
    size_t length = (size_t)SYS_ARG4(r);
    char buffer[65536];
    ssize_t got, done = 0;
    struct stat from, to;
    // SPLICE_F_NONBLOCK, which is about the pipe
    int nonblocking = (SYS_ARG5(r) & 2) != 0;
    long ready;

    if (length > sizeof(buffer)) length = sizeof(buffer);
    if (!length) return 0;
    if (fstat(in, &from) || fstat(out, &to)) return -linux_error(errno);
    if (!S_ISFIFO(from.st_mode) && !S_ISFIFO(to.st_mode)) return -22;
    if ((in_offset && S_ISFIFO(from.st_mode)) || (out_offset && S_ISFIFO(to.st_mode))) return -29;
    if (in_offset) guest_writable(in_offset, sizeof(*in_offset));
    if (out_offset) guest_writable(out_offset, sizeof(*out_offset));
    if (!S_ISREG(from.st_mode) && (ready = splice_ready(in, POLLIN, nonblocking && S_ISFIFO(from.st_mode))) < 0) return ready;
    if (!S_ISREG(to.st_mode) && (ready = splice_ready(out, POLLOUT, nonblocking && S_ISFIFO(to.st_mode))) < 0) return ready;
    got = in_offset ? pread(in, buffer, length, (off_t)*in_offset) : read(in, buffer, length);
    if (got < 0) return -linux_error(errno);
    while (done < got) {
        ssize_t n = out_offset ? pwrite(out, buffer + done, (size_t)(got - done), (off_t)(*out_offset + done)) :
            write(out, buffer + done, (size_t)(got - done));
        if (n < 0) {
            struct pollfd room = { out, POLLOUT, 0 };
            if (errno == EINTR) continue;
            if (errno == EAGAIN) {
                poll(&room, 1, -1);
                continue;
            }
            if (!done) return net_sent(out, n, 0);
            break;
        }
        done += n;
    }
    if (in_offset) *in_offset += done;
    if (out_offset) *out_offset += done;
    return done;
}

// the xattr calls, numbered in threes from setxattr: by path, by path without following a symlink, by descriptor. Names and
// the list's layout are the same on both, the set flags are numbered differently
static long
sys_xattr(GuestRegs *r)
{
    long nr = (long)SYS_NR(r), result;
    int kind = (int)((nr - NR_setxattr) % 3), op = (int)((nr - NR_setxattr) / 3);
    int options = kind == 1 ? XATTR_NOFOLLOW : 0;
    const char *path = (const char *)(uintptr_t)SYS_ARG0(r);
    int fd = (int)SYS_ARG0(r);
    const char *name = (const char *)(uintptr_t)SYS_ARG1(r);
    struct stat st;

    // /proc and /sys have no attributes
    if (kind != 2 && procfs_stat(path, kind == 0, &st, &result))
        return result ? result : -95;
    switch (op) {
    case 0: {
        int flags = (int)SYS_ARG4(r);
        if (flags & ~3) return -22;
        options |= (flags & 1 ? XATTR_CREATE : 0) | (flags & 2 ? XATTR_REPLACE : 0);
        result = kind == 2 ? fsetxattr(fd, name, (const void *)(uintptr_t)SYS_ARG2(r), (size_t)SYS_ARG3(r), 0, options) :
            setxattr(path, name, (const void *)(uintptr_t)SYS_ARG2(r), (size_t)SYS_ARG3(r), 0, options);
        return result < 0 ? -linux_error(errno) : 0;
    }
    case 1:
        result = kind == 2 ? fgetxattr(fd, name, (void *)(uintptr_t)SYS_ARG2(r), (size_t)SYS_ARG3(r), 0, options) :
            getxattr(path, name, (void *)(uintptr_t)SYS_ARG2(r), (size_t)SYS_ARG3(r), 0, options);
        // EPERM here says a device can't have any
        return result < 0 && errno == EPERM ? -61 : result < 0 ? -linux_error(errno) : result;
    case 2:
        // the list's buffer and size are the second and third arguments
        result = kind == 2 ? flistxattr(fd, (char *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r), options) :
            listxattr(path, (char *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r), options);
        return result < 0 && errno == EPERM ? 0 : result < 0 ? -linux_error(errno) : result;
    default:
        result = kind == 2 ? fremovexattr(fd, name, options) : removexattr(path, name, options);
        return result < 0 ? -linux_error(errno) : 0;
    }
}

static long
sys_alarm(GuestRegs *r)
{
    return alarm((unsigned)SYS_ARG0(r));
}

#ifdef ELFTRANS_GUEST_ARM64
#define O_DIRECT_LINUX 0x10000
#else
#define O_DIRECT_LINUX 0x4000
#endif

static long
sys_pipe(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    int flags = nr == NR_pipe2 ? (int)SYS_ARG1(r) : 0;
    int pair[2];
    int packets = flags & O_DIRECT_LINUX;
    if (flags & ~(0x800 | 0x80000 | O_DIRECT_LINUX)) result = -22;
    else if (packets ? socketpair(AF_UNIX, SOCK_STREAM, 0, pair) : pipe(pair)) result = -linux_error(errno);
    else {
        for (unsigned i = 0; i < 2; ++i) {
            if (flags & 0x800) fcntl(pair[i], F_SETFL, O_NONBLOCK);
            if (flags & 0x80000) fcntl(pair[i], F_SETFD, FD_CLOEXEC);
        }
        // O_DIRECT: a pipe of packets, each read gives what one write put in. A one-way packet socket does that
        if (packets) {
            net_mark_seqpacket(pair[0]), net_mark_seqpacket(pair[1]);
            shutdown(pair[0], SHUT_WR), shutdown(pair[1], SHUT_RD);
        }
        int *out = (int *)(uintptr_t)SYS_ARG0(r);
        out[0] = pair[0];
        out[1] = pair[1];
        result = 0;
    }
    return result;
}

static long
sys_gettimeofday(GuestRegs *r)
{
    // Linux's microseconds are 8 bytes, Darwin's are 4 and leave the rest of the program's struct as it was
    int64_t *out = (int64_t *)(uintptr_t)SYS_ARG0(r);
    int32_t *zone = (int32_t *)(uintptr_t)SYS_ARG1(r);
    struct timeval now;

    if (gettimeofday(&now, NULL)) return -linux_error(errno);
    if (out) out[0] = now.tv_sec, out[1] = now.tv_usec;
    if (zone) zone[0] = zone[1] = 0;
    return 0;
}


static long
sys_getrandom(GuestRegs *r)
{
    long result = -38;
    if (SYS_ARG2(r) & ~3UL) result = -22;
    else {
        // by way of a buffer: arc4random holds a lock while it writes, a fault there would leave it held
        char *out = (char *)(uintptr_t)SYS_ARG0(r), block[256];
        size_t size = SYS_ARG1(r) > INT_MAX ? INT_MAX : (size_t)SYS_ARG1(r);
        for (size_t at = 0; at < size; at += sizeof(block)) {
            size_t n = size - at < sizeof(block) ? size - at : sizeof(block);
            arc4random_buf(block, n);
            memcpy(out + at, block, n);
        }
        result = (long)size;
    }
    return result;
}

static long
sys_open(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
#ifndef ELFTRANS_GUEST_ARM64
    // creat is open for writing, made or emptied
    if (nr == NR_creat) {
        GuestRegs q = *r;
        SYS_NR(&q) = NR_open, SYS_ARG1(&q) = 0x241, SYS_ARG2(&q) = SYS_ARG1(r);
        return sys_open(&q);
    }
#endif
    unsigned long linux_flags = (unsigned long)(nr == NR_open ?
        SYS_ARG1(r) : SYS_ARG2(r));
    int flags = open_flags(linux_flags);
    if (flags >= 0) {
        int dirfd = nr == NR_open ? AT_FDCWD : (int)SYS_ARG0(r);
        const char *path = (const char *)(uintptr_t)(nr == NR_open ?
            SYS_ARG0(r) : SYS_ARG1(r));
        if (dirfd == -100) dirfd = AT_FDCWD;
        if (procfs_open(path, (int)linux_flags, &result)) {
            if (result >= 0) ns_opened((int)result, path);
            return result;
        }
        int fd = ns_open_named(path, (int)linux_flags);
        if (fd < 0) fd = openat(dirfd, path, flags,
            (mode_t)(nr == NR_open ? SYS_ARG2(r) : SYS_ARG3(r)));
        if (fd >= 0) tty_opened(fd, path, (flags & O_NOCTTY) != 0), ns_opened(fd, path);
        result = fd < 0 ? -linux_error(errno) : fd;
    } else {
        result = -22;
    }
    return result;
}

#ifdef ELFTRANS_GUEST_ARM64
enum { L_DIRECTORY = 0x4000, L_NOFOLLOW = 0x8000 };
#else
enum { L_DIRECTORY = 0x10000, L_NOFOLLOW = 0x20000 };
#endif
enum { RESOLVE_XDEV = 1, RESOLVE_MAGIC = 2, RESOLVE_LINKS = 4, RESOLVE_BENEATH = 8, RESOLVE_ROOT = 16, RESOLVE_CACHE = 32 };

static long
open_in(GuestRegs *r, int dir, const char *path, uint64_t flags, uint64_t mode)
{
    GuestRegs q = *r;

    SYS_NR(&q) = NR_openat, SYS_ARG0(&q) = (uint64_t)(int64_t)dir, SYS_ARG1(&q) = (uint64_t)(uintptr_t)path;
    SYS_ARG2(&q) = flags, SYS_ARG3(&q) = mode;
    return sys_open(&q);
}

// openat2 with a resolve limit: the path is walked here one name at a time, each directory held open, so a rename
// meanwhile leads nowhere else. .. goes back to the directory the walk came from
static long
open_resolved(GuestRegs *r, int dirfd, const char *path, uint64_t flags, uint64_t mode, uint64_t resolve)
{
    // names in PATH_MAX, each of them with a slash
    enum { DEPTH = PATH_MAX / 2 };
    char rest[2 * PATH_MAX], link[PATH_MAX], name[NAME_MAX + 1];
    int scoped = (resolve & (RESOLVE_BENEATH | RESOLVE_ROOT)) != 0, depth = 0, links = 0;
    int *dirs;
    struct stat top, st;
    long result;

    if (!*path)
        return -2;
    if (strlen(path) >= PATH_MAX)
        return -36;
    if (*path == '/' && (resolve & RESOLVE_BENEATH))
        return -18;
    if (!(dirs = malloc(DEPTH * sizeof(*dirs))))
        return -12;
    strcpy(rest, path);
    dirs[0] = open(*path == '/' && !scoped ? "/" : ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dirfd != AT_FDCWD && (*path != '/' || scoped)) {
        if (dirs[0] >= 0)
            close(dirs[0]);
        // a descriptor of its own, the walk closes what it leaves
        dirs[0] = openat(dirfd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    }
    if (dirs[0] < 0) {
        result = -linux_error(errno);
        free(dirs);
        return result;
    }
    if (fstat(dirs[0], &top))
        memset(&top, 0, sizeof(top));
    for (char *p = rest;;) {
        size_t n;
        ssize_t got;
        int last, directory;

        while (*p == '/')
            p++;
        n = strcspn(p, "/");
        if (n > NAME_MAX) {
            result = -36;
            break;
        }
        memcpy(name, p, n);
        name[n] = 0;
        p += n;
        directory = *p == '/';
        while (*p == '/')
            p++;
        last = !*p;
        if (!strcmp(name, "..") && scoped) {
            if (depth)
                close(dirs[depth--]);
            else if (resolve & RESOLVE_BENEATH) {
                result = -18;
                break;
            }
            strcpy(name, ".");
        }
        if (!n)
            strcpy(name, ".");
        if (!last && !strcmp(name, "."))
            continue;
        got = readlinkat(dirs[depth], name, link, sizeof(link) - 1);
        if (got >= 0 && !(last && !directory && ((flags & L_NOFOLLOW) || (flags & 0xc0) == 0xc0))) {
            // a symbolic link to follow
            if ((resolve & RESOLVE_LINKS) || ++links > 40) {
                result = -40;
                break;
            }
            link[got] = 0;
            if (!got) {
                result = -2;
                break;
            }
            if (*link == '/') {
                if (resolve & RESOLVE_BENEATH) {
                    result = -18;
                    break;
                }
                while (depth)
                    close(dirs[depth--]);
                if (!scoped) {
                    int root = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);

                    if (root < 0) {
                        result = -linux_error(errno);
                        break;
                    }
                    close(dirs[0]);
                    dirs[0] = root;
                }
            }
            if ((size_t)got + 1 + strlen(p) >= PATH_MAX) {
                result = -36;
                break;
            }
            size_t left = strlen(p);
            memmove(rest + got + (left || directory), p, left + 1);
            if (left || directory)
                rest[got] = '/';
            memcpy(rest, link, (size_t)got);
            p = rest;
            continue;
        }
        if (last) {
            // never through a link: one that was not there a moment ago is a race, which Linux answers with EAGAIN too
            result = open_in(r, dirs[depth], name, flags | L_NOFOLLOW | (directory ? L_DIRECTORY : 0), mode);
            if (result == -40 && !(flags & L_NOFOLLOW))
                result = -11;
            if (result >= 0 && (resolve & RESOLVE_XDEV) && !fstat((int)result, &st) && st.st_dev != top.st_dev) {
                close((int)result);
                result = -18;
            }
            break;
        }
        int next = openat(dirs[depth], name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        // one that may be searched but not read
        if (next < 0 && errno == EACCES)
            next = openat(dirs[depth], name, O_SEARCH | O_NOFOLLOW | O_CLOEXEC);
        if (next < 0) {
            result = errno == ELOOP ? -11 : -linux_error(errno);
            break;
        }
        if ((resolve & RESOLVE_XDEV) && !fstat(next, &st) && st.st_dev != top.st_dev) {
            close(next);
            result = -18;
            break;
        }
        if (!scoped) {
            close(dirs[0]);
            dirs[0] = next;
        } else if (depth + 1 == DEPTH) {
            close(next);
            result = -36;
            break;
        } else {
            dirs[++depth] = next;
        }
    }
    while (depth >= 0)
        close(dirs[depth--]);
    free(dirs);
    return result;
}

static long
sys_openat2(GuestRegs *r)
{
    struct { uint64_t flags, mode, resolve; } how;
    int dirfd = (int)SYS_ARG0(r) == -100 ? AT_FDCWD : (int)SYS_ARG0(r);
    const char *path = (const char *)(uintptr_t)SYS_ARG1(r);
    long error = guest_struct(&how, sizeof(how), sizeof(how), (const void *)(uintptr_t)SYS_ARG2(r), (size_t)SYS_ARG3(r));

    if (error)
        return error;
    if (!path)
        return -14;
    // unlike open, unknown bits and a mode that means nothing are errors
    if ((how.flags & ~0x7fffc3ULL) || (how.mode & ~07777ULL) || (how.resolve & ~63ULL) ||
        (how.mode && !(how.flags & (0x40 | 0x400000))) ||
        (how.resolve & (RESOLVE_BENEATH | RESOLVE_ROOT)) == (RESOLVE_BENEATH | RESOLVE_ROOT))
        return -22;
    // only from what is cached: may always say to try again without it
    if (how.resolve & RESOLVE_CACHE)
        return -11;
    char host[PATH_MAX];
    long found = ns_openat2(dirfd, path, how.flags, how.resolve, host);
    if (found)
        return found < 0 ? found : open_in(r, AT_FDCWD, host, how.flags, how.mode);
    if (!how.resolve)
        return open_in(r, dirfd, path, how.flags, how.mode);
    if (!strncmp(path, "/proc", 5) && (!path[5] || path[5] == '/')) {
        char link[PATH_MAX];
        long target;
        int magic = procfs_readlink(path, link, sizeof(link), &target) && target >= 0;

        // elftrans's own tree: a file system of its own, and links in it that are more than a path
        if (how.resolve & (RESOLVE_BENEATH | RESOLVE_XDEV))
            return -18;
        if (((how.resolve & (RESOLVE_LINKS | RESOLVE_MAGIC)) && magic) ||
            ((how.resolve & RESOLVE_LINKS) && !strncmp(path, "/proc/self", 10)))
            return -40;
        if (!(how.resolve & RESOLVE_ROOT))
            return open_in(r, dirfd, path, how.flags, how.mode);
    }
    return open_resolved(r, dirfd, path, how.flags, how.mode, how.resolve);
}

// what is kept for a descriptor by its number, before the number means something else
void
elftrans_forget_fd(int fd)
{
    if (fd >= 0 && fd < (int)(sizeof(guest_dirs) / sizeof(*guest_dirs)) && guest_dirs[fd]) {
        closedir(guest_dirs[fd]);
        guest_dirs[fd] = NULL;
    }
    events_close(fd);
    procfs_close(fd);
    ns_forget_fd(fd);
    net_forget(fd);
}

static long
sys_close(GuestRegs *r)
{
    int fd = (int)SYS_ARG0(r);

    if (fds_hidden(fd))
        return -9;
    elftrans_forget_fd(fd);
    return close(fd) ? -linux_error(errno) : 0;
}

static long
sys_dup(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    int oldfd = (int)SYS_ARG0(r), newfd = (int)SYS_ARG1(r), fd;
    int flags = nr == NR_dup3 ? (int)SYS_ARG2(r) : 0;

    if (flags & ~0x80000 || (nr == NR_dup3 && oldfd == newfd))
        return -22;
    if (fcntl(oldfd, F_GETFD) < 0 || fds_hidden(oldfd))
        return -9;
    if (nr == NR_dup) {
        fd = dup(oldfd);
    } else {
        if (newfd < 0 || fds_hidden(newfd))
            return -9;
        if (newfd == oldfd)
            return newfd;
        elftrans_forget_fd(newfd);
        fd = dup2(oldfd, newfd);
    }
    if (fd < 0)
        return -linux_error(errno);
    if (flags)
        fcntl(fd, F_SETFD, FD_CLOEXEC);
    events_dup(oldfd, fd);
    procfs_dup(oldfd, fd);
    ns_dup_fd(oldfd, fd);
    net_pass_credentials(fd, net_passes_credentials(oldfd));
    return fd;
}

static long
sys_stat(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    struct stat st;
    int rc;
    if (nr == NR_stat || nr == NR_lstat) {
        if (procfs_stat((const char *)(uintptr_t)SYS_ARG0(r), nr == NR_stat, &st, &result)) {
            if (!result) copy_stat((LinuxStat *)(uintptr_t)SYS_ARG1(r), &st);
            return result;
        }
    } else if (nr == NR_newfstatat && !(SYS_ARG3(r) & 0x1000) &&
        procfs_stat((const char *)(uintptr_t)SYS_ARG1(r), !(SYS_ARG3(r) & 0x100), &st, &result)) {
        if (!result) copy_stat((LinuxStat *)(uintptr_t)SYS_ARG2(r), &st);
        return result;
    }
    if (nr == NR_fstat) rc = stat_descriptor((int)SYS_ARG0(r), &st);
    else if (nr == NR_stat) rc = stat((const char *)(uintptr_t)SYS_ARG0(r), &st);
    else if (nr == NR_lstat) rc = lstat((const char *)(uintptr_t)SYS_ARG0(r), &st);
    else {
        int flags = (int)SYS_ARG3(r);
        int dirfd = (int)SYS_ARG0(r);
        const char *path = (const char *)(uintptr_t)SYS_ARG1(r);
        if (dirfd == -100) dirfd = AT_FDCWD;
        if (flags & ~(0x100 | 0x800 | 0x1000)) rc = -1, errno = EINVAL;
        else if (!*path && flags & 0x1000)
            rc = dirfd == AT_FDCWD ? stat(".", &st) : stat_descriptor(dirfd, &st);
        else rc = fstatat(dirfd, path, &st,
            flags & 0x100 ? AT_SYMLINK_NOFOLLOW : 0);
    }
    if (rc) result = -linux_error(errno);
    else {
        LinuxStat *out = (LinuxStat *)(uintptr_t)(nr == NR_newfstatat ?
            SYS_ARG2(r) : SYS_ARG1(r));
        copy_stat(out, &st);
        result = 0;
    }
    return result;
}

static long
sys_statfs(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    struct statvfs st;
    int rc = nr == NR_statfs ?
        statvfs((const char *)(uintptr_t)SYS_ARG0(r), &st) :
        fstatvfs((int)SYS_ARG0(r), &st);
    if (rc) result = -linux_error(errno);
    else {
        copy_statfs((LinuxStatfs *)(uintptr_t)SYS_ARG1(r), &st);
        result = 0;
    }
    return result;
}

static long
sys_getdents64(GuestRegs *r)
{
    return linux_getdents((int)SYS_ARG0(r),
        (void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r));
}

static int syscall_port_start(void);

// the mapping the guest's stack is in, its registers saved there too when a syscall came in on that stack
typedef struct {
    mach_vm_address_t at;
    mach_vm_size_t size;
    // marked for sharing here, a MAP_SHARED mapping is so by itself
    int lent;
    uintptr_t low;
    size_t saved;
} SharedStack;

// CLONE_VM: the next child gets the guest's stack itself and not a copy. That is where a vfork's caller looks for what
// the child wrote, posix_spawn's error among it. The rest of the memory is still a copy
static void
stack_share(const GuestRegs *r, SharedStack *s)
{
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    uintptr_t sp = GUEST_SP(r) - 1, here = (uintptr_t)__builtin_frame_address(0), regs = (uintptr_t)r;

    s->at = sp, s->size = 0;
    if (mach_vm_region(mach_task_self(), &s->at, &s->size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count,
            &object) != KERN_SUCCESS || s->at > sp || (here >= s->at && here < s->at + s->size))
        return;
    if (object != MACH_PORT_NULL)
        mach_port_deallocate(mach_task_self(), object);
    if (info.inheritance != VM_INHERIT_SHARE) {
        s->lent = 1;
        futex_lend(s->at, s->size);
        if (vm_inherit(mach_task_self(), s->at, s->size, VM_INHERIT_SHARE) != KERN_SUCCESS)
            return;
    }
    if (regs < s->at || regs >= s->at + s->size)
        return;
#ifdef ELFTRANS_GUEST_ARM64
    s->low = r->fpstate;
#else
    s->low = r->xsave;
#endif
    // below the registers and the vector state are the frames of elftrans_dispatch and elftrans_on_stack
    s->low = s->low - 512 > s->at ? s->low - 512 : s->at;
    s->saved = regs + sizeof(*r) - s->low;
}

static void
stack_unshare(const SharedStack *s)
{
    if (!s->lent)
        return;
    vm_inherit(mach_task_self(), s->at, s->size, VM_INHERIT_COPY);
    futex_lend(0, 0);
}

// the end of a pipe that a vfork's child holds until it runs another program or is gone
static int vfork_gate = -1;

// a new process: the host's fork on the guest's own thread, the child returns 0 here with the parent's registers.
// CLONE_VM with CLONE_VFORK (glibc's vfork and posix_spawn) is a fork that shares the stack and is waited for
static long
linux_fork(GuestRegs *r, const CloneRequest *want)
{
    // the exit signal, then CLONE_VM, FS, PIDFD, VFORK, SETTLS, PARENT_SETTID, CHILD_CLEARTID, CHILD_SETTID and
    // CLEAR_SIGHAND
    const uint64_t allowed = 0xffUL | 0x100 | 0x200 | 0x80000 | 0x1000 | 0x4000 | 0x100000 | 0x200000 | 0x1000000 | 0x100000000 | 0x7e020000;
    uint64_t flags = want->flags;
    int *child_tid = want->child_tid, gate[2] = { -1, -1 };
    SharedStack shared = {0};
    pid_t pid;

    if ((flags & ~allowed) || ((flags & 0xff) && (flags & 0xff) != 17) || ((flags & 0x100) && !(flags & 0x4000)))
        return -22;
    // its directories are the parent's too, which has to be waiting to take them over
    if ((flags & 0x200) && (!(flags & 0x4000) || (flags & 0x20000)))
        return -22;
    long refused = ns_check(flags);
    if (refused)
        return refused;
    void *directories = flags & 0x200 ? ns_share_fs() : NULL;
    if ((flags & 0x200) && !directories)
        return -12;
    pthread_mutex_lock(&sites_lock);
    // made and closed again under the lock, the child of another thread's fork would hold it open too
    if (flags & 0x4000) {
        if (pipe(gate)) {
            int error = errno;

            pthread_mutex_unlock(&sites_lock);
            if (directories)
                ns_take_fs(directories);
            return -linux_error(error);
        }
        for (int i = 0; i < 2; i++) {
            gate[i] = fds_hide(gate[i]);
            fcntl(gate[i], F_SETFD, FD_CLOEXEC);
        }
    }
    if (flags & 0x100)
        stack_share(r, &shared);
    // the child returns to the guest over the saved registers and its calls overwrite them
    char saved[shared.saved + 1];
    memcpy(saved, (const void *)shared.low, shared.saved);
    ns_fork_prepare();
    procfs_fork_prepare();
    elftrans_convert_fork_prepare();
    events_fork_prepare();
    futex_fork_prepare();
    signals_fork_prepare();
#ifdef ELFTRANS_COMPAT32
    compat32_fork_prepare();
#endif
    pid = fork();
#ifdef ELFTRANS_COMPAT32
    int fork_error = errno;
    compat32_fork_done(!pid);
    errno = fork_error;
#endif
    if (pid) {
        int error = errno;

        signals_fork_parent();
        futex_fork_parent();
        events_fork_parent();
        elftrans_convert_fork_done(0);
        procfs_fork_done(0);
        ns_fork_done();
        stack_unshare(&shared);
        close(gate[1]);
        pthread_mutex_unlock(&sites_lock);
        if (pid < 0) {
            close(gate[0]);
            if (directories)
                ns_take_fs(directories);
            return -linux_error(error);
        }
        ns_forked(flags, pid);
        if ((flags & 0x100000) && want->parent_tid)
            *want->parent_tid = pid;
        if ((flags & 0x1000) && want->pidfd) {
            long fd = events_pidfd_open(pid, 0);

            // too late to take the child back, and -1 is no descriptor to anyone
            *want->pidfd = fd < 0 ? -1 : (int)fd;
        }
        if (flags & 0x4000) {
            char none;

            // only a signal that ends the process ends this wait, as on Linux
            while (read(gate[0], &none, 1) < 0 && errno == EINTR) {
            }
            close(gate[0]);
            memcpy((void *)shared.low, saved, shared.saved);
        }
        if (directories)
            ns_take_fs(directories);
        return pid;
    }
    // the child: the only thread, its waiters and the syscall server stayed with the parent
    guest_tid = getpid();
    signals_fork_child(guest_tid);
    if (flags & 0x100000000)
        signals_clear_handlers();
    elftrans_convert_fork_done(1);
    procfs_fork_done(1);
    ns_fork_done();
    // the namespaces it asked for are the child's
    ns_enter(flags);
    ns_forked(flags, 0);
    ns_shared_fs(directories);
    stack_unshare(&shared);
    // the child of a vfork's child does not hold up the first parent
    close(vfork_gate);
    close(gate[0]);
    vfork_gate = gate[1];
    events_fork_child();
    netlink_fork_child();
    inotify_fork_child();
    sysv_fork_child();
    timers_fork_child();
    procpeer_start();
    futex_fork_child();
    pthread_mutex_unlock(&sites_lock);
    guest_robust_head = NULL;
    guest_clear_tid = (flags & 0x200000) ? child_tid : NULL;
    if ((flags & 0x1000000) && child_tid)
        *child_tid = ns_pid(guest_tid);
#ifdef ELFTRANS_FEX
    if (set_fs_base(flags & 0x80000 ? want->tls : guest_fs_base))
        _exit(126);
#else
    if (syscall_port_start() || signal_stack())
        _exit(126);
#ifdef ELFTRANS_COMPAT32
    if (elftrans_guest32) {
        compat32_robust_head = 0;
        if ((flags & 0x80000) && compat32_set_thread_area((LinuxUserDesc *)want->tls))
            _exit(126);
    } else
#endif
    if (set_fs_base(flags & 0x80000 ? want->tls : guest_fs_base))
        _exit(126);
#endif
    if (want->stack)
        GUEST_SP(r) = want->stack;
    return 0;
}

// a structure the guest passes with its size, as calls such as clone3 take them: shorter is an older one whose missing
// fields are zero, longer is fine while what is not known here is zero
long
guest_struct(void *out, size_t known, size_t least, const void *guest, size_t size)
{
    const uint8_t *in = guest;

    if (size < least)
        return -22;
    if (size > 4096)
        return -7;
    if (!guest)
        return -14;
    for (size_t i = known; i < size; i++)
        if (in[i])
            return -7;
    memset(out, 0, known);
    memcpy(out, in, size < known ? size : known);
    return 0;
}

static long
clone_request(GuestRegs *r, const CloneRequest *want)
{
    return !(want->flags & 0x100) || (want->flags & 0x4000) ? linux_fork(r, want) : linux_clone(r, want);
}

static long
sys_clone(GuestRegs *r)
{
    CloneRequest want = { .flags = (uint32_t)SYS_ARG0(r), .stack = SYS_ARG1(r),
        .parent_tid = (int *)(uintptr_t)SYS_ARG2(r), .pidfd = (int *)(uintptr_t)SYS_ARG2(r) };

#ifdef ELFTRANS_GUEST_ARM64
    // AArch64 uses CONFIG_CLONE_BACKWARDS: (flags, stack, ptid, tls, ctid)
    want.tls = SYS_ARG3(r), want.child_tid = (int *)(uintptr_t)SYS_ARG4(r);
#else
    want.child_tid = (int *)(uintptr_t)SYS_ARG3(r), want.tls = SYS_ARG4(r);
#endif
    // the pidfd goes where the parent's tid would
    if ((want.flags & 0x1000) && (want.flags & 0x100000))
        return -22;
    return clone_request(r, &want);
}

static long
clone3_request(GuestRegs *r, const void *guest, size_t size)
{
    struct {
        uint64_t flags, pidfd, child_tid, parent_tid, exit_signal, stack, stack_size, tls, set_tid, set_tid_size, cgroup;
    } args;
    long error = guest_struct(&args, sizeof(args), 64, guest, size);

    if (error)
        return error;
    // the low byte and CLONE_DETACHED belong to clone alone, a stack comes with its size, threads have no exit signal
    if ((args.flags & (0xff | 0x400000)) || args.exit_signal > 64 || !args.stack != !args.stack_size ||
        ((args.flags & (0x10000 | 0x8000)) && args.exit_signal) || !args.set_tid != !args.set_tid_size)
        return -22;
    // a tid of the caller's choice takes a privilege nobody has here, and there are no cgroups to start in
    if (args.set_tid)
        return -1;
    if (args.flags & 0x200000000)
        return -95;
    CloneRequest want = { args.flags | args.exit_signal, args.stack + args.stack_size, args.tls,
        (int *)(uintptr_t)args.parent_tid, (int *)(uintptr_t)args.child_tid, (int *)(uintptr_t)args.pidfd };
    return clone_request(r, &want);
}

static long
sys_clone3(GuestRegs *r)
{
    return clone3_request(r, (const void *)(uintptr_t)SYS_ARG0(r), (size_t)SYS_ARG1(r));
}

static long
sys_fork(GuestRegs *r)
{
    // vfork is CLONE_VM and CLONE_VFORK
    CloneRequest want = { .flags = (long)SYS_NR(r) == NR_vfork ? 0x4100 | 17 : 17 };

    return linux_fork(r, &want);
}

// a wait status as Linux encodes it: the same layout, Linux's signal numbers
static int
linux_wait_status(int status)
{
    if (WIFEXITED(status))
        return (WEXITSTATUS(status) & 0xff) << 8;
    if (WIFSIGNALED(status))
        return signals_linux_number(WTERMSIG(status)) | (WCOREDUMP(status) ? 0x80 : 0);
    if (WIFSTOPPED(status))
        return (signals_linux_number(WSTOPSIG(status)) << 8) | 0x7f;
    return 0xffff;
}

// Linux's rusage: timevals of two longs, where Darwin's microseconds are an int
static void
copy_rusage(void *out, const struct rusage *in)
{
    long *w = out;

    w[0] = in->ru_utime.tv_sec, w[1] = in->ru_utime.tv_usec;
    w[2] = in->ru_stime.tv_sec, w[3] = in->ru_stime.tv_usec;
    // the peak in kilobytes, Darwin counts bytes
    w[4] = in->ru_maxrss / 1024, w[5] = in->ru_ixrss, w[6] = in->ru_idrss, w[7] = in->ru_isrss;
    w[8] = in->ru_minflt, w[9] = in->ru_majflt, w[10] = in->ru_nswap, w[11] = in->ru_inblock;
    w[12] = in->ru_oublock, w[13] = in->ru_msgsnd, w[14] = in->ru_msgrcv, w[15] = in->ru_nsignals;
    w[16] = in->ru_nvcsw, w[17] = in->ru_nivcsw;
}

// four counts of 1/100 s, the process's own and its children's, and the time since some point in the past
static long
sys_times(GuestRegs *r)
{
    int64_t *out = (int64_t *)(uintptr_t)SYS_ARG0(r);
    struct rusage own, children;
    struct timespec now;

    if (getrusage(RUSAGE_SELF, &own) || getrusage(RUSAGE_CHILDREN, &children))
        return -linux_error(errno);
    if (out) {
        out[0] = own.ru_utime.tv_sec * 100 + own.ru_utime.tv_usec / 10000;
        out[1] = own.ru_stime.tv_sec * 100 + own.ru_stime.tv_usec / 10000;
        out[2] = children.ru_utime.tv_sec * 100 + children.ru_utime.tv_usec / 10000;
        out[3] = children.ru_stime.tv_sec * 100 + children.ru_stime.tv_usec / 10000;
    }
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec * 100 + now.tv_nsec / 10000000;
}

static long
sys_wait4(GuestRegs *r)
{
    int linux_options = (int)SYS_ARG2(r), options = 0, status = 0;
    int *out = (int *)(uintptr_t)SYS_ARG1(r);
    struct rusage ru;
    pid_t pid;

    // WNOHANG, WUNTRACED and WCONTINUED, __WNOTHREAD, __WALL and __WCLONE mean nothing without thread processes
    if (linux_options & ~(1 | 2 | 8 | 0x20000000 | 0x40000000 | (int)0x80000000))
        return -22;
    options = (linux_options & 1 ? WNOHANG : 0) | (linux_options & 2 ? WUNTRACED : 0) |
        (linux_options & 8 ? WCONTINUED : 0);
    do
        pid = wait4((pid_t)SYS_ARG0(r), &status, options, &ru);
    while (pid > 0 && elftrans_take_converter(pid, status));
    if (pid < 0)
        return -linux_error(errno);
    if (pid && out)
        *out = linux_wait_status(status);
    if (pid && SYS_ARG3(r))
        copy_rusage((void *)(uintptr_t)SYS_ARG3(r), &ru);
    return pid;
}

static long
sys_waitid(GuestRegs *r)
{
    int linux_options = (int)SYS_ARG3(r), options;
    int32_t *info = (int32_t *)(uintptr_t)SYS_ARG2(r);
    siginfo_t si;

    // P_ALL, P_PID and P_PGID have the same numbers, P_PIDFD is 3
    idtype_t type = (idtype_t)SYS_ARG0(r);
    id_t id = (id_t)SYS_ARG1(r);
    int nonblocking = 0;
    if (SYS_ARG0(r) > 3 || (linux_options & ~(1 | 2 | 4 | 8 | 0x1000000)) || !(linux_options & (2 | 4 | 8)))
        return -22;
    options = (linux_options & 1 ? WNOHANG : 0) | (linux_options & 2 ? WSTOPPED : 0) |
        (linux_options & 4 ? WEXITED : 0) | (linux_options & 8 ? WCONTINUED : 0) |
        (linux_options & 0x1000000 ? WNOWAIT : 0);
    if (SYS_ARG0(r) == 3) {
        int fd = (int)SYS_ARG1(r), ended, pid = events_pidfd(fd, &ended);
        if (pid < 0)
            return -9;
        nonblocking = !(options & WNOHANG) && (fcntl(fd, F_GETFL) & O_NONBLOCK);
        type = P_PID, id = (id_t)pid;
        if (nonblocking)
            options |= WNOHANG;
    }
    for (;;) {
        memset(&si, 0, sizeof(si));
        if (waitid(type, id, &si, options))
            return -linux_error(errno);
        if (!si.si_pid || elftrans_guest_child(si.si_pid))
            break;
        // elfaot, which prepare_aot waits for itself
        int status;
        pid_t pid = waitpid(si.si_pid, &status, options & WNOWAIT ? WNOHANG : 0);
        if (pid > 0)
            elftrans_take_converter(pid, status);
        else if (!(options & WNOWAIT))
            elftrans_take_converter(si.si_pid, si.si_code == CLD_EXITED ? si.si_status << 8 : 1);
    }
    if (nonblocking && !si.si_pid)
        return -11;
    if (info) {
        // signo, errno, code, then the child's pid, uid and status, nothing waited for (WNOHANG) leaves it zero
        memset(info, 0, 128);
        if (si.si_pid) {
            info[0] = 17, info[2] = si.si_code, info[4] = si.si_pid, info[5] = (int32_t)si.si_uid;
            info[6] = si.si_code == CLD_EXITED ? si.si_status : signals_linux_number(si.si_status);
        }
    }
    if (SYS_ARG4(r))
        memset((void *)(uintptr_t)SYS_ARG4(r), 0, 144);
    return 0;
}

// a Linux program goes through elftrans again with the guest's argv[0], mask and ignored signals, the rest runs
// as it is, and the guest's thread pointer and syscall port come back when an exec fails
static long linux_execve_depth(int dirfd, const char *path, char *const *argv, char *const *envp, int depth);

static long
linux_execve(int dirfd, const char *path, char *const *argv, char *const *envp)
{
    return linux_execve_depth(dirfd, path, argv, envp, 0);
}

// a script whose #! interpreter is a Linux ELF: Darwin's kernel would hand that ELF to its own loader and fail
// with ENOEXEC, so the interpreter line is read here as Linux reads it (the first 256 bytes, one optional
// argument) and the interpreter runs through elftrans with the script's path after it. 1 when the file is
// such a script and *result is the exec's outcome, 0 when it is anything else
static int
linux_execve_script(const char *path, const char *name, const char *head, size_t len, char *const *argv, char *const *envp,
    int depth, long *result)
{
    char line[257], *interp, *arg = NULL, *end, magic[4];
    int argc = 0, fd, elf;

    if (len < 3 || head[0] != '#' || head[1] != '!')
        return 0;
    memcpy(line, head + 2, len - 2);
    line[len - 2] = 0;
    if ((end = strchr(line, '\n')))
        *end = 0;
    for (interp = line; *interp == ' ' || *interp == '\t'; interp++)
        ;
    for (end = interp; *end && *end != ' ' && *end != '\t'; end++)
        ;
    if (*end) {
        *end++ = 0;
        while (*end == ' ' || *end == '\t')
            end++;
        // the rest of the line is one argument, trailing blanks removed
        size_t n = strlen(end);
        while (n && (end[n - 1] == ' ' || end[n - 1] == '\t' || end[n - 1] == '\r'))
            end[--n] = 0;
        if (n)
            arg = end;
    }
    if (!*interp)
        return 0;
    if (access(path, X_OK)) {
        *result = -13;
        return 1;
    }
    char host[PATH_MAX];
    if ((fd = open(ns_path(AT_FDCWD, interp, 0, host) > 0 ? host : interp, O_RDONLY | O_CLOEXEC)) < 0)
        return 0;
    elf = read(fd, magic, 4) == 4 && !memcmp(magic, "\177ELF", 4);
    close(fd);
    // a Darwin interpreter, or a script interpreting a script, is left to the kernel as before
    if (!elf && !(magic[0] == '#' && magic[1] == '!'))
        return 0;
    if (depth >= 4) {
        *result = -40;
        return 1;
    }
    while (argv && argv[argc])
        argc++;
    char **args = calloc((size_t)argc + 4, sizeof(*args));
    if (!args) {
        *result = -12;
        return 1;
    }
    int n = 0;
    args[n++] = interp;
    if (arg)
        args[n++] = arg;
    args[n++] = (char *)name;
    for (int i = 1; i < argc; i++)
        args[n++] = argv[i];
    args[n] = NULL;
    *result = linux_execve_depth(AT_FDCWD, interp, args, envp, depth + 1);
    free(args);
    return 1;
}

static long
linux_execve_depth(int dirfd, const char *path, char *const *argv, char *const *envp, int depth)
{
    char full[PATH_MAX], magic[256];
    int fd, elf, argc = 0;
    ssize_t got;
    long script_result;
    uint64_t fs = guest_fs_base;
    mach_port_t self = mach_task_self();

    if (!path)
        return -14;
    // in a mount namespace path becomes the host's, and name is what the program is told
    char host[PATH_MAX], called[PATH_MAX];
    const char *name = path;
    long found = ns_path(dirfd, path, 0, host);
    if (found < 0)
        return found;
    if (found) {
        if (path[0] != '/' && dirfd != AT_FDCWD)
            ns_name_at(dirfd, path, called, sizeof(called)), name = called;
        path = host;
    }
    if (path[0] != '/' && dirfd != AT_FDCWD) {
        char dir[PATH_MAX];

        if (fcntl(dirfd, F_GETPATH, dir) < 0 || snprintf(full, sizeof(full), "%s/%s", dir, path) >= (int)sizeof(full))
            return -9;
        path = full;
    }
    // /proc/self/exe and /proc/self/fd/N are links only elftrans knows
    char link[PATH_MAX];
    long target;
    if (procfs_readlink(path, link, sizeof(link) - 1, &target)) {
        if (target < 0)
            return target;
        link[target] = 0;
        name = strcpy(called, link);
        // the link says what the guest calls it
        if (ns_active() && (ns_fd_link(path, host) || !strcmp(link, ns_exe() ? ns_exe() : ""))) {
            if (!ns_fd_link(path, host))
                strcpy(host, guest_exe);
            path = host;
        } else {
            path = link;
        }
    } else if (!found) {
        name = path;
    }
    struct stat st;
    if (stat(path, &st))
        return -linux_error(errno);
    if (!S_ISREG(st.st_mode) || access(path, X_OK))
        return -13;
    if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
        return -linux_error(errno);
    got = read(fd, magic, sizeof(magic));
    elf = got >= 4 && !memcmp(magic, "\177ELF", 4);
    close(fd);
    if (!elf && got > 0 && linux_execve_script(path, name, magic, (size_t)got, argv, envp, depth, &script_result))
        return script_result;
    while (argv && argv[argc])
        argc++;

    char **args = NULL, *epolls = NULL, *spaces = NULL;
    if (elf) {
        char mask[24], ignored[24];

        if (!(args = calloc((size_t)argc + 14, sizeof(*args))))
            return -12;
        snprintf(mask, sizeof(mask), "%llx", (unsigned long long)signals_mask());
        snprintf(ignored, sizeof(ignored), "%llx", (unsigned long long)signals_ignored());
        int n = 0;
        args[n++] = elftrans_self, args[n++] = "--exec";
        args[n++] = "--argv0", args[n++] = argc ? argv[0] : (char *)name;
        args[n++] = "--sigmask", args[n++] = strdup(mask), args[n++] = "--sigign", args[n++] = strdup(ignored);
        if ((epolls = events_exec_state()))
            args[n++] = "--epoll", args[n++] = epolls;
        if ((spaces = ns_exec_state(name)))
            args[n++] = "--ns", args[n++] = spaces;
        args[n++] = (char *)path;
        for (int i = 1; i < argc; i++)
            args[n++] = argv[i];
        args[n] = NULL;
    }
    // elftrans's own settings go with it into a Linux program, whatever environment the guest passes
    char **env = (char **)envp;
    if (elf) {
        extern char **environ;
        size_t guest_count = 0, own_count = 0;

        while (envp && envp[guest_count])
            guest_count++;
        for (char **e = environ; *e; e++)
            own_count += !strncmp(*e, "ELFTRANS_", 9);
        if ((env = calloc(guest_count + own_count + 1, sizeof(*env)))) {
            size_t n = 0;
            for (char **e = environ; *e; e++)
                if (!strncmp(*e, "ELFTRANS_", 9))
                    env[n++] = *e;
            for (size_t i = 0; i < guest_count; i++) {
                if (!strncmp(envp[i], "ELFTRANS_", 9))
                    continue;
                // DYLD_ variables are the guest's, for the Darwin programs it runs: the host's dyld would apply them
                // to elftrans itself on the way, so they travel under another name and main gives them back
                char *hidden = NULL;
                if (!strncmp(envp[i], "DYLD_", 5) && (hidden = malloc(strlen(envp[i]) + sizeof(GUEST_DYLD))))
                    sprintf(hidden, GUEST_DYLD "%s", envp[i] + 5);
                env[n++] = hidden ? hidden : envp[i];
            }
            env[n] = NULL;
        } else {
            env = (char **)envp;
        }
    }
    set_fs_base(0);
    task_set_exception_ports(self, EXC_MASK_SYSCALL, MACH_PORT_NULL, EXCEPTION_DEFAULT, THREAD_STATE_NONE);
    fds_exec(1);
    sysv_exec(1);
    procfs_cleanup(0);
    ns_exec(elf);
    execve(elf ? elftrans_self : path, elf ? args : argv, env);
    if (env != (char **)envp)
        free(env);

    int error = errno;
    ns_exec(0);
    sysv_exec(0);
    fds_exec(0);
#ifndef ELFTRANS_FEX
#ifdef ELFTRANS_GUEST_ARM64
    task_set_exception_ports(self, EXC_MASK_SYSCALL, syscall_port, EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES,
        ARM_THREAD_STATE64);
#else
    task_set_exception_ports(self, EXC_MASK_SYSCALL, syscall_port, EXCEPTION_STATE | MACH_EXCEPTION_CODES,
        x86_THREAD_STATE64);
#endif
#endif
    set_fs_base(fs);
    free(epolls);
    free(spaces);
    free(args);
    return -linux_error(error);
}

static long
sys_execve(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);

    if (nr == NR_execve)
        return linux_execve(AT_FDCWD, (const char *)(uintptr_t)SYS_ARG0(r), (char *const *)(uintptr_t)SYS_ARG1(r),
            (char *const *)(uintptr_t)SYS_ARG2(r));
    // an empty path with AT_EMPTY_PATH (0x1000) is the file behind the descriptor, AT_SYMLINK_NOFOLLOW is 0x100
    if (SYS_ARG4(r) & ~0x1100UL)
        return -22;
    const char *at_path = (const char *)(uintptr_t)SYS_ARG1(r);
    if (at_path && !*at_path) {
        char file[PATH_MAX];
        if (!(SYS_ARG4(r) & 0x1000))
            return -2;
        if (fcntl((int)SYS_ARG0(r), F_GETPATH, file) < 0)
            return -linux_error(errno);
        ns_guest_name(file, sizeof(file));
        return linux_execve(AT_FDCWD, file, (char *const *)(uintptr_t)SYS_ARG2(r),
            (char *const *)(uintptr_t)SYS_ARG3(r));
    }
    return linux_execve((int)SYS_ARG0(r) == -100 ? AT_FDCWD : (int)SYS_ARG0(r), (const char *)(uintptr_t)SYS_ARG1(r),
        (char *const *)(uintptr_t)SYS_ARG2(r), (char *const *)(uintptr_t)SYS_ARG3(r));
}

static long
sys_futex(GuestRegs *r)
{
    if (!guest_tid) guest_tid = getpid();
    return linux_futex((int *)(uintptr_t)SYS_ARG0(r),
        (int)SYS_ARG1(r), (int)SYS_ARG2(r),
        (const struct timespec *)(uintptr_t)SYS_ARG3(r),
        (uint32_t)SYS_ARG5(r), (int *)(uintptr_t)SYS_ARG4(r), ns_pid(guest_tid));
}



static long
sys_set_robust_list(GuestRegs *r)
{
    long result = -38;
    if (!SYS_ARG0(r) || SYS_ARG1(r) != sizeof(LinuxRobustHead))
        result = -22;
    else {
        guest_robust_head = (LinuxRobustHead *)(uintptr_t)SYS_ARG0(r);
        result = 0;
    }
    return result;
}

static long
sys_get_robust_list(GuestRegs *r)
{
    long result = -38;
    int pid = (int)SYS_ARG0(r);
    if (pid && pid != guest_tid) result = -3;
    else if (!SYS_ARG1(r) || !SYS_ARG2(r)) result = -14;
    else {
        *(uintptr_t *)(uintptr_t)SYS_ARG1(r) =
            (uintptr_t)guest_robust_head;
        *(size_t *)(uintptr_t)SYS_ARG2(r) = sizeof(LinuxRobustHead);
        result = 0;
    }
    return result;
}

static long
sys_prlimit64(GuestRegs *r)
{
    return linux_prlimit64((int)SYS_ARG0(r), (int)SYS_ARG1(r),
        (const LinuxRlimit *)(uintptr_t)SYS_ARG2(r),
        (LinuxRlimit *)(uintptr_t)SYS_ARG3(r));
}

static long
sys_rseq(GuestRegs *r)
{
    (void)r;
    return -38;
}

static long
sys_socket(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    int linux_type = (int)SYS_ARG1(r);
    int type = socket_type(linux_type);
    if (nr == NR_socket)
        return net_socket((int)SYS_ARG0(r), linux_type, (int)SYS_ARG2(r));
    if ((int)SYS_ARG0(r) != 1 || type < 0 || SYS_ARG2(r))
        result = -97;
    else {
        int pair[2];
        if (socketpair(AF_UNIX, type, 0, pair))
            result = -linux_error(errno);
        else if (socket_flags(pair[0], linux_type) < 0) {
            close(pair[1]);
            result = -linux_error(errno);
        } else if (socket_flags(pair[1], linux_type) < 0) {
            close(pair[0]);
            result = -linux_error(errno);
        } else {
            int *output = (int *)(uintptr_t)SYS_ARG3(r);
            if ((linux_type & 0xf) == 5) net_mark_seqpacket(pair[0]), net_mark_seqpacket(pair[1]);
            output[0] = pair[0];
            output[1] = pair[1];
            result = 0;
        }
    }
    return result;
}

static long
sys_connect(GuestRegs *r)
{
    // connect (42) and bind (49) take the same arguments
    return net_bind_connect((int)SYS_ARG0(r), (const void *)(uintptr_t)SYS_ARG1(r), (uint32_t)SYS_ARG2(r), (long)SYS_NR(r) == NR_connect);
}

static long
sys_listen(GuestRegs *r)
{
    return listen((int)SYS_ARG0(r), (int)SYS_ARG1(r)) ? -linux_error(errno) : 0;
}

static long
sys_accept(GuestRegs *r)
{
    return net_accept((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r), (uint32_t *)(uintptr_t)SYS_ARG2(r),
        (long)SYS_NR(r) == NR_accept4 ? (int)SYS_ARG3(r) : 0);
}

static long
sys_sockname(GuestRegs *r)
{
    return net_name((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r), (uint32_t *)(uintptr_t)SYS_ARG2(r), (long)SYS_NR(r) == NR_getpeername);
}

static long
sys_sendto(GuestRegs *r)
{
    return net_sendto((int)SYS_ARG0(r), (const void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r), (int)SYS_ARG3(r),
        (const void *)(uintptr_t)SYS_ARG4(r), (uint32_t)SYS_ARG5(r));
}

static long
sys_recvfrom(GuestRegs *r)
{
    return net_recvfrom((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r), (int)SYS_ARG3(r),
        (void *)(uintptr_t)SYS_ARG4(r), (uint32_t *)(uintptr_t)SYS_ARG5(r));
}

static long
sys_shutdown(GuestRegs *r)
{
    return shutdown((int)SYS_ARG0(r), (int)SYS_ARG1(r)) ? -linux_error(errno) : 0;
}

// a guest timespec as nanoseconds, -1 for none and -22 for one out of range
static int64_t
timespec_ns(const struct timespec *ts)
{
    if (!ts)
        return -1;
    if (ts->tv_sec < 0 || ts->tv_nsec < 0 || ts->tv_nsec >= 1000000000)
        return -22;
    // longer than 292 years is for ever
    if (ts->tv_sec > INT64_MAX / 1000000000 - 1)
        return -1;
    return (int64_t)ts->tv_sec * 1000000000 + ts->tv_nsec;
}

// what is left of a pselect6's or ppoll's time goes back to the caller, whose select counts on it. A timespec in
// read-only memory stays as it is, which is no error
static void
timespec_left(uint64_t address, int64_t timeout, uint64_t before)
{
    uint64_t took = clock_gettime_nsec_np(CLOCK_MONOTONIC) - before;
    uint64_t left = took < (uint64_t)timeout ? (uint64_t)timeout - took : 0;
    struct timespec ts = { (time_t)(left / 1000000000), (long)(left % 1000000000) };

    if (address && timeout > 0)
        mach_vm_write(mach_task_self(), address, (vm_offset_t)(uintptr_t)&ts, sizeof(ts));
}

static long
sys_epoll(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    int64_t timeout;

    switch (nr) {
#ifndef ELFTRANS_GUEST_ARM64
    case NR_epoll_create:
        return (int)SYS_ARG0(r) <= 0 ? -22 : events_epoll_create(0);
#endif
    case NR_epoll_create1:
        return events_epoll_create((int)SYS_ARG0(r));
    case NR_epoll_ctl:
        return events_epoll_ctl((int)SYS_ARG0(r), (int)SYS_ARG1(r), (int)SYS_ARG2(r), (const void *)(uintptr_t)SYS_ARG3(r));
    case NR_epoll_pwait2:
        // epoll_pwait2: a timespec
        timeout = timespec_ns((const struct timespec *)(uintptr_t)SYS_ARG3(r));
        if (timeout == -22) return -22;
        return events_epoll_wait((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r), (int)SYS_ARG2(r), timeout,
            (const uint64_t *)(uintptr_t)SYS_ARG4(r));
    default:
        // epoll_wait and epoll_pwait: milliseconds, -1 for none
        timeout = (int)SYS_ARG3(r) < 0 ? -1 : (int64_t)(int)SYS_ARG3(r) * 1000000;
        return events_epoll_wait((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r), (int)SYS_ARG2(r), timeout,
            nr == NR_epoll_pwait ? (const uint64_t *)(uintptr_t)SYS_ARG4(r) : NULL);
    }
}

static long
sys_eventfd(GuestRegs *r)
{
    return events_eventfd((unsigned)SYS_ARG0(r), (long)SYS_NR(r) == NR_eventfd2 ? (int)SYS_ARG1(r) : 0);
}

static long
sys_signalfd(GuestRegs *r)
{
    return events_signalfd((int)SYS_ARG0(r), (const void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r),
        (long)SYS_NR(r) == NR_signalfd4 ? (int)SYS_ARG3(r) : 0);
}

static long
sys_timerfd(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);

    if (nr == NR_timerfd_create)
        return events_timerfd_create((int)SYS_ARG0(r), (int)SYS_ARG1(r));
    if (nr == NR_timerfd_settime)
        return events_timerfd_settime((int)SYS_ARG0(r), (int)SYS_ARG1(r), (const void *)(uintptr_t)SYS_ARG2(r),
            (void *)(uintptr_t)SYS_ARG3(r));
    return events_timerfd_gettime((int)SYS_ARG0(r), (void *)(uintptr_t)SYS_ARG1(r));
}

static long
sys_select(GuestRegs *r)
{
    int64_t timeout;
    const uint64_t *mask = NULL;

    if ((long)SYS_NR(r) == NR_select) {
        struct { long sec, usec; } *tv = (void *)(uintptr_t)SYS_ARG4(r);

        if (tv && (tv->sec < 0 || tv->usec < 0 || tv->usec >= 1000000))
            return -22;
        timeout = tv ? (int64_t)guest_ns(tv->sec, tv->usec * 1000) : -1;
        uint64_t before = clock_gettime_nsec_np(CLOCK_MONOTONIC);
        long ready = events_select((int)SYS_ARG0(r), (uint64_t *)(uintptr_t)SYS_ARG1(r),
            (uint64_t *)(uintptr_t)SYS_ARG2(r), (uint64_t *)(uintptr_t)SYS_ARG3(r), timeout, NULL);
        if (tv && ready != -22 && ready != -9) {
            // what is left of the time, as Linux's select leaves it there
            uint64_t took = clock_gettime_nsec_np(CLOCK_MONOTONIC) - before;
            uint64_t left = took < (uint64_t)timeout ? (uint64_t)timeout - took : 0;
            tv->sec = (long)(left / 1000000000), tv->usec = (long)(left % 1000000000 / 1000);
        }
        return ready;
    } else {
        // pselect6: a timespec, then the signal mask to wait under
        const struct { const uint64_t *set; size_t size; } *sig = (const void *)(uintptr_t)SYS_ARG5(r);
        timeout = timespec_ns((const struct timespec *)(uintptr_t)SYS_ARG4(r));
        if (timeout == -22) return -22;
        if (sig && sig->set) {
            if (sig->size != sizeof(uint64_t)) return -22;
            mask = sig->set;
        }
    }
    uint64_t before = clock_gettime_nsec_np(CLOCK_MONOTONIC);
    long ready = events_select((int)SYS_ARG0(r), (uint64_t *)(uintptr_t)SYS_ARG1(r), (uint64_t *)(uintptr_t)SYS_ARG2(r),
        (uint64_t *)(uintptr_t)SYS_ARG3(r), timeout, mask);
    timespec_left(SYS_ARG4(r), timeout, before);
    return ready;
}

static long
sys_sendmsg(GuestRegs *r)
{
    return linux_sendmsg((int)SYS_ARG0(r),
        (const LinuxMsgHdr *)(uintptr_t)SYS_ARG1(r), (int)SYS_ARG2(r));
}

static long
sys_recvmsg(GuestRegs *r)
{
    return linux_recvmsg((int)SYS_ARG0(r),
        (LinuxMsgHdr *)(uintptr_t)SYS_ARG1(r), (int)SYS_ARG2(r));
}

// Linux's struct mmsghdr: a message header, then the byte count, padded to 64
typedef struct {
    LinuxMsgHdr header;
    uint32_t length, padding;
} LinuxMmsgHdr;

_Static_assert(sizeof(LinuxMmsgHdr) == 64, "Linux struct mmsghdr");

// sendmmsg and recvmmsg one message at a time: what went through before an error counts, as Linux reports it
static long
sys_mmsg(GuestRegs *r)
{
    int receiving = (long)SYS_NR(r) == NR_recvmmsg, flags = (int)SYS_ARG3(r);
    LinuxMmsgHdr *v = (LinuxMmsgHdr *)(uintptr_t)SYS_ARG1(r);
    unsigned n = (unsigned)SYS_ARG2(r), done = 0;

    if (n > 1024)
        n = 1024;
    for (; done < n; done++) {
        long got = receiving ? linux_recvmsg((int)SYS_ARG0(r), &v[done].header, flags & ~0x10000) :
                               linux_sendmsg((int)SYS_ARG0(r), &v[done].header, flags);

        if (got < 0)
            return done ? (long)done : got;
        v[done].length = (uint32_t)got;
        // MSG_WAITFORONE: blocking only for the first message
        if (receiving && (flags & 0x10000))
            flags |= 0x40;
    }
    return done;
}

static long
sys_poll(GuestRegs *r)
{
    struct pollfd *fds = (struct pollfd *)(uintptr_t)SYS_ARG0(r);
    unsigned long count = SYS_ARG1(r);
    const uint64_t *mask = NULL;
    int64_t timeout;

    if (count > (unsigned long)sysconf(_SC_OPEN_MAX))
        return -22;
    if ((long)SYS_NR(r) == NR_ppoll) {
        timeout = timespec_ns((const struct timespec *)(uintptr_t)SYS_ARG2(r));
        if (timeout == -22) return -22;
        mask = (const uint64_t *)(uintptr_t)SYS_ARG3(r);
        if (mask && SYS_ARG4(r) != sizeof(*mask)) return -22;
        uint64_t before = clock_gettime_nsec_np(CLOCK_MONOTONIC);
        long ready = events_poll(fds, (unsigned)count, timeout, mask);
        timespec_left(SYS_ARG2(r), timeout, before);
        return ready;
    } else {
        timeout = (int)SYS_ARG2(r) < 0 ? -1 : (int64_t)(int)SYS_ARG2(r) * 1000000;
    }
    return events_poll(fds, (unsigned)count, timeout, mask);
}

static long
sys_fcntl(GuestRegs *r)
{
    return linux_fcntl((int)SYS_ARG0(r), (int)SYS_ARG1(r),
        (long)SYS_ARG2(r));
}

static long
sys_ftruncate(GuestRegs *r)
{
    return ftruncate((int)SYS_ARG0(r), (off_t)SYS_ARG1(r)) ?
        -linux_error(errno) : 0;
}

static long
sys_memfd_create(GuestRegs *r)
{
    return memfd_create_file((const char *)(uintptr_t)SYS_ARG0(r),
        (unsigned)SYS_ARG1(r));
}

static long
sys_inotify(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    void *instance;

    if (nr == NR_inotify_init1)
        return events_inotify((int)SYS_ARG0(r));
#ifndef ELFTRANS_GUEST_ARM64
    if (nr == NR_inotify_init)
        return events_inotify(0);
#endif
    if (!(instance = events_inotify_of((int)SYS_ARG0(r))))
        return fcntl((int)SYS_ARG0(r), F_GETFD) < 0 ? -9 : -22;
    if (nr == NR_inotify_rm_watch)
        return inotify_remove(instance, (int)SYS_ARG1(r));
    if (!SYS_ARG1(r))
        return -14;
    return inotify_add(instance, (const char *)(uintptr_t)SYS_ARG1(r), (uint32_t)SYS_ARG2(r));
}

static long
sys_membarrier(GuestRegs *r)
{
    long result = -38;
    if (!SYS_ARG0(r) && !SYS_ARG1(r)) result = 0;
    else result = -22;
    return result;
}

static long
sys_brk(GuestRegs *r)
{
    // the heap starts where the program ends when that range is free, as a static program's malloc expects
    if (!brk_reserved) {
        int fixed = in_guest_space(brk_base, brk_base + BRK_SIZE);
        void *region = mmap((void *)brk_base, BRK_SIZE, PROT_READ | PROT_WRITE,
            MAP_PRIVATE | MAP_ANON | (fixed ? MAP_FIXED : 0), -1, 0);
        if (region == MAP_FAILED)
            return brk_current;
        brk_base = brk_current = (uintptr_t)region;
        brk_reserved = 1;
    }
    uintptr_t requested = (uintptr_t)SYS_ARG0(r);
    if (requested >= brk_base && requested <= brk_base + BRK_SIZE) {
        // a shrink gives the whole pages past the new end back, as Linux unmaps them: grown again they read as
        // zeros, which glibc's calloc counts on for memory fresh from the heap's top
        uintptr_t keep = (requested + PAGE - 1) & ~(uintptr_t)(PAGE - 1);
        uintptr_t old_end = (brk_current + PAGE - 1) & ~(uintptr_t)(PAGE - 1);
        if (keep < old_end && mmap((void *)keep, old_end - keep, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED)
            return brk_current;
        brk_current = requested;
    }
    return brk_current;
}

static long
sys_writev(GuestRegs *r)
{
    long result = -38;
    if (net_is_seqpacket((int)SYS_ARG0(r))) {
        return net_sent((int)SYS_ARG0(r), net_seq_send((int)SYS_ARG0(r), (const struct iovec *)(uintptr_t)SYS_ARG1(r),
            (int)SYS_ARG2(r), NULL, 0, 0), 0);
    }
    void *netlink = events_netlink_of((int)SYS_ARG0(r));
    if (netlink)
        return netlink_send(netlink, (const struct iovec *)(uintptr_t)SYS_ARG1(r), (int)SYS_ARG2(r));
    struct iovec fewer[1024];
    int count = (int)SYS_ARG2(r);
    const struct iovec *iov = guest_iov((const struct iovec *)(uintptr_t)SYS_ARG1(r), &count, fewer);
    // an eventfd's count is in the first buffer
    if (count > 0 && events_write((int)SYS_ARG0(r), iov->iov_base, iov->iov_len, &result))
        return result;
    ssize_t n = writev((int)SYS_ARG0(r), iov, count);
    if (n < 0 && tty_write_closed((int)SYS_ARG0(r))) {
        const struct iovec *v = (const struct iovec *)(uintptr_t)SYS_ARG1(r);
        for (n = 0, result = 0; n < (ssize_t)SYS_ARG2(r); ++n) result += (long)v[n].iov_len;
        return result;
    }
    return net_sent((int)SYS_ARG0(r), n, 0);
}

// getrlimit is prlimit64 on the calling process with nothing new
static long sys_prlimit64(GuestRegs *r);
static long
sys_getrlimit(GuestRegs *r)
{
    GuestRegs q = *r;

    SYS_ARG0(&q) = 0, SYS_ARG1(&q) = SYS_ARG0(r), SYS_ARG2(&q) = 0, SYS_ARG3(&q) = SYS_ARG1(r);
    return sys_prlimit64(&q);
}

// setrlimit is prlimit64 on the calling process with nothing to read back
static long
sys_setrlimit(GuestRegs *r)
{
    GuestRegs q = *r;

    SYS_ARG0(&q) = 0, SYS_ARG1(&q) = SYS_ARG0(r), SYS_ARG2(&q) = SYS_ARG1(r), SYS_ARG3(&q) = 0;
    return sys_prlimit64(&q);
}

// getrusage. RUSAGE_THREAD (1) is answered with the process's
static long
sys_getrusage(GuestRegs *r)
{
    int who = (int)SYS_ARG0(r);
    long *out = (long *)(uintptr_t)SYS_ARG1(r);
    struct rusage u;

    if (who != 0 && who != -1 && who != 1) return -22;
    if (!out) return -14;
    if (getrusage(who == -1 ? RUSAGE_CHILDREN : RUSAGE_SELF, &u)) return -linux_error(errno);
    copy_rusage(out, &u);
    return 0;
}

// getgroups: the supplementary groups, 32-bit ids on both sides
static long
sys_getgroups(GuestRegs *r)
{
    gid_t *list = (gid_t *)(uintptr_t)SYS_ARG1(r);
    int count = getgroups((int)SYS_ARG0(r), list);

    for (int i = 0; ns_user() && SYS_ARG0(r) && i < count; i++)
        list[i] = ns_gid(list[i]);

    return count < 0 ? -linux_error(errno) : count;
}

// flock: the operations have the same values on Linux and Darwin
static long
sys_flock(GuestRegs *r)
{
    return flock((int)SYS_ARG0(r), (int)SYS_ARG1(r)) ? -linux_error(errno) : 0;
}

static long
sys_sync(GuestRegs *r)
{
    (void)r;
    sync();
    return 0;
}

// process_vm_readv and process_vm_writev on the calling process: the copy goes through the VM, so an unmapped
// address is EFAULT rather than a fault. Another process's memory is not reachable
static long
sys_process_vm(GuestRegs *r)
{
    const struct iovec *local = (const struct iovec *)(uintptr_t)SYS_ARG1(r);
    const struct iovec *remote = (const struct iovec *)(uintptr_t)SYS_ARG3(r);
    unsigned long local_count = SYS_ARG2(r), remote_count = SYS_ARG4(r);
    int write = (long)SYS_NR(r) == NR_process_vm_writev;
    size_t li = 0, ri = 0, lo = 0, ro = 0;
    long done = 0;

    if (SYS_ARG5(r) || local_count > 1024 || remote_count > 1024)
        return -22;
    // another elftrans process's memory, through that process (procpeer.c)
    if ((pid_t)SYS_ARG0(r) != getpid() && (pid_t)SYS_ARG0(r) != (pid_t)guest_tid && SYS_ARG0(r) != 0) {
        while (li < local_count && ri < remote_count) {
            size_t lsize = local[li].iov_len - lo, rsize = remote[ri].iov_len - ro;
            size_t n = lsize < rsize ? lsize : rsize;
            if (n) {
                long got = procpeer_memory((pid_t)SYS_ARG0(r), write, (uintptr_t)remote[ri].iov_base + ro,
                    (char *)local[li].iov_base + lo, n);
                if (got < 0)
                    return done ? done : got;
                done += got;
                if ((size_t)got < n)
                    return done;
            }
            lo += n, ro += n;
            if (lo == local[li].iov_len) li++, lo = 0;
            if (ro == remote[ri].iov_len) ri++, ro = 0;
        }
        return done;
    }
    while (li < local_count && ri < remote_count) {
        size_t lsize = local[li].iov_len - lo, rsize = remote[ri].iov_len - ro;
        size_t n = lsize < rsize ? lsize : rsize;
        if (n) {
            mach_vm_address_t from = (uintptr_t)(write ? (char *)local[li].iov_base + lo : (char *)remote[ri].iov_base + ro);
            mach_vm_address_t to = (uintptr_t)(write ? (char *)remote[ri].iov_base + ro : (char *)local[li].iov_base + lo);
            mach_vm_size_t copied = 0;
            if (mach_vm_read_overwrite(mach_task_self(), from, n, to, &copied) != KERN_SUCCESS)
                return done ? done : -14;
            done += (long)n;
        }
        lo += n, ro += n;
        if (lo == local[li].iov_len) li++, lo = 0;
        if (ro == remote[ri].iov_len) ri++, ro = 0;
    }
    return done;
}

// getitimer and setitimer: Linux's struct itimerval is Darwin's on x86-64
static long
sys_itimer(GuestRegs *r)
{
    int which = (int)SYS_ARG0(r);

    if (which < 0 || which > 2)
        return -22;
    if ((long)SYS_NR(r) == NR_getitimer) {
        // BSD getitimer (86) directly, PureDarwin's libSystem has no wrapper for it
#ifdef __aarch64__
        register long x0 __asm__("x0") = (long)which;
        register long x1 __asm__("x1") = (long)SYS_ARG1(r);
        register long x16 __asm__("x16") = 86;
        unsigned int failed;
        __asm__ volatile("svc #0x80; cset %w0, cs" : "=r"(failed), "+r"(x0) : "r"(x1), "r"(x16) : "cc", "memory");
        return failed ? -linux_error((int)x0) : 0;
#else
        register long call __asm__("rax") = 0x2000056;
        unsigned char failed;
        __asm__ volatile("syscall; setc %1" : "+a"(call), "=r"(failed) : "D"((long)which), "S"(SYS_ARG1(r))
            : "rcx", "r11", "rdx", "memory");
        return failed ? -linux_error((int)call) : 0;
#endif
    }
    return setitimer(which, (const struct itimerval *)(uintptr_t)SYS_ARG1(r), (struct itimerval *)(uintptr_t)SYS_ARG2(r)) ?
        -linux_error(errno) : 0;
}

// sessions and process groups: setpgid, getpgrp, setsid, getpgid, getsid
static long
sys_process_group(GuestRegs *r)
{
    long result;

    switch ((long)SYS_NR(r)) {
    case NR_setpgid: result = setpgid((pid_t)SYS_ARG0(r), (pid_t)SYS_ARG1(r)); break;
#ifndef ELFTRANS_GUEST_ARM64
    case NR_getpgrp: result = getpgrp(); break;
#endif
    case NR_setsid: result = setsid(); break;
    case NR_getpgid: result = getpgid((pid_t)SYS_ARG0(r)); break;
    default: result = getsid((pid_t)SYS_ARG0(r)); break;
    }
    return result < 0 ? -linux_error(errno) : result;
}

// PureDarwin's kernel puts a device's pages, those of a graphics card, anywhere even with MAP_FIXED. They are moved then
void *
elftrans_mmap(void *at, size_t length, int prot, int flags, int fd, off_t offset)
{
    void *mapped = mmap(at, length, prot, flags, fd, offset);
    mach_vm_address_t to = (uintptr_t)at;
    vm_prot_t current, maximum;

    if (mapped == MAP_FAILED || mapped == at || !(flags & MAP_FIXED))
        return mapped;
    kern_return_t kr = mach_vm_remap(mach_task_self(), &to, round_up(length), 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE,
        mach_task_self(), (uintptr_t)mapped, FALSE, &current, &maximum, VM_INHERIT_SHARE);
    munmap(mapped, length);
    if (kr == KERN_SUCCESS)
        return at;
    errno = ENOMEM;
    return MAP_FAILED;
}

static long
sys_mmap(GuestRegs *r)
{
    long result = -38;
    unsigned long linux_flags = (unsigned long)SYS_ARG3(r);
    int flags = 0;
#ifdef ELFTRANS_HOST_MACOS
    // the x86_64 commpage's address is the host's own, its page read-only and not to be replaced: a guest that
    // places its own commpage there (pdlinux, for the Darwin programs it runs) gets it in the Mach-O reservation,
    // at the same offset in a 2 MB block, and the Darwin code mapped afterwards is pointed there (macho.c)
    if (SYS_ARG0(r) >= COMMPAGE_HOST && SYS_ARG0(r) < COMMPAGE_HOST + COMMPAGE_SPAN && (linux_flags & 0x20) &&
        round_up((size_t)SYS_ARG1(r)) <= COMMPAGE_HOST + COMMPAGE_SPAN - SYS_ARG0(r)) {
        SYS_ARG0(r) = SYS_ARG0(r) - COMMPAGE_HOST + COMMPAGE_ALIAS;
        SYS_ARG3(r) = linux_flags = (linux_flags & ~0x100000UL) | 0x10;
        long mapped = sys_mmap(r);
        if (mapped == (long)SYS_ARG0(r))
            elftrans_commpage = COMMPAGE_ALIAS;
        return mapped;
    }
#endif
    // MAP_FIXED_NOREPLACE (0x100000): the exact address or EEXIST. A fixed mach_vm_allocate takes the range only
    // when nothing is there, the mapping then replaces that reservation
    if (linux_flags & 0x100000) {
        mach_vm_address_t want = (uintptr_t)SYS_ARG0(r);
        mach_vm_size_t size = round_up((size_t)SYS_ARG1(r));

        if (!size || (want & (PAGE - 1)))
            return -22;
#ifdef ELFTRANS_HOST_MACOS
        // the Mach-O reservation is the guest's to place things in
        int reserved = in_macho_space(want, want + size), low = 0;
#else
        int reserved = 0, low = low_space_take(want, want + size);
#endif
        if (!reserved && !low && mach_vm_allocate(mach_task_self(), &want, size, VM_FLAGS_FIXED) != KERN_SUCCESS)
            return -17;
        linux_flags = (linux_flags & ~0x100000UL) | 0x10;
        SYS_ARG3(r) = linux_flags;
        long mapped = sys_mmap(r);
        if (mapped < 0 && mapped > -4096 && low)
            low_space_keep(want, want + size);
        else if (mapped < 0 && mapped > -4096 && !reserved)
            mach_vm_deallocate(mach_task_self(), want, size);
        return mapped;
    }
    // MAP_32BIT (0x40): an anonymous mapping in the first 2 GB, as JITs ask for code within rel32 reach
    if ((linux_flags & 0x40) && (linux_flags & 0x20) && !(linux_flags & 0x10) &&
        !(linux_flags & ~(0x20873UL | LINUX_MAP_NORESERVE)) && (linux_flags & 3) == 2) {
        size_t length = round_up((size_t)SYS_ARG1(r));

        if (!length)
            return -22;
        for (mach_vm_address_t at = 0x10000000; at + length <= 0x80000000; at += 0x1000000) {
            mach_vm_address_t want = at;

            if (!low_space_take(want, want + length) &&
                mach_vm_allocate(mach_task_self(), &want, length, VM_FLAGS_FIXED) != KERN_SUCCESS)
                continue;
            if (mprotect((void *)(uintptr_t)want, length, (int)SYS_ARG2(r))) {
                long error = -linux_error(errno);

                low_space_unmap(want, length);
                return error;
            }
            return (long)want;
        }
        return -12;
    }
    // MAP_GROWSDOWN (0x100), MAP_POPULATE (0x8000) and MAP_NONBLOCK (0x10000) are hints Darwin has no use for
    linux_flags &= ~(0x100UL | 0x8000UL | 0x10000UL);
    if (!(linux_flags & ~(0x20833UL | LINUX_MAP_NORESERVE)) &&
        ((linux_flags & 3) == 1 || (linux_flags & 3) == 2)) {
        flags |= (linux_flags & 3) == 1 ? MAP_SHARED : MAP_PRIVATE;
        if (linux_flags & 0x10) flags |= MAP_FIXED;
        if (linux_flags & 0x20) flags |= MAP_ANON;
        pthread_mutex_lock(&sites_lock);
        if ((flags & MAP_FIXED) &&
            ((size_t)SYS_ARG1(r) > UINTPTR_MAX - (uintptr_t)SYS_ARG0(r) ||
            publish_sites((uintptr_t)SYS_ARG0(r),
                (uintptr_t)SYS_ARG0(r) + (size_t)SYS_ARG1(r), NULL, 0))) {
            pthread_mutex_unlock(&sites_lock);
            result = -12;
            goto mmap_done;
        }
        // code mapped from a file comes from its converted copy, at the same offsets, and its sites are
        // registered, with no copy the EXC_SYSCALL fallback serves its syscalls
        int fd = (int)SYS_ARG4(r), converted = -1;
        if (!(flags & MAP_ANON) && (SYS_ARG2(r) & PROT_EXEC) && !elftrans_guest32 && (converted = aot_open(fd)) >= 0)
            fd = converted;
        void *hint = (void *)(uintptr_t)SYS_ARG0(r);
#ifdef ELFTRANS_HOST_MACOS
        // the space below 4 GB is kept for what may hold a thread pointer: thread stacks (MAP_STACK, where
        // glibc and musl put a thread's TLS) and small mappings. Anything else large goes above the Mach-O range
        if (!hint && !(flags & MAP_FIXED) && !(linux_flags & 0x20000) && (size_t)SYS_ARG1(r) > 1024 * 1024)
            hint = (void *)MACHO_HI;
#endif
        // a wish for a free place in the low 4 GB is met, as on Linux
        uintptr_t low = (uintptr_t)hint & ~(uintptr_t)(PAGE - 1), low_end = low + round_up((size_t)SYS_ARG1(r));
        int taken = !(flags & MAP_FIXED) && low_space_take(low, low_end);
        if (taken)
            hint = (void *)low, flags |= MAP_FIXED;
        if (flags & MAP_FIXED)
            follow_unmapped((uintptr_t)hint, (size_t)SYS_ARG1(r));
        void *mapped = elftrans_mmap(hint, (size_t)SYS_ARG1(r), (int)SYS_ARG2(r), flags, fd, (off_t)SYS_ARG5(r));
        result = mapped == MAP_FAILED ? -linux_error(errno) : (long)(uintptr_t)mapped;
        if (mapped == MAP_FAILED && taken)
            low_space_keep(low, low_end);
        if (mapped != MAP_FAILED && converted < 0 && !(flags & (MAP_ANON | MAP_SHARED)))
            follow_mapped((uintptr_t)mapped, (size_t)SYS_ARG1(r), (int)SYS_ARG2(r), fd, (off_t)SYS_ARG5(r));
        if (mapped != MAP_FAILED && converted >= 0)
            register_mapped_aot(converted, (off_t)SYS_ARG5(r), (uintptr_t)mapped, (size_t)SYS_ARG1(r));
#ifdef ELFTRANS_MACHO
        // a Mach-O's code: its syscall sites trap, for the guest's Syscall User Dispatch
        if (mapped != MAP_FAILED && converted < 0 && !(flags & MAP_ANON) && (SYS_ARG2(r) & PROT_EXEC))
            macho_patch((uintptr_t)mapped, (size_t)SYS_ARG1(r), (int)SYS_ARG4(r), (off_t)SYS_ARG5(r), (int)SYS_ARG2(r), 1);
#endif
        if (converted >= 0)
            close(converted);
        pthread_mutex_unlock(&sites_lock);
    mmap_done:;
    } else {
        char line[160];
        int count = snprintf(line, sizeof(line),
            "elftrans: mmap flags=%#lx prot=%#lx fd=%ld off=%#lx\n",
            linux_flags, (unsigned long)SYS_ARG2(r), (long)SYS_ARG4(r),
            (unsigned long)SYS_ARG5(r));
        if (trace_limit && count > 0 && count < (int)sizeof(line))
            write(2, line, (size_t)count);
        result = -22;
    }
    return result;
}

static long
sys_mprotect(GuestRegs *r)
{
    pthread_mutex_lock(&sites_lock);
    int failed = follow_protect((uintptr_t)SYS_ARG0(r), (size_t)SYS_ARG1(r), (int)SYS_ARG2(r)) ? ENOMEM :
        mprotect((void *)(uintptr_t)SYS_ARG0(r), (size_t)SYS_ARG1(r), (int)SYS_ARG2(r)) ? errno : 0;
    pthread_mutex_unlock(&sites_lock);
    if (failed)
        return -linux_error(failed);
#ifdef ELFTRANS_MACHO
    // code made executable that starts with a Mach-O header, as a loader that copies an image in leaves it
    if (SYS_ARG2(r) & PROT_EXEC) {
        pthread_mutex_lock(&sites_lock);
        macho_patch((uintptr_t)SYS_ARG0(r), (size_t)SYS_ARG1(r), -1, 0, (int)SYS_ARG2(r), 0);
        pthread_mutex_unlock(&sites_lock);
    }
#endif
    return 0;
}

static long
sys_munmap(GuestRegs *r)
{
    long result = -38;
    pthread_mutex_lock(&sites_lock);
    uintptr_t unmap_lo = (uintptr_t)SYS_ARG0(r);
    size_t unmap_size = (size_t)SYS_ARG1(r);
    if (unmap_size && unmap_lo <= UINTPTR_MAX - unmap_size &&
        !publish_sites(unmap_lo, unmap_lo + unmap_size, NULL, 0)) {
        follow_unmapped(unmap_lo, unmap_size);
        result = low_space_unmap(unmap_lo, unmap_size) ?
            -linux_error(errno) : 0;
    } else {
        result = -22;
    }
    pthread_mutex_unlock(&sites_lock);
    return result;
}

// mremap: shrinking trims the tail, growing takes the pages after the mapping when they are free, else
// MREMAP_MAYMOVE (1) moves it to a fresh anonymous mapping with its contents and protection. A moved file or
// shared mapping becomes private, MREMAP_FIXED (2) is not taken
static long
sys_mremap(GuestRegs *r)
{
    uintptr_t old = (uintptr_t)SYS_ARG0(r);
    size_t old_size = round_up((size_t)SYS_ARG1(r)), new_size = round_up((size_t)SYS_ARG2(r));
    int flags = (int)SYS_ARG3(r);
    long result;

    if ((old & (PAGE - 1)) || !new_size || !old_size || (flags & ~3) || (flags & 2) ||
        old > UINTPTR_MAX - old_size || old > UINTPTR_MAX - new_size)
        return -22;
    pthread_mutex_lock(&sites_lock);
    // an ordinary private mapping from here on
    follow_protect(old, old_size, PROT_READ | PROT_WRITE);
    follow_unmapped(old, old_size);
    if (new_size <= old_size) {
        result = (long)old;
        if (new_size < old_size) {
            if (publish_sites(old + new_size, old + old_size, NULL, 0))
                result = -22;
            else if (low_space_unmap(old + new_size, old_size - new_size))
                result = -linux_error(errno);
        }
        goto done;
    }

    // the protection the mapping has now, for the pages it gains
    mach_vm_address_t region = old;
    mach_vm_size_t region_size = 0;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    int prot = PROT_READ | PROT_WRITE;
    if (mach_vm_region(mach_task_self(), &region, &region_size, VM_REGION_BASIC_INFO_64,
            (vm_region_info_t)&info, &count, &object) == KERN_SUCCESS && region <= old)
        prot = (info.protection & VM_PROT_READ ? PROT_READ : 0) | (info.protection & VM_PROT_WRITE ? PROT_WRITE : 0) |
            (info.protection & VM_PROT_EXECUTE ? PROT_EXEC : 0);
    if (object != MACH_PORT_NULL)
        mach_port_deallocate(mach_task_self(), object);

    mach_vm_address_t tail = old + old_size;
    if (low_space_take(tail, old + new_size) ||
        mach_vm_allocate(mach_task_self(), &tail, new_size - old_size, VM_FLAGS_FIXED) == KERN_SUCCESS) {
        mprotect((void *)(uintptr_t)tail, new_size - old_size, prot);
        result = (long)old;
        goto done;
    }
    if (!(flags & 1)) {
        result = -12;
        goto done;
    }
    void *moved = mmap(NULL, new_size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (moved == MAP_FAILED) {
        result = -12;
        goto done;
    }
    memcpy(moved, (void *)old, old_size);
    mprotect(moved, new_size, prot);
    if (publish_sites(old, old + old_size, NULL, 0) || low_space_unmap(old, old_size)) {
        munmap(moved, new_size);
        result = -22;
        goto done;
    }
    result = (long)(uintptr_t)moved;
done:
    pthread_mutex_unlock(&sites_lock);
    return result;
}

// Linux's ranges: SCHED_FIFO and SCHED_RR 1 to 99, SCHED_OTHER, SCHED_BATCH and SCHED_IDLE only 0
static long
sys_sched_priority_range(GuestRegs *r)
{
    long policy = (long)SYS_ARG0(r), max = SYS_NR(r) == NR_sched_get_priority_max;

    if (policy == 1 || policy == 2)
        return max ? 99 : 1;
    if (policy == 0 || policy == 3 || policy == 5)
        return 0;
    return -22;
}

static long
sys_getpid(GuestRegs *r)
{
    (void)r;
    return getpid();
}


static long
sys_gettid(GuestRegs *r)
{
    (void)r;
    long result = -38;
    if (!guest_tid) guest_tid = getpid();
    result = guest_tid;
    return result;
}

static long
sys_set_tid_address(GuestRegs *r)
{
    long result = -38;
    guest_clear_tid = (int *)(uintptr_t)SYS_ARG0(r);
    if (!guest_tid) guest_tid = getpid();
    result = guest_tid;
    return result;
}

static long
sys_exit(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    long result = -38;
    if (trace_limit) {
        char line[96];
        int n = snprintf(line, sizeof(line), "elftrans: process %d thread %d: %s(%d)\n", (int)getpid(), guest_tid,
            nr == NR_exit ? "exit" : "exit_group", (int)SYS_ARG0(r));
        if (n > 0) write(2, line, (size_t)n);
    }
    // the first thread may end before the others, the process goes with the last of them
    if (nr == NR_exit) {
        release_robust_list();
        if (guest_clear_tid) {
            __atomic_store_n(guest_clear_tid, 0, __ATOMIC_SEQ_CST);
            futex_wake_all_kinds(guest_clear_tid, 1);
        }
        if (signals_thread_exit()) {
            signal_stack_end();
#ifdef ELFTRANS_COMPAT32
            compat32_thread_end();
#endif
            pthread_exit(NULL);
        }
    }
    procfs_cleanup(1);
    procpeer_end();
    sysv_end();
    _exit((int)SYS_ARG0(r));
    return result;
}

static long
sys_arch_prctl(GuestRegs *r)
{
    long result = -38;
    if (SYS_ARG0(r) == 0x1002) {
        result = set_fs_base(SYS_ARG1(r)) ? -22 : 0;
    } else if (SYS_ARG0(r) == 0x1001) {
#ifdef ELFTRANS_FEX
        fex_set_gs_base(SYS_ARG1(r));
        result = 0;
#else
        // ARCH_SET_GS: loaded on the way back to the guest, libSystem's base again on the way in
        if (!gs_block || !gs_block->host)
            return -22;
        gs_block->guest = SYS_ARG1(r);
        result = 0;
#endif
    } else if (SYS_ARG0(r) == 0x1003 || SYS_ARG0(r) == 0x1004) {
#ifdef ELFTRANS_FEX
        uint64_t value = SYS_ARG0(r) == 0x1003 ? guest_fs_base : fex_get_gs_base();
#else
        uint64_t value = SYS_ARG0(r) == 0x1003 ? guest_fs_base : gs_block ? gs_block->guest : 0;
#endif
        *(uint64_t *)(uintptr_t)SYS_ARG1(r) = value;
        result = 0;
    }
    return result;
}

// Linux clock ids to Darwin ones: the coarse clocks are the precise ones, boot time is the monotonic clock
static int
native_clock(long clock, clockid_t *out)
{
    switch (clock) {
    case 0: case 5: *out = CLOCK_REALTIME; return 0;
    case 1: case 6: case 7: *out = CLOCK_MONOTONIC; return 0;
    case 2: *out = CLOCK_PROCESS_CPUTIME_ID; return 0;
    case 3: *out = CLOCK_THREAD_CPUTIME_ID; return 0;
    case 4: *out = CLOCK_MONOTONIC_RAW; return 0;
    default: return -1;
    }
}

static long
sys_clock_gettime(GuestRegs *r)
{
    clockid_t clock;

    if (native_clock((long)SYS_ARG0(r), &clock)) return -22;
    return clock_gettime(clock, (struct timespec *)(uintptr_t)SYS_ARG1(r)) ? -linux_error(errno) : 0;
}

static long
sys_clock_getres(GuestRegs *r)
{
    clockid_t clock;

    if (native_clock((long)SYS_ARG0(r), &clock)) return -22;
    return clock_getres(clock, (struct timespec *)(uintptr_t)SYS_ARG1(r)) ? -linux_error(errno) : 0;
}

static long
sys_time(GuestRegs *r)
{
    time_t now = time(NULL);

    if (SYS_ARG0(r)) *(int64_t *)(uintptr_t)SYS_ARG0(r) = now;
    return now;
}

// SEEK_DATA and SEEK_HOLE are 3 and 4 on Linux, the other way round on Darwin
static long
sys_lseek(GuestRegs *r)
{
    int whence = (int)SYS_ARG2(r);

    if (whence == 3) whence = SEEK_DATA;
    else if (whence == 4) whence = SEEK_HOLE;
    else if (whence > 2) return -22;
    int fd = (int)SYS_ARG0(r);
    // a directory's position is its stream's: back to the start, or to an entry's d_off
    if (fd >= 0 && fd < (int)(sizeof(guest_dirs) / sizeof(*guest_dirs)) && guest_dirs[fd] && whence == SEEK_SET) {
        if (SYS_ARG1(r)) seekdir(guest_dirs[fd], (long)SYS_ARG1(r));
        else rewinddir(guest_dirs[fd]);
        return (long)SYS_ARG1(r);
    }
    off_t at = lseek(fd, (off_t)SYS_ARG1(r), whence);
    // a filesystem that cannot tell holes apart: the whole file is data and its end the one hole, as Linux's
    // generic lseek answers
    if (at < 0 && (errno == ENOTTY || errno == ENOTSUP) && (whence == SEEK_DATA || whence == SEEK_HOLE)) {
        struct stat st;
        if (fstat((int)SYS_ARG0(r), &st)) return -linux_error(errno);
        if ((off_t)SYS_ARG1(r) < 0 || (off_t)SYS_ARG1(r) >= st.st_size) return -6;
        at = whence == SEEK_DATA ? (off_t)SYS_ARG1(r) : st.st_size;
        return lseek((int)SYS_ARG0(r), at, SEEK_SET) < 0 ? -linux_error(errno) : at;
    }
    if (at < 0 && errno == ESPIPE) {
        // a shared memory object (memfd) cannot seek on Darwin: its size answers SEEK_END
        struct stat st;
        if (whence == SEEK_END && !fstat((int)SYS_ARG0(r), &st) && !S_ISFIFO(st.st_mode) && !S_ISSOCK(st.st_mode) &&
            !S_ISCHR(st.st_mode))
            return (long)st.st_size + (long)SYS_ARG1(r);
    }
    return at < 0 ? -linux_error(errno) : at;
}

// the syscall returns the length with its NUL, the C library's getcwd a pointer
static long
sys_getcwd(GuestRegs *r)
{
    char *buffer = (char *)(uintptr_t)SYS_ARG0(r);

    if (ns_active()) return ns_getcwd(buffer, (size_t)SYS_ARG1(r));
    if (!getcwd(buffer, (size_t)SYS_ARG1(r))) return -linux_error(errno);
    return (long)strlen(buffer) + 1;
}

typedef struct {
    int64_t sec;
    uint32_t nsec;
    int32_t reserved;
} LinuxStatxTime;

typedef struct {
    uint32_t mask, blksize;
    uint64_t attributes;
    uint32_t nlink, uid, gid;
    uint16_t mode, spare0;
    uint64_t ino, size, blocks, attributes_mask;
    LinuxStatxTime atime, btime, ctime, mtime;
    uint32_t rdev_major, rdev_minor, dev_major, dev_minor;
    uint64_t spare[14];
} LinuxStatx;

_Static_assert(sizeof(LinuxStatx) == 256, "struct statx");

static long
sys_statx(GuestRegs *r)
{
    int dirfd = (int)SYS_ARG0(r) == -100 ? AT_FDCWD : (int)SYS_ARG0(r);
    const char *path = (const char *)(uintptr_t)SYS_ARG1(r);
    int flags = (int)SYS_ARG2(r);
    LinuxStatx *out = (LinuxStatx *)(uintptr_t)SYS_ARG4(r);
    struct stat st;
    int rc;

    // AT_EMPTY_PATH stats dirfd itself, the sync flags have nothing to ask of a local filesystem
    if (flags & ~(0x100 | 0x800 | 0x1000 | 0x6000)) return -22;
    long proc_result;
    if (!(flags & 0x1000) && procfs_stat(path, !(flags & 0x100), &st, &proc_result)) {
        if (proc_result) return proc_result;
        rc = 0;
    } else if (!*path && (flags & 0x1000))
        rc = dirfd == AT_FDCWD ? stat(".", &st) : stat_descriptor(dirfd, &st);
    else
        rc = fstatat(dirfd, path, &st, flags & 0x100 ? AT_SYMLINK_NOFOLLOW : 0);
    if (rc) return -linux_error(errno);
    memset(out, 0, sizeof(*out));
    out->mask = 0x7ff | 0x800;
    out->blksize = (uint32_t)st.st_blksize, out->nlink = st.st_nlink;
    out->uid = ns_uid(st.st_uid), out->gid = ns_gid(st.st_gid), out->mode = st.st_mode;
    out->ino = st.st_ino, out->size = (uint64_t)st.st_size, out->blocks = (uint64_t)st.st_blocks;
    out->atime = (LinuxStatxTime){ st.st_atimespec.tv_sec, (uint32_t)st.st_atimespec.tv_nsec, 0 };
    out->btime = (LinuxStatxTime){ st.st_birthtimespec.tv_sec, (uint32_t)st.st_birthtimespec.tv_nsec, 0 };
    out->ctime = (LinuxStatxTime){ st.st_ctimespec.tv_sec, (uint32_t)st.st_ctimespec.tv_nsec, 0 };
    out->mtime = (LinuxStatxTime){ st.st_mtimespec.tv_sec, (uint32_t)st.st_mtimespec.tv_nsec, 0 };
    if (S_ISCHR(st.st_mode) || S_ISBLK(st.st_mode))
        linux_devnum(st.st_rdev, 1, &out->rdev_major, &out->rdev_minor);
    linux_devnum(st.st_dev, 0, &out->dev_major, &out->dev_minor);
    return 0;
}

static long
sys_fadvise64(GuestRegs *r)
{
    (void)r;
    return 0;
}

// every CPU, a one-word mask as the kernel's
static long
sys_sched_getaffinity(GuestRegs *r)
{
    size_t size = (size_t)SYS_ARG1(r);
    uint64_t *mask = (uint64_t *)(uintptr_t)SYS_ARG2(r);
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);

    if (size < sizeof(uint64_t)) return -22;
    memset(mask, 0, size);
    *mask = cpus >= 64 ? ~0ULL : (1ULL << (cpus > 0 ? cpus : 1)) - 1;
    return sizeof(uint64_t);
}

static long
sys_sched_yield(GuestRegs *r)
{
    (void)r;
    sched_yield();
    return 0;
}

// thread names, and the process flags a program sets for itself and reads back
static long
sys_prctl(GuestRegs *r)
{
    switch ((int)SYS_ARG0(r)) {
    case 15:
        pthread_setname_np((const char *)(uintptr_t)SYS_ARG1(r));
        return 0;
    case 16:
        return pthread_getname_np(pthread_self(), (char *)(uintptr_t)SYS_ARG1(r), 16) ? -22 : 0;
    case 1: case 4: case 36: case 38:
        return 0;
    // PR_GET_CHILD_SUBREAPER: none, orphans go to launchd
    case 37:
        *(int *)(uintptr_t)SYS_ARG1(r) = 0;
        return 0;
    // PR_CAPBSET_READ and PR_CAPBSET_DROP: the 41 capabilities, a bounding set that bounds nothing here
    case 23:
        return SYS_ARG1(r) <= 40 ? 1 : -22;
    case 24:
        return SYS_ARG1(r) > 40 ? -22 : ns_user() || !geteuid() ? 0 : -1;
    case 3:
        return 1;
    case 59:
        // PR_SET_SYSCALL_USER_DISPATCH: on (1) with the allowed range and the selector byte, or off (0)
        if (SYS_ARG1(r) == 1) {
            if (SYS_ARG3(r) && SYS_ARG2(r) > UINTPTR_MAX - SYS_ARG3(r))
                return -22;
            sud.on = 1, sud.lo = SYS_ARG2(r), sud.hi = SYS_ARG2(r) + SYS_ARG3(r);
            sud.selector = (const volatile uint8_t *)(uintptr_t)SYS_ARG4(r);
            return 0;
        }
        if (SYS_ARG1(r) == 0 && !SYS_ARG2(r) && !SYS_ARG3(r) && !SYS_ARG4(r)) {
            sud.on = 0;
            return 0;
        }
        return -22;
    default:
        return -22;
    }
}

// socket options: Linux SOL_SOCKET names to Darwin's, SO_PEERCRED from the local peer's credentials

static long
sys_getsockopt(GuestRegs *r)
{
    int fd = (int)SYS_ARG0(r), level = (int)SYS_ARG1(r), option = (int)SYS_ARG2(r);
    void *value = (void *)(uintptr_t)SYS_ARG3(r);
    uint32_t *length = (uint32_t *)(uintptr_t)SYS_ARG4(r);

    if (level == 1 && option == 17) {
        int32_t cred[3];
        if (*length < 12) return -22;
        long failed = net_peer_credentials(fd, cred);
        if (failed) return failed;
        memcpy(value, cred, 12);
        *length = 12;
        return 0;
    }
    if (level == 1 && (option == 16 || option == 38 || option == 39)) {
        // SO_PASSCRED, SO_PROTOCOL and SO_DOMAIN
        struct sockaddr_storage name;
        socklen_t name_size = sizeof(name);
        int type = 0, answer;
        socklen_t type_size = sizeof(type);
        if (*length < 4) return -22;
        if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &type_size) ||
            getsockname(fd, (struct sockaddr *)&name, &name_size)) return -linux_error(errno);
        void *netlink = events_netlink_of(fd);
        if (netlink) answer = option == 39 ? 16 : option == 38 ? netlink_protocol(netlink) : 0;
        else if (option == 16) answer = net_passes_credentials(fd);
        else if (option == 39) answer = name.ss_family == AF_INET6 ? 10 : name.ss_family == AF_INET ? 2 : 1;
        else answer = name.ss_family == AF_UNIX ? 0 : type == SOCK_STREAM ? 6 : type == SOCK_DGRAM ? 17 : 0;
        *(int *)value = answer, *length = 4;
        return 0;
    }
    int native_level, native;
    if (net_option_ignored(level, option)) {
        if (*length >= 4) memset(value, 0, 4), *length = 4;
        return 0;
    }
    if (!net_option(level, option, &native_level, &native)) return -92;
    socklen_t size = *length;
    if (getsockopt(fd, native_level, native, value, &size)) return -linux_error(errno);
    // SO_ERROR holds an errno, which Linux numbers its own way
    if (level == 1 && option == 4 && size >= 4 && *(int *)value)
        *(int *)value = (int)linux_error(*(int *)value);
    if (level == 1 && option == 3 && size >= 4 && *(int *)value == SOCK_STREAM && net_is_seqpacket(fd))
        *(int *)value = 5;
    *length = size;
    return 0;
}

static long
sys_setsockopt(GuestRegs *r)
{
    int fd = (int)SYS_ARG0(r), level = (int)SYS_ARG1(r), option = (int)SYS_ARG2(r);

    int native_level, native;
    if (level == 1 && option == 16) {
        if (SYS_ARG4(r) < 4) return -22;
        net_pass_credentials(fd, *(const int *)(uintptr_t)SYS_ARG3(r));
        return 0;
    }
    if (level == 270) {
        void *netlink = events_netlink_of(fd);
        return netlink ? netlink_option(netlink, option, (const void *)(uintptr_t)SYS_ARG3(r), (size_t)SYS_ARG4(r)) : -92;
    }
    // the ones Darwin has no counterpart for are accepted
    if (net_option_ignored(level, option)) return 0;
    if (!net_option(level, option, &native_level, &native)) return -92;
    return setsockopt(fd, native_level, native, (const void *)(uintptr_t)SYS_ARG3(r), (socklen_t)SYS_ARG4(r)) ?
        -linux_error(errno) : 0;
}

// /dev/nvidia* from PDNVLoader: the driver takes the Linux ioctls of NVIDIA's user libraries as they are.
// 2 for /dev/nvidia-uvm and -uvm-tools from PDNVUVM, 1 for the rest
static int
nvidia_device(int fd)
{
    char path[PATH_MAX];
    struct stat st;

    if (fstat(fd, &st) || !S_ISCHR(st.st_mode) || fcntl(fd, F_GETPATH, path) == -1)
        return 0;
    if (!strncmp(path, "/dev/nvidia", 11))
        return !strncmp(path, "/dev/nvidia-uvm", 15) ? 2 : 1;
    return 0;
}

// nvidia-uvm's ioctl numbers carry no size or direction, so each goes to PDNVUVM wrapped: its Linux number
// and the argument's address, which the driver reads and writes in this process itself
static long
uvm_ioctl(int fd, unsigned long request, void *argument)
{
    struct pd_uvm_ioctl u = { .cmd = (uint32_t)request, .reserved = 0, .arg = (uint64_t)(uintptr_t)argument };

    return ioctl(fd, PD_UVM_IOCTL, &u) ? -linux_error(errno) : 0;
}

// Linux puts kernel-to-user in bit 31 and user-to-kernel in bit 30, BSD the other way round. NVIDIA uses
// both bits everywhere, where the two agree, a request with one of them gets it moved
static long
nvidia_ioctl(int fd, unsigned long request, void *argument)
{
    unsigned long dir = (request >> 30) & 3;

    if (dir == 1 || dir == 2)
        request = (request & ~(3UL << 30)) | ((dir ^ 3UL) << 30);
    return ioctl(fd, request, argument) ? -linux_error(errno) : 0;
}

static int
drm_device(int fd)
{
    struct stat st;

    return dri_major() >= 0 && !fstat(fd, &st) && S_ISCHR(st.st_mode) && (int)major(st.st_rdev) == dri_major();
}

// drm's and dma-buf's structs are the same on both sides, the request differs in the direction bits as NVIDIA's do,
// and one without an argument has a bit of its own on BSD
static long
drm_ioctl(int fd, unsigned long request, void *argument)
{
    enum { PRIME_HANDLE_TO_FD = 0x2d, LINUX_CLOEXEC = 0x80000 };
    unsigned long dir = (request >> 30) & 3;

    // BSD has a bit less for the size
    if (((request >> 16) & 0x3fff) > IOCPARM_MASK)
        return -25;
    if (!dir)
        return ioctl(fd, request | IOC_VOID, argument) ? -linux_error(errno) : 0;
    if ((request & 0xffff) == ('d' << 8 | PRIME_HANDLE_TO_FD)) {
        // its flags are open's: handle, flags, fd
        uint32_t *prime = argument, copy[3] = { prime[0], prime[1], prime[2] };

        if (copy[1] & LINUX_CLOEXEC)
            copy[1] = (copy[1] & ~(uint32_t)LINUX_CLOEXEC) | O_CLOEXEC;
        long result = nvidia_ioctl(fd, request, copy);
        prime[2] = copy[2];
        return result;
    }
    return nvidia_ioctl(fd, request, argument);
}

// the terminal and descriptor ioctls programs use to probe a fd, ENOTTY for the rest as Linux answers
static long
sys_ioctl(GuestRegs *r)
{
    int fd = (int)SYS_ARG0(r);
    unsigned long request = (unsigned long)SYS_ARG1(r);
    void *argument = (void *)(uintptr_t)SYS_ARG2(r);
    long result;

    if (tty_ioctl(fd, request, argument, &result))
        return result;
    switch (request) {
    case 0x541b:
        return ioctl(fd, FIONREAD, argument) ? -linux_error(errno) : 0;
    case 0x5421: {
        int flags = fcntl(fd, F_GETFL);
        if (flags < 0) return -linux_error(errno);
        flags = *(int *)argument ? flags | O_NONBLOCK : flags & ~O_NONBLOCK;
        return fcntl(fd, F_SETFL, flags) ? -linux_error(errno) : 0;
    }
    case 0x5450: case 0x5451:
        return fcntl(fd, F_SETFD, request == 0x5451 ? FD_CLOEXEC : 0) ? -linux_error(errno) : 0;
    default: {
        int kind = nvidia_device(fd);
        switch (kind) {
        case 2: return uvm_ioctl(fd, request, argument);
        case 1: return nvidia_ioctl(fd, request, argument);
        default: {
            // a dma-buf has no node in /dev, its ioctls are known by their type
            unsigned type = (request >> 8) & 0xff;

            return (type == 'd' && drm_device(fd)) || type == 'b' ? drm_ioctl(fd, request, argument) : -25;
        }
        }
    }
    }
}

static long
sys_sysinfo(GuestRegs *r)
{
    return procfs_sysinfo((void *)(uintptr_t)SYS_ARG0(r));
}

// what a Linux program expects uname to say about the system it runs on
static long
sys_uname(GuestRegs *r)
{
    char (*u)[65] = (char (*)[65])(uintptr_t)SYS_ARG0(r);

    memset(u, 0, 6 * 65);
    strcpy(u[0], "Linux");
    if (ns_hostname(u[1], 65)) strcpy(u[1], "localhost");
    strcpy(u[2], "6.6.0-puredarwin");
    strcpy(u[3], "#1 SMP PureDarwin elftrans");
#ifdef ELFTRANS_GUEST_ARM64
    strcpy(u[4], "aarch64");
#else
    strcpy(u[4], "x86_64");
#endif
    strcpy(u[5], "(none)");
    return 0;
}

// real, effective and saved IDs, the saved one is the effective one
static long
sys_getresid(GuestRegs *r)
{
    uint32_t *real = (uint32_t *)(uintptr_t)SYS_ARG0(r), *effective = (uint32_t *)(uintptr_t)SYS_ARG1(r);
    uint32_t *saved = (uint32_t *)(uintptr_t)SYS_ARG2(r);

    if ((long)SYS_NR(r) == NR_getresuid)
        *real = ns_uid(getuid()), *effective = *saved = ns_uid(geteuid());
    else
        *real = ns_gid(getgid()), *effective = *saved = ns_gid(getegid());
    return 0;
}

static long
sys_getppid(GuestRegs *r)
{
    (void)r;
    return ns_parent_pid();
}

static long
sys_umask(GuestRegs *r)
{
    return umask((mode_t)SYS_ARG0(r));
}

static long
sys_chdir(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);

    if (ns_active()) {
        if (nr == NR_chdir && !SYS_ARG0(r)) return -14;
        return ns_chdir((int)SYS_ARG0(r), nr == NR_chdir ? (const char *)(uintptr_t)SYS_ARG0(r) : NULL);
    }
    if (nr == NR_chdir ? chdir((const char *)(uintptr_t)SYS_ARG0(r)) : fchdir((int)SYS_ARG0(r)))
        return -linux_error(errno);
    ns_fs_changed();
    return 0;
}

static long
sys_chmod(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);

    if (nr == NR_chmod) return chmod((const char *)(uintptr_t)SYS_ARG0(r), (mode_t)SYS_ARG1(r)) ? -linux_error(errno) : 0;
    if (nr == NR_fchmod) return fchmod((int)SYS_ARG0(r), (mode_t)SYS_ARG1(r)) ? -linux_error(errno) : 0;
    // fchmodat, and fchmodat2 with its flags: AT_SYMLINK_NOFOLLOW (0x100) and AT_EMPTY_PATH (0x1000)
    int dirfd = (int)SYS_ARG0(r) == -100 ? AT_FDCWD : (int)SYS_ARG0(r);
    int flags = nr == NR_fchmodat2 ? (int)SYS_ARG3(r) : 0;
    const char *path = (const char *)(uintptr_t)SYS_ARG1(r);
    if (flags & ~(0x100 | 0x1000)) return -22;
    if ((flags & 0x1000) && path && !*path)
        return (dirfd == AT_FDCWD ? chmod(".", (mode_t)SYS_ARG2(r)) : fchmod(dirfd, (mode_t)SYS_ARG2(r))) ?
            -linux_error(errno) : 0;
    return fchmodat(dirfd, path, (mode_t)SYS_ARG2(r), flags & 0x100 ? AT_SYMLINK_NOFOLLOW : 0) ?
        -linux_error(errno) : 0;
}

static long
sys_readv(GuestRegs *r)
{
    if (net_is_seqpacket((int)SYS_ARG0(r))) {
        int ignored;
        ssize_t got = net_seq_recv((int)SYS_ARG0(r), (const struct iovec *)(uintptr_t)SYS_ARG1(r), (int)SYS_ARG2(r), NULL, NULL,
            0, &ignored, 0);
        return got < 0 ? -linux_error(errno) : got;
    }
    struct iovec fewer[1024];
    int count = (int)SYS_ARG2(r);
    const struct iovec *iov = guest_iov((const struct iovec *)(uintptr_t)SYS_ARG1(r), &count, fewer);
    long result;
    // the records of a timerfd and the like go to the first buffer
    if (count > 0 && events_read((int)SYS_ARG0(r), iov->iov_base, iov->iov_len, &result))
        return result;
    ssize_t n = readv((int)SYS_ARG0(r), iov, count);
    return n < 0 ? -linux_error(errno) : n;
}

static long
sys_pwrite64(GuestRegs *r)
{
    ssize_t n = pwrite((int)SYS_ARG0(r), (const void *)(uintptr_t)SYS_ARG1(r), guest_count((size_t)SYS_ARG2(r)), (off_t)SYS_ARG3(r));
    return n < 0 ? -linux_error(errno) : n;
}

static long
sys_truncate(GuestRegs *r)
{
    return truncate((const char *)(uintptr_t)SYS_ARG0(r), (off_t)SYS_ARG1(r)) ? -linux_error(errno) : 0;
}

static long
sys_rmdir(GuestRegs *r)
{
    return rmdir((const char *)(uintptr_t)SYS_ARG0(r)) ? -linux_error(errno) : 0;
}

static long
sys_unlinkat(GuestRegs *r)
{
    int dirfd = (int)SYS_ARG0(r) == -100 ? AT_FDCWD : (int)SYS_ARG0(r), flags = (int)SYS_ARG2(r);

    if (flags & ~0x200) return -22;
    return unlinkat(dirfd, (const char *)(uintptr_t)SYS_ARG1(r), flags ? AT_REMOVEDIR : 0) ? -linux_error(errno) : 0;
}

// UTIME_NOW and UTIME_OMIT are (1 << 30) - 1 and - 2 on Linux, -1 and -2 on Darwin
static long
sys_utimensat(GuestRegs *r)
{
    int dirfd = (int)SYS_ARG0(r) == -100 ? AT_FDCWD : (int)SYS_ARG0(r), flags = (int)SYS_ARG3(r);
    const char *path = (const char *)(uintptr_t)SYS_ARG1(r);
    const struct timespec *guest = (const struct timespec *)(uintptr_t)SYS_ARG2(r);
    struct timespec times[2];

    if (flags & ~(0x100 | 0x1000)) return -22;
    for (int i = 0; guest && i < 2; ++i) {
        times[i] = guest[i];
        if (times[i].tv_nsec == (1L << 30) - 1) times[i].tv_nsec = UTIME_NOW;
        else if (times[i].tv_nsec == (1L << 30) - 2) times[i].tv_nsec = UTIME_OMIT;
    }
    // no path, or AT_EMPTY_PATH: the times of dirfd itself
    if (!path || (!*path && (flags & 0x1000)))
        return futimens(dirfd, guest ? times : NULL) ? -linux_error(errno) : 0;
    return utimensat(dirfd, path, guest ? times : NULL, flags & 0x100 ? AT_SYMLINK_NOFOLLOW : 0) ?
        -linux_error(errno) : 0;
}

// nanosleep and clock_nanosleep: an interrupted sleep reports what is left, as Linux does
static long
sys_nanosleep(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    const struct timespec *request = (const struct timespec *)(uintptr_t)(nr == NR_nanosleep ? SYS_ARG0(r) : SYS_ARG2(r));
    struct timespec *remain = (struct timespec *)(uintptr_t)(nr == NR_nanosleep ? SYS_ARG1(r) : SYS_ARG3(r));

    clockid_t clock = CLOCK_MONOTONIC;
    int absolute = nr == NR_clock_nanosleep && (SYS_ARG1(r) & 1);
    struct timespec now, left, end;

    if (!request)
        return -14;
    if (request->tv_sec < 0 || request->tv_nsec < 0 || request->tv_nsec >= 1000000000)
        return -22;
    // a relative sleep on the realtime clock does not follow a change to it
    if (nr == NR_clock_nanosleep && (native_clock((long)SYS_ARG0(r), &clock) || SYS_ARG0(r) == 3))
        return -22;
    if (!absolute && clock == CLOCK_REALTIME)
        clock = CLOCK_MONOTONIC;
    end = *request;
    if (!absolute) {
        end.tv_sec = (time_t)(guest_ns(end.tv_sec, end.tv_nsec) / 1000000000);
        clock_gettime(clock, &now);
        end.tv_sec += now.tv_sec, end.tv_nsec += now.tv_nsec;
        if (end.tv_nsec >= 1000000000) end.tv_sec++, end.tv_nsec -= 1000000000;
    }
    for (;;) {
        clock_gettime(clock, &now);
        left.tv_sec = end.tv_sec - now.tv_sec, left.tv_nsec = end.tv_nsec - now.tv_nsec;
        if (left.tv_nsec < 0) left.tv_sec--, left.tv_nsec += 1000000000;
        if (left.tv_sec < 0) return 0;
        if (signals_pending()) {
            if (!absolute && remain) *remain = left;
            return -4;
        }
        // Darwin may refuse a very long sleep
        if (left.tv_sec > 100000000) left.tv_sec = 100000000;
        if (nanosleep(&left, NULL) && errno != EINTR)
            return -linux_error(errno);
    }
}

#define NSYSCALLS 512
static long (*const syscalls[NSYSCALLS])(GuestRegs *) = {
    [NR_rt_sigaction] = sys_rt_sigaction,
    [NR_rt_sigprocmask] = sys_rt_sigprocmask,
    [NR_rt_sigreturn] = sys_rt_sigreturn,
    [NR_rt_sigsuspend] = sys_rt_sigsuspend,
    [NR_rt_sigpending] = sys_rt_sigpending,
    [NR_rt_sigtimedwait] = sys_rt_sigtimedwait,
    [NR_rt_sigqueueinfo] = sys_rt_sigqueueinfo,
    [NR_rt_tgsigqueueinfo] = sys_rt_sigqueueinfo,
    [NR_msync] = sys_memory,
    [NR_mincore] = sys_memory,
    [NR_mlock] = sys_memory,
    [NR_mlock2] = sys_memory,
    [NR_munlock] = sys_memory,
    [NR_mlockall] = sys_memory,
    [NR_munlockall] = sys_memory,
    [NR_sendfile] = sys_sendfile,
    [NR_copy_file_range] = sys_copy_file_range,
    [NR_close_range] = sys_close_range,
    [NR_preadv] = sys_preadv,
    [NR_pwritev] = sys_preadv,
    [NR_preadv2] = sys_preadv,
    [NR_pwritev2] = sys_preadv,
    [NR_readahead] = sys_readahead,
    [NR_sync_file_range] = sys_sync_part,
    [NR_syncfs] = sys_sync_part,
    [NR_setuid] = sys_set_ids,
    [NR_setgid] = sys_set_ids,
    [NR_setreuid] = sys_set_ids,
    [NR_setregid] = sys_set_ids,
    [NR_setresuid] = sys_set_ids,
    [NR_setresgid] = sys_set_ids,
    [NR_setfsuid] = sys_set_ids,
    [NR_setfsgid] = sys_set_ids,
    [NR_setgroups] = sys_setgroups,
    [NR_unshare] = sys_unshare,
    [NR_setns] = sys_setns,
    [NR_mount] = sys_mount,
    [NR_umount2] = sys_umount2,
    [NR_pivot_root] = sys_pivot_root,
    [NR_chroot] = sys_chroot,
    [NR_sethostname] = sys_sethostname,
    [NR_setdomainname] = sys_sethostname,
    [NR_getpriority] = sys_priority,
    [NR_setpriority] = sys_priority,
    [NR_sched_setparam] = sys_sched,
    [NR_sched_getparam] = sys_sched,
    [NR_sched_setscheduler] = sys_sched,
    [NR_sched_getscheduler] = sys_sched,
    [NR_sched_setaffinity] = sys_sched,
    [NR_getcpu] = sys_getcpu,
    [NR_capget] = sys_capability,
    [NR_capset] = sys_capability,
    [NR_personality] = sys_personality,
    [NR_timer_create] = sys_timer,
    [NR_timer_settime] = sys_timer,
    [NR_timer_gettime] = sys_timer,
    [NR_timer_getoverrun] = sys_timer,
    [NR_timer_delete] = sys_timer,
    [NR_kill] = sys_kill,
    [NR_sigaltstack] = sys_sigaltstack,
    [NR_tkill] = sys_tkill,
    [NR_nanosleep] = sys_nanosleep,
    [NR_lseek] = sys_lseek,
    [NR_ioctl] = sys_ioctl,
    [NR_pwrite64] = sys_pwrite64,
    [NR_readv] = sys_readv,
    [NR_sched_yield] = sys_sched_yield,
    [NR_madvise] = sys_madvise,
    [NR_setsockopt] = sys_setsockopt,
    [NR_getsockopt] = sys_getsockopt,
    [NR_uname] = sys_uname,
    [NR_sysinfo] = sys_sysinfo,
    [NR_truncate] = sys_truncate,
    [NR_getcwd] = sys_getcwd,
    [NR_chdir] = sys_chdir,
    [NR_fchdir] = sys_chdir,
    [NR_fchmod] = sys_chmod,
    [NR_umask] = sys_umask,
    [NR_getppid] = sys_getppid,
    [NR_setpgid] = sys_process_group,
    [NR_process_vm_readv] = sys_process_vm,
    [NR_process_vm_writev] = sys_process_vm,
    [NR_getitimer] = sys_itimer,
    [NR_setitimer] = sys_itimer,
    [NR_getrlimit] = sys_getrlimit,
    [NR_setrlimit] = sys_setrlimit,
    [NR_getrusage] = sys_getrusage,
    [NR_getgroups] = sys_getgroups,
    [NR_flock] = sys_flock,
    [NR_sync] = sys_sync,
    [NR_setsid] = sys_process_group,
    [NR_getpgid] = sys_process_group,
    [NR_getsid] = sys_process_group,
    [NR_getresuid] = sys_getresid,
    [NR_getresgid] = sys_getresid,
    [NR_prctl] = sys_prctl,
    [NR_sched_getaffinity] = sys_sched_getaffinity,
    [NR_fadvise64] = sys_fadvise64,
    [NR_clock_getres] = sys_clock_getres,
    [NR_unlinkat] = sys_unlinkat,
    [NR_fchmodat] = sys_chmod,
    [NR_fchmodat2] = sys_chmod,
    [NR_utimensat] = sys_utimensat,
    [NR_statx] = sys_statx,
    [NR_clock_nanosleep] = sys_nanosleep,
    [NR_tgkill] = sys_tgkill,
    [NR_read] = sys_read,
    [NR_write] = sys_write,
    [NR_close] = sys_close,
    [NR_fstat] = sys_stat,
    [NR_mmap] = sys_mmap,
    [NR_mprotect] = sys_mprotect,
    [NR_munmap] = sys_munmap,
    [NR_mremap] = sys_mremap,
    [NR_sched_get_priority_max] = sys_sched_priority_range,
    [NR_sched_get_priority_min] = sys_sched_priority_range,
    [NR_brk] = sys_brk,
    [NR_pread64] = sys_pread64,
    [NR_writev] = sys_writev,
    [NR_dup] = sys_dup,
    [NR_getpid] = sys_getpid,
    [NR_socket] = sys_socket,
    [NR_connect] = sys_connect,
    [NR_recvmmsg] = sys_mmsg,
    [NR_sendmmsg] = sys_mmsg,
    [NR_accept] = sys_accept,
    [NR_sendto] = sys_sendto,
    [NR_recvfrom] = sys_recvfrom,
    [NR_shutdown] = sys_shutdown,
    [NR_bind] = sys_connect,
    [NR_listen] = sys_listen,
    [NR_getsockname] = sys_sockname,
    [NR_getpeername] = sys_sockname,
    [NR_epoll_ctl] = sys_epoll,
    [NR_pselect6] = sys_select,
    [NR_epoll_pwait] = sys_epoll,
    [NR_timerfd_create] = sys_timerfd,
    [NR_timerfd_settime] = sys_timerfd,
    [NR_timerfd_gettime] = sys_timerfd,
    [NR_accept4] = sys_accept,
    [NR_eventfd2] = sys_eventfd,
    [NR_signalfd4] = sys_signalfd,
    [NR_epoll_create1] = sys_epoll,
    [NR_epoll_pwait2] = sys_epoll,
    [NR_sendmsg] = sys_sendmsg,
    [NR_recvmsg] = sys_recvmsg,
    [NR_socketpair] = sys_socket,
    [NR_clone] = sys_clone,
    [NR_clone3] = sys_clone3,
    [NR_times] = sys_times,
    [NR_pidfd_open] = sys_pidfd,
    [NR_pidfd_send_signal] = sys_pidfd,
    [NR_pidfd_getfd] = sys_pidfd,
    [NR_execve] = sys_execve,
    [NR_wait4] = sys_wait4,
    [NR_waitid] = sys_waitid,
    [NR_execveat] = sys_execve,
    [NR_exit] = sys_exit,
    [NR_fcntl] = sys_fcntl,
    [NR_fsync] = sys_fsync,
    [NR_fdatasync] = sys_fsync,
    [NR_ftruncate] = sys_ftruncate,
    [NR_readlinkat] = sys_readlink,
    [NR_fchown] = sys_fchown,
    [NR_fchownat] = sys_chown,
    [NR_gettimeofday] = sys_gettimeofday,
    [NR_getuid] = sys_getuid,
    [NR_getgid] = sys_getgid,
    [NR_geteuid] = sys_geteuid,
    [NR_getegid] = sys_getegid,
    [NR_statfs] = sys_statfs,
    [NR_fstatfs] = sys_statfs,
    [NR_gettid] = sys_gettid,
    [NR_futex] = sys_futex,
    [NR_getdents64] = sys_getdents64,
    [NR_set_tid_address] = sys_set_tid_address,
    [NR_clock_gettime] = sys_clock_gettime,
    [NR_exit_group] = sys_exit,
    [NR_openat] = sys_open,
    [NR_openat2] = sys_openat2,
    [NR_mkdirat] = sys_mkdir,
    [NR_newfstatat] = sys_stat,
    [NR_renameat] = sys_rename,
    [NR_renameat2] = sys_rename,
    [NR_linkat] = sys_link,
    [NR_mknodat] = sys_mknod,
    [NR_splice] = sys_splice,
    [NR_setxattr] = sys_xattr,
    [NR_lsetxattr] = sys_xattr,
    [NR_fsetxattr] = sys_xattr,
    [NR_getxattr] = sys_xattr,
    [NR_lgetxattr] = sys_xattr,
    [NR_fgetxattr] = sys_xattr,
    [NR_listxattr] = sys_xattr,
    [NR_llistxattr] = sys_xattr,
    [NR_flistxattr] = sys_xattr,
    [NR_removexattr] = sys_xattr,
    [NR_lremovexattr] = sys_xattr,
    [NR_fremovexattr] = sys_xattr,
    [NR_symlinkat] = sys_symlink,
    [NR_faccessat] = sys_faccessat,
    [NR_ppoll] = sys_poll,
    [NR_set_robust_list] = sys_set_robust_list,
    [NR_get_robust_list] = sys_get_robust_list,
    [NR_fallocate] = sys_fallocate,
    [NR_dup3] = sys_dup,
    [NR_pipe2] = sys_pipe,
    [NR_prlimit64] = sys_prlimit64,
    [NR_getrandom] = sys_getrandom,
    [NR_memfd_create] = sys_memfd_create,
    [NR_membarrier] = sys_membarrier,
    [NR_inotify_init1] = sys_inotify,
    [NR_semget] = sys_semaphore,
    [NR_semctl] = sys_semaphore,
    [NR_semop] = sys_semaphore,
    [NR_semtimedop] = sys_semaphore,
    [NR_msgget] = sys_message,
    [NR_msgctl] = sys_message,
    [NR_msgsnd] = sys_message,
    [NR_msgrcv] = sys_message,
    [NR_shmget] = sys_segment,
    [NR_shmctl] = sys_segment,
    [NR_shmat] = sys_segment,
    [NR_shmdt] = sys_segment,
    [NR_inotify_add_watch] = sys_inotify,
    [NR_inotify_rm_watch] = sys_inotify,
    [NR_rseq] = sys_rseq,
    [NR_faccessat2] = sys_faccessat,
#ifndef ELFTRANS_GUEST_ARM64
    [NR_open] = sys_open,
    [NR_inotify_init] = sys_inotify,
    [NR_creat] = sys_open,
    [NR_pause] = sys_pause,
    [NR_utime] = sys_utime,
    [NR_utimes] = sys_utime,
    [NR_futimesat] = sys_utime,
    [NR_stat] = sys_stat,
    [NR_lstat] = sys_stat,
    [NR_poll] = sys_poll,
    [NR_access] = sys_access,
    [NR_pipe] = sys_pipe,
    [NR_select] = sys_select,
    [NR_dup2] = sys_dup,
    [NR_fork] = sys_fork,
    [NR_vfork] = sys_fork,
    [NR_rename] = sys_rename,
    [NR_mkdir] = sys_mkdir,
    [NR_mknod] = sys_mknod,
    [NR_alarm] = sys_alarm,
    [NR_rmdir] = sys_rmdir,
    [NR_link] = sys_link,
    [NR_unlink] = sys_unlink,
    [NR_symlink] = sys_symlink,
    [NR_readlink] = sys_readlink,
    [NR_chmod] = sys_chmod,
    [NR_chown] = sys_chown,
    [NR_lchown] = sys_chown,
    [NR_getpgrp] = sys_process_group,
    [NR_arch_prctl] = sys_arch_prctl,
    [NR_time] = sys_time,
    [NR_epoll_create] = sys_epoll,
    [NR_epoll_wait] = sys_epoll,
    [NR_signalfd] = sys_signalfd,
    [NR_eventfd] = sys_eventfd,
#endif
};

// the calls that take a socket first
static int
socket_call(long nr)
{
    switch (nr) {
    case NR_connect: case NR_accept: case NR_accept4: case NR_bind: case NR_listen: case NR_shutdown:
    case NR_sendto: case NR_recvfrom: case NR_sendmsg: case NR_recvmsg: case NR_sendmmsg: case NR_recvmmsg:
    case NR_getsockname: case NR_getpeername: case NR_setsockopt: case NR_getsockopt:
        return 1;
    }
    return 0;
}

// /dev/shm, which a Darwin host does not have: guest paths under it are files in ELFTRANS_SHM_DIR, else
// $TMPDIR/elftrans-shm-<uid>. The directory is resolved once, as the kernel names mapped files by real path
static char shm_dir[PATH_MAX];
static pthread_once_t shm_once = PTHREAD_ONCE_INIT;

static void
shm_setup(void)
{
    const char *dir = getenv("ELFTRANS_SHM_DIR");
    char wanted[PATH_MAX];

    if (dir)
        snprintf(wanted, sizeof(wanted), "%s", dir);
    else
        snprintf(wanted, sizeof(wanted), "%s/elftrans-shm-%u", elftrans_tmp(),
            (unsigned)getuid());
    mkdir(wanted, 0700);
    if (!realpath(wanted, shm_dir))
        shm_dir[0] = 0;
}

// NULL when there is none
const char *
elftrans_shm_dir(void)
{
    pthread_once(&shm_once, shm_setup);
    return shm_dir[0] ? shm_dir : NULL;
}

// the guest's name for a host file in the shm directory, NULL for any other
const char *
elftrans_shm_guest_name(const char *host, char *out, size_t size)
{
    pthread_once(&shm_once, shm_setup);
    size_t n = strlen(shm_dir);
    if (!n || strncmp(host, shm_dir, n) || host[n] != '/')
        return NULL;
    snprintf(out, size, "/dev/shm%s", host + n);
    return out;
}

static const char *
shm_host_path(const char *guest, char *out)
{
    if (guest && !strncmp(guest, "/dev/pts/", 9))
        return tty_host_path(guest, out);
    if (!guest || strncmp(guest, "/dev/shm", 8) || (guest[8] && guest[8] != '/'))
        return guest;
    pthread_once(&shm_once, shm_setup);
    if (!shm_dir[0] || snprintf(out, PATH_MAX, "%s%s", shm_dir, guest + 8) >= PATH_MAX)
        return guest;
    return out;
}

// which arguments of a path-taking syscall are paths: bit 0 rdi, 1 rsi, 2 rdx, 3 r10
static unsigned char
path_args(long nr)
{
    switch (nr) {
#ifndef ELFTRANS_GUEST_ARM64
    case NR_open: case NR_stat: case NR_lstat: case NR_access: case NR_mkdir: case NR_rmdir: case NR_unlink:
    case NR_readlink: case NR_chmod: case NR_chown: case NR_lchown:
    case NR_mknod: case NR_creat: case NR_utime: case NR_utimes:
        return 1;
    case NR_rename: case NR_link: case NR_symlink:
        return 3;
#endif
#ifndef ELFTRANS_GUEST_ARM64
    case NR_futimesat:
        return 2;
#endif
    case NR_truncate: case NR_chdir: case NR_statfs:
    case NR_setxattr: case NR_lsetxattr: case NR_getxattr: case NR_lgetxattr: case NR_listxattr: case NR_llistxattr:
    case NR_removexattr: case NR_lremovexattr:
        return 1;
    case NR_openat: case NR_mkdirat: case NR_mknodat: case NR_fchownat: case NR_newfstatat: case NR_unlinkat:
    case NR_readlinkat: case NR_fchmodat: case NR_faccessat: case NR_utimensat: case NR_statx:
    case NR_openat2: case NR_faccessat2: case NR_inotify_add_watch: case NR_fchmodat2:
        return 2;
    case NR_renameat: case NR_linkat: case NR_renameat2:
        return 2 | 8;
    case NR_symlinkat:
        return 4;
    default:
        return 0;
    }
}

static long
shm_rewrite(GuestRegs *r, long nr, char (*buffers)[PATH_MAX])
{
    unsigned char which = path_args(nr);
    uint64_t *slots[4] = { &SYS_ARG0(r), &SYS_ARG1(r), &SYS_ARG2(r), &SYS_ARG3(r) };

    if (ns_active()) {
        long error = ns_rewrite(r, nr, which, buffers);

        // what is left is a name below one of elftrans's own directories
        if (error || nr == NR_openat2)
            return error;
    }
    for (int i = 0, used = 0; i < 4 && which; i++) {
        if (!(which & (1 << i)) || used == 2)
            continue;
        const char *guest = (const char *)(uintptr_t)*slots[i], *host = guest;
        // the descriptor a relative name starts from comes right before it, in every call that has one
        host = procfs_at(i && !(which & (1 << (i - 1))) ? (int)*slots[i - 1] : -1, guest, buffers[used]);
        if (host == guest)
            host = shm_host_path(guest, buffers[used]);
        if (host != guest)
            *slots[i] = (uintptr_t)host, used++;
    }
    return 0;
}

// Syscall User Dispatch, per thread as on Linux: with the selector at BLOCK, a syscall from outside the allowed
// range is not made, the thread gets SIGSYS (SYS_USER_DISPATCH) with the number and the address after it

static int
sud_blocks(const GuestRegs *r)
{
    uintptr_t site = GUEST_PC(r) - SYS_INSN_LEN;

    if (!sud.on || (site >= sud.lo && site < sud.hi))
        return 0;
    uint8_t selector = sud.selector ? *sud.selector : 0;
    if (selector == 0)
        return 0;
    // any other selector value is a fault on Linux: SIGSYS all the same, with no handler it kills
    signals_sigsys(GUEST_PC(r), (int)SYS_NR(r));
    return 1;
}

// the calls a handler always ends, SA_RESTART or not
static int
no_restart(long nr)
{
    switch (nr) {
#ifndef ELFTRANS_GUEST_ARM64
    case NR_poll: case NR_select: case NR_pause: case NR_epoll_wait:
#endif
    case NR_pselect6: case NR_ppoll: case NR_rt_sigsuspend: case NR_rt_sigtimedwait: case NR_epoll_pwait:
    case NR_epoll_pwait2: case NR_nanosleep: case NR_clock_nanosleep: case NR_semop: case NR_semtimedop:
    case NR_msgsnd: case NR_msgrcv:
        return 1;
    default:
        return 0;
    }
}

// one Linux syscall, or a signal, on the guest's own thread: a pending signal, or one that interrupts a blocking
// call, makes the syscall restart or fail as SA_RESTART says once the signal is delivered on the way out
// where a fault in a syscall's own work goes back to, while one runs
static __thread jmp_buf fault_point;
static __thread volatile int fault_armed;

static void
fault_land(void)
{
    _longjmp(fault_point, 1);
}

// a host fault, asked by the signal handler: true when a syscall was at work, whose guest gave a pointer that is no
// good. The handler returns into fault_land, a longjmp from inside it would leave the signal stack in use
int
elftrans_fault(uintptr_t *pc, uintptr_t *sp)
{
    if (!fault_armed)
        return 0;
    fault_armed = 0;
    if (trace_limit) {
        char line[96];
        int n = snprintf(line, sizeof(line), "elftrans: fault at %#lx in a syscall, EFAULT\n", (unsigned long)*pc);
        if (n > 0) write(2, line, (size_t)n);
    }
    *pc = (uintptr_t)fault_land;
    *sp = (*sp - 256) & ~(uintptr_t)15;
#ifndef __aarch64__
    // as after a call
    *sp -= 8;
#endif
    return 1;
}

static long
make_syscall(long nr, GuestRegs *r, char (*paths)[PATH_MAX])
{
    // a path under /dev/shm is the shm directory's
    long result = paths ? shm_rewrite(r, nr, paths) : 0;
    if (!result) {
        uint64_t pids[3];

        if (!(result = ns_pids_in(nr, r, pids)))
            result = socket_call(nr) && events_not_socket((int)SYS_ARG0(r)) ? -88 : syscalls[nr](r);
        if (result != SYSCALL_RESTORED)
            result = ns_pids_out(nr, r, pids, result);
    }
    return result;
}

static __attribute__((noinline)) long
run_syscall(long nr, GuestRegs *r, char (*paths)[PATH_MAX])
{
    if (_setjmp(fault_point))
        return -14;
    fault_armed = 1;
    long result = make_syscall(nr, r, paths);
    fault_armed = 0;
    return result;
}

#ifdef ELFTRANS_COMPAT32
static __thread uintptr_t guest32_sp;

long
compat32_call(long nr, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f)
{
    GuestRegs q = { .rax = (uint64_t)nr, .rdi = a, .rsi = b, .rdx = c, .r10 = d, .r8 = e, .r9 = f, .rsp = guest32_sp };
    char paths[2][PATH_MAX];

    paths[0][0] = 0;
    return nr >= 0 && nr < NSYSCALLS && syscalls[nr] ? make_syscall(nr, &q, path_args(nr) ? paths : NULL) : -38;
}

// the calls that work on the guest's own registers, the rest is translated
static long
make_syscall32(GuestRegs *r)
{
    CloneRequest want = {0};

    switch ((int32_t)r->rax) {
    case 1: case 252:
        return compat32_call((int32_t)r->rax == 1 ? NR_exit : NR_exit_group, r->rbx, 0, 0, 0, 0, 0);
    case 2:
        want.flags = 17;
        return linux_fork(r, &want);
    case 190:
        want.flags = 0x4100 | 17;
        return linux_fork(r, &want);
    case 120:
        // flags, stack, parent's tid, thread pointer, child's tid
        want.flags = (uint32_t)r->rbx, want.stack = (uint32_t)r->rcx, want.tls = (uint32_t)r->rsi;
        want.parent_tid = want.pidfd = (int *)(uintptr_t)(uint32_t)r->rdx;
        want.child_tid = (int *)(uintptr_t)(uint32_t)r->rdi;
        return (want.flags & 0x1000) && (want.flags & 0x100000) ? -22 : clone_request(r, &want);
    case 435:
        return clone3_request(r, (const void *)(uintptr_t)(uint32_t)r->rbx, (uint32_t)r->rcx);
    case 119: case 173:
        return compat32_sigreturn(r, (int32_t)r->rax == 173);
    default:
        return compat32_syscall(r);
    }
}

static __attribute__((noinline)) long
run_syscall32(GuestRegs *r)
{
    if (_setjmp(fault_point))
        return -14;
    fault_armed = 1;
    long result = make_syscall32(r);
    fault_armed = 0;
    return result;
}

static void
dispatch32(GuestRegs *r)
{
    long nr = (int32_t)r->rax, result;
    // brk, mmap, munmap, ipc, mprotect, mremap, mmap2, madvise, shmat and shmdt
    int vm_op = nr == 45 || nr == 90 || nr == 91 || nr == 117 || nr == 125 || nr == 163 || nr == 192 || nr == 219 ||
        nr == 397 || nr == 398;

    guest32_sp = r->rsp;
    if (sud_blocks(r))
        return;
    if (vm_op)
        atomic_fetch_add(&elftrans_maps_generation, 1);
    result = signals_pending() ? LINUX_ERESTARTNOINTR : run_syscall32(r);
    while (result == -4 && !signals_pending())
        result = run_syscall32(r);
    if (result == -4)
        result = compat32_no_restart(nr) ? LINUX_ERESTARTNOHAND : LINUX_ERESTARTSYS;
    if (vm_op) {
        procfs_forget_regions(0, UINT64_MAX);
        atomic_fetch_add(&elftrans_maps_generation, 1);
    }
    if (__sync_fetch_and_add(&traced_syscalls, 1) < trace_limit) {
        char line[160];
        int n = snprintf(line, sizeof(line), "elftrans: [%d.%d] i386 syscall %ld (%#x, %#x, %#x, %#x, %#x, %#x) -> %ld\n",
            (int)getpid(), guest_tid, nr, (uint32_t)r->rbx, (uint32_t)r->rcx, (uint32_t)r->rdx, (uint32_t)r->rsi,
            (uint32_t)r->rdi, (uint32_t)r->rbp, result);

        if (n > 0 && n < (int)sizeof(line)) write(2, line, (size_t)n);
    }
    if (result != SYSCALL_RESTORED)
        r->rax = (uint64_t)result;
}
#endif

static void
dispatch(GuestRegs *r)
{
#ifdef ELFTRANS_COMPAT32
    if (elftrans_guest32) {
        if (r->kind == FRAME_SYSCALL)
            dispatch32(r);
        signals_deliver(r);
        r->gs = gs_block;
        guest_in_host = 0;
        return;
    }
#endif
    if (r->kind == FRAME_SYSCALL) {
        long nr = (long)SYS_NR(r);
        if (sud_blocks(r)) {
            signals_deliver(r);
            r->gs = gs_block;
            guest_in_host = 0;
            return;
        }
        // the paths a call is given instead of its own, the guest's registers keep its own pointers
        char shm_paths[2][PATH_MAX];
        shm_paths[0][0] = 0;
        uint64_t saved[4] = { SYS_ARG0(r), SYS_ARG1(r), SYS_ARG2(r), SYS_ARG3(r) };
        int rewritten = path_args(nr) != 0;
        uint64_t saved_a0 = SYS_ARG0(r), saved_a1 = SYS_ARG1(r);
        int vm_op = (nr == NR_mmap || nr == NR_mprotect || nr == NR_munmap || nr == NR_brk ||
            nr == NR_mremap || nr == NR_madvise || nr == NR_shmat || nr == NR_shmdt);
        // mmap, mprotect, munmap, brk, mremap, madvise, shmat, shmdt: /proc/self/maps is made again
        if (vm_op)
            atomic_fetch_add(&elftrans_maps_generation, 1);
        // a signal that is there already comes first, and the call, not begun, is made after it whatever SA_RESTART says
        long result = signals_pending() ? LINUX_ERESTARTNOINTR :
            nr >= 0 && nr < NSYSCALLS && syscalls[nr] ? run_syscall(nr, r, rewritten ? shm_paths : NULL) : -38;

        // interrupted by something that is no signal of the guest's: as if it had not been
        while (result == -4 && !signals_pending())
            result = run_syscall(nr, r, NULL);
        if (result == -4)
            result = no_restart(nr) ? LINUX_ERESTARTNOHAND : LINUX_ERESTARTSYS;
        // and again once the change is made, a read in between would have kept the old map
        if (vm_op) {
            uint64_t lo = saved_a0, len = saved_a1;
            if (nr == NR_mmap && result > 0)
                lo = (uint64_t)result;
            if (nr == NR_mremap || nr == NR_brk || nr == NR_shmat || nr == NR_shmdt || len > UINT64_MAX - lo)
                procfs_forget_regions(0, UINT64_MAX);
            else
                procfs_forget_regions(lo & ~(PAGE - 1), lo + len);
            atomic_fetch_add(&elftrans_maps_generation, 1);
        }
        if (rewritten && result != SYSCALL_RESTORED)
            SYS_ARG0(r) = saved[0], SYS_ARG1(r) = saved[1], SYS_ARG2(r) = saved[2], SYS_ARG3(r) = saved[3];
        unsigned trace_index = __sync_fetch_and_add(&traced_syscalls, 1);
        if (trace_index < trace_limit) {
            char line[384];
            const char *path = result == -14 ? NULL : trace_path(nr, r);
            int size = nr == NR_mmap || nr == NR_mprotect || nr == NR_mremap || nr == NR_fcntl || nr == NR_futex ?
                snprintf(line, sizeof(line), "elftrans: syscall %ld (0x%lx, 0x%lx, 0x%lx, 0x%lx, 0x%lx) -> %ld\n", nr,
                    (unsigned long)SYS_ARG0(r), (unsigned long)SYS_ARG1(r), (unsigned long)SYS_ARG2(r),
                    (unsigned long)SYS_ARG3(r), (unsigned long)SYS_ARG4(r), result) :
                nr == NR_ioctl ?
                snprintf(line, sizeof(line), "elftrans: syscall %ld (fd %d, 0x%lx) -> %ld\n", nr, (int)SYS_ARG0(r),
                    (unsigned long)SYS_ARG1(r), result) :
                path ? snprintf(line, sizeof(line), "elftrans: syscall %ld (%.160s%s%.160s) -> %ld\n", nr, path,
                    rewritten && shm_paths[0][0] ? " is " : "", rewritten ? shm_paths[0] : "", result) :
                snprintf(line, sizeof(line), "elftrans: syscall %ld -> %ld\n", nr, result);
            // ELFTRANS_TRACE_PID=1 tells the processes and threads of a traced tree apart
            if (size > 0 && size < (int)sizeof(line)) {
                static int tag = -1;
                if (tag < 0) tag = getenv("ELFTRANS_TRACE_PID") != NULL;
                if (tag) {
                    char out[448];
                    uint64_t tid = 0;
                    pthread_threadid_np(NULL, &tid);
                    int n = snprintf(out, sizeof(out), "[%d.%llu] %s", (int)getpid(), (unsigned long long)tid, line);
                    if (n > 0 && n < (int)sizeof(out)) write(2, out, (size_t)n);
                } else {
                    write(2, line, (size_t)size);
                }
            }
        }
        if (result != SYSCALL_RESTORED) {
            SYS_RET(r) = (uint64_t)result;
#ifndef ELFTRANS_GUEST_ARM64
            r->rcx = r->rip, r->r11 = r->rflags;
#endif
        }
    }
    signals_deliver(r);
    // the way out loads the guest's GS base through this thread's block: after a fork or exec attempt the
    // thread may have a new one
    r->gs = gs_block;
    guest_in_host = 0;
}

#ifdef ELFTRANS_FEX
void
elftrans_dispatch(GuestRegs *r)
{
    guest_in_host = 1;
    dispatch(r);
}
#else
void elftrans_on_stack(GuestRegs *r, uintptr_t top, void (*run)(GuestRegs *));

__asm__(
    ".text\n"
    ".globl _elftrans_on_stack\n"
    ".p2align 4\n"
    "_elftrans_on_stack:\n"
#ifdef __aarch64__
    "    stp x29, x30, [sp, #-16]!\n"
    "    mov x29, sp\n"
    "    mov sp, x1\n"
    "    blr x2\n"
    "    mov sp, x29\n"
    "    ldp x29, x30, [sp], #16\n"
    "    ret\n"
#else
    "    pushq %rbp\n"
    "    movq %rsp, %rbp\n"
    "    movq %rsi, %rsp\n"
    "    callq *%rdx\n"
    "    movq %rbp, %rsp\n"
    "    popq %rbp\n"
    "    retq\n"
#endif
);

// the saved registers stay on the guest's stack, only the work is done elsewhere
void
elftrans_dispatch(GuestRegs *r)
{
    guest_in_host = 1;
    if (host_stack)
        elftrans_on_stack(r, host_stack, dispatch);
    else
        dispatch(r);
}
#endif

#ifndef ELFTRANS_FEX
#ifdef __aarch64__
_Static_assert(offsetof(GuestRegs, sp) == 248 && offsetof(GuestRegs, pc) == 256 &&
    offsetof(GuestRegs, pstate) == 264 && offsetof(GuestRegs, fpstate) == 272 &&
    offsetof(GuestRegs, kind) == 280 && offsetof(GuestRegs, orig_x0) == 288 &&
    offsetof(GuestRegs, gs) == 296 &&
    offsetof(GsBlock, host) == 0 && offsetof(GsBlock, guest) == 8 && offsetof(GsBlock, active) == 16 &&
    offsetof(GsBlock, magic) == 24, "elftrans_entry arm64 offsets");

extern const char elftrans_restore_brk;

// x19 holds the saved GuestRegs frame, sp points to its 528-byte FPSIMD area
__asm__(
    ".text\n"
    ".globl _elftrans_entry\n"
    ".p2align 2\n"
    "_elftrans_entry:\n"
    // restore host TPIDRRO_EL0 (libSystem TSD) before any host code
    "    ldr x9, [x19, #296]\n"
    "    cbz x9, 5f\n"
    "    ldr x10, [x9, #16]\n"
    "    cbz x10, 5f\n"
    "    str xzr, [x9, #16]\n"
    "    ldr x0, [x9, #0]\n"
    "    mov x3, #2\n"
    "    movz x16, #0x8000, lsl #16\n"
    "    svc #0x80\n"
    "5:  ldr x9, [x19, #272]\n"
    "    stp q0,  q1,  [x9, #0]\n"
    "    stp q2,  q3,  [x9, #32]\n"
    "    stp q4,  q5,  [x9, #64]\n"
    "    stp q6,  q7,  [x9, #96]\n"
    "    stp q8,  q9,  [x9, #128]\n"
    "    stp q10, q11, [x9, #160]\n"
    "    stp q12, q13, [x9, #192]\n"
    "    stp q14, q15, [x9, #224]\n"
    "    stp q16, q17, [x9, #256]\n"
    "    stp q18, q19, [x9, #288]\n"
    "    stp q20, q21, [x9, #320]\n"
    "    stp q22, q23, [x9, #352]\n"
    "    stp q24, q25, [x9, #384]\n"
    "    stp q26, q27, [x9, #416]\n"
    "    stp q28, q29, [x9, #448]\n"
    "    stp q30, q31, [x9, #480]\n"
    "    mrs x10, fpsr\n"
    "    str w10, [x9, #512]\n"
    "    mrs x10, fpcr\n"
    "    str w10, [x9, #516]\n"
    "    mov x0, x19\n"
    "    bl _elftrans_dispatch\n"
    "    ldr x9, [x19, #272]\n"
    "    ldp q0,  q1,  [x9, #0]\n"
    "    ldp q2,  q3,  [x9, #32]\n"
    "    ldp q4,  q5,  [x9, #64]\n"
    "    ldp q6,  q7,  [x9, #96]\n"
    "    ldp q8,  q9,  [x9, #128]\n"
    "    ldp q10, q11, [x9, #160]\n"
    "    ldp q12, q13, [x9, #192]\n"
    "    ldp q14, q15, [x9, #224]\n"
    "    ldp q16, q17, [x9, #256]\n"
    "    ldp q18, q19, [x9, #288]\n"
    "    ldp q20, q21, [x9, #320]\n"
    "    ldp q22, q23, [x9, #352]\n"
    "    ldp q24, q25, [x9, #384]\n"
    "    ldp q26, q27, [x9, #416]\n"
    "    ldp q28, q29, [x9, #448]\n"
    "    ldp q30, q31, [x9, #480]\n"
    "    ldr w10, [x9, #512]\n"
    "    msr fpsr, x10\n"
    "    ldr w10, [x9, #516]\n"
    "    msr fpcr, x10\n"
    "    mov x0, x19\n"
    "    b _elftrans_restore\n"
    ".globl _elftrans_restore\n"
    ".p2align 2\n"
    "_elftrans_restore:\n"
    "    mov x19, x0\n"
    // load guest TLS into TPIDRRO_EL0 (even when 0, so guest mrs tpidr_el0 never sees Darwin TSD)
    "    ldr x9, [x19, #296]\n"
    "    cbz x9, 6f\n"
    "    mov x10, #1\n"
    "    str x10, [x9, #16]\n"
    "    ldr x0, [x9, #8]\n"
    "    mov x3, #2\n"
    "    movz x16, #0x8000, lsl #16\n"
    "    svc #0x80\n"
    // FRAME_SIGNAL: trap into SIGTRAP handler so kernel sigreturn restores all 31 GPRs + sp + pc + nzcv
    "6:  ldr x10, [x19, #280]\n"
    "    cmp x10, #1\n"
    "    b.ne 7f\n"
    "    mov x0, x19\n"
    ".globl _elftrans_restore_brk\n"
    "_elftrans_restore_brk:\n"
    "    brk #0x515f\n"
    // FRAME_SYSCALL: fast EL0 return via x16 (IP0)
    "7:  ldr x10, [x19, #264]\n"
    "    msr nzcv, x10\n"
    "    ldr x10, [x19, #248]\n"
    "    mov sp, x10\n"
    "    ldp x0,  x1,  [x19, #0]\n"
    "    ldp x2,  x3,  [x19, #16]\n"
    "    ldp x4,  x5,  [x19, #32]\n"
    "    ldp x6,  x7,  [x19, #48]\n"
    "    ldp x8,  x9,  [x19, #64]\n"
    "    ldp x10, x11, [x19, #80]\n"
    "    ldp x12, x13, [x19, #96]\n"
    "    ldp x14, x15, [x19, #112]\n"
    "    ldp x17, x18, [x19, #136]\n"
    "    ldp x20, x21, [x19, #160]\n"
    "    ldp x22, x23, [x19, #176]\n"
    "    ldp x24, x25, [x19, #192]\n"
    "    ldp x26, x27, [x19, #208]\n"
    "    ldp x28, x29, [x19, #224]\n"
    "    ldr x30, [x19, #240]\n"
    "    ldr x16, [x19, #256]\n"
    "    ldr x19, [x19, #152]\n"
    "    br x16\n");

uintptr_t
push_frame(GuestRegs *g, uint64_t kind)
{
    uintptr_t regs = (g->sp - signal_reserve - sizeof(GuestRegs)) & ~(uintptr_t)15;
    uintptr_t area = (regs - A64_FPSTATE_SIZE) & ~(uintptr_t)15;

    memset((void *)area, 0, A64_FPSTATE_SIZE);
    g->fpstate = area, g->kind = kind, g->orig_x0 = g->x[0], g->gs = gs_block;
    *(GuestRegs *)regs = *g;
    return regs;
}

#define FROM_STATE(g, s) do { \
    for (int _i = 0; _i < 29; ++_i) (g)->x[_i] = (s)->__x[_i]; \
    (g)->x[29] = (s)->__fp, (g)->x[30] = (s)->__lr; \
    (g)->sp = (s)->__sp, (g)->pc = (s)->__pc, (g)->pstate = (s)->__cpsr; \
} while (0)

void trap(int sig, siginfo_t *info, void *context);
void
trap(int sig, siginfo_t *info, void *context)
{
    ucontext_t *uc = context;
    arm_thread_state64_t *s = &uc->uc_mcontext->__ss;
    uintptr_t pc = (uintptr_t)s->__pc;
    uint32_t insn;
    GuestRegs g;

    (void)sig, (void)info;
    // internal FRAME_SIGNAL restore trap: copy all 31 GPRs + sp + pc + nzcv into kernel sigreturn frame
    if (pc == (uintptr_t)&elftrans_restore_brk) {
        const GuestRegs *r = (const GuestRegs *)(uintptr_t)s->__x[0];
        for (int i = 0; i < 29; ++i) s->__x[i] = r->x[i];
        s->__fp = r->x[29], s->__lr = r->x[30];
        s->__sp = r->sp, s->__pc = r->pc;
        s->__cpsr = (s->__cpsr & ~0xf0000000U) | ((uint32_t)r->pstate & 0xf0000000U);
        return;
    }
    memcpy(&insn, (const void *)pc, 4);
    // a breakpoint of the guest's own, how many programs end themselves
    if (!is_syscall_site(pc)) {
        signals_trap(sig, info, context);
        return;
    }
    // rewritten msr tpidr_el0, xN -> brk #(0x5160 + Rt)
    if ((insn & ELFAOT_A64_BRK_TP_MASK) == ELFAOT_A64_BRK_SET_TP) {
        unsigned rt = (insn >> 5) & 0x1fU;
        uint64_t val = rt == 31 ? 0 : rt == 29 ? s->__fp : rt == 30 ? s->__lr : s->__x[rt];
        set_fs_base(val);
        s->__pc = pc + 4;
        return;
    }
    if (insn != ELFAOT_A64_BRK_SYSCALL)
        _exit(127);
    FROM_STATE(&g, s);
    g.pc = pc + 4;
    s->__x[19] = push_frame(&g, FRAME_SYSCALL);
    s->__sp = g.fpstate;
    s->__pc = (uint64_t)(uintptr_t)elftrans_entry;
}

ELFTRANS_GS_HANDLER(elftrans_trap_gs, trap)

kern_return_t
catch_mach_exception_raise_state(mach_port_t port, exception_type_t exception, const mach_exception_data_t code,
    mach_msg_type_number_t code_count, int *flavor, const thread_state_t old_state, mach_msg_type_number_t old_count,
    thread_state_t new_state, mach_msg_type_number_t *new_count)
{
    arm_thread_state64_t s;
    GuestRegs g;
    uint32_t insn;

    (void)port, (void)code, (void)code_count;
    if (exception == EXC_BAD_ACCESS && *flavor == ARM_THREAD_STATE64 && old_count >= ARM_THREAD_STATE64_COUNT) {
        crash_dump(EXC_BAD_ACCESS, code_count > 1 ? (void *)(uintptr_t)code[1] : NULL,
            (const arm_thread_state64_t *)old_state);
        return KERN_FAILURE;
    }
    if (exception != EXC_SYSCALL || *flavor != ARM_THREAD_STATE64 || old_count < ARM_THREAD_STATE64_COUNT)
        return KERN_FAILURE;
    memcpy(&s, old_state, sizeof(s));
    FROM_STATE(&g, &s);
    memcpy(&insn, (const void *)(uintptr_t)(s.__pc - 4), 4);
    if (insn != ELFAOT_A64_SVC0)
        return KERN_FAILURE;
    s.__x[19] = push_frame(&g, FRAME_SYSCALL);
    s.__sp = g.fpstate;
    s.__pc = (uint64_t)(uintptr_t)elftrans_entry;
    memcpy(new_state, &s, sizeof(s));
    *new_count = ARM_THREAD_STATE64_COUNT;
    return KERN_SUCCESS;
}
#else
_Static_assert(offsetof(GuestRegs, rip) == 128 && offsetof(GuestRegs, rflags) == 136 &&
    offsetof(GuestRegs, xsave) == 144 && offsetof(GuestRegs, gs) == 168 && offsetof(GuestRegs, kind) == 152 &&
    offsetof(GuestRegs, iret) == 176 &&
    offsetof(GsBlock, host) == 0 && offsetof(GsBlock, guest) == 8 && offsetof(GsBlock, active) == 16 &&
    offsetof(GsBlock, magic) == 24, "elftrans_entry offsets");

// rbx holds the saved frame, rsp its FP area: the guest's FP and vector state is saved there, then the
// translation runs, then everything goes back, the vector state with xrstor (fxrstor without XSAVE)
__asm__(
    ".text\n"
    ".globl _elftrans_entry\n"
    "_elftrans_entry:\n"
    // the guest's GS base out, libSystem's back, before any host code
    "    movq 168(%rbx), %rax\n"
    "    testq %rax, %rax\n"
    "    jz 5f\n"
    "    cmpq $0, 16(%rax)\n"
    "    je 5f\n"
    "    movq $0, 16(%rax)\n"
    "    movq 0(%rax), %rdi\n"
    "    movl $0x3000003, %eax\n"
    "    syscall\n"
    ".globl _elftrans_entry_saved\n"
    "_elftrans_entry_saved:\n"
    "5:  movq 144(%rbx), %rdi\n"
    "    movl $-1, %eax\n"
    "    movl $-1, %edx\n"
    "    cmpb $0, _elftrans_have_xsave(%rip)\n"
    "    je 1f\n"
    "    xsave64 (%rdi)\n"
    "    jmp 2f\n"
    "1:  fxsave64 (%rdi)\n"
    "2:  movq %rbx, %rdi\n"
    "    callq _elftrans_dispatch\n"
    "    movq 144(%rbx), %rsi\n"
    "    movl $-1, %eax\n"
    "    movl $-1, %edx\n"
    "    cmpb $0, _elftrans_have_xsave(%rip)\n"
    "    je 3f\n"
    "    xrstor64 (%rsi)\n"
    "    jmp 4f\n"
    "3:  fxrstor64 (%rsi)\n"
    "4:  movq %rbx, %rdi\n"
    "    jmp _elftrans_restore\n"
    ".globl _elftrans_restore\n"
    "_elftrans_restore:\n"
#ifdef ELFTRANS_COMPAT32
    "    cmpb $0, _elftrans_guest32(%rip)\n"
    "    jne _elftrans_restore32\n"
#endif
    // the guest's GS base, when it set one
    "    movq 168(%rdi), %rax\n"
    "    testq %rax, %rax\n"
    "    jz 6f\n"
    "    cmpq $0, 8(%rax)\n"
    "    je 6f\n"
    "    movq $1, 16(%rax)\n"
    "    pushq %rdi\n"
    "    movq 8(%rax), %rdi\n"
    "    movl $0x3000003, %eax\n"
    "    syscall\n"
    "    popq %rdi\n"
    // after a signal (rt_sigreturn, or an interrupted guest) rcx and r11 are the guest's too: iretq through the
    // frame's own iret area loads rip, rflags and rsp at once, nothing is written to the guest's stack
    "6:  cmpq $1, 152(%rdi)\n"
    "    jne 7f\n"
    "    movq 128(%rdi), %rax\n"
    "    movq %rax, 176(%rdi)\n"
    "    xorl %eax, %eax\n"
    "    movw %cs, %ax\n"
    "    movq %rax, 184(%rdi)\n"
    "    movq 136(%rdi), %rax\n"
    "    movq %rax, 192(%rdi)\n"
    "    movq 56(%rdi), %rax\n"
    "    movq %rax, 200(%rdi)\n"
    "    xorl %eax, %eax\n"
    "    movw %ss, %ax\n"
    "    movq %rax, 208(%rdi)\n"
    "    movq 0(%rdi), %rax\n"
    "    movq 8(%rdi), %rbx\n"
    "    movq 16(%rdi), %rcx\n"
    "    movq 24(%rdi), %rdx\n"
    "    movq 32(%rdi), %rsi\n"
    "    movq 48(%rdi), %rbp\n"
    "    movq 64(%rdi), %r8\n"
    "    movq 72(%rdi), %r9\n"
    "    movq 80(%rdi), %r10\n"
    "    movq 88(%rdi), %r11\n"
    "    movq 96(%rdi), %r12\n"
    "    movq 104(%rdi), %r13\n"
    "    movq 112(%rdi), %r14\n"
    "    movq 120(%rdi), %r15\n"
    "    leaq 176(%rdi), %rsp\n"
    "    movq 40(%rdi), %rdi\n"
    "    iretq\n"
    "7:  pushq 136(%rdi)\n"
    "    popfq\n"
    "    movq 0(%rdi), %rax\n"
    "    movq 8(%rdi), %rbx\n"
    "    movq 24(%rdi), %rdx\n"
    "    movq 32(%rdi), %rsi\n"
    "    movq 48(%rdi), %rbp\n"
    "    movq 64(%rdi), %r8\n"
    "    movq 72(%rdi), %r9\n"
    "    movq 80(%rdi), %r10\n"
    "    movq 96(%rdi), %r12\n"
    "    movq 104(%rdi), %r13\n"
    "    movq 112(%rdi), %r14\n"
    "    movq 120(%rdi), %r15\n"
    "    movq 128(%rdi), %rcx\n"
    "    movq 136(%rdi), %r11\n"
    "    movq 56(%rdi), %rsp\n"
    "    movq 40(%rdi), %rdi\n"
    "    jmpq *%rcx\n");

// below the red zone, room for a Linux signal frame, then the saved registers and their FP area: the caller
// starts the thread at elftrans_entry with rbx at the registers and rsp at the FP area
uintptr_t
push_frame(GuestRegs *g, uint64_t kind)
{
    uintptr_t regs = (g->rsp - 128 - signal_reserve - sizeof(GuestRegs)) & ~(uintptr_t)63;
    uintptr_t area = (regs - xsave_size) & ~(uintptr_t)63;

    // XRSTOR wants the reserved header bytes zero, XSAVE leaves them
    memset((void *)(area + 512), 0, 64);
    g->xsave = area, g->kind = kind, g->orig_rax = g->rax, g->gs = gs_block;
    *(GuestRegs *)regs = *g;
    return regs;
}

#define FROM_STATE(g, s) do { \
    (g)->rax = (s)->__rax, (g)->rbx = (s)->__rbx, (g)->rcx = (s)->__rcx, (g)->rdx = (s)->__rdx; \
    (g)->rsi = (s)->__rsi, (g)->rdi = (s)->__rdi, (g)->rbp = (s)->__rbp, (g)->rsp = (s)->__rsp; \
    (g)->r8 = (s)->__r8, (g)->r9 = (s)->__r9, (g)->r10 = (s)->__r10, (g)->r11 = (s)->__r11; \
    (g)->r12 = (s)->__r12, (g)->r13 = (s)->__r13, (g)->r14 = (s)->__r14, (g)->r15 = (s)->__r15; \
    (g)->rip = (s)->__rip, (g)->rflags = (s)->__rflags; \
} while (0)

// a converted site: int3 then nop where the syscall was, the guest resumes after the nop
void trap(int sig, siginfo_t *info, void *context);
void
trap(int sig, siginfo_t *info, void *context)
{
    ucontext_t *uc = context;
    x86_thread_state64_t *s = &uc->uc_mcontext->__ss;
    uintptr_t rip = (uintptr_t)s->__rip;
    GuestRegs g;

    (void)sig, (void)info;
    // a breakpoint of the guest's own, how many programs end themselves
    if (!is_syscall_site(rip - 1) || ((unsigned char *)rip)[-1] != 0xcc || ((unsigned char *)rip)[0] != 0x90) {
        signals_trap(sig, info, context);
        return;
    }
    FROM_STATE(&g, s);
    g.rip = rip + 1;
    s->__rbx = push_frame(&g, FRAME_SYSCALL);
    s->__rsp = g.xsave;
    s->__rip = (uint64_t)(uintptr_t)elftrans_entry;
}

ELFTRANS_GS_HANDLER(elftrans_trap_gs, trap)

// anything the converter never saw, JIT code included, issues a real syscall: Linux numbers have no Darwin
// class, so the kernel raises EXC_SYSCALL and the thread is sent to elftrans_entry like a converted site
kern_return_t
catch_mach_exception_raise_state(mach_port_t port, exception_type_t exception, const mach_exception_data_t code,
    mach_msg_type_number_t code_count, int *flavor, const thread_state_t old_state, mach_msg_type_number_t old_count,
    thread_state_t new_state, mach_msg_type_number_t *new_count)
{
    x86_thread_state64_t s;
    GuestRegs g;

    (void)port, (void)code, (void)code_count;
    if (exception == EXC_BAD_ACCESS && *flavor == x86_THREAD_STATE64 && old_count >= x86_THREAD_STATE64_COUNT) {
        // ELFTRANS_CRASHDUMP: the faulting thread's state, then the kernel's own delivery goes on. A 32-bit guest's
        // segment loads fault and are seen to, the signal handler reports what is left
        if (!elftrans_guest32) crash_dump(EXC_BAD_ACCESS, code_count > 1 ? (void *)(uintptr_t)code[1] : NULL,
            (const x86_thread_state64_t *)old_state);
        return KERN_FAILURE;
    }
    if (exception != EXC_SYSCALL || *flavor != x86_THREAD_STATE64 || old_count < x86_THREAD_STATE64_COUNT)
        return KERN_FAILURE;
    memcpy(&s, old_state, sizeof(s));
    FROM_STATE(&g, &s);
    // the saved rip is the instruction after the syscall, the one the guest resumes at
    if (((unsigned char *)(uintptr_t)s.__rip)[-2] != 0x0f || ((unsigned char *)(uintptr_t)s.__rip)[-1] != 0x05)
        return KERN_FAILURE;
    s.__rbx = push_frame(&g, FRAME_SYSCALL);
    s.__rsp = g.xsave;
    s.__rip = (uint64_t)(uintptr_t)elftrans_entry;
    memcpy(new_state, &s, sizeof(s));
    *new_count = x86_THREAD_STATE64_COUNT;
    return KERN_SUCCESS;
}

#endif

kern_return_t
catch_mach_exception_raise(mach_port_t port, mach_port_t thread, mach_port_t task, exception_type_t exception,
    mach_exception_data_t code, mach_msg_type_number_t code_count)
{
    (void)port, (void)thread, (void)task, (void)exception, (void)code, (void)code_count;
    return KERN_FAILURE;
}

kern_return_t
catch_mach_exception_raise_state_identity(mach_port_t port, mach_port_t thread, mach_port_t task,
    exception_type_t exception, mach_exception_data_t code, mach_msg_type_number_t code_count, int *flavor,
    thread_state_t old_state, mach_msg_type_number_t old_count, thread_state_t new_state,
    mach_msg_type_number_t *new_count)
{
    (void)task;
#ifdef __aarch64__
    if (exception == EXC_SYSCALL && *flavor == ARM_THREAD_STATE64 && old_count >= ARM_THREAD_STATE64_COUNT) {
        kern_return_t kr = catch_mach_exception_raise_state(port, exception, code, code_count, flavor,
            old_state, old_count, new_state, new_count);
        if (kr == KERN_SUCCESS) {
            arm_thread_state64_t *ns = (arm_thread_state64_t *)new_state;
            GuestRegs *gr = (GuestRegs *)(uintptr_t)ns->__x[19];
            gr->gs = thread_gs_lookup(thread);
        }
        return kr;
    }
#else
    (void)port, (void)thread, (void)exception, (void)code, (void)code_count;
    (void)flavor, (void)old_state, (void)old_count, (void)new_state, (void)new_count;
#endif
    return KERN_FAILURE;
}

extern boolean_t mach_exc_server(mach_msg_header_t *request, mach_msg_header_t *reply);

static void *
syscall_server(void *unused)
{
    sigset_t all;

    (void)unused;
    // a guest's signals go to guest threads, never this one
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    for (;;) {
        union {
            mach_msg_header_t head;
            uint8_t bytes[4096];
        } request, reply;

        if (mach_msg(&request.head, MACH_RCV_MSG, 0, sizeof(request), syscall_port, MACH_MSG_TIMEOUT_NONE,
                MACH_PORT_NULL) != KERN_SUCCESS)
            _exit(125);
        memset(&reply, 0, sizeof(reply));
        if (!mach_exc_server(&request.head, &reply.head) || reply.head.msgh_remote_port == MACH_PORT_NULL)
            continue;
        mach_msg(&reply.head, MACH_SEND_MSG, reply.head.msgh_size, 0, MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE,
            MACH_PORT_NULL);
    }
    return NULL;
}

// the first path that a traced syscall names
#endif

static unsigned char path_args(long nr);

static const char *
trace_path(long nr, const GuestRegs *r)
{
    unsigned char which = path_args(nr);

    return (const char *)(uintptr_t)(which & 1 ? SYS_ARG0(r) : which & 2 ? SYS_ARG1(r) : which & 4 ? SYS_ARG2(r) : 0);
}

void
elftrans_set_trace(unsigned limit)
{
    trace_limit = limit;
}

void
elftrans_set_brk(uintptr_t end)
{
    brk_base = brk_current = round_up(end);
}

// the FP and vector state the entry path saves: XSAVE's size for the enabled features, else FXSAVE's 512 bytes
#ifdef ELFTRANS_FEX
int
elftrans_install(void)
{
    xsave_size = 512;
    if (signals_install())
        return -1;
    procpeer_start();
    {
        uint32_t size = sizeof(elftrans_self);
        char path[PATH_MAX];
        if (_NSGetExecutablePath(path, &size) || !realpath(path, elftrans_self))
            elftrans_self[0] = 0;
    }
    return 0;
}
#else
static void
fp_state_size(void)
{
#ifdef __aarch64__
    xsave_size = A64_FPSTATE_SIZE;
    signal_reserve = 4608 + 512;
#else
    unsigned eax, ebx, ecx, edx;

    __asm__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(1), "c"(0));
    if (ecx & (1U << 27)) {
        __asm__("cpuid" : "=a"(eax), "=b"(ebx), "=c"(ecx), "=d"(edx) : "a"(0xd), "c"(0));
        xsave_size = (ebx + 63) & ~63U, elftrans_have_xsave = 1;
    }
    // a Linux signal frame and its FP state, kept free below the red zone
    signal_reserve = 512 + xsave_size + 64;
#endif
}

// the trap handler, the signal handlers, the main thread's signal stack, and the EXC_SYSCALL port every
// thread inherits
int
elftrans_install(void)
{
    struct sigaction sa = {0};
    mach_port_t self = mach_task_self();
    pthread_t server;

    fp_state_size();
    if (signal_stack())
        return -1;
    char *stack = mmap(NULL, HOST_STACK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, HOST_TAG, 0);
    if (stack == MAP_FAILED)
        return -1;
    mprotect(stack, PAGE, PROT_NONE);
    host_stack = (uintptr_t)stack + HOST_STACK_SIZE;
    sa.sa_sigaction = elftrans_trap_gs;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigfillset(&sa.sa_mask);
    if (sigaction(SIGTRAP, &sa, NULL) || signals_install())
        return -1;
    procpeer_start();
    {
        uint32_t size = sizeof(elftrans_self);
        char path[PATH_MAX];

        if (_NSGetExecutablePath(path, &size) || !realpath(path, elftrans_self))
            elftrans_self[0] = 0;
    }
    (void)self, (void)server;
    return syscall_port_start();
}

// the EXC_SYSCALL port and the thread serving it: a fork child has neither, its port name is the parent's
static int
syscall_port_start(void)
{
    mach_port_t self = mach_task_self();
    pthread_t server;

    if (mach_port_allocate(self, MACH_PORT_RIGHT_RECEIVE, &syscall_port) != KERN_SUCCESS ||
        mach_port_insert_right(self, syscall_port, syscall_port, MACH_MSG_TYPE_MAKE_SEND) != KERN_SUCCESS ||
#ifdef __aarch64__
        task_set_exception_ports(self, EXC_MASK_SYSCALL, syscall_port, EXCEPTION_STATE_IDENTITY | MACH_EXCEPTION_CODES,
            ARM_THREAD_STATE64) != KERN_SUCCESS ||
#else
        task_set_exception_ports(self, EXC_MASK_SYSCALL, syscall_port, EXCEPTION_STATE | MACH_EXCEPTION_CODES,
            x86_THREAD_STATE64) != KERN_SUCCESS ||
#endif
        pthread_create(&server, NULL, syscall_server, NULL))
        return -1;
    pthread_detach(server);
    if (getenv("ELFTRANS_CRASHDUMP"))
#ifdef __aarch64__
        task_set_exception_ports(self, EXC_MASK_BAD_ACCESS, syscall_port, EXCEPTION_STATE | MACH_EXCEPTION_CODES,
            ARM_THREAD_STATE64);
#else
        task_set_exception_ports(self, EXC_MASK_BAD_ACCESS, syscall_port, EXCEPTION_STATE | MACH_EXCEPTION_CODES,
            x86_THREAD_STATE64);
#endif
    return 0;
}

#endif
