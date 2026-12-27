// compat32_calls.c - the i386 system calls, turned into the x86-64 ones with their structures
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include "elftrans.h"
#ifdef ELFTRANS_COMPAT32
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "compat32.h"

#define P(a) ((void *)(uintptr_t)(a))
#define WIDE(low, high) ((uint64_t)(low) | (uint64_t)(high) << 32)
#define U(p) ((uint64_t)(uintptr_t)(p))
#define call(nr, ...) call_(nr, __VA_ARGS__, 0, 0, 0, 0, 0, 0, 0)
#define call_(nr, a, b, c, d, e, f, ...) compat32_call(nr, (uint64_t)(a), (uint64_t)(b), (uint64_t)(c), (uint64_t)(d), (uint64_t)(e), (uint64_t)(f))

// the robust futex list's head, of 12 bytes
__thread uint32_t compat32_robust_head;

typedef struct {
    int32_t sec, nsec;
} Time32;

// the time64 calls' form is x86-64's but for the upper half of the nanoseconds, which is padding and may hold anything
static struct timespec *
time_in(struct timespec *out, uint32_t at, int wide)
{
    if (!at)
        return NULL;
    if (wide) {
        const int64_t *in = P(at);

        out->tv_sec = in[0], out->tv_nsec = (int32_t)in[1];
    } else {
        const Time32 *in = P(at);

        out->tv_sec = in->sec, out->tv_nsec = in->nsec;
    }
    return out;
}

static void
time_out(uint32_t at, const struct timespec *in, int wide)
{
    if (!at)
        return;
    if (wide)
        *(struct timespec *)P(at) = *in;
    else
        *(Time32 *)P(at) = (Time32){ (int32_t)in->tv_sec, (int32_t)in->tv_nsec };
}

// two times in a row, an interval and a value
static struct timespec *
times_in(struct timespec *out, uint32_t at, int wide)
{
    return time_in(out, at, wide) ? time_in(out + 1, at + (wide ? 16 : 8), wide), out : NULL;
}

static void
times_out(uint32_t at, const struct timespec *in, int wide)
{
    if (at)
        time_out(at, in, wide), time_out(at + (wide ? 16 : 8), in + 1, wide);
}

// ---- files

typedef struct __attribute__((packed)) {
    uint64_t dev;
    uint32_t pad, ino32, mode, nlink, uid, gid;
    uint64_t rdev;
    uint32_t pad2;
    int64_t size;
    uint32_t blksize;
    uint64_t blocks;
    uint32_t times[6];
    uint64_t ino;
} Stat64;
_Static_assert(sizeof(Stat64) == 96, "i386 struct stat64");

typedef struct {
    uint32_t dev, ino;
    uint16_t mode, nlink, uid, gid;
    uint32_t rdev, size, blksize, blocks, times[6], unused[2];
} StatOld;
_Static_assert(sizeof(StatOld) == 64, "i386 struct stat");

static long
stat_out(long result, uint32_t at, const LinuxStat *in, int old)
{
    const uint32_t times[6] = { (uint32_t)in->atime.sec, (uint32_t)in->atime.nsec, (uint32_t)in->mtime.sec,
        (uint32_t)in->mtime.nsec, (uint32_t)in->ctime.sec, (uint32_t)in->ctime.nsec };

    if (result)
        return result;
    if (old) {
        StatOld *out = P(at);

        if (in->size > INT32_MAX || in->ino > UINT32_MAX)
            return -75;
        memset(out, 0, sizeof(*out));
        out->dev = (uint32_t)in->dev, out->ino = (uint32_t)in->ino, out->mode = (uint16_t)in->mode;
        out->nlink = (uint16_t)in->nlink, out->uid = (uint16_t)in->uid, out->gid = (uint16_t)in->gid;
        out->rdev = (uint32_t)in->rdev, out->size = (uint32_t)in->size, out->blksize = (uint32_t)in->blksize;
        out->blocks = (uint32_t)in->blocks;
        memcpy(out->times, times, sizeof(times));
    } else {
        Stat64 *out = P(at);

        memset(out, 0, sizeof(*out));
        out->dev = in->dev, out->ino32 = (uint32_t)in->ino, out->ino = in->ino, out->mode = in->mode;
        out->nlink = (uint32_t)in->nlink, out->uid = in->uid, out->gid = in->gid, out->rdev = in->rdev;
        out->size = in->size, out->blksize = (uint32_t)in->blksize, out->blocks = (uint64_t)in->blocks;
        memcpy(out->times, times, sizeof(times));
    }
    return 0;
}

static long
c_stat(long nr, const uint32_t *a)
{
    LinuxStat st;
    int old = nr >= 106 && nr <= 108;

    if (nr == 300)
        return stat_out(call(NR_newfstatat, (int32_t)a[0], a[1], U(&st), a[3]), a[2], &st, 0);
    return stat_out(call(nr == 106 || nr == 195 ? NR_stat : nr == 107 || nr == 196 ? NR_lstat : NR_fstat, a[0], U(&st)),
        a[1], &st, old);
}

static long
c_statfs(long nr, const uint32_t *a)
{
    LinuxStatfs fs;
    int wide = nr >= 268;
    uint32_t at = wide ? a[2] : a[1], out[21] = {0};

    // struct statfs64, with its padding or without
    if (wide && a[1] != 84 && a[1] != 88)
        return -22;
    long result = call(nr == 99 || nr == 268 ? NR_statfs : NR_fstatfs, a[0], U(&fs));
    if (result)
        return result;
    out[0] = (uint32_t)fs.type, out[1] = (uint32_t)fs.bsize;
    if (wide) {
        memcpy(out + 2, &fs.blocks, 40);
        memcpy(out + 12, fs.fsid, 8);
        out[14] = (uint32_t)fs.namelen, out[15] = (uint32_t)fs.frsize, out[16] = (uint32_t)fs.flags;
        memcpy(P(at), out, 84);
        return 0;
    }
    const uint64_t counts[] = { fs.blocks, fs.bfree, fs.bavail, fs.files, fs.ffree };
    for (int i = 0; i < 5; i++)
        out[2 + i] = counts[i] > UINT32_MAX ? UINT32_MAX : (uint32_t)counts[i];
    memcpy(out + 7, fs.fsid, 8);
    out[9] = (uint32_t)fs.namelen, out[10] = (uint32_t)fs.frsize, out[11] = (uint32_t)fs.flags;
    memcpy(P(at), out, 64);
    return 0;
}

static long
c_offsets(long nr, const uint32_t *a)
{
    int64_t offset;
    long result;

    switch (nr) {
    case 19:
        result = call(NR_lseek, a[0], (int32_t)a[1], a[2]);
        return result > INT32_MAX ? -75 : result;
    case 140:
        result = call(NR_lseek, a[0], WIDE(a[2], a[1]), a[4]);
        if (result < 0)
            return result;
        *(int64_t *)P(a[3]) = result;
        return 0;
    case 180: return call(NR_pread64, a[0], a[1], a[2], WIDE(a[3], a[4]));
    case 181: return call(NR_pwrite64, a[0], a[1], a[2], WIDE(a[3], a[4]));
    case 92: return call(NR_truncate, a[0], (int32_t)a[1]);
    case 93: return call(NR_ftruncate, a[0], (int32_t)a[1]);
    case 193: return call(NR_truncate, a[0], WIDE(a[1], a[2]));
    case 194: return call(NR_ftruncate, a[0], WIDE(a[1], a[2]));
    case 225: return call(NR_readahead, a[0], WIDE(a[1], a[2]), a[3]);
    case 250: case 272: return call(NR_fadvise64, a[0], 0, 0, 0);
    case 314: return call(NR_sync_file_range, a[0], WIDE(a[1], a[2]), WIDE(a[3], a[4]), a[5]);
    case 324: return call(NR_fallocate, a[0], a[1], WIDE(a[2], a[3]), WIDE(a[4], a[5]));
    default:
        // sendfile, whose offset has 32 bits
        if (!a[2])
            return call(NR_sendfile, a[0], a[1], 0, a[3]);
        offset = *(int32_t *)P(a[2]);
        result = call(NR_sendfile, a[0], a[1], U(&offset), a[3]);
        *(int32_t *)P(a[2]) = (int32_t)offset;
        return result;
    }
}

// the old form of a directory entry, never longer than the new one
static long
c_getdents(long nr, const uint32_t *a)
{
    size_t size = a[2] > 65536 ? 65536 : a[2];
    char *buffer = malloc(size + 1), *out = P(a[1]);
    size_t used = 0;

    (void)nr;
    if (!buffer)
        return -12;
    long got = call(NR_getdents64, a[0], U(buffer), size);
    for (long at = 0; at < got;) {
        const LinuxDirent *in = (const LinuxDirent *)(buffer + at);
        size_t name = strlen(in->name) + 1, length = (10 + name + 1 + 3) & ~(size_t)3;
        uint32_t head[2] = { (uint32_t)in->ino, (uint32_t)in->offset };
        uint16_t short_length = (uint16_t)length;

        memset(out + used, 0, length);
        memcpy(out + used, head, 8), memcpy(out + used + 8, &short_length, 2);
        memcpy(out + used + 10, in->name, name);
        out[used + length - 1] = (char)in->type;
        used += length, at += in->length;
    }
    free(buffer);
    return got < 0 ? got : (long)used;
}

// F_GETLK, F_SETLK and F_SETLKW are 5 to 7 with the short lock, 12 to 14 with the long one, 36 to 38 always have that
static long
c_fcntl(long nr, const uint32_t *a)
{
    struct { int16_t type, whence; int32_t pad; int64_t start, len; int32_t pid, pad2; } lock = {0};
    int command = (int)a[1], is_long = command >= 12 && command <= 14;

    (void)nr;
    if (!(command >= 5 && command <= 7) && !is_long && !(command >= 36 && command <= 38))
        return call(NR_fcntl, a[0], command, (int32_t)a[2]);
    if (!a[2])
        return -14;
    uint8_t *guest = P(a[2]);
    int brief = command <= 7, pid_at = brief ? 12 : 20;
    memcpy(&lock.type, guest, 2), memcpy(&lock.whence, guest + 2, 2), memcpy(&lock.pid, guest + pid_at, 4);
    if (brief) {
        int32_t range[2];

        memcpy(range, guest + 4, 8);
        lock.start = range[0], lock.len = range[1];
    } else {
        memcpy(&lock.start, guest + 4, 8), memcpy(&lock.len, guest + 12, 8);
    }
    long result = call(NR_fcntl, a[0], is_long ? command - 7 : command, U(&lock));
    if (result < 0 || (command != 5 && command != 12 && command != 36))
        return result;
    if (brief) {
        int32_t range[2] = { (int32_t)lock.start, (int32_t)lock.len };

        memcpy(guest + 4, range, 8);
    } else {
        memcpy(guest + 4, &lock.start, 8), memcpy(guest + 12, &lock.len, 8);
    }
    memcpy(guest, &lock.type, 2), memcpy(guest + 2, &lock.whence, 2), memcpy(guest + pid_at, &lock.pid, 4);
    return result;
}

static long
iov_in(struct iovec **out, uint32_t at, uint32_t count)
{
    const uint32_t *in = P(at);

    *out = NULL;
    if (count > 1024)
        return -22;
    if (count)
        guest_readable(in, count * 8);
    if (!(*out = calloc(count + 1, sizeof(**out))))
        return -12;
    for (uint32_t i = 0; i < count; i++)
        (*out)[i] = (struct iovec){ P(in[i * 2]), in[i * 2 + 1] };
    return 0;
}

static long
c_vector(long nr, const uint32_t *a)
{
    static const long wide[] = { NR_readv, NR_writev, NR_preadv, NR_pwritev, NR_preadv2, NR_pwritev2 };
    int which = nr == 145 ? 0 : nr == 146 ? 1 : nr == 333 ? 2 : nr == 334 ? 3 : nr == 378 ? 4 : 5;
    struct iovec *v;
    long result = iov_in(&v, a[1], a[2]);

    if (!result)
        result = call(wide[which], a[0], U(v), a[2], WIDE(a[3], a[4]), 0, a[5]);
    free(v);
    return result;
}

static long
c_process_vm(long nr, const uint32_t *a)
{
    struct iovec *local, *remote = NULL;
    long result = iov_in(&local, a[1], a[2]);

    if (!result)
        result = iov_in(&remote, a[3], a[4]);
    if (!result)
        result = call(nr == 347 ? NR_process_vm_readv : NR_process_vm_writev, a[0], U(local), a[2], U(remote), a[4], a[5]);
    free(local), free(remote);
    return result;
}

static long
c_utime(long nr, const uint32_t *a)
{
    struct timespec t[2];

    if (nr == 320 || nr == 412)
        return call(NR_utimensat, (int32_t)a[0], a[1], U(times_in(t, a[2], nr == 412)), a[3]);
    if (nr == 299)
        return call(NR_futimesat, (int32_t)a[0], a[1], U(times_in(t, a[2], 0)));
    if (nr == 271)
        return call(NR_utimes, a[0], U(times_in(t, a[1], 0)));
    // utime: two counts of seconds
    int64_t seconds[2];
    if (a[1])
        seconds[0] = ((const int32_t *)P(a[1]))[0], seconds[1] = ((const int32_t *)P(a[1]))[1];
    return call(NR_utime, a[0], a[1] ? U(seconds) : 0);
}

// ---- memory

static long
c_memory(long nr, const uint32_t *a)
{
    switch (nr) {
    case 45: return compat32_brk(a[0]);
    case 90: {
        const uint32_t *m = P(a[0]);

        return m[5] & 4095 ? -22 : compat32_mmap(m[0], m[1], (int)m[2], m[3], (int)m[4], m[5]);
    }
    case 91: return compat32_give(a[0], a[1]);
    case 125: return compat32_mprotect(a[0], a[1], (int)a[2]);
    case 163: return compat32_mremap(a[0], a[1], a[2], a[3], a[4]);
    // the offset in pages
    default: return compat32_mmap(a[0], a[1], (int)a[2], a[3], (int)a[4], (uint64_t)a[5] << 12);
    }
}

// ---- time

static long
c_clock(long nr, const uint32_t *a)
{
    struct timespec t = {0}, left = {0};
    long result;

    switch (nr) {
    case 13: {
        result = call(NR_time, 0);
        if (a[0])
            *(int32_t *)P(a[0]) = (int32_t)result;
        return result;
    }
    case 78: {
        int64_t now[2];

        result = call(NR_gettimeofday, U(now), a[1]);
        if (!result && a[0])
            *(Time32 *)P(a[0]) = (Time32){ (int32_t)now[0], (int32_t)now[1] };
        return result;
    }
    case 265: case 403: case 266: case 406:
        result = call(nr == 265 || nr == 403 ? NR_clock_gettime : NR_clock_getres, (int32_t)a[0], U(&t));
        if (!result)
            time_out(a[1], &t, nr >= 403);
        return result;
    case 162:
        result = call(NR_nanosleep, U(time_in(&t, a[0], 0)), U(&left));
        if (result == -4)
            time_out(a[1], &left, 0);
        return result;
    default:
        result = call(NR_clock_nanosleep, (int32_t)a[0], a[1], U(time_in(&t, a[2], nr == 407)), U(&left));
        if (result == -4 && !(a[1] & 1))
            time_out(a[3], &left, nr == 407);
        return result;
    }
}

static long
c_timer(long nr, const uint32_t *a)
{
    struct timespec t[2], old[2] = {0};
    int wide = nr >= 403;
    long result;

    switch (nr) {
    case 259: {
        struct { uint64_t value; int32_t signo, notify, tid, rest[11]; } event = {0};
        const uint32_t *in = P(a[1]);

        if (in)
            event.value = in[0], event.signo = (int32_t)in[1], event.notify = (int32_t)in[2], event.tid = (int32_t)in[3];
        return call(NR_timer_create, (int32_t)a[0], in ? U(&event) : 0, a[2]);
    }
    case 260: case 409: case 325: case 411:
        result = call(nr == 260 || nr == 409 ? NR_timer_settime : NR_timerfd_settime, a[0], a[1], U(times_in(t, a[2], wide)),
            a[3] ? U(old) : 0);
        if (!result)
            times_out(a[3], old, wide);
        return result;
    default:
        result = call(nr == 261 || nr == 408 ? NR_timer_gettime : NR_timerfd_gettime, a[0], U(old));
        if (!result)
            times_out(a[1], old, wide);
        return result;
    }
}

// struct itimerval's microseconds are 4 bytes on Darwin with 4 of padding, all of them the same as Linux's 8 when zero
static long
c_itimer(long nr, const uint32_t *a)
{
    struct timespec t[2], old[2] = {0};
    long result = nr == 105 ? call(NR_getitimer, a[0], U(old)) :
        call(NR_setitimer, a[0], U(times_in(t, a[1], 0)), a[2] ? U(old) : 0);

    if (!result) {
        old[0].tv_nsec = (int32_t)old[0].tv_nsec, old[1].tv_nsec = (int32_t)old[1].tv_nsec;
        times_out(nr == 105 ? a[1] : a[2], old, 0);
    }
    return result;
}

static long
c_futex(long nr, const uint32_t *a)
{
    struct timespec t;
    int operation = a[1] & 0x7f;
    // the calls that wait have a time there, the others a number
    int waits = operation == 0 || operation == 6 || operation == 9 || operation == 11 || operation == 13;

    return call(NR_futex, a[0], a[1], a[2], waits ? U(time_in(&t, a[3], nr == 422)) : a[3], a[4], a[5]);
}

// ---- waiting for descriptors

static long
c_select(long nr, const uint32_t *a)
{
    const uint32_t *old = NULL;
    struct timespec t;
    uint64_t sets[3][16];
    int wide = nr == 413, brief = nr == 82 || nr == 142;

    if (nr == 82)
        a = old = P(a[0]);
    int n = (int)a[0];
    if (n < 0)
        return -22;
    if (n > 1024)
        n = 1024;
    size_t bytes = ((size_t)n + 31) / 32 * 4;
    memset(sets, 0, sizeof(sets));
    for (int i = 0; i < 3; i++)
        if (a[1 + i])
            memcpy(sets[i], P(a[1 + i]), bytes);
    struct { uint64_t set, size; } mask = {0};
    if (!brief && a[5])
        mask.set = ((const uint32_t *)P(a[5]))[0], mask.size = ((const uint32_t *)P(a[5]))[1];
    // select's microseconds stand where a timespec has nanoseconds
    long result = call(brief ? NR_select : NR_pselect6, n, a[1] ? U(sets[0]) : 0, a[2] ? U(sets[1]) : 0,
        a[3] ? U(sets[2]) : 0, U(time_in(&t, a[4], wide)), brief || !a[5] ? 0 : U(&mask));
    if (result >= 0)
        for (int i = 0; i < 3; i++)
            if (a[1 + i])
                memcpy(P(a[1 + i]), sets[i], bytes);
    if (result != -22 && result != -9)
        time_out(a[4], &t, wide);
    return result;
}

static long
c_ppoll(long nr, const uint32_t *a)
{
    struct timespec t;
    long result = call(NR_ppoll, a[0], a[1], U(time_in(&t, a[2], nr == 414)), a[3], a[4]);

    if (result >= 0 || result == -4)
        time_out(a[2], &t, nr == 414);
    return result;
}

static long
c_epoll_pwait2(long nr, const uint32_t *a)
{
    struct timespec t;

    (void)nr;
    return call(NR_epoll_pwait2, a[0], a[1], a[2], U(time_in(&t, a[3], 1)), a[4], a[5]);
}

// ---- sockets

typedef struct {
    uint32_t name;
    int32_t name_length;
    uint32_t iov, iov_count, control, control_length, flags;
} Msghdr32;

#define CONTROL_MOST 4096

// a control message's length has 4 bytes, and the next begins at a multiple of 4
static long
control_in(uint8_t *out, uint32_t *used, uint32_t at, uint32_t size)
{
    *used = 0;
    for (uint32_t offset = 0; size - offset >= 12 && offset < size;) {
        uint32_t head[3];

        memcpy(head, P(at + offset), 12);
        if (head[0] < 12 || head[0] > size - offset)
            return -22;
        uint32_t payload = head[0] - 12, space = (16 + payload + 7) & ~7U;
        if (space > CONTROL_MOST - *used)
            return -105;
        LinuxCmsg wide = { 16 + payload, (int32_t)head[1], (int32_t)head[2] };
        memset(out + *used, 0, space);
        memcpy(out + *used, &wide, 16), memcpy(out + *used + 16, P(at + offset + 12), payload);
        *used += space;
        offset += (head[0] + 3) & ~3U;
        if (offset > size)
            break;
    }
    return 0;
}

static uint32_t
control_out(uint32_t at, uint32_t room, const uint8_t *in, uint32_t size)
{
    uint32_t used = 0;

    for (uint32_t offset = 0; offset + 16 <= size;) {
        LinuxCmsg wide;

        memcpy(&wide, in + offset, 16);
        if (wide.length < 16 || wide.length > size - offset)
            break;
        uint32_t payload = (uint32_t)wide.length - 16, space = (12 + payload + 3) & ~3U;
        const uint32_t head[3] = { 12 + payload, (uint32_t)wide.level, (uint32_t)wide.type };
        if (12 + payload > room - used)
            break;
        memcpy(P(at + used), head, 12), memcpy(P(at + used + 12), in + offset + 16, payload);
        used = space > room - used ? room : used + space;
        offset += ((uint32_t)wide.length + 7) & ~7U;
    }
    return used;
}

// how much the wide form of a control buffer takes: one of descriptors has 4 bytes more in the head, credentials come second
static long
message(long nr, int fd, Msghdr32 *guest, uint32_t flags)
{
    uint8_t control[CONTROL_MOST];
    LinuxMsgHdr wide = { .name = P(guest->name), .name_length = (uint32_t)guest->name_length, .iov_count = guest->iov_count };
    struct iovec *v;
    long result = iov_in(&v, guest->iov, guest->iov_count);

    if (result)
        return result == -22 ? -90 : result;
    wide.iov = v;
    if (nr == NR_sendmsg) {
        uint32_t used = 0;

        if (guest->control && guest->control_length)
            result = control_in(control, &used, guest->control, guest->control_length);
        wide.control = used ? control : NULL, wide.control_length = used;
        if (!result)
            result = call(nr, fd, U(&wide), flags);
    } else {
        uint32_t room = guest->control ? guest->control_length : 0;

        // 12 bytes of head are 16, so what fits there fits here
        if (room >= 12) {
            uint32_t enough = room + 4 + (room >= 40 ? 8 : 0);

            wide.control = control, wide.control_length = enough > CONTROL_MOST ? CONTROL_MOST : enough;
        }
        result = call(nr, fd, U(&wide), flags);
        if (result >= 0) {
            guest->name_length = (int32_t)wide.name_length, guest->flags = (uint32_t)wide.flags;
            guest->control_length = wide.control ? control_out(guest->control, room, control, wide.control_length) : 0;
        }
    }
    free(v);
    return result;
}

static long
c_message(long nr, const uint32_t *a)
{
    return message(nr == 370 ? NR_sendmsg : NR_recvmsg, (int)a[0], P(a[1]), a[2]);
}

// struct mmsghdr: the header and a count
static long
c_mmsg(long nr, const uint32_t *a)
{
    int receiving = nr != 345;
    uint32_t n = a[2] > 1024 ? 1024 : a[2], done = 0, flags = a[3];

    for (; done < n; done++) {
        uint32_t at = a[1] + done * 32;
        long got = message(receiving ? NR_recvmsg : NR_sendmsg, (int)a[0], P(at), flags & ~0x10000U);

        if (got < 0)
            return done ? (long)done : got;
        *(uint32_t *)P(at + 28) = (uint32_t)got;
        // MSG_WAITFORONE
        if (flags & 0x10000)
            flags |= 0x40;
    }
    return done;
}

// SO_RCVTIMEO and SO_SNDTIMEO, old numbers 20 and 21 and new 66 and 67, have a time in them
static long
c_sockopt(long nr, const uint32_t *a)
{
    int is_time = a[1] == 1 && (a[2] == 20 || a[2] == 21 || a[2] == 66 || a[2] == 67), wide = a[2] >= 66;
    uint32_t option = is_time && wide ? a[2] - 46 : a[2], size = wide ? 16 : 8;
    struct timespec t = {0};

    if (!is_time)
        return call(nr == 366 ? NR_setsockopt : NR_getsockopt, a[0], a[1], a[2], a[3], a[4]);
    if (nr == 366)
        return a[4] < size ? -22 : call(NR_setsockopt, a[0], 1, option, U(time_in(&t, a[3], wide)), 16);
    uint32_t length = 16, *guest = P(a[4]);
    if (*guest < size)
        return -22;
    long result = call(NR_getsockopt, a[0], 1, option, U(&t), U(&length));
    if (!result)
        t.tv_nsec = (int32_t)t.tv_nsec, time_out(a[3], &t, wide), *guest = size;
    return result;
}

static long
c_socketcall(long nr, const uint32_t *a)
{
    static const uint8_t counts[] = { 0, 3, 3, 3, 2, 3, 3, 3, 4, 4, 4, 6, 6, 2, 5, 5, 3, 3, 4, 5, 4 };
    static const short numbers[] = { 0, NR_socket, NR_bind, NR_connect, NR_listen, NR_accept, NR_getsockname, NR_getpeername,
        NR_socketpair, 0, 0, NR_sendto, NR_recvfrom, NR_shutdown, 366, 365, 370, 372, NR_accept4, 337, 345 };
    uint32_t b[6] = {0};

    (void)nr;
    if (a[0] < 1 || a[0] > 20)
        return -22;
    memcpy(b, P(a[1]), counts[a[0]] * 4U);
    switch (a[0]) {
    case 9: return call(NR_sendto, b[0], b[1], b[2], b[3]);
    case 10: return call(NR_recvfrom, b[0], b[1], b[2], b[3]);
    case 14: case 15: return c_sockopt(numbers[a[0]], b);
    case 16: case 17: return c_message(numbers[a[0]], b);
    case 19: case 20: return c_mmsg(numbers[a[0]], b);
    default: return call(numbers[a[0]], b[0], b[1], b[2], b[3], b[4], b[5]);
    }
}

// ---- signals

typedef struct {
    uint32_t handler, flags, restorer, mask[2];
} Sigaction32;

static long
c_sigaction(long nr, const uint32_t *a)
{
    LinuxSigaction wanted, old = {0};

    if (nr == 174) {
        const Sigaction32 *in = P(a[1]);
        Sigaction32 *out = P(a[2]);

        if (in)
            wanted = (LinuxSigaction){ in->handler, in->flags, in->restorer, WIDE(in->mask[0], in->mask[1]) };
        long result = call(NR_rt_sigaction, a[0], in ? U(&wanted) : 0, U(&old), a[3]);
        if (!result && out)
            *out = (Sigaction32){ (uint32_t)old.handler, (uint32_t)old.flags, (uint32_t)old.restorer,
                { (uint32_t)old.mask, (uint32_t)(old.mask >> 32) } };
        return result;
    }
    if (nr == 48) {
        // signal: SA_RESETHAND and SA_NODEFER
        wanted = (LinuxSigaction){ a[1], 0xc0000000, 0, 0 };
        long result = call(NR_rt_sigaction, a[0], U(&wanted), U(&old), 8);
        return result ? result : (long)old.handler;
    }
    // sigaction: handler, a mask of 32 signals, flags, restorer
    const uint32_t *in = P(a[1]);
    uint32_t *out = P(a[2]);
    if (in)
        wanted = (LinuxSigaction){ in[0], in[2], in[3], in[1] };
    long result = call(NR_rt_sigaction, a[0], in ? U(&wanted) : 0, U(&old), 8);
    if (!result && out)
        out[0] = (uint32_t)old.handler, out[1] = (uint32_t)old.mask, out[2] = (uint32_t)old.flags, out[3] = (uint32_t)old.restorer;
    return result;
}

static long
c_sigmask(long nr, const uint32_t *a)
{
    uint64_t mask, old = 0;
    long result;

    switch (nr) {
    case 126:
        mask = a[1] ? *(const uint32_t *)P(a[1]) : 0;
        result = call(NR_rt_sigprocmask, a[0], a[1] ? U(&mask) : 0, U(&old), 8);
        if (!result && a[2])
            *(uint32_t *)P(a[2]) = (uint32_t)old;
        return result;
    case 73:
        result = call(NR_rt_sigpending, U(&old), 8);
        if (!result)
            *(uint32_t *)P(a[0]) = (uint32_t)old;
        return result;
    default:
        // sigsuspend, its mask the third argument
        mask = a[2];
        return call(NR_rt_sigsuspend, U(&mask), 8);
    }
}

static long
c_sigwait(long nr, const uint32_t *a)
{
    struct timespec t;
    int32_t info[32];
    long result = call(NR_rt_sigtimedwait, a[0], U(info), U(time_in(&t, a[2], nr == 421)), a[3]);

    if (result > 0 && a[1])
        compat32_siginfo_out(P(a[1]), info);
    return result;
}

static long
c_sigqueue(long nr, const uint32_t *a)
{
    int32_t info[32];
    uint32_t at = nr == 178 ? a[2] : a[3];

    if (at)
        compat32_siginfo_in(info, P(at));
    return nr == 178 ? call(NR_rt_sigqueueinfo, a[0], a[1], at ? U(info) : 0) :
        call(NR_rt_tgsigqueueinfo, a[0], a[1], a[2], at ? U(info) : 0);
}

static long
c_sigaltstack(long nr, const uint32_t *a)
{
    struct { uint64_t sp; int32_t flags, pad; uint64_t size; } wanted = {0}, old = {0};
    const LinuxStack32 *in = P(a[0]);
    LinuxStack32 *out = P(a[1]);

    (void)nr;
    if (in)
        wanted.sp = in->sp, wanted.flags = in->flags, wanted.size = in->size;
    long result = call(NR_sigaltstack, in ? U(&wanted) : 0, U(&old));
    if (out && (!result || result == -1 || result == -12))
        *out = (LinuxStack32){ (uint32_t)old.sp, old.flags, (uint32_t)old.size };
    return result;
}

// ---- processes

static void
rusage_out(uint32_t at, const int64_t *in)
{
    int32_t *out = P(at);

    for (int i = 0; at && i < 18; i++)
        out[i] = (int32_t)in[i];
}

static long
c_wait(long nr, const uint32_t *a)
{
    int64_t usage[18] = {0};
    long result;

    if (nr == 284) {
        int32_t info[32];
        int32_t *out = P(a[2]);

        result = call(NR_waitid, a[0], a[1], U(info), a[3], U(usage));
        if (!result && out) {
            LinuxSiginfo32 brief;

            compat32_siginfo_out(&brief, info);
            memcpy(out, &brief, sizeof(brief));
        }
        if (!result)
            rusage_out(a[4], usage);
        return result;
    }
    result = call(NR_wait4, (int32_t)a[0], a[1], a[2], nr == 114 && a[3] ? U(usage) : 0);
    if (result > 0 && nr == 114)
        rusage_out(a[3], usage);
    return result;
}

static long
c_usage(long nr, const uint32_t *a)
{
    int64_t usage[18] = {0};
    long result;

    if (nr == 77) {
        result = call(NR_getrusage, (int32_t)a[0], U(usage));
        if (!result)
            rusage_out(a[1], usage);
        return result;
    }
    if (nr == 43) {
        result = call(NR_times, U(usage));
        if (a[0])
            for (int i = 0; i < 4; i++)
                ((int32_t *)P(a[0]))[i] = (int32_t)usage[i];
        // an answer that looks like an error is none, it wraps
        return result & 0x7fffffff;
    }
    // sysinfo: uptime, three loads, total, free, shared, buffer, two of swap, processes, two of high memory, unit
    struct { int64_t uptime; uint64_t loads[3], memory[6]; uint16_t processes, pad; uint64_t high[2]; uint32_t unit; } in = {0};
    struct { int32_t uptime; uint32_t loads[3], memory[6]; uint16_t processes, pad; uint32_t high[2], unit; uint8_t rest[8]; } out = {0};
    result = call(NR_sysinfo, U(&in));
    if (result)
        return result;
    out.uptime = (int32_t)in.uptime, out.processes = in.processes;
    uint64_t unit = in.unit ? in.unit : 1, most = 0;
    unsigned shift = 0;
    for (int i = 0; i < 6; i++)
        most = in.memory[i] * unit > most ? in.memory[i] * unit : most;
    // in pages when it does not fit in bytes
    if (most > UINT32_MAX)
        shift = 12;
    for (int i = 0; i < 3; i++)
        out.loads[i] = (uint32_t)in.loads[i];
    for (int i = 0; i < 6; i++)
        out.memory[i] = (uint32_t)(in.memory[i] * unit >> shift);
    out.unit = 1U << shift;
    memcpy(P(a[0]), &out, 64);
    return 0;
}

static long
c_limit(long nr, const uint32_t *a)
{
    LinuxRlimit limit;
    uint32_t *guest = P(a[1]), least = nr == 76 ? INT32_MAX : UINT32_MAX;

    if (nr == 75) {
        limit.current = guest[0] == UINT32_MAX ? UINT64_MAX : guest[0], limit.maximum = guest[1] == UINT32_MAX ? UINT64_MAX : guest[1];
        return call(NR_setrlimit, a[0], U(&limit));
    }
    long result = call(NR_getrlimit, a[0], U(&limit));
    if (!result)
        guest[0] = limit.current > least ? least : (uint32_t)limit.current, guest[1] = limit.maximum > least ? least : (uint32_t)limit.maximum;
    return result;
}

static char **
strings_in(uint32_t at)
{
    const uint32_t *in = P(at);
    size_t n = 0;

    while (in && in[n])
        n++;
    char **out = calloc(n + 1, sizeof(*out));
    for (size_t i = 0; out && i < n; i++)
        out[i] = P(in[i]);
    return out;
}

static long
c_exec(long nr, const uint32_t *a)
{
    int at = nr == 358;
    char **argv = strings_in(a[1 + at]), **envp = strings_in(a[2 + at]);
    long result = !argv || !envp ? -12 : at ? call(NR_execveat, (int32_t)a[0], a[1], U(argv), U(envp), a[4]) :
        call(NR_execve, a[0], U(argv), U(envp));

    free(argv), free(envp);
    return result;
}

// ids of 16 bits: -1 is none, and one that does not fit is 65534
static uint32_t
id_in(uint32_t id)
{
    return (id & 0xffff) == 0xffff ? UINT32_MAX : id & 0xffff;
}

static uint16_t
id_out(uint32_t id)
{
    return id > 0xffff ? 65534 : (uint16_t)id;
}

static long
c_ids(long nr, const uint32_t *a)
{
    uint32_t ids[3];
    long result;

    switch (nr) {
    case 24: return id_out((uint32_t)call(NR_getuid, 0));
    case 47: return id_out((uint32_t)call(NR_getgid, 0));
    case 49: return id_out((uint32_t)call(NR_geteuid, 0));
    case 50: return id_out((uint32_t)call(NR_getegid, 0));
    case 23: return call(NR_setuid, a[0] & 0xffff);
    case 46: return call(NR_setgid, a[0] & 0xffff);
    case 70: return call(NR_setreuid, id_in(a[0]), id_in(a[1]));
    case 71: return call(NR_setregid, id_in(a[0]), id_in(a[1]));
    case 164: return call(NR_setresuid, id_in(a[0]), id_in(a[1]), id_in(a[2]));
    case 170: return call(NR_setresgid, id_in(a[0]), id_in(a[1]), id_in(a[2]));
    case 138: return call(NR_setfsuid, id_in(a[0]));
    case 139: return call(NR_setfsgid, id_in(a[0]));
    case 16: return call(NR_lchown, a[0], id_in(a[1]), id_in(a[2]));
    case 95: return call(NR_fchown, a[0], id_in(a[1]), id_in(a[2]));
    case 182: return call(NR_chown, a[0], id_in(a[1]), id_in(a[2]));
    case 165: case 171:
        result = call(nr == 165 ? NR_getresuid : NR_getresgid, U(ids), U(ids + 1), U(ids + 2));
        for (int i = 0; i < 3 && !result; i++)
            *(uint16_t *)P(a[i]) = id_out(ids[i]);
        return result;
    default: {
        // getgroups
        uint32_t groups[256];

        if ((int)a[0] < 0)
            return -22;
        result = call(NR_getgroups, a[0] > 256 ? 256 : a[0], U(groups));
        for (long i = 0; a[0] && i < result; i++)
            ((uint16_t *)P(a[1]))[i] = id_out(groups[i]);
        return result;
    }
    }
}

static long
c_robust(long nr, const uint32_t *a)
{
    if (nr == 311)
        return a[0] && a[1] == 12 ? (compat32_robust_head = a[0], 0) : -22;
    if (a[0] && (long)(int)a[0] != call(NR_gettid, 0))
        return -3;
    *(uint32_t *)P(a[1]) = compat32_robust_head, *(uint32_t *)P(a[2]) = 12;
    return 0;
}

static long
c_thread_area(long nr, const uint32_t *a)
{
    return nr == 243 ? compat32_set_thread_area(P(a[0])) : compat32_get_thread_area(P(a[0]));
}

// olduname, 109: five names of 65 bytes, without the domain's
static long
c_uname(long nr, const uint32_t *a)
{
    char names[6][65];
    long result = call(NR_uname, U(names));

    (void)nr;
    if (!result)
        memcpy(P(a[0]), names, 5 * 65);
    return result;
}

static long
c_affinity(long nr, const uint32_t *a)
{
    uint64_t mask[128] = {0};
    size_t size = a[1] > sizeof(mask) ? sizeof(mask) : a[1];

    if (nr == 241) {
        memcpy(mask, P(a[2]), size);
        return call(NR_sched_setaffinity, a[0], size < 8 ? 8 : size, U(mask));
    }
    if (size < 4 || (size & 3))
        return -22;
    long result = call(NR_sched_getaffinity, a[0], sizeof(mask), U(mask));
    if (result < 0)
        return result;
    if ((size_t)result > size)
        result = (long)size;
    memcpy(P(a[2]), mask, (size_t)result);
    return result;
}

// ---- System V IPC, one call with a number, or one each

// where shmat put a segment and how long it is, for shmdt
static struct { uint32_t at, size; } attached[256];

static long
shm_attach(uint32_t id, uint32_t at, uint32_t flags)
{
    uint64_t segment[14] = {0};
    // the size comes after the permissions
    long result = call(NR_shmctl, id, 2, U(segment));

    if (result < 0)
        return result;
    uint64_t size = segment[6];
    if (!size || size > UINT32_MAX - 4095)
        return -12;
    if (flags & 020000)
        at &= ~4095U;
    if (at & 4095)
        return -22;
    uint32_t length = (uint32_t)round_up(size);
    if (at && (flags & 040000))
        compat32_give(at, length);
    const uint32_t wanted = at;
    if (!(at = (uint32_t)compat32_take(at, length)))
        return wanted ? -22 : -12;
    result = call(NR_shmat, id, at, (flags & ~020000U) | 040000);
    if (result != (long)at) {
        compat32_give(at, length);
        return result;
    }
    for (int i = 0; i < 256; i++) {
        uint32_t none = 0;

        if (__atomic_compare_exchange_n(&attached[i].at, &none, at, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
            attached[i].size = length;
            break;
        }
    }
    return result;
}

static long
shm_detach(uint32_t at)
{
    long result = call(NR_shmdt, at);

    // the pages are nobody's until they are reserved again
    for (int i = 0; !result && at && i < 256; i++)
        if (attached[i].at == at) {
            compat32_give(at, attached[i].size);
            attached[i].at = 0;
            break;
        }
    return result;
}

static long
shm_control(uint32_t id, uint32_t command, uint32_t at)
{
    uint64_t wide[14] = {0};
    uint32_t *guest = P(at), out[21] = {0};

    command &= ~0x100U;
    if (command == 1) {
        // IPC_SET: owner, group and mode
        call(NR_shmctl, id, 2, U(wide));
        ((uint32_t *)wide)[1] = guest[1], ((uint32_t *)wide)[2] = guest[2], ((uint32_t *)wide)[5] = guest[5];
        return call(NR_shmctl, id, 1, U(wide));
    }
    if (command != 2 && command != 13 && command != 15)
        return command == 0 || command == 11 || command == 12 ? call(NR_shmctl, id, command, 0) : -22;
    long result = call(NR_shmctl, id, command, U(wide));
    if (result < 0)
        return result;
    // struct shmid64_ds: ipc64_perm of 36 bytes, size, three times of two words, creator, last, attached
    memcpy(out, wide, 28);
    out[9] = (uint32_t)wide[6];
    for (int i = 0; i < 3; i++)
        out[10 + i * 2] = (uint32_t)wide[7 + i], out[11 + i * 2] = (uint32_t)(wide[7 + i] >> 32);
    out[16] = (uint32_t)wide[10], out[17] = (uint32_t)(wide[10] >> 32), out[18] = (uint32_t)wide[11];
    memcpy(guest, out, sizeof(out));
    return result;
}

static long
sem_control(uint32_t id, uint32_t number, uint32_t command, uint32_t value)
{
    uint64_t wide[13] = {0};
    uint32_t *guest = P(value);

    command &= ~0x100U;
    if (command == 2) {
        long result = call(NR_semctl, id, number, 2, U(wide));

        // struct semid64_ds: permissions, two times of two words, the count
        if (result >= 0) {
            memset(guest, 0, 64);
            memcpy(guest, wide, 28);
            guest[9] = (uint32_t)wide[6], guest[10] = (uint32_t)(wide[6] >> 32);
            guest[11] = (uint32_t)wide[8], guest[12] = (uint32_t)(wide[8] >> 32), guest[13] = (uint32_t)wide[10];
        }
        return result;
    }
    if (command == 1) {
        call(NR_semctl, id, number, 2, U(wide));
        ((uint32_t *)wide)[1] = guest[1], ((uint32_t *)wide)[2] = guest[2], ((uint32_t *)wide)[5] = guest[5];
        return call(NR_semctl, id, number, 1, U(wide));
    }
    return call(NR_semctl, id, number, command, value);
}

// a message begins with its type, a long
static long
message_send(uint32_t id, uint32_t at, uint32_t size, uint32_t flags)
{
    if (size > 65536)
        return -22;
    guest_readable(P(at), size + 4);
    int64_t *wide = malloc(size + 8);
    if (!wide)
        return -12;
    wide[0] = *(const int32_t *)P(at);
    memcpy(wide + 1, P(at + 4), size);
    long result = call(NR_msgsnd, id, U(wide), size, flags);
    free(wide);
    return result;
}

static long
message_receive(uint32_t id, uint32_t at, uint32_t size, int32_t type, uint32_t flags)
{
    uint32_t most = size > 65536 ? 65536 : size;

    if ((int32_t)size < 0)
        return -22;
    int64_t *wide = malloc(most + 8);
    if (!wide)
        return -12;
    long result = call(NR_msgrcv, id, U(wide), most, type, flags);
    if (result >= 0) {
        guest_writable(P(at), (size_t)result + 4);
        *(int32_t *)P(at) = (int32_t)wide[0];
        memcpy(P(at + 4), wide + 1, (size_t)result);
    }
    free(wide);
    return result;
}

static long
message_control(uint32_t id, uint32_t command, uint32_t at)
{
    uint64_t wide[15] = {0};
    uint32_t *guest = P(at), out[22] = {0};

    command &= ~0x100U;
    if (command == 1) {
        long result = call(NR_msgctl, id, 2, U(wide));

        if (result < 0)
            return result;
        ((uint32_t *)wide)[1] = guest[1], ((uint32_t *)wide)[2] = guest[2], ((uint32_t *)wide)[5] = guest[5];
        wide[11] = guest[17];
        return call(NR_msgctl, id, 1, U(wide));
    }
    if (command != 2)
        return call(NR_msgctl, id, command, at);
    long result = call(NR_msgctl, id, 2, U(wide));
    if (result < 0)
        return result;
    // struct msqid64_ds: permissions, three times of two words, bytes, messages, most bytes, last sender and receiver
    memcpy(out, wide, 28);
    for (int i = 0; i < 3; i++) {
        out[9 + i * 2] = (uint32_t)wide[6 + i], out[10 + i * 2] = (uint32_t)(wide[6 + i] >> 32);
        out[15 + i] = (uint32_t)wide[9 + i];
    }
    out[18] = (uint32_t)wide[12], out[19] = (uint32_t)(wide[12] >> 32);
    memcpy(guest, out, sizeof(out));
    return result;
}

static long
c_ipc(long nr, const uint32_t *a)
{
    struct timespec t;

    switch (nr) {
    case 393: return call(NR_semget, a[0], a[1], a[2]);
    case 394: return sem_control(a[0], a[1], a[2], a[3]);
    case 395: return call(NR_shmget, a[0], a[1], a[2]);
    case 396: return shm_control(a[0], a[1], a[2]);
    case 397: return shm_attach(a[0], a[1], a[2]);
    case 398: return shm_detach(a[0]);
    case 399: return call(NR_msgget, a[0], a[1]);
    case 400: return message_send(a[0], a[1], a[2], a[3]);
    case 401: return message_receive(a[0], a[1], a[2], (int32_t)a[3], a[4]);
    case 402: return message_control(a[0], a[1], a[2]);
    case 420: return call(NR_semtimedop, a[0], a[1], a[2], U(time_in(&t, a[3], 1)));
    }
    // ipc: what, then first, second, third, pointer and fifth
    switch (a[0] & 0xffff) {
    case 1: return call(NR_semop, a[1], a[4], a[2]);
    case 2: return call(NR_semget, a[1], a[2], a[3]);
    case 3: return sem_control(a[1], a[2], a[3], *(const uint32_t *)P(a[4]));
    case 4: return call(NR_semtimedop, a[1], a[4], a[2], U(time_in(&t, a[5], 0)));
    case 11: return message_send(a[1], a[4], a[2], a[3]);
    case 12:
        // the first version has the buffer and the type in a structure
        if (!(a[0] >> 16))
            return message_receive(a[1], ((const uint32_t *)P(a[4]))[0], a[2], ((const int32_t *)P(a[4]))[1], a[3]);
        return message_receive(a[1], a[4], a[2], (int32_t)a[5], a[3]);
    case 13: return call(NR_msgget, a[1], a[2]);
    case 14: return message_control(a[1], a[2], a[4]);
    case 21: {
        long at = shm_attach(a[1], a[4], a[2]);

        if (at < 0 && at > -4096)
            return at;
        *(uint32_t *)P(a[3]) = (uint32_t)at;
        return 0;
    }
    case 22: return shm_detach(a[4]);
    case 23: return call(NR_shmget, a[1], a[2], a[3]);
    case 24: return shm_control(a[1], a[2], a[4]);
    default: return -38;
    }
}

// ---- graphics

// drm's requests whose structures hold a long or a pointer, or are padded to 8 bytes at the end. The number has the
// structure's size in it. The others are the same in both sizes
static long
c_ioctl(long nr, const uint32_t *a)
{
    const uint32_t request = a[1];
    uint32_t *in = P(a[2]);
    // of 32-bit words, the largest is 288 bytes
    union { uint32_t w[72]; uint64_t q[36]; } out;
    long result;

    (void)nr;
    // the ones that are only padded: planes, an object's properties, one property, metadata and buffers of amdgpu, radeon
    static const struct { uint32_t narrow, wide; } padded[] = {
        { 0xc00c64b5, 0xc01064b5 }, { 0xc01c64b9, 0xc02064b9 }, { 0xc01464ba, 0xc01864ba },
        { 0xc11c6446, 0xc1206446 }, { 0xc01c645d, 0xc020645d },
    };
    if ((request >> 8 & 0xff) != 'd')
        return call(NR_ioctl, (int)a[0], request, a[2]);
    memset(&out, 0, sizeof(out));
    for (size_t i = 0; i < sizeof(padded) / sizeof(padded[0]); i++)
        if (request == padded[i].narrow) {
            memcpy(&out, in, request >> 16 & 0x3fff);
            result = call(NR_ioctl, (int)a[0], padded[i].wide, &out);
            if (!result)
                memcpy(in, &out, request >> 16 & 0x3fff);
            return result;
        }

    switch (request) {
    case 0xc0246400: // VERSION: three numbers, then the length and place of the name, the date and the description
        for (int i = 0; i < 6; i++)
            out.q[2 + i] = in[3 + i];
        result = call(NR_ioctl, (int)a[0], 0xc0406400, &out);
        if (!result) {
            memcpy(in, &out, 12);
            in[3] = (uint32_t)out.q[2], in[5] = (uint32_t)out.q[4], in[7] = (uint32_t)out.q[6];
        }
        return result;
    case 0xc0086401: // GET_UNIQUE: a length and a place
        out.q[0] = in[0], out.q[1] = in[1];
        result = call(NR_ioctl, (int)a[0], 0xc0106401, &out);
        if (!result)
            in[0] = (uint32_t)out.q[0];
        return result;
    case 0xc0186405: // GET_CLIENT: two ints, then four longs
        out.w[0] = in[0];
        result = call(NR_ioctl, (int)a[0], 0xc0286405, &out);
        if (!result) {
            memcpy(in, &out, 8);
            for (int i = 0; i < 4; i++)
                in[2 + i] = (uint32_t)out.q[1 + i];
        }
        return result;
    case 0x807c6406: // GET_STATS: a count, then 15 of a long and an int
        result = call(NR_ioctl, (int)a[0], 0x80f86406, &out);
        if (!result) {
            in[0] = (uint32_t)out.q[0];
            for (int i = 0; i < 15; i++)
                in[1 + 2 * i] = (uint32_t)out.q[1 + 2 * i], in[2 + 2 * i] = out.w[4 + 4 * i];
        }
        return result;
    case 0xc010643a: // WAIT_VBLANK: two ints and a long, answered with two ints and two longs
        out.w[0] = in[0], out.w[1] = in[1], out.q[1] = in[2];
        result = call(NR_ioctl, (int)a[0], 0xc018643a, &out);
        if (!result)
            in[0] = out.w[0], in[1] = out.w[1], in[2] = (uint32_t)out.q[1], in[3] = (uint32_t)out.q[2];
        return result;
    case 0xc06464b8: case 0xc06464ce: // ADDFB2 and GETFB2: 17 ints, then four 64-bit modifiers
        memcpy(&out, in, 68), memcpy(&out.q[9], in + 17, 32);
        result = call(NR_ioctl, (int)a[0], request == 0xc06464b8 ? 0xc06864b8 : 0xc06864ce, &out);
        if (!result)
            memcpy(in, &out, 68), memcpy(in + 17, &out.q[9], 32);
        return result;
    case 0xc0086446: // i915's GETPARAM: a number and a place
        out.w[0] = in[0], out.q[1] = in[1];
        return call(NR_ioctl, (int)a[0], 0xc0106446, &out);
    }
    return call(NR_ioctl, (int)a[0], request, a[2]);
}

// ---- the table: another number and nothing else to do, or a function

typedef struct {
    short wide;
    long (*run)(long nr, const uint32_t *a);
} Call32;

static const Call32 calls[] = {
    [3] = { NR_read, 0 }, [4] = { NR_write, 0 }, [5] = { NR_open, 0 }, [6] = { NR_close, 0 }, [7] = { 0, c_wait },
    [8] = { NR_creat, 0 }, [9] = { NR_link, 0 }, [10] = { NR_unlink, 0 }, [11] = { 0, c_exec }, [12] = { NR_chdir, 0 },
    [13] = { 0, c_clock }, [14] = { NR_mknod, 0 }, [15] = { NR_chmod, 0 }, [16] = { 0, c_ids }, [19] = { 0, c_offsets },
    [20] = { NR_getpid, 0 }, [21] = { NR_mount, 0 }, [23] = { 0, c_ids }, [24] = { 0, c_ids }, [27] = { NR_alarm, 0 },
    [29] = { NR_pause, 0 }, [30] = { 0, c_utime }, [33] = { NR_access, 0 }, [36] = { NR_sync, 0 }, [37] = { NR_kill, 0 },
    [38] = { NR_rename, 0 }, [39] = { NR_mkdir, 0 }, [40] = { NR_rmdir, 0 }, [41] = { NR_dup, 0 }, [42] = { NR_pipe, 0 },
    [43] = { 0, c_usage }, [45] = { 0, c_memory }, [46] = { 0, c_ids }, [47] = { 0, c_ids }, [48] = { 0, c_sigaction },
    [49] = { 0, c_ids }, [50] = { 0, c_ids }, [52] = { NR_umount2, 0 }, [54] = { 0, c_ioctl }, [55] = { 0, c_fcntl },
    [57] = { NR_setpgid, 0 }, [60] = { NR_umask, 0 }, [61] = { NR_chroot, 0 }, [63] = { NR_dup2, 0 }, [64] = { NR_getppid, 0 },
    [65] = { NR_getpgrp, 0 }, [66] = { NR_setsid, 0 }, [67] = { 0, c_sigaction }, [70] = { 0, c_ids }, [71] = { 0, c_ids },
    [72] = { 0, c_sigmask }, [73] = { 0, c_sigmask }, [74] = { NR_sethostname, 0 }, [75] = { 0, c_limit }, [76] = { 0, c_limit },
    [77] = { 0, c_usage }, [78] = { 0, c_clock }, [80] = { 0, c_ids }, [82] = { 0, c_select }, [83] = { NR_symlink, 0 },
    [85] = { NR_readlink, 0 }, [90] = { 0, c_memory }, [91] = { 0, c_memory }, [92] = { 0, c_offsets }, [93] = { 0, c_offsets },
    [94] = { NR_fchmod, 0 }, [95] = { 0, c_ids }, [96] = { NR_getpriority, 0 }, [97] = { NR_setpriority, 0 },
    [99] = { 0, c_statfs }, [100] = { 0, c_statfs }, [102] = { 0, c_socketcall }, [104] = { 0, c_itimer }, [105] = { 0, c_itimer },
    [106] = { 0, c_stat }, [107] = { 0, c_stat }, [108] = { 0, c_stat }, [109] = { 0, c_uname }, [114] = { 0, c_wait },
    [116] = { 0, c_usage }, [117] = { 0, c_ipc }, [118] = { NR_fsync, 0 }, [121] = { NR_setdomainname, 0 }, [122] = { NR_uname, 0 },
    [125] = { 0, c_memory }, [126] = { 0, c_sigmask }, [132] = { NR_getpgid, 0 }, [133] = { NR_fchdir, 0 },
    [136] = { NR_personality, 0 }, [138] = { 0, c_ids }, [139] = { 0, c_ids }, [140] = { 0, c_offsets }, [141] = { 0, c_getdents },
    [142] = { 0, c_select }, [143] = { NR_flock, 0 }, [144] = { NR_msync, 0 }, [145] = { 0, c_vector }, [146] = { 0, c_vector },
    [147] = { NR_getsid, 0 }, [148] = { NR_fdatasync, 0 }, [150] = { NR_mlock, 0 }, [151] = { NR_munlock, 0 },
    [152] = { NR_mlockall, 0 }, [153] = { NR_munlockall, 0 }, [154] = { NR_sched_setparam, 0 }, [155] = { NR_sched_getparam, 0 },
    [156] = { NR_sched_setscheduler, 0 }, [157] = { NR_sched_getscheduler, 0 }, [158] = { NR_sched_yield, 0 },
    [159] = { NR_sched_get_priority_max, 0 }, [160] = { NR_sched_get_priority_min, 0 }, [162] = { 0, c_clock },
    [163] = { 0, c_memory }, [164] = { 0, c_ids }, [165] = { 0, c_ids }, [168] = { NR_poll, 0 }, [170] = { 0, c_ids },
    [171] = { 0, c_ids }, [172] = { NR_prctl, 0 }, [174] = { 0, c_sigaction }, [175] = { NR_rt_sigprocmask, 0 },
    [176] = { NR_rt_sigpending, 0 }, [177] = { 0, c_sigwait }, [178] = { 0, c_sigqueue }, [179] = { NR_rt_sigsuspend, 0 },
    [180] = { 0, c_offsets }, [181] = { 0, c_offsets }, [182] = { 0, c_ids }, [183] = { NR_getcwd, 0 }, [184] = { NR_capget, 0 },
    [185] = { NR_capset, 0 }, [186] = { 0, c_sigaltstack }, [187] = { 0, c_offsets }, [191] = { 0, c_limit },
    [192] = { 0, c_memory }, [193] = { 0, c_offsets }, [194] = { 0, c_offsets }, [195] = { 0, c_stat }, [196] = { 0, c_stat },
    [197] = { 0, c_stat }, [198] = { NR_lchown, 0 }, [199] = { NR_getuid, 0 }, [200] = { NR_getgid, 0 }, [201] = { NR_geteuid, 0 },
    [202] = { NR_getegid, 0 }, [203] = { NR_setreuid, 0 }, [204] = { NR_setregid, 0 }, [205] = { NR_getgroups, 0 },
    [206] = { NR_setgroups, 0 }, [207] = { NR_fchown, 0 }, [208] = { NR_setresuid, 0 }, [209] = { NR_getresuid, 0 },
    [210] = { NR_setresgid, 0 }, [211] = { NR_getresgid, 0 }, [212] = { NR_chown, 0 }, [213] = { NR_setuid, 0 },
    [214] = { NR_setgid, 0 }, [215] = { NR_setfsuid, 0 }, [216] = { NR_setfsgid, 0 }, [217] = { NR_pivot_root, 0 },
    [218] = { NR_mincore, 0 }, [219] = { NR_madvise, 0 }, [220] = { NR_getdents64, 0 }, [221] = { 0, c_fcntl },
    [224] = { NR_gettid, 0 }, [225] = { 0, c_offsets }, [226] = { NR_setxattr, 0 }, [227] = { NR_lsetxattr, 0 },
    [228] = { NR_fsetxattr, 0 }, [229] = { NR_getxattr, 0 }, [230] = { NR_lgetxattr, 0 }, [231] = { NR_fgetxattr, 0 },
    [232] = { NR_listxattr, 0 }, [233] = { NR_llistxattr, 0 }, [234] = { NR_flistxattr, 0 }, [235] = { NR_removexattr, 0 },
    [236] = { NR_lremovexattr, 0 }, [237] = { NR_fremovexattr, 0 }, [238] = { NR_tkill, 0 }, [239] = { NR_sendfile, 0 },
    [240] = { 0, c_futex }, [241] = { 0, c_affinity }, [242] = { 0, c_affinity }, [243] = { 0, c_thread_area },
    [244] = { 0, c_thread_area }, [250] = { 0, c_offsets }, [254] = { NR_epoll_create, 0 }, [255] = { NR_epoll_ctl, 0 },
    [256] = { NR_epoll_wait, 0 }, [258] = { NR_set_tid_address, 0 }, [259] = { 0, c_timer }, [260] = { 0, c_timer },
    [261] = { 0, c_timer }, [262] = { NR_timer_getoverrun, 0 }, [263] = { NR_timer_delete, 0 }, [265] = { 0, c_clock },
    [266] = { 0, c_clock }, [267] = { 0, c_clock }, [268] = { 0, c_statfs }, [269] = { 0, c_statfs }, [270] = { NR_tgkill, 0 },
    [271] = { 0, c_utime }, [272] = { 0, c_offsets }, [284] = { 0, c_wait }, [291] = { NR_inotify_init, 0 },
    [292] = { NR_inotify_add_watch, 0 }, [293] = { NR_inotify_rm_watch, 0 }, [295] = { NR_openat, 0 }, [296] = { NR_mkdirat, 0 },
    [297] = { NR_mknodat, 0 }, [298] = { NR_fchownat, 0 }, [299] = { 0, c_utime }, [300] = { 0, c_stat }, [301] = { NR_unlinkat, 0 },
    [302] = { NR_renameat, 0 }, [303] = { NR_linkat, 0 }, [304] = { NR_symlinkat, 0 }, [305] = { NR_readlinkat, 0 },
    [306] = { NR_fchmodat, 0 }, [307] = { NR_faccessat, 0 }, [308] = { 0, c_select }, [309] = { 0, c_ppoll },
    [310] = { NR_unshare, 0 }, [311] = { 0, c_robust }, [312] = { 0, c_robust }, [313] = { NR_splice, 0 }, [314] = { 0, c_offsets },
    [318] = { NR_getcpu, 0 }, [319] = { NR_epoll_pwait, 0 }, [320] = { 0, c_utime }, [321] = { NR_signalfd, 0 },
    [322] = { NR_timerfd_create, 0 }, [323] = { NR_eventfd, 0 }, [324] = { 0, c_offsets }, [325] = { 0, c_timer },
    [326] = { 0, c_timer }, [327] = { NR_signalfd4, 0 }, [328] = { NR_eventfd2, 0 }, [329] = { NR_epoll_create1, 0 },
    [330] = { NR_dup3, 0 }, [331] = { NR_pipe2, 0 }, [332] = { NR_inotify_init1, 0 }, [333] = { 0, c_vector }, [334] = { 0, c_vector },
    [335] = { 0, c_sigqueue }, [337] = { 0, c_mmsg }, [340] = { NR_prlimit64, 0 }, [344] = { NR_syncfs, 0 }, [345] = { 0, c_mmsg },
    [346] = { NR_setns, 0 }, [347] = { 0, c_process_vm }, [348] = { 0, c_process_vm }, [353] = { NR_renameat2, 0 },
    [355] = { NR_getrandom, 0 }, [356] = { NR_memfd_create, 0 }, [358] = { 0, c_exec }, [359] = { NR_socket, 0 },
    [360] = { NR_socketpair, 0 }, [361] = { NR_bind, 0 }, [362] = { NR_connect, 0 }, [363] = { NR_listen, 0 },
    [364] = { NR_accept4, 0 }, [365] = { 0, c_sockopt }, [366] = { 0, c_sockopt }, [367] = { NR_getsockname, 0 },
    [368] = { NR_getpeername, 0 }, [369] = { NR_sendto, 0 }, [370] = { 0, c_message }, [371] = { NR_recvfrom, 0 },
    [372] = { 0, c_message }, [373] = { NR_shutdown, 0 }, [375] = { NR_membarrier, 0 }, [376] = { NR_mlock2, 0 },
    [377] = { NR_copy_file_range, 0 }, [378] = { 0, c_vector }, [379] = { 0, c_vector }, [383] = { NR_statx, 0 },
    [386] = { NR_rseq, 0 }, [393] = { 0, c_ipc }, [394] = { 0, c_ipc }, [395] = { 0, c_ipc }, [396] = { 0, c_ipc },
    [397] = { 0, c_ipc }, [398] = { 0, c_ipc }, [399] = { 0, c_ipc }, [400] = { 0, c_ipc }, [401] = { 0, c_ipc }, [402] = { 0, c_ipc }, [403] = { 0, c_clock }, [406] = { 0, c_clock }, [407] = { 0, c_clock },
    [408] = { 0, c_timer }, [409] = { 0, c_timer }, [410] = { 0, c_timer }, [411] = { 0, c_timer }, [412] = { 0, c_utime },
    [413] = { 0, c_select }, [414] = { 0, c_ppoll }, [417] = { 0, c_mmsg }, [420] = { 0, c_ipc }, [421] = { 0, c_sigwait },
    [422] = { 0, c_futex }, [424] = { NR_pidfd_send_signal, 0 }, [434] = { NR_pidfd_open, 0 }, [436] = { NR_close_range, 0 },
    [437] = { NR_openat2, 0 }, [438] = { NR_pidfd_getfd, 0 }, [439] = { NR_faccessat2, 0 }, [441] = { 0, c_epoll_pwait2 },
    [452] = { NR_fchmodat2, 0 },
};

// the calls a handler always ends, SA_RESTART or not
int
compat32_no_restart(long nr)
{
    static const short list[] = { 29, 72, 82, 117, 142, 162, 168, 177, 179, 256, 267, 308, 309, 319, 400, 401, 407, 413, 414, 420, 421, 441 };

    for (size_t i = 0; i < sizeof(list) / sizeof(list[0]); i++)
        if (list[i] == nr)
            return 1;
    return 0;
}

// what is not made here: exit, fork, clone and sigreturn, which work on the guest's own registers
long
compat32_syscall(const GuestRegs *r)
{
    long nr = (int32_t)r->rax;
    const uint32_t a[6] = { (uint32_t)r->rbx, (uint32_t)r->rcx, (uint32_t)r->rdx, (uint32_t)r->rsi, (uint32_t)r->rdi, (uint32_t)r->rbp };

    if (nr < 0 || nr >= (long)(sizeof(calls) / sizeof(calls[0])) || (!calls[nr].run && !calls[nr].wide && nr != 3))
        return -38;
    return calls[nr].run ? calls[nr].run(nr, a) : call(calls[nr].wide, a[0], a[1], a[2], a[3], a[4], a[5]);
}
#endif
