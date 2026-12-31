// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The x86_64 Darwin system call ABI on top of the arm64 one: FEXCore's guest
// registers in and out of the shared forwarding in common/Calls.cpp.

#include "Runtime.h"

#include <FEXCore/Core/Context.h>
#include <FEXCore/Core/CoreState.h>
#include <FEXCore/Core/X86Enums.h>
#include <FEXCore/Debug/InternalThreadState.h>
#include <FEXCore/HLE/SyscallHandler.h>

#include <errno.h>
#include <signal.h>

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

constexpr uint32_t SYS_sigreturn_ = 184;

class DarwinSyscallHandler final : public FEXCore::HLE::SyscallHandler {
public:
  DarwinSyscallHandler() {
    OSABI = FEXCore::HLE::SyscallOSABI::OS_GENERIC;
  }

  uint64_t HandleSyscall(FEXCore::Core::CpuStateFrame* Frame, FEXCore::HLE::SyscallArguments*) override {
    auto& S = Frame->State;
    // Guest calls end their block: the next block starts at rip, which a call can change.
    // rip is the syscall instruction, two bytes long.
    const uint64_t callRip = S.rip;
    S.rip = callRip + 2;
    NoteGuestCall(Frame, callRip);

    const uint64_t rax = S.gregs[REG_RAX];
    const uint32_t cls = (rax >> 24) & 0xFF;
    const uint32_t number = rax & 0xFFFFFF;
    auto* thread = static_cast<GuestThread*>(Frame->Thread->FrontendPtr);

    uint64_t args[8] = {S.gregs[REG_RDI], S.gregs[REG_RSI], S.gregs[REG_RDX], S.gregs[REG_R10], S.gregs[REG_R8], S.gregs[REG_R9], 0, 0};
    // 7th and 8th arguments sit above the return address on the guest stack
    const auto* stack = reinterpret_cast<const uint64_t*>(S.gregs[REG_RSP]);
    args[6] = stack[1];
    args[7] = stack[2];

    bool failed = false;
    if (cls == SYSCALL_CLASS_UNIX && number == SYS_sigreturn_) {
      // the guest's registers come back from its signal frame, nothing to return
      GuestSigreturn(thread, args[0], (uint32_t)args[1]);
    } else {
      EnterCall(thread);
      switch (cls) {
      case SYSCALL_CLASS_UNIX: failed = Unix(Frame, number, args); break;
      case SYSCALL_CLASS_MACH: Mach(Frame, number, args); break;
      case SYSCALL_CLASS_MDEP: MachDep(Frame, number, args); break;
      case SYSCALL_CLASS_DIAG: S.gregs[REG_RAX] = 0; break;
      default:
        Log("unknown syscall class %u number %u", cls, number);
        SetBSDResult(Frame, ENOSYS, 0, true);
        break;
      }
    }

    // Signals that arrived during the call go to the guest now
    siginfo_t info;
    GuestSigAction action;
    uint32_t previousMask;
    if (int sig = LeaveCall(thread, &info, &action, &previousMask)) {
      if (cls == SYSCALL_CLASS_UNIX && failed && S.gregs[REG_RAX] == EINTR && (action.Flags & SA_RESTART) && Restartable(number)) {
        // the handler returns to the syscall instruction, which makes the call again
        S.rip = callRip;
        S.gregs[REG_RAX] = rax;
      }
      BuildSignalFrame(thread, sig, info, action, previousMask);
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

  bool Unix(FEXCore::Core::CpuStateFrame* Frame, uint32_t number, uint64_t* args) {
    CallResult r = ForwardBSD(number, args);
    SetBSDResult(Frame, r.Value0, r.Value1, r.Error);
    return r.Error;
  }

  void Mach(FEXCore::Core::CpuStateFrame* Frame, uint32_t number, uint64_t* args) {
    Frame->State.gregs[REG_RAX] = ForwardMach(number, args);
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
