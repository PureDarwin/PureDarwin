// sysv.c - System V semaphores and message queues, which are Darwin's own with other numbers and layouts, and System V
// shared memory, which is files here: Darwin's is limited to a few segments of 4 MB
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <libproc.h>
#include <limits.h>
#include <mach/mach.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ipc.h>
#include <sys/mman.h>
#include <sys/msg.h>
#include <sys/sem.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "elftrans.h"
#include "linux_nr.h"

typedef struct {
    int32_t key;
    uint32_t uid, gid, cuid, cgid;
    uint32_t mode;
    uint16_t seq, pad;
    uint32_t pad2;
    uint64_t unused[2];
} LinuxIpcPerm;

typedef struct {
    LinuxIpcPerm perm;
#ifdef ELFTRANS_GUEST_ARM64
    int64_t otime, ctime;
#else
    int64_t otime, unused1, ctime, unused2;
#endif
    uint64_t nsems, unused3, unused4;
} LinuxSemid;

typedef struct {
    LinuxIpcPerm perm;
    uint64_t size;
    int64_t atime, dtime, ctime;
    int32_t cpid, lpid;
    uint64_t attached, unused[2];
} LinuxShmid;

typedef struct {
    LinuxIpcPerm perm;
    int64_t stime, rtime, ctime;
    uint64_t bytes, count, room;
    int32_t lspid, lrpid;
    uint64_t unused[2];
} LinuxMsqid;

_Static_assert(sizeof(LinuxIpcPerm) == 48 && sizeof(LinuxShmid) == 112 &&
    sizeof(LinuxMsqid) == 120, "Linux ipc layouts");

static void
semaphore_status(LinuxSemid *out, const struct semid_ds *in, int key)
{
    memset(out, 0, sizeof(*out));
    out->perm.key = key;
    out->perm.uid = in->sem_perm.uid, out->perm.gid = in->sem_perm.gid;
    out->perm.cuid = in->sem_perm.cuid, out->perm.cgid = in->sem_perm.cgid;
    out->perm.mode = in->sem_perm.mode & 0777, out->perm.seq = in->sem_perm._seq;
    out->otime = in->sem_otime, out->ctime = in->sem_ctime, out->nsems = in->sem_nsems;
}

static long
semaphore_control(int id, int number, int command, uintptr_t argument)
{
    // GETPID, GETVAL, GETALL, GETNCNT, GETZCNT, SETVAL and SETALL are 11 to 17
    static const int native[] = { GETPID, GETVAL, GETALL, GETNCNT, GETZCNT, SETVAL, SETALL };
    struct semid_ds status;
    union semun value;
    int result;

    // the flag for the 64-bit layout, the only one there is here
    command &= ~0x100;
    if (command == IPC_STAT || command == IPC_SET) {
        value.buf = &status;
        if (semctl(id, 0, IPC_STAT, value) < 0)
            return -linux_error(errno);
        if (command == IPC_STAT) {
            semaphore_status((LinuxSemid *)argument, &status, status.sem_perm._key);
            return 0;
        }
        const LinuxSemid *in = (const LinuxSemid *)argument;
        status.sem_perm.uid = in->perm.uid, status.sem_perm.gid = in->perm.gid;
        status.sem_perm.mode = (mode_t)(in->perm.mode & 0777);
        return semctl(id, 0, IPC_SET, value) < 0 ? -linux_error(errno) : 0;
    }
    if (command == IPC_RMID)
        return semctl(id, 0, IPC_RMID) < 0 ? -linux_error(errno) : 0;
    if (command < 11 || command > 17)
        return -22;
    if (command == 16)
        value.val = (int)argument;
    else
        value.array = (unsigned short *)argument;
    result = semctl(id, number, native[command - 11], value);
    return result < 0 ? -linux_error(errno) : result;
}

// Darwin keeps 2048 bytes in a queue and 40 messages in all, where Linux has 16384 bytes and no such count: a sender
// waits earlier, and a message over 2048 bytes is over the limit (EINVAL)
static long
message_control(int id, int command, uintptr_t argument)
{
    struct msqid_ds status;

    command &= ~0x100;
    if (command == 3) {
        // IPC_INFO: pool in KB, map, max, mnb, mni, ssz, tql and seg
        struct { int32_t pool, map, max, mnb, mni, ssz, tql; uint16_t seg; } limits = { 16, 2048, 2048, 2048, 40, 8, 40, 2048 };

        memcpy((void *)argument, &limits, sizeof(limits));
        return 39;
    }
    if (command == IPC_RMID)
        return msgctl(id, IPC_RMID, NULL) ? -linux_error(errno) : 0;
    if (command != IPC_STAT && command != IPC_SET)
        return -22;
    if (msgctl(id, IPC_STAT, &status))
        return -linux_error(errno);
    if (command == IPC_STAT) {
        LinuxMsqid out = {0};

        out.perm.key = status.msg_perm._key;
        out.perm.uid = status.msg_perm.uid, out.perm.gid = status.msg_perm.gid;
        out.perm.cuid = status.msg_perm.cuid, out.perm.cgid = status.msg_perm.cgid;
        out.perm.mode = status.msg_perm.mode & 0777, out.perm.seq = status.msg_perm._seq;
        out.stime = status.msg_stime, out.rtime = status.msg_rtime, out.ctime = status.msg_ctime;
        out.bytes = status.msg_cbytes, out.count = status.msg_qnum, out.room = status.msg_qbytes;
        out.lspid = status.msg_lspid, out.lrpid = status.msg_lrpid;
        *(LinuxMsqid *)argument = out;
        return 0;
    }
    const LinuxMsqid *in = (const LinuxMsqid *)argument;
    status.msg_perm.uid = in->perm.uid, status.msg_perm.gid = in->perm.gid;
    status.msg_perm.mode = (mode_t)(in->perm.mode & 0777);
    // room for more than Darwin has is what it has
    status.msg_qbytes = in->room > 2048 ? 2048 : (msglen_t)in->room;
    return msgctl(id, IPC_SET, &status) ? -linux_error(errno) : 0;
}

// whether the kernel was built without semaphores or message queues, as PureDarwin's for arm64 are. The call is a
// SIGSYS there, which would end a program that only wants to know
static int
not_built(int queues)
{
    static _Atomic int known[2];
    int state = atomic_load(&known[queues]), saved = errno, sig;

    if (!state) {
        struct msqid_ds ds;
        sigset_t set, old;

        sigemptyset(&set);
        sigaddset(&set, SIGSYS);
        pthread_sigmask(SIG_BLOCK, &set, &old);
        state = (queues ? msgctl(-1, IPC_STAT, &ds) : semctl(-1, 0, GETVAL)) < 0 && errno == ENOSYS ? 2 : 1;
        if (state == 2 && !sigpending(&set) && sigismember(&set, SIGSYS) == 1) {
            sigemptyset(&set);
            sigaddset(&set, SIGSYS);
            sigwait(&set, &sig);
        }
        pthread_sigmask(SIG_SETMASK, &old, NULL);
        atomic_store(&known[queues], state);
    }
    errno = saved;
    return state == 2;
}

long
sys_message(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    int id = (int)SYS_ARG0(r), flags;
    ssize_t got;

    if (not_built(1))
        return -38;
    if (nr == NR_msgget) {
        id = msgget((key_t)id, (int)SYS_ARG1(r) & (IPC_CREAT | IPC_EXCL | 0777));
        return id < 0 ? -linux_error(errno) : id;
    }
    if (nr == NR_msgctl)
        return message_control(id, (int)SYS_ARG1(r), SYS_ARG2(r));
    // a message starts with its type, a long on both, and IPC_NOWAIT and MSG_NOERROR have the same numbers
    if ((int64_t)SYS_ARG2(r) < 0)
        return -22;
    if (nr == NR_msgsnd)
        return msgsnd(id, (const void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r), (int)SYS_ARG3(r) & IPC_NOWAIT) ?
            -linux_error(errno) : 0;
    flags = (int)SYS_ARG4(r);
    // MSG_COPY is only for checkpoint kernels, MSG_EXCEPT has no Darwin counterpart
    if (flags & (040000 | 020000))
        return flags & 040000 ? -38 : -22;
    got = msgrcv(id, (void *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r), (long)SYS_ARG3(r), flags & (IPC_NOWAIT | MSG_NOERROR));
    return got < 0 ? -linux_error(errno) : got;
}

static uint64_t
now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static long
semaphore_operate(int id, const struct sembuf *guest, size_t count, const struct timespec *limit)
{
    struct sembuf ops[500];
    uint64_t end;

    // struct sembuf and its flags are the same on both, SEMOPM is 500 on Linux
    if (!count)
        return -22;
    if (count > sizeof(ops) / sizeof(ops[0]))
        return -7;
    memcpy(ops, guest, count * sizeof(ops[0]));
    if (!limit)
        return semop(id, ops, count) < 0 ? -linux_error(errno) : 0;
    if (limit->tv_sec < 0 || limit->tv_nsec < 0 || limit->tv_nsec >= 1000000000)
        return -22;
    // no wait with an end on Darwin: tried again and again, at longer and longer intervals up to 10 ms
    end = now_ns() + guest_ns(limit->tv_sec, limit->tv_nsec);
    for (long nap = 50000;; nap = nap < 5000000 ? nap * 2 : 10000000) {
        struct sembuf now[500];
        struct timespec pause = { 0, nap };
        uint64_t at;
        int waits = 0;

        memcpy(now, ops, count * sizeof(ops[0]));
        for (size_t i = 0; i < count; i++) {
            waits |= !(now[i].sem_flg & IPC_NOWAIT);
            now[i].sem_flg |= IPC_NOWAIT;
        }
        if (!semop(id, now, count))
            return 0;
        if (errno != EAGAIN || !waits || (at = now_ns()) >= end)
            return -linux_error(errno);
        if ((uint64_t)nap > end - at)
            pause.tv_nsec = (long)(end - at);
        if (nanosleep(&pause, NULL) && signals_pending())
            return -4;
    }
}

long
sys_semaphore(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);
    int id;

    if (not_built(0))
        return -38;
    if (nr == NR_semget) {
        id = semget((key_t)SYS_ARG0(r), (int)SYS_ARG1(r), (int)SYS_ARG2(r) & (0777 | IPC_CREAT | IPC_EXCL));
        return id < 0 ? -linux_error(errno) : id;
    }
    if (nr == NR_semctl)
        return semaphore_control((int)SYS_ARG0(r), (int)SYS_ARG1(r), (int)SYS_ARG2(r), (uintptr_t)SYS_ARG3(r));
    return semaphore_operate((int)SYS_ARG0(r), (const struct sembuf *)(uintptr_t)SYS_ARG1(r), (size_t)SYS_ARG2(r),
        nr == NR_semtimedop ? (const struct timespec *)(uintptr_t)SYS_ARG3(r) : NULL);
}

// A segment is a file ID in one directory for every user: a page of what is known about it, then the memory. A link
// named after the key leads to it. Every attachment holds the file open with a shared flock, which ends with the
// process: a removed segment whose lock can be had alone has no attachment left and goes. Who is attached is in a table
// after the head, one killed cannot take itself off it
#define HEAD 16384
#define HOLDERS_AT 8192
#define HOLDERS ((HEAD - HOLDERS_AT) / 8)
typedef struct {
    char magic[8];
    int32_t key, cpid, lpid;
    uint32_t cuid, cgid, removed;
    uint64_t size;
    int64_t atime, dtime, ctime;
    // of processes the table had no room for
    _Atomic int64_t attached;
} Head;
_Static_assert(sizeof(Head) <= HOLDERS_AT, "the table is after the head");

typedef struct Attachment {
    struct Attachment *next;
    uintptr_t address;
    size_t size;
    uint32_t id;
    int fd;
} Attachment;

static Attachment *attachments;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

static const char *
directory(void)
{
    static __thread char dir[64];

    return fds_shared_dir("elftrans-sysv", dir, sizeof(dir)) ? NULL : dir;
}

static int
file_name(char *out, size_t size, const char *kind, uint32_t id)
{
    const char *dir = directory();

    return dir && snprintf(out, size, "%s/%s%u", dir, kind, id) < (int)size ? 0 : -1;
}

// the segment's file and what its head says, -1 when it is no segment
static int
segment_open(uint32_t id, int flags, Head *head)
{
    char path[PATH_MAX];
    int fd;

    if (file_name(path, sizeof(path), "shm", id)) {
        errno = EACCES;
        return -1;
    }
    fd = open(path, flags | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        if (errno == ENOENT)
            errno = EINVAL;
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || pread(fd, head, sizeof(*head), 0) != (ssize_t)sizeof(*head) ||
        memcmp(head->magic, "PDSHM002", 8) || st.st_size < HEAD || head->size > (uint64_t)st.st_size - HEAD) {
        close(fd);
        errno = EINVAL;
        return -1;
    }
    return fd;
}

// away with a removed segment no one has any more
static void
segment_reap(uint32_t id)
{
    char path[PATH_MAX];
    Head head;
    int fd = segment_open(id, O_RDWR, &head);

    if (fd < 0)
        return;
    if (head.removed && !flock(fd, LOCK_EX | LOCK_NB) && !file_name(path, sizeof(path), "shm", id))
        unlink(path);
    close(fd);
}

static void
sweep(void)
{
    static time_t last;
    const char *dir = directory();
    struct dirent *item;
    DIR *d;

    if (time(NULL) == last || !dir || !(d = opendir(dir)))
        return;
    last = time(NULL);
    while ((item = readdir(d)))
        if (!strncmp(item->d_name, "shm", 3))
            segment_reap((uint32_t)strtoul(item->d_name + 3, NULL, 10));
    closedir(d);
}

static long
segment_get(int key, size_t size, int flags)
{
    char link[PATH_MAX], path[PATH_MAX], name[32];
    Head head;
    int fd;

    sweep();
    if (file_name(link, sizeof(link), "key", (uint32_t)key))
        return -13;
    for (unsigned tries = 0; tries < 100; tries++) {
        if (key != IPC_PRIVATE) {
            ssize_t n = readlink(link, name, sizeof(name) - 1);

            if (n > 3) {
                name[n] = 0;
                uint32_t id = (uint32_t)strtoul(name + 3, NULL, 10);
                fd = segment_open(id, O_RDONLY, &head);
                if (fd >= 0 && !head.removed) {
                    close(fd);
                    if ((flags & IPC_CREAT) && (flags & IPC_EXCL))
                        return -17;
                    return size > head.size ? -22 : (long)id;
                }
                if (fd >= 0)
                    close(fd);
                else if (errno == EACCES)
                    return -13;
                // the segment is gone and its key free
                unlink(link);
            }
            if (!(flags & IPC_CREAT))
                return -2;
        }
        if (!size || size > (size_t)INT64_MAX - HEAD)
            return -22;
        uint32_t id = arc4random_uniform(INT32_MAX - 1) + 1;
        if (file_name(path, sizeof(path), "shm", id))
            return -13;
        // locked from the start, a sweep must not find it half made
        fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_EXLOCK, 0600);
        if (fd < 0) {
            if (errno == EEXIST)
                continue;
            return -linux_error(errno);
        }
        memset(&head, 0, sizeof(head));
        memcpy(head.magic, "PDSHM002", 8);
        head.key = key, head.cpid = getpid(), head.cuid = geteuid(), head.cgid = getegid(), head.size = size;
        head.ctime = time(NULL);
        if (ftruncate(fd, (off_t)(HEAD + size)) || pwrite(fd, &head, sizeof(head), 0) != (ssize_t)sizeof(head) ||
            fchmod(fd, (mode_t)(flags & 0777))) {
            long error = -linux_error(errno);
            unlink(path);
            close(fd);
            return error;
        }
        close(fd);
        snprintf(name, sizeof(name), "shm%u", id);
        if (key != IPC_PRIVATE && symlink(name, link)) {
            // another process took the key meanwhile
            unlink(path);
            continue;
        }
        return id;
    }
    return -28;
}

// a process in the table: when it started (32 bits), its number (20) and how often it is attached (12). 0 when it is gone,
// or a zombie, which is status 5
static uint64_t
holder_of(pid_t pid)
{
    struct proc_bsdinfo info;

    if (proc_pidinfo(pid, PROC_PIDTBSDINFO, 0, &info, sizeof(info)) != (int)sizeof(info) || info.pbi_status == 5)
        return 0;
    return info.pbi_start_tvsec << 32 | (uint64_t)pid << 12;
}

// another user's process is not told of, it counts while there is one of its number
static int
holder_lives(uint64_t holder)
{
    pid_t pid = (pid_t)(holder >> 12 & 0xfffff);
    uint64_t now = holder_of(pid);

    return now ? now == (holder & ~0xfffull) : kill(pid, 0) && errno == EPERM;
}

// adds to how many are attached, and says who and when
static void
segment_count(int fd, int by)
{
    Head *head = mmap(NULL, HEAD, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    uint64_t me = holder_of(getpid());
    int counted = 0;

    if (head == MAP_FAILED)
        return;
    _Atomic uint64_t *holders = (_Atomic uint64_t *)((char *)head + HOLDERS_AT);
    // this process's own place, else a free one or one of a process that is gone
    for (int pass = 0; pass < (by > 0 ? 3 : 1) && me && !counted; pass++)
        for (unsigned i = 0; i < HOLDERS && !counted; i++) {
            uint64_t was = atomic_load(&holders[i]);

            while (!counted && (pass == 0 ? (was & ~0xfffull) == me && (by < 0 || (was & 0xfff) < 0xfff) :
                                pass == 1 ? !was : !holder_lives(was))) {
                uint64_t next = pass ? me + (uint64_t)by : was + (uint64_t)(int64_t)by;
                counted = atomic_compare_exchange_strong(&holders[i], &was, next & 0xfff ? next : 0);
            }
        }
    if (!counted)
        atomic_fetch_add(&head->attached, by);
    head->lpid = getpid();
    if (by > 0)
        head->atime = time(NULL);
    else
        head->dtime = time(NULL);
    munmap(head, HEAD);
}

static long
segment_attach(uint32_t id, uintptr_t address, int flags)
{
    // SHM_RDONLY, SHM_RND, SHM_REMAP and SHM_EXEC
    int readonly = flags & 010000, protection = PROT_READ | (readonly ? 0 : PROT_WRITE) | (flags & 0100000 ? PROT_EXEC : 0);
    Attachment *a;
    Head head;
    void *at;
    int fd;

    if (flags & 020000)
        address &= ~(uintptr_t)4095;
    if ((address & 4095) || (!address && (flags & 040000)))
        return -22;
    // writable when it may be, a read-only attachment is counted in the head too
    if ((fd = segment_open(id, O_RDWR, &head)) < 0 && readonly && errno == EACCES)
        fd = segment_open(id, O_RDONLY, &head);
    if (fd < 0)
        return -linux_error(errno);
    if (!(a = calloc(1, sizeof(*a)))) {
        close(fd);
        return -12;
    }
    if (flock(fd, LOCK_SH)) {
        free(a), close(fd);
        return -linux_error(errno);
    }
    if (address && !(flags & 040000)) {
        // an address of the guest's choice has to be free
        vm_address_t want = address;
        if (vm_allocate(mach_task_self(), &want, (vm_size_t)head.size, VM_FLAGS_FIXED) != KERN_SUCCESS) {
            free(a), close(fd);
            return -22;
        }
    }
    at = mmap((void *)address, head.size, protection, MAP_SHARED | (address ? MAP_FIXED : 0), fd, HEAD);
    if (at == MAP_FAILED) {
        long error = -linux_error(errno);
        free(a), close(fd);
        return error;
    }
    a->address = (uintptr_t)at, a->size = head.size, a->id = id, a->fd = fds_hide(fd);
    fcntl(a->fd, F_SETFD, FD_CLOEXEC);
    segment_count(a->fd, 1);
    pthread_mutex_lock(&lock);
    a->next = attachments, attachments = a;
    pthread_mutex_unlock(&lock);
    return (long)(uintptr_t)at;
}

// the last one of a removed segment takes it away. The lock belongs to the open file, which a fork shares, so only one
// asked for on a file opened anew tells whether anybody is left
static void
segment_leave(Attachment *a)
{
    segment_count(a->fd, -1);
    close(a->fd);
    segment_reap(a->id);
}

static long
segment_detach(uintptr_t address)
{
    Attachment *a = NULL;

    pthread_mutex_lock(&lock);
    for (Attachment **link = &attachments; *link; link = &(*link)->next)
        if ((*link)->address == address) {
            a = *link, *link = a->next;
            break;
        }
    pthread_mutex_unlock(&lock);
    if (!a)
        return -22;
    // a 32-bit guest's addresses stay reserved, nothing of the host's may land there
    if (elftrans_guest32)
        mmap((void *)address, a->size, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED | MAP_NORESERVE, -1, 0);
    else
        munmap((void *)address, a->size);
    segment_leave(a);
    free(a);
    return 0;
}

// the process ends or becomes another program, which has none of its attachments
void
sysv_end(void)
{
    pthread_mutex_lock(&lock);
    for (Attachment *a = attachments; a; a = a->next)
        segment_leave(a);
    attachments = NULL;
    pthread_mutex_unlock(&lock);
}

// exec: the next program has none of them, unless the exec fails. Their descriptors close by themselves
void
sysv_exec(int leaving)
{
    pthread_mutex_lock(&lock);
    for (Attachment *a = attachments; a; a = a->next)
        segment_count(a->fd, leaving ? -1 : 1);
    pthread_mutex_unlock(&lock);
}

static long
segment_control(uint32_t id, int command, LinuxShmid *guest)
{
    struct stat st;
    Head head;
    int fd;

    command &= ~0x100;
    if (command != IPC_STAT && command != IPC_SET && command != IPC_RMID)
        return -22;
    fd = segment_open(id, command == IPC_STAT ? O_RDONLY : O_RDWR, &head);
    // what it does not let its owner write is still the owner's to change
    if (fd < 0 && errno == EACCES && command != IPC_STAT)
        return -1;
    if (fd < 0)
        return -linux_error(errno);
    if (fstat(fd, &st)) {
        close(fd);
        return -22;
    }
    if (command != IPC_STAT && geteuid() && geteuid() != st.st_uid && geteuid() != head.cuid) {
        close(fd);
        return -1;
    }
    if (command == IPC_STAT) {
        LinuxShmid out = {0};
        // nobody has it when its lock can be had alone
        int none = !flock(fd, LOCK_EX | LOCK_NB);
        uint64_t holders[HOLDERS] = {0};
        int64_t attached = head.attached;

        pread(fd, holders, sizeof(holders), HOLDERS_AT);
        for (unsigned i = 0; i < HOLDERS; i++)
            if (holders[i] && holder_lives(holders[i]))
                attached += holders[i] & 0xfff;

        out.perm.key = head.key, out.perm.uid = st.st_uid, out.perm.gid = st.st_gid;
        out.perm.cuid = head.cuid, out.perm.cgid = head.cgid;
        out.perm.mode = (st.st_mode & 0777) | (head.removed ? 01000 : 0);
        out.size = head.size, out.atime = head.atime, out.dtime = head.dtime, out.ctime = head.ctime;
        out.cpid = head.cpid, out.lpid = head.lpid;
        out.attached = none ? 0 : attached > 0 ? (uint64_t)attached : 1;
        close(fd);
        *guest = out;
        return 0;
    }
    if (command == IPC_SET) {
        LinuxShmid in;
        close(fd);
        in = *guest;
        if ((fd = segment_open(id, O_RDWR, &head)) < 0)
            return -linux_error(errno);
        long result = fchmod(fd, (mode_t)(in.perm.mode & 0777)) ||
            ((in.perm.uid != st.st_uid || in.perm.gid != st.st_gid) && fchown(fd, in.perm.uid, in.perm.gid)) ?
            -linux_error(errno) : 0;
        close(fd);
        return result;
    }
    // removed: its key is free at once, its memory with the last attachment
    if (head.key != IPC_PRIVATE && !head.removed) {
        char link[PATH_MAX];
        if (!file_name(link, sizeof(link), "key", (uint32_t)head.key))
            unlink(link);
    }
    head.removed = 1;
    pwrite(fd, &head.removed, sizeof(head.removed), offsetof(Head, removed));
    close(fd);
    segment_reap(id);
    return 0;
}

long
sys_segment(GuestRegs *r)
{
    long nr = (long)SYS_NR(r);

    if (nr == NR_shmget)
        return segment_get((int)SYS_ARG0(r), (size_t)SYS_ARG1(r), (int)SYS_ARG2(r));
    if (nr == NR_shmat)
        return segment_attach((uint32_t)SYS_ARG0(r), (uintptr_t)SYS_ARG1(r), (int)SYS_ARG2(r));
    if (nr == NR_shmdt)
        return segment_detach((uintptr_t)SYS_ARG0(r));
    return segment_control((uint32_t)SYS_ARG0(r), (int)SYS_ARG1(r), (LinuxShmid *)(uintptr_t)SYS_ARG2(r));
}

// a child has its parent's attachments, with the same open files
void
sysv_fork_child(void)
{
    pthread_mutex_init(&lock, NULL);
    for (Attachment *a = attachments; a; a = a->next)
        segment_count(a->fd, 1);
}
