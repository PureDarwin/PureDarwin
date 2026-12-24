// elfaot.c - rewrite Linux ELF syscalls (and AArch64 TPIDR_EL0 accesses) for elftrans, and list trap sites
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef ELFAOT_NO_X86
#include <capstone/capstone.h>
#endif
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "elfaot_format.h"

#ifndef EM_AARCH64
#define EM_AARCH64 183
#endif

#ifdef __APPLE__
#define MTIME(st) ((st)->st_mtimespec)
#else
#define MTIME(st) ((st)->st_mtim)
#endif

static int
transfer(int fd, unsigned char *buffer, size_t size, int output)
{
    while (size) {
        ssize_t n = output ? write(fd, buffer, size) : read(fd, buffer, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return -1;
        buffer += n;
        size -= (size_t)n;
    }
    return 0;
}

#ifndef ELFAOT_NO_X86
// whether ordinary programs have this instruction (hlt they do, glibc ends an _exit with it). Tables kept among the code (a cipher's, for one) read as
// instructions too, and soon come to one of these or to bytes that are none
static int
is_ordinary(const cs_insn *insn)
{
    switch (insn->id) {
    case X86_INS_IN: case X86_INS_INSB: case X86_INS_INSD: case X86_INS_INSW:
    case X86_INS_OUT: case X86_INS_OUTSB: case X86_INS_OUTSD: case X86_INS_OUTSW:
    case X86_INS_CLI: case X86_INS_STI: case X86_INS_INT: case X86_INS_INT1:
    case X86_INS_IRET: case X86_INS_IRETD: case X86_INS_IRETQ: case X86_INS_RETF: case X86_INS_RETFQ:
    case X86_INS_LJMP: case X86_INS_LCALL: case X86_INS_XLATB: case X86_INS_ENTER: case X86_INS_LOOP:
    case X86_INS_LOOPE: case X86_INS_LOOPNE: case X86_INS_CMC: case X86_INS_SAHF: case X86_INS_LAHF:
        return 0;
    default:
        return 1;
    }
}

// read from start on, whether the bytes at at are a syscall instruction with ordinary code before and after
#define LEAD 400
#define SETTLED 64
#define TAIL 32
static int
reads_as_syscall(csh decoder, cs_insn *insn, const unsigned char *code, uint64_t size, uint64_t start, uint64_t at)
{
    uint64_t end = size - at > TAIL ? at + TAIL : size, from = start ? start + SETTLED : 0;
    int seen = 0;

    for (uint64_t pos = start; pos < end;) {
        const uint8_t *p = code + pos;
        size_t left = size - pos;
        uint64_t pc = pos;

        if (!cs_disasm_iter(decoder, &p, &left, &pc, insn)) {
            // ud1, where a compiler wants a trap: capstone does not know it
            unsigned prefix = code[pos] == 0x67;
            if (left >= 16 && code[pos + prefix] == 0x0f && code[pos + prefix + 1] == 0xb9) {
                pos += prefix + 2;
                continue;
            }
            // the very end of the section may cut one short
            if (pos >= from && left >= 16)
                return 0;
            pos++;
            continue;
        }
        if (pos >= from && !is_ordinary(insn))
            return 0;
        if (pos == at)
            seen = insn->id == X86_INS_SYSCALL && insn->size == 2;
        pos += insn->size;
    }
    return seen;
}

// whether the two bytes at code[at] are a syscall instruction for certain. x86 code read from a wrong place falls into
// step with the right one, mostly within a few instructions: it is read from sixteen places in a row well before, and
// all but a few must say so
#define STARTS 16
static int
is_syscall(csh decoder, cs_insn *insn, const unsigned char *code, uint64_t size, uint64_t at)
{
    unsigned yes = 0;

    if (at <= LEAD)
        return reads_as_syscall(decoder, insn, code, size, 0, at);
    for (unsigned k = 0; k < STARTS && yes + STARTS - k >= STARTS * 3 / 4; k++)
        yes += reads_as_syscall(decoder, insn, code, size, at - LEAD + k, at) != 0;
    return yes >= STARTS * 3 / 4;
}

// one run of x86-64 code: every 2-byte syscall becomes int3 then nop. What is not certain to be one stays as it is: a
// table must not change, and a syscall left alone is served the slower way when it runs
static int
scan_x86(csh decoder, unsigned char *file, uint64_t offset, uint64_t size, uint64_t address, uint64_t *sites,
    unsigned *count)
{
    const unsigned char *code = file + offset;
    unsigned first = *count;
    cs_insn *insn = cs_malloc(decoder);
    int result = 0;

    if (!insn) return -1;
    for (uint64_t at = 0; at + 1 < size && !result; at++) {
        if (code[at] != 0x0f || code[at + 1] != 0x05)
            continue;
        if (!is_syscall(decoder, insn, code, size, at))
            continue;
        if (*count == ELFAOT_MAX_SYSCALLS) result = -1;
        else sites[(*count)++] = address + at;
    }
    // changed only now: the code before a site is read again for the next one
    for (unsigned i = first; i < *count && !result; i++) {
        file[offset + (sites[i] - address)] = 0xcc;
        file[offset + (sites[i] - address) + 1] = 0x90;
    }
    cs_free(insn, 1);
    return result;
}
#endif

// one run of AArch64 code: 4-byte aligned fixed-width instructions
static int
scan_arm64(unsigned char *file, uint64_t offset, uint64_t size, uint64_t address, uint64_t *sites,
    unsigned *count)
{
    uint64_t start = (offset + 3) & ~(uint64_t)3;
    uint64_t delta = start - offset;

    if (delta > size) return 0;
    for (uint64_t pos = delta; pos + 4 <= size; pos += 4) {
        uint32_t insn;
        memcpy(&insn, file + offset + pos, 4);
        if (insn == ELFAOT_A64_SVC0) {
            if (*count == ELFAOT_MAX_SYSCALLS) return -1;
            uint32_t brk = ELFAOT_A64_BRK_SYSCALL;
            memcpy(file + offset + pos, &brk, 4);
            sites[(*count)++] = address + pos;
        } else if ((insn & 0xffffffe0U) == ELFAOT_A64_MRS_TPIDR) {
            uint32_t mrs_ro = ELFAOT_A64_MRS_TPIDRRO | (insn & 0x1fU);
            memcpy(file + offset + pos, &mrs_ro, 4);
        } else if ((insn & 0xffffffe0U) == ELFAOT_A64_MSR_TPIDR) {
            if (*count == ELFAOT_MAX_SYSCALLS) return -1;
            uint32_t brk = ELFAOT_A64_BRK_SET_TP | ((insn & 0x1fU) << 5);
            memcpy(file + offset + pos, &brk, 4);
            sites[(*count)++] = address + pos;
        }
    }
    return 0;
}

// the executable sections when the file has a section table, else the executable segments
static int
convert(unsigned char *file, size_t size, uint64_t *sites, unsigned *count)
{
    Elf64_Ehdr *eh = (Elf64_Ehdr *)file;
    Elf64_Phdr *ph;
    Elf64_Shdr *sh = NULL;
    int sections = 0, result = 0, is_arm64;
#ifndef ELFAOT_NO_X86
    csh decoder = 0;
#endif

    if (size < sizeof(*eh) || memcmp(eh->e_ident, ELFMAG, SELFMAG) || eh->e_ident[EI_CLASS] != ELFCLASS64 ||
        eh->e_ident[EI_DATA] != ELFDATA2LSB ||
        (eh->e_type != ET_EXEC && eh->e_type != ET_DYN) || eh->e_phentsize != sizeof(Elf64_Phdr) ||
        !eh->e_phnum || eh->e_phoff > size || eh->e_phnum > (size - eh->e_phoff) / sizeof(Elf64_Phdr))
        return -1;
    if (eh->e_machine == EM_AARCH64)
        is_arm64 = 1;
#ifndef ELFAOT_NO_X86
    else if (eh->e_machine == EM_X86_64)
        is_arm64 = 0;
#endif
    else
        return -1;

    ph = (Elf64_Phdr *)(file + eh->e_phoff);
    if (eh->e_shoff && eh->e_shnum && eh->e_shentsize == sizeof(Elf64_Shdr) && eh->e_shoff <= size &&
        eh->e_shnum <= (size - eh->e_shoff) / sizeof(Elf64_Shdr))
        sh = (Elf64_Shdr *)(file + eh->e_shoff);

#ifndef ELFAOT_NO_X86
    if (!is_arm64 && cs_open(CS_ARCH_X86, CS_MODE_64, &decoder) != CS_ERR_OK)
        return -1;
#endif
    for (unsigned i = 0; sh && i < eh->e_shnum && !result; ++i) {
        if (sh[i].sh_type != SHT_PROGBITS || (sh[i].sh_flags & (SHF_ALLOC | SHF_EXECINSTR)) !=
            (SHF_ALLOC | SHF_EXECINSTR))
            continue;
        if (sh[i].sh_offset > size || sh[i].sh_size > size - sh[i].sh_offset) {
            result = -1;
            break;
        }
        sections = 1;
        if (is_arm64)
            result = scan_arm64(file, sh[i].sh_offset, sh[i].sh_size, sh[i].sh_addr, sites, count);
#ifndef ELFAOT_NO_X86
        else
            result = scan_x86(decoder, file, sh[i].sh_offset, sh[i].sh_size, sh[i].sh_addr, sites, count);
#endif
    }
    for (unsigned i = 0; !sections && i < eh->e_phnum && !result; ++i) {
        if (ph[i].p_type != PT_LOAD || !(ph[i].p_flags & PF_X))
            continue;
        if (ph[i].p_offset > size || ph[i].p_filesz > size - ph[i].p_offset) {
            result = -1;
            break;
        }
        if (is_arm64)
            result = scan_arm64(file, ph[i].p_offset, ph[i].p_filesz, ph[i].p_vaddr, sites, count);
#ifndef ELFAOT_NO_X86
        else
            result = scan_x86(decoder, file, ph[i].p_offset, ph[i].p_filesz, ph[i].p_vaddr, sites, count);
#endif
    }
#ifndef ELFAOT_NO_X86
    if (!is_arm64)
        cs_close(&decoder);
#endif
    return result;
}

int
main(int argc, char **argv)
{
    struct stat st;
    unsigned char *file;
    unsigned count = 0;
    uint64_t *sites;
    AotFooter footer = {0};
    int in, out;

    if (argc != 3) {
        fprintf(stderr, "usage: elfaot input-elf output-elf\n");
        return 2;
    }
    in = open(argv[1], O_RDONLY);
    if (in < 0 || fstat(in, &st) || st.st_size <= 0 || st.st_size > 1024 * 1024 * 1024) {
        perror(argv[1]);
        return 1;
    }
    file = malloc((size_t)st.st_size);
    sites = calloc(ELFAOT_MAX_SYSCALLS, sizeof(*sites));
    if (!file || !sites || transfer(in, file, (size_t)st.st_size, 0)) {
        perror("read");
        return 1;
    }
    close(in);
    if (convert(file, (size_t)st.st_size, sites, &count)) {
        fprintf(stderr, "elfaot: %s: not a convertible ELF\n", argv[1]);
        return 1;
    }
    memcpy(footer.magic, ELFAOT_MAGIC, sizeof(footer.magic));
    footer.syscall_count = count;
    footer.source_dev = (uint64_t)st.st_dev, footer.source_ino = (uint64_t)st.st_ino;
    footer.source_size = (uint64_t)st.st_size;
    footer.source_mtime_sec = MTIME(&st).tv_sec, footer.source_mtime_nsec = MTIME(&st).tv_nsec;
    out = open(argv[2], O_WRONLY | O_CREAT | O_EXCL, 0755);
    if (out < 0 || transfer(out, file, (size_t)st.st_size, 1) ||
        transfer(out, (unsigned char *)sites, count * sizeof(*sites), 1) ||
        transfer(out, (unsigned char *)&footer, sizeof(footer), 1)) {
        perror(argv[2]);
        return 1;
    }
    close(out);
    fprintf(stderr, "elfaot: converted %u syscall sites\n", count);
    return 0;
}
