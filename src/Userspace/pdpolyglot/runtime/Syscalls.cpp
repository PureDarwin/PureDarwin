// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The x86_64 Darwin system call ABI on top of the arm64 one.
//
// x86_64: syscall with RAX = class << 24 | number, arguments in RDI RSI RDX R10
// R8 R9 and then the stack above the return address. BSD calls report failure
// with CF set and the errno in RAX; Mach traps return a kern_return_t.
// arm64: svc #0x80 with x16 = number (negative for Mach traps), arguments in
// x0-x7, failure is the C flag with the errno in x0.

#include "Runtime.h"

#include <FEXCore/Core/Context.h>
#include <FEXCore/Core/CoreState.h>
#include <FEXCore/Core/X86Enums.h>
#include <FEXCore/Debug/InternalThreadState.h>
#include <FEXCore/HLE/SyscallHandler.h>

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <unistd.h>

namespace pdpolyglot {
namespace {

using FEXCore::X86State::REG_R10;
using FEXCore::X86State::REG_R8;
using FEXCore::X86State::REG_R9;
using FEXCore::X86State::REG_RAX;
using FEXCore::X86State::REG_RDI;
using FEXCore::X86State::REG_RDX;
using FEXCore::X86State::REG_RSI;
using FEXCore::X86State::REG_RSP;

constexpr uint32_t SYSCALL_CLASS_MACH = 1;
constexpr uint32_t SYSCALL_CLASS_UNIX = 2;
constexpr uint32_t SYSCALL_CLASS_MDEP = 3;
constexpr uint32_t SYSCALL_CLASS_DIAG = 4;

// BSD numbers, bsd/kern/syscalls.master
enum : uint32_t {
  SYS_exit_ = 1,
  SYS_open_ = 5,
  SYS_access_ = 33,
  SYS_sigaction_ = 46,
  SYS_readlink_ = 58,
  SYS_mprotect_ = 74,
  SYS_statfs_ = 157,
  SYS_stat_ = 188,
  SYS_lstat_ = 190,
  SYS_pathconf_ = 191,
  SYS_mmap_ = 197,
  SYS_sysctl_ = 202,
  SYS_getattrlist_ = 220,
  SYS_getxattr_ = 234,
  SYS_sysctlbyname_ = 274,
  SYS_shared_region_check_np_ = 294,
  SYS_stat64_ = 338,
  SYS_lstat64_ = 340,
  SYS_stat64_extended_ = 341,
  SYS_lstat64_extended_ = 342,
  SYS_statfs64_ = 345,
  SYS_bsdthread_register_ = 366,
  SYS_open_nocancel_ = 398,
  SYS_openat_ = 463,
  SYS_openat_nocancel_ = 464,
  SYS_faccessat_ = 466,
  SYS_fstatat_ = 469,
  SYS_fstatat64_ = 470,
  SYS_readlinkat_ = 473,
};

// Mach trap numbers, osfmk/kern/syscall_sw.c
constexpr uint32_t MACH_mach_timebase_info = 89;

struct HostResult {
  uint64_t X0;
  uint64_t X1;
  bool Carry;
};

HostResult HostSyscall(int64_t number, const uint64_t* a) {
  register uint64_t x0 __asm__("x0") = a[0];
  register uint64_t x1 __asm__("x1") = a[1];
  register uint64_t x2 __asm__("x2") = a[2];
  register uint64_t x3 __asm__("x3") = a[3];
  register uint64_t x4 __asm__("x4") = a[4];
  register uint64_t x5 __asm__("x5") = a[5];
  register uint64_t x6 __asm__("x6") = a[6];
  register uint64_t x7 __asm__("x7") = a[7];
  register int64_t x16 __asm__("x16") = number;
  uint64_t nzcv;
  __asm__ volatile("svc #0x80\n\t"
                   "mrs %[nzcv], nzcv"
                   : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x4), "+r"(x5), "+r"(x6), "+r"(x7), "+r"(x16), [nzcv] "=r"(nzcv)
                   :
                   : "memory", "cc", "x17");
  return {x0, x1, (nzcv & (1ULL << 29)) != 0};
}

// Index of the path argument of the BSD calls that take one, -1 otherwise
int PathArgument(uint32_t number) {
  switch (number) {
  case SYS_open_:
  case SYS_open_nocancel_:
  case SYS_access_:
  case SYS_stat_:
  case SYS_lstat_:
  case SYS_stat64_:
  case SYS_lstat64_:
  case SYS_stat64_extended_:
  case SYS_lstat64_extended_:
  case SYS_getattrlist_:
  case SYS_readlink_:
  case SYS_statfs_:
  case SYS_statfs64_:
  case SYS_pathconf_:
  case SYS_getxattr_: return 0;
  case SYS_openat_:
  case SYS_openat_nocancel_:
  case SYS_faccessat_:
  case SYS_fstatat_:
  case SYS_fstatat64_:
  case SYS_readlinkat_: return 1;
  default: return -1;
  }
}

constexpr const char X86Machine[] = "x86_64";
constexpr int X86CpuType = 0x01000007;   // CPU_TYPE_X86_64
constexpr int X86CpuSubtype = 3;         // CPU_SUBTYPE_X86_64_ALL

// Copies a sysctl answer out the way the kernel does
int SysctlOut(void* old, size_t* oldlenp, const void* value, size_t len) {
  if (!oldlenp) {
    return 0;
  }
  if (!old) {
    *oldlenp = len;
    return 0;
  }
  if (*oldlenp < len) {
    *oldlenp = len;
    return ENOMEM;
  }
  memcpy(old, value, len);
  *oldlenp = len;
  return 0;
}

// The machine identity an x86_64 program expects. Returns -1 when the host answers.
int GuestSysctlByName(const char* name, void* old, size_t* oldlenp) {
  if (strcmp(name, "hw.machine") == 0) {
    return SysctlOut(old, oldlenp, X86Machine, sizeof(X86Machine));
  }
  if (strcmp(name, "hw.cputype") == 0) {
    return SysctlOut(old, oldlenp, &X86CpuType, sizeof(X86CpuType));
  }
  if (strcmp(name, "hw.cpusubtype") == 0) {
    return SysctlOut(old, oldlenp, &X86CpuSubtype, sizeof(X86CpuSubtype));
  }
  return -1;
}

class DarwinSyscallHandler final : public FEXCore::HLE::SyscallHandler {
public:
  DarwinSyscallHandler() {
    OSABI = FEXCore::HLE::SyscallOSABI::OS_GENERIC;
  }

  uint64_t HandleSyscall(FEXCore::Core::CpuStateFrame* Frame, FEXCore::HLE::SyscallArguments*) override {
    auto& S = Frame->State;
    const uint64_t rax = S.gregs[REG_RAX];
    const uint32_t cls = (rax >> 24) & 0xFF;
    const uint32_t number = rax & 0xFFFFFF;

    uint64_t args[8] = {S.gregs[REG_RDI], S.gregs[REG_RSI], S.gregs[REG_RDX], S.gregs[REG_R10], S.gregs[REG_R8], S.gregs[REG_R9], 0, 0};
    // 7th and 8th arguments sit above the return address on the guest stack
    const auto* stack = reinterpret_cast<const uint64_t*>(S.gregs[REG_RSP]);
    args[6] = stack[1];
    args[7] = stack[2];

    switch (cls) {
    case SYSCALL_CLASS_UNIX: Unix(Frame, number, args); break;
    case SYSCALL_CLASS_MACH: Mach(Frame, number, args); break;
    case SYSCALL_CLASS_MDEP: MachDep(Frame, number, args); break;
    case SYSCALL_CLASS_DIAG: S.gregs[REG_RAX] = 0; break;
    default:
      Log("unknown syscall class %u number %u", cls, number);
      SetBSDResult(Frame, ENOSYS, 0, true);
      break;
    }
    return S.gregs[REG_RAX];
  }

  FEXCore::HLE::ExecutableRangeInfo QueryGuestExecutableRange(FEXCore::Core::InternalThreadState*, uint64_t) override {
    return {0, UINT64_MAX, true};
  }

  std::optional<FEXCore::ExecutableFileSectionInfo> LookupExecutableFileSection(FEXCore::Core::InternalThreadState*, uint64_t) override {
    return std::nullopt;
  }

private:
  void SetCarry(FEXCore::Core::CpuStateFrame* Frame, bool carry) {
    auto* Thread = Frame->Thread;
    uint32_t eflags = CTX->ReconstructCompactedEFLAGS(Thread, false, nullptr, 0);
    eflags = carry ? (eflags | 1U) : (eflags & ~1U);
    CTX->SetFlagsFromCompactedEFLAGS(Thread, eflags);
  }

  void SetBSDResult(FEXCore::Core::CpuStateFrame* Frame, uint64_t rax, uint64_t rdx, bool error) {
    Frame->State.gregs[REG_RAX] = rax;
    if (!error) {
      Frame->State.gregs[REG_RDX] = rdx;
    }
    SetCarry(Frame, error);
  }

  void Unix(FEXCore::Core::CpuStateFrame* Frame, uint32_t number, uint64_t* args) {
    char pathBuf[1024];
    int pathArg = PathArgument(number);
    if (pathArg >= 0) {
      args[pathArg] = reinterpret_cast<uint64_t>(MapGuestPath(reinterpret_cast<const char*>(args[pathArg]), pathBuf, sizeof(pathBuf)));
    }

    switch (number) {
    case SYS_sigaction_: {
      // Signal delivery into guest code is not there yet: default and ignore
      // dispositions are real, handlers are accepted and never run
      struct GuestSigaction {
        uint64_t Handler;
        uint64_t Tramp;
        uint32_t Mask;
        int32_t Flags;
      };
      auto* nsa = reinterpret_cast<const GuestSigaction*>(args[1]);
      auto* osa = reinterpret_cast<uint64_t*>(args[2]);
      if (osa) {
        // struct sigaction: handler, mask, flags
        memset(osa, 0, 16);
      }
      if (nsa && nsa->Handler <= 1) {
        struct sigaction sa {};
        sa.sa_handler = nsa->Handler ? SIG_IGN : SIG_DFL;
        sigaction((int)args[0], &sa, nullptr);
      } else if (nsa) {
        Log("sigaction(%d): guest handler 0x%llx recorded, not delivered", (int)args[0], (unsigned long long)nsa->Handler);
      }
      SetBSDResult(Frame, 0, 0, false);
      return;
    }
    case SYS_bsdthread_register_:
      // The arm64 libpthread of this process owns the registration; guest
      // threads come in phase 2. No optional features.
      SetBSDResult(Frame, 0, 0, false);
      return;
    case SYS_shared_region_check_np_:
      // No x86_64 shared cache: dyld loads every image from disk
      SetBSDResult(Frame, EINVAL, 0, true);
      return;
    case SYS_mmap_:
    case SYS_mprotect_: {
      // Guest code is read by the JIT, never run: drop execute where W^X would refuse it
      size_t protArg = 2;
      int prot = (int)args[protArg];
      if ((prot & PROT_WRITE) && (prot & PROT_EXEC)) {
        args[protArg] = prot & ~PROT_EXEC;
      }
      break;
    }
    case SYS_sysctl_: {
      auto* name = reinterpret_cast<const int*>(args[0]);
      uint32_t namelen = (uint32_t)args[1];
      if (name && namelen == 2 && name[0] == CTL_HW && name[1] == HW_MACHINE && args[4] == 0) {
        int err = SysctlOut(reinterpret_cast<void*>(args[2]), reinterpret_cast<size_t*>(args[3]), X86Machine, sizeof(X86Machine));
        SetBSDResult(Frame, err, 0, err != 0);
        return;
      }
      break;
    }
    case SYS_sysctlbyname_: {
      // sysctlbyname(name, namelen, old, oldlenp, new, newlen)
      auto* name = reinterpret_cast<const char*>(args[0]);
      if (name && args[4] == 0) {
        int err = GuestSysctlByName(name, reinterpret_cast<void*>(args[2]), reinterpret_cast<size_t*>(args[3]));
        if (err >= 0) {
          SetBSDResult(Frame, err, 0, err != 0);
          return;
        }
      }
      break;
    }
    default: break;
    }

    HostResult r = HostSyscall(number, args);
    if (r.Carry) {
      if (Verbose) {
        Log("bsd %u -> errno %llu", number, (unsigned long long)r.X0);
      }
      SetBSDResult(Frame, r.X0, 0, true);
    } else {
      SetBSDResult(Frame, r.X0, r.X1, false);
    }
  }

  void Mach(FEXCore::Core::CpuStateFrame* Frame, uint32_t number, uint64_t* args) {
    if (number == MACH_mach_timebase_info) {
      // x86_64 mach_absolute_time counts nanoseconds through the commpage
      auto* info = reinterpret_cast<uint32_t*>(args[0]);
      info[0] = 1;
      info[1] = 1;
      Frame->State.gregs[REG_RAX] = 0;
      return;
    }
    HostResult r = HostSyscall(-(int64_t)number, args);
    Frame->State.gregs[REG_RAX] = r.X0;
  }

  void MachDep(FEXCore::Core::CpuStateFrame* Frame, uint32_t number, uint64_t* args) {
    if (number == 3) {
      // thread_fast_set_cthread_self64: the pthread TSD base, read through %gs
      Frame->State.gs_cached = args[0];
      Frame->State.gregs[REG_RAX] = 0;
      return;
    }
    Log("unhandled machdep call %u", number);
    Frame->State.gregs[REG_RAX] = (uint64_t)-1;
  }
};

} // namespace

FEXCore::HLE::SyscallHandler* CreateSyscallHandler() {
  return new DarwinSyscallHandler();
}

} // namespace pdpolyglot
