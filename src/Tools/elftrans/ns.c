// ns.c - user and mount namespaces: a process's own table of mounts, own root and own ids
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Darwin has neither, so a process that asks for them gets a table here and every path it names is looked up in that
// before a syscall sees it. The rest of elftrans goes on using the host's paths. The table of a namespace is a file that
// each of its processes reads again when another changed it, the root and the ids are a process's own: a fork copies
// them, an exec hands them on (ns_exec_state). This is for programs that set up a container. It keeps nobody in, as it is
// the program's own process that applies it.
// Pid, ipc and cgroup namespaces are accepted and shared with everybody, a network namespace is refused.
//
// Two kinds of path: "at" paths count from the root of the mount tree, a guest's from its own root, which chroot moves.

#define _DARWIN_C_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <limits.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdatomic.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
#include "elftrans.h"
#include "linux_nr.h"

#ifdef ELFTRANS_GUEST_ARM64
enum { L_DIRECTORY = 0x4000, L_NOFOLLOW = 0x8000 };
#else
enum { L_DIRECTORY = 0x10000, L_NOFOLLOW = 0x20000 };
#endif
enum { L_CREAT = 0x40, L_EXCL = 0x80, L_TRUNC = 0x200, L_PATH = 0x200000 };
enum { NEW_NS = 0x20000, NEW_CGROUP = 0x2000000, NEW_UTS = 0x4000000, NEW_IPC = 0x8000000, NEW_USER = 0x10000000,
    NEW_PID = 0x20000000, NEW_NET = 0x40000000 };
#define NEW_KNOWN (NEW_NS | NEW_CGROUP | NEW_UTS | NEW_IPC | NEW_USER | NEW_PID)
enum { M_RDONLY = 1, M_NOSUID = 2, M_NODEV = 4, M_NOEXEC = 8, M_REMOUNT = 32, M_BIND = 0x1000, M_MOVE = 0x2000,
    M_REC = 0x4000, M_SHARING = 0x1e0000 };

typedef struct {
    // parent is the id of the mount this one is on, 0 for the tree's root
    int id, parent, flags;
    // elftrans's own /proc and /sys: host is the name procfs.c knows a file by, there is no such file
    int made;
    char *at, *host, *type, *source;
} Mount;

typedef struct {
    int set, count;
    struct { uint32_t in, host, n; } range[16];
} IdMap;

static struct {
    // paths go through the table, the table is a namespace of its own and not only a chroot's
    int active, own;
    // pivot_root(".", ".") leaves the old root over the new one until it is unmounted
    int old_root;
    // the working directory is outside of the tree
    int lost;
    int count, room, next_id, top;
    Mount *mounts;
    char root[PATH_MAX], cwd[PATH_MAX], exe[PATH_MAX];
    // the namespace's directory: the table, the tmpfs mounts, and a lock held for as long as one of its processes lives.
    // The locks are also those of the namespaces it was copied from, whose tmpfs mounts it may still have
    char dir[64];
    int locks[16], lock_count, dirs;
    // how often the table was changed, and by pivot_root: in all, and what this process has seen
    _Atomic unsigned *changes;
    unsigned seen, pivots;
    char hostname[65];
    int user, deny_groups;
    IdMap uid, gid, outer_uid, outer_gid;
    uint32_t caps[2];
    unsigned kinds[7];
    // the pid namespace's first process, which is 1 in there, 0 outside of one. The other processes keep their numbers
    pid_t init;
    // after unshare the next child is that: 1 until there is one, then its pid, which the children after it are given
    pid_t next_init;
} ns = { .next_id = 1, .kinds = { 4026531835u, 4026531839u, 4026531840u, 4026531992u, 4026531836u,
    4026531837u, 4026531838u } };

static const char *const kind_names[7] = { "cgroup", "ipc", "mnt", "net", "pid", "user", "uts" };
static const int kind_flags[7] = { NEW_CGROUP, NEW_IPC, NEW_NS, NEW_NET, NEW_PID, NEW_USER, NEW_UTS };

static pthread_mutex_t ns_mutex = PTHREAD_MUTEX_INITIALIZER;

int
ns_active(void)
{
    return ns.active;
}

static void read_table(void);

// the table as it is now, for as long as the lock is held
static void
table_lock(void)
{
    pthread_mutex_lock(&ns_mutex);
    if (ns.changes && atomic_load(ns.changes) != ns.seen)
        read_table();
}

void ns_fork_prepare(void) { pthread_mutex_lock(&ns_mutex); }
void ns_fork_done(void) { pthread_mutex_unlock(&ns_mutex); }

// the host's directory for elftrans's own files, whatever TMPDIR the guest gives a program it starts
const char *
elftrans_tmp(void)
{
    const char *tmp = getenv("ELFTRANS_TMPDIR");

    if (!tmp || !*tmp)
        tmp = getenv("TMPDIR");
    return tmp && *tmp ? tmp : "/tmp";
}

// paths

static int
under(const char *path, const char *dir)
{
    size_t n = strlen(dir);

    return !strcmp(dir, "/") || (!strncmp(path, dir, n) && (!path[n] || path[n] == '/'));
}

// what is left of path below dir, "" or "/..."
static const char *
below(const char *path, const char *dir)
{
    const char *rest = strcmp(dir, "/") ? path + strlen(dir) : path;

    return strcmp(rest, "/") ? rest : "";
}

static int
join(char *out, const char *dir, const char *rest)
{
    if (!strcmp(dir, "/"))
        dir = "";
    if (snprintf(out, PATH_MAX, "%s%s", dir, rest) >= PATH_MAX)
        return -1;
    if (!*out)
        strcpy(out, "/");
    return 0;
}

static Mount *
mount_by_id(int id)
{
    for (int i = 0; i < ns.count; i++)
        if (ns.mounts[i].id == id)
            return &ns.mounts[i];
    return NULL;
}

// the mount a path ends in, walking down from the top: the first one met on the way hides what is under it
static Mount *
mount_of(const char *at)
{
    Mount *now = mount_by_id(ns.top);

    for (;;) {
        Mount *next = NULL;
        size_t shortest = 0;

        for (int i = 0; i < ns.count; i++) {
            Mount *m = &ns.mounts[i];
            size_t n = strlen(m->at);

            if (m->parent == now->id && under(at, m->at) && (!next || n < shortest))
                next = m, shortest = n;
        }
        if (!next)
            return now;
        now = next;
    }
}

static int
host_of(const char *at, char *host, int *made)
{
    const Mount *m = mount_of(at);

    *made = m->made;
    return join(host, m->host, below(at, m->at));
}

// F_GETPATH's names count from the machine's root, those of a process in a real chroot from there
static const char *
own_name(const char *path)
{
    static char root[PATH_MAX];
    static int known;

    if (!known) {
        int fd = open("/", O_RDONLY | O_CLOEXEC);

        if (fd < 0 || fcntl(fd, F_GETPATH, root) < 0)
            strcpy(root, "/");
        if (fd >= 0)
            close(fd);
        known = 1;
    }
    if (!strcmp(root, "/") || !under(path, root))
        return path;
    path = below(path, root);
    return *path ? path : "/";
}

// where in the tree a host file shows: in the mount it was opened by when that is known, else the one that reaches it
// most directly, and of two such the one it can be written in
static int
at_of(const char *host, int made, int by, char *at)
{
    size_t best = 0;
    int found = 0, writable = 0;
    char try[PATH_MAX];

    for (int i = 0; i < ns.count; i++) {
        const Mount *m = &ns.mounts[i];
        size_t n = strlen(m->host);

        if (m->made != made || !under(host, m->host) || (found && m->id != by && (n < best || (n == best && writable &&
                (m->flags & M_RDONLY)))) ||
            join(try, m->at, below(host, m->host)) || mount_of(try) != m || !under(try, ns.root))
            continue;
        strcpy(at, try);
        best = n, found = 1, writable = !(m->flags & M_RDONLY);
        if (m->id == by)
            break;
    }
    return found;
}

static const char *
shown(const char *at)
{
    if (!under(at, ns.root))
        return at;
    at = below(at, ns.root);
    return *at ? at : "/";
}

// O_PATH descriptors of what cannot be opened on Darwin, a socket or a terminal that is not there: /dev/null stands in
#define NAMED 4096
static char *named[NAMED];
// the mount that a file was opened by, for one that shows in several
#define OPENED 65536
static int opened_by[OPENED];
static __thread int last_mount;
// the name that a file with several was opened by, F_GETPATH may give another one
static char *linked[NAMED];

void
ns_opened(int fd, const char *host)
{
    struct stat st;

    if (ns.active && fd >= 0 && fd < OPENED)
        opened_by[fd] = last_mount;
    last_mount = 0;
    if (!ns.active || fd < 0 || fd >= NAMED || *host != '/' || fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_nlink < 2)
        return;
    pthread_mutex_lock(&ns_mutex);
    free(linked[fd]);
    linked[fd] = strdup(host);
    pthread_mutex_unlock(&ns_mutex);
}

// that name, as long as it is still the file's
static int
linked_name(int fd, char *host)
{
    struct stat a, b;

    if (fd < 0 || fd >= NAMED || !linked[fd] || lstat(linked[fd], &a) || fstat(fd, &b) || a.st_ino != b.st_ino ||
        a.st_dev != b.st_dev)
        return 0;
    strcpy(host, linked[fd]);
    return 1;
}

void
ns_forget_fd(int fd)
{
    if (fd < 0)
        return;
    if (fd < OPENED)
        opened_by[fd] = 0;
    if (fd < NAMED && (named[fd] || linked[fd])) {
        pthread_mutex_lock(&ns_mutex);
        free(named[fd]), free(linked[fd]);
        named[fd] = linked[fd] = NULL;
        pthread_mutex_unlock(&ns_mutex);
    }
    ns_map_forget(fd);
}

void
ns_dup_fd(int fd, int newfd)
{
    if (fd >= 0 && fd < OPENED && newfd >= 0 && newfd < OPENED)
        opened_by[newfd] = opened_by[fd];
    if (fd < 0 || fd >= NAMED || newfd < 0 || newfd >= NAMED || (!named[fd] && !linked[fd]))
        return;
    pthread_mutex_lock(&ns_mutex);
    if (named[fd] && !named[newfd])
        named[newfd] = strdup(named[fd]);
    if (linked[fd] && !linked[newfd])
        linked[newfd] = strdup(linked[fd]);
    pthread_mutex_unlock(&ns_mutex);
}

// fcntl(F_GETPATH), of a stand-in what it stands for
int
ns_fd_path(int fd, char *out)
{
    if (fd >= 0 && fd < NAMED && named[fd]) {
        strlcpy(out, named[fd], PATH_MAX);
        return 0;
    }
    return fcntl(fd, F_GETPATH, out);
}

// 1 when fd is a stand-in and *st what it stands for
int
ns_fd_stat(int fd, struct stat *st, int *rc)
{
    if (fd < 0 || fd >= NAMED || !named[fd])
        return 0;
    *rc = lstat(named[fd], st);
    return 1;
}

int
ns_open_named(const char *host, int linux_flags)
{
    struct stat st;
    int fd;

    if (!ns.active || !(linux_flags & L_PATH) || lstat(host, &st) || S_ISREG(st.st_mode) || S_ISDIR(st.st_mode) ||
        S_ISLNK(st.st_mode))
        return -1;
    if ((fd = open("/dev/null", O_RDONLY | (linux_flags & 0x80000 ? O_CLOEXEC : 0))) < 0)
        return -1;
    if (fd >= NAMED) {
        close(fd);
        return -1;
    }
    pthread_mutex_lock(&ns_mutex);
    free(named[fd]);
    named[fd] = strdup(host);
    pthread_mutex_unlock(&ns_mutex);
    return fd;
}

// the host's name of what a descriptor has open, *made for a directory of elftrans's own /proc
static int
host_of_fd(int fd, char *host, int *made)
{
    char path[PATH_MAX];

    *made = procfs_dir_name(fd, host);
    if (*made || linked_name(fd, host))
        return 1;
    if (ns_fd_path(fd, path) < 0)
        return 0;
    strcpy(host, own_name(path));
    return 1;
}

// the same for a name below it, out has room for PATH_MAX
int
ns_below_fd(int fd, const char *rest, char *out)
{
    char host[PATH_MAX];
    int made;

    return host_of_fd(fd, host, &made) && !join(out, host, rest);
}

static int
at_of_fd(int fd, char *at)
{
    char host[PATH_MAX];
    int made;

    return host_of_fd(fd, host, &made) && at_of(host, made, fd < OPENED ? opened_by[fd] : 0, at);
}

// the links of /proc/self that lead to a file and not to a name: 1 with *fd the descriptor, or -1 and the place in at,
// 0 for anything else, -2 when it leads nowhere
static int
magic(const char *host, char *at, int *fd)
{
    char self[32], *end;
    const char *rest;

    *fd = -1;
    snprintf(self, sizeof(self), "/proc/%d", ns_pid(getpid()));
    if (under(host, "/proc/self"))
        rest = host + 10;
    else if (under(host, "/proc/thread-self"))
        rest = host + 17;
    else if (under(host, self))
        rest = host + strlen(self);
    else
        return 0;
    if (!strcmp(rest, "/root"))
        return strcpy(at, ns.root), 1;
    if (!strcmp(rest, "/cwd"))
        return ns.lost ? -2 : (strcpy(at, ns.cwd), 1);
    if (strncmp(rest, "/fd/", 4) || rest[4] < '0' || rest[4] > '9')
        return 0;
    long n = strtol(rest + 4, &end, 10);
    if (*end || n > INT_MAX)
        return 0;
    *fd = (int)n;
    return at_of_fd(*fd, at) ? 1 : -2;
}

// how a path is walked: the last name's link is not followed, /proc/self/fd/N as the last one is, and openat2's limits
enum { W_NOFOLLOW = 1, W_FD = 2, W_NOLINKS = 4, W_NOMAGIC = 8, W_BENEATH = 16 };

// path from base, no higher than root, as an at path. The last name need not exist
static long
walk(const char *base, const char *root, const char *path, int how, char *at)
{
    char rest[2 * PATH_MAX], link[PATH_MAX], next[PATH_MAX], host[PATH_MAX], name[NAME_MAX + 2];
    int links = 0, made, fd;
    char *p = rest;

    if (strlen(path) >= PATH_MAX)
        return -36;
    if (*path == '/' && (how & W_BENEATH))
        return -18;
    strcpy(at, *path == '/' ? root : base);
    strcpy(rest, path);
    for (;;) {
        size_t n;
        ssize_t got;
        int last, directory;

        while (*p == '/')
            p++;
        if (!*p)
            return 0;
        n = strcspn(p, "/");
        if (n > NAME_MAX)
            return -36;
        name[0] = '/';
        memcpy(name + 1, p, n);
        name[n + 1] = 0;
        p += n;
        directory = *p == '/';
        while (*p == '/')
            p++;
        last = !*p;
        if (!strcmp(name, "/."))
            continue;
        if (!strcmp(name, "/..")) {
            if (strcmp(at, root)) {
                char *slash = strrchr(at, '/');
                slash[slash == at] = 0;
            } else if (how & W_BENEATH) {
                return -18;
            }
            continue;
        }
        if (join(next, at, name) || host_of(next, host, &made))
            return -36;
        if (made) {
            int found = last && (how & W_NOFOLLOW) ? 0 : magic(host, link, &fd);

            if (found && !(last && fd >= 0 && !(how & W_FD))) {
                if (how & (W_NOMAGIC | W_NOLINKS))
                    return -40;
                if (how & W_BENEATH)
                    return -18;
                if (found < 0)
                    return -2;
                if (++links > 40)
                    return -40;
                strcpy(at, link);
                continue;
            }
            strcpy(at, next);
            continue;
        }
        got = readlink(host, link, sizeof(link) - 1);
        if (got < 0) {
            if (!last && errno != EINVAL)
                return -linux_error(errno);
            if (last && errno == ENOTDIR)
                return -20;
            strcpy(at, next);
            continue;
        }
        if (last && !directory && (how & W_NOFOLLOW)) {
            strcpy(at, next);
            continue;
        }
        if ((how & W_NOLINKS) || ++links > 40)
            return -40;
        link[got] = 0;
        if (!got)
            return -2;
        if (*link == '/') {
            if (how & W_BENEATH)
                return -18;
            strcpy(at, root);
        }
        size_t left = strlen(p);
        if ((size_t)got + 1 + left >= PATH_MAX)
            return -36;
        memmove(rest + got + (left || directory), p, left + 1);
        if (left || directory)
            rest[got] = '/';
        memcpy(rest, link, (size_t)got);
        p = rest;
    }
}

// the same for a path with no link in it, which is nearly every one: one call tells
static int
walk_plain(const char *base, const char *path, int how, char *at, char *host)
{
    struct stat st;
    int made;
    size_t n;

    strcpy(at, *path == '/' ? ns.root : base);
    n = strcmp(at, "/") ? strlen(at) : 0;
    if (strlen(path) + n + 2 >= PATH_MAX)
        return 0;
    for (const char *p = path; *p;) {
        size_t length;

        while (*p == '/')
            p++;
        length = strcspn(p, "/");
        if (!length || (length == 1 && *p == '.')) {
            p += length;
            continue;
        }
        if (length == 2 && p[0] == '.' && p[1] == '.')
            return 0;
        at[n++] = '/';
        memcpy(at + n, p, length);
        n += length, p += length;
        at[n] = 0;
    }
    if (host_of(at, host, &made) || made)
        return 0;
    if (!fstatat(AT_FDCWD, host, &st, AT_SYMLINK_NOFOLLOW_ANY))
        return !S_ISLNK(st.st_mode) || ((how & W_NOFOLLOW) && path[strlen(path) - 1] != '/');
    return errno == ENOENT;
}

// one of Linux's devices that Darwin has not: reads are the same, a write is not refused as it should be
static void
host_device(char *host)
{
    char pts[PATH_MAX];

    if (!strcmp(host, "/dev/full") && access(host, F_OK))
        strcpy(host, "/dev/zero");
    else if (!strcmp(host, "/dev/pts/ptmx"))
        strcpy(host, "/dev/ptmx");
    else if (!strncmp(host, "/dev/pts/", 9) && tty_host_path(host, pts) == pts)
        strcpy(host, pts);
}

// 1 with the host's name of a guest's path in out, 0 when it is to be left as it is, else an error
static long
look_up(int dirfd, const char *path, int how, char *out, char *at)
{
    char base[PATH_MAX];
    int made;
    long error;
    size_t n = strlen(path);

    if (n >= PATH_MAX)
        return -36;
    if (!n)
        return 0;
    if (*path != '/' && dirfd != AT_FDCWD && dirfd != -100) {
        // elftrans's own directories are looked up by name (procfs_at)
        if (procfs_dir_name(dirfd, base) || !at_of_fd(dirfd, base))
            return 0;
    } else if (*path != '/' && ns.lost) {
        return 0;
    } else {
        strcpy(base, ns.cwd);
    }
    if (!walk_plain(base, path, how, at, out)) {
        if ((error = walk(base, ns.root, path, how, at)))
            return error;
        if (host_of(at, out, &made))
            return -36;
        if (made)
            return 1;
    }
    host_device(out);
    // a name with a slash after it has to be a directory
    n = strlen(out);
    if (path[strlen(path) - 1] == '/' && out[n - 1] != '/' && n + 1 < PATH_MAX)
        strcpy(out + n, "/");
    return 1;
}

// for the calls that take their path themselves. A guest pointer is read before the lock is held
long
ns_path(int dirfd, const char *path, int nofollow, char *out)
{
    char copy[PATH_MAX], at[PATH_MAX];
    long result;

    if (!ns.active || !path)
        return 0;
    if (strlcpy(copy, path, sizeof(copy)) >= sizeof(copy))
        return -36;
    table_lock();
    result = look_up(dirfd, copy, nofollow ? W_NOFOLLOW : 0, out, at);
    pthread_mutex_unlock(&ns_mutex);
    return result;
}

// the guest's name of a host file, in place. One it cannot reach keeps the host's, as Linux shows such a path too
void
ns_guest_name(char *path, size_t size)
{
    char at[PATH_MAX];

    if (!ns.active || *path != '/')
        return;
    table_lock();
    if (at_of(own_name(path), 0, 0, at))
        strlcpy(path, shown(at), size);
    pthread_mutex_unlock(&ns_mutex);
}

// the guest's name of an open file, 0 when it cannot reach it
int
ns_fd_name(int fd, char *out, size_t size)
{
    char at[PATH_MAX];
    int found;

    if (!ns.active)
        return procfs_dir_name(fd, at) && strlcpy(out, at, size) < size;
    table_lock();
    if ((found = at_of_fd(fd, at)))
        strlcpy(out, shown(at), size);
    pthread_mutex_unlock(&ns_mutex);
    return found;
}

// the path as the program an exec starts is to see it
void
ns_name_at(int dirfd, const char *path, char *out, size_t size)
{
    char at[PATH_MAX];

    table_lock();
    if (at_of_fd(dirfd, at))
        snprintf(out, size, "%s/%s", strcmp(shown(at), "/") ? shown(at) : "", path);
    else
        strlcpy(out, path, size);
    pthread_mutex_unlock(&ns_mutex);
}

// the host's file behind /proc/self/fd/N, 0 for another path
int
ns_fd_link(const char *path, char *out)
{
    char at[PATH_MAX];
    int fd, made;

    if (!ns.active)
        return 0;
    table_lock();
    magic(path, at, &fd);
    int found = fd >= 0 && host_of_fd(fd, out, &made) && !made;
    pthread_mutex_unlock(&ns_mutex);
    return found;
}

long
ns_getcwd(char *out, size_t size)
{
    char cwd[PATH_MAX];

    table_lock();
    strcpy(cwd, ns.lost ? "(unreachable)/" : shown(ns.cwd));
    pthread_mutex_unlock(&ns_mutex);
    if (strlen(cwd) >= size)
        return -34;
    strcpy(out, cwd);
    return (long)strlen(cwd) + 1;
}

long
ns_chdir(int fd, const char *path)
{
    char copy[PATH_MAX], at[PATH_MAX], host[PATH_MAX];
    int made = 0, found = 1;
    struct stat st;
    long result = 0;

    if (path && strlcpy(copy, path, sizeof(copy)) >= sizeof(copy))
        return -36;
    if (!path && fcntl(fd, F_GETFD) < 0)
        return -9;
    table_lock();
    if (path) {
        result = !*copy ? -2 : ns.lost && *copy != '/' ? -2 : walk(ns.cwd, ns.root, copy, W_FD, at);
        if (!result && host_of(at, host, &made))
            result = -36;
    } else {
        found = at_of_fd(fd, at);
        if (found && host_of(at, host, &made))
            result = -36;
    }
    if (!result && made) {
        // no directory of the host's: its name is all that a lookup needs
        long stat_result = -2;

        procfs_stat(host, 1, &st, &stat_result);
        result = stat_result ? stat_result : S_ISDIR(st.st_mode) ? 0 : -20;
    } else if (!result && (path ? chdir(host) : fchdir(fd))) {
        result = -linux_error(errno);
    }
    if (!result) {
        ns.lost = !found;
        if (found)
            strcpy(ns.cwd, at);
    }
    if (!result)
        ns_fs_changed();
    pthread_mutex_unlock(&ns_mutex);
    return result;
}

// read-only mounts

static int
read_only(const char *at)
{
    return mount_of(at)->flags & M_RDONLY;
}

// an open that would change a read-only mount. Devices and pipes in one can be written
static int
open_refused(const char *at, const char *host, uint64_t flags)
{
    struct stat st;

    if (!read_only(at) || !((flags & 3) || (flags & (L_CREAT | L_TRUNC))) || (flags & L_PATH))
        return 0;
    if (lstat(host, &st))
        return errno == ENOENT && (flags & L_CREAT);
    return (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)) && ((flags & 3) || (flags & L_TRUNC));
}

enum { P_READ, P_MAKE, P_CHANGE, P_OPEN, P_ACCESS };

// the paths of a call replaced by the host's. Which of them have their last link followed is each call's own rule
long
ns_rewrite(GuestRegs *r, long nr, unsigned which, char (*buffers)[PATH_MAX])
{
    uint64_t *slots[4] = { &SYS_ARG0(r), &SYS_ARG1(r), &SYS_ARG2(r), &SYS_ARG3(r) };
    uint64_t open = 0;
    int nofollow = 0, kind = P_READ, first = 0;

    switch (nr) {
    // these take care of their paths themselves
    case NR_chdir: case NR_openat2:
        return 0;
#ifndef ELFTRANS_GUEST_ARM64
    case NR_open: kind = P_OPEN, open = SYS_ARG1(r); break;
    case NR_creat: kind = P_OPEN, open = 0x241; break;
    case NR_lstat: case NR_readlink: nofollow = 1; break;
    case NR_mkdir: case NR_mknod: kind = P_MAKE, nofollow = 1; break;
    case NR_rmdir: case NR_unlink: case NR_lchown: case NR_rename: kind = P_CHANGE, nofollow = 1; break;
    case NR_link: case NR_symlink: kind = P_MAKE, nofollow = 1; break;
    case NR_chmod: case NR_chown: case NR_utime: case NR_utimes: case NR_futimesat: kind = P_CHANGE; break;
    case NR_access: kind = P_ACCESS, open = SYS_ARG1(r); break;
#endif
    case NR_openat: kind = P_OPEN, open = SYS_ARG2(r); break;
    case NR_readlinkat: case NR_lgetxattr: case NR_llistxattr: nofollow = 1; break;
    case NR_mkdirat: case NR_mknodat: case NR_symlinkat: kind = P_MAKE, nofollow = 1; break;
    case NR_linkat: kind = P_MAKE, nofollow = 1; break;
    case NR_unlinkat: case NR_renameat: case NR_renameat2: case NR_lsetxattr: case NR_lremovexattr:
        kind = P_CHANGE, nofollow = 1; break;
    case NR_truncate: case NR_setxattr: case NR_removexattr: case NR_fchmodat: kind = P_CHANGE; break;
    case NR_fchmodat2: case NR_utimensat: kind = P_CHANGE, nofollow = (SYS_ARG3(r) & 0x100) != 0; break;
    case NR_fchownat: kind = P_CHANGE, nofollow = (SYS_ARG4(r) & 0x100) != 0; break;
    case NR_faccessat: kind = P_ACCESS, open = SYS_ARG2(r); break;
    case NR_faccessat2: kind = P_ACCESS, open = SYS_ARG2(r), nofollow = (SYS_ARG3(r) & 0x100) != 0; break;
    case NR_newfstatat: nofollow = (SYS_ARG3(r) & 0x100) != 0; break;
    case NR_statx: nofollow = (SYS_ARG2(r) & 0x100) != 0; break;
    case NR_inotify_add_watch: nofollow = (SYS_ARG2(r) & 0x2000000) != 0; break;
    default: break;
    }
    if (kind == P_OPEN)
        nofollow = (open & L_NOFOLLOW) || (open & (L_CREAT | L_EXCL)) == (L_CREAT | L_EXCL);
    // symlink's first path is the link's text
#ifndef ELFTRANS_GUEST_ARM64
    if (nr == NR_symlink)
        which = 2;
#endif
    int denied = 0;
    for (int i = 0, used = 0; i < 4; i++) {
        char copy[PATH_MAX], at[PATH_MAX];
        const char *guest = (const char *)(uintptr_t)*slots[i];
        int follow_old = nr == NR_linkat && i == 1 && (SYS_ARG4(r) & 0x400), refused = 0;
        struct stat st;
        long found;

        if (!(which & (1u << i)) || !guest || used == 2)
            continue;
        if (strlcpy(copy, guest, sizeof(copy)) >= sizeof(copy))
            return -36;
        table_lock();
        found = look_up(i && !(which & (1u << (i - 1))) ? (int)*slots[i - 1] : AT_FDCWD, copy,
            nofollow && !follow_old ? W_NOFOLLOW : 0, buffers[used], at);
        last_mount = found == 1 ? mount_of(at)->id : 0;
        // a rename or a link stays in one mount
        if (found == 1 && first && first != last_mount)
            found = -18;
        first = last_mount;
        if (found == 1 && kind != P_READ && read_only(at)) {
            int there = !lstat(buffers[used], &st);

            refused = kind == P_OPEN ? open_refused(at, buffers[used], open) :
                kind == P_ACCESS ? there && (open & 2) && (S_ISREG(st.st_mode) || S_ISDIR(st.st_mode)) :
                // the second path of a rename or a link is made
                kind == P_MAKE || (used && nr != NR_symlinkat) ? !there : there;
        }
        pthread_mutex_unlock(&ns_mutex);
        if (found < 0)
            return found;
        if (found)
            *slots[i] = (uintptr_t)buffers[used++];
        denied |= refused;
    }
    return denied ? -30 : 0;
}

// openat2: 1 with the host's path, whose last name is no link any more, for a plain open
long
ns_openat2(int dirfd, const char *path, uint64_t flags, uint64_t resolve, char *out)
{
    char copy[PATH_MAX], at[PATH_MAX], base[PATH_MAX];
    int how = 0, made, scoped = (resolve & (8 | 16)) != 0;
    long result;

    if (!ns.active)
        return 0;
    if (strlcpy(copy, path, sizeof(copy)) >= sizeof(copy))
        return -36;
    if (!*copy)
        return -2;
    if ((flags & L_NOFOLLOW) || (flags & (L_CREAT | L_EXCL)) == (L_CREAT | L_EXCL))
        how |= W_NOFOLLOW;
    how |= (resolve & 4 ? W_NOLINKS : 0) | (resolve & 2 ? W_NOMAGIC : 0) | (resolve & 8 ? W_BENEATH : 0);
    table_lock();
    strcpy(base, ns.cwd);
    if (dirfd != AT_FDCWD && (*copy != '/' || scoped) && (procfs_dir_name(dirfd, at) || !at_of_fd(dirfd, base)))
        result = 0;
    else if (dirfd == AT_FDCWD && ns.lost && (*copy != '/' || scoped))
        result = 0;
    else if (!(result = walk(base, scoped ? base : ns.root, copy, how, at)))
        result = host_of(at, out, &made) ? -36 : (resolve & 1) && mount_of(at) != mount_of(base) ? -18 :
            !made && open_refused(at, out, flags) ? -30 : 1;
    if (result == 1 && !made)
        host_device(out);
    last_mount = result == 1 ? mount_of(at)->id : 0;
    pthread_mutex_unlock(&ns_mutex);
    return result;
}

// the table

static Mount *
add_mount(int parent, const char *at, const char *host, int made, int flags, const char *type, const char *source)
{
    if (ns.count == ns.room) {
        int room = ns.room ? 2 * ns.room : 32;
        Mount *more = realloc(ns.mounts, (size_t)room * sizeof(*more));

        if (!more)
            return NULL;
        ns.mounts = more, ns.room = room;
    }
    Mount m = { .id = ns.next_id, .parent = parent, .flags = flags, .made = made, .at = strdup(at), .host = strdup(host),
        .type = strdup(type), .source = strdup(source && *source ? source : "none") };
    if (!m.at || !m.host || !m.type || !m.source)
        return NULL;
    ns.next_id++;
    ns.mounts[ns.count] = m;
    return &ns.mounts[ns.count++];
}

static int
is_on(int id, int top)
{
    while (id && id != top) {
        const Mount *m = mount_by_id(id);
        id = m ? m->parent : 0;
    }
    return id == top;
}

// a mount and all that is on it, or all but that
static void
remove_mounts(int top, int others)
{
    char keep[ns.count + 1];
    int n = 0;

    for (int i = 0; i < ns.count; i++)
        keep[i] = (is_on(ns.mounts[i].id, top) != 0) == (others != 0);
    for (int i = 0; i < ns.count; i++) {
        Mount *m = &ns.mounts[i];

        if (keep[i])
            ns.mounts[n++] = *m;
        else
            free(m->at), free(m->host), free(m->type), free(m->source);
    }
    ns.count = n;
}

static int
set_text(char **text, const char *now)
{
    char *copy = strdup(now);

    if (!copy)
        return -1;
    free(*text);
    *text = copy;
    return 0;
}

static int
remove_entry(const char *path, const struct stat *st, int type, struct FTW *ftw)
{
    (void)st, (void)type, (void)ftw;
    return remove(path), 0;
}

static int
map_changes(void)
{
    char path[PATH_MAX];
    int fd;
    void *page;

    snprintf(path, sizeof(path), "%s/changes", ns.dir);
    if ((fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600)) < 0)
        return -1;
    page = ftruncate(fd, (off_t)getpagesize()) ? MAP_FAILED :
        mmap(NULL, (size_t)getpagesize(), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (page == MAP_FAILED)
        return -1;
    // the page of the namespace this one was copied from stays, a thread may be looking at it
    ns.changes = page;
    return 0;
}

// a namespace's directory. Those with nobody left go first, their lock can be had
static int
make_dir(void)
{
    char shared[64], path[PATH_MAX];
    struct dirent *entry;
    DIR *d;
    int fd;

    if (ns.lock_count == 16 || fds_shared_dir("elftrans-ns", shared, sizeof(shared) - 16))
        return -1;
    if ((d = opendir(shared))) {
        while ((entry = readdir(d))) {
            struct stat st;

            if (entry->d_name[0] == '.' || snprintf(path, sizeof(path), "%s/%s/lock", shared, entry->d_name) >= PATH_MAX)
                continue;
            if ((fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW)) < 0)
                continue;
            if (!fstat(fd, &st) && st.st_uid == geteuid() && !flock(fd, LOCK_EX | LOCK_NB)) {
                *strrchr(path, '/') = 0;
                nftw(path, remove_entry, 16, FTW_PHYS | FTW_DEPTH | FTW_MOUNT);
            }
            close(fd);
        }
        closedir(d);
    }
    snprintf(path, sizeof(path), "%s/XXXXXX", shared);
    if (!mkdtemp(path) || !realpath(path, shared))
        return -1;
    strlcpy(ns.dir, shared, sizeof(ns.dir));
    snprintf(path, sizeof(path), "%s/lock", ns.dir);
    fd = fds_hide(open(path, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600));
    if (fd < 0 || flock(fd, LOCK_SH | LOCK_NB))
        return -1;
    ns.locks[ns.lock_count++] = fd;
    ns.dirs = 0, ns.seen = 0;
    return map_changes();
}

static int
make_tmpfs(const char *data, mode_t mode, char *host)
{
    const char *given = data ? strstr(data, "mode=") : NULL;

    if (given && (given == data || given[-1] == ','))
        mode = (mode_t)strtoul(given + 5, NULL, 8) & 07777;
    snprintf(host, PATH_MAX, "%s/%d", ns.dir, ++ns.dirs);
    return mkdir(host, 0700) || chmod(host, mode) ? -1 : 0;
}

// the table a process starts from: the host's files, with what elftrans puts among them for everyone
static int
activate(void)
{
    char cwd[PATH_MAX];
    const char *shm = elftrans_shm_dir();
    Mount *m;

    if (ns.active)
        return 0;
    if (!getcwd(cwd, sizeof(cwd)))
        strcpy(cwd, "/");
    // these are asked for with the host's names from here on, and a program started later has to find the same ones
    setenv("ELFTRANS_TMPDIR", elftrans_tmp(), 0);
    setenv("ELFTRANS_PEER_DIR", procpeer_dir(), 1);
    if (shm)
        setenv("ELFTRANS_SHM_DIR", shm, 1);
    if (!(m = add_mount(0, "/", "/", 0, 0, "ext4", "rootfs")))
        return -1;
    int top = ns.top = m->id;
    if (!add_mount(top, "/proc", "/proc", 1, M_NOSUID | M_NODEV | M_NOEXEC, "proc", "proc") ||
        !add_mount(top, "/sys", "/sys", 1, M_NOSUID | M_NODEV | M_NOEXEC, "sysfs", "sysfs") ||
        !add_mount(top, "/dev/pts", "/dev/pts", 0, M_NOSUID | M_NOEXEC, "devpts", "devpts") ||
        (shm && !add_mount(top, "/dev/shm", shm, 0, M_NOSUID | M_NODEV, "tmpfs", "tmpfs")))
        return -1;
    strcpy(ns.root, "/");
    strcpy(ns.cwd, cwd);
    char exe[PATH_MAX];
    strlcpy(exe, guest_exe, sizeof(exe));
    strcpy(ns.exe, exe);
    ns.active = 1;
    return 0;
}

// --root: a folder with a Linux system in it as the guest's root, no privilege needed. The devices are the host's and
// so are the places where programs find the desktop: X11's sockets and the user's runtime directory
int
ns_use_root(const char *dir)
{
    char host[PATH_MAX], at[64];
    const char *run = getenv("XDG_RUNTIME_DIR");
    struct stat st;

    if (!realpath(dir, host) || stat(host, &st) || !S_ISDIR(st.st_mode) || chdir(host) || activate())
        return -1;
    int top = ns.top;
    Mount *m = mount_by_id(top);
    if (!m || set_text(&m->host, host) || !(m = add_mount(top, "/dev", "/dev", 0, M_NOSUID, "devtmpfs", "devtmpfs")))
        return -1;
    // pts and shm are on it, it would hide them
    for (int i = 0, dev = m->id; i < ns.count; i++)
        if (!strncmp(ns.mounts[i].at, "/dev/", 5))
            ns.mounts[i].parent = dev;
    if (!stat("/tmp/.X11-unix", &st) && !add_mount(top, "/tmp/.X11-unix", "/private/tmp/.X11-unix", 0, 0, "ext4", "x11"))
        return -1;
    snprintf(at, sizeof(at), "/run/user/%u", (unsigned)getuid());
    if (run && realpath(run, host) && !add_mount(top, at, host, 0, M_NOSUID | M_NODEV, "tmpfs", "tmpfs"))
        return -1;
    if (run)
        setenv("XDG_RUNTIME_DIR", at, 1);
    strcpy(ns.cwd, "/");
    return 0;
}

// the program to start in there, by its name in the folder: where the host has it
int
ns_root_program(const char *name, char *host)
{
    if (*name != '/' || ns_path(AT_FDCWD, name, 0, host) <= 0)
        return -1;
    strlcpy(ns.exe, name, sizeof(ns.exe));
    return 0;
}

// ids

static uint32_t
id_in(const IdMap *map, uint32_t host)
{
    for (int i = 0; i < map->count; i++)
        if (host - map->range[i].host < map->range[i].n)
            return map->range[i].in + (host - map->range[i].host);
    return 65534;
}

static int
id_out(const IdMap *map, uint32_t in, uint32_t *host)
{
    for (int i = 0; i < map->count; i++)
        if (in - map->range[i].in < map->range[i].n)
            return *host = map->range[i].host + (in - map->range[i].in), 1;
    return 0;
}

uint32_t ns_uid(uint32_t host) { return ns.user ? id_in(&ns.uid, host) : host; }
uint32_t ns_gid(uint32_t host) { return ns.user ? id_in(&ns.gid, host) : host; }

// an id the guest names as the host's, 0 when it has none. -1 means no id in every call that takes one
int
ns_host_id(int group, uint32_t *id)
{
    return !ns.user || *id == (uint32_t)-1 || id_out(group ? &ns.gid : &ns.uid, *id, id);
}

int
ns_groups_denied(void)
{
    return ns.user && (ns.deny_groups || !ns.gid.set);
}

int
ns_user(void)
{
    return ns.user;
}

uint32_t *
ns_caps(void)
{
    return ns.caps;
}

static int
privileged(void)
{
    // CAP_SYS_ADMIN is 21
    return ns.user ? (ns.caps[0] >> 21) & 1 : !geteuid();
}

// what is written to uid_map (0), gid_map (1) and setgroups (2)
long
ns_map_write(int kind, const char *text)
{
    long result = 0;
    IdMap made = { .set = 1 };

    pthread_mutex_lock(&ns_mutex);
    IdMap *map = kind ? &ns.gid : &ns.uid;
    const IdMap *outer = kind ? &ns.outer_gid : &ns.outer_uid;
    if (!ns.user) {
        result = -1;
    } else if (kind == 2) {
        if (!strncmp(text, "deny", 4))
            ns.deny_groups = 1;
        else if (strncmp(text, "allow", 5))
            result = -22;
        else if (ns.deny_groups)
            result = -1;
    } else if (map->set) {
        result = -1;
    } else {
        while (!result && *text) {
            unsigned in, out, n;
            int used = 0;
            uint32_t host;

            if (sscanf(text, "%u %u %u%n", &in, &out, &n, &used) != 3 || !n || made.count == 16) {
                result = -22;
                break;
            }
            host = out;
            // each id is one of the namespace around, which has its own map
            if (outer->set && !id_out(outer, out, &host))
                result = -1;
            made.range[made.count].in = in, made.range[made.count].host = host, made.range[made.count++].n = n;
            text += used;
            text += strspn(text, " \t\n");
        }
        if (!result && !made.count)
            result = -22;
        // who is not root maps the own id and no other, and a group only once setgroups is denied
        if (!result && geteuid() && (made.count != 1 || made.range[0].n != 1 ||
                made.range[0].host != (kind ? getegid() : geteuid()) || (kind && !ns.deny_groups)))
            result = -1;
        if (!result)
            *map = made;
    }
    pthread_mutex_unlock(&ns_mutex);
    return result;
}

// those files open for writing: a write is the whole map
static struct { int fd, kind, pid; } map_files[8] = { { -1, 0, 0 }, { -1, 0, 0 }, { -1, 0, 0 }, { -1, 0, 0 },
    { -1, 0, 0 }, { -1, 0, 0 }, { -1, 0, 0 }, { -1, 0, 0 } };
static _Atomic int maps_open;

int
ns_map_kind(const char *key)
{
    return !strcmp(key, "self/uid_map") ? 0 : !strcmp(key, "self/gid_map") ? 1 : !strcmp(key, "self/setgroups") ? 2 : -1;
}

// pid 0 is this process
long
ns_map_open(int kind, int pid, int linux_flags)
{
    int fd = open("/dev/null", O_RDWR | (linux_flags & 0x80000 ? O_CLOEXEC : 0));

    if (fd < 0)
        return -linux_error(errno);
    pthread_mutex_lock(&ns_mutex);
    for (int i = 0; i < 8; i++) {
        if (map_files[i].fd < 0) {
            map_files[i].fd = fd, map_files[i].kind = kind, map_files[i].pid = pid;
            maps_open++;
            pthread_mutex_unlock(&ns_mutex);
            return fd;
        }
    }
    pthread_mutex_unlock(&ns_mutex);
    close(fd);
    return -24;
}

void
ns_map_forget(int fd)
{
    if (!maps_open)
        return;
    pthread_mutex_lock(&ns_mutex);
    for (int i = 0; i < 8; i++)
        if (map_files[i].fd == fd)
            map_files[i].fd = -1, maps_open--;
    pthread_mutex_unlock(&ns_mutex);
}

int
ns_write(int fd, const void *data, size_t n, long *result)
{
    char text[1024];
    int kind = -1, pid = 0;

    if (!maps_open)
        return 0;
    for (int i = 0; i < 8; i++)
        if (map_files[i].fd == fd)
            kind = map_files[i].kind, pid = map_files[i].pid;
    if (kind < 0)
        return 0;
    if (n >= sizeof(text)) {
        *result = -22;
        return 1;
    }
    memcpy(text, data, n);
    text[n] = 0;
    *result = pid ? procpeer_map(pid, kind, text) : ns_map_write(kind, text);
    if (!*result)
        *result = (long)n;
    return 1;
}

// a map's lines as they are read, the outside ids those of the host. "" for one not written yet
void
ns_map_text(int kind, char *out, size_t size)
{
    const IdMap *map = kind ? &ns.gid : &ns.uid;
    size_t n = 0;

    *out = 0;
    if (kind == 2)
        snprintf(out, size, ns.user && ns.deny_groups ? "deny\n" : "allow\n");
    else if (!ns.user)
        snprintf(out, size, "%10u %10u %10u\n", 0u, 0u, 4294967295u);
    else
        for (int i = 0; i < map->count && n < size; i++)
            n += (size_t)snprintf(out + n, size - n, "%10u %10u %10u\n", map->range[i].in, map->range[i].host,
                map->range[i].n);
}

// the table's file

#define END '\037'

static char *
field(char **p)
{
    char *start = *p, *end = strchr(start, END);

    if (!end)
        return start + strlen(start);
    *end = 0;
    *p = end + 1;
    return start;
}

static int
number(char **p)
{
    return (int)strtol(field(p), NULL, 10);
}

static void
put_table(FILE *f)
{
    fprintf(f, "%d%c%d%c%d%c%d%c%u%c%d%c", ns.next_id, END, ns.top, END, ns.old_root, END, ns.dirs, END, ns.pivots, END,
        ns.count, END);
    for (int i = 0; i < ns.count; i++) {
        const Mount *m = &ns.mounts[i];
        fprintf(f, "%d%c%d%c%d%c%d%c%s%c%s%c%s%c%s%c", m->id, END, m->parent, END, m->flags, END, m->made, END,
            m->at, END, m->host, END, m->type, END, m->source, END);
    }
}

static int
get_table(char **p)
{
    int next = number(p), top = number(p), old_root = number(p), dirs = number(p), pivots = number(p), count = number(p);

    for (int i = 0; i < ns.count; i++)
        free(ns.mounts[i].at), free(ns.mounts[i].host), free(ns.mounts[i].type), free(ns.mounts[i].source);
    ns.count = 0;
    for (int i = 0; i < count; i++) {
        int id = number(p), parent = number(p), flags = number(p), made = number(p);
        const char *at = field(p), *host = field(p), *type = field(p), *source = field(p);

        ns.next_id = id;
        if (!add_mount(parent, at, host, made, flags, type, source))
            return -1;
    }
    ns.next_id = next, ns.top = top, ns.old_root = old_root, ns.dirs = dirs;
    if (!mount_by_id(top))
        return -1;
    if ((unsigned)pivots != ns.pivots) {
        char cwd[PATH_MAX], at[PATH_MAX];

        // another process turned the tree around, the directory is the same and has another name
        ns.pivots = (unsigned)pivots;
        ns.lost = !getcwd(cwd, sizeof(cwd)) || !at_of(cwd, 0, 0, at);
        if (!ns.lost)
            strcpy(ns.cwd, at);
    }
    return 0;
}

static void
read_table(void)
{
    char path[PATH_MAX], *text, *p;
    struct stat st;
    unsigned now = atomic_load(ns.changes);
    int fd;

    snprintf(path, sizeof(path), "%s/table", ns.dir);
    if ((fd = open(path, O_RDONLY | O_CLOEXEC)) < 0)
        return;
    if (!fstat(fd, &st) && (text = p = malloc((size_t)st.st_size + 1))) {
        if (read(fd, text, (size_t)st.st_size) == (ssize_t)st.st_size) {
            text[st.st_size] = 0;
            if (get_table(&p)) {
                fprintf(stderr, "elftrans: no memory for the mounts\n");
                abort();
            }
            ns.seen = now;
        }
        free(text);
    }
    close(fd);
}

static int
write_table(void)
{
    char path[PATH_MAX], made[PATH_MAX];
    FILE *f;

    snprintf(path, sizeof(path), "%s/table", ns.dir);
    snprintf(made, sizeof(made), "%s/table.new", ns.dir);
    if (!(f = fopen(made, "we")))
        return -1;
    put_table(f);
    if (fclose(f) || rename(made, path))
        return -1;
    ns.seen = atomic_fetch_add(ns.changes, 1) + 1;
    return 0;
}

// a change to the table: one process at a time, on top of what the others did
static int
change_begin(void)
{
    char path[PATH_MAX];
    int fd;

    pthread_mutex_lock(&ns_mutex);
    snprintf(path, sizeof(path), "%s/change", ns.dir);
    if ((fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600)) >= 0)
        while (flock(fd, LOCK_EX) && errno == EINTR) {
        }
    if (atomic_load(ns.changes) != ns.seen)
        read_table();
    return fd;
}

static long
change_end(int fd, long result)
{
    if (!result && write_table())
        result = -12;
    if (fd >= 0)
        close(fd);
    pthread_mutex_unlock(&ns_mutex);
    return result;
}

// namespaces

// the flags of clone and unshare that ask for one: 0, or why not
long
ns_check(uint64_t flags)
{
    if (flags & NEW_NET)
        return -22;
    return (flags & NEW_KNOWN) && !(flags & NEW_USER) && !privileged() ? -1 : 0;
}

long
ns_enter(uint64_t flags)
{
    static _Atomic unsigned made;
    long result = ns_check(flags);

    if (result || !(flags & NEW_KNOWN))
        return result;
    pthread_mutex_lock(&ns_mutex);
    if (flags & NEW_USER) {
        ns.outer_uid = ns.uid, ns.outer_gid = ns.gid;
        ns.uid = ns.gid = (IdMap){ 0 };
        ns.user = 1;
        // what was denied outside stays so
        ns.caps[0] = 0xffffffffu, ns.caps[1] = 0x1ffu;
    }
    if (flags & NEW_NS) {
        if (ns.changes && atomic_load(ns.changes) != ns.seen)
            read_table();
        if (activate() || make_dir() || write_table())
            result = -12;
        else
            ns.own = 1;
    }
    if ((flags & NEW_UTS) && !ns.hostname[0] && gethostname(ns.hostname, sizeof(ns.hostname)))
        strcpy(ns.hostname, "localhost");
    ns.hostname[64] = 0;
    for (int i = 0; i < 7; i++)
        if (flags & (uint64_t)kind_flags[i])
            ns.kinds[i] = 4026532000u + ((unsigned)getpid() * 64 + atomic_fetch_add(&made, 1)) % 268000000u;
    pthread_mutex_unlock(&ns_mutex);
    return result;
}

// pids: Darwin's number to the one the guest sees, and back

int
ns_pid(int pid)
{
    return ns.init && pid == ns.init ? 1 : pid;
}

int
ns_host_pid(int pid)
{
    return ns.init && pid == 1 ? ns.init : pid;
}

// the first process of a namespace has its parent outside, which is 0
int
ns_parent_pid(void)
{
    return ns.init && ns.init == getpid() ? 0 : ns_pid(getppid());
}

// the arguments of a call that are pids, a bit for each
static unsigned
pid_args(long nr, const GuestRegs *r)
{
    switch (nr) {
    case NR_kill: case NR_tkill: case NR_getpgid: case NR_getsid: case NR_prlimit64: case NR_rt_sigqueueinfo:
    case NR_pidfd_open: case NR_sched_setparam: case NR_sched_getparam: case NR_sched_setscheduler:
    case NR_sched_getscheduler: case NR_sched_setaffinity: case NR_sched_getaffinity: case NR_process_vm_readv:
    case NR_process_vm_writev: case NR_get_robust_list:
        return 1;
    case NR_tgkill: case NR_rt_tgsigqueueinfo: case NR_setpgid:
        return 3;
    case NR_getpriority: case NR_setpriority:
        return SYS_ARG0(r) ? 0 : 2;
    default:
        return 0;
    }
}

// makes them Darwin's for the call, saved gets what the guest passed: 0, or the call's result when it is not made
long
ns_pids_in(long nr, GuestRegs *r, uint64_t *saved)
{
    unsigned which = ns.init ? pid_args(nr, r) : 0;

    saved[0] = SYS_ARG0(r), saved[1] = SYS_ARG1(r), saved[2] = which;
    if (which & 1)
        SYS_ARG0(r) = (uint64_t)(int64_t)ns_host_pid((int)SYS_ARG0(r));
    if (which & 2)
        SYS_ARG1(r) = (uint64_t)(int64_t)ns_host_pid((int)SYS_ARG1(r));
    // everyone would be the processes outside as well
    return nr == NR_kill && ns.init && (int)SYS_ARG0(r) == -1 ? -3 : 0;
}

long
ns_pids_out(long nr, GuestRegs *r, const uint64_t *saved, long result)
{
    if (saved[2])
        SYS_ARG0(r) = saved[0], SYS_ARG1(r) = saved[1];
    if (!ns.init || result <= 0)
        return result;
    switch (nr) {
    case NR_getpid: case NR_gettid: case NR_set_tid_address: case NR_getpgid: case NR_getsid: case NR_setsid:
#ifndef ELFTRANS_GUEST_ARM64
    case NR_getpgrp:
#endif
        return ns_pid((int)result);
    default:
        return result;
    }
}

// after a fork with these flags, in the parent with the child's pid and in the child with 0
void
ns_forked(uint64_t flags, pid_t child)
{
    if (child) {
        if (ns.next_init == 1 && !(flags & NEW_PID))
            ns.next_init = child;
        return;
    }
    if ((flags & NEW_PID) || ns.next_init == 1)
        ns.init = getpid();
    else if (ns.next_init)
        ns.init = ns.next_init;
    ns.next_init = 0;
}

// CLONE_FS: the root and working directories of a child, whose parent waits for it and takes them over
typedef struct {
    int changed, active, lost;
    char root[PATH_MAX], cwd[PATH_MAX], host[PATH_MAX];
} SharedFs;

static SharedFs *shared_fs;

void *
ns_share_fs(void)
{
    void *page = mmap(NULL, sizeof(SharedFs), PROT_READ | PROT_WRITE, MAP_ANON | MAP_SHARED, -1, 0);

    return page == MAP_FAILED ? NULL : page;
}

// the child's side, NULL when it shares nothing
void
ns_shared_fs(void *page)
{
    if (shared_fs)
        munmap(shared_fs, sizeof(SharedFs));
    shared_fs = page;
}

void
ns_fs_changed(void)
{
    if (!shared_fs)
        return;
    shared_fs->active = ns.active, shared_fs->lost = ns.lost;
    strcpy(shared_fs->root, ns.root), strcpy(shared_fs->cwd, ns.cwd);
    if (!getcwd(shared_fs->host, sizeof(shared_fs->host)))
        shared_fs->host[0] = 0;
    shared_fs->changed = 1;
}

// the parent's
void
ns_take_fs(void *page)
{
    SharedFs *from = page;

    if (from->changed) {
        pthread_mutex_lock(&ns_mutex);
        if (from->active && !activate())
            strcpy(ns.root, from->root), strcpy(ns.cwd, from->cwd), ns.lost = from->lost;
        if (from->host[0])
            chdir(from->host);
        pthread_mutex_unlock(&ns_mutex);
    }
    munmap(page, sizeof(SharedFs));
}

long
sys_unshare(GuestRegs *r)
{
    uint64_t flags = SYS_ARG0(r);
    int tids[2], alone = signals_tids(tids, 2) < 2;

    // CLONE_FS 0x200, FILES 0x400 and SYSVSEM 0x40000 are apart already unless threads share them
    if (flags & ~(uint64_t)(NEW_KNOWN | NEW_NET | 0x200 | 0x400 | 0x40000))
        return -22;
    if (!alone && (flags & (NEW_USER | 0x400)))
        return -22;
    long result = ns_enter(flags);
    if (!result && (flags & NEW_PID))
        ns.next_init = 1;
    return result;
}

// joining a namespace: only the one it is in already, there is no reaching another process's table
long
sys_setns(GuestRegs *r)
{
    char text[64];
    ssize_t n = pread((int)SYS_ARG0(r), text, sizeof(text) - 1, 0);

    if (n < 0)
        return errno == EBADF ? -9 : -22;
    text[n] = 0;
    for (int i = 0; i < 7; i++) {
        char mine[64];

        snprintf(mine, sizeof(mine), "%s:[%u]", kind_names[i], ns.kinds[i]);
        if (!strcmp(mine, text))
            return SYS_ARG1(r) && !((int)SYS_ARG1(r) & kind_flags[i]) ? -22 : 0;
    }
    return strchr(text, '[') ? -1 : -22;
}

// "mnt" to the text of its link under /proc/self/ns, and the number in it
unsigned
ns_link(const char *name, char *out, size_t size)
{
    for (int i = 0; i < 7; i++) {
        if (!strcmp(name, kind_names[i])) {
            if (out)
                snprintf(out, size, "%s:[%u]", name, ns.kinds[i]);
            return ns.kinds[i];
        }
    }
    return 0;
}

int
ns_hostname(char *out, size_t size)
{
    if (!ns.hostname[0])
        return gethostname(out, size);
    strlcpy(out, ns.hostname, size);
    return 0;
}

long
sys_sethostname(GuestRegs *r)
{
    char name[65] = "";
    size_t n = (size_t)SYS_ARG1(r);

    if (n > 64)
        return -22;
    memcpy(name, (const void *)(uintptr_t)SYS_ARG0(r), n);
    // only a namespace's own, never the machine's
    if (!privileged() || !ns.hostname[0])
        return -1;
    if ((long)SYS_NR(r) == NR_sethostname && n)
        strcpy(ns.hostname, name);
    return 0;
}

// mount, umount2, pivot_root and chroot

static long
walk_mount(const char *path, char *at, char *host, int *made)
{
    long error = !*path ? -2 : ns.lost && *path != '/' ? -2 : walk(ns.cwd, ns.root, path, W_FD, at);

    return error ? error : host_of(at, host, made) ? -36 : 0;
}

static long
bind_mount(const char *source, const char *target, const char *target_host, int target_made, uint64_t flags)
{
    char from[PATH_MAX], host[PATH_MAX], at[PATH_MAX];
    int made, fd, before = ns.count, seen = 1;
    struct stat a, b;
    long error;

    // a descriptor's file may be one the tree does not show any more
    magic(source, from, &fd);
    if (fd >= 0 && host_of_fd(fd, host, &made)) {
        seen = at_of(host, made, fd < OPENED ? opened_by[fd] : 0, from);
    } else if ((error = walk_mount(source, from, host, &made))) {
        return error;
    }
    if (!made) {
        host_device(host);
        if (stat(host, &a))
            return -linux_error(errno);
        if (!target_made && !stat(target_host, &b) && S_ISDIR(a.st_mode) != S_ISDIR(b.st_mode))
            return -20;
    }
    int on = mount_of(target)->id, kept = seen ? mount_of(from)->flags & 15 : 0;
    const char *type = seen ? mount_of(from)->type : "ext4";
    char type_copy[32];
    strlcpy(type_copy, type, sizeof(type_copy));
    if (!add_mount(on, target, host, made, kept, type_copy, host))
        return -12;
    if (!(flags & M_REC) || !seen)
        return 0;
    // the mounts below the source come along, in the order they were made
    for (int i = 0; i < before; i++) {
        Mount m = ns.mounts[i];

        if (!under(m.at, from) || !strcmp(m.at, from) || mount_of(m.at)->id != m.id || under(m.at, target))
            continue;
        if (join(at, target, below(m.at, from)))
            return -36;
        if (!add_mount(mount_of(at)->id, at, m.host, m.made, m.flags, m.type, m.source))
            return -12;
    }
    return 0;
}

static long
do_mount(const char *source, const char *target, const char *type, uint64_t flags, const char *data)
{
    char at[PATH_MAX], host[PATH_MAX], made_host[PATH_MAX];
    int made, own = 0, kept = (int)(flags & 15);
    struct stat st;
    const char *shows = made_host;
    long error;

    // the old root under a finished pivot_root(".", "."), which is about to go
    if (ns.old_root && (flags & M_SHARING))
        return 0;
    if ((error = walk_mount(target, at, host, &made)))
        return error;
    Mount *here = mount_of(at);
    // /dev/pts is a mount with no directory of the host's behind it
    memset(&st, 0, sizeof(st));
    if (!made && lstat(host, &st)) {
        if (strcmp(here->at, at))
            return -linux_error(errno);
        st.st_mode = S_IFDIR | 0755;
    }
    if (flags & (M_REMOUNT | M_SHARING)) {
        if (strcmp(here->at, at))
            return -22;
        // nothing spreads from one namespace to another here, whatever is asked for
        if (flags & M_REMOUNT)
            here->flags = kept;
        return 0;
    }
    if (flags & M_BIND)
        return bind_mount(source, at, host, made, flags);
    if (flags & M_MOVE) {
        char from[PATH_MAX], from_host[PATH_MAX], next[PATH_MAX];

        if ((error = walk_mount(source, from, from_host, &made)))
            return error;
        Mount *moved = mount_of(from);
        if (strcmp(moved->at, from) || !moved->parent || is_on(here->id, moved->id))
            return strcmp(moved->at, from) || !moved->parent ? -22 : -40;
        int id = moved->id, on = here->id;
        for (int i = 0; i < ns.count; i++)
            if (is_on(ns.mounts[i].id, id) &&
                (join(next, at, below(ns.mounts[i].at, from)) || set_text(&ns.mounts[i].at, next)))
                return -12;
        mount_by_id(id)->parent = on;
        return 0;
    }
    if (!made && !S_ISDIR(st.st_mode))
        return -20;
    if (!strcmp(type, "proc"))
        shows = "/proc", own = 1;
    else if (!strcmp(type, "sysfs"))
        shows = "/sys", own = 1;
    else if (!strcmp(type, "devpts"))
        shows = "/dev/pts";
    else if (!strcmp(type, "tmpfs") || !strcmp(type, "ramfs") || !strcmp(type, "mqueue")) {
        if (make_tmpfs(data, 01777, made_host))
            return -linux_error(errno);
    } else {
        return !strcmp(type, "ext4") || !strcmp(type, "devtmpfs") || !strncmp(type, "cgroup", 6) ? -1 : -19;
    }
    return add_mount(here->id, at, shows, own, kept, type, source) ? 0 : -12;
}

static int
copy_text(char *out, size_t size, uint64_t guest)
{
    *out = 0;
    return guest && strlcpy(out, (const char *)(uintptr_t)guest, size) >= size;
}

long
sys_mount(GuestRegs *r)
{
    char source[PATH_MAX], target[PATH_MAX], type[64], data[1024];
    uint64_t flags = SYS_ARG3(r);
    long result;

    if ((flags & 0xffff0000) == 0xc0ed0000)
        flags &= 0xffff;
    if (!SYS_ARG1(r))
        return -14;
    if (copy_text(source, sizeof(source), SYS_ARG0(r)) || copy_text(target, sizeof(target), SYS_ARG1(r)))
        return -36;
    copy_text(type, sizeof(type), SYS_ARG2(r));
    *data = 0;
    if (!strcmp(type, "tmpfs"))
        copy_text(data, sizeof(data), SYS_ARG4(r));
    // without a namespace of its own the mount would be everybody's, and there is nothing that could do that
    if (!ns.own || !privileged())
        return -1;
    int change = change_begin();
    result = do_mount(source, target, type, flags, data);
    return change_end(change, result);
}

long
sys_umount2(GuestRegs *r)
{
    char target[PATH_MAX], at[PATH_MAX], host[PATH_MAX];
    int made, flags = (int)SYS_ARG1(r);
    long result;

    if (flags & ~15)
        return -22;
    if (!SYS_ARG0(r))
        return -14;
    if (copy_text(target, sizeof(target), SYS_ARG0(r)))
        return -36;
    if (!ns.own || !privileged())
        return -1;
    int change = change_begin();
    if (ns.old_root && (!strcmp(target, ".") || !strcmp(target, "/"))) {
        ns.old_root = 0;
        result = 0;
    } else if (!(result = walk_mount(target, at, host, &made))) {
        Mount *m = mount_of(at);
        int busy = 0;

        for (int i = 0; i < ns.count; i++)
            busy |= ns.mounts[i].parent == m->id;
        if (strcmp(m->at, at) || !m->parent)
            result = -22;
        else if (busy && !(flags & 2))
            result = -16;
        else
            remove_mounts(m->id, 0);
    }
    return change_end(change, result);
}

static long
pivot(const char *new_root, const char *put_old)
{
    char top[PATH_MAX], old[PATH_MAX], host[PATH_MAX], next[PATH_MAX];
    int made;
    long error;

    if ((error = walk_mount(new_root, top, host, &made)) || (error = walk_mount(put_old, old, host, &made)))
        return error;
    Mount *m = mount_of(top);
    if (strcmp(m->at, top) || strcmp(ns.root, "/") || !under(old, top))
        return -22;
    if (!m->parent)
        return -16;
    int id = m->id, was = ns.top, on = mount_of(old)->id, same = !strcmp(old, top);
    char put[PATH_MAX];
    strcpy(put, *below(old, top) ? below(old, top) : "/");
    if (same)
        remove_mounts(id, 1);
    for (int i = 0; i < ns.count; i++) {
        Mount *n = &ns.mounts[i];
        int stays = is_on(n->id, id);

        if (stays ? join(next, "/", below(n->at, top)) : join(next, put, below(n->at, "/")))
            return -36;
        if (!*next)
            strcpy(next, "/");
        if (set_text(&n->at, next))
            return -12;
    }
    mount_by_id(id)->parent = 0;
    if (!same)
        mount_by_id(was)->parent = on;
    ns.top = id, ns.old_root = same, ns.pivots++;
    // a working directory keeps its place
    if (!ns.lost && under(ns.cwd, top)) {
        strcpy(next, *below(ns.cwd, top) ? below(ns.cwd, top) : "/");
        strcpy(ns.cwd, next);
    } else if (same) {
        ns.lost = 1;
    } else if (!ns.lost && !join(next, put, below(ns.cwd, "/"))) {
        strcpy(ns.cwd, next);
    }
    return 0;
}

long
sys_pivot_root(GuestRegs *r)
{
    char new_root[PATH_MAX], put_old[PATH_MAX];
    long result;

    if (!SYS_ARG0(r) || !SYS_ARG1(r))
        return -14;
    if (copy_text(new_root, sizeof(new_root), SYS_ARG0(r)) || copy_text(put_old, sizeof(put_old), SYS_ARG1(r)))
        return -36;
    if (!ns.own || !privileged())
        return -1;
    int change = change_begin();
    result = pivot(new_root, put_old);
    return change_end(change, result);
}

long
sys_chroot(GuestRegs *r)
{
    char path[PATH_MAX], at[PATH_MAX], host[PATH_MAX];
    int made = 0;
    struct stat st;
    long result;

    if (!SYS_ARG0(r))
        return -14;
    if (copy_text(path, sizeof(path), SYS_ARG0(r)))
        return -36;
    if (!privileged())
        return -1;
    pthread_mutex_lock(&ns_mutex);
    if (activate())
        result = -12;
    else if (!(result = walk_mount(path, at, host, &made))) {
        if (!made && stat(host, &st))
            result = -linux_error(errno);
        else if (!made && !S_ISDIR(st.st_mode))
            result = -20;
        else
            strcpy(ns.root, at);
    }
    if (!result)
        ns_fs_changed();
    pthread_mutex_unlock(&ns_mutex);
    return result;
}

// /proc/self/mountinfo and /proc/self/mounts, malloc'd

static void
put_escaped(FILE *f, const char *s)
{
    for (; *s; s++) {
        if (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\\')
            fprintf(f, "\\%03o", (unsigned char)*s);
        else
            fputc(*s, f);
    }
}

char *
ns_mounts(int numbered)
{
    char *text = NULL;
    size_t size = 0;
    FILE *f = open_memstream(&text, &size);

    if (!f)
        return NULL;
    table_lock();
    for (int i = 0; i < ns.count; i++) {
        const Mount *m = &ns.mounts[i];
        const char *mode = m->flags & M_RDONLY ? "ro" : "rw";
        struct stat st = { 0 };

        if (!under(m->at, ns.root))
            continue;
        if (numbered) {
            if (!m->made)
                stat(m->host, &st);
            fprintf(f, "%d %d %d:%d ", 20 + m->id, m->parent ? 20 + m->parent : 1, (int)major(st.st_dev),
                (int)minor(st.st_dev));
            put_escaped(f, m->made ? "/" : m->host);
        } else {
            put_escaped(f, m->source);
        }
        fputc(' ', f);
        put_escaped(f, shown(m->at));
        if (!numbered)
            fprintf(f, " %s", m->type);
        fprintf(f, " %s%s%s%s,relatime", mode, m->flags & M_NOSUID ? ",nosuid" : "", m->flags & M_NODEV ? ",nodev" : "",
            m->flags & M_NOEXEC ? ",noexec" : "");
        if (numbered) {
            fprintf(f, " - %s ", m->type);
            put_escaped(f, m->source);
            fprintf(f, " rw\n");
        } else {
            fprintf(f, " 0 0\n");
        }
    }
    pthread_mutex_unlock(&ns_mutex);
    fclose(f);
    return text;
}

// across an exec

static void
put_map(FILE *f, const IdMap *map)
{
    fprintf(f, "%d%c%d%c", map->set, END, map->count, END);
    for (int i = 0; i < map->count; i++)
        fprintf(f, "%u %u %u%c", map->range[i].in, map->range[i].host, map->range[i].n, END);
}

// NULL when there is nothing to hand on. exe is what the program is called, as the guest sees it
char *
ns_exec_state(const char *exe)
{
    char *text = NULL;
    size_t size = 0;
    FILE *f;

    if ((!ns.active && !ns.user && !ns.hostname[0] && !ns.init && !ns.next_init) || !(f = open_memstream(&text, &size)))
        return NULL;
    table_lock();
    fprintf(f, "%d%c%d%c%d%c%u%c%d%c", ns.active, END, ns.own, END, ns.lost, END, ns.pivots, END, ns.lock_count, END);
    for (int i = 0; i < ns.lock_count; i++)
        fprintf(f, "%d%c", ns.locks[i], END);
    fprintf(f, "%s%c%s%c%s%c%s%c%s%c", ns.root, END, ns.cwd, END, exe, END, ns.dir, END, ns.hostname, END);
    fprintf(f, "%d%c%d%c", ns.user, END, ns.deny_groups, END);
    put_map(f, &ns.uid), put_map(f, &ns.gid), put_map(f, &ns.outer_uid), put_map(f, &ns.outer_gid);
    // only the namespace's root keeps its capabilities over an exec
    int keeps = ns.user && ns_uid(geteuid()) == 0;
    fprintf(f, "%u%c%u%c", keeps ? ns.caps[0] : 0, END, keeps ? ns.caps[1] : 0, END);
    for (int i = 0; i < 7; i++)
        fprintf(f, "%u%c", ns.kinds[i], END);
    fprintf(f, "%d%c%d%c", (int)ns.init, END, (int)ns.next_init, END);
    // a namespace's own is in its file
    if (ns.active && !ns.own)
        put_table(f);
    pthread_mutex_unlock(&ns_mutex);
    fclose(f);
    return text;
}

// the locks go along to a Linux program, and are closed again when the exec fails
void
ns_exec(int leaving)
{
    for (int i = 0; i < ns.lock_count; i++)
        fcntl(ns.locks[i], F_SETFD, leaving ? 0 : FD_CLOEXEC);
}

static void
get_map(char **p, IdMap *map)
{
    map->set = number(p);
    int count = number(p);
    for (int i = 0; i < count && i < 16; i++) {
        sscanf(field(p), "%u %u %u", &map->range[i].in, &map->range[i].host, &map->range[i].n);
        map->count = i + 1;
    }
}

int
ns_exec_restore(const char *state)
{
    char *copy = strdup(state), *p = copy;

    if (!copy)
        return -1;
    ns.active = number(&p), ns.own = number(&p), ns.lost = number(&p), ns.pivots = (unsigned)number(&p);
    ns.lock_count = number(&p);
    for (int i = 0; i < ns.lock_count; i++) {
        ns.locks[i] = number(&p);
        fcntl(ns.locks[i], F_SETFD, FD_CLOEXEC);
    }
    strlcpy(ns.root, field(&p), sizeof(ns.root)), strlcpy(ns.cwd, field(&p), sizeof(ns.cwd));
    strlcpy(ns.exe, field(&p), sizeof(ns.exe)), strlcpy(ns.dir, field(&p), sizeof(ns.dir));
    strlcpy(ns.hostname, field(&p), sizeof(ns.hostname));
    ns.user = number(&p), ns.deny_groups = number(&p);
    get_map(&p, &ns.uid), get_map(&p, &ns.gid), get_map(&p, &ns.outer_uid), get_map(&p, &ns.outer_gid);
    ns.caps[0] = (uint32_t)strtoul(field(&p), NULL, 10), ns.caps[1] = (uint32_t)strtoul(field(&p), NULL, 10);
    for (int i = 0; i < 7; i++)
        ns.kinds[i] = (unsigned)strtoul(field(&p), NULL, 10);
    ns.init = number(&p), ns.next_init = number(&p);
    int bad = ns.own ? map_changes() : ns.active ? get_table(&p) : 0;
    free(copy);
    if (!bad && ns.own)
        read_table();
    return bad || (ns.active && !ns.count) ? -1 : 0;
}

// the program's own name, NULL without a namespace
const char *
ns_exe(void)
{
    return ns.active && ns.exe[0] ? ns.exe : NULL;
}
