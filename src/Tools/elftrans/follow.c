// follow.c - private mappings of a memfd that still show what is written to it, as Linux's do until the program writes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include "elftrans.h"
#include <errno.h>
#include <fcntl.h>
#include <mach/mach_vm.h>
#include <stdatomic.h>
#include <string.h>
#include <sys/mman.h>

// Darwin keeps the old contents for a private mapping once the file changes. Wine's programs map the state its server
// shares with them that way, and never see it change. While such a mapping can't be written it is a shared one here, and
// a private copy again before the program may write to it. A second, shared mapping is what it is made from

typedef struct {
    uintptr_t at, alias;
    size_t length;
    uint32_t object;
    int shared;
} Followed;

static Followed *followed;
static unsigned room;
static _Atomic unsigned count;
// taken after sites_lock or a 32-bit guest's space_lock, which a fork holds both of
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

// whether all of it is one object still. Its first write to a page gives a private mapping another
static int
unwritten(const Followed *f)
{
    for (mach_vm_address_t at = f->at; at < f->at + f->length;) {
        mach_vm_address_t start = at;
        mach_vm_size_t size = 0;
        natural_t depth = 0;
        vm_region_submap_short_info_data_64_t info;
        mach_msg_type_number_t n = VM_REGION_SUBMAP_SHORT_INFO_COUNT_64;

        if (mach_vm_region_recurse(mach_task_self(), &start, &size, &depth, (vm_region_recurse_info_t)&info, &n) !=
                KERN_SUCCESS || start > at || info.object_id != f->object)
            return 0;
        at = start + size;
    }
    return 1;
}

static void
note_object(Followed *f)
{
    mach_vm_address_t start = f->at;
    mach_vm_size_t size = 0;
    natural_t depth = 0;
    vm_region_submap_short_info_data_64_t info;
    mach_msg_type_number_t n = VM_REGION_SUBMAP_SHORT_INFO_COUNT_64;

    f->object = mach_vm_region_recurse(mach_task_self(), &start, &size, &depth, (vm_region_recurse_info_t)&info, &n) ==
        KERN_SUCCESS ? info.object_id : 0;
}

// the shared mapping in its place, or a private copy of it
static int
replace(Followed *f, int copy)
{
    mach_vm_address_t at = f->at;
    vm_prot_t current, maximum;

    if (mach_vm_remap(mach_task_self(), &at, f->length, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(),
            f->alias, copy, &current, &maximum, copy ? VM_INHERIT_COPY : VM_INHERIT_SHARE) != KERN_SUCCESS)
        return -1;
    f->shared = !copy;
    if (copy)
        note_object(f);
    return 0;
}

// room for one more. A program of Wine's has a few dozen of them, a game a lot more
static int
grow(void)
{
    if (atomic_load(&count) < room)
        return 0;
    size_t size = room ? 2 * room * sizeof(Followed) : round_up(1);
    Followed *more = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    if (more == MAP_FAILED)
        return -1;
    if (room) {
        memcpy(more, followed, room * sizeof(Followed));
        munmap(followed, round_up(room * sizeof(Followed)));
    }
    followed = more, room = (unsigned)(size / sizeof(Followed));
    return 0;
}

static void
forget(unsigned i)
{
    munmap((void *)followed[i].alias, followed[i].length);
    followed[i] = followed[atomic_fetch_sub(&count, 1) - 1];
}

// fd was mapped private at [at, at + length)
void
follow_mapped(uintptr_t at, size_t length, int prot, int fd, off_t offset)
{
    char path[PATH_MAX];

    length = round_up(length);
    if ((prot & PROT_EXEC) || fcntl(fd, F_GETPATH, path) || !strstr(path, "/elftrans-memfd-"))
        return;
    pthread_mutex_lock(&lock);
    if (!grow()) {
        unsigned n = atomic_load(&count);
        void *alias = mmap(NULL, length, PROT_READ, MAP_SHARED, fd, offset);

        if (alias != MAP_FAILED) {
            Followed *f = &followed[n];

            *f = (Followed){ at, (uintptr_t)alias, length, 0, 0 };
            note_object(f);
            if (!(prot & PROT_WRITE) && !replace(f, 0))
                mprotect((void *)at, length, prot);
            atomic_store(&count, n + 1);
        }
    }
    pthread_mutex_unlock(&lock);
}

// before an mprotect
int
follow_protect(uintptr_t at, size_t length, int prot)
{
    int result = 0;

    if (!atomic_load(&count))
        return 0;
    length = round_up(length);
    pthread_mutex_lock(&lock);
    for (unsigned i = 0; i < atomic_load(&count); i++) {
        Followed *f = &followed[i];

        if (at >= f->at + f->length || f->at >= at + length)
            continue;
        if (f->shared && (prot & (PROT_WRITE | PROT_EXEC)))
            result |= replace(f, 1);
        else if (!f->shared && !(prot & (PROT_WRITE | PROT_EXEC)) && at <= f->at && at + length >= f->at + f->length &&
                unwritten(f))
            replace(f, 0);
    }
    pthread_mutex_unlock(&lock);
    return result;
}

// before anything else comes to be at [at, at + length). What is left of a mapping is an ordinary private one
void
follow_unmapped(uintptr_t at, size_t length)
{
    if (!atomic_load(&count))
        return;
    length = round_up(length);
    pthread_mutex_lock(&lock);
    for (unsigned i = 0; i < atomic_load(&count);) {
        Followed *f = &followed[i];

        if (at >= f->at + f->length || f->at >= at + length) {
            i++;
            continue;
        }
        if (f->shared && (at > f->at || at + length < f->at + f->length) && !replace(f, 1))
            mprotect((void *)f->at, f->length, PROT_READ);
        forget(i);
    }
    pthread_mutex_unlock(&lock);
}
