// vdso.c - the page Linux programs read the time from, a syscall costs them a trap here
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "elftrans.h"

#if defined(__x86_64__) && !defined(ELFTRANS_FEX)
#include <stddef.h>
#include <string.h>
#include <sys/mman.h>

// The functions are copied into the guest, a signal has to find it in code of its own. They call nothing outside
// this section, use no thread data and need no constants from elsewhere
#define VDSO __attribute__((section("__TEXT,__vdso,regular,pure_instructions"), noinline, used, no_stack_protector))
#define INLINE static inline __attribute__((always_inline))

// XNU's commpage, the numbers are in osfmk/i386/cpu_capabilities.h
#define COMM(type, offset) (*(const volatile type *)(0x7fffffe00000ull + (offset)))
#define NT_TSC_BASE   COMM(uint64_t, 0x050)
#define NT_SCALE      COMM(uint32_t, 0x058)
#define NT_SHIFT      COMM(uint32_t, 0x05c)
#define NT_NS_BASE    COMM(uint64_t, 0x060)
#define NT_GENERATION COMM(uint32_t, 0x068)
#define BOOTTIME_USEC COMM(uint64_t, 0x0c8)
#define TOD_TICK      COMM(uint64_t, 0x0d0)
#define TOD_SEC       COMM(uint64_t, 0x0d8)
#define TOD_FRAC      COMM(uint64_t, 0x0e0)
#define TOD_SCALE     COMM(uint64_t, 0x0e8)
#define TOD_PER_SEC   COMM(uint64_t, 0x0f0)

// mach_absolute_time
INLINE uint64_t
now_ns(void)
{
    uint32_t generation, lo, hi;
    uint64_t ns;
    do {
        while (!(generation = NT_GENERATION)) __asm__ volatile("pause");
        __asm__ volatile("lfence\n\trdtsc\n\tlfence" : "=a"(lo), "=d"(hi) :: "memory");
        uint64_t ticks = (((uint64_t)hi << 32 | lo) - NT_TSC_BASE) << (NT_SHIFT & 63);
        ns = (uint64_t)(((unsigned __int128)ticks * NT_SCALE) >> 32) + NT_NS_BASE;
    } while (generation != NT_GENERATION);
    return ns;
}

// gettimeofday in microseconds, with its rounding: a program may compare this with a time from a syscall. 0 when the
// kernel has to be asked
INLINE uint64_t
now_usec(void)
{
    uint64_t tick, now, sec, frac, scale, per_sec;
    do {
        tick = TOD_TICK;
        now = now_ns();
        sec = TOD_SEC, frac = TOD_FRAC, scale = TOD_SCALE, per_sec = TOD_PER_SEC;
    } while (tick != TOD_TICK);
    if (!tick || now - tick >= per_sec) return 0;
    unsigned __int128 sum = (unsigned __int128)scale * (now - tick) + frac;
    return (sec + (uint64_t)(sum >> 64)) * 1000000 + ((1000000 * (uint64_t)(uint32_t)((uint64_t)sum >> 32)) >> 32);
}

long vdso_ask_clock(long clock, int64_t *out);
long vdso_ask_day(int64_t *out, void *zone);
long vdso_ask_time(int64_t *out);

VDSO long
vdso_clock_gettime(long clock, int64_t *out)
{
    // the coarse clocks and boot time as sys_clock_gettime has them
    unsigned id = (unsigned)clock;
    int real = id == 0 || id == 5, monotonic = id == 1 || id == 6 || id == 7;
    if (real | monotonic) {
        uint64_t boot, usec;
        do {
            boot = BOOTTIME_USEC;
            usec = now_usec();
        } while (boot != BOOTTIME_USEC);
        if (usec && (real || boot)) {
            if (monotonic) usec -= boot;
            out[0] = (int64_t)(usec / 1000000);
            out[1] = (int64_t)(usec % 1000000 * 1000);
            return 0;
        }
    }
    return vdso_ask_clock(clock, out);
}

VDSO long
vdso_gettimeofday(int64_t *out, void *zone)
{
    uint64_t usec = zone || !out ? 0 : now_usec();
    if (!usec) return vdso_ask_day(out, zone);
    out[0] = (int64_t)(usec / 1000000);
    out[1] = (int64_t)(usec % 1000000);
    return 0;
}

VDSO long
vdso_time(int64_t *out)
{
    uint64_t usec = now_usec();
    if (!usec) return vdso_ask_time(out);
    if (out) *out = (int64_t)(usec / 1000000);
    return (long)(usec / 1000000);
}

// syscalls as elfaot leaves them
extern const char vdso_site_clock[], vdso_site_day[], vdso_site_time[];
__asm__(".section __TEXT,__vdso,regular,pure_instructions\n"
    ".globl _vdso_ask_clock\n_vdso_ask_clock:\n    movl $228, %eax\n"
    ".globl _vdso_site_clock\n_vdso_site_clock:\n    int3\n    nop\n    ret\n"
    ".globl _vdso_ask_day\n_vdso_ask_day:\n    movl $96, %eax\n"
    ".globl _vdso_site_day\n_vdso_site_day:\n    int3\n    nop\n    ret\n"
    ".globl _vdso_ask_time\n_vdso_ask_time:\n    movl $201, %eax\n"
    ".globl _vdso_site_time\n_vdso_site_time:\n    int3\n    nop\n    ret\n"
    ".text\n");

extern const char code_lo[] __asm__("section$start$__TEXT$__vdso");
extern const char code_hi[] __asm__("section$end$__TEXT$__vdso");

typedef struct { uint32_t name; uint8_t info, other; uint16_t section; uint64_t value, size; } Symbol;

// all a dynamic linker looks at, loaded at 0
typedef struct {
    struct {
        uint8_t ident[16];
        uint16_t type, machine;
        uint32_t version;
        uint64_t entry, phoff, shoff;
        uint32_t flags;
        uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
    } head;
    struct { uint32_t type, flags; uint64_t offset, vaddr, paddr, filesz, memsz, align; } segment[2];
    struct { uint64_t tag, value; } dynamic[10];
    Symbol symbol[4];
    struct { uint32_t buckets, chains, bucket[1], chain[4]; } hash;
    uint16_t versym[4];
    struct {
        struct { uint16_t version, flags, index, count; uint32_t hash, aux, next; } def;
        struct { uint32_t name, next; } aux;
    } verdef[2];
    char strings[96];
} Image;

static uint32_t
elf_hash(const char *s)
{
    uint32_t h = 0;
    while (*s) {
        h = (h << 4) + (uint8_t)*s++;
        h = (h ^ (h >> 24 & 0xf0)) & 0x0fffffff;
    }
    return h;
}

// the page's address for AT_SYSINFO_EHDR, or 0: programs then use the syscalls
uintptr_t
vdso_make(void)
{
    size_t code = ((sizeof(Image) + 63) & ~(size_t)63), size = round_up(code + (size_t)(code_hi - code_lo));
    static const char strings[] = "\0linux-vdso.so.1\0LINUX_2.6\0__vdso_clock_gettime\0__vdso_gettimeofday\0__vdso_time";
    enum { SONAME = 1, VERSION = 17, NAMES = 27 };
    _Static_assert(sizeof(strings) <= sizeof(((Image *)0)->strings), "vdso strings");
    const void *functions[] = { (const void *)vdso_clock_gettime, (const void *)vdso_gettimeofday, (const void *)vdso_time };
    const char *sites[] = { vdso_site_clock, vdso_site_day, vdso_site_time };
    uintptr_t added[3];

    Image *v = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (v == MAP_FAILED) return 0;
    memcpy((char *)v + code, code_lo, (size_t)(code_hi - code_lo));
    memcpy(v->strings, strings, sizeof(strings));

    static const uint8_t ident[16] = { 0x7f, 'E', 'L', 'F', 2, 1, 1 };
    memcpy(v->head.ident, ident, sizeof(ident));
    v->head.type = 3, v->head.machine = 62, v->head.version = 1;
    v->head.phoff = offsetof(Image, segment), v->head.ehsize = sizeof(v->head);
    v->head.phentsize = sizeof(v->segment[0]), v->head.phnum = 2;
    // PT_LOAD, PT_DYNAMIC
    v->segment[0].type = 1, v->segment[0].flags = 5, v->segment[0].align = PAGE;
    v->segment[0].filesz = v->segment[0].memsz = code + (size_t)(code_hi - code_lo);
    v->segment[1].type = 2, v->segment[1].flags = 4, v->segment[1].align = 8;
    v->segment[1].offset = v->segment[1].vaddr = v->segment[1].paddr = offsetof(Image, dynamic);
    v->segment[1].filesz = v->segment[1].memsz = sizeof(v->dynamic);

    // DT_HASH, STRTAB, SYMTAB, STRSZ, SYMENT, SONAME, VERSYM, VERDEF, VERDEFNUM, the end is there
    const uint64_t dynamic[][2] = {
        { 4, offsetof(Image, hash) }, { 5, offsetof(Image, strings) }, { 6, offsetof(Image, symbol) },
        { 10, sizeof(strings) }, { 11, sizeof(Symbol) }, { 14, SONAME }, { 0x6ffffff0, offsetof(Image, versym) },
        { 0x6ffffffc, offsetof(Image, verdef) }, { 0x6ffffffd, 2 },
    };
    memcpy(v->dynamic, dynamic, sizeof(dynamic));

    v->hash.buckets = 1, v->hash.chains = 4, v->hash.bucket[0] = 1;
    uint32_t name = NAMES;
    for (int i = 0; i < 3; ++i) {
        v->symbol[i + 1] = (Symbol){ name, 0x12, 0, 1, code + (size_t)((const char *)functions[i] - code_lo), 1 };
        name += (uint32_t)strlen(strings + name) + 1;
        v->hash.chain[i + 1] = i < 2 ? (uint32_t)i + 2 : 0;
        v->versym[i + 1] = 2;
        added[i] = (uintptr_t)v + code + (size_t)(sites[i] - code_lo);
    }
    for (int i = 0; i < 2; ++i) {
        uint32_t at = i ? VERSION : SONAME;
        v->verdef[i].def.version = 1, v->verdef[i].def.flags = !i, v->verdef[i].def.index = (uint16_t)(i + 1);
        v->verdef[i].def.count = 1, v->verdef[i].def.hash = elf_hash(strings + at);
        v->verdef[i].def.aux = sizeof(v->verdef[i].def), v->verdef[i].def.next = i ? 0 : sizeof(v->verdef[i]);
        v->verdef[i].aux.name = at;
    }
    if (mprotect(v, size, PROT_READ | PROT_EXEC) || publish_sites(0, 0, added, 3)) {
        munmap(v, size);
        return 0;
    }
    return (uintptr_t)v;
}
#else
uintptr_t
vdso_make(void)
{
    return 0;
}
#endif
