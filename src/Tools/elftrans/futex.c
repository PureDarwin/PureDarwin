// futex.c - Linux futexes: private words wait in this process's own lists, words in shared memory in the kernel's ulock
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _DARWIN_C_SOURCE
#include <errno.h>
#include <limits.h>
#include <os/lock.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include "elftrans.h"

// xnu's bsd/sys/ulock.h: compare the word and sleep, keyed by address or, SHARED, by the memory object behind it
#define UL_COMPARE_AND_WAIT 1
#define UL_COMPARE_AND_WAIT_SHARED 3
#define ULF_WAKE_ALL 0x100
#define ULF_NO_ERRNO 0x01000000
extern int __ulock_wait2(uint32_t operation, void *addr, uint64_t value, uint64_t timeout_ns, uint64_t value2);
extern int __ulock_wake(uint32_t operation, void *addr, uint64_t wake_value);

enum { WAITING, NOTIFIED, SIGNALLED };

typedef struct Bucket Bucket;
typedef struct Waiter {
    struct Waiter *next, **link;
    _Atomic(Bucket *) bucket;
    int *address;
    uint32_t bitset;
    // what the thread sleeps on: the waker unlinks the waiter first and stores here last, the stack it is on may
    // be gone right after
    _Atomic uint32_t word;
} Waiter;

struct Bucket {
    os_unfair_lock lock;
    Waiter *first, **last;
};

#define BUCKETS 256
static Bucket buckets[BUCKETS];
static __thread Waiter *current;

__attribute__((constructor)) static void
futex_init(void)
{
    for (unsigned i = 0; i < BUCKETS; i++) {
        buckets[i].lock = OS_UNFAIR_LOCK_INIT;
        buckets[i].first = NULL, buckets[i].last = &buckets[i].first;
    }
}

static Bucket *
bucket_of(const int *address)
{
    uint64_t h = ((uintptr_t)address >> 2) * UINT64_C(0x9e3779b97f4a7c15);

    return &buckets[h >> 56];
}

static void
enqueue(Bucket *b, Waiter *w)
{
    w->next = NULL, w->link = b->last;
    *b->last = w, b->last = &w->next;
    atomic_store(&w->bucket, b);
}

static void
dequeue(Bucket *b, Waiter *w)
{
    *w->link = w->next;
    if (w->next)
        w->next->link = w->link;
    else
        b->last = w->link;
}

static int
wake_locked(Bucket *b, int *address, int limit, uint32_t bitset)
{
    int woken = 0;

    for (Waiter *w = b->first, *next; w && woken < limit; w = next) {
        next = w->next;
        if (w->address != address || !(w->bitset & bitset))
            continue;
        dequeue(b, w);
        void *word = (void *)&w->word;
        atomic_store(&w->word, NOTIFIED);
        __ulock_wake(UL_COMPARE_AND_WAIT | ULF_NO_ERRNO, word, 0);
        woken++;
    }
    return woken;
}

static int
wake_private(int *address, int limit, uint32_t bitset)
{
    Bucket *b = bucket_of(address);

    os_unfair_lock_lock(&b->lock);
    int woken = wake_locked(b, address, limit, bitset);
    os_unfair_lock_unlock(&b->lock);
    return woken;
}

// takes the waiter off whatever list it is on now, a requeue may have moved it. 0 when a waker did already
static int
withdraw(Waiter *w)
{
    for (;;) {
        Bucket *b = atomic_load(&w->bucket);

        os_unfair_lock_lock(&b->lock);
        if (atomic_load(&w->bucket) != b) {
            os_unfair_lock_unlock(&b->lock);
            continue;
        }
        int still = atomic_load(&w->word) != NOTIFIED;
        if (still)
            dequeue(b, w);
        os_unfair_lock_unlock(&b->lock);
        return still;
    }
}

static uint64_t
now_ns(clockid_t clock)
{
    struct timespec ts;

    clock_gettime(clock, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

// sleeps until the waiter is notified, a signal wants this thread, or the deadline on clock passes (0: none)
static long
sleep_on(Waiter *w, clockid_t clock, uint64_t deadline)
{
    long result = 0;

    current = w;
    for (;;) {
        uint32_t word = atomic_load(&w->word);
        uint64_t left = 0;

        if (word == NOTIFIED)
            break;
        // a signal that came before current was set is still pending, one that comes later stores SIGNALLED
        if (word == SIGNALLED || signals_pending()) {
            result = -4;
            break;
        }
        if (deadline) {
            uint64_t now = now_ns(clock);
            if (now >= deadline) {
                result = -110;
                break;
            }
            left = deadline - now;
        }
        __ulock_wait2(UL_COMPARE_AND_WAIT | ULF_NO_ERRNO, (void *)&w->word, WAITING, left, 0);
    }
    current = NULL;
    if (result && !withdraw(w))
        result = 0;
    return result;
}

// from a signal handler on the waiting thread: its wait ends, even when the thread was only about to sleep
void
futex_signalled(void)
{
    uint32_t waiting = WAITING;

    if (current)
        atomic_compare_exchange_strong(&current->word, &waiting, SIGNALLED);
}

static long
wait_private(int *address, int value, uint32_t bitset, clockid_t clock, uint64_t deadline)
{
    Bucket *b = bucket_of(address);
    Waiter w = { .address = address, .bitset = bitset };

    os_unfair_lock_lock(&b->lock);
    if (__atomic_load_n(address, __ATOMIC_SEQ_CST) != value) {
        os_unfair_lock_unlock(&b->lock);
        return -11;
    }
    enqueue(b, &w);
    os_unfair_lock_unlock(&b->lock);
    return sleep_on(&w, clock, deadline);
}

// the mapping a vfork has marked for sharing, which is_shared must not take for a MAP_SHARED one: a thread asleep
// there is woken after the mark is gone. The turn is odd while there is one
static _Atomic uintptr_t lent_at, lent_end;
static _Atomic unsigned lent_turn;

// one fork at a time
void
futex_lend(uintptr_t at, size_t size)
{
    atomic_store(&lent_at, at);
    atomic_store(&lent_end, at + size);
    atomic_fetch_add(&lent_turn, 1);
}

// a word in memory other processes may map: mmap gives a MAP_SHARED mapping, and only that, share inheritance
static int
is_shared(const int *address)
{
    unsigned turn;
again:
    turn = atomic_load(&lent_turn);
    if ((turn & 1) && (uintptr_t)address >= atomic_load(&lent_at) && (uintptr_t)address < atomic_load(&lent_end))
        return 0;
    mach_vm_address_t at = (uintptr_t)address;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;

    if (mach_vm_region(mach_task_self(), &at, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count,
            &object) != KERN_SUCCESS)
        return 0;
    if (object != MACH_PORT_NULL)
        mach_port_deallocate(mach_task_self(), object);
    if (at > (uintptr_t)address || info.inheritance != VM_INHERIT_SHARE)
        return 0;
    if (atomic_load(&lent_turn) != turn)
        goto again;
    return 1;
}

static int
wake_shared(int *address, int limit)
{
    int woken = 0;

    if (limit == INT_MAX)
        return __ulock_wake(UL_COMPARE_AND_WAIT_SHARED | ULF_WAKE_ALL | ULF_NO_ERRNO, address, 0) >= 0;
    while (woken < limit && __ulock_wake(UL_COMPARE_AND_WAIT_SHARED | ULF_NO_ERRNO, address, 0) >= 0)
        woken++;
    return woken;
}

static long
wait_shared(int *address, int value, clockid_t clock, uint64_t deadline)
{
    for (;;) {
        uint64_t left = 0;

        if (__atomic_load_n((volatile int *)address, __ATOMIC_SEQ_CST) != value)
            return -11;
        if (signals_pending())
            return -4;
        if (deadline) {
            uint64_t now = now_ns(clock);
            if (now >= deadline)
                return -110;
            left = deadline - now;
        }
        int r = __ulock_wait2(UL_COMPARE_AND_WAIT_SHARED | ULF_NO_ERRNO, address, (uint32_t)value, left, 0);
        if (r >= 0)
            return 0;
        if (r == -EINTR)
            return -4;
        // the page was not resident (EFAULT) or the time is up: around again
        if (r != -EFAULT && r != -ETIMEDOUT)
            return -linux_error(-r);
    }
}

// FUTEX_WAKE_OP's operation on the second word and its comparison of the old value, as Linux encodes them
static int
wake_op(int *address2, uint32_t encoded)
{
    int op = (encoded >> 28) & 7, cmp = (encoded >> 24) & 15;
    int oparg = (int)((encoded << 8) >> 20), cmparg = (int)((encoded << 20) >> 20);
    int old, updated;

    // both arguments are 12-bit signed fields
    oparg = (oparg ^ 0x800) - 0x800, cmparg = (cmparg ^ 0x800) - 0x800;
    if ((encoded >> 31) & 1)
        oparg = (int)(1u << (oparg & 31));
    old = __atomic_load_n(address2, __ATOMIC_SEQ_CST);
    do {
        switch (op) {
        case 0: updated = oparg; break;
        case 1: updated = (int)((unsigned)old + (unsigned)oparg); break;
        case 2: updated = old | oparg; break;
        case 3: updated = old & ~oparg; break;
        case 4: updated = old ^ oparg; break;
        default: return -38;
        }
    } while (!__atomic_compare_exchange_n(address2, &old, updated, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST));
    switch (cmp) {
    case 0: return old == cmparg;
    case 1: return old != cmparg;
    case 2: return old < cmparg;
    case 3: return old <= cmparg;
    case 4: return old > cmparg;
    case 5: return old >= cmparg;
    default: return -38;
    }
}

static void
lock_two(Bucket *a, Bucket *b)
{
    os_unfair_lock_lock(a < b ? &a->lock : &b->lock);
    if (a != b)
        os_unfair_lock_lock(a < b ? &b->lock : &a->lock);
}

static void
unlock_two(Bucket *a, Bucket *b)
{
    os_unfair_lock_unlock(&a->lock);
    if (a != b)
        os_unfair_lock_unlock(&b->lock);
}

// REQUEUE and CMP_REQUEUE: wake some waiters and move others to the second word
static long
requeue(int *address, int *address2, int wake, int move, int compare, int expected)
{
    Bucket *a = bucket_of(address), *b = bucket_of(address2);
    int woken, moved = 0;

    lock_two(a, b);
    if (compare && __atomic_load_n(address, __ATOMIC_SEQ_CST) != expected) {
        unlock_two(a, b);
        return -11;
    }
    woken = wake_locked(a, address, wake, UINT32_MAX);
    for (Waiter *w = a->first, *next; w && moved < move; w = next) {
        next = w->next;
        if (w->address != address)
            continue;
        moved++;
        if (address == address2)
            continue;
        dequeue(a, w);
        w->address = address2;
        enqueue(b, w);
    }
    unlock_two(a, b);
    return woken + moved;
}

static int
has_waiters(Bucket *b, const int *address)
{
    for (Waiter *w = b->first; w; w = w->next)
        if (w->address == address)
            return 1;
    return 0;
}

// the priority-inheritance locks glibc's PTHREAD_PRIO_INHERIT mutexes use: the word holds the owner's tid,
// FUTEX_WAITERS (bit 31) while others sleep on it. No priority boosting, only the ownership protocol
static long
futex_pi(uint32_t *word, int command, int tid_arg, clockid_t clock, uint64_t deadline)
{
    const uint32_t waiters_bit = 0x80000000u, tid_mask = 0x3fffffffu, tid = (uint32_t)tid_arg;
    int *address = (int *)word;
    Bucket *b = bucket_of(address);

    for (;;) {
        os_unfair_lock_lock(&b->lock);
        uint32_t now = __atomic_load_n(word, __ATOMIC_SEQ_CST);

        if (command == 7) {
            long result = -1;
            if ((now & tid_mask) == tid) {
                __atomic_store_n(word, 0, __ATOMIC_SEQ_CST);
                wake_locked(b, address, 1, UINT32_MAX);
                result = 0;
            }
            os_unfair_lock_unlock(&b->lock);
            return result;
        }
        if ((now & tid_mask) == tid) {
            os_unfair_lock_unlock(&b->lock);
            return -35;
        }
        if ((now & tid_mask) == 0) {
            // free, the owner-died bit kept, and the waiters bit while anyone still sleeps
            uint32_t taken = tid | (now & 0x40000000u) | (has_waiters(b, address) ? waiters_bit : 0);
            int got = __atomic_compare_exchange_n(word, &now, taken, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
            os_unfair_lock_unlock(&b->lock);
            if (got)
                return 0;
            continue;
        }
        if (command == 8) {
            os_unfair_lock_unlock(&b->lock);
            return -11;
        }
        if (!(now & waiters_bit) &&
            !__atomic_compare_exchange_n(word, &now, now | waiters_bit, 0, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST)) {
            os_unfair_lock_unlock(&b->lock);
            continue;
        }
        Waiter w = { .address = address, .bitset = UINT32_MAX };
        enqueue(b, &w);
        os_unfair_lock_unlock(&b->lock);
        long slept = sleep_on(&w, clock, deadline);
        if (slept)
            return slept;
    }
}

// both kinds of waiter: a word in shared memory may have sleepers of either
void
futex_wake_all_kinds(int *address, int limit)
{
    if (wake_private(address, limit, UINT32_MAX) < limit && is_shared(address))
        wake_shared(address, limit);
}

long
linux_futex(int *address, int operation, int value, const struct timespec *timeout, uint32_t bitset, int *address2,
    int tid)
{
    int command = operation & 0x7f, val2 = (int)(intptr_t)timeout;
    // FUTEX_CLOCK_REALTIME, for the commands whose timeout is absolute: LOCK_PI's always is, on the realtime clock
    clockid_t clock = (operation & 0x100) || command == 6 ? CLOCK_REALTIME : CLOCK_MONOTONIC;
    uint64_t deadline = 0;

    if (operation & ~(0x7f | 0x80 | 0x100))
        return -38;
    if ((uintptr_t)address & 3)
        return -22;
    if ((command == 0 || command == 9 || command == 6) && timeout) {
        if (timeout->tv_sec < 0 || timeout->tv_nsec < 0 || timeout->tv_nsec >= 1000000000)
            return -22;
        // seconds past what 64 bits of nanoseconds hold are for ever
        if (timeout->tv_sec < 9000000000ll) {
            deadline = (uint64_t)timeout->tv_sec * 1000000000ull + (uint64_t)timeout->tv_nsec;
            if (command == 0)
                deadline += now_ns(clock);
            if (!deadline)
                deadline = 1;
        }
    }
    // no fault may come with a bucket's lock held
    if (command == 6 || command == 7 || command == 8)
        guest_writable(address, sizeof(*address));
    else if (command != 1 && command != 10)
        guest_readable(address, sizeof(*address));
    int shared = !(operation & 0x80) && command != 6 && command != 7 && command != 8 && is_shared(address);

    switch (command) {
    case 0:
        bitset = UINT32_MAX;
        // fall through
    case 9:
        if (!bitset)
            return -22;
        return shared ? wait_shared(address, value, clock, deadline) :
            wait_private(address, value, bitset, clock, deadline);
    case 1:
        bitset = UINT32_MAX;
        // fall through
    case 10:
        if (!bitset)
            return -22;
        // Linux wakes one for a count of 0 or less too
        if (value < 1)
            value = 1;
        // the kernel's shared waiters carry no bitset: a wake for some of the bits wakes them all, to look again
        return shared ? wake_shared(address, bitset == UINT32_MAX ? value : INT_MAX) :
            wake_private(address, value, bitset);
    case 3: case 4:
        if (value < 0 || val2 < 0)
            return -22;
        if (!shared)
            return requeue(address, address2, value, val2, command == 4, (int)bitset);
        // shared waiters cannot be moved, they wake and queue on the second word themselves
        if (command == 4 && __atomic_load_n(address, __ATOMIC_SEQ_CST) != (int)bitset)
            return -11;
        return wake_shared(address, value > INT_MAX - val2 ? INT_MAX : value + val2);
    case 5: {
        int pass = wake_op(address2, bitset), woken;

        if (pass < 0)
            return pass;
        woken = shared ? wake_shared(address, value) : wake_private(address, value, UINT32_MAX);
        if (pass)
            woken += shared ? wake_shared(address2, val2) : wake_private(address2, val2, UINT32_MAX);
        return woken;
    }
    case 6: case 7: case 8:
        return futex_pi((uint32_t *)address, command, tid, clock, deadline);
    default:
        return -38;
    }
}

// fork: no bucket may be half changed in the child, whose only thread waits on nothing
void
futex_fork_prepare(void)
{
    for (unsigned i = 0; i < BUCKETS; i++)
        os_unfair_lock_lock(&buckets[i].lock);
}

void
futex_fork_parent(void)
{
    for (unsigned i = BUCKETS; i-- > 0;)
        os_unfair_lock_unlock(&buckets[i].lock);
}

void
futex_fork_child(void)
{
    futex_init();
    current = NULL;
}
