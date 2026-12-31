// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: runs arm64 Darwin programs on x86_64 PureDarwin through a64x.
#pragma once

#include "Common.h"
#include "Threads.h"

extern "C" {
#include "a64.h"
}

namespace pdpolyglot {

// Cpu.cpp: guest threads and signals on a64x
void InitA64Cpu();
// The guest thread a CPU state belongs to
GuestThread* ThreadOf(struct cpu* c);
// Points the thread's registers at the handler, with the arm64 Darwin signal frame on its stack.
// far and esr describe a fault, 0 for other signals
void BuildSignalFrame(GuestThread* t, int sig, const siginfo_t& info, const GuestSigAction& action, uint32_t previousMask,
                      uint64_t far = 0, uint32_t esr = 0);
// sigreturn(uctx, infostyle): the registers, mask and alternate stack state from the frame
void GuestSigreturn(GuestThread* t, uint64_t uctx, uint32_t infostyle);

// Syscalls.cpp: svc #0x80
void GuestSvc(struct cpu* c, u32 imm);
// The guest dyld's range: its calls load guest libraries, so only they see the guest root
void SetDyldRange(uint64_t lo, uint64_t hi);

} // namespace pdpolyglot
