// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The arm64 Darwin system call ABI on top of the x86_64 one: a64x's guest registers in and
// out of the shared forwarding in common/Calls.cpp.

#include "Runtime.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <mach/mach_time.h>

namespace pdpolyglot {
namespace {

// svc #0x80 with this in w16 is a platform call, its code in x3
constexpr int32_t PlatformSyscall = (int32_t)0x80000000;
// the arm64-only Mach traps the kernel answers in its exception handler
constexpr int32_t TrapAbsoluteTime = -3;
constexpr int32_t TrapContinuousTime = -4;

constexpr uint32_t NZCV_C = 1U << 29;

constexpr uint32_t SysExit = 1;
constexpr uint32_t SysFork = 2;
constexpr uint32_t SysVfork = 66;
constexpr uint32_t SysSigreturn = 184;

// BSD calls and Mach traps that replace guest memory, so translated code there goes stale
constexpr uint32_t SysRead = 3;
constexpr uint32_t SysMunmap = 73;
constexpr uint32_t SysPread = 153;
constexpr uint32_t SysMmap = 197;
constexpr int32_t TrapVmAllocate = -10;
constexpr int32_t TrapVmDeallocate = -12;
constexpr int32_t TrapVmMap = -15;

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

uint64_t DyldLo, DyldHi;

// With a report wanted the process ends through libc, whose atexit prints it. Otherwise it
// ends at once, other guest threads must not see the runtime's own data go away.
bool ReportAtExit() {
  static const bool report = getenv("A64X_JITSTATS") || getenv("A64X_JITCHECK");
  return report;
}

void MachTrap(struct cpu* c, int32_t x16) {
  uint64_t args[8];
  memcpy(args, c->x, sizeof(args));
  c->x[0] = ForwardMach((uint32_t)-x16, args);
  if (c->x[0] == 0 && x16 == TrapVmDeallocate) {
    NoteGuestWrite(c, args[1], args[2]);
  } else if (c->x[0] == 0 && (x16 == TrapVmAllocate || x16 == TrapVmMap) && args[1]) {
    // the address comes back through the guest's pointer
    NoteGuestWrite(c, *reinterpret_cast<uint64_t*>(args[1]), args[2]);
  }
}

// Returns the call's number when it failed with EINTR, for restarting it, or 0
uint32_t Unix(struct cpu* c, uint32_t number, uint64_t* args) {
  if (number == SysExit && ReportAtExit()) {
    exit((int)args[0]);
  }
  // dyld issues its own svc, libSystem's stubs live elsewhere
  RewriteGuestPaths = c->pc - 4 >= DyldLo && c->pc - 4 < DyldHi;
  const bool forks = number == SysFork || number == SysVfork;
  if (forks && c->jit) {
    jit_fork_lock(c);
  }
  CallResult r = ForwardBSD(number, args);
  if (forks && c->jit) {
    jit_fork_unlock(c, !r.Error && r.Value1 == 1);
  }
  c->x[0] = r.Value0;
  if (r.Error) {
    c->nzcv |= NZCV_C;
    return r.Value0 == EINTR ? number : 0;
  }
  c->x[1] = r.Value1;
  c->nzcv &= ~NZCV_C;
  if (number == SysMmap) {
    NoteGuestWrite(c, r.Value0, args[1]);
  } else if (number == SysMunmap) {
    NoteGuestWrite(c, args[0], args[1]);
  } else if (number == SysRead || number == SysPread) {
    NoteGuestWrite(c, args[1], r.Value0);
  }
  return 0;
}

} // namespace

void SetDyldRange(uint64_t lo, uint64_t hi) {
  DyldLo = lo;
  DyldHi = hi;
}

void GuestSvc(struct cpu* c, u32 imm) {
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

  GuestThread* t = ThreadOf(c);
  const uint64_t callPc = c->pc - 4;
  const uint64_t x0 = c->x[0];
  const uint32_t nzcv = c->nzcv;
  uint32_t interrupted = 0;
  if (x16 < 0) {
    EnterCall(t);
    MachTrap(c, x16);
  } else {
    uint32_t number = (uint32_t)x16;
    uint64_t args[8];
    if (number == 0) {
      // syscall(2): the number in x0, the arguments after it
      number = (uint32_t)c->x[0];
      memcpy(args, c->x + 1, 7 * sizeof(uint64_t));
      args[7] = 0;
    } else {
      memcpy(args, c->x, sizeof(args));
    }
    if (number == SysSigreturn) {
      // the registers come back from the signal frame, nothing to return
      GuestSigreturn(t, args[0], (uint32_t)args[1]);
    } else {
      EnterCall(t);
      interrupted = Unix(c, number, args);
    }
  }

  // Signals that arrived during the call go to the guest now
  siginfo_t info;
  GuestSigAction action;
  uint32_t previousMask;
  if (int sig = LeaveCall(t, &info, &action, &previousMask)) {
    if (interrupted && (action.Flags & SA_RESTART) && Restartable(interrupted)) {
      // the handler returns to the svc, which makes the call again
      c->pc = callPc;
      c->x[0] = x0;
      c->nzcv = nzcv;
    }
    BuildSignalFrame(t, sig, info, action, previousMask);
  }
}

} // namespace pdpolyglot
