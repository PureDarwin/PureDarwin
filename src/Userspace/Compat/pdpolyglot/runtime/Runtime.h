// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: runs x86_64 Darwin programs on arm64 PureDarwin through FEXCore.
#pragma once

#include "Common.h"
#include "Threads.h"

#include <cstddef>
#include <cstdint>

namespace FEXCore::Context {
class Context;
}
namespace FEXCore::HLE {
class SyscallHandler;
}
namespace FEXCore::Core {
struct CpuStateFrame;
}
namespace FEXCore {
class SignalDelegator;
}

namespace pdpolyglot {

// Where the x86_64 dyld, libSystem and friends live. Absolute guest paths are
// looked up under this root first.
constexpr const char* X86Root = "/usr/libexec/pdpolyglot/x86_64";

// x86_64 commpage, osfmk/i386/cpu_capabilities.h
constexpr uint64_t X86CommpageBase = 0x00007fffffe00000ULL;
constexpr size_t X86CommpageSize = 0x2000;

extern FEXCore::Context::Context* CTX;

FEXCore::HLE::SyscallHandler* CreateSyscallHandler();

// Cpu.cpp: guest threads and signals on FEXCore
void InitFexCpu(FEXCore::SignalDelegator* delegator);
// The syscall instruction a guest call came from, so a signal does not restart it halfway
void NoteGuestCall(FEXCore::Core::CpuStateFrame* Frame, uint64_t rip);
// Points the thread's guest registers at the handler, with the x86_64 Darwin signal frame on its stack
void BuildSignalFrame(GuestThread* t, int sig, const siginfo_t& info, const GuestSigAction& action, uint32_t previousMask);
// sigreturn(uctx, infostyle): the guest registers, mask and alternate stack state from the frame
void GuestSigreturn(GuestThread* t, uint64_t uctx, uint32_t infostyle);

} // namespace pdpolyglot
