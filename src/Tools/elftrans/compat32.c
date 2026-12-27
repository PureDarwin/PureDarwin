// compat32.c - 32-bit x86 Linux programs: a low address space, segments, the way in and out, and signal frames
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#define _XOPEN_SOURCE 700
#define _DARWIN_C_SOURCE
#include "elftrans.h"
#ifdef ELFTRANS_COMPAT32
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <ucontext.h>
#include <unistd.h>
#include <architecture/i386/table.h>
#include <i386/user_ldt.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include "compat32.h"

// The process stays a 64-bit one. The guest's code runs through a 32-bit code segment in the LDT, in the low 4 GB that
// elftrans's own image keeps free (__GUEST). An int 0x80 is an invalid instruction to the kernel in a 64-bit process,
// so every system call arrives as SIGILL, whoever wrote the code, and nothing has to be converted

uint8_t elftrans_guest32;
int compat32_exec_all;

// the selectors xnu gives a 64-bit process, and what the same segments are called on Linux
enum { HOST_CS = 0x2b, HOST_DS = 0x23, LINUX_CS = 0x23, LINUX_DS = 0x2b };
// Linux's three entries for thread pointers in the GDT, as a 64-bit kernel numbers them
enum { TLS_FIRST = 12, TLS_ENTRIES = 3 };

// ---- the low 4 GB: which pages the guest has. The rest stays reserved, so that nothing of the host's lands there

#define PAGES (GUEST_HI >> 12)
// the last page is never given out, the one before it has the signal return code
#define SPACE_TOP 0xffffe000UL
#define RETURN_PAGE 0xffffe000UL
static uint64_t used_pages[PAGES / 64];
static pthread_mutex_t space_lock = PTHREAD_MUTEX_INITIALIZER;

static int
page_used(uintptr_t at)
{
    return (used_pages[at >> 18] >> ((at >> 12) & 63)) & 1;
}

int
compat32_used(uintptr_t at)
{
    return at < GUEST_HI && page_used(at);
}

static void
mark(uintptr_t lo, uintptr_t hi, int on)
{
    for (; lo < hi; lo += 4096) {
        uint64_t bit = 1ULL << ((lo >> 12) & 63);

        if (on)
            used_pages[lo >> 18] |= bit;
        else
            used_pages[lo >> 18] &= ~bit;
    }
}

static int
range_is(uintptr_t lo, uintptr_t hi, int on)
{
    for (; lo < hi; lo += 4096)
        if (page_used(lo) != on)
            return 0;
    return 1;
}

// the first run of the guest's pages in a region of the kernel's, 0 when it has none there
int
compat32_region(uint64_t *at, uint64_t *size)
{
    uint64_t lo = *at, end = lo + *size, hi;

    if (end > GUEST_HI)
        end = GUEST_HI;
    while (lo < end && !page_used(lo))
        lo += (lo & 0x3ffff) || used_pages[lo >> 18] ? 4096 : 0x40000;
    if (lo >= end)
        return 0;
    for (hi = lo; hi < end && page_used(hi); hi += 4096) {
    }
    *at = lo, *size = hi - lo;
    return 1;
}

// the highest free range of that size, 0 for none
static uintptr_t
find_free(size_t length)
{
    size_t run = 0;

    for (uintptr_t at = SPACE_TOP; at > GUEST_LO;) {
        // whole words in use are passed over at once
        if (!(at & 0x3ffff) && used_pages[(at >> 18) - 1] == ~0ULL) {
            at -= 0x40000, run = 0;
            continue;
        }
        at -= 4096;
        run = page_used(at) ? 0 : run + 4096;
        if (run >= length)
            return at;
    }
    return 0;
}

static int
reserve(uintptr_t at, size_t length)
{
    return mmap((void *)at, length, PROT_NONE, MAP_PRIVATE | MAP_ANON | MAP_FIXED | MAP_NORESERVE, -1, 0) == MAP_FAILED;
}

// a range of the guest's own, at address when that is set
uintptr_t
compat32_take(uintptr_t address, size_t length)
{
    pthread_mutex_lock(&space_lock);
    if (!address)
        address = find_free(length);
    else if (address < GUEST_LO || length > SPACE_TOP - address || !range_is(address, address + length, 0))
        address = 0;
    if (address)
        mark(address, address + length, 1);
    pthread_mutex_unlock(&space_lock);
    return address;
}

long
compat32_give(uintptr_t at, size_t length)
{
    if ((at & 4095) || !length || at >= GUEST_HI || length > GUEST_HI - at)
        return -22;
    length = round_up(length);
    uintptr_t end = at + length;
    if (at < GUEST_LO)
        at = GUEST_LO;
    if (end > SPACE_TOP)
        end = SPACE_TOP;
    if (at >= end)
        return 0;
    pthread_mutex_lock(&space_lock);
    follow_unmapped(at, end - at);
    int failed = reserve(at, end - at);
    if (!failed)
        mark(at, end, 0);
    pthread_mutex_unlock(&space_lock);
    return failed ? -12 : 0;
}

long
compat32_mmap(uintptr_t at, size_t length, int prot, unsigned flags, int fd, uint64_t offset)
{
    int fixed = (flags & 0x100010) != 0, taken = 1;

    // private or shared, MAP_FIXED_NOREPLACE, MAP_FIXED and MAP_ANONYMOUS, the rest are hints: GROWSDOWN, DENYWRITE,
    // EXECUTABLE, LOCKED, NORESERVE, POPULATE, NONBLOCK, STACK and 32BIT
    if (!length || (flags & ~0x13f973U) || !(flags & 3) || (flags & 3) == 3)
        return -22;
    if (length > SPACE_TOP)
        return -12;
    length = round_up(length);
    if (fixed && (at & 4095))
        return -22;
    int asked = prot;
    if (compat32_exec_all && (prot & PROT_READ))
        prot |= PROT_EXEC;
    pthread_mutex_lock(&space_lock);
    if (fixed) {
        if (at < GUEST_LO || at > SPACE_TOP || length > SPACE_TOP - at) {
            pthread_mutex_unlock(&space_lock);
            return at < GUEST_LO ? -1 : -12;
        }
        taken = range_is(at, at + length, 0);
        if ((flags & 0x100000) && !taken) {
            pthread_mutex_unlock(&space_lock);
            return -17;
        }
    } else {
        at = round_down(at);
        if (at < GUEST_LO || at > SPACE_TOP || length > SPACE_TOP - at || !range_is(at, at + length, 0))
            at = find_free(length);
        if (!at) {
            pthread_mutex_unlock(&space_lock);
            return -12;
        }
    }
    // not through sys_mmap, whose lock a fork takes before this one. There are no converted sites to keep here
    long result = (long)at;
    if (fixed)
        follow_unmapped(at, length);
    if (elftrans_mmap((void *)at, length, prot, ((flags & 3) == 1 ? MAP_SHARED : MAP_PRIVATE) | (flags & 0x20 ? MAP_ANON : 0) | MAP_FIXED,
            flags & 0x20 ? -1 : fd, flags & 0x20 ? 0 : (off_t)offset) != MAP_FAILED) {
        mark(at, at + length, 1);
        if ((flags & 0x23) == 2) {
            // the code here is never changed, so what may run can follow its file too. Wine makes all of a program
            // executable once it loads a library without the no-execute flag
            follow_mapped(at, length, asked & ~PROT_EXEC, fd, (off_t)offset);
            if (prot & PROT_EXEC)
                mprotect((void *)at, length, prot);
        }
    } else {
        result = -linux_error(errno);
        if (taken)
            reserve(at, length);
    }
    pthread_mutex_unlock(&space_lock);
    return result;
}

long
compat32_mprotect(uintptr_t at, size_t length, int prot)
{
    if (at & 4095)
        return -22;
    if (!length)
        return 0;
    if (length > GUEST_HI - at)
        return -12;
    length = round_up(length);
    // PROT_GROWSDOWN and PROT_GROWSUP are for stacks that grow, none does here
    prot &= ~0x03000000;
    int asked = prot;
    if (compat32_exec_all && (prot & PROT_READ))
        prot |= PROT_EXEC;
    pthread_mutex_lock(&space_lock);
    long result = !range_is(at, at + length, 1) || follow_protect(at, length, asked & ~PROT_EXEC) ? -12 : mprotect((void *)at, length, prot) ? -linux_error(errno) : 0;
    pthread_mutex_unlock(&space_lock);
    return result;
}

// MREMAP_MAYMOVE 1, MREMAP_FIXED 2. The pages themselves move, a shared mapping stays shared
long
compat32_mremap(uintptr_t old, size_t old_size, size_t new_size, unsigned flags, uintptr_t wanted)
{
    vm_prot_t current, maximum;
    long result = -12;

    if ((old & 4095) || !new_size || !old_size || (flags & ~3U) || flags == 2 || ((flags & 2) && (wanted & 4095)))
        return -22;
    if (new_size > SPACE_TOP || old_size > SPACE_TOP)
        return -12;
    if (old < GUEST_LO || old >= SPACE_TOP)
        return -14;
    old_size = round_up(old_size), new_size = round_up(new_size);
    if (old_size > SPACE_TOP - old)
        return -14;
    if ((flags & 2) && (wanted < GUEST_LO || wanted >= SPACE_TOP || new_size > SPACE_TOP - wanted ||
            (wanted < old + old_size && old < wanted + new_size)))
        return -22;
    pthread_mutex_lock(&space_lock);
    if (!range_is(old, old + old_size, 1)) {
        result = -14;
        goto done;
    }
    // an ordinary private mapping from here on
    follow_protect(old, old_size, PROT_READ | PROT_WRITE);
    follow_unmapped(old, old_size);
    if (flags & 2)
        follow_unmapped(wanted, new_size);
    if (new_size < old_size && !reserve(old + new_size, old_size - new_size))
        mark(old + new_size, old + old_size, 0), old_size = new_size;
    if (new_size == old_size && !(flags & 2)) {
        result = (long)old;
        goto done;
    }

    // the protection it has, for the pages it gains
    mach_vm_address_t region = old;
    mach_vm_size_t region_size = 0;
    vm_region_basic_info_data_64_t info;
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    int prot = PROT_READ | PROT_WRITE;
    if (mach_vm_region(mach_task_self(), &region, &region_size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &count,
            &object) == KERN_SUCCESS && region <= old)
        prot = info.protection & (PROT_READ | PROT_WRITE | PROT_EXEC);
    if (object != MACH_PORT_NULL)
        mach_port_deallocate(mach_task_self(), object);

    uintptr_t at = old;
    if (flags & 2)
        at = wanted;
    else if (new_size > SPACE_TOP - old || !range_is(old + old_size, old + new_size, 0))
        at = flags & 1 ? find_free(new_size) : 0;
    if (!at)
        goto done;
    if (new_size > old_size && mmap((void *)(at + old_size), new_size - old_size, prot, MAP_PRIVATE | MAP_ANON | MAP_FIXED,
            -1, 0) == MAP_FAILED)
        goto done;
    if (at != old) {
        mach_vm_address_t to = at;

        if (mach_vm_remap(mach_task_self(), &to, old_size, 0, VM_FLAGS_FIXED | VM_FLAGS_OVERWRITE, mach_task_self(), old,
                FALSE, &current, &maximum, VM_INHERIT_COPY) != KERN_SUCCESS) {
            reserve(at, new_size);
            mark(at, at + new_size, 0);
            goto done;
        }
        if (!reserve(old, old_size))
            mark(old, old + old_size, 0);
    }
    mark(at, at + new_size, 1);
    result = (long)at;
done:
    pthread_mutex_unlock(&space_lock);
    return result;
}

static uintptr_t brk_start, brk_now;

long
compat32_brk(uintptr_t wanted)
{
    uintptr_t from, to;

    pthread_mutex_lock(&space_lock);
    from = round_up(brk_now), to = round_up(wanted);
    if (wanted >= brk_start && wanted < SPACE_TOP) {
        if (to < from && !reserve(to, from - to))
            mark(to, from, 0), brk_now = wanted;
        else if (to == from)
            brk_now = wanted;
        else if (to > from && range_is(from, to, 0) && mmap((void *)from, to - from,
                PROT_READ | PROT_WRITE | (compat32_exec_all ? PROT_EXEC : 0), MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) !=
                MAP_FAILED)
            mark(from, to, 1), brk_now = wanted;
    }
    long result = (long)brk_now;
    pthread_mutex_unlock(&space_lock);
    return result;
}

// ---- segments

#define SLOT_FIRST 16
#define SLOTS 4096
static uint64_t used_slots[SLOTS / 64];
static pthread_mutex_t slots_lock = PTHREAD_MUTEX_INITIALIZER;
static uint16_t code_selector;
static __thread Compat32Tls tls;
// one per thread: the guest's registers and vector state while it is in the host, and below them the stack the way in
// starts on. The guest's own stack may be any size
static __thread GuestRegs *frame;
static __thread char *frame_at;

static uint16_t
slot_selector(int slot)
{
    return slot ? (uint16_t)(slot << 3 | 7) : 0;
}

static int
slot_take(void)
{
    int found = 0;

    pthread_mutex_lock(&slots_lock);
    for (int i = SLOT_FIRST; i < SLOTS && !found; i++)
        if (!((used_slots[i / 64] >> (i % 64)) & 1))
            used_slots[i / 64] |= 1ULL << (i % 64), found = i;
    pthread_mutex_unlock(&slots_lock);
    return found;
}

static void
slot_give(int slot)
{
    pthread_mutex_lock(&slots_lock);
    used_slots[slot / 64] &= ~(1ULL << (slot % 64));
    pthread_mutex_unlock(&slots_lock);
}

static int
slot_set(int slot, uint32_t base, uint32_t limit, unsigned access, unsigned flags)
{
    uint64_t descriptor = (limit & 0xffff) | (uint64_t)(base & 0xffffff) << 16 | (uint64_t)access << 40 |
        (uint64_t)((limit >> 16) & 0xf) << 48 | (uint64_t)flags << 52 | (uint64_t)(base >> 24) << 56;

    return i386_set_ldt(slot, (const union ldt_entry *)(const void *)&descriptor, 1) < 0 ? -1 : 0;
}

// what a user_desc holds that asks for an empty entry, both forms
static int
desc_empty(const LinuxUserDesc *d)
{
    return !d->base && !d->limit && ((d->flags & 0x7f) == 0x28 || !(d->flags & 0x7f));
}

// seg_32bit 1, contents 6, read_exec_only 8, limit_in_pages 16, seg_not_present 32
static long
desc_load(int slot, const LinuxUserDesc *d)
{
    unsigned contents = (d->flags >> 1) & 3, access = 0xf1 | contents << 2 | (d->flags & 8 ? 0 : 2);

    if (contents > 1 || (d->flags & 32))
        return -22;
    return slot_set(slot, d->base, d->limit, access, (d->flags & 1 ? 4 : 0) | (d->flags & 16 ? 8 : 0)) ? -12 : 0;
}

// the entry a number stands for: Linux's own, or the slot of one, which a program reads from %gs
static int
tls_index(const Compat32Tls *t, uint32_t number)
{
    if (number >= TLS_FIRST && number < TLS_FIRST + TLS_ENTRIES)
        return (int)number - TLS_FIRST;
    for (int i = 0; i < TLS_ENTRIES; i++)
        if (t->slot[i] && (uint32_t)t->slot[i] == number)
            return i;
    return -1;
}

static long
tls_set(Compat32Tls *t, int index, const LinuxUserDesc *d)
{
    if (desc_empty(d)) {
        // a selector of nothing would fault on the way out
        if (t == &tls && frame && t->slot[index]) {
            if (frame->fs == slot_selector(t->slot[index]))
                frame->fs = 0;
            if (frame->gs_selector == slot_selector(t->slot[index]))
                frame->gs_selector = 0;
        }
        if (t->slot[index])
            slot_give(t->slot[index]);
        t->slot[index] = 0;
        return 0;
    }
    int slot = t->slot[index] ? t->slot[index] : slot_take();
    if (!slot)
        return -12;
    long error = desc_load(slot, d);
    if (error) {
        if (!t->slot[index])
            slot_give(slot);
        return error;
    }
    t->slot[index] = slot, t->desc[index] = *d;
    return 0;
}

long
compat32_set_thread_area(LinuxUserDesc *d)
{
    LinuxUserDesc copy = *d;
    int index = -1;

    if (copy.entry == 0xffffffff) {
        for (int i = 0; i < TLS_ENTRIES && index < 0; i++)
            if (!tls.slot[i])
                index = i;
        if (index < 0)
            return -3;
        guest_writable(d, sizeof(*d));
    } else if ((index = tls_index(&tls, copy.entry)) < 0) {
        return -22;
    }
    long result = tls_set(&tls, index, &copy);
    if (!result && copy.entry == 0xffffffff)
        d->entry = (uint32_t)(TLS_FIRST + index);
    return result;
}

long
compat32_get_thread_area(LinuxUserDesc *d)
{
    int index = tls_index(&tls, d->entry);
    uint32_t entry = d->entry;

    if (index < 0)
        return -22;
    if (tls.slot[index])
        *d = tls.desc[index];
    else
        *d = (LinuxUserDesc){ .flags = 0x28 };
    d->entry = entry;
    return 0;
}

// a new thread's entries: copies of its maker's, one of them replaced by CLONE_SETTLS. Its %fs and %gs name its own
void *
compat32_tls_clone(GuestRegs *child, const LinuxUserDesc *d, long *error)
{
    Compat32Tls *t = calloc(1, sizeof(*t));

    *error = t ? 0 : -12;
    int set = !d ? -1 : tls_index(&tls, d->entry);
    if (t && d && set < 0)
        *error = -22;
    for (int i = 0; i < TLS_ENTRIES && !*error; i++) {
        if (i == set)
            *error = tls_set(t, i, d);
        else if (tls.slot[i])
            *error = tls_set(t, i, &tls.desc[i]);
        if (tls.slot[i] && child->fs == slot_selector(tls.slot[i]))
            child->fs = slot_selector(t->slot[i]);
        if (tls.slot[i] && child->gs_selector == slot_selector(tls.slot[i]))
            child->gs_selector = slot_selector(t->slot[i]);
    }
    if (*error) {
        compat32_tls_free(t);
        return NULL;
    }
    return t;
}

void
compat32_tls_free(void *made)
{
    Compat32Tls *t = made;

    for (int i = 0; t && i < TLS_ENTRIES; i++)
        if (t->slot[i])
            slot_give(t->slot[i]);
    free(t);
}

// a selector as the guest writes it, -1 when Linux has none like it
static int
selector_in(uint32_t selector, int code)
{
    selector &= 0xffff;
    if (selector < 4)
        return code ? -1 : 0;
    if (selector == LINUX_CS || selector == code_selector)
        return code || selector == code_selector ? code_selector : HOST_DS;
    if (code)
        return -1;
    if (selector == LINUX_DS)
        return HOST_DS;
    for (int i = 0; i < TLS_ENTRIES; i++)
        if (tls.slot[i] && ((selector | 3) == ((TLS_FIRST + (unsigned)i) << 3 | 3) || selector == slot_selector(tls.slot[i])))
            return slot_selector(tls.slot[i]);
    return -1;
}

static uint16_t
selector_out(uint16_t selector)
{
    if (selector == code_selector)
        return LINUX_CS;
    if (selector == HOST_DS)
        return LINUX_DS;
    for (int i = 0; i < TLS_ENTRIES; i++)
        if (selector && selector == slot_selector(tls.slot[i]))
            return (uint16_t)((TLS_FIRST + i) << 3 | 3);
    return selector;
}

// ---- the way in and out

#define FRAME_SIZE 65536UL

static int
frame_make(void)
{
    if (frame)
        return 0;
    char *at = mmap(NULL, FRAME_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (at == MAP_FAILED)
        return -1;
    frame_at = at;
    frame = (GuestRegs *)(((uintptr_t)at + FRAME_SIZE - sizeof(GuestRegs)) & ~(uintptr_t)63);
    return 0;
}

int
compat32_thread_start(void *made)
{
    Compat32Tls *t = made;

    if (t)
        tls = *t;
    free(t);
    return frame_make();
}

void
compat32_thread_end(void)
{
    for (int i = 0; i < TLS_ENTRIES; i++)
        if (tls.slot[i])
            slot_give(tls.slot[i]);
    if (frame)
        munmap(frame_at, FRAME_SIZE);
    frame = NULL;
}

void
compat32_fork_prepare(void)
{
    pthread_mutex_lock(&space_lock);
    pthread_mutex_lock(&slots_lock);
}

// the child has one thread, whose entries are the only ones left
void
compat32_fork_done(int child)
{
    if (child) {
        memset(used_slots, 0, sizeof(used_slots));
        used_slots[(code_selector >> 3) / 64] |= 1ULL << ((code_selector >> 3) % 64);
        for (int i = 0; i < TLS_ENTRIES; i++)
            if (tls.slot[i])
                used_slots[tls.slot[i] / 64] |= 1ULL << (tls.slot[i] % 64);
    }
    pthread_mutex_unlock(&slots_lock);
    pthread_mutex_unlock(&space_lock);
}

void elftrans_entry32(void);

// The guest has no thread pointer of the host's: with a base of zero there the kernel keeps %gs as the guest loaded it
// (idt64.s, L_restore_gs). It goes to zero last on the way out, and the signal return puts the host's back on the way in
__asm__(
    ".text\n"
    ".globl _elftrans_entry32\n"
    "_elftrans_entry32:\n"
    "    movq 168(%rbx), %rax\n"
    "    movq $0, 16(%rax)\n"
    "    jmp _elftrans_entry_saved\n"
    ".globl _elftrans_restore32\n"
    "_elftrans_restore32:\n"
    "    movq 168(%rdi), %rax\n"
    "    movq $1, 16(%rax)\n"
    "    movq %rdi, %rbx\n"
    "    xorl %edi, %edi\n"
    "    movl $0x3000003, %eax\n"
    "    syscall\n"
    "    movq %rbx, %rdi\n"
    "    movl 128(%rdi), %eax\n"
    "    movq %rax, 176(%rdi)\n"
    "    movzwl 216(%rdi), %eax\n"
    "    movq %rax, 184(%rdi)\n"
    "    movl 136(%rdi), %eax\n"
    "    movq %rax, 192(%rdi)\n"
    "    movl 56(%rdi), %eax\n"
    "    movq %rax, 200(%rdi)\n"
    "    movzwl 218(%rdi), %eax\n"
    "    movq %rax, 208(%rdi)\n"
    "    movw 220(%rdi), %ds\n"
    "    movw 222(%rdi), %es\n"
    "    movw 224(%rdi), %fs\n"
    "    movw 226(%rdi), %gs\n"
    "    movl 0(%rdi), %eax\n"
    "    movl 8(%rdi), %ebx\n"
    "    movl 16(%rdi), %ecx\n"
    "    movl 24(%rdi), %edx\n"
    "    movl 32(%rdi), %esi\n"
    "    movl 48(%rdi), %ebp\n"
    "    leaq 176(%rdi), %rsp\n"
    "    movl 40(%rdi), %edi\n"
    "    iretq\n");
_Static_assert(offsetof(GuestRegs, cs) == 216 && offsetof(GuestRegs, ss) == 218 && offsetof(GuestRegs, ds) == 220 &&
    offsetof(GuestRegs, es) == 222 && offsetof(GuestRegs, fs) == 224 && offsetof(GuestRegs, gs_selector) == 226,
    "elftrans_restore32 offsets");

// from a signal handler that interrupted the guest: the thread goes on at elftrans_entry32
void
compat32_divert(void *context, uint64_t kind)
{
    ucontext_t *uc = context;
    _STRUCT_X86_THREAD_FULL_STATE64 *f = (_STRUCT_X86_THREAD_FULL_STATE64 *)&uc->uc_mcontext->__ss;
    _STRUCT_X86_THREAD_STATE64 *s = &f->__ss64;
    GuestRegs *g = frame;
    uintptr_t area = ((uintptr_t)g - xsave_size) & ~(uintptr_t)63;

    memset(g, 0, sizeof(*g));
    g->rax = (uint32_t)s->__rax, g->rbx = (uint32_t)s->__rbx, g->rcx = (uint32_t)s->__rcx, g->rdx = (uint32_t)s->__rdx;
    g->rsi = (uint32_t)s->__rsi, g->rdi = (uint32_t)s->__rdi, g->rbp = (uint32_t)s->__rbp, g->rsp = (uint32_t)s->__rsp;
    g->rip = (uint32_t)s->__rip, g->rflags = (uint32_t)s->__rflags;
    g->cs = (uint16_t)s->__cs, g->ss = (uint16_t)f->__ss, g->ds = (uint16_t)f->__ds, g->es = (uint16_t)f->__es;
    g->fs = (uint16_t)s->__fs, g->gs_selector = (uint16_t)s->__gs;
    g->xsave = area, g->kind = kind, g->orig_rax = g->rax, g->gs = elftrans_gs_block();
    // XRSTOR wants the reserved header bytes zero, XSAVE leaves them
    memset((void *)(area + 512), 0, 64);

    s->__rbx = (uintptr_t)g, s->__rsp = area, s->__rip = (uintptr_t)elftrans_entry32;
    s->__rflags &= ~0x500ULL;
    s->__cs = HOST_CS, f->__ss = HOST_DS, s->__fs = 0, s->__gs = 0, f->__gsbase = g->gs->host;
}

// 32-bit addressing: where a ModRM byte's operand is in memory, and how many bytes describe it
static uint32_t
operand_address(const uint8_t *p, const _STRUCT_X86_THREAD_STATE64 *s, unsigned *length)
{
    const uint64_t registers[8] = { s->__rax, s->__rcx, s->__rdx, s->__rbx, s->__rsp, s->__rbp, s->__rsi, s->__rdi };
    unsigned mode = p[0] >> 6, base = p[0] & 7, n = 1;
    uint32_t at = 0;
    int32_t wide;

    if (base == 4) {
        unsigned index = (p[1] >> 3) & 7;

        base = p[1] & 7, n = 2;
        if (index != 4)
            at = (uint32_t)registers[index] << (p[1] >> 6);
    }
    if (base == 5 && !mode)
        mode = 2;
    else
        at += (uint32_t)registers[base];
    if (mode == 1)
        at += (uint32_t)(int32_t)(int8_t)p[n], n += 1;
    if (mode == 2)
        memcpy(&wide, p + n, 4), at += (uint32_t)wide, n += 4;
    *length = n;
    return at;
}

// a load of a selector that has another number here: a thread pointer's from set_thread_area, or a far jump to Linux's
// code segment. Done as the guest meant it, 0 when it is a fault on Linux too
static int
selector_load(_STRUCT_X86_THREAD_FULL_STATE64 *f)
{
    _STRUCT_X86_THREAD_STATE64 *s = &f->__ss64;
    const uint8_t *start = (const uint8_t *)(uintptr_t)(uint32_t)s->__rip, *p = start;
    unsigned length = 0;
    uint32_t selector;
    int wide = 1, target, real;

    for (; *p == 0x66 || *p == 0x2e || *p == 0x3e || *p == 0x26 || *p == 0x36; p++)
        if (*p == 0x66)
            wide = 0;
    if (*p == 0x8e) {
        // mov to a segment register
        const uint64_t registers[8] = { s->__rax, s->__rcx, s->__rdx, s->__rbx, s->__rsp, s->__rbp, s->__rsi, s->__rdi };

        target = (p[1] >> 3) & 7;
        if (p[1] >> 6 == 3)
            selector = (uint16_t)registers[p[1] & 7], length = 1;
        else
            selector = *(const uint16_t *)(uintptr_t)operand_address(p + 1, s, &length);
        p += 1 + length;
    } else if (*p == 0x07 || *p == 0x17 || *p == 0x1f || (*p == 0x0f && (p[1] == 0xa1 || p[1] == 0xa9))) {
        // pop
        target = *p == 0x07 ? 0 : *p == 0x17 ? 2 : *p == 0x1f ? 3 : p[1] == 0xa1 ? 4 : 5;
        p += *p == 0x0f ? 2 : 1;
        selector = *(const uint16_t *)(uintptr_t)(uint32_t)s->__rsp;
        if ((real = selector_in(selector, 0)) < 0)
            return 0;
        s->__rsp += wide ? 4 : 2;
    } else if (wide && (*p == 0xea || *p == 0xcb || (*p == 0xff && ((p[1] >> 3) & 7) == 5 && p[1] >> 6 != 3))) {
        // jump far, to an address in the code or in memory, and return far
        uint32_t from = *p == 0xea ? (uint32_t)(uintptr_t)(p + 1) : *p == 0xcb ? (uint32_t)s->__rsp :
            operand_address(p + 1, s, &length);

        if ((real = selector_in(*(const uint16_t *)(uintptr_t)(from + 4), 1)) < 0)
            return 0;
        if (*p == 0xcb)
            s->__rsp += 8;
        s->__rip = *(const uint32_t *)(uintptr_t)from, s->__cs = (unsigned)real;
        return 1;
    } else if (wide && *p == 0xcf) {
        // return from an interrupt, how Wine goes back to a program. The flags a program may set, no more
        const uint32_t *from = (const uint32_t *)(uintptr_t)(uint32_t)s->__rsp;

        if ((real = selector_in((uint16_t)from[1], 1)) < 0)
            return 0;
        s->__rip = from[0], s->__cs = (unsigned)real, s->__rflags = (s->__rflags & ~0x254dd5ULL) | (from[2] & 0x254dd5);
        s->__rsp += 12;
        return 1;
    } else {
        return 0;
    }
    if ((real = selector_in(selector, 0)) < 0)
        return 0;
    switch (target) {
    case 0: f->__es = (unsigned)real; break;
    case 2: f->__ss = (unsigned)real; break;
    case 3: f->__ds = (unsigned)real; break;
    case 4: s->__fs = (unsigned)real; break;
    case 5: s->__gs = (unsigned)real; break;
    default: return 0;
    }
    s->__rip += (uintptr_t)(p - start);
    return 1;
}

// Linux's data segment has the number of Darwin's 64-bit code segment. A load of it into %ds is no fault, but the first
// write through it is
static int
data_segments(_STRUCT_X86_THREAD_FULL_STATE64 *f)
{
    int changed = 0;

    if ((f->__ds & 0xffff) == LINUX_DS)
        f->__ds = HOST_DS, changed = 1;
    if ((f->__es & 0xffff) == LINUX_DS)
        f->__es = HOST_DS, changed = 1;
    if ((f->__ss64.__fs & 0xffff) == LINUX_DS)
        f->__ss64.__fs = HOST_DS, changed = 1;
    if ((f->__ss64.__gs & 0xffff) == LINUX_DS)
        f->__ss64.__gs = HOST_DS, changed = 1;
    return changed;
}

// a fault in the guest's code that is none: true when it was seen to
int
compat32_trap(int native, void *context)
{
    ucontext_t *uc = context;
    _STRUCT_X86_THREAD_FULL_STATE64 *f = (_STRUCT_X86_THREAD_FULL_STATE64 *)&uc->uc_mcontext->__ss;
    uint32_t error = (uint32_t)uc->uc_mcontext->__es.__err;
    const uint8_t *next = (const uint8_t *)(uintptr_t)(uint32_t)f->__ss64.__rip;

    // the kernel leaves %eax as the error code of an int 0x80, an instruction that is really invalid has zero there
    if (native == SIGILL && (uintptr_t)next >= GUEST_LO + 2 && compat32_used((uintptr_t)next - 2) && next[-2] == 0xcd &&
        next[-1] == 0x80 && error == (uint32_t)f->__ss64.__rax && (error || !compat32_used((uintptr_t)next) || next[0] != 0x0f)) {
        compat32_divert(context, FRAME_SYSCALL);
        return 1;
    }
    return native == SIGSEGV && uc->uc_mcontext->__es.__trapno == 13 &&
        (error & 0xfff8 ? selector_load(f) : data_segments(f));
}

// ---- signal frames

typedef struct {
    uint32_t gs, fs, es, ds, edi, esi, ebp, esp, ebx, edx, ecx, eax, trapno, error, eip, cs, eflags, esp_at_signal, ss;
    uint32_t fpstate, oldmask, cr2;
} Sigcontext32;

typedef struct {
    uint32_t flags, link;
    LinuxStack32 stack;
    Sigcontext32 mcontext;
    uint32_t mask[2];
} Ucontext32;

typedef struct {
    uint32_t pretcode;
    int32_t sig;
    Sigcontext32 sc;
    uint8_t fpstate_unused[624];
    uint32_t extramask;
    uint8_t retcode[8];
} Sigframe32;

typedef struct {
    uint32_t pretcode;
    int32_t sig;
    uint32_t info_at, uc_at;
    LinuxSiginfo32 info;
    Ucontext32 uc;
    uint8_t retcode[8];
} RtSigframe32;

// the x87 state as FSAVE writes it, the form of the first processors, then FXSAVE's
typedef struct {
    uint32_t control, status, tag, ip, cs, dp, ds;
    uint8_t st[8][10];
    uint16_t status16, magic;
} Fpstate32;

_Static_assert(sizeof(Sigcontext32) == 88 && sizeof(Ucontext32) == 116 && sizeof(Sigframe32) == 732 &&
    sizeof(Fpstate32) == 112 && sizeof(LinuxSiginfo32) == 128, "Linux i386 signal layout");

static void
fpstate_out(Fpstate32 *out, const uint8_t *fx)
{
    uint16_t control, status, opcode;
    unsigned tag = 0;

    memcpy(&control, fx, 2), memcpy(&status, fx + 2, 2), memcpy(&opcode, fx + 6, 2);
    for (unsigned i = 0; i < 8; i++) {
        unsigned physical = (i + (status >> 11)) & 7, kind = 3;
        const uint8_t *st = fx + 32 + i * 16;
        uint64_t mantissa;
        uint16_t exponent;

        memcpy(&mantissa, st, 8), memcpy(&exponent, st + 8, 2);
        exponent &= 0x7fff;
        // valid, zero, special and empty are 0 to 3
        if (fx[4] & (1U << physical))
            kind = !exponent ? (mantissa ? 2 : 1) : exponent == 0x7fff || !(mantissa >> 63) ? 2 : 0;
        tag |= kind << (physical * 2);
        memcpy(out->st[i], st, 10);
    }
    out->control = 0xffff0000U | control, out->status = 0xffff0000U | status, out->tag = 0xffff0000U | tag;
    memcpy(&out->ip, fx + 8, 4), memcpy(&out->dp, fx + 16, 4);
    out->cs = LINUX_CS | (uint32_t)opcode << 16, out->ds = 0xffff0000U | LINUX_DS;
    out->status16 = status, out->magic = 0;
}

// what a handler changed in the old form counts, as on Linux
static void
fpstate_in(uint8_t *fx, const Fpstate32 *in)
{
    uint8_t full = 0;

    memcpy(fx, &in->control, 2), memcpy(fx + 2, &in->status, 2);
    for (unsigned i = 0; i < 8; i++) {
        if (((in->tag >> (i * 2)) & 3) != 3)
            full |= (uint8_t)(1U << i);
        memcpy(fx + 32 + i * 16, in->st[i], 10);
    }
    fx[4] = full;
}

void
compat32_siginfo_out(LinuxSiginfo32 *out, const void *from)
{
    const int32_t *in = from;

    // signo, errno and code, then after four bytes of padding the details
    memset(out, 0, sizeof(*out));
    out->word[0] = in[0], out->word[1] = in[1], out->word[2] = in[2];
    out->word[3] = in[4], out->word[4] = in[5], out->word[5] = in[6];
    // a SIGSYS begins with an address, which is half as long
    if (in[0] == 31 && in[2] > 0)
        out->word[4] = in[6], out->word[5] = in[7];
    // and a SIGIO's band is a long
    if (in[0] == 29 && in[2] > 0)
        out->word[4] = in[6];
}

void
compat32_siginfo_in(void *to, const LinuxSiginfo32 *in)
{
    int32_t *out = to;

    memset(out, 0, 128);
    out[0] = in->word[0], out[1] = in->word[1], out[2] = in->word[2];
    out[4] = in->word[3], out[5] = in->word[4], out[6] = in->word[5];
}

extern uint8_t elftrans_have_xsave;

// r becomes the handler's registers. at is the top of the stack it runs on, trapno, error and address the last fault's
void
compat32_build_frame(GuestRegs *r, int sig, const LinuxSigaction *action, const void *info, uint64_t before,
    const LinuxStack32 *stack, uintptr_t at, const uint64_t *fault)
{
    uintptr_t fx = (at - xsave_size - 4) & ~(uintptr_t)63, legacy = fx - sizeof(Fpstate32);
    int rt = (action->flags & 4) != 0;
    uint32_t restorer = action->flags & 0x04000000 ? (uint32_t)action->restorer : 0;
    Sigcontext32 sc = {
        .gs = selector_out(r->gs_selector), .fs = selector_out(r->fs), .es = selector_out(r->es), .ds = selector_out(r->ds),
        .edi = (uint32_t)r->rdi, .esi = (uint32_t)r->rsi, .ebp = (uint32_t)r->rbp, .esp = (uint32_t)r->rsp,
        .ebx = (uint32_t)r->rbx, .edx = (uint32_t)r->rdx, .ecx = (uint32_t)r->rcx, .eax = (uint32_t)r->rax,
        .trapno = (uint32_t)fault[0], .error = (uint32_t)fault[1], .cr2 = (uint32_t)fault[2],
        .eip = (uint32_t)r->rip, .cs = selector_out(r->cs), .eflags = (uint32_t)r->rflags,
        .esp_at_signal = (uint32_t)r->rsp, .ss = selector_out(r->ss), .fpstate = (uint32_t)legacy,
        .oldmask = (uint32_t)before,
    };

    memcpy((void *)fx, (const void *)r->xsave, xsave_size);
    if (elftrans_have_xsave) {
        // the bytes FXSAVE leaves to software say that more follows it
        const uint32_t magic[2] = { 0x46505853, (uint32_t)(sizeof(Fpstate32) + xsave_size) + 4 }, size = (uint32_t)xsave_size, end = 0x46505845;

        memcpy((void *)(fx + 464), magic, 8), memcpy((void *)(fx + 472), (const void *)(fx + 512), 8);
        memcpy((void *)(fx + 480), &size, 4), memcpy((void *)(fx + xsave_size), &end, 4);
    }
    fpstate_out((Fpstate32 *)legacy, (const uint8_t *)fx);

    size_t size = rt ? sizeof(RtSigframe32) : sizeof(Sigframe32);
    uintptr_t to = ((legacy - size + 4) & ~(uintptr_t)15) - 4;
    r->rdx = r->rcx = 0;
    if (rt) {
        RtSigframe32 *f = (RtSigframe32 *)to;

        memset(f, 0, sizeof(*f));
        f->pretcode = restorer ? restorer : (uint32_t)RETURN_PAGE + 16;
        f->sig = sig, f->info_at = (uint32_t)(uintptr_t)&f->info, f->uc_at = (uint32_t)(uintptr_t)&f->uc;
        compat32_siginfo_out(&f->info, info);
        f->uc.stack = *stack, f->uc.mcontext = sc;
        f->uc.mask[0] = (uint32_t)before, f->uc.mask[1] = (uint32_t)(before >> 32);
        r->rdx = f->info_at, r->rcx = f->uc_at;
    } else {
        Sigframe32 *f = (Sigframe32 *)to;

        memset(f, 0, sizeof(*f));
        f->pretcode = restorer ? restorer : (uint32_t)RETURN_PAGE;
        f->sig = sig, f->sc = sc, f->extramask = (uint32_t)(before >> 32);
    }
    r->rax = (uint32_t)sig, r->rsp = to, r->rip = (uint32_t)action->handler;
    r->rflags &= ~(uint64_t)0x10500;
    r->cs = code_selector, r->ss = r->ds = r->es = HOST_DS;
}

static uint16_t
selector_back(uint32_t selector)
{
    int real = selector_in(selector, 0);

    return real < 0 ? 0 : (uint16_t)real;
}

long
compat32_sigreturn(GuestRegs *r, int rt)
{
    const Sigcontext32 *m;
    uint64_t mask;

    // the return address is off the stack, and before the old call its number was popped too
    if (rt) {
        const RtSigframe32 *f = (const RtSigframe32 *)(uintptr_t)(r->rsp - 4);

        m = &f->uc.mcontext, mask = f->uc.mask[0] | (uint64_t)f->uc.mask[1] << 32;
    } else {
        const Sigframe32 *f = (const Sigframe32 *)(uintptr_t)(r->rsp - 8);

        m = &f->sc, mask = m->oldmask | (uint64_t)f->extramask << 32;
    }
    Sigcontext32 sc = *m;
    int cs = selector_in(sc.cs, 1);
    if (sc.fpstate) {
        const uint8_t *fx = (const uint8_t *)(uintptr_t)(sc.fpstate + (uint32_t)sizeof(Fpstate32));
        uint8_t *area = (uint8_t *)r->xsave;
        uint32_t magic;

        memcpy(&magic, fx + 464, 4);
        size_t size = elftrans_have_xsave && magic == 0x46505853 ? xsave_size : 512;
        guest_readable(fx, size);
        memcpy(area, fx, size);
        fpstate_in(area, (const Fpstate32 *)(uintptr_t)sc.fpstate);
        // what the loads refuse: reserved bits of MXCSR and of XSAVE's header
        uint32_t mxcsr, allowed;
        memcpy(&mxcsr, area + 24, 4), memcpy(&allowed, area + 28, 4);
        mxcsr &= allowed ? allowed : 0xffbf;
        memcpy(area + 24, &mxcsr, 4);
        if (elftrans_have_xsave) {
            uint64_t header[8] = {0};
            uint32_t low, high;

            __asm__("xgetbv" : "=a"(low), "=d"(high) : "c"(0));
            if (size > 512)
                memcpy(header, area + 512, 8), header[0] &= low | (uint64_t)high << 32;
            else
                header[0] = 3;
            memcpy(area + 512, header, sizeof(header));
        }
    }
    r->rax = sc.eax, r->rbx = sc.ebx, r->rcx = sc.ecx, r->rdx = sc.edx, r->rsi = sc.esi, r->rdi = sc.edi;
    r->rbp = sc.ebp, r->rsp = sc.esp, r->rip = sc.eip;
    r->rflags = (r->rflags & ~(uint64_t)0x50dd5) | (sc.eflags & 0x50dd5);
    r->cs = cs < 0 ? code_selector : (uint16_t)cs, r->ss = HOST_DS;
    r->ds = selector_back(sc.ds), r->es = selector_back(sc.es);
    r->fs = selector_back(sc.fs), r->gs_selector = selector_back(sc.gs);
    r->kind = FRAME_SIGNAL;
    signals_set_mask(mask);
    return SYSCALL_RESTORED;
}

// ---- the loader

typedef struct {
    uint8_t ident[16];
    uint16_t type, machine;
    uint32_t version, entry, phoff, shoff, flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} Header32;

typedef struct {
    uint32_t type, offset, vaddr, paddr, filesz, memsz, flags, align;
} Segment32;

// base is where one that can be anywhere should go, set for the program itself
typedef struct {
    uint32_t bias, entry, headers, end;
    unsigned count;
    // PT_GNU_STACK: -1 for none, else its flags
    int stack;
    char interpreter[PATH_MAX];
} Image32;

static int
read_header(int fd, Header32 *h)
{
    return pread(fd, h, sizeof(*h), 0) != (ssize_t)sizeof(*h) || memcmp(h->ident, "\177ELF\1\1", 6) || h->machine != 3 ||
        (h->type != 2 && h->type != 3) || h->phentsize != sizeof(Segment32) || !h->phnum || h->phnum > 128;
}

int
compat32_is(const char *path)
{
    Header32 h;
    int fd = open(path, O_RDONLY | O_CLOEXEC), is = fd >= 0 && !read_header(fd, &h);

    if (fd >= 0)
        close(fd);
    return is;
}

static int
map_image(const char *path, uintptr_t base, Image32 *out)
{
    Segment32 s[128];
    Header32 h;
    uintptr_t lo = UINT32_MAX, hi = 0;
    int fd = open(path, O_RDONLY | O_CLOEXEC);

    memset(out, 0, sizeof(*out));
    out->stack = -1;
    if (fd < 0 || read_header(fd, &h) || pread(fd, s, h.phnum * sizeof(*s), h.phoff) != (ssize_t)(h.phnum * sizeof(*s)))
        goto fail;
    for (unsigned i = 0; i < h.phnum; i++) {
        if (s[i].type == 0x6474e551)
            out->stack = (int)(s[i].flags & 7);
        if (s[i].type == 3 && (!s[i].filesz || s[i].filesz > sizeof(out->interpreter) ||
                pread(fd, out->interpreter, s[i].filesz, s[i].offset) != (ssize_t)s[i].filesz || out->interpreter[s[i].filesz - 1]))
            goto fail;
        if (s[i].type != 1 || !s[i].memsz)
            continue;
        if (s[i].filesz > s[i].memsz || s[i].vaddr > SPACE_TOP || s[i].memsz > SPACE_TOP - s[i].vaddr ||
            ((s[i].vaddr - s[i].offset) & 4095))
            goto fail;
        if (round_down(s[i].vaddr) < lo)
            lo = round_down(s[i].vaddr);
        if (round_up((uintptr_t)s[i].vaddr + s[i].memsz) > hi)
            hi = round_up((uintptr_t)s[i].vaddr + s[i].memsz);
    }
    if (hi <= lo)
        goto fail;
    // a program that says nothing about its stack is from before pages had an execute bit
    if (base && out->stack < 0)
        compat32_exec_all = 1;
    uintptr_t at = compat32_take(h.type == 2 ? lo : base ? base + lo : 0, hi - lo);
    if (!at && h.type == 3)
        at = compat32_take(0, hi - lo);
    if (!at)
        goto fail;
    uintptr_t bias = at - lo;
    for (unsigned i = 0; i < h.phnum; i++) {
        if (s[i].type != 1 || !s[i].memsz)
            continue;
        uintptr_t start = bias + round_down(s[i].vaddr), file_end = bias + s[i].vaddr + s[i].filesz;
        uintptr_t end = bias + round_up((uintptr_t)s[i].vaddr + s[i].memsz), rest = s[i].filesz ? round_up(file_end) : start;

        if (s[i].filesz && mmap((void *)start, rest - start, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_FIXED, fd,
                (off_t)round_down(s[i].offset)) == MAP_FAILED)
            goto fail;
        if (s[i].memsz > s[i].filesz && s[i].filesz)
            memset((void *)file_end, 0, rest - file_end);
        if (rest < end && mmap((void *)rest, end - rest, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) ==
                MAP_FAILED)
            goto fail;
        int prot = (s[i].flags & 4 ? PROT_READ : 0) | (s[i].flags & 2 ? PROT_WRITE : 0) | (s[i].flags & 1 ? PROT_EXEC : 0);
        if (compat32_exec_all && (s[i].flags & 4))
            prot |= PROT_EXEC;
        if (mprotect((void *)start, end - start, prot))
            goto fail;
        if (h.phoff >= s[i].offset && h.phoff - s[i].offset < s[i].filesz)
            out->headers = (uint32_t)(bias + s[i].vaddr + (h.phoff - s[i].offset));
    }
    close(fd);
    out->bias = (uint32_t)bias, out->entry = (uint32_t)(bias + h.entry), out->end = (uint32_t)(bias + hi), out->count = h.phnum;
    return 0;
fail:
    if (fd >= 0)
        close(fd);
    fprintf(stderr, "elftrans: %s: cannot map the 32-bit image\n", path);
    return -1;
}

#define STACK32 (8UL * 1024 * 1024)

static uint32_t
push_bytes(uintptr_t *top, const void *bytes, size_t size)
{
    *top -= size;
    memcpy((void *)*top, bytes, size);
    return (uint32_t)*top;
}

// argc is argv's length, name the path the guest knows the program by
int
compat32_run(const char *path, const char *name, int argc, char *const *argv, char *const *envp, const uint32_t *ids)
{
    // pop %eax, mov $119, %eax, int $0x80, and at 16 mov $173, %eax, int $0x80
    static const uint8_t returns[] = { 0x58, 0xb8, 119, 0, 0, 0, 0xcd, 0x80, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90, 0x90,
        0xb8, 173, 0, 0, 0, 0xcd, 0x80 };
    Image32 main_image, loader = {0};
    char found[PATH_MAX];
    int envc = 0, slot;

    // no address is good until the guest has it
    if (mprotect((void *)GUEST_LO, GUEST_HI - GUEST_LO, PROT_NONE))
        return -1;
    if (mmap((void *)RETURN_PAGE, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED)
        return -1;
    memcpy((void *)RETURN_PAGE, returns, sizeof(returns));
    if (mprotect((void *)RETURN_PAGE, 4096, PROT_READ | PROT_EXEC))
        return -1;
    mark(RETURN_PAGE, RETURN_PAGE + 4096, 1);

    // flat 32-bit code. The kernel looks at the LDT of a running thread only when it is switched to: a short sleep
    if (!(slot = slot_take()) || slot_set(slot, 0, 0xfffff, 0xfb, 0xc)) {
        fprintf(stderr, "elftrans: no 32-bit code segment: %s\n", strerror(errno));
        return -1;
    }
    code_selector = slot_selector(slot);
    usleep(1000);

    // where Linux puts a 32-bit program that can be anywhere
    if (map_image(path, 0x56555000, &main_image))
        return -1;
    if (main_image.interpreter[0]) {
        const char *at = ns_path(AT_FDCWD, main_image.interpreter, 0, found) > 0 ? found : main_image.interpreter;

        if (map_image(at, 0, &loader))
            return -1;
    }
    brk_start = brk_now = main_image.end;

    uintptr_t stack = compat32_take(0, STACK32), top = stack + STACK32;
    if (!stack || mmap((void *)stack, STACK32, PROT_READ | PROT_WRITE | (main_image.stack < 0 || (main_image.stack & 1) ? PROT_EXEC : 0),
            MAP_PRIVATE | MAP_ANON | MAP_FIXED, VM_MAKE_TAG(VM_MEMORY_STACK), 0) == MAP_FAILED)
        return -1;
    while (envp[envc])
        envc++;
    size_t bytes = 0, words = (size_t)argc + (size_t)envc + 64;
    for (int i = 0; i < argc; i++)
        bytes += strlen(argv[i]) + 1;
    for (int i = 0; i < envc; i++)
        bytes += strlen(envp[i]) + 1;
    if (bytes + words * 4 > STACK32 / 2) {
        fprintf(stderr, "elftrans: %s: too many arguments\n", path);
        return -1;
    }

    uint32_t *vector = calloc(words, 4), *w = vector, random[4], random_at, name_at, platform_at;
    if (!vector)
        return -1;
    top -= 4;
    name_at = push_bytes(&top, name, strlen(name) + 1);
    *w++ = (uint32_t)argc;
    // the strings follow each other upwards, the arguments and then the environment: a program that changes its name in
    // ps, as Wine's preloader does, moves them in place
    for (int i = envc; i-- > 0;) {
        const char *e = envp[i] + (strncmp(envp[i], GUEST_DYLD, sizeof(GUEST_DYLD) - 1) ? 0 : sizeof(GUEST_DYLD) - 6);

        w[argc + 1 + i] = push_bytes(&top, e, strlen(e) + 1);
    }
    for (int i = argc; i-- > 0;)
        w[i] = push_bytes(&top, argv[i], strlen(argv[i]) + 1);
    w += argc + 1 + envc + 1;
    platform_at = push_bytes(&top, "i686", 5);
    arc4random_buf(random, sizeof(random));
    top &= ~(uintptr_t)15;
    random_at = push_bytes(&top, random, sizeof(random));

    uint32_t eax = 1, ebx, ecx = 0, features;
    __asm__("cpuid" : "+a"(eax), "=b"(ebx), "+c"(ecx), "=d"(features));
    // no AT_SYSINFO: a program without one uses int 0x80
    const uint32_t aux[][2] = {
        { 16, features }, { 6, 4096 }, { 17, 100 }, { 3, main_image.headers }, { 4, sizeof(Segment32) }, { 5, main_image.count },
        { 7, loader.bias }, { 8, 0 }, { 9, main_image.entry }, { 11, ids[0] }, { 12, ids[1] }, { 13, ids[2] }, { 14, ids[3] },
        { 23, 0 }, { 25, random_at }, { 31, name_at }, { 15, platform_at }, { 0, 0 },
    };
    memcpy(w, aux, sizeof(aux));
    w += sizeof(aux) / 4;
    top = (top - (size_t)(w - vector) * 4) & ~(uintptr_t)15;
    memcpy((void *)top, vector, (size_t)(w - vector) * 4);
    free(vector);

    if (frame_make())
        return -1;
    GuestRegs *g = frame;
    memset(g, 0, sizeof(*g));
    g->rsp = top, g->rip = main_image.interpreter[0] ? loader.entry : main_image.entry, g->rflags = 0x202;
    g->cs = code_selector, g->ss = g->ds = g->es = HOST_DS, g->gs = elftrans_gs_block();
    guest_in_host = 0;
    elftrans_restore32(g);
}
#endif
