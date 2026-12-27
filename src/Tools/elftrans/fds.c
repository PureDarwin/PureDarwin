// fds.c - what the guest's descriptor table needs beyond Darwin's: elftrans's own descriptors kept out of the way,
// close_range, copies between descriptors, fallocate, vectored reads and writes at an offset, file times
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/uio.h>
#include <time.h>
#include <unistd.h>
#include "elftrans.h"
#include "linux_nr.h"

// descriptors elftrans opens for itself live above every number the guest's limit lets it use: programs count on
// low numbers, a shell's dup2 onto 10 must not land on one of these
#define HIDDEN 1024
static int hidden_base = INT_MAX;
static rlim_t guest_soft, guest_hard;

void
fds_start(void)
{
    struct rlimit files;
    int most = 0;
    size_t size = sizeof(most);

    if (getrlimit(RLIMIT_NOFILE, &files))
        return;
    if (sysctlbyname("kern.maxfilesperproc", &most, &size, NULL, 0) || most <= 0)
        most = OPEN_MAX;
    guest_hard = files.rlim_max < (rlim_t)most ? files.rlim_max : (rlim_t)most;
    // Linux starts a process with a soft limit of 1024 descriptors, Darwin with 256
    guest_soft = files.rlim_cur < 1024 ? 1024 : files.rlim_cur;
    if (guest_hard <= 2 * HIDDEN) {
        guest_soft = guest_soft < guest_hard ? guest_soft : guest_hard;
        return;
    }
    files.rlim_cur = guest_hard;
    guest_hard -= HIDDEN;
    if (guest_soft > guest_hard)
        guest_soft = guest_hard;
    if (!setrlimit(RLIMIT_NOFILE, &files))
        hidden_base = (int)guest_hard;
}

// the limit as the guest set it: for prlimit64, and in force again for a program an exec starts
void
fds_limit(LinuxRlimit *out)
{
    out->current = guest_soft, out->maximum = guest_hard;
}

long
fds_set_limit(const LinuxRlimit *wanted)
{
    if (wanted->current > wanted->maximum)
        return -22;
    // the maximum stays what it is, there is no telling the kernel of a lower one without losing the room above it
    if (wanted->maximum > guest_hard && wanted->current > guest_hard)
        return -1;
    guest_soft = wanted->current < guest_hard ? (rlim_t)wanted->current : guest_hard;
    return 0;
}

void
fds_exec(int before)
{
    struct rlimit files;

    if (hidden_base == INT_MAX || getrlimit(RLIMIT_NOFILE, &files))
        return;
    files.rlim_cur = before ? guest_soft : guest_hard + HIDDEN;
    setrlimit(RLIMIT_NOFILE, &files);
}

int
fds_hide(int fd)
{
    int moved;

    if (fd < 0 || hidden_base == INT_MAX || fd >= hidden_base)
        return fd;
    moved = fcntl(fd, F_DUPFD_CLOEXEC, hidden_base);
    if (moved < 0)
        return fd;
    close(fd);
    return moved;
}

int
fds_hidden(int fd)
{
    return fd >= hidden_base;
}

// the directory in /tmp for what programs share by a name, the same for every user when root made it. One that another
// user made is not used, each user has an own one then
int
fds_shared_dir(const char *name, char *out, size_t size)
{
    struct stat st;
    uid_t me = geteuid();

    if (snprintf(out, size, "/tmp/%s", name) >= (int)size)
        return -1;
    if (!mkdir(out, 0700))
        chmod(out, 01777);
    if (!lstat(out, &st) && S_ISDIR(st.st_mode) && (st.st_uid == me || (!st.st_uid && (st.st_mode & 01777) == 01777)))
        return 0;
    if (snprintf(out, size, "/tmp/%s-%u", name, (unsigned)me) >= (int)size)
        return -1;
    mkdir(out, 0700);
    return lstat(out, &st) || !S_ISDIR(st.st_mode) || st.st_uid != me || (st.st_mode & 077) ? -1 : 0;
}

// the open descriptors the guest may see, malloc'd. -1 when Darwin does not say
int
fds_list(int **out)
{
    int bytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, NULL, 0), n = 0;
    struct proc_fdinfo *info;

    *out = NULL;
    if (bytes <= 0)
        return -1;
    bytes += 64 * (int)sizeof(*info);
    if (!(info = malloc((size_t)bytes)))
        return -1;
    bytes = proc_pidinfo(getpid(), PROC_PIDLISTFDS, 0, info, bytes);
    if (bytes <= 0 || !(*out = malloc((size_t)bytes))) {
        free(info);
        return -1;
    }
    for (int i = 0; i < bytes / (int)sizeof(*info); i++)
        if (!fds_hidden(info[i].proc_fd))
            (*out)[n++] = info[i].proc_fd;
    free(info);
    return n;
}

long
sys_close_range(GuestRegs *r)
{
    unsigned first = (unsigned)SYS_ARG0(r), last = (unsigned)SYS_ARG1(r), flags = (unsigned)SYS_ARG2(r);
    int *fds, n;

    // CLOSE_RANGE_UNSHARE (2) unshares a table that only threads could share, CLOSE_RANGE_CLOEXEC is 4
    if (first > last || (flags & ~6u))
        return -22;
    if (flags & 2)
        return -38;
    n = fds_list(&fds);
    if (n < 0)
        return -12;
    for (int i = 0; i < n; i++) {
        if ((unsigned)fds[i] < first || (unsigned)fds[i] > last)
            continue;
        if (flags & 4) {
            fcntl(fds[i], F_SETFD, FD_CLOEXEC);
        } else {
            elftrans_forget_fd(fds[i]);
            close(fds[i]);
        }
    }
    free(fds);
    return 0;
}

// bytes from one descriptor to another through a buffer, an offset pointer meaning pread or pwrite there. What was
// read and could not be written is given back by moving the source's offset, so the source must be seekable
static long
copy_bytes(int in, int64_t *in_offset, int out, int64_t *out_offset, size_t length)
{
    char buffer[65536];
    size_t total = 0;

    if (length > 0x7ffff000)
        length = 0x7ffff000;
    while (total < length) {
        size_t want = length - total < sizeof(buffer) ? length - total : sizeof(buffer);
        ssize_t got = in_offset ? pread(in, buffer, want, (off_t)*in_offset) : read(in, buffer, want), done = 0;
        int error = 0;

        if (got < 0)
            return total ? (long)total : -linux_error(errno);
        if (!got)
            break;
        while (done < got) {
            ssize_t n = out_offset ? pwrite(out, buffer + done, (size_t)(got - done), (off_t)*out_offset) :
                write(out, buffer + done, (size_t)(got - done));
            if (n < 0) {
                error = errno;
                break;
            }
            done += n;
            if (out_offset)
                *out_offset += n;
        }
        if (in_offset)
            *in_offset += done;
        else if (done < got)
            lseek(in, done - got, SEEK_CUR);
        total += (size_t)done;
        if (error)
            return total ? (long)total : -linux_error(error);
        // a short read of a file is its end or near it, the next one says
        if (signals_pending())
            break;
    }
    return (long)total;
}

long
sys_sendfile(GuestRegs *r)
{
    int out = (int)SYS_ARG0(r), in = (int)SYS_ARG1(r);
    struct stat st;

    // the source must be something mmap could take: a regular file or a block device
    if (fstat(in, &st))
        return -linux_error(errno);
    if (!S_ISREG(st.st_mode) && !S_ISBLK(st.st_mode))
        return -22;
    return copy_bytes(in, (int64_t *)(uintptr_t)SYS_ARG2(r), out, NULL, (size_t)SYS_ARG3(r));
}

long
sys_copy_file_range(GuestRegs *r)
{
    int in = (int)SYS_ARG0(r), out = (int)SYS_ARG2(r);
    int64_t *in_offset = (int64_t *)(uintptr_t)SYS_ARG1(r), *out_offset = (int64_t *)(uintptr_t)SYS_ARG3(r);
    size_t length = (size_t)SYS_ARG4(r);
    struct stat a, b;

    if (SYS_ARG5(r))
        return -22;
    if (fstat(in, &a) || fstat(out, &b))
        return -linux_error(errno);
    if (S_ISDIR(a.st_mode) || S_ISDIR(b.st_mode))
        return -21;
    if (!S_ISREG(a.st_mode) || !S_ISREG(b.st_mode))
        return -22;
    if (fcntl(out, F_GETFL) & O_APPEND)
        return -9;
    // overlapping ranges of one file are refused
    if (a.st_dev == b.st_dev && a.st_ino == b.st_ino) {
        off_t from = in_offset ? *in_offset : lseek(in, 0, SEEK_CUR);
        off_t to = out_offset ? *out_offset : lseek(out, 0, SEEK_CUR);
        // only what the file has is copied
        length = from >= a.st_size ? 0 : length > (size_t)(a.st_size - from) ? (size_t)(a.st_size - from) : length;
        if (from < to + (off_t)length && to < from + (off_t)length)
            return -22;
    }
    return copy_bytes(in, in_offset, out, out_offset, length);
}

// zeros over a range, for the parts of it that exist or that the caller wants to exist
static long
write_zeros(int fd, off_t at, off_t end)
{
    static const char zeros[65536];

    while (at < end) {
        size_t want = end - at < (off_t)sizeof(zeros) ? (size_t)(end - at) : sizeof(zeros);
        ssize_t n = pwrite(fd, zeros, want, at);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -linux_error(errno);
        }
        at += n;
    }
    return 0;
}

// fallocate: space reserved with F_PREALLOCATE past the end of the file, KEEP_SIZE (1), PUNCH_HOLE (2) and
// ZERO_RANGE (16). Blocks inside a sparse file cannot be reserved on Darwin
long
sys_fallocate(GuestRegs *r)
{
    int fd = (int)SYS_ARG0(r), mode = (int)SYS_ARG1(r);
    off_t offset = (off_t)SYS_ARG2(r), length = (off_t)SYS_ARG3(r), end;
    struct stat st;

    if (offset < 0 || length <= 0)
        return -22;
    if (offset > INT64_MAX - length)
        return -27;
    end = offset + length;
    if (fstat(fd, &st))
        return -linux_error(errno);
    if (S_ISFIFO(st.st_mode))
        return -29;
    if (!S_ISREG(st.st_mode))
        return -19;
    if ((fcntl(fd, F_GETFL) & O_ACCMODE) == O_RDONLY)
        return -9;
    if (mode & 2) {
        // only with KEEP_SIZE. The holes Darwin punches are whole blocks, the edges are zeros written
        if (mode != 3)
            return -95;
        off_t block = st.st_blksize > 0 ? st.st_blksize : 4096;
        off_t stop = end < st.st_size ? end : st.st_size;
        off_t first = (offset + block - 1) / block * block, last = end >= st.st_size ? (st.st_size + block - 1) / block * block :
            end / block * block;
        long rc;

        if (offset >= st.st_size)
            return 0;
        if (first < last) {
            struct fpunchhole hole = { .fp_offset = first, .fp_length = last - first };
            if (!fcntl(fd, F_PUNCHHOLE, &hole)) {
                rc = write_zeros(fd, offset, first < stop ? first : stop);
                return rc ? rc : write_zeros(fd, last < offset ? offset : last, stop);
            }
        }
        // no holes on this filesystem: the bytes read as zeros all the same, only the space stays
        return write_zeros(fd, offset, stop);
    }
    if (mode & ~(1 | 16))
        return -95;
    if (mode & 16) {
        long rc = write_zeros(fd, offset, end < st.st_size ? end : st.st_size);
        if (rc)
            return rc;
    }
    if (end > st.st_size) {
        fstore_t store = { .fst_flags = F_ALLOCATEALL, .fst_posmode = F_PEOFPOSMODE, .fst_length = end - st.st_size };

        if (fcntl(fd, F_PREALLOCATE, &store) && errno == ENOSPC)
            return -28;
        if (!(mode & 1) && ftruncate(fd, end))
            return -linux_error(errno);
    }
    return 0;
}

// one buffer after another at the offset, until one comes up short
static ssize_t
at_offset(int fd, const struct iovec *iov, int count, off_t offset, int writing)
{
    ssize_t total = 0;

    if (count < 0 || count > IOV_MAX) {
        errno = EINVAL;
        return -1;
    }
    for (int i = 0; i < count; i++) {
        ssize_t n = writing ? pwrite(fd, iov[i].iov_base, iov[i].iov_len, offset + total) :
            pread(fd, iov[i].iov_base, iov[i].iov_len, offset + total);
        if (n < 0)
            return total ? total : -1;
        total += n;
        if ((size_t)n < iov[i].iov_len)
            break;
    }
    return total;
}

// preadv, pwritev and their second versions, whose flags are hints here but for RWF_APPEND and RWF_NOWAIT. The
// offset comes in two halves, of which a 64-bit program's first is all of it
long
sys_preadv(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    int fd = (int)SYS_ARG0(r), count = (int)SYS_ARG2(r), writing = nr == NR_pwritev || nr == NR_pwritev2;
    const struct iovec *iov = (const struct iovec *)(uintptr_t)SYS_ARG1(r);
    off_t offset = (off_t)SYS_ARG3(r);
    int flags = nr == NR_preadv2 || nr == NR_pwritev2 ? (int)SYS_ARG5(r) : 0;
    ssize_t n;

    struct iovec fewer[1024];
    iov = guest_iov(iov, &count, fewer);

    // RWF_HIPRI, RWF_DSYNC and RWF_SYNC
    if (flags & ~7)
        return -95;
    if (offset == -1 && (nr == NR_preadv2 || nr == NR_pwritev2))
        n = writing ? writev(fd, iov, count) : readv(fd, iov, count);
    else if (offset < 0)
        return -22;
    else
        n = at_offset(fd, iov, count, offset, writing);
    if (n < 0)
        return -linux_error(errno);
    if (writing && (flags & 6) && fsync(fd))
        return -linux_error(errno);
    return n;
}

// utime (seconds), utimes and futimesat (microseconds)
#ifndef ELFTRANS_GUEST_ARM64
long
sys_utime(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    int at = nr == NR_futimesat, dirfd = at && (int)SYS_ARG0(r) != -100 ? (int)SYS_ARG0(r) : AT_FDCWD;
    const char *path = (const char *)(uintptr_t)(at ? SYS_ARG1(r) : SYS_ARG0(r));
    const int64_t *in = (const int64_t *)(uintptr_t)(at ? SYS_ARG2(r) : SYS_ARG1(r));
    struct timespec times[2];

    if (in && nr == NR_utime) {
        times[0] = (struct timespec){ in[0], 0 }, times[1] = (struct timespec){ in[1], 0 };
    } else if (in) {
        if (in[1] < 0 || in[1] >= 1000000 || in[3] < 0 || in[3] >= 1000000)
            return -22;
        times[0] = (struct timespec){ in[0], in[1] * 1000 }, times[1] = (struct timespec){ in[2], in[3] * 1000 };
    }
    return utimensat(dirfd, path, in ? times : NULL, 0) ? -linux_error(errno) : 0;
}
#endif

// syncfs and sync_file_range: Darwin syncs a whole file or everything
long
sys_sync_part(GuestRegs *r)
{
    int fd = (int)SYS_ARG0(r);

    if (fcntl(fd, F_GETFD) < 0)
        return -9;
    unsigned flags = (unsigned)SYS_ARG3(r);

    if ((long)SYS_NR(r) == NR_syncfs)
        sync();
    else if (flags & ~7U)
        return -22;
    // without a wait it only starts the writing, which happens soon anyway. dpkg asks for every file
    else if (!(flags & 5))
        return 0;
    else if (fsync(fd))
        return -linux_error(errno);
    return 0;
}

// readahead: a hint, for a file open for reading
long
sys_readahead(GuestRegs *r)
{
    struct radvisory advice = { .ra_offset = (off_t)SYS_ARG1(r),
        .ra_count = SYS_ARG2(r) > INT_MAX ? INT_MAX : (int)SYS_ARG2(r) };
    int flags = fcntl((int)SYS_ARG0(r), F_GETFL);

    if (flags < 0 || (flags & O_ACCMODE) == O_WRONLY)
        return -9;
    fcntl((int)SYS_ARG0(r), F_RDADVISE, &advice);
    return 0;
}

// memfd: a file in a directory of its own. It keeps a name, /proc/self/fd/N is opened again with another access mode
// (a read-only handle to give away), and only a name can be opened on Darwin. Every open of it holds a shared flock,
// which goes with the descriptor over fork, exec and a socket and ends with the last one: a file whose lock can be had
// alone is no one's any more and is removed
static const char *
memfd_dir(void)
{
    static char dir[PATH_MAX];
    const char *tmp = elftrans_tmp();
    struct stat st;

    if (!dir[0]) {
        char made[PATH_MAX];
        snprintf(made, sizeof(made), "%s/elftrans-memfd-%u", tmp && *tmp ? tmp : "/tmp", (unsigned)geteuid());
        mkdir(made, 0700);
        if (lstat(made, &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077))
            return NULL;
        strlcpy(dir, made, sizeof(dir));
    }
    return dir;
}

static void
memfd_sweep(const char *dir)
{
    static _Atomic time_t last;
    time_t now = time(NULL), before = atomic_load(&last);
    char path[PATH_MAX];
    struct dirent *entry;
    DIR *d;

    if (now == before || !atomic_compare_exchange_strong(&last, &before, now) || !(d = opendir(dir)))
        return;
    while ((entry = readdir(d))) {
        if (entry->d_name[0] == '.' || snprintf(path, sizeof(path), "%s/%s", dir, entry->d_name) >= (int)sizeof(path))
            continue;
        int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK | O_EXLOCK);
        if (fd >= 0) {
            unlink(path);
            close(fd);
        }
    }
    closedir(d);
}

long
memfd_create_file(const char *name, unsigned flags)
{
    static _Atomic unsigned serial;
    const char *dir;
    char path[PATH_MAX], shown[250];

    // MFD_CLOEXEC, MFD_ALLOW_SEALING, and MFD_NOEXEC_SEAL and MFD_EXEC, which exclude each other
    if (!name || strnlen(name, 250) == 250 || (flags & ~(3U | 0x18)) || (flags & 0x18) == 0x18)
        return -22;
    if (!(dir = memfd_dir()))
        return -13;
    memfd_sweep(dir);
    // cut to what a file name has room for, a slash in it cannot be kept
    snprintf(shown, sizeof(shown), "%.200s", name);
    for (char *p = shown; *p; p++)
        if (*p == '/') *p = '_';
    for (unsigned tries = 0; tries < 1000; tries++) {
        snprintf(path, sizeof(path), "%s/%d-%u:%s", dir, (int)getpid(), atomic_fetch_add(&serial, 1), shown);
        int fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_SHLOCK | (flags & 1 ? O_CLOEXEC : 0), 0700);
        if (fd >= 0)
            return fd;
        if (errno != EEXIST)
            return -linux_error(errno);
    }
    return -17;
}

// whether fd is a memfd, given the path F_GETPATH says, and then its path in our own directory (which a chroot may
// name otherwise)
int
memfd_path(int fd, const char *real, char *out, size_t size)
{
    const char *dir, *base = strrchr(real, '/'), *mine;
    struct stat a, b;
    size_t length;

    if (!base || !strstr(real, "/elftrans-memfd-") || !(dir = memfd_dir()))
        return 0;
    mine = strrchr(dir, '/');
    length = strlen(mine);
    if ((size_t)(base - real) < length || strncmp(base - length, mine, length))
        return 0;
    return snprintf(out, size, "%s%s", dir, base) < (int)size && !stat(out, &a) && !fstat(fd, &b) &&
        a.st_ino == b.st_ino && a.st_dev == b.st_dev;
}
