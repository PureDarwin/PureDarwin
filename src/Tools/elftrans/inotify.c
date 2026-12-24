// inotify.c - file change notification over kqueue: Darwin says that a directory changed and not what in it, so a list
// of what was there is kept and compared. A read of a file, its opening and its closing are not seen by a kqueue:
// IN_ACCESS, IN_OPEN and IN_CLOSE_NOWRITE never come, and IN_CLOSE_WRITE comes when a written file has been quiet
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/event.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "elftrans.h"

#define IN_MODIFY 0x2u
#define IN_ATTRIB 0x4u
#define IN_CLOSE_WRITE 0x8u
#define IN_MOVED_FROM 0x40u
#define IN_MOVED_TO 0x80u
#define IN_CREATE 0x100u
#define IN_DELETE 0x200u
#define IN_DELETE_SELF 0x400u
#define IN_MOVE_SELF 0x800u
#define IN_ALL 0xfffu
#define IN_UNMOUNT 0x2000u
#define IN_Q_OVERFLOW 0x4000u
#define IN_IGNORED 0x8000u
#define IN_ONLYDIR 0x01000000u
#define IN_DONT_FOLLOW 0x02000000u
#define IN_EXCL_UNLINK 0x04000000u
#define IN_MASK_CREATE 0x10000000u
#define IN_MASK_ADD 0x20000000u
#define IN_ISDIR 0x40000000u
#define IN_ONESHOT 0x80000000u

// the files of a directory are watched through descriptors of their own, up to this many in a process. What is past it
// is looked at every two seconds
#define MAX_FILES 256
#define QUIET_NS 100000000ull
#define SLOW_NS 2000000000ull

typedef struct {
    char *name;
    ino_t ino;
    mode_t mode;
    off_t size;
    struct timespec modified, changed;
    // watched for writes with this descriptor, or -1
    int fd;
    // written at this time and not yet said to be closed
    uint64_t written;
} Entry;

typedef struct Watch {
    struct Watch *next;
    int wd, fd, directory;
    uint32_t mask;
    dev_t dev;
    ino_t ino;
    Entry self, *entries;
    unsigned count;
} Watch;

typedef struct Inotify {
    struct Inotify *next;
    int other, next_wd;
    // an event had no room
    int lost;
    Watch *watches;
} Inotify;

typedef struct {
    int32_t wd;
    uint32_t mask, cookie, length;
} Record;

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static Inotify *instances;
static int queue = -1, files, watches;
static uint32_t next_cookie = 1;

static uint64_t
now_ns(void)
{
    struct timespec ts;

    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static void
put(Inotify *in, int wd, uint32_t mask, uint32_t cookie, const char *name)
{
    // a name is 255 bytes at most on Linux
    char buffer[sizeof(Record) + 272] = {0};
    size_t length = name ? strnlen(name, 255) : 0;
    Record record = { wd, mask, cookie, 0 };

    if (name)
        record.length = (uint32_t)((length + 16) & ~(size_t)15);
    memcpy(buffer, &record, sizeof(record));
    if (name)
        memcpy(buffer + sizeof(record), name, length);
    // one datagram each. No room: the reader is told that some are missing as soon as there is
    if (in->lost) {
        Record overflow = { -1, IN_Q_OVERFLOW, 0, 0 };
        if (send(in->other, &overflow, sizeof(overflow), 0) < 0)
            return;
        in->lost = 0;
    }
    if (send(in->other, buffer, sizeof(record) + record.length, 0) < 0 && (errno == ENOBUFS || errno == EAGAIN))
        in->lost = 1;
}

static void
entry_clear(Entry *e)
{
    if (e->fd >= 0)
        close(e->fd), files--;
    free(e->name);
    e->fd = -1, e->name = NULL;
}

static void
watch_free(Inotify *in, Watch *w)
{
    for (Watch **link = &in->watches; *link; link = &(*link)->next)
        if (*link == w) {
            *link = w->next;
            break;
        }
    for (unsigned i = 0; i < w->count; i++)
        entry_clear(&w->entries[i]);
    free(w->entries);
    close(w->fd);
    watches--;
    free(w);
}

// an event for the guest when it asked for its kind, false when that was the watch's last
static int
tell(Inotify *in, Watch *w, uint32_t kind, uint32_t cookie, const Entry *e)
{
    if (!(w->mask & kind))
        return 1;
    put(in, w->wd, kind | (S_ISDIR(e->mode) ? IN_ISDIR : 0), cookie, e->name);
    if (!(w->mask & IN_ONESHOT))
        return 1;
    put(in, w->wd, IN_IGNORED, 0, NULL);
    watch_free(in, w);
    return 0;
}

static void
listen_to(int fd, Watch *w)
{
    struct kevent ev;

    EV_SET(&ev, fd, EVFILT_VNODE, EV_ADD | EV_CLEAR,
        NOTE_DELETE | NOTE_WRITE | NOTE_EXTEND | NOTE_ATTRIB | NOTE_RENAME | NOTE_REVOKE, 0, w);
    kevent(queue, &ev, 1, NULL, 0, NULL);
}

static void
entry_stat(Entry *e, const struct stat *st)
{
    e->ino = st->st_ino, e->mode = st->st_mode, e->size = st->st_size;
    e->modified = st->st_mtimespec, e->changed = st->st_ctimespec;
}

static void
entry_listen(Watch *w, Entry *e)
{
    int fd;

    if (e->fd >= 0 || files >= MAX_FILES || !S_ISREG(e->mode) || !(w->mask & (IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE)))
        return;
    fd = openat(w->fd, e->name, O_EVTONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
        return;
    e->fd = fds_hide(fd), files++;
    fcntl(e->fd, F_SETFD, FD_CLOEXEC);
    listen_to(e->fd, w);
}

static int
by_name(const void *a, const void *b)
{
    return strcmp(((const Entry *)a)->name, ((const Entry *)b)->name);
}

// the names in the watched directory, -1 when it cannot be read
static int
list(Watch *w, Entry **out)
{
    int fd = openat(w->fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    DIR *d = fd < 0 ? NULL : fdopendir(fd);
    struct dirent *item;
    unsigned n = 0, room = 0;
    Entry *all = NULL;

    if (!d) {
        int error = errno;
        if (fd >= 0) close(fd);
        *out = NULL;
        errno = error;
        return -1;
    }
    while ((item = readdir(d))) {
        struct stat st;

        if (!strcmp(item->d_name, ".") || !strcmp(item->d_name, "..") ||
            fstatat(w->fd, item->d_name, &st, AT_SYMLINK_NOFOLLOW))
            continue;
        if (n == room) {
            Entry *more = realloc(all, (room = room ? room * 2 : 32) * sizeof(*all));
            if (!more)
                break;
            all = more;
        }
        memset(&all[n], 0, sizeof(all[n]));
        if (!(all[n].name = strdup(item->d_name)))
            break;
        all[n].fd = -1;
        entry_stat(&all[n++], &st);
    }
    closedir(d);
    if (n)
        qsort(all, n, sizeof(*all), by_name);
    *out = all;
    return (int)n;
}

// a file changed since it was last looked at, false when the watch is gone
static int
compare(Inotify *in, Watch *w, Entry *e, const Entry *is)
{
    int written = is->size != e->size || memcmp(&is->modified, &e->modified, sizeof(is->modified));
    int changed = memcmp(&is->changed, &e->changed, sizeof(is->changed)) != 0;

    e->size = is->size, e->mode = is->mode, e->modified = is->modified, e->changed = is->changed;
    if (written && S_ISREG(e->mode)) {
        e->written = now_ns();
        return tell(in, w, IN_MODIFY, 0, e);
    }
    return !changed || S_ISDIR(e->mode) ? 1 : tell(in, w, IN_ATTRIB, 0, e);
}

static void
rescan(Inotify *in, Watch *w)
{
    Entry *before = w->entries, *after;
    int listed = list(w, &after);
    unsigned nb = w->count, na = listed < 0 ? 0 : (unsigned)listed, i = 0, j = 0;

    // out of descriptors, say: nothing is known, which is not that every name went. A removed directory has none
    if (listed < 0 && errno != ENOENT)
        return;
    // what each new name was before: 1 the same, 2 not there
    unsigned char *fresh = calloc(na + 1, 1), *gone = calloc(nb + 1, 1);
    int alive = 1;

    if (!fresh || !gone) {
        for (i = 0; i < na; i++) entry_clear(&after[i]);
        free(after), free(fresh), free(gone);
        return;
    }
    while (i < nb || j < na) {
        int order = i == nb ? 1 : j == na ? -1 : strcmp(before[i].name, after[j].name);

        if (order < 0) {
            gone[i++] = 1;
        } else if (order > 0) {
            fresh[j++] = 1;
        } else if (before[i].ino != after[j].ino) {
            // another file under the same name, moved over it
            gone[i++] = 2, fresh[j++] = 2;
        } else {
            after[j].fd = before[i].fd, before[i].fd = -1;
            after[j].written = before[i].written;
            i++, j++;
        }
    }
    // the new list is in place before anything is said, the watch may end with it
    w->entries = after, w->count = na;
    for (i = 0; alive && i < nb; i++) {
        if (!gone[i])
            continue;
        for (j = 0; j < na && !(fresh[j] && after[j].ino == before[i].ino); j++)
            ;
        if (j < na) {
            uint32_t cookie = next_cookie++;
            fresh[j] = 0;
            alive = tell(in, w, IN_MOVED_FROM, cookie, &before[i]) && tell(in, w, IN_MOVED_TO, cookie, &after[j]);
        } else if (gone[i] == 1) {
            alive = tell(in, w, IN_DELETE, 0, &before[i]);
        }
    }
    for (j = 0; alive && j < na; j++) {
        if (fresh[j] == 2) {
            alive = tell(in, w, IN_MOVED_TO, next_cookie++, &after[j]);
        } else if (fresh[j]) {
            alive = tell(in, w, IN_CREATE, 0, &after[j]);
            if (alive && S_ISREG(after[j].mode)) {
                after[j].written = now_ns();
                if (after[j].size)
                    alive = tell(in, w, IN_MODIFY, 0, &after[j]);
            }
        } else {
            // the same one: any change its own descriptor did not say
            unsigned low = 0, high = nb;
            while (low < high) {
                unsigned mid = (low + high) / 2;
                int order = strcmp(before[mid].name, after[j].name);
                if (!order) {
                    if (before[mid].ino == after[j].ino) {
                        Entry is = after[j];
                        after[j].size = before[mid].size, after[j].modified = before[mid].modified;
                        after[j].changed = before[mid].changed;
                        alive = compare(in, w, &after[j], &is);
                    }
                    break;
                }
                if (order < 0) low = mid + 1;
                else high = mid;
            }
        }
        if (alive)
            entry_listen(w, &after[j]);
    }
    for (i = 0; i < nb; i++)
        entry_clear(&before[i]);
    free(before), free(fresh), free(gone);
}

// what happened to the watched file or directory itself
static void
self_event(Inotify *in, Watch *w, uint32_t flags)
{
    struct stat st;
    int removed = (flags & NOTE_DELETE) && (fstat(w->fd, &st) || !st.st_nlink || w->directory);

    if ((flags & (NOTE_WRITE | NOTE_EXTEND)) && !w->directory) {
        w->self.written = now_ns();
        if (!tell(in, w, IN_MODIFY, 0, &w->self))
            return;
    }
    if ((flags & NOTE_ATTRIB) && !tell(in, w, IN_ATTRIB, 0, &w->self))
        return;
    if ((flags & NOTE_RENAME) && !tell(in, w, IN_MOVE_SELF, 0, &w->self))
        return;
    if ((flags & NOTE_WRITE) && w->directory && !removed) {
        rescan(in, w);
        return;
    }
    if (!removed && !(flags & NOTE_REVOKE))
        return;
    if (removed && w->directory) {
        // the last names go before the directory does
        int wd = w->wd;
        rescan(in, w);
        for (w = in->watches; w && w->wd != wd; w = w->next)
            ;
        if (!w)
            return;
    }
    if (removed && (w->mask & IN_DELETE_SELF))
        put(in, w->wd, IN_DELETE_SELF, 0, NULL);
    if (!removed)
        put(in, w->wd, IN_UNMOUNT, 0, NULL);
    put(in, w->wd, IN_IGNORED, 0, NULL);
    watch_free(in, w);
}

static void
happened(const struct kevent *ev)
{
    for (Inotify *in = instances; in; in = in->next) {
        for (Watch *w = in->watches; w; w = w->next) {
            // the watch may have ended after the event was taken
            if (w != ev->udata)
                continue;
            if ((int)ev->ident == w->fd) {
                self_event(in, w, ev->fflags);
                return;
            }
            for (unsigned i = 0; i < w->count; i++) {
                Entry *e = &w->entries[i], is = {0};
                struct stat st;

                if (e->fd != (int)ev->ident)
                    continue;
                if (fstat(e->fd, &st))
                    return;
                entry_stat(&is, &st);
                e->size = is.size, e->modified = is.modified, e->changed = is.changed;
                if (ev->fflags & (NOTE_WRITE | NOTE_EXTEND)) {
                    e->written = now_ns();
                    tell(in, w, IN_MODIFY, 0, e);
                } else if ((ev->fflags & NOTE_ATTRIB) && st.st_nlink) {
                    tell(in, w, IN_ATTRIB, 0, e);
                }
                return;
            }
            return;
        }
    }
}

// what comes with time: written files gone quiet, and files without a descriptor. How long until the next, 0 for never
static uint64_t
overdue(uint64_t *slow_at)
{
    uint64_t now = now_ns(), next = 0;
    int slow = 0, look = *slow_at && now >= *slow_at;

    for (Inotify *in = instances; in; in = in->next) {
        for (Watch *w = in->watches, *after; w; w = after) {
            int alive = 1;

            after = w->next;
            for (unsigned i = 0; alive && i <= w->count; i++) {
                Entry *e = i < w->count ? &w->entries[i] : &w->self;

                if (!e->written)
                    continue;
                if (now - e->written >= QUIET_NS) {
                    e->written = 0;
                    alive = tell(in, w, IN_CLOSE_WRITE, 0, e);
                } else {
                    next = QUIET_NS / 2;
                }
            }
            for (unsigned i = 0; alive && !slow && i < w->count; i++)
                slow = w->entries[i].fd < 0 && S_ISREG(w->entries[i].mode) &&
                    (w->mask & (IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE));
            if (alive && look && w->directory)
                rescan(in, w);
        }
    }
    if (!slow)
        *slow_at = 0;
    else if (!*slow_at || look)
        *slow_at = now + SLOW_NS;
    return next ? next : slow ? SLOW_NS : 0;
}

static void *
watcher(void *arg)
{
    uint64_t slow_at = 0;
    sigset_t all;

    (void)arg;
    elftrans_signal_stack();
    sigfillset(&all);
    pthread_sigmask(SIG_BLOCK, &all, NULL);
    for (;;) {
        struct kevent ev;
        struct timespec wait;
        uint64_t ns;
        int n;

        pthread_mutex_lock(&lock);
        ns = overdue(&slow_at);
        pthread_mutex_unlock(&lock);
        wait.tv_sec = (time_t)(ns / 1000000000), wait.tv_nsec = (long)(ns % 1000000000);
        n = kevent(queue, NULL, 0, &ev, 1, ns ? &wait : NULL);
        // EVFILT_USER only wakes it
        if (n == 1 && ev.filter == EVFILT_VNODE) {
            pthread_mutex_lock(&lock);
            happened(&ev);
            pthread_mutex_unlock(&lock);
        }
    }
    return NULL;
}

// lock held
static int
start(void)
{
    pthread_t thread;
    struct kevent ev;

    if (queue >= 0)
        return 0;
    if ((queue = kqueue()) < 0)
        return -1;
    queue = fds_hide(queue);
    EV_SET(&ev, 1, EVFILT_USER, EV_ADD | EV_CLEAR, 0, 0, NULL);
    kevent(queue, &ev, 1, NULL, 0, NULL);
    if (pthread_create(&thread, NULL, watcher, NULL)) {
        close(queue);
        queue = -1;
        return -1;
    }
    pthread_detach(thread);
    return 0;
}

// other is the hidden end of the socket pair the guest reads
void *
inotify_new(int other)
{
    Inotify *in = calloc(1, sizeof(*in));

    if (!in)
        return NULL;
    in->other = other, in->next_wd = 1;
    pthread_mutex_lock(&lock);
    in->next = instances, instances = in;
    pthread_mutex_unlock(&lock);
    return in;
}

void
inotify_free(void *instance)
{
    Inotify *in = instance;

    pthread_mutex_lock(&lock);
    for (Inotify **link = &instances; *link; link = &(*link)->next)
        if (*link == in) {
            *link = in->next;
            break;
        }
    while (in->watches)
        watch_free(in, in->watches);
    pthread_mutex_unlock(&lock);
    free(in);
}

long
inotify_add(void *instance, const char *path, uint32_t mask)
{
    Inotify *in = instance;
    struct stat st;
    Watch *w;
    long wd;
    int fd;

    if (!(mask & IN_ALL) || ((mask & IN_MASK_ADD) && (mask & IN_MASK_CREATE)))
        return -22;
    // a watch needs read permission, which O_EVTONLY asks for too
    fd = open(path, O_EVTONLY | O_CLOEXEC | O_NONBLOCK | (mask & IN_DONT_FOLLOW ? O_SYMLINK : 0));
    if (fd < 0)
        return -linux_error(errno);
    if (fstat(fd, &st) || ((mask & IN_ONLYDIR) && !S_ISDIR(st.st_mode))) {
        close(fd);
        return -20;
    }
    if (S_ISDIR(st.st_mode)) {
        // its names are looked up from the descriptor
        close(fd);
        if ((fd = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC)) < 0)
            return -linux_error(errno);
    }
    pthread_mutex_lock(&lock);
    for (w = in->watches; w && (w->ino != st.st_ino || w->dev != st.st_dev); w = w->next)
        ;
    if (w) {
        close(fd);
        wd = mask & IN_MASK_CREATE ? -17 : w->wd;
        if (wd > 0) {
            w->mask = mask & IN_MASK_ADD ? w->mask | mask : mask;
            for (unsigned i = 0; i < w->count; i++)
                entry_listen(w, &w->entries[i]);
        }
    } else if (watches >= INOTIFY_WATCHES) {
        close(fd);
        wd = -28;
    } else if (start() || !(w = calloc(1, sizeof(*w)))) {
        close(fd);
        wd = -12;
    } else {
        w->fd = fds_hide(fd);
        fcntl(w->fd, F_SETFD, FD_CLOEXEC);
        w->wd = in->next_wd++, w->mask = mask, w->directory = S_ISDIR(st.st_mode);
        w->dev = st.st_dev, w->ino = st.st_ino;
        w->self.mode = st.st_mode, w->self.fd = -1;
        w->next = in->watches, in->watches = w;
        watches++;
        // watched first, then listed: what changes in between is found by the comparison
        listen_to(w->fd, w);
        wd = w->wd;
        if (w->directory) {
            int listed = list(w, &w->entries), error = errno;
            w->count = listed < 0 ? 0 : (unsigned)listed;
            for (unsigned i = 0; i < w->count; i++)
                entry_listen(w, &w->entries[i]);
            if (listed < 0) {
                watch_free(in, w);
                wd = -linux_error(error);
            }
        }
    }
    if (wd > 0) {
        // the watcher counts its waits anew
        struct kevent ev;
        EV_SET(&ev, 1, EVFILT_USER, 0, NOTE_TRIGGER, 0, NULL);
        kevent(queue, &ev, 1, NULL, 0, NULL);
    }
    pthread_mutex_unlock(&lock);
    return wd;
}

long
inotify_remove(void *instance, int wd)
{
    Inotify *in = instance;
    long result = -22;

    pthread_mutex_lock(&lock);
    for (Watch *w = in->watches; w; w = w->next)
        if (w->wd == wd) {
            put(in, wd, IN_IGNORED, 0, NULL);
            watch_free(in, w);
            result = 0;
            break;
        }
    pthread_mutex_unlock(&lock);
    return result;
}

// as many whole records as fit
long
inotify_read(int fd, void *buffer, size_t size)
{
    char record[sizeof(Record) + 272];
    size_t used = 0;

    for (;;) {
        ssize_t n = recv(fd, record, sizeof(record), MSG_PEEK | (used ? MSG_DONTWAIT : 0));

        if (n < 0)
            return used ? (long)used : -linux_error(errno);
        if ((size_t)n > size - used)
            return used ? (long)used : -22;
        n = recv(fd, (char *)buffer + used, size - used, MSG_DONTWAIT);
        // another reader was faster
        if (n < 0 && errno == EAGAIN && !used)
            continue;
        if (n <= 0)
            return used ? (long)used : n < 0 ? -linux_error(errno) : 0;
        used += (size_t)n;
    }
}

// kqueue and thread stay with the parent, which goes on telling both: a child's own come with its next watch
void
inotify_fork_child(void)
{
    pthread_mutex_init(&lock, NULL);
    queue = -1;
}
