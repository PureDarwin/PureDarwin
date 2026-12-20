// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot runtime: the kernel runs this for an x86_64 Mach-O when booted with
// pdpolyglot=1, as /usr/libexec/pdpolyglot/runtime <path> <argv[1]>...
// It maps the program and the x86_64 dyld, builds the x86_64 commpage and the
// initial stack the x86_64 kernel would have, and runs dyld's entry in FEXCore.

#include "Runtime.h"

#include <FEXCore/Config/Config.h>
#include <FEXCore/Core/Context.h>
#include <FEXCore/Core/CoreState.h>
#include <FEXCore/Core/HostFeatures.h>
#include <FEXCore/Core/SignalDelegator.h>
#include <FEXCore/Debug/InternalThreadState.h>
#include <FEXCore/HLE/SyscallHandler.h>
#include <FEXCore/Utils/LogManager.h>

#include <mach-o/fat.h>
#include <mach-o/loader.h>
#include <mach/machine.h>

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <unistd.h>

#include <signal.h>
#include <sys/ucontext.h>
#include <mach-o/dyld.h>

#include <string>
#include <vector>

namespace pdpolyglot {

FEXCore::Context::Context* CTX;
bool Verbose;

void Log(const char* fmt, ...) {
  if (!Verbose) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "pdpolyglot: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
}

void Die(const char* fmt, ...) {
  va_list ap;
  va_start(ap, fmt);
  fprintf(stderr, "pdpolyglot: ");
  vfprintf(stderr, fmt, ap);
  fprintf(stderr, "\n");
  va_end(ap);
  _exit(127);
}

const char* MapGuestPath(const char* path, char* buf, size_t bufSize) {
  if (!path || path[0] != '/') {
    return path;
  }
  // already inside the root, or the root itself
  size_t rootLen = strlen(X86Root);
  if (strncmp(path, X86Root, rootLen) == 0 && (path[rootLen] == '/' || path[rootLen] == '\0')) {
    return path;
  }
  if (snprintf(buf, bufSize, "%s%s", X86Root, path) >= (int)bufSize) {
    return path;
  }
  struct stat st;
  if (lstat(buf, &st) != 0) {
    return path;
  }
  return buf;
}

namespace {

class DelegatorStub final : public FEXCore::SignalDelegator {};

uint64_t SysctlU64(const char* name, uint64_t fallback) {
  uint64_t v64 = 0;
  size_t len = sizeof(v64);
  if (sysctlbyname(name, &v64, &len, nullptr, 0) != 0) {
    return fallback;
  }
  if (len == sizeof(uint32_t)) {
    uint32_t v32;
    memcpy(&v32, &v64, sizeof(v32));
    return v32;
  }
  return v64;
}

bool HasFeature(const char* name) {
  return SysctlU64(name, 0) != 0;
}

FEXCore::HostFeatures FetchHostFeatures() {
  FEXCore::HostFeatures F {};
  // The ID registers trap at EL0 on Darwin; the kernel publishes them as sysctls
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
  // Wider vectors and float traps need kernel state handling that is not there yet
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

FEXCore::Core::InternalThreadState* MainThread;

// Verbose runs report where the runtime itself faulted, relative to its load address
void FaultReporter(int sig, siginfo_t* info, void* ctx) {
  auto* uc = static_cast<ucontext_t*>(ctx);
  uint64_t pc = uc->uc_mcontext->__ss.__pc;
  uint64_t lr = uc->uc_mcontext->__ss.__lr;
  uint64_t base = reinterpret_cast<uint64_t>(&FaultReporter);
  char buf[256];
  int n = snprintf(buf, sizeof(buf), "pdpolyglot: signal %d at pc 0x%llx (FaultReporter%+lld) lr 0x%llx (FaultReporter%+lld) addr 0x%llx\n", sig,
                   (unsigned long long)pc, (unsigned long long)(pc - base), (unsigned long long)lr, (unsigned long long)(lr - base),
                   (unsigned long long)info->si_addr);
  write(2, buf, n);
  for (int r = 0; r < 29; r += 4) {
    n = snprintf(buf, sizeof(buf), "pdpolyglot:  x%d 0x%llx x%d 0x%llx x%d 0x%llx x%d 0x%llx\n", r, (unsigned long long)uc->uc_mcontext->__ss.__x[r],
                 r + 1, (unsigned long long)(r + 1 < 29 ? uc->uc_mcontext->__ss.__x[r + 1] : 0), r + 2,
                 (unsigned long long)(r + 2 < 29 ? uc->uc_mcontext->__ss.__x[r + 2] : 0), r + 3,
                 (unsigned long long)(r + 3 < 29 ? uc->uc_mcontext->__ss.__x[r + 3] : 0));
    write(2, buf, n);
  }
  {
    auto* code = reinterpret_cast<const uint32_t*>(pc);
    n = snprintf(buf, sizeof(buf), "pdpolyglot:  code %08x %08x %08x %08x [%08x] %08x %08x\n", code[-4], code[-3], code[-2], code[-1], code[0],
                 code[1], code[2]);
    write(2, buf, n);
  }
  if (MainThread) {
    auto& S = MainThread->CurrentFrame->State;
    n = snprintf(buf, sizeof(buf), "pdpolyglot: guest rip 0x%llx rax 0x%llx rdi 0x%llx rsi 0x%llx rsp 0x%llx gs 0x%llx\n", (unsigned long long)S.rip,
                 (unsigned long long)S.gregs[0], (unsigned long long)S.gregs[7], (unsigned long long)S.gregs[6], (unsigned long long)S.gregs[4],
                 (unsigned long long)S.gs_cached);
    write(2, buf, n);
  }
  _exit(128 + sig);
}

void InstallFaultReporter() {
  struct sigaction sa {};
  sa.sa_sigaction = FaultReporter;
  sa.sa_flags = SA_SIGINFO;
  sigaction(SIGSEGV, &sa, nullptr);
  sigaction(SIGBUS, &sa, nullptr);
  sigaction(SIGILL, &sa, nullptr);
  sigaction(SIGTRAP, &sa, nullptr);
}

void MsgHandler(LogMan::DebugLevels Level, const char* Message) {
  if (Level > LogMan::INFO && !Verbose) {
    return;
  }
  fprintf(stderr, "pdpolyglot: fex: %s\n", Message);
}

void AssertHandler(const char* Message) {
  fprintf(stderr, "pdpolyglot: fex assert: %s\n", Message);
}

struct LoadedImage {
  uint64_t Base;      // where the image's lowest segment landed
  uint64_t Slide;     // Base - lowest vmaddr
  uint64_t Header;    // mach_header address
  uint64_t Entry;     // LC_UNIXTHREAD rip, slid; 0 if none
  uint64_t EntryOff;  // LC_MAIN entryoff; 0 if none
  std::string Dylinker;
};

// Finds the x86_64 image in a thin or fat file. Returns its file offset and size.
bool FindX86Slice(int fd, off_t& off, off_t& size) {
  struct stat st;
  if (fstat(fd, &st) != 0) {
    return false;
  }
  uint32_t magic;
  if (pread(fd, &magic, sizeof(magic), 0) != sizeof(magic)) {
    return false;
  }
  if (magic == MH_MAGIC_64) {
    off = 0;
    size = st.st_size;
    return true;
  }
  if (magic == FAT_CIGAM || magic == FAT_CIGAM_64) {
    fat_header fh;
    pread(fd, &fh, sizeof(fh), 0);
    uint32_t n = OSSwapBigToHostInt32(fh.nfat_arch);
    bool is64 = magic == FAT_CIGAM_64;
    for (uint32_t i = 0; i < n && i < 32; i++) {
      if (is64) {
        fat_arch_64 fa;
        pread(fd, &fa, sizeof(fa), sizeof(fh) + i * sizeof(fa));
        if ((cpu_type_t)OSSwapBigToHostInt32(fa.cputype) == CPU_TYPE_X86_64) {
          off = OSSwapBigToHostInt64(fa.offset);
          size = OSSwapBigToHostInt64(fa.size);
          return true;
        }
      } else {
        fat_arch fa;
        pread(fd, &fa, sizeof(fa), sizeof(fh) + i * sizeof(fa));
        if ((cpu_type_t)OSSwapBigToHostInt32(fa.cputype) == CPU_TYPE_X86_64) {
          off = OSSwapBigToHostInt32(fa.offset);
          size = OSSwapBigToHostInt32(fa.size);
          return true;
        }
      }
    }
  }
  return false;
}

int ProtFromVM(vm_prot_t p) {
  int prot = 0;
  if (p & VM_PROT_READ) {
    prot |= PROT_READ;
  }
  if (p & VM_PROT_WRITE) {
    prot |= PROT_WRITE;
  }
  if (p & VM_PROT_EXECUTE) {
    prot |= PROT_EXEC;
  }
  // FEXCore reads guest code, it never runs it: readable is what matters,
  // and W^X forbids writable+executable file mappings
  if (prot != 0) {
    prot |= PROT_READ;
  }
  if ((prot & PROT_WRITE) && (prot & PROT_EXEC)) {
    prot &= ~PROT_EXEC;
  }
  return prot;
}

LoadedImage MapMachO(const char* path, uint32_t wantType) {
  LoadedImage img {};
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    Die("cannot open %s: %s", path, strerror(errno));
  }
  off_t sliceOff = 0, sliceSize = 0;
  if (!FindX86Slice(fd, sliceOff, sliceSize)) {
    Die("%s: no x86_64 image", path);
  }
  mach_header_64 mh;
  if (pread(fd, &mh, sizeof(mh), sliceOff) != sizeof(mh) || mh.magic != MH_MAGIC_64 || mh.cputype != CPU_TYPE_X86_64) {
    Die("%s: not an x86_64 Mach-O", path);
  }
  if (mh.filetype != wantType) {
    Die("%s: unexpected Mach-O file type %u", path, mh.filetype);
  }
  std::vector<uint8_t> cmds(mh.sizeofcmds);
  if (pread(fd, cmds.data(), cmds.size(), sliceOff + sizeof(mh)) != (ssize_t)cmds.size()) {
    Die("%s: short load commands", path);
  }

  // span of everything but __PAGEZERO
  uint64_t lo = UINT64_MAX, hi = 0;
  for (size_t off = 0, i = 0; i < mh.ncmds && off + sizeof(load_command) <= cmds.size(); i++) {
    auto* lc = reinterpret_cast<load_command*>(cmds.data() + off);
    if (lc->cmd == LC_SEGMENT_64) {
      auto* sc = reinterpret_cast<segment_command_64*>(lc);
      if (sc->initprot != 0 || sc->maxprot != 0) {
        lo = std::min<uint64_t>(lo, sc->vmaddr);
        hi = std::max<uint64_t>(hi, sc->vmaddr + sc->vmsize);
      }
    }
    off += lc->cmdsize;
  }
  if (lo >= hi) {
    Die("%s: no segments", path);
  }
  lo &= ~0xFFFULL;
  hi = (hi + 0xFFF) & ~0xFFFULL;

  // Non-PIE executables want their link address; PIE ones and dyld go anywhere
  bool fixed = mh.filetype == MH_EXECUTE && !(mh.flags & MH_PIE);
  void* want = fixed ? reinterpret_cast<void*>(lo) : reinterpret_cast<void*>(0x100000000ULL);
  void* base = mmap(want, hi - lo, PROT_NONE, MAP_PRIVATE | MAP_ANON | (fixed ? MAP_FIXED : 0), -1, 0);
  if (base == MAP_FAILED) {
    Die("%s: cannot reserve %llu bytes: %s", path, (unsigned long long)(hi - lo), strerror(errno));
  }
  img.Base = reinterpret_cast<uint64_t>(base);
  img.Slide = img.Base - lo;

  for (size_t off = 0, i = 0; i < mh.ncmds && off + sizeof(load_command) <= cmds.size(); i++) {
    auto* lc = reinterpret_cast<load_command*>(cmds.data() + off);
    if (lc->cmd == LC_SEGMENT_64) {
      auto* sc = reinterpret_cast<segment_command_64*>(lc);
      if (sc->initprot == 0 && sc->maxprot == 0) {
        off += lc->cmdsize;
        continue;
      }
      uint64_t addr = sc->vmaddr + img.Slide;
      int prot = ProtFromVM(sc->initprot);
      uint64_t fileMapped = (sc->filesize + 0xFFF) & ~0xFFFULL;
      if (sc->filesize) {
        void* r = mmap(reinterpret_cast<void*>(addr), fileMapped, prot | PROT_READ, MAP_PRIVATE | MAP_FIXED, fd, sliceOff + sc->fileoff);
        if (r == MAP_FAILED) {
          Die("%s: cannot map %.16s: %s", path, sc->segname, strerror(errno));
        }
        // the rest of a partial last page is zero fill
        if ((sc->filesize & 0xFFF) && (prot & PROT_WRITE)) {
          memset(reinterpret_cast<void*>(addr + sc->filesize), 0, fileMapped - sc->filesize);
        }
        if (sc->fileoff == 0) {
          img.Header = addr;
        }
      }
      if (sc->vmsize > fileMapped) {
        void* r = mmap(reinterpret_cast<void*>(addr + fileMapped), sc->vmsize - fileMapped, prot, MAP_PRIVATE | MAP_FIXED | MAP_ANON, -1, 0);
        if (r == MAP_FAILED) {
          Die("%s: cannot zero fill %.16s: %s", path, sc->segname, strerror(errno));
        }
      }
      Log("%s: %.16s at 0x%llx size 0x%llx prot %d", path, sc->segname, (unsigned long long)addr, (unsigned long long)sc->vmsize, prot);
    } else if (lc->cmd == LC_UNIXTHREAD) {
      // cmd, cmdsize, flavor, count, then x86_thread_state64_t: rip is the 17th register
      auto* words = reinterpret_cast<uint32_t*>(lc);
      if (words[2] == 4 /* x86_THREAD_STATE64 */) {
        uint64_t rip;
        memcpy(&rip, reinterpret_cast<uint8_t*>(lc) + 16 + 16 * 8, sizeof(rip));
        img.Entry = rip + img.Slide;
      }
    } else if (lc->cmd == LC_MAIN) {
      img.EntryOff = reinterpret_cast<entry_point_command*>(lc)->entryoff;
    } else if (lc->cmd == LC_LOAD_DYLINKER) {
      auto* dc = reinterpret_cast<dylinker_command*>(lc);
      img.Dylinker = reinterpret_cast<const char*>(lc) + dc->name.offset;
    }
    off += lc->cmdsize;
  }
  close(fd);
  if (!img.Header) {
    Die("%s: no segment maps the Mach-O header", path);
  }
  return img;
}

// The x86_64 commpage at 0x7fffffe00000: what x86_64 libSystem reads directly
void MapCommpage() {
  // a hint, not MAP_FIXED: nothing is there yet, and a fixed mapping draws an EXC_GUARD
  void* r = mmap(reinterpret_cast<void*>(X86CommpageBase), X86CommpageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (r != MAP_FAILED && reinterpret_cast<uint64_t>(r) != X86CommpageBase) {
    munmap(r, X86CommpageSize);
    errno = ENOMEM;
    r = MAP_FAILED;
  }
  if (r == MAP_FAILED) {
    Die("cannot map the x86_64 commpage at 0x%llx: %s (kernel without pdpolyglot map support?)", (unsigned long long)X86CommpageBase,
        strerror(errno));
  }
  auto* page = static_cast<uint8_t*>(r);
  auto put8 = [&](size_t o, uint8_t v) { page[o] = v; };
  auto put16 = [&](size_t o, uint16_t v) { memcpy(page + o, &v, sizeof(v)); };
  auto put32 = [&](size_t o, uint32_t v) { memcpy(page + o, &v, sizeof(v)); };
  auto put64 = [&](size_t o, uint64_t v) { memcpy(page + o, &v, sizeof(v)); };

  memcpy(page, "commpage 64-bit", 16);
  uint64_t ncpu = SysctlU64("hw.ncpu", 1);
  uint64_t caps = 0x00000001 | 0x00000002 | 0x00000004 | 0x00000008 | // MMX SSE SSE2 SSE3
                  0x00000020 |                                         // 64 byte cache lines
                  0x00000100 | 0x00000200 | 0x00000400 | 0x00000800 | // SSSE3 64-bit SSE4.1 SSE4.2
                  ((ncpu & 0xFF) << 16) | (ncpu == 1 ? 0x00008000 : 0) |
                  0x4000000000000000ULL; // kIsTranslated
  put64(0x010, caps);
  put16(0x01E, 14);                       // _COMM_PAGE_THIS_VERSION
  put32(0x020, (uint32_t)caps);
  put8(0x022, (uint8_t)ncpu);
  put16(0x026, 64);
  put8(0x034, (uint8_t)SysctlU64("hw.activecpu", ncpu));
  put8(0x035, (uint8_t)SysctlU64("hw.physicalcpu_max", ncpu));
  put8(0x036, (uint8_t)SysctlU64("hw.logicalcpu_max", ncpu));
  put8(0x037, 1);
  put64(0x038, SysctlU64("hw.memsize", 0));
  put32(0x040, 0x0f817246);               // CPUFAMILY_INTEL_KABYLAKE, a plain SSE4.2 part
  put8(0x04D, 12);
  put8(0x04E, 12);

  // nanotime: rdtsc in FEXCore reads CNTVCT_EL0, so describe that counter.
  // ns = (((tsc - 0) << shift) * scale) >> 32, scale must fit in 32 bits
  // The counter's own frequency register, not hw.tbfrequency: the kernel's timebase can be
  // a scaled view of it, while the guest reads the raw counter
  uint64_t freq;
  __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
  if (!freq) {
    freq = SysctlU64("hw.tbfrequency", 24000000);
  }
  uint32_t shift = 0;
  unsigned __int128 scale = 0;
  for (shift = 0; shift < 32; shift++) {
    scale = ((unsigned __int128)1000000000ULL << 32) / ((unsigned __int128)freq << shift);
    if (scale <= 0xFFFFFFFFULL) {
      break;
    }
  }
  put64(0x050, 0);                        // _COMM_PAGE_NT_TSC_BASE
  put32(0x058, (uint32_t)scale);          // _COMM_PAGE_NT_SCALE
  put32(0x05c, shift);                    // _COMM_PAGE_NT_SHIFT
  put64(0x060, 0);                        // _COMM_PAGE_NT_NS_BASE
  put32(0x068, 1);                        // _COMM_PAGE_NT_GENERATION, never changes
  put32(0x06c, 0);                        // _COMM_PAGE_GTOD_GENERATION 0: gettimeofday takes the system call
  Log("commpage: %llu cpus, timebase %llu Hz, shift %u scale 0x%x", (unsigned long long)ncpu, (unsigned long long)freq, shift,
      (uint32_t)scale);

  mprotect(r, X86CommpageSize, PROT_READ);
}

// The stack the x86_64 kernel hands dyld: mach_header, argc, argv, envp, apple, strings
uint64_t BuildStack(uint64_t mainHeader, const std::vector<std::string>& args, char** envp, const std::vector<std::string>& apple) {
  const size_t stackSize = 8 * 1024 * 1024;
  void* r = mmap(nullptr, stackSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (r == MAP_FAILED) {
    Die("cannot allocate the guest stack");
  }
  uint64_t top = reinterpret_cast<uint64_t>(r) + stackSize;

  std::vector<std::string> env;
  for (char** e = envp; e && *e; e++) {
    env.emplace_back(*e);
  }

  // strings first, at the top
  uint64_t sp = top;
  auto pushString = [&](const std::string& s) {
    sp -= s.size() + 1;
    memcpy(reinterpret_cast<void*>(sp), s.c_str(), s.size() + 1);
    return sp;
  };
  std::vector<uint64_t> argPtrs, envPtrs, applePtrs;
  for (auto& s : apple) {
    applePtrs.push_back(pushString(s));
  }
  for (auto& s : env) {
    envPtrs.push_back(pushString(s));
  }
  for (auto& s : args) {
    argPtrs.push_back(pushString(s));
  }
  sp &= ~0xFULL;

  size_t words = 1 + 1 + argPtrs.size() + 1 + envPtrs.size() + 1 + applePtrs.size() + 1;
  sp -= words * 8;
  sp &= ~0xFULL;
  auto* w = reinterpret_cast<uint64_t*>(sp);
  size_t i = 0;
  w[i++] = mainHeader;
  w[i++] = argPtrs.size();
  for (auto p : argPtrs) {
    w[i++] = p;
  }
  w[i++] = 0;
  for (auto p : envPtrs) {
    w[i++] = p;
  }
  w[i++] = 0;
  for (auto p : applePtrs) {
    w[i++] = p;
  }
  w[i++] = 0;
  return sp;
}

} // namespace
} // namespace pdpolyglot

using namespace pdpolyglot;

int main(int argc, char** argv, char** envp, char** apple) {
  const char* verbose = getenv("PDPOLYGLOT_VERBOSE");
  Verbose = verbose && *verbose && *verbose != '0';
  if (Verbose) {
    InstallFaultReporter();
  }

  if (argc < 2) {
    fprintf(stderr, "usage: %s <x86_64 program> [args...]\n", argv[0]);
    return 64;
  }
  const char* program = argv[1];
  Log("translating %s", program);

  LogMan::Throw::InstallHandler(AssertHandler);
  LogMan::Msg::InstallHandler(MsgHandler);

  Log("config");
  FEXCore::Config::Initialize();
  Log("config load");
  FEXCore::Config::Load();
  Log("config meta");
  FEXCore::Config::ReloadMetaLayer();
  Log("config set");
  FEXCore::Config::Set(FEXCore::Config::CONFIG_IS64BIT_MODE, "1");
  FEXCore::Config::Set(FEXCore::Config::CONFIG_INTERPRETER_INSTALLED, "0");
  FEXCore::Config::Set(FEXCore::Config::CONFIG_APP_FILENAME, program);
  // x86 memory ordering costs barriers or LRCPC loads that fault when unaligned, and FEXCore
  // rewrites those from its fault handler, which phase 1 does not have yet. Guests run on
  // one thread so far, where ordering is moot: TSO emulation stays off unless PDPOLYGLOT_TSO=1
  {
    const char* tso = getenv("PDPOLYGLOT_TSO");
    const bool on = tso && *tso == '1';
    FEXCore::Config::Set(FEXCore::Config::CONFIG_TSOENABLED, on ? "1" : "0");
  }
  // rdtsc reads the raw counter, which the x86_64 commpage describes
  FEXCore::Config::Set(FEXCore::Config::CONFIG_SMALLTSCSCALE, "0");
  // debugging aid: PDPOLYGLOT_MAXINST=1 makes every guest instruction its own block
  if (const char* maxInst = getenv("PDPOLYGLOT_MAXINST")) {
    FEXCore::Config::Set(FEXCore::Config::CONFIG_MAXINST, maxInst);
    FEXCore::Config::Set(FEXCore::Config::CONFIG_MULTIBLOCK, "0");
  }

  Log("commpage");
  // Order matters: the commpage address must be claimed before anything else lands there
  MapCommpage();

  LoadedImage mainImage = MapMachO(program, MH_EXECUTE);
  std::string dyldName = mainImage.Dylinker.empty() ? "/usr/lib/dyld" : mainImage.Dylinker;
  char dyldBuf[1024];
  const char* dyldPath = MapGuestPath(dyldName.c_str(), dyldBuf, sizeof(dyldBuf));
  LoadedImage dyld = MapMachO(dyldPath, MH_DYLINKER);
  if (!dyld.Entry) {
    Die("%s: no LC_UNIXTHREAD entry", dyldPath);
  }
  Log("main image at 0x%llx, dyld %s at 0x%llx entry 0x%llx", (unsigned long long)mainImage.Header, dyldPath,
      (unsigned long long)dyld.Header, (unsigned long long)dyld.Entry);

  std::vector<std::string> args;
  args.emplace_back(program);
  for (int i = 2; i < argc; i++) {
    args.emplace_back(argv[i]);
  }
  std::vector<std::string> appleArgs;
  appleArgs.push_back(std::string("executable_path=") + program);
  for (char** a = apple; a && *a; a++) {
    if (strncmp(*a, "executable_path=", 16) == 0 || strncmp(*a, "executable_file=", 16) == 0 || strncmp(*a, "dyld_file=", 10) == 0 ||
        strncmp(*a, "executable_cdhash=", 18) == 0) {
      continue;
    }
    appleArgs.emplace_back(*a);
  }
  uint64_t sp = BuildStack(mainImage.Header, args, envp, appleArgs);

  Log("starting FEXCore");
  auto HostFeatures = FetchHostFeatures();
  auto Context = FEXCore::Context::Context::CreateNewContext(HostFeatures);
  CTX = Context.get();
  DelegatorStub Delegator;
  auto* Syscalls = CreateSyscallHandler();
  CTX->SetSignalDelegator(&Delegator);
  CTX->SetSyscallHandler(Syscalls);
  if (!CTX->InitCore()) {
    Die("FEXCore failed to initialise");
  }

  auto* Thread = CTX->CreateThread(dyld.Entry, sp);
  MainThread = Thread;

  // FEXCore's call-return prediction stack, with a guard page on each side. Phase 1 has
  // no fault handler to rewind it on imbalance, so it starts a quarter of the way up.
  {
    constexpr size_t Size = FEXCore::Core::InternalThreadState::CALLRET_STACK_SIZE;
    constexpr size_t Guard = FEXCore::Utils::FEX_PAGE_SIZE;
    void* alloc = mmap(nullptr, Size + 2 * Guard, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
    if (alloc == MAP_FAILED) {
      Die("cannot allocate the call-return stack");
    }
    auto base = reinterpret_cast<uint8_t*>(alloc) + Guard;
    mprotect(base, Size, PROT_READ | PROT_WRITE);
    Thread->CallRetStackBase = base;
    Thread->CurrentFrame->State.callret_sp = reinterpret_cast<uint64_t>(base) + Size / 4;
  }

  // FEXCore decodes through the code segment descriptor: a flat 64-bit user CS
  // at the x86_64 kernel's selector, 0x2b (GDT index 5, RPL 3)
  {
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
  Log("starting dyld at 0x%llx, rsp 0x%llx", (unsigned long long)dyld.Entry, (unsigned long long)sp);
  CTX->ExecuteThread(Thread);
  // The guest leaves through exit(); getting here means the core stopped on its own
  Die("guest stopped at rip 0x%llx", (unsigned long long)Thread->CurrentFrame->State.rip);
}
