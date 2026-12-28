// fex_main.cpp - run x86-64 Linux ELFs on AArch64 Darwin/macOS via FEXCore + elftrans syscall translation
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <FEXCore/Config/Config.h>
#include <FEXCore/Core/Context.h>
#include <FEXCore/Core/CoreState.h>
#include <FEXCore/Core/HostFeatures.h>
#include <FEXCore/Core/SignalDelegator.h>
#include <FEXCore/Core/X86Enums.h>
#include <FEXCore/Debug/InternalThreadState.h>
#include <FEXCore/HLE/SyscallHandler.h>
#include <FEXCore/Utils/LogManager.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <pthread.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

extern "C" {
#include "elftrans.h"
}

// Loader symbols referenced by syscalls.c / procfs.c
extern "C" {
size_t elftrans_page = 4096;
pthread_mutex_t sites_lock = PTHREAD_MUTEX_INITIALIZER;

int in_guest_space(uintptr_t, uintptr_t) { return 0; }
int in_macho_space(uintptr_t, uintptr_t) { return 0; }
int publish_sites(uintptr_t, uintptr_t, const uintptr_t*, size_t) { return 0; }
int is_syscall_site(uintptr_t) { return 0; }
int register_mapped_aot(int, off_t, uintptr_t, size_t) { return 0; }
int aot_open(int) { return -1; }
const char* elftrans_source_of(const char* path) { return path; }
// nothing is converted here, so every child is the guest's own
int elftrans_guest_child(pid_t) { return 1; }
int elftrans_take_converter(pid_t, int) { return 0; }

int prepare_aot(const char* source, char* out, size_t capacity) {
  return (size_t)snprintf(out, capacity, "%s", source) >= capacity ? -1 : 0;
}

int is_elf_path(const char* path) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) return 0;
  unsigned char h[4];
  ssize_t n = pread(fd, h, sizeof(h), 0);
  close(fd);
  return n == 4 && h[0] == 0x7f && h[1] == 'E' && h[2] == 'L' && h[3] == 'F';
}
}

namespace {

using namespace FEXCore::X86State;

FEXCore::Context::Context* CTX = nullptr;
thread_local FEXCore::Core::CpuStateFrame* current_frame = nullptr;
thread_local sigjmp_buf* current_sigret_jmp = nullptr;
bool Verbose = false;

void Log(const char* fmt, ...) {
  if (!Verbose) return;
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "elftrans-x86: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
}

void AssertHandler(const char* msg) {
  fprintf(stderr, "elftrans-x86: FEX assert: %s\n", msg);
  _exit(125);
}

void MsgHandler(LogMan::DebugLevels level, const char* msg) {
  if (Verbose || level <= LogMan::ERROR) {
    fprintf(stderr, "elftrans-x86: FEX[%d]: %s\n", static_cast<int>(level), msg);
  }
}

uint64_t SysctlU64(const char* name, uint64_t fallback) {
  uint64_t v = 0;
  size_t len = sizeof(v);
  if (sysctlbyname(name, &v, &len, nullptr, 0) == 0) {
    return v;
  }
  uint32_t v32 = 0;
  len = sizeof(v32);
  if (sysctlbyname(name, &v32, &len, nullptr, 0) == 0) {
    return v32;
  }
  return fallback;
}

bool HasFeature(const char* name) {
  return SysctlU64(name, 0) != 0;
}

FEXCore::HostFeatures FetchHostFeatures() {
  FEXCore::HostFeatures F {};
  F.SupportsAtomics = HasFeature("hw.optional.arm.FEAT_LSE");
  F.SupportsRCPC = HasFeature("hw.optional.arm.FEAT_LRCPC");
  F.SupportsTSOImm9 = HasFeature("hw.optional.arm.FEAT_LRCPC2");
  F.SupportsAES = HasFeature("hw.optional.arm.FEAT_AES");
  F.SupportsPMULL_128Bit = HasFeature("hw.optional.arm.FEAT_PMULL");
  F.SupportsSHA = HasFeature("hw.optional.arm.FEAT_SHA1") && HasFeature("hw.optional.arm.FEAT_SHA256");
  F.SupportsCRC = HasFeature("hw.optional.armv8_crc32");
  F.SupportsFlagM = HasFeature("hw.optional.arm.FEAT_FlagM");
  F.SupportsFlagM2 = HasFeature("hw.optional.arm.FEAT_FlagM2");
  F.SupportsFCMA = HasFeature("hw.optional.arm.FEAT_FCMA");
  F.SupportsFRINTTS = HasFeature("hw.optional.arm.FEAT_FRINTTS");
  F.SupportsCSSC = HasFeature("hw.optional.arm.FEAT_CSSC");
  F.SupportsRAND = HasFeature("hw.optional.arm.FEAT_RNG");
  F.SupportsSVE128 = false;
  F.SupportsSVE256 = false;
  F.SupportsAFP = false;
  F.SupportsFloatExceptions = false;
  F.SupportsAVX = false;
  F.SupportsAES256 = false;
  F.Supports3DNow = false;
  F.SupportsCacheMaintenanceOps = false;
  F.DCacheLineSize = 64;
  F.ICacheLineSize = 64;
  F.SupportsPreserveAllABI = false;
  uint64_t ncpu = SysctlU64("hw.ncpu", 1);
  for (uint64_t i = 0; i < ncpu; i++) {
    F.CPUMIDRs.push_back(0);
  }
  return F;
}

void SetupThreadState(FEXCore::Core::InternalThreadState* Thread) {
  constexpr size_t Size = FEXCore::Core::InternalThreadState::CALLRET_STACK_SIZE;
  constexpr size_t Guard = FEXCore::Utils::FEX_PAGE_SIZE;
  void* alloc = mmap(nullptr, Size + 2 * Guard, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (alloc == MAP_FAILED) {
    fprintf(stderr, "elftrans-x86: cannot allocate callret stack\n");
    _exit(126);
  }
  auto* base = static_cast<uint8_t*>(alloc) + Guard;
  mprotect(base, Size, PROT_READ | PROT_WRITE);
  Thread->CallRetStackBase = base;
  Thread->CurrentFrame->State.callret_sp = reinterpret_cast<uint64_t>(base) + Size / 4;

  auto* GDT = new FEXCore::Core::CPUState::gdt_segment[32]();
  auto& CS = GDT[5];
  FEXCore::Core::CPUState::SetGDTBase(&CS, 0);
  FEXCore::Core::CPUState::SetGDTLimit(&CS, 0xF'FFFFU);
  CS.L = 1;
  CS.D = 0;
  CS.P = 1;
  CS.S = 1;
  CS.DPL = 3;
  auto& State = Thread->CurrentFrame->State;
  State.segment_arrays[FEXCore::Core::CPUState::SEGMENT_ARRAY_INDEX_GDT] = GDT;
  State.segment_arrays[FEXCore::Core::CPUState::SEGMENT_ARRAY_INDEX_LDT] = GDT;
  State.cs_idx = (5 << 3) | 3;
  State.cs_cached = 0;
}

class DelegatorStub final : public FEXCore::SignalDelegator {};

class LinuxSyscallHandler final : public FEXCore::HLE::SyscallHandler {
public:
  LinuxSyscallHandler() {
    OSABI = FEXCore::HLE::SyscallOSABI::OS_LINUX64;
  }

  static void LoadRegs(FEXCore::Core::CpuStateFrame* Frame, GuestRegs& r, uint64_t next_rip) {
    auto& S = Frame->State;
    r.rax = S.gregs[REG_RAX]; r.rbx = S.gregs[REG_RBX]; r.rcx = S.gregs[REG_RCX]; r.rdx = S.gregs[REG_RDX];
    r.rsi = S.gregs[REG_RSI]; r.rdi = S.gregs[REG_RDI]; r.rbp = S.gregs[REG_RBP]; r.rsp = S.gregs[REG_RSP];
    r.r8  = S.gregs[REG_R8];  r.r9  = S.gregs[REG_R9];  r.r10 = S.gregs[REG_R10]; r.r11 = S.gregs[REG_R11];
    r.r12 = S.gregs[REG_R12]; r.r13 = S.gregs[REG_R13]; r.r14 = S.gregs[REG_R14]; r.r15 = S.gregs[REG_R15];
    r.rip = next_rip;
    r.rflags = CTX->ReconstructCompactedEFLAGS(Frame->Thread, false, nullptr, 0);
    r.kind = FRAME_SYSCALL;
    r.orig_rax = r.rax;
  }

  static void StoreRegs(FEXCore::Core::CpuStateFrame* Frame, const GuestRegs& r) {
    auto& S = Frame->State;
    S.gregs[REG_RAX] = r.rax; S.gregs[REG_RBX] = r.rbx; S.gregs[REG_RCX] = r.rcx; S.gregs[REG_RDX] = r.rdx;
    S.gregs[REG_RSI] = r.rsi; S.gregs[REG_RDI] = r.rdi; S.gregs[REG_RBP] = r.rbp; S.gregs[REG_RSP] = r.rsp;
    S.gregs[REG_R8]  = r.r8;  S.gregs[REG_R9]  = r.r9;  S.gregs[REG_R10] = r.r10; S.gregs[REG_R11] = r.r11;
    S.gregs[REG_R12] = r.r12; S.gregs[REG_R13] = r.r13; S.gregs[REG_R14] = r.r14; S.gregs[REG_R15] = r.r15;
    CTX->SetFlagsFromCompactedEFLAGS(Frame->Thread, static_cast<uint32_t>(r.rflags));
  }

  uint64_t HandleSyscall(FEXCore::Core::CpuStateFrame* Frame, FEXCore::HLE::SyscallArguments*) override {
    current_frame = Frame;
    auto& S = Frame->State;
    // In FEXCore, S.rip points at the 2-byte syscall instruction itself; elftrans expects rip after it
    const uint64_t syscall_rip = S.rip;
    const uint64_t next_rip = syscall_rip + 2;
    const uint64_t orig_nr = S.gregs[REG_RAX];

    for (;;) {
      GuestRegs r {};
      LoadRegs(Frame, r, next_rip);
      elftrans_dispatch(&r);
      StoreRegs(Frame, r);

      // rt_sigreturn (15): unwind nested signal-handler ExecuteThread back to interrupted syscall
      if (orig_nr == 15 && current_sigret_jmp) {
        S.rip = r.rip;
        siglongjmp(*current_sigret_jmp, 1);
      }
      // SA_RESTART backed rip up to syscall_rip: re-execute the syscall right here
      if (r.rip == syscall_rip) {
        S.rip = syscall_rip;
        continue;
      }
      // Signal delivered (rip redirected to guest handler): run handler in nested ExecuteThread until rt_sigreturn
      if (r.rip != next_rip) {
        uint64_t saved_in_syscall = Frame->InSyscallInfo;
        Frame->InSyscallInfo = 0;
        S.rip = r.rip;
        sigjmp_buf jmp;
        sigjmp_buf* prev = current_sigret_jmp;
        current_sigret_jmp = &jmp;
        if (sigsetjmp(jmp, 0) == 0) {
          CTX->ExecuteThread(Frame->Thread);
        }
        current_sigret_jmp = prev;
        Frame->InSyscallInfo = saved_in_syscall;
        current_frame = Frame;
        // If rt_sigreturn restored rip to syscall_rip (SA_RESTART after handler), loop to restart syscall
        if (S.rip == syscall_rip) {
          continue;
        }
        return S.gregs[REG_RAX];
      }
      return r.rax;
    }
  }

  FEXCore::HLE::ExecutableRangeInfo QueryGuestExecutableRange(FEXCore::Core::InternalThreadState*, uint64_t) override {
    return {0, UINT64_MAX, true};
  }

  std::optional<FEXCore::ExecutableFileSectionInfo> LookupExecutableFileSection(FEXCore::Core::InternalThreadState*, uint64_t) override {
    return std::nullopt;
  }
};

// Minimal x86-64 ELF loader (supports ET_EXEC and ET_DYN, 4KB-aligned ELFs on 16KB hosts, PT_INTERP)
#define PT_LOAD 1U
#define PT_INTERP 3U
#define PT_PHDR 6U
#define PF_X 1U
#define PF_W 2U
#define PF_R 4U

struct ElfHeader {
  unsigned char ident[16];
  uint16_t type, machine;
  uint32_t version;
  uint64_t entry, phoff, shoff;
  uint32_t flags;
  uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
};

struct ProgHeader {
  uint32_t type, flags;
  uint64_t offset, vaddr, paddr, filesz, memsz, align;
};

struct LoadedObject {
  uintptr_t lo, hi, bias, entry, image_phdr;
  int has_interp;
  ProgHeader* ph;
  unsigned phnum;
};

int ReadInterp(const char* path, char* out, size_t cap) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) return -1;
  ElfHeader eh {};
  if (pread(fd, &eh, sizeof(eh), 0) != (ssize_t)sizeof(eh) || memcmp(eh.ident, "\177ELF", 4) ||
      eh.ident[4] != 2 || eh.ident[5] != 1 || eh.machine != 62 ||
      (eh.type != 2 && eh.type != 3) || eh.phentsize != sizeof(ProgHeader) || !eh.phnum || eh.phnum > 128) {
    close(fd);
    return -1;
  }
  ProgHeader ph[128];
  if (pread(fd, ph, eh.phnum * sizeof(ProgHeader), eh.phoff) != (ssize_t)(eh.phnum * sizeof(ProgHeader))) {
    close(fd);
    return -1;
  }
  int found = 0;
  for (unsigned i = 0; i < eh.phnum; ++i) {
    if (ph[i].type == PT_INTERP && ph[i].filesz > 0 && ph[i].filesz < cap) {
      if (pread(fd, out, ph[i].filesz, ph[i].offset) == (ssize_t)ph[i].filesz) {
        out[ph[i].filesz] = 0;
        found = 1;
      }
      break;
    }
  }
  close(fd);
  return found;
}

int MapElf(const char* path, LoadedObject* obj) {
  int fd = open(path, O_RDONLY);
  if (fd < 0) return -1;
  struct stat st {};
  ElfHeader eh {};
  if (fstat(fd, &st) || pread(fd, &eh, sizeof(eh), 0) != (ssize_t)sizeof(eh) ||
      memcmp(eh.ident, "\177ELF", 4) || eh.ident[4] != 2 || eh.ident[5] != 1 || eh.machine != 62 ||
      (eh.type != 2 && eh.type != 3) || eh.phentsize != sizeof(ProgHeader) || !eh.phnum || eh.phnum > 128) {
    close(fd);
    return -1;
  }
  auto* ph = static_cast<ProgHeader*>(malloc(eh.phnum * sizeof(ProgHeader)));
  if (!ph || pread(fd, ph, eh.phnum * sizeof(ProgHeader), eh.phoff) != (ssize_t)(eh.phnum * sizeof(ProgHeader))) {
    free(ph);
    close(fd);
    return -1;
  }
  uintptr_t lo = UINTPTR_MAX, hi = 0;
  obj->has_interp = 0;
  for (unsigned i = 0; i < eh.phnum; ++i) {
    if (ph[i].type == PT_INTERP) obj->has_interp = 1;
    if (ph[i].type != PT_LOAD || !ph[i].memsz) continue;
    if (round_down(ph[i].vaddr) < lo) lo = round_down(ph[i].vaddr);
    if (round_up(ph[i].vaddr + ph[i].memsz) > hi) hi = round_up(ph[i].vaddr + ph[i].memsz);
  }
  void* base = nullptr;
  if (eh.type == 2) {
    mach_vm_address_t at = lo;
    kern_return_t kr = mach_vm_allocate(mach_task_self(), &at, hi - lo, VM_FLAGS_FIXED);
    if (kr != KERN_SUCCESS) {
      fprintf(stderr, "elftrans-x86: %p..%p is in use (%d)\n", (void*)lo, (void*)hi, kr);
      free(ph);
      close(fd);
      return -1;
    }
    base = reinterpret_cast<void*>(lo);
    mprotect(base, hi - lo, PROT_NONE);
  } else {
    base = mmap(nullptr, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (base == MAP_FAILED) {
      free(ph);
      close(fd);
      return -1;
    }
  }
  uintptr_t bias = reinterpret_cast<uintptr_t>(base) - lo;
  // Allocate anonymous RW pages and pread segments (handles 4KB-aligned ELFs on 16KB hosts cleanly,
  // and FEXCore only reads x86_64 code as data — no host PROT_EXEC needed on guest pages!)
  if (mmap(base, hi - lo, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED) {
    free(ph);
    close(fd);
    return -1;
  }
  for (unsigned i = 0; i < eh.phnum; ++i) {
    if (ph[i].type != PT_LOAD || !ph[i].memsz) continue;
    size_t left = (size_t)ph[i].filesz;
    off_t foff = (off_t)ph[i].offset;
    auto* dst = reinterpret_cast<unsigned char*>(bias + ph[i].vaddr);
    while (left) {
      ssize_t n = pread(fd, dst, left, foff);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) { free(ph); close(fd); return -1; }
      dst += n; foff += n; left -= (size_t)n;
    }
    if (ph[i].memsz > ph[i].filesz) {
      memset(reinterpret_cast<void*>(bias + ph[i].vaddr + ph[i].filesz), 0, (size_t)(ph[i].memsz - ph[i].filesz));
    }
  }
  // Apply read-only protections where segments don't overlap a writable page (guest code is read as data by FEX)
  for (unsigned i = 0; i < eh.phnum; ++i) {
    if (ph[i].type != PT_LOAD || !ph[i].memsz) continue;
    int prot = 0;
    if (ph[i].flags & (PF_R | PF_X)) prot |= PROT_READ;
    if (ph[i].flags & PF_W) prot |= PROT_WRITE;
    uintptr_t seg_lo = round_down(ph[i].vaddr), seg_hi = round_up(ph[i].vaddr + ph[i].memsz);
    for (unsigned j = 0; j < eh.phnum; ++j) {
      if (j == i || ph[j].type != PT_LOAD || !ph[j].memsz) continue;
      uintptr_t o_lo = round_down(ph[j].vaddr), o_hi = round_up(ph[j].vaddr + ph[j].memsz);
      if (o_lo < seg_hi && seg_lo < o_hi && (ph[j].flags & PF_W)) prot |= PROT_WRITE;
    }
    mprotect(reinterpret_cast<void*>(bias + seg_lo), seg_hi - seg_lo, prot);
  }
  obj->lo = bias + lo;
  obj->hi = bias + hi;
  obj->bias = bias;
  obj->entry = eh.entry ? bias + eh.entry : 0;
  obj->ph = ph;
  obj->phnum = eh.phnum;
  obj->image_phdr = 0;
  for (unsigned i = 0; i < eh.phnum; ++i) {
    if (ph[i].type == PT_PHDR) obj->image_phdr = bias + ph[i].vaddr;
    else if (!obj->image_phdr && ph[i].type == PT_LOAD && eh.phoff >= ph[i].offset &&
             eh.phoff - ph[i].offset < ph[i].filesz)
      obj->image_phdr = bias + ph[i].vaddr + (eh.phoff - ph[i].offset);
  }
  close(fd);
  return 0;
}

} // namespace

extern "C" {

// elftrans.c's converter and its locks are not part of this program, a fork has none to take along
void elftrans_convert_fork_prepare(void) {}
void elftrans_convert_fork_done(int) {}

void fex_set_fs_base(uint64_t base) {
  if (current_frame) current_frame->State.fs_cached = base;
}

void fex_set_gs_base(uint64_t base) {
  if (current_frame) current_frame->State.gs_cached = base;
}

uint64_t fex_get_gs_base(void) {
  return current_frame ? current_frame->State.gs_cached : 0;
}

_Noreturn void fex_exec_thread(const GuestRegs* regs, uint64_t tls) {
  auto* Thread = CTX->CreateThread(regs->rip, regs->rsp);
  SetupThreadState(Thread);
  auto& S = Thread->CurrentFrame->State;
  S.gregs[REG_RAX] = regs->rax;
  S.gregs[REG_RBX] = regs->rbx;
  S.gregs[REG_RCX] = regs->rcx;
  S.gregs[REG_RDX] = regs->rdx;
  S.gregs[REG_RSI] = regs->rsi;
  S.gregs[REG_RDI] = regs->rdi;
  S.gregs[REG_RBP] = regs->rbp;
  S.gregs[REG_RSP] = regs->rsp;
  S.gregs[REG_R8]  = regs->r8;
  S.gregs[REG_R9]  = regs->r9;
  S.gregs[REG_R10] = regs->r10;
  S.gregs[REG_R11] = regs->r11;
  S.gregs[REG_R12] = regs->r12;
  S.gregs[REG_R13] = regs->r13;
  S.gregs[REG_R14] = regs->r14;
  S.gregs[REG_R15] = regs->r15;
  S.fs_cached = tls;
  CTX->SetFlagsFromCompactedEFLAGS(Thread, static_cast<uint32_t>(regs->rflags));
  current_frame = Thread->CurrentFrame;
  CTX->ExecuteThread(Thread);
  pthread_exit(nullptr);
}

} // extern "C"

int main(int argc, char** argv) {
  extern char** environ;
  elftrans_page = static_cast<size_t>(sysconf(_SC_PAGESIZE));

  const char* verbose = getenv("ELFTRANS_FEX_VERBOSE");
  Verbose = verbose && *verbose && *verbose != '0';

  fds_start();

  const char *argv0 = nullptr, *epolls = nullptr, *spaces = nullptr, *root = nullptr;
  uint64_t inherit_mask = 0, inherit_ignored = 0;
  int from_exec = 0;
  while (argc > 2 && !strncmp(argv[1], "--", 2)) {
    if (!strcmp(argv[1], "--exec")) { from_exec = 1; argv++; argc--; continue; }
    if (argc < 4) break;
    if (!strcmp(argv[1], "--argv0")) argv0 = argv[2];
    else if (!strcmp(argv[1], "--sigmask")) inherit_mask = strtoull(argv[2], nullptr, 16);
    else if (!strcmp(argv[1], "--sigign")) inherit_ignored = strtoull(argv[2], nullptr, 16);
    else if (!strcmp(argv[1], "--epoll")) epolls = argv[2];
    else if (!strcmp(argv[1], "--ns")) spaces = argv[2];
    else if (!strcmp(argv[1], "--root")) root = argv[2];
    else break;
    argv += 2; argc -= 2;
  }
  if (argc < 2) {
    fprintf(stderr, "usage: elftrans-x86 [--root linux-folder] linux-x86_64-elf [args...]\n");
    return 2;
  }
  if (spaces && ns_exec_restore(spaces)) {
    fprintf(stderr, "elftrans-x86: %s: its namespaces could not be set up\n", argv[1]);
    return 1;
  }
  static char program[PATH_MAX];
  if (root) {
    if (ns_use_root(root)) {
      fprintf(stderr, "elftrans-x86: %s: no folder to use as the root\n", root);
      return 1;
    }
    if (ns_root_program(argv[1], program)) {
      fprintf(stderr, "elftrans-x86: %s: not in %s\n", argv[1], root);
      return 127;
    }
    if (!argv0) argv0 = argv[1];
    argv[1] = program;
  }
  if (getenv("ELFTRANS_TRACE")) {
    int n = atoi(getenv("ELFTRANS_TRACE"));
    elftrans_set_trace(n > 1 ? static_cast<unsigned>(n) : 2048);
  }

  char interp[PATH_MAX] = {};
  LoadedObject main_obj {}, interp_obj {};
  int has_interp = ReadInterp(argv[1], interp, sizeof(interp));
  char found[PATH_MAX];
  if (has_interp > 0 && ns_path(AT_FDCWD, interp, 0, found) > 0) strcpy(interp, found);
  if (has_interp < 0 || MapElf(argv[1], &main_obj)) {
    fprintf(stderr, "elftrans-x86: %s: not a Linux x86-64 ELF\n", argv[1]);
    return 1;
  }
  if (has_interp > 0 && MapElf(interp, &interp_obj)) {
    fprintf(stderr, "elftrans-x86: %s: cannot load interpreter %s\n", argv[1], interp);
    return 1;
  }
  guest_library_bias = interp_obj.bias;
  elftrans_set_brk(main_obj.hi);
  if (elftrans_install()) {
    perror("elftrans-x86");
    return 1;
  }
  if (from_exec) signals_inherit(inherit_mask, inherit_ignored);
  if (epolls) events_exec_restore(epolls);

  constexpr size_t STACK_SIZE = 8UL * 1024 * 1024;
  void* stack = mmap(nullptr, STACK_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (stack == MAP_FAILED) { perror("mmap stack"); return 1; }

  size_t env_count = 0;
  while (environ[env_count]) {
    if (++env_count > 4096) return 1;
  }
  size_t guest_count = argc > 2 ? static_cast<size_t>(argc - 2) : 0;
  uintptr_t* rnd = reinterpret_cast<uintptr_t*>(reinterpret_cast<uintptr_t>(stack) + STACK_SIZE) - 2;
  arc4random_buf(rnd, 16);
  size_t words = 1 + 1 + guest_count + 1 + env_count + 1 + 2 * 16;
  uintptr_t* sp = reinterpret_cast<uintptr_t*>((reinterpret_cast<uintptr_t>(rnd - words)) & ~uintptr_t(15));
  uintptr_t* w = sp;
  *w++ = 1 + guest_count;
  guest_argv = reinterpret_cast<const char* const*>(w);
  guest_argc = static_cast<int>(1 + guest_count);
  if (!realpath(argv[1], guest_exe)) snprintf(guest_exe, PATH_MAX, "%s", argv[1]);
  *w++ = reinterpret_cast<uintptr_t>(argv0 ? argv0 : ns_exe() ? ns_exe() : argv[1]);
  for (size_t i = 0; i < guest_count; ++i) *w++ = reinterpret_cast<uintptr_t>(argv[2 + i]);
  *w++ = 0;
  for (size_t i = 0; i < env_count; ++i) {
    *w++ = reinterpret_cast<uintptr_t>(environ[i]) +
           (strncmp(environ[i], GUEST_DYLD, sizeof(GUEST_DYLD) - 1) ? 0 : sizeof(GUEST_DYLD) - 6);
  }
  *w++ = 0;
  const uintptr_t aux[][2] = {
    {3, main_obj.image_phdr}, {4, sizeof(ProgHeader)}, {5, main_obj.phnum}, {6, elftrans_page},
    {7, has_interp > 0 ? interp_obj.bias : 0}, {8, 0}, {9, main_obj.entry},
    {11, ns_uid(getuid())}, {12, ns_uid(geteuid())}, {13, ns_gid(getgid())}, {14, ns_gid(getegid())}, {23, 0},
    {25, reinterpret_cast<uintptr_t>(rnd)}, {31, reinterpret_cast<uintptr_t>(ns_exe() ? ns_exe() : argv[1])}, {0, 0},
  };
  for (const auto& a : aux) { *w++ = a[0]; *w++ = a[1]; }

  LogMan::Throw::InstallHandler(AssertHandler);
  LogMan::Msg::InstallHandler(MsgHandler);
  FEXCore::Config::Initialize();
  FEXCore::Config::Load();
  FEXCore::Config::ReloadMetaLayer();
  FEXCore::Config::Set(FEXCore::Config::CONFIG_IS64BIT_MODE, "1");
  FEXCore::Config::Set(FEXCore::Config::CONFIG_INTERPRETER_INSTALLED, "0");
  FEXCore::Config::Set(FEXCore::Config::CONFIG_APP_FILENAME, argv[1]);
  const char* tso = getenv("ELFTRANS_FEX_TSO");
  FEXCore::Config::Set(FEXCore::Config::CONFIG_TSOENABLED, (tso && *tso == '1') ? "1" : "0");
  FEXCore::Config::Set(FEXCore::Config::CONFIG_SMALLTSCSCALE, "0");

  auto HostFeatures = FetchHostFeatures();
  auto Context = FEXCore::Context::Context::CreateNewContext(HostFeatures);
  CTX = Context.get();
  DelegatorStub Delegator;
  LinuxSyscallHandler Syscalls;
  CTX->SetSignalDelegator(&Delegator);
  CTX->SetSyscallHandler(&Syscalls);
  if (!CTX->InitCore()) {
    fprintf(stderr, "elftrans-x86: FEXCore InitCore failed\n");
    return 1;
  }

  uintptr_t entry = has_interp > 0 ? interp_obj.entry : main_obj.entry;
  auto* Thread = CTX->CreateThread(entry, reinterpret_cast<uintptr_t>(sp));
  SetupThreadState(Thread);
  current_frame = Thread->CurrentFrame;
  Log("starting x86_64 guest at 0x%llx rsp 0x%llx", (unsigned long long)entry, (unsigned long long)sp);
  guest_in_host = 0;
  CTX->ExecuteThread(Thread);
  return 0;
}
