// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot runtime for arm64 programs on x86_64 PureDarwin, with the a64x CPU core.
// The kernel runs this for an arm64 Mach-O when booted with pdpolyglot=1, as
// /usr/libexec/pdpolyglot/runtime <path> <argv[1]>...
// It maps the program and the arm64 dyld, builds the arm64 commpage and the initial
// stack the arm64 kernel would have, and runs dyld's entry, translated to x86-64 by
// the a64x JIT where it can and interpreted where it cannot. Guest addresses are host
// addresses: the guest shares the runtime's address space, as with FEXCore.

#include "Common.h"

extern "C" {
#include "a64.h"
}

#include <mach/mach_time.h>
#include <mach/machine.h>
#include <mach-o/loader.h>

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ucontext.h>
#include <unistd.h>

#include <string>
#include <vector>

namespace pdpolyglot {
namespace {

// Where the arm64 dyld, libSystem and frameworks live
constexpr const char* Arm64Root = "/usr/libexec/pdpolyglot/arm64";

const GuestArch Arm64Guest = {CPU_TYPE_ARM64, CPU_SUBTYPE_ARM64_ALL, "arm64", Arm64Root, "arm64"};

// arm64 commpage, osfmk/arm/cpu_capabilities.h: the kernel-writable page and the
// read-only page that layout version 1 moved the page shifts to
constexpr uint64_t CommpageRW = 0x0000000FFFFFC000ULL;
constexpr uint64_t CommpageRO = 0x0000000FFFFF4000ULL;
constexpr size_t CommpageSize = 0x1000;

// svc #0x80 with this in w16 is a platform call, its code in x3
constexpr int32_t PlatformSyscall = (int32_t)0x80000000;
// the arm64-only Mach traps the kernel answers in its exception handler
constexpr int32_t TrapAbsoluteTime = -3;
constexpr int32_t TrapContinuousTime = -4;

constexpr uint32_t NZCV_C = 1U << 29;

constexpr uint32_t SysExit = 1;

// BSD calls and Mach traps that replace guest memory, so translated code there goes stale
constexpr uint32_t SysRead = 3;
constexpr uint32_t SysMunmap = 73;
constexpr uint32_t SysPread = 153;
constexpr uint32_t SysMmap = 197;
constexpr int32_t TrapVmAllocate = -10;
constexpr int32_t TrapVmDeallocate = -12;
constexpr int32_t TrapVmMap = -15;

struct cpu CPU;

uint8_t* MapCommpagePage(uint64_t addr) {
  // a hint, not MAP_FIXED: nothing is there yet in a fresh x86_64 map
  void* r = mmap(reinterpret_cast<void*>(addr), CommpageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (r != MAP_FAILED && reinterpret_cast<uint64_t>(r) != addr) {
    munmap(r, CommpageSize);
    errno = ENOMEM;
    r = MAP_FAILED;
  }
  if (r == MAP_FAILED) {
    Die("cannot map the arm64 commpage at 0x%llx: %s", (unsigned long long)addr, strerror(errno));
  }
  return static_cast<uint8_t*>(r);
}

// What arm64 libSystem reads from the commpage. Timebase reads are left to the
// kernel trap (USER_TIMEBASE_NONE) so the guest clock is the host's, in nanoseconds
void MapCommpage() {
  uint8_t* rw = MapCommpagePage(CommpageRW);
  uint8_t* ro = MapCommpagePage(CommpageRO);
  auto put8 = [](uint8_t* p, size_t o, uint8_t v) { p[o] = v; };
  auto put16 = [](uint8_t* p, size_t o, uint16_t v) { memcpy(p + o, &v, sizeof(v)); };
  auto put32 = [](uint8_t* p, size_t o, uint32_t v) { memcpy(p + o, &v, sizeof(v)); };
  auto put64 = [](uint8_t* p, size_t o, uint64_t v) { memcpy(p + o, &v, sizeof(v)); };

  uint64_t ncpu = SysctlU64("hw.ncpu", 1);
  if (ncpu > 255) {
    ncpu = 255;
  }
  // what a64x implements: AdvSIMD with FMA and half-precision conversion, LSE atomics,
  // CRC32, 64 byte cache lines, the TSD in TPIDRRO_EL0
  uint64_t caps = 0x00000020 |               // kCache64
                  0x00000080 |               // kFastThreadLocalStorage
                  0x00000100 | 0x00000200 |  // kHasAdvSIMD kHasAdvSIMD_HPFPCvt
                  0x00000400 | 0x00002000 |  // kHasVfp kHasFMA
                  0x02000000 | 0x04000000 |  // kHasFeatLSE kHasARMv8Crc32
                  ((ncpu & 0xFF) << 16) | (ncpu == 1 ? 0x00008000 : 0);
  for (uint8_t* p : {rw, ro}) {
    memcpy(p, "commpage 64-bit", 16);
    put64(p, 0x010, caps);
    put16(p, 0x01E, 3);  // _COMM_PAGE_THIS_VERSION
    put32(p, 0x020, (uint32_t)caps);
    put8(p, 0x022, (uint8_t)ncpu);
    // the host's page size: 4K. arm64 code that asks gets the truth, segments are 16K aligned anyway
    put8(p, 0x024, 12);
    put8(p, 0x025, 12);
    put16(p, 0x026, 64);
    put8(p, 0x02F, 1);   // one cluster
    put8(p, 0x034, (uint8_t)SysctlU64("hw.activecpu", ncpu));
    put8(p, 0x035, (uint8_t)SysctlU64("hw.physicalcpu_max", ncpu));
    put8(p, 0x036, (uint8_t)SysctlU64("hw.logicalcpu_max", ncpu));
    put8(p, 0x037, 12);  // kernel page shift
    put64(p, 0x038, SysctlU64("hw.memsize", 0));
    put8(p, 0x090, 0);   // USER_TIMEBASE_NONE: mach_absolute_time traps
    put8(p, 0x091, 0);   // no always-on clock: mach_continuous_time traps too
  }
  mprotect(rw, CommpageSize, PROT_READ);
  mprotect(ro, CommpageSize, PROT_READ);
  Log("commpage: %llu cpus, caps 0x%llx", (unsigned long long)ncpu, (unsigned long long)caps);
}

// Guest memory is host memory: a64x's TLB hands out the address itself
u8* UserPage(struct cpu*, u64 va, int) {
  // page zero is never mapped, a64x reads a null host page as MMIO
  return va < 0x1000 ? nullptr : reinterpret_cast<u8*>(va);
}

[[noreturn]] void GuestFault(struct cpu* c, u64 addr, const char* what) {
  Die("guest %s at 0x%llx, pc 0x%llx insn %08x", what, (unsigned long long)addr, (unsigned long long)c->pc, c->cur_insn);
}

int NoMmioRead(struct cpu* c, u64 pa, int, u64*) {
  GuestFault(c, pa, "read of an unmapped address");
}

int NoMmioWrite(struct cpu* c, u64 pa, int, u64) {
  GuestFault(c, pa, "write to an unmapped address");
}

// CNTVCT_EL0 counts the host's nanoseconds, so CNTFRQ_EL0 says 1 GHz
u64 Counter(struct cpu*) {
  return mach_absolute_time();
}

int SysReg(struct cpu*, u32 key, int write, u64* v) {
  constexpr u32 CNTFRQ_EL0 = (3 << 14) | (3 << 11) | (14 << 7) | (0 << 3) | 0;
  if (!write && key == CNTFRQ_EL0) {
    *v = 1000000000ULL;
    return 1;
  }
  return 0;
}

void Platform(struct cpu* c) {
  switch (c->x[3]) {
  case 2:
    // thread_set_cthread_self: the TSD base libSystem reads from TPIDRRO_EL0
    c->tpidrro0 = c->x[0];
    break;
  case 3: c->x[0] = c->tpidrro0; break;
  default: Log("platform call %llu ignored", (unsigned long long)c->x[3]); break;
  }
}

// The guest replaced [addr, addr + len): the JIT drops translations from there before
// its next block. Ranges too large to walk drop everything.
void NoteGuestWrite(struct cpu* c, uint64_t addr, uint64_t len) {
  if (!c->jit || !len) {
    return;
  }
  if (len >= (1ULL << 32)) {
    c->ndirty = DIRTY_MAX + 1;
    c->jit_dirty = 1;
    c->jit_budget = 0;
    return;
  }
  jit_note_write(c, addr, len);
}

// The guest dyld's range: its calls load guest libraries, so only they see the guest root
uint64_t DyldLo, DyldHi;

void Svc(struct cpu* c, u32 imm) {
  if (imm != 0x80) {
    Die("svc #0x%x at 0x%llx", imm, (unsigned long long)(c->pc - 4));
  }
  // the kernel reads the number as a 32-bit value: libsyscall loads w16
  const int32_t x16 = (int32_t)c->x[16];
  if (x16 == PlatformSyscall) {
    Platform(c);
    return;
  }
  if (x16 == TrapAbsoluteTime) {
    c->x[0] = mach_absolute_time();
    return;
  }
  if (x16 == TrapContinuousTime) {
    c->x[0] = mach_continuous_time();
    return;
  }
  uint64_t args[8];
  if (x16 < 0) {
    memcpy(args, c->x, sizeof(args));
    c->x[0] = ForwardMach((uint32_t)-x16, args);
    if (c->x[0] == 0 && x16 == TrapVmDeallocate) {
      NoteGuestWrite(c, args[1], args[2]);
    } else if (c->x[0] == 0 && (x16 == TrapVmAllocate || x16 == TrapVmMap) && args[1]) {
      // the address comes back through the guest's pointer
      NoteGuestWrite(c, *reinterpret_cast<uint64_t*>(args[1]), args[2]);
    }
    return;
  }
  uint32_t number = (uint32_t)x16;
  if (number == 0) {
    // syscall(2): the number in x0, the arguments after it
    number = (uint32_t)c->x[0];
    memcpy(args, c->x + 1, 7 * sizeof(uint64_t));
    args[7] = 0;
  } else {
    memcpy(args, c->x, sizeof(args));
  }
  if (number == SysExit && c->jit) {
    // through libc, so the JIT's atexit report runs (A64X_JITSTATS, A64X_JITCHECK)
    exit((int)args[0]);
  }
  // dyld issues its own svc, libSystem's stubs live elsewhere
  RewriteGuestPaths = c->pc - 4 >= DyldLo && c->pc - 4 < DyldHi;
  CallResult r = ForwardBSD(number, args);
  c->x[0] = r.Value0;
  if (!r.Error) {
    if (number == SysMmap) {
      NoteGuestWrite(c, r.Value0, args[1]);
    } else if (number == SysMunmap) {
      NoteGuestWrite(c, args[0], args[1]);
    } else if (number == SysRead || number == SysPread) {
      NoteGuestWrite(c, args[1], r.Value0);
    }
  }
  if (r.Error) {
    c->nzcv |= NZCV_C;
  } else {
    c->x[1] = r.Value1;
    c->nzcv &= ~NZCV_C;
  }
}

// A fault in the runtime is almost always a guest access to memory it does not have
void FaultReporter(int sig, siginfo_t* info, void* ctx) {
  auto* uc = static_cast<ucontext_t*>(ctx);
  char buf[256];
  int n = snprintf(buf, sizeof(buf), "pdpolyglot: signal %d, addr 0x%llx, host rip 0x%llx, guest pc 0x%llx insn %08x\n", sig,
                   (unsigned long long)info->si_addr, (unsigned long long)uc->uc_mcontext->__ss.__rip, (unsigned long long)CPU.pc,
                   CPU.cur_insn);
  write(2, buf, n);
  for (int r = 0; r < 31; r += 4) {
    n = snprintf(buf, sizeof(buf), "pdpolyglot:  x%d 0x%llx x%d 0x%llx x%d 0x%llx x%d 0x%llx\n", r, (unsigned long long)CPU.x[r], r + 1,
                 (unsigned long long)(r + 1 < 31 ? CPU.x[r + 1] : 0), r + 2, (unsigned long long)(r + 2 < 31 ? CPU.x[r + 2] : 0), r + 3,
                 (unsigned long long)(r + 3 < 31 ? CPU.x[r + 3] : CPU.sp[0]));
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
}

} // namespace
} // namespace pdpolyglot

using namespace pdpolyglot;

int main(int argc, char** argv, char** envp, char** apple) {
  // PDPOLYGLOT_ROOT points at another arm64 root, for trying one without installing it
  static GuestArch guest = Arm64Guest;
  if (const char* root = getenv("PDPOLYGLOT_ROOT"); root && *root == '/') {
    guest.Root = root;
  }
  Guest = &guest;
  const char* verbose = getenv("PDPOLYGLOT_VERBOSE");
  Verbose = verbose && *verbose && *verbose != '0';
  InstallFaultReporter();

  if (argc < 2) {
    fprintf(stderr, "usage: %s <arm64 program> [args...]\n", argv[0]);
    return 64;
  }
  const char* program = argv[1];
  Log("translating %s", program);

  // The commpage addresses must be claimed before anything else lands there
  MapCommpage();

  LoadedImage mainImage = MapMachO(program, MH_EXECUTE);
  std::string dyldName = mainImage.Dylinker.empty() ? "/usr/lib/dyld" : mainImage.Dylinker;
  char dyldBuf[1024];
  const char* dyldPath = MapGuestPath(dyldName.c_str(), dyldBuf, sizeof(dyldBuf));
  LoadedImage dyld = MapMachO(dyldPath, MH_DYLINKER);
  if (!dyld.Entry) {
    Die("%s: no LC_UNIXTHREAD entry", dyldPath);
  }
  DyldLo = dyld.Base;
  DyldHi = dyld.Base + dyld.Size;
  Log("main image at 0x%llx, dyld %s at 0x%llx entry 0x%llx", (unsigned long long)mainImage.Header, dyldPath,
      (unsigned long long)dyld.Header, (unsigned long long)dyld.Entry);

  std::vector<std::string> args;
  args.emplace_back(program);
  for (int i = 2; i < argc; i++) {
    args.emplace_back(argv[i]);
  }
  std::vector<std::string> appleArgs = GuestAppleStrings(program, apple);
  // libpthread learns the main thread's stack from the kernel, so describe the guest's:
  // its top and size, then the allocation
  GuestStack stack = AllocateStack();
  {
    char value[128];
    snprintf(value, sizeof(value), "main_stack=0x%llx,0x%llx,0x%llx,0x%llx", (unsigned long long)(stack.Lo + stack.Size),
             (unsigned long long)stack.Size, (unsigned long long)stack.Lo, (unsigned long long)stack.Size);
    appleArgs.emplace_back(value);
  }
  uint64_t sp = BuildStack(stack, mainImage.Header, args, envp, appleArgs);

  static struct machine M = {};
  M.user_page = UserPage;
  M.mmio_read = NoMmioRead;
  M.mmio_write = NoMmioWrite;
  M.svc = Svc;
  M.counter = Counter;
  M.sysreg = SysReg;

  cpu_reset(&CPU);
  CPU.user = 1;
  CPU.el = 0;
  CPU.m = &M;
  // FP and AdvSIMD enabled at EL0
  CPU.cpacr = 3 << 20;
  CPU.sp[0] = sp;
  CPU.pc = dyld.Entry;
  if (const char* trace = getenv("PDPOLYGLOT_TRACE")) {
    // PDPOLYGLOT_TRACE=lo:hi dumps registers before every instruction in [lo, hi)
    CPU.trace = 1;
    sscanf(trace, "%llx:%llx", (unsigned long long*)&CPU.trace_lo, (unsigned long long*)&CPU.trace_hi);
  }
  // PDPOLYGLOT_NOJIT=1 interprets everything, for comparing and bisecting
  const char* nojit = getenv("PDPOLYGLOT_NOJIT");
  if (!(nojit && *nojit && *nojit != '0')) {
    jit_init(&CPU);
  }
  if (CPU.jit) {
    // one byte per page, hashed: the whole address space would not fit, and a hit only
    // sends the store to the JIT's exact list of pages with code
    CPU.codemap_mask = (1U << 22) - 1;
    CPU.codemap_base = 0;
    CPU.codemap_pages = CPU.codemap_mask + 1;
    CPU.codemap = static_cast<u8*>(calloc(CPU.codemap_pages, 1));
  }
  Log("%s, starting dyld at 0x%llx, sp 0x%llx", CPU.jit ? "JIT" : "interpreter", (unsigned long long)dyld.Entry, (unsigned long long)sp);
  // The guest leaves through exit(), which ends this process
  for (;;) {
    cpu_run(&CPU, ~0ULL >> 1);
  }
}
