// macho.c - the syscall sites of Mach-O code a guest maps, turned into traps as elfaot does for ELF
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A guest such as pdlinux runs Darwin programs itself: it maps their code and expects Linux's Syscall User
// Dispatch to hand it each of their syscalls as SIGSYS. On Darwin a Mach-O's syscall instruction would go
// straight to the host kernel, so every one in the instruction sections of a Mach-O mapped executable is
// rewritten to int3 and nop when it is mapped (or made executable), and registered as a site: it then comes into
// elftrans like a converted ELF site, where the dispatch rules decide between a Linux syscall and SIGSYS.
// Code written at run time into a writable and executable mapping (a JIT) is only seen if it is made executable
// afterwards through mprotect; a JIT that writes into an RWX mapping and runs it is not covered.

#include <capstone/capstone.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "elftrans.h"

#define MH_MAGIC64 0xfeedfacfU
#define CPU_X86_64 0x01000007
#define LC_SEG64 0x19
#define SECT_PURE 0x80000000U
#define SECT_SOME 0x00000400U

typedef struct {
    uint32_t magic;
    int32_t cputype, cpusubtype;
    uint32_t filetype, ncmds, sizeofcmds, flags, reserved;
} MachHeader;

typedef struct {
    uint32_t cmd, cmdsize;
    char segname[16];
    uint64_t vmaddr, vmsize, fileoff, filesize;
    int32_t maxprot, initprot;
    uint32_t nsects, flags;
} SegmentCommand;

typedef struct {
    char sectname[16], segname[16];
    uint64_t addr, size;
    uint32_t offset, align, reloff, nreloc, flags, reserved1, reserved2, reserved3;
} Section;

int publish_sites(uintptr_t remove_lo, uintptr_t remove_hi, const uintptr_t *added, size_t add_count);
int is_syscall_site(uintptr_t site);

static int patch_prot;

// one 8-byte immediate rewritten in place, the page writable for the moment
static void
commpage_point(uintptr_t at, uint64_t value)
{
    uintptr_t lo = at & ~(PAGE - 1), hi = (at + 8 + PAGE - 1) & ~(PAGE - 1);

    if (mprotect((void *)lo, hi - lo, PROT_READ | PROT_WRITE | PROT_EXEC))
        return;
    memcpy((void *)at, &value, 8);
    mprotect((void *)lo, hi - lo, patch_prot);
}

// the syscall instructions in [lo, hi), the bytes of a section as mapped
static size_t
scan(csh handle, uintptr_t lo, uintptr_t hi, uintptr_t **sites, size_t count, size_t *capacity)
{
    const uint8_t *code = (const uint8_t *)lo;
    size_t size = hi - lo;
    uint64_t address = lo;
    cs_insn *insn = cs_malloc(handle);

    if (!insn)
        return count;
    while (cs_disasm_iter(handle, &code, &size, &address, insn)) {
        // movabs of an address in the commpage, the one way Darwin code reaches it: to the guest's own
        if (elftrans_commpage && insn->size == 10 && (insn->bytes[0] & 0xfe) == 0x48 && insn->bytes[1] >= 0xb8 &&
            insn->bytes[1] <= 0xbf) {
            uint64_t value;
            memcpy(&value, insn->bytes + 2, 8);
            if (value >= COMMPAGE_HOST && value < COMMPAGE_HOST + COMMPAGE_SPAN)
                commpage_point((uintptr_t)insn->address + 2, value - COMMPAGE_HOST + elftrans_commpage);
            continue;
        }
        if (insn->id != X86_INS_SYSCALL || insn->size != 2)
            continue;
        if (count == *capacity) {
            size_t grown = *capacity ? *capacity * 2 : 64;
            uintptr_t *more = realloc(*sites, grown * sizeof(**sites));
            if (!more)
                break;
            *sites = more, *capacity = grown;
        }
        (*sites)[count++] = (uintptr_t)insn->address;
    }
    cs_free(insn, 1);
    return count;
}

// a Mach-O's code mapped at [address, address + length): the file's header at offset when fd is open, else the
// mapping's own first bytes. fresh says the range is newly mapped, its old sites go. The caller holds sites_lock
int
macho_patch(uintptr_t address, size_t length, int fd, off_t offset, int prot, int fresh)
{
    MachHeader header;
    uint8_t *commands = NULL;
    uintptr_t *sites = NULL;
    size_t count = 0, capacity = 0;
    csh handle;
    int result = 0;

    if (fd >= 0) {
        if (pread(fd, &header, sizeof(header), offset) != (ssize_t)sizeof(header))
            return 0;
    } else {
        if (length < sizeof(header))
            return 0;
        memcpy(&header, (const void *)address, sizeof(header));
    }
    if (header.magic != MH_MAGIC64 || header.cputype != CPU_X86_64 || !header.sizeofcmds ||
        header.sizeofcmds > 16 * 1024 * 1024)
        return 0;
    if (!(commands = malloc(header.sizeofcmds)))
        return -1;
    if (fd >= 0) {
        if (pread(fd, commands, header.sizeofcmds, offset + (off_t)sizeof(header)) != (ssize_t)header.sizeofcmds) {
            free(commands);
            return 0;
        }
    } else {
        if (length < sizeof(header) + header.sizeofcmds) {
            free(commands);
            return 0;
        }
        memcpy(commands, (const void *)(address + sizeof(header)), header.sizeofcmds);
    }
    if (cs_open(CS_ARCH_X86, CS_MODE_64, &handle) != CS_ERR_OK) {
        free(commands);
        return -1;
    }
    cs_option(handle, CS_OPT_SKIPDATA, CS_OPT_ON);
    patch_prot = prot;

    // the mapping starts at the header, so a section's file offset is its distance into it
    uint8_t *at = commands, *end = commands + header.sizeofcmds;
    for (uint32_t i = 0; i < header.ncmds && at + 8 <= end; i++) {
        const SegmentCommand *seg = (const SegmentCommand *)at;
        if (seg->cmdsize < 8 || seg->cmdsize > (size_t)(end - at))
            break;
        if (seg->cmd == LC_SEG64 && seg->cmdsize >= sizeof(*seg) &&
            seg->nsects <= (seg->cmdsize - sizeof(*seg)) / sizeof(Section)) {
            const Section *sect = (const Section *)(seg + 1);
            for (uint32_t k = 0; k < seg->nsects; k++, sect++) {
                if (!(sect->flags & (SECT_PURE | SECT_SOME)) || !sect->size || !sect->offset)
                    continue;
                uintptr_t lo = address + sect->offset, hi = lo + sect->size;
                if (lo >= address + length)
                    continue;
                if (hi > address + length)
                    hi = address + length;
                count = scan(handle, lo, hi, &sites, count, &capacity);
            }
        }
        at += seg->cmdsize;
    }
    cs_close(&handle);
    free(commands);

    // a range made executable again keeps the sites it has, only new ones are added
    size_t kept = 0;
    for (size_t i = 0; i < count; i++)
        if (fresh || !is_syscall_site(sites[i]))
            sites[kept++] = sites[i];
    count = kept;
    if (count) {
        uintptr_t page_lo = sites[0] & ~(PAGE - 1), page_hi = (sites[count - 1] + 2 + PAGE - 1) & ~(PAGE - 1);
        if (mprotect((void *)page_lo, page_hi - page_lo, PROT_READ | PROT_WRITE | PROT_EXEC)) {
            free(sites);
            return -1;
        }
        for (size_t i = 0; i < count; i++) {
            ((uint8_t *)sites[i])[0] = 0xcc;
            ((uint8_t *)sites[i])[1] = 0x90;
        }
        mprotect((void *)page_lo, page_hi - page_lo, prot);
    }
    if (fresh ? publish_sites(address, address + length, sites, count) : publish_sites(0, 0, sites, count))
        result = -1;
    else
        result = (int)count;
    if (getenv("ELFTRANS_MACHO_TRACE")) {
        char line[128];
        int n = snprintf(line, sizeof(line), "elftrans: Mach-O code at %#lx, %zu syscall sites\n",
            (unsigned long)address, count);
        if (n > 0) write(2, line, (size_t)n);
    }
    free(sites);
    return result;
}
