// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: the pieces both directions share. Host and guest are both Darwin with
// the same LP64 structures, so the guest Mach-O loader, the initial stack, guest
// path lookup and the BSD and Mach call forwarding do not depend on which CPU is
// translated. Each frontend (FEXCore for x86_64 guests, a64x for arm64 guests)
// fills in a GuestArch and moves registers in and out of these calls.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace pdpolyglot {

// What the guest is, set once by the frontend before anything else runs
struct GuestArch {
  int CpuType;          // CPU_TYPE_X86_64 or CPU_TYPE_ARM64
  int CpuSubtype;       // what hw.cpusubtype answers
  const char* Machine;  // what hw.machine answers
  const char* Root;     // its dyld, libSystem and frameworks, absolute guest paths are looked up here first
  const char* Feature;  // hw.optional.<name> that reads 1, or null
};
extern const GuestArch* Guest;

extern bool Verbose;

void Log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
[[noreturn]] void Die(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Rewrites an absolute guest path to its copy under the guest root when one exists.
// Returns the path to hand to the host, buf or path itself.
const char* MapGuestPath(const char* path, char* buf, size_t bufSize);

// Whether ForwardBSD rewrites path arguments into the guest root. A frontend that knows the
// caller clears it for calls outside the guest dyld, so programs see the host's real files
extern thread_local bool RewriteGuestPaths;

uint64_t SysctlU64(const char* name, uint64_t fallback);

struct LoadedImage {
  uint64_t Base;      // where the image's lowest segment landed
  uint64_t Size;      // bytes reserved from Base
  uint64_t Slide;     // Base - lowest vmaddr
  uint64_t Header;    // mach_header address
  uint64_t Entry;     // LC_UNIXTHREAD pc, slid, 0 if none
  uint64_t EntryOff;  // LC_MAIN entryoff, 0 if none
  std::string Dylinker;
};

// Maps the guest-arch image of a thin or fat Mach-O the way the kernel would
LoadedImage MapMachO(const char* path, uint32_t wantType);

// The guest's main thread stack
struct GuestStack {
  uint64_t Lo;
  uint64_t Size;
};
GuestStack AllocateStack(uint64_t size = 8 * 1024 * 1024);

// The stack the kernel hands dyld: mach_header, argc, argv, envp, apple, strings.
// The same on x86_64 and arm64. Returns the initial stack pointer.
uint64_t BuildStack(const GuestStack& stack, uint64_t mainHeader, const std::vector<std::string>& args, char** envp,
                    const std::vector<std::string>& apple);

// The apple[] strings for the guest: the host's, minus those that describe the
// runtime binary instead of the program
std::vector<std::string> GuestAppleStrings(const char* program, char** hostApple);

// A BSD call's outcome as both ABIs report it: two values, or an errno with the carry flag
struct CallResult {
  uint64_t Value0;
  uint64_t Value1;
  bool Error;
};

// BSD call number with up to 8 arguments, guest pointers are host pointers.
// Applies the guest's view (paths, machine identity, signals) and calls the host.
CallResult ForwardBSD(uint32_t number, uint64_t* args);
// Mach trap number (positive) with up to 8 arguments
uint64_t ForwardMach(uint32_t number, uint64_t* args);

// The calls the kernel restarts after a SA_RESTART handler instead of failing with
// EINTR: those that sleep in the kernel on I/O or a lock. sigsuspend, nanosleep,
// select and poll always fail with EINTR.
bool Restartable(uint32_t number);

// The host kernel itself, no policy
CallResult HostBSD(uint32_t number, const uint64_t* args);
uint64_t HostMach(uint32_t number, const uint64_t* args);

} // namespace pdpolyglot
