// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: the a64x side of guest threads and signals.
//
// Each host thread that runs guest code owns one struct cpu, all of them share a64x's
// code cache. System calls run in the dispatcher, never inside of translated code.
//
// A fault lands on the guest instruction that made it: a64x keeps, for each host
// instruction that touches guest memory, what it needs to bring struct cpu up to date.
// Asynchronous signals wait for the dispatcher, which the handler asks for by taking the
// block budget away. The frame is the one the arm64 kernel's sendsig builds
// (bsd/dev/arm/unix_signal.c), entered at the guest's _sigtramp with the handler,
// infostyle, signal, siginfo, ucontext and token in x0 to x5.

#include "Runtime.h"

#include <libproc.h>
#include <setjmp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ucontext.h>
#include <unistd.h>

#include <mach/mach.h>
#include <mach/mach_time.h>
#include <mach/mach_vm.h>

namespace pdpolyglot {
namespace {

// arm64 Darwin thread state structures, mach/arm/_structs.h
struct ArmExceptionState64 {
  uint64_t Far;
  uint32_t Esr;
  uint32_t Exception;
};
static_assert(sizeof(ArmExceptionState64) == 16);

struct ArmThreadState64 {
  uint64_t X[29];
  uint64_t Fp;
  uint64_t Lr;
  uint64_t Sp;
  uint64_t Pc;
  uint32_t Cpsr;
  uint32_t Flags;
};
static_assert(sizeof(ArmThreadState64) == 272);

struct alignas(16) ArmNeonState64 {
  uint8_t V[32][16];
  uint32_t Fpsr;
  uint32_t Fpcr;
};
static_assert(sizeof(ArmNeonState64) == 528);

struct ArmMcontext64 {
  ArmExceptionState64 Es;
  ArmThreadState64 Ss;
  ArmNeonState64 Ns;
};
static_assert(sizeof(ArmMcontext64) == 816);

// struct user_ucontext64, the same shape as the host's ucontext_t
struct GuestUcontext {
  int32_t OnStack;
  uint32_t SigMask;
  uint64_t StackSp;
  uint64_t StackSize;
  int32_t StackFlags;
  int32_t Pad;
  uint64_t Link;
  uint64_t McSize;
  uint64_t Mcontext;
};
static_assert(sizeof(GuestUcontext) == sizeof(ucontext_t));

struct SignalFrame {
  siginfo_t Info;
  GuestUcontext Uctx;
  ArmMcontext64 Mctx;
};
static_assert(sizeof(siginfo_t) == 104 && sizeof(SignalFrame) == 976);

constexpr uint64_t RedZone = 128;
constexpr uint32_t NzcvMask = 0xF0000000;

// ESR_EL1: the exception class in the top bits, IL, and for data aborts WnR and the fault code
constexpr uint32_t EcInstructionAbort = 0x20;
constexpr uint32_t EcPcAlignment = 0x22;
constexpr uint32_t EcDataAbort = 0x24;
constexpr uint32_t EcBrk = 0x3C;
constexpr uint32_t Esr(uint32_t ec, uint32_t iss) {
  return (ec << 26) | (1U << 25) | iss;
}

struct machine Machine;
u8* CodeMap;
constexpr u64 CodeMapMask = (1U << 22) - 1;
bool UseJit = true;

struct A64Thread {
  struct cpu Cpu;
  jmp_buf Leave; // back in Run()
  bool First;    // the main thread's, which a64x's report at exit reads
};

A64Thread* State(GuestThread* t) {
  return static_cast<A64Thread*>(t->CpuState);
}

// Guest memory is host memory: a64x's TLB hands out the address itself
u8* UserPage(struct cpu*, u64 va, int) {
  // page zero is never mapped, a64x takes a null host page for a fault
  return va < 0x1000 ? nullptr : reinterpret_cast<u8*>(va);
}

int NoMmioRead(struct cpu*, u64, int, u64*) {
  return 0;
}

int NoMmioWrite(struct cpu*, u64, int, u64) {
  return 0;
}

// CNTVCT_EL0 counts the host's nanoseconds, so CNTFRQ_EL0 says 1 GHz
u64 Counter(struct cpu*) {
  return mach_absolute_time();
}

int SysReg(struct cpu*, u32 key, int write, u64* v) {
  constexpr u32 CNTFRQ_EL0 = (3 << 14) | (3 << 11) | (14 << 7) | (0 << 3) | 0;
  if (!write && key == CNTFRQ_EL0) {
    *v = 1000000000ULL;
    return 1;
  }
  return 0;
}

// a64x found the fault itself: a trap or undefined instruction, or an address in page zero.
// c->pc is the instruction. Goes back to a64x's loop, at the handler
void Fault(struct cpu* c, u32 ec, u32 iss, u64 far) {
  GuestThread* t = ThreadOf(c);
  int sig = SIGILL;
  siginfo_t info {};
  info.si_code = ILL_ILLTRP;
  switch (ec) {
  case EcBrk:
    sig = SIGTRAP;
    info.si_code = TRAP_BRKPT;
    break;
  case EcPcAlignment:
    sig = SIGBUS;
    info.si_code = BUS_ADRALN;
    break;
  case EcInstructionAbort:
  case EcDataAbort:
    sig = SIGSEGV;
    info.si_code = SEGV_ACCERR;
    break;
  default: far = 0; break;
  }
  if (sig == SIGSEGV || sig == SIGBUS) {
    info.si_addr = reinterpret_cast<void*>(far);
  }
  if (Verbose) {
    Log("guest exception class 0x%x at pc 0x%llx, instruction %08x, address 0x%llx", ec, (unsigned long long)c->pc, c->cur_insn,
        (unsigned long long)far);
  }
  // the translator's lock must be free before the guest or the kernel take over
  if (c->jit) {
    jit_unlock_cpu(c);
  }
  GuestSigAction action;
  uint32_t previousMask;
  if (RaiseFault(t, sig, &action, &previousMask)) {
    BuildSignalFrame(t, sig, info, action, previousMask, far, Esr(ec, iss));
  }
  _longjmp(c->jb, 1);
}

// a64x saw c->events: a signal waits
void Event(struct cpu* c) {
  siginfo_t info;
  GuestSigAction action;
  uint32_t previousMask;
  GuestThread* t = ThreadOf(c);
  if (int sig = LeaveCall(t, &info, &action, &previousMask)) {
    BuildSignalFrame(t, sig, info, action, previousMask);
  }
}

// Where the host continues after a fault in a64x's own code, its helpers or the interpreter
extern "C" [[noreturn]] void pd_a64_unwind(struct cpu* c) {
  _longjmp(c->jb, 1);
}

A64Thread* NewState(GuestThread* t) {
  void* p = nullptr;
  if (posix_memalign(&p, 64, sizeof(A64Thread))) {
    Die("cannot allocate a guest CPU");
  }
  memset(p, 0, sizeof(A64Thread));
  auto* s = static_cast<A64Thread*>(p);
  struct cpu* c = &s->Cpu;
  cpu_reset(c);
  c->user = 1;
  c->el = 0;
  c->m = &Machine;
  c->mctx = t;
  // FP and AdvSIMD enabled at EL0
  c->cpacr = 3 << 20;
  if (const char* trace = getenv("PDPOLYGLOT_TRACE")) {
    // PDPOLYGLOT_TRACE=lo:hi dumps registers before every instruction in [lo, hi)
    c->trace = 1;
    sscanf(trace, "%llx:%llx", (unsigned long long*)&c->trace_lo, (unsigned long long*)&c->trace_hi);
  }
  if (UseJit) {
    c->codemap = CodeMap;
    c->codemap_mask = CodeMapMask;
    c->codemap_pages = CodeMapMask + 1;
    // the main thread comes first, alone, and sets the code cache up
    static bool started;
    if (!started) {
      started = true;
      s->First = true;
      jit_init(c);
      UseJit = c->jit;
      Log("%s", c->jit ? "JIT" : "no memory for the JIT, interpreting");
    } else {
      jit_add_cpu(c);
    }
  }
  return s;
}

// The guest file and offset an address belongs to
void Describe(uint64_t pc, char* out, size_t size) {
  char path[256] = "?";
  uint64_t start = 0;
  mach_vm_address_t addr = pc;
  mach_vm_size_t length = 0;
  vm_region_basic_info_data_64_t info;
  mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
  mach_port_t object = MACH_PORT_NULL;
  if (mach_vm_region(mach_task_self(), &addr, &length, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&info), &count,
                     &object) == KERN_SUCCESS &&
      addr <= pc) {
    start = addr - info.offset;
    proc_regionfilename(getpid(), addr, path, sizeof(path));
  }
  snprintf(out, size, "0x%llx = %s+0x%llx", (unsigned long long)pc, path, (unsigned long long)(pc - start));
}

// Host registers in the order x86 numbers them
void HostRegisters(const ucontext_t* uc, uint64_t* r) {
  const auto& ss = uc->uc_mcontext->__ss;
  const uint64_t all[16] = {ss.__rax, ss.__rcx, ss.__rdx, ss.__rbx, ss.__rsp, ss.__rbp, ss.__rsi, ss.__rdi,
                            ss.__r8,  ss.__r9,  ss.__r10, ss.__r11, ss.__r12, ss.__r13, ss.__r14, ss.__r15};
  memcpy(r, all, sizeof(all));
}

class A64Cpu final : public GuestCpu {
public:
  void Run(GuestThread* t, const GuestThreadStart& start) override {
    if (!t->CpuState) {
      t->CpuState = NewState(t);
    }
    A64Thread* s = State(t);
    struct cpu* c = &s->Cpu;
    t->InCall.store(false);
    memset(c->x, 0, sizeof(c->x));
    memset(c->v, 0, sizeof(c->v));
    memcpy(c->x, start.Args, sizeof(start.Args));
    c->sp[0] = start.Sp;
    c->pc = start.Pc;
    c->tpidrro0 = start.TsdBase;
    c->tpidr0 = 0;
    c->nzcv = 0;
    c->fpcr = c->fpsr = 0;
    c->excl_valid = 0;
    if (_setjmp(s->Leave) == 0) {
      for (;;) {
        cpu_run(c, ~0ULL >> 1);
      }
    }
  }

  void Leave(GuestThread* t) override {
    t->InCall.store(false);
    _longjmp(State(t)->Leave, 1);
  }

  void Destroy(GuestThread* t) override {
    A64Thread* s = State(t);
    t->CpuState = nullptr;
    jit_remove_cpu(&s->Cpu);
    if (!s->First) {
      free(s);
    }
  }

  bool CanInterrupt(GuestThread* t, void* hostContext, bool synchronous) override {
    A64Thread* s = State(t);
    if (!s) {
      return false;
    }
    struct cpu* c = &s->Cpu;
    if (!synchronous) {
      // the guest's registers are spread over the host's here, a64x's loop has them in order
      c->events = 1;
      c->jit_budget = 0;
      return false;
    }
    if (t->InCall.load()) {
      return false;
    }
    auto* uc = static_cast<ucontext_t*>(hostContext);
    const uint64_t rip = uc->uc_mcontext->__ss.__rip;
    if (!jit_in_code(rip)) {
      // the interpreter and a64x's helpers work on struct cpu
      return true;
    }
    uint64_t regs[16];
    HostRegisters(uc, regs);
    return jit_fault_state(c, rip, regs);
  }

  void Interrupt(GuestThread* t, void* hostContext, int sig, const siginfo_t& info, const GuestSigAction& action,
                 uint32_t previousMask) override {
    struct cpu* c = &State(t)->Cpu;
    auto* uc = static_cast<ucontext_t*>(hostContext);
    auto& ss = uc->uc_mcontext->__ss;
    const bool write = uc->uc_mcontext->__es.__err & 2;
    // a translation fault at the last level
    BuildSignalFrame(t, sig, info, action, previousMask, reinterpret_cast<uint64_t>(info.si_addr),
                     Esr(EcDataAbort, 0x07 | (write ? 1U << 6 : 0)));
    if (jit_in_code(ss.__rip)) {
      ss.__rip = jit_leave_pc();
      return;
    }
    ss.__rdi = reinterpret_cast<uint64_t>(c);
    // below the red zone, less the return address, as at any function entry
    ss.__rsp = ((ss.__rsp - 256) & ~15ULL) - 8;
    ss.__rip = reinterpret_cast<uint64_t>(&pd_a64_unwind);
  }

  void ReportFault(GuestThread* t, int sig, siginfo_t* info, void* hostContext) override {
    auto* uc = static_cast<ucontext_t*>(hostContext);
    const uint64_t rip = uc->uc_mcontext->__ss.__rip;
    char buf[512];
    char place[320];
    Describe(rip, place, sizeof(place));
    int n = snprintf(buf, sizeof(buf), "pdpolyglot: signal %d, address 0x%llx, host rip %s%s\n", sig, (unsigned long long)info->si_addr,
                     place, jit_in_code(rip) ? " (translated code)" : "");
    write(2, buf, n);
    if (!t || !State(t)) {
      return;
    }
    struct cpu* c = &State(t)->Cpu;
    if (sig && jit_in_code(rip)) {
      uint64_t regs[16];
      HostRegisters(uc, regs);
      jit_fault_state(c, rip, regs);
    }
    Describe(c->pc, place, sizeof(place));
    n = snprintf(buf, sizeof(buf), "pdpolyglot: guest pc %s, instruction %08x\n", place, c->cur_insn);
    write(2, buf, n);
    Describe(c->x[30], place, sizeof(place));
    n = snprintf(buf, sizeof(buf), "pdpolyglot: guest lr %s, sp 0x%llx, tsd 0x%llx\n", place, (unsigned long long)c->sp[0],
                 (unsigned long long)c->tpidrro0);
    write(2, buf, n);
    for (int r = 0; r < 28; r += 4) {
      n = snprintf(buf, sizeof(buf), "pdpolyglot:   x%d 0x%llx x%d 0x%llx x%d 0x%llx x%d 0x%llx\n", r, (unsigned long long)c->x[r], r + 1,
                   (unsigned long long)c->x[r + 1], r + 2, (unsigned long long)c->x[r + 2], r + 3, (unsigned long long)c->x[r + 3]);
      write(2, buf, n);
    }
  }
};

A64Cpu TheA64Cpu;

} // namespace

GuestThread* ThreadOf(struct cpu* c) {
  return static_cast<GuestThread*>(c->mctx);
}

void InitA64Cpu() {
  Machine.user_page = UserPage;
  Machine.mmio_read = NoMmioRead;
  Machine.mmio_write = NoMmioWrite;
  Machine.svc = GuestSvc;
  Machine.counter = Counter;
  Machine.sysreg = SysReg;
  Machine.fault = Fault;
  Machine.event = Event;
  // PDPOLYGLOT_NOJIT=1 interprets everything, for comparing and bisecting
  const char* nojit = getenv("PDPOLYGLOT_NOJIT");
  UseJit = !(nojit && *nojit && *nojit != '0');
  if (UseJit) {
    // one byte per page, hashed: the whole address space would not fit, and a hit only
    // sends the store to the JIT's exact list of pages with code
    CodeMap = static_cast<u8*>(calloc(CodeMapMask + 1, 1));
    UseJit = CodeMap != nullptr;
  }
  SetGuestCpu(&TheA64Cpu);
}

void BuildSignalFrame(GuestThread* t, int sig, const siginfo_t& info, const GuestSigAction& action, uint32_t previousMask, uint64_t far,
                      uint32_t esr) {
  struct cpu* c = &State(t)->Cpu;
  bool wasOnAltStack;
  uint64_t sp = SignalStackTop(t, action, c->sp[0], &wasOnAltStack);
  const bool onAlt = sp != 0;
  if (!sp) {
    sp = c->sp[0];
  }
  sp = (sp - sizeof(SignalFrame) - RedZone) & ~15ULL;

  SignalFrame f {};
  f.Mctx.Es.Far = far;
  f.Mctx.Es.Esr = esr;
  auto& ss = f.Mctx.Ss;
  memcpy(ss.X, c->x, sizeof(ss.X));
  ss.Fp = c->x[29];
  ss.Lr = c->x[30];
  ss.Sp = c->sp[0];
  ss.Pc = c->pc;
  ss.Cpsr = c->nzcv & NzcvMask;
  memcpy(f.Mctx.Ns.V, c->v, sizeof(f.Mctx.Ns.V));
  f.Mctx.Ns.Fpsr = c->fpsr;
  f.Mctx.Ns.Fpcr = c->fpcr;

  f.Info = info;
  f.Info.si_signo = sig;
  if (sig != SIGSEGV && sig != SIGBUS) {
    // sendsig reports the interrupted pc unless a fault has an address of its own
    f.Info.si_addr = reinterpret_cast<void*>(c->pc);
  }

  f.Uctx.OnStack = wasOnAltStack;
  f.Uctx.SigMask = previousMask;
  f.Uctx.StackSp = sp;
  f.Uctx.StackSize = onAlt ? t->AltSize : 0;
  f.Uctx.StackFlags = wasOnAltStack ? SS_ONSTACK : 0;
  f.Uctx.McSize = sizeof(ArmMcontext64);
  f.Uctx.Mcontext = sp + offsetof(SignalFrame, Mctx);
  memcpy(reinterpret_cast<void*>(sp), &f, sizeof(f));

  Log("signal %d to the guest handler 0x%llx at pc 0x%llx", sig, (unsigned long long)action.Handler, (unsigned long long)c->pc);
  c->x[0] = action.Handler;
  c->x[1] = (action.Flags & SA_SIGINFO) ? UC_FLAVOR : UC_TRAD;
  c->x[2] = (uint64_t)sig;
  c->x[3] = sp + offsetof(SignalFrame, Info);
  c->x[4] = sp + offsetof(SignalFrame, Uctx);
  // sigreturn's token: the runtime does not check it
  c->x[5] = 0;
  c->sp[0] = sp;
  c->pc = action.Tramp;
  c->nzcv = 0;
  c->excl_valid = 0;
}

void GuestSigreturn(GuestThread* t, uint64_t uctxAddr, uint32_t infostyle) {
  if (infostyle == UC_SET_ALT_STACK) {
    t->OnAltStack = true;
    return;
  }
  if (infostyle == UC_RESET_ALT_STACK) {
    t->OnAltStack = false;
    return;
  }
  struct cpu* c = &State(t)->Cpu;
  GuestUcontext uc;
  memcpy(&uc, reinterpret_cast<const void*>(uctxAddr), sizeof(uc));
  ArmMcontext64 mc;
  memcpy(&mc, reinterpret_cast<const void*>(uc.Mcontext), sizeof(mc));
  memcpy(c->x, mc.Ss.X, sizeof(mc.Ss.X));
  c->x[29] = mc.Ss.Fp;
  c->x[30] = mc.Ss.Lr;
  c->sp[0] = mc.Ss.Sp;
  c->pc = mc.Ss.Pc;
  c->nzcv = mc.Ss.Cpsr & NzcvMask;
  memcpy(c->v, mc.Ns.V, sizeof(mc.Ns.V));
  c->fpsr = mc.Ns.Fpsr;
  c->fpcr = mc.Ns.Fpcr;
  c->excl_valid = 0;
  SigreturnFinish(t, uc.SigMask, uc.OnStack & 1);
}

} // namespace pdpolyglot
