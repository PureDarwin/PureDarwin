// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot runtime for arm64 programs on x86_64 PureDarwin, with the a64x CPU core.
// The kernel runs this for an arm64 Mach-O unless booted with pdpolyglot=0, as
// /usr/libexec/pdpolyglot/runtime <path> <argv[1]>...
// It maps the program and the arm64 dyld, builds the arm64 commpage and the initial
// stack the arm64 kernel would have, and runs dyld's entry, translated to x86-64 by
// the a64x JIT where it can and interpreted where it cannot. Guest addresses are host
// addresses: the guest shares the runtime's address space, as with FEXCore.

#include "Runtime.h"

#include <mach/machine.h>
#include <mach-o/loader.h>

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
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
  SetDyldRange(dyld.Base, dyld.Base + dyld.Size);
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

  InitA64Cpu();
  InitThreads();
  InitSignals();
  GuestThread* mainThread = AdoptCurrentThread();
  GuestThreadStart start {};
  start.Pc = dyld.Entry;
  start.Sp = sp;
  Log("starting dyld at 0x%llx, sp 0x%llx", (unsigned long long)dyld.Entry, (unsigned long long)sp);
  Cpu()->Run(mainThread, start);
  // The main thread called pthread_exit: the process lives on while other threads run
  Log("main thread exited");
  pthread_exit(nullptr);
}
