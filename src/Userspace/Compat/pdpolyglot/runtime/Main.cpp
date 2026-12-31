// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot runtime: the kernel runs this for an x86_64 Mach-O unless booted with
// pdpolyglot=0, as /usr/libexec/pdpolyglot/runtime <path> <argv[1]>...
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
namespace {

const GuestArch X86Guest = {CPU_TYPE_X86_64, CPU_SUBTYPE_X86_64_ALL, "x86_64", X86Root, "x86_64"};

class DelegatorStub final : public FEXCore::SignalDelegator {};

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

void MsgHandler(LogMan::DebugLevels Level, const char* Message) {
  if (Level > LogMan::INFO && !Verbose) {
    return;
  }
  fprintf(stderr, "pdpolyglot: fex: %s\n", Message);
}

void AssertHandler(const char* Message) {
  fprintf(stderr, "pdpolyglot: fex assert: %s\n", Message);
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

} // namespace
} // namespace pdpolyglot

using namespace pdpolyglot;

int main(int argc, char** argv, char** envp, char** apple) {
  Guest = &X86Guest;
  const char* verbose = getenv("PDPOLYGLOT_VERBOSE");
  Verbose = verbose && *verbose && *verbose != '0';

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
  // x86 memory ordering, which threaded guests rely on: ordered loads and stores, with
  // unaligned ones rewritten from the SIGBUS handler. PDPOLYGLOT_TSO=0 turns it off.
  {
    const char* tso = getenv("PDPOLYGLOT_TSO");
    const bool off = tso && *tso == '0';
    FEXCore::Config::Set(FEXCore::Config::CONFIG_TSOENABLED, off ? "0" : "1");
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

  Log("starting FEXCore");
  auto HostFeatures = FetchHostFeatures();
  // Both outlive main: other guest threads keep running when the main thread exits
  CTX = FEXCore::Context::Context::CreateNewContext(HostFeatures).release();
  static DelegatorStub Delegator;
  auto* Syscalls = CreateSyscallHandler();
  CTX->SetSignalDelegator(&Delegator);
  CTX->SetSyscallHandler(Syscalls);
  if (!CTX->InitCore()) {
    Die("FEXCore failed to initialise");
  }

  InitFexCpu(&Delegator);
  InitThreads();
  InitSignals();
  GuestThread* mainThread = AdoptCurrentThread();
  GuestThreadStart start {};
  start.Pc = dyld.Entry;
  start.Sp = sp;
  Log("starting dyld at 0x%llx, rsp 0x%llx", (unsigned long long)dyld.Entry, (unsigned long long)sp);
  Cpu()->Run(mainThread, start);
  // The main thread called pthread_exit: the process lives on while other threads run
  Log("main thread exited");
  pthread_exit(nullptr);
}
