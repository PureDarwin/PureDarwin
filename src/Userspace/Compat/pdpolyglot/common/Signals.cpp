// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: signal delivery into guest code, shared by both directions.
//
// The guest's dispositions live here. Signals with a guest handler, and the
// synchronous faults, reach one host handler. A fault in guest code goes to the
// guest straight away. An asynchronous signal is queued on the guest thread it
// landed on and delivered at the first safe point: right away when the thread is
// in translated code, when its current guest call returns, or after a kick, a
// re-sent signal from a helper thread, when it was in the translator itself.
// The guest's mask is the host thread's mask, so blocked signals stay pending in the
// host kernel, except for the fault signals: a host thread that blocks SIGBUS would
// fault forever on an access the runtime has to fix up. Their guest view is per thread.

#include "Threads.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <mach/mach.h>
#include <mach/semaphore.h>
#include <os/lock.h>

namespace pdpolyglot {
namespace {

GuestSigAction Actions[NSIG];
os_unfair_lock ActionLock = OS_UNFAIR_LOCK_INIT;
semaphore_t KickSem;
pthread_t MainHost;

constexpr uint32_t Bit(int sig) {
  return 1U << (sig - 1);
}

bool IsSyncSignal(int sig) {
  return sig == SIGSEGV || sig == SIGBUS || sig == SIGILL || sig == SIGFPE || sig == SIGTRAP;
}

constexpr uint32_t SyncMask = Bit(SIGSEGV) | Bit(SIGBUS) | Bit(SIGILL) | Bit(SIGFPE) | Bit(SIGTRAP);

// What the guest has blocked: the host mask and the fault signals it asked for
uint32_t GuestMask(GuestThread* t, uint32_t hostMask) {
  return hostMask | (t ? t->SyncBlocked : 0);
}

// Sets both halves of a guest mask, for the host from the next sigreturn of the handler
// when uc is given, otherwise now
void SetGuestMask(GuestThread* t, uint32_t mask, ucontext_t* uc) {
  t->SyncBlocked = mask & SyncMask;
  sigset_t host = mask & ~(SyncMask | Bit(SIGKILL) | Bit(SIGSTOP));
  if (uc) {
    uc->uc_sigmask = host;
  } else {
    pthread_sigmask(SIG_SETMASK, &host, nullptr);
  }
}

// Raised by the CPU for the instruction it ran, not sent by someone: user codes start at SI_USER
bool IsSyncFault(int sig, const siginfo_t* info) {
  return IsSyncSignal(sig) && info && info->si_code > 0 && info->si_code < SI_USER;
}

void HostHandler(int sig, siginfo_t* info, void* context);

// The host disposition that matches the guest's: our handler whenever the guest has
// one, and always for the faults the runtime must see first
void InstallHost(int sig, const GuestSigAction& a) {
  struct sigaction sa {};
  const int keep = a.Flags & (SA_NOCLDSTOP | SA_NOCLDWAIT);
  if (IsSyncSignal(sig) || a.Handler > 1) {
    sa.sa_sigaction = HostHandler;
    // no SA_RESTART: interrupted calls come back to the runtime, which restarts them for the guest
    sa.sa_flags = SA_SIGINFO | keep;
    sigfillset(&sa.sa_mask);
  } else {
    sa.sa_handler = a.Handler ? SIG_IGN : SIG_DFL;
    sa.sa_flags = keep;
  }
  sigaction(sig, &sa, nullptr);
}

void ResetToDefault(int sig) {
  Actions[sig] = {};
  InstallHost(sig, Actions[sig]);
}

void RequestKick() {
  semaphore_signal(KickSem);
}

void KickThread(GuestThread* t, void* busy) {
  uint32_t p = t->Pending.load();
  if (!p || t->InCall.load()) {
    // a thread in a guest call takes its signals when the call returns
    return;
  }
  int sig = __builtin_ctz(p) + 1;
  t->Kicked.fetch_or(Bit(sig));
  pthread_kill(t->Host, sig);
  *static_cast<bool*>(busy) = true;
}

void* KickerMain(void*) {
  sigset_t all;
  sigfillset(&all);
  pthread_sigmask(SIG_SETMASK, &all, nullptr);
  bool busy = false;
  for (;;) {
    if (busy) {
      // a thread was in the translator: look again shortly
      mach_timespec_t wait = {0, 2000000};
      semaphore_timedwait(KickSem, wait);
    } else {
      semaphore_wait(KickSem);
    }
    busy = false;
    ForEachThread(KickThread, &busy);
  }
  return nullptr;
}

// PDPOLYGLOT_SAMPLE=<seconds>: every so often each guest thread reports where it is, to find
// what a stuck program waits on. Threads are stopped and read through Mach, so a thread with
// every signal blocked shows up too.
int SampleSeconds;

void SampleThread(GuestThread* t, void*) {
  if (pthread_equal(t->Host, pthread_self())) {
    return;
  }
  mach_port_t port = pthread_mach_thread_np(t->Host);
  if (thread_suspend(port) != KERN_SUCCESS) {
    return;
  }
#if defined(__arm64__)
  __darwin_mcontext64 mc {};
  mach_msg_type_number_t count = ARM_THREAD_STATE64_COUNT;
  const thread_state_flavor_t flavor = ARM_THREAD_STATE64;
#else
  __darwin_mcontext64 mc {};
  mach_msg_type_number_t count = x86_THREAD_STATE64_COUNT;
  const thread_state_flavor_t flavor = x86_THREAD_STATE64;
#endif
  if (thread_get_state(port, flavor, reinterpret_cast<thread_state_t>(&mc.__ss), &count) == KERN_SUCCESS) {
    ucontext_t uc {};
    uc.uc_mcontext = &mc;
    siginfo_t info {};
    // no stdio here: the stopped thread may hold its lock
    char buf[128];
    int n = snprintf(buf, sizeof(buf), "pdpolyglot: sample: thread %p port %u in call %d\n", (void*)t, t->Port, (int)t->InCall.load());
    write(2, buf, n);
    Cpu()->ReportFault(t, 0, &info, &uc);
  }
  thread_resume(port);
}

void* SamplerMain(void*) {
  sigset_t all;
  sigfillset(&all);
  pthread_sigmask(SIG_SETMASK, &all, nullptr);
  for (;;) {
    sleep((unsigned)SampleSeconds);
    Log("sample");
    ForEachThread(SampleThread, nullptr);
  }
  return nullptr;
}

void StartSampler() {
  const char* s = getenv("PDPOLYGLOT_SAMPLE");
  SampleSeconds = s ? atoi(s) : 0;
  if (SampleSeconds <= 0) {
    return;
  }
  pthread_t sampler;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_create(&sampler, &attr, SamplerMain, nullptr);
  pthread_attr_destroy(&attr);
}

void StartKicker() {
  semaphore_create(mach_task_self(), &KickSem, SYNC_POLICY_FIFO, 0);
  pthread_t kicker;
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  pthread_create(&kicker, &attr, KickerMain, nullptr);
  pthread_attr_destroy(&attr);
}

// Points the interrupted guest code at the guest handler
void DeliverInto(GuestThread* t, ucontext_t* uc, int sig, const siginfo_t& info, const GuestSigAction& a) {
  uint32_t previous = GuestMask(t, uc->uc_sigmask);
  Cpu()->Interrupt(t, uc, sig, info, a, previous);
  // the host restores this mask when the handler returns, so the guest handler runs under it
  SetGuestMask(t, previous | a.Mask | ((a.Flags & SA_NODEFER) ? 0 : Bit(sig)), uc);
  if (a.Flags & SA_RESETHAND) {
    ResetToDefault(sig);
  }
}

// An async signal the guest no longer handles: what the kernel would have done
void DefaultAction(int sig, const GuestSigAction& a) {
  if (a.Handler == 1) {
    return;
  }
  InstallHost(sig, a);
  pthread_kill(pthread_self(), sig);
}

void TryDeliver(GuestThread* t, ucontext_t* uc) {
  if (t->InCall.load()) {
    return;
  }
  uint32_t pending = t->Pending.load();
  // blocked meanwhile: back to the kernel, which keeps them until they are unblocked.
  // Fault signals sent by someone stay queued here until the guest unblocks them.
  for (uint32_t blocked = pending & uc->uc_sigmask & ~SyncMask; blocked; blocked &= blocked - 1) {
    int sig = __builtin_ctz(blocked) + 1;
    t->Pending.fetch_and(~Bit(sig));
    pthread_kill(pthread_self(), sig);
  }
  pending &= ~GuestMask(t, uc->uc_sigmask);
  if (!pending) {
    return;
  }
  if (!Cpu()->CanInterrupt(t, uc, false)) {
    RequestKick();
    return;
  }
  int sig = __builtin_ctz(pending) + 1;
  t->Pending.fetch_and(~Bit(sig));
  GuestSigAction a = Actions[sig];
  if (a.Handler <= 1) {
    DefaultAction(sig, a);
  } else {
    DeliverInto(t, uc, sig, t->PendingInfo[sig], a);
  }
  if (t->Pending.load()) {
    RequestKick();
  }
}

void HostHandler(int sig, siginfo_t* info, void* context) {
  const int savedErrno = errno;
  auto* uc = static_cast<ucontext_t*>(context);
  GuestThread* t = CurrentThread();

  if (IsSyncFault(sig, info)) {
    if (t && Cpu()->HostFault(t, sig, info, uc)) {
      errno = savedErrno;
      return;
    }
    GuestSigAction a = Actions[sig];
    if (t && a.Handler > 1 && !(GuestMask(t, uc->uc_sigmask) & Bit(sig)) && Cpu()->CanInterrupt(t, uc, true)) {
      DeliverInto(t, uc, sig, *info, a);
      errno = savedErrno;
      return;
    }
    if (Verbose) {
      Cpu()->ReportFault(t, sig, info, uc);
    }
    // no guest handler: the instruction faults again with the default action and ends the process
    struct sigaction dfl {};
    dfl.sa_handler = SIG_DFL;
    sigaction(sig, &dfl, nullptr);
    errno = savedErrno;
    return;
  }

  if (!t) {
    // a host thread with no guest on it, such as an idle workqueue thread: the main thread takes it
    if (!pthread_equal(pthread_self(), MainHost)) {
      pthread_kill(MainHost, sig);
    }
    errno = savedErrno;
    return;
  }

  const uint32_t bit = Bit(sig);
  if (t->Kicked.load() & bit) {
    // our own kick: look at what is pending, the signal itself was queued already
    t->Kicked.fetch_and(~bit);
  } else {
    t->PendingInfo[sig] = *info;
    t->Pending.fetch_or(bit);
  }
  TryDeliver(t, uc);
  errno = savedErrno;
}

} // namespace

void InitSignals() {
  MainHost = pthread_self();
  for (int sig = 1; sig < NSIG; sig++) {
    struct sigaction old {};
    if (sigaction(sig, nullptr, &old) == 0 && old.sa_handler == SIG_IGN) {
      // ignored across exec, as the kernel keeps it for a native program
      Actions[sig].Handler = 1;
    }
    if (IsSyncSignal(sig)) {
      InstallHost(sig, Actions[sig]);
    }
  }
  StartKicker();
  StartSampler();
}

void SignalsAfterForkChild() {
  MainHost = pthread_self();
  if (GuestThread* t = CurrentThread()) {
    t->Kicked = 0;
  }
  StartKicker();
}

CallResult GuestSigaction(uint64_t* args) {
  // sigaction(sig, struct __sigaction* new, struct sigaction* old)
  const int sig = (int)args[0];
  if (sig <= 0 || sig >= NSIG) {
    return {(uint64_t)EINVAL, 0, true};
  }
  GuestSigAction n {};
  const bool set = args[1] != 0;
  if (set) {
    if (sig == SIGKILL || sig == SIGSTOP) {
      return {(uint64_t)EINVAL, 0, true};
    }
    memcpy(&n, reinterpret_cast<const void*>(args[1]), sizeof(n));
  }
  os_unfair_lock_lock(&ActionLock);
  GuestSigAction old = Actions[sig];
  if (set) {
    Actions[sig] = n;
    InstallHost(sig, n);
  }
  os_unfair_lock_unlock(&ActionLock);
  if (args[2]) {
    // struct sigaction: handler, mask, flags
    auto* o = reinterpret_cast<uint8_t*>(args[2]);
    memcpy(o, &old.Handler, 8);
    memcpy(o + 8, &old.Mask, 4);
    memcpy(o + 12, &old.Flags, 4);
  }
  if (set && n.Handler > 1) {
    Log("sigaction(%d): guest handler 0x%llx flags 0x%x", sig, (unsigned long long)n.Handler, n.Flags);
  }
  return {0, 0, false};
}

CallResult GuestSigaltstack(uint64_t* args) {
  // sigaltstack(const stack_t* new, stack_t* old), per thread
  GuestThread* t = CurrentThread();
  if (!t) {
    return {(uint64_t)EINVAL, 0, true};
  }
  stack_t n {};
  const bool set = args[0] != 0;
  if (set) {
    memcpy(&n, reinterpret_cast<const void*>(args[0]), sizeof(n));
  }
  if (args[1]) {
    stack_t o {};
    o.ss_sp = reinterpret_cast<void*>(t->AltSp);
    o.ss_size = t->AltSize;
    o.ss_flags = (t->AltEnabled ? 0 : SS_DISABLE) | (t->OnAltStack ? SS_ONSTACK : 0);
    memcpy(reinterpret_cast<void*>(args[1]), &o, sizeof(o));
  }
  if (set) {
    if (t->OnAltStack) {
      return {(uint64_t)EPERM, 0, true};
    }
    if (n.ss_flags & ~SS_DISABLE) {
      return {(uint64_t)EINVAL, 0, true};
    }
    if (n.ss_flags & SS_DISABLE) {
      t->AltEnabled = false;
    } else {
      if (n.ss_size < MINSIGSTKSZ) {
        return {(uint64_t)ENOMEM, 0, true};
      }
      t->AltSp = reinterpret_cast<uint64_t>(n.ss_sp);
      t->AltSize = n.ss_size;
      t->AltEnabled = true;
    }
  }
  return {0, 0, false};
}

void EnterCall(GuestThread* t) {
  t->InCall.store(true);
}

int LeaveCall(GuestThread* t, siginfo_t* info, GuestSigAction* action, uint32_t* previousMask) {
  t->InCall.store(false);
  uint32_t heldBack = 0;
  for (;;) {
    uint32_t pending = t->Pending.load() & ~heldBack;
    if (!pending) {
      return 0;
    }
    int sig = __builtin_ctz(pending) + 1;
    sigset_t host;
    pthread_sigmask(SIG_BLOCK, nullptr, &host);
    const uint32_t current = GuestMask(t, host);
    if (current & Bit(sig)) {
      if (Bit(sig) & SyncMask) {
        // a fault signal someone sent while the guest blocks it: it waits here
        heldBack |= Bit(sig);
        continue;
      }
      // the call blocked it, sigprocmask for one: the kernel holds it until it is unblocked
      if (t->Pending.fetch_and(~Bit(sig)) & Bit(sig)) {
        pthread_kill(pthread_self(), sig);
      }
      continue;
    }
    if (!(t->Pending.fetch_and(~Bit(sig)) & Bit(sig))) {
      continue;
    }
    GuestSigAction a = Actions[sig];
    if (a.Handler <= 1) {
      DefaultAction(sig, a);
      continue;
    }
    *info = t->PendingInfo[sig];
    *action = a;
    *previousMask = current;
    SetGuestMask(t, current | a.Mask | ((a.Flags & SA_NODEFER) ? 0 : Bit(sig)), nullptr);
    if (a.Flags & SA_RESETHAND) {
      os_unfair_lock_lock(&ActionLock);
      ResetToDefault(sig);
      os_unfair_lock_unlock(&ActionLock);
    }
    return sig;
  }
}

bool RaiseFault(GuestThread* t, int sig, GuestSigAction* action, uint32_t* previousMask) {
  sigset_t host;
  pthread_sigmask(SIG_BLOCK, nullptr, &host);
  const uint32_t current = GuestMask(t, host);
  os_unfair_lock_lock(&ActionLock);
  const GuestSigAction a = Actions[sig];
  if (a.Handler <= 1 || (current & Bit(sig))) {
    // nobody takes it: the process ends with this signal, blocked or ignored makes no difference
    struct sigaction dfl {};
    dfl.sa_handler = SIG_DFL;
    sigaction(sig, &dfl, nullptr);
    os_unfair_lock_unlock(&ActionLock);
    sigset_t only = Bit(sig);
    pthread_sigmask(SIG_UNBLOCK, &only, nullptr);
    pthread_kill(pthread_self(), sig);
    _exit(128 + sig);
  }
  if (a.Flags & SA_RESETHAND) {
    ResetToDefault(sig);
  }
  os_unfair_lock_unlock(&ActionLock);
  *action = a;
  *previousMask = current;
  SetGuestMask(t, current | a.Mask | ((a.Flags & SA_NODEFER) ? 0 : Bit(sig)), nullptr);
  return true;
}

void SigreturnFinish(GuestThread* t, uint32_t mask, bool onAltStack) {
  t->OnAltStack = onAltStack;
  SetGuestMask(t, mask, nullptr);
}

uint32_t HostSignalMask(uint32_t guestMask) {
  return guestMask & ~SyncMask;
}

CallResult GuestSigprocmask(uint32_t number, uint64_t* args) {
  // sigprocmask(how, const sigset_t* set, sigset_t* oset)
  GuestThread* t = CurrentThread();
  const int how = (int)args[0];
  uint32_t set = 0;
  sigset_t hostSet = 0;
  sigset_t hostOld = 0;
  if (args[1]) {
    memcpy(&set, reinterpret_cast<const void*>(args[1]), sizeof(set));
    hostSet = set & ~SyncMask;
  }
  const uint64_t hostArgs[8] = {args[0], args[1] ? reinterpret_cast<uint64_t>(&hostSet) : 0, reinterpret_cast<uint64_t>(&hostOld)};
  CallResult r = HostBSD(number, hostArgs);
  if (r.Error) {
    return r;
  }
  const uint32_t old = GuestMask(t, hostOld);
  if (t && args[1]) {
    switch (how) {
    case SIG_BLOCK: t->SyncBlocked |= set & SyncMask; break;
    case SIG_UNBLOCK: t->SyncBlocked &= ~set; break;
    case SIG_SETMASK: t->SyncBlocked = set & SyncMask; break;
    default: break;
    }
  }
  if (args[2]) {
    memcpy(reinterpret_cast<void*>(args[2]), &old, sizeof(old));
  }
  return r;
}

uint64_t SignalStackTop(GuestThread* t, const GuestSigAction& action, uint64_t sp, bool* onAltStack) {
  const bool inside = t->AltEnabled && sp > t->AltSp && sp <= t->AltSp + t->AltSize;
  *onAltStack = t->OnAltStack || inside;
  if ((action.Flags & SA_ONSTACK) && t->AltEnabled && !*onAltStack) {
    t->OnAltStack = true;
    return t->AltSp + t->AltSize;
  }
  return 0;
}

} // namespace pdpolyglot
