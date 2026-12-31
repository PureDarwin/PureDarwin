// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: guest threads and signals, shared by both directions.
//
// Every guest thread is a host thread with its own CPU state. Threads the guest
// makes with bsdthread_create get a host pthread. Workqueue threads are the host
// kernel's own: the runtime registers itself as the process's dispatch library,
// so the host kernel keeps scheduling, kevent delivery and workloops, and each
// callback runs the guest's start_wqthread on the host workqueue thread.
//
// A frontend (FEXCore for x86_64 guests, a64x for arm64 guests) implements
// GuestCpu: how to start a thread's registers, how to leave guest code from a
// call, and how its ABI builds and unwinds a signal frame. The rest is here.
#pragma once

#include "Common.h"

#include <atomic>
#include <cstdint>
#include <pthread.h>
#include <signal.h>
#include <mach/mach_types.h>

namespace pdpolyglot {

// struct __sigaction as libc passes it to the kernel: the same in both ABIs
struct GuestSigAction {
  uint64_t Handler; // 0 SIG_DFL, 1 SIG_IGN, else the guest function
  uint64_t Tramp;   // libc's _sigtramp, which calls Handler and then sigreturn
  uint32_t Mask;
  int32_t Flags;
};

// Registers a new guest thread starts with, in ABI order: the first six integer
// arguments, the stack, the pc and the thread's TSD base
struct GuestThreadStart {
  uint64_t Pc;
  uint64_t Sp;
  uint64_t Args[6];
  uint64_t TsdBase;
};

struct GuestThread;

// What a frontend provides. All calls happen on the host thread that runs the guest thread.
class GuestCpu {
public:
  virtual ~GuestCpu() = default;

  // Runs a guest thread on the calling host thread until the guest leaves through Leave().
  // The calling host thread keeps its CPU state between runs, workqueue threads reuse it.
  virtual void Run(GuestThread* thread, const GuestThreadStart& start) = 0;
  // From a guest call: abandon the guest code and return from Run()
  [[noreturn]] virtual void Leave(GuestThread* thread) = 0;
  // Frees the CPU state of a host thread that is going away
  virtual void Destroy(GuestThread* thread) = 0;

  // From the host signal handler. hostContext is the host ucontext_t. Whether the
  // interrupted code is guest code that can take a signal right now. A synchronous
  // fault always can when it is in guest code.
  virtual bool CanInterrupt(GuestThread* thread, void* hostContext, bool synchronous) = 0;
  // Called after CanInterrupt said yes: builds the guest signal frame from the
  // interrupted state and points the host context at the guest handler.
  // previousMask is the guest mask to restore at sigreturn.
  virtual void Interrupt(GuestThread* thread, void* hostContext, int sig, const siginfo_t& info, const GuestSigAction& action,
                         uint32_t previousMask) = 0;
  // Faults the frontend handles itself, such as rewriting unaligned atomics. True when handled
  virtual bool HostFault(GuestThread* thread, int sig, siginfo_t* info, void* hostContext) {
    return false;
  }
  // Verbose runs: describe a fault the guest does not handle, before the process dies of it
  virtual void ReportFault(GuestThread* thread, int sig, siginfo_t* info, void* hostContext) {}
};

void SetGuestCpu(GuestCpu* cpu);
GuestCpu* Cpu();

// A guest thread, owned by the host thread it runs on
struct GuestThread {
  pthread_t Host {};
  mach_port_t Port {};
  void* CpuState {}; // the frontend's

  // Inside a guest call: async signals wait for the call to finish
  std::atomic<bool> InCall {false};
  // Signals taken from the host and not yet given to the guest, a bit per signal
  std::atomic<uint32_t> Pending {0};
  // Signals the kick thread re-sent to make this thread look at Pending again
  std::atomic<uint32_t> Kicked {0};
  siginfo_t PendingInfo[NSIG] {};

  // The guest's sigaltstack
  uint64_t AltSp {};
  uint64_t AltSize {};
  bool AltEnabled {};
  bool OnAltStack {};
  // Fault signals the guest blocked. The host thread never blocks them, the runtime needs
  // its faults, so the guest's view of them is kept here.
  uint32_t SyncBlocked {};

  // A host workqueue thread: its guest pthread and stack, and how the guest left
  bool Workqueue {};
  bool WorkqueueStarted {};
  uint64_t WqAlloc {};
  uint64_t WqAllocSize {};
  uint64_t WqSelf {};
  uint64_t HostStack {};
  uint64_t WqReturnEvents {};
  int WqReturnCount {};

  GuestThread* Next {};
};

// The guest thread on this host thread, null on host threads the guest does not own
GuestThread* CurrentThread();
// The calling host thread becomes a guest thread
GuestThread* AdoptCurrentThread();

// Called once before the guest's main thread is adopted
void InitThreads();
// Walks the live guest threads under the registry lock
void ForEachThread(void (*fn)(GuestThread*, void*), void* ctx);
// In a fork child: only the calling thread survives
void ThreadsAfterForkChild();
void SignalsAfterForkChild();

// Thread calls ForwardBSD routes here
CallResult BsdthreadRegister(uint64_t* args);
CallResult BsdthreadCreate(uint64_t* args);
CallResult BsdthreadTerminate(uint64_t* args);
CallResult WorkqOpen(uint64_t* args);
CallResult WorkqKernreturn(uint64_t* args);

// Signals. The guest's view of sigaction and sigaltstack is kept here, the host
// runs one handler that hands each signal to the guest thread it landed on.
void InitSignals();
CallResult GuestSigaction(uint64_t* args);
CallResult GuestSigaltstack(uint64_t* args);
// sigprocmask and __pthread_sigmask, both per thread
CallResult GuestSigprocmask(uint32_t number, uint64_t* args);
// The host mask for a guest one: without the fault signals
uint32_t HostSignalMask(uint32_t guestMask);

// Frontends call these around every guest call
void EnterCall(GuestThread* thread);
// Ends the call. Returns a signal the frontend must deliver now, with its info and
// action, or 0. The frontend builds the frame from the guest registers it holds.
int LeaveCall(GuestThread* thread, siginfo_t* info, GuestSigAction* action, uint32_t* previousMask);

// A fault signal the frontend raises itself, a trap instruction for one. True when the guest
// handles it: the frontend builds the frame, as after LeaveCall. Otherwise it ends the process.
bool RaiseFault(GuestThread* thread, int sig, GuestSigAction* action, uint32_t* previousMask);

// sigreturn's mask and alternate stack bookkeeping, after the frontend restored the registers
void SigreturnFinish(GuestThread* thread, uint32_t mask, bool onAltStack);

// The guest's alternate stack for a signal, or 0 to stay on the current stack
uint64_t SignalStackTop(GuestThread* thread, const GuestSigAction& action, uint64_t sp, bool* onAltStack);

// infostyle values the guest's sigreturn passes, bsd/sys/signalvar.h
constexpr int UC_TRAD = 1;
constexpr int UC_FLAVOR = 30;
constexpr uint32_t UC_SET_ALT_STACK = 0x40000000;
constexpr uint32_t UC_RESET_ALT_STACK = 0x80000000;

// Mach time, see Time.cpp: guests count nanoseconds, the host kernel its own timebase
uint64_t GuestKeventChanges(uint32_t number, uint64_t list, uint64_t count);
void GuestKeventReturn(uint64_t list, uint64_t count);
uint64_t GuestDeadlineToHost(uint64_t deadline);
uint64_t GuestIntervalToHost(uint64_t ns);
uint64_t HostDeadlineToGuest(uint64_t deadline);

} // namespace pdpolyglot
