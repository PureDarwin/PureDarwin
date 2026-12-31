// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: the FEXCore side of guest threads and signals.
//
// Each host thread that runs guest code owns one FEXCore thread state. A guest
// thread leaves FEXCore through the dispatcher's thread stop handler, the way
// FEXCore stops a thread itself. Signals use the x86_64 Darwin frame the
// kernel's sendsig builds (bsd/dev/i386/unix_signal.c): red zone, ucontext,
// siginfo, then the mcontext, entered at the guest's _sigtramp with the handler,
// infostyle, signal, siginfo and ucontext in rdi rsi rdx rcx r8.

#include "Runtime.h"

#include <FEXCore/Core/Context.h>
#include <FEXCore/Core/CoreState.h>
#include <FEXCore/Core/SignalDelegator.h>
#include <FEXCore/Core/X86Enums.h>
#include <FEXCore/Debug/InternalThreadState.h>
#include <FEXCore/Utils/ArchHelpers/Arm64.h>

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ucontext.h>
#include <unistd.h>

#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>

namespace pdpolyglot {

using namespace FEXCore::X86State;

// The dispatcher's thread stop handler pops what the dispatcher pushed and returns from ExecuteThread
extern "C" [[noreturn]] void pd_fex_leave(uint64_t sp, uint64_t pc);
__asm__(".text\n"
        ".private_extern _pd_fex_leave\n"
        ".p2align 2\n"
        "_pd_fex_leave:\n"
        "  mov sp, x0\n"
        "  br x1\n");

namespace {

// x86_64 Darwin thread state structures, mach/i386/_structs.h
struct X86ExceptionState64 {
  uint16_t TrapNo;
  uint16_t Cpu;
  uint32_t Err;
  uint64_t FaultVaddr;
};
static_assert(sizeof(X86ExceptionState64) == 16);

struct X86ThreadState64 {
  uint64_t Rax, Rbx, Rcx, Rdx, Rdi, Rsi, Rbp, Rsp, R8, R9, R10, R11, R12, R13, R14, R15, Rip, Rflags, Cs, Fs, Gs;
};
static_assert(sizeof(X86ThreadState64) == 168);

struct __attribute__((packed)) X86FloatState64 {
  int32_t Reserved[2];
  uint16_t Fcw;
  uint16_t Fsw;
  uint8_t Ftw;
  uint8_t Rsrv1;
  uint16_t Fop;
  uint32_t Ip;
  uint16_t Cs;
  uint16_t Rsrv2;
  uint32_t Dp;
  uint16_t Ds;
  uint16_t Rsrv3;
  uint32_t Mxcsr;
  uint32_t MxcsrMask;
  uint8_t Stmm[8][16];
  uint8_t Xmm[16][16];
  uint8_t Rsrv4[96];
  int32_t Reserved1;
};
static_assert(sizeof(X86FloatState64) == 524);

struct X86Mcontext64 {
  X86ExceptionState64 Es;
  X86ThreadState64 Ss;
  X86FloatState64 Fs;
};
static_assert(sizeof(X86Mcontext64) == 712);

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
static_assert(sizeof(GuestUcontext) == 56);
static_assert(sizeof(GuestUcontext) == sizeof(ucontext_t));

constexpr uint64_t RedZone = 128;
constexpr uint32_t EFLAGS_TF = 1U << 8;
constexpr uint32_t EFLAGS_DF = 1U << 10;
// What sigreturn takes from the guest: the arithmetic flags, TF, DF, OF and AC
constexpr uint32_t EFLAGS_USER = 0x00000CD5 | EFLAGS_TF | (1U << 18);

FEXCore::Core::CPUState::gdt_segment* GDT;

// Spare FEX state per host thread
struct FexThread {
  FEXCore::Core::InternalThreadState* Thread;
  void* CallRetAlloc;
  uint64_t LastCallRip;
};

FexThread* Fex(GuestThread* t) {
  return static_cast<FexThread*>(t->CpuState);
}

FexThread* NewFexThread(GuestThread* t) {
  auto* ft = new FexThread {};
  ft->Thread = CTX->CreateThread(0, 0);
  ft->Thread->FrontendPtr = t;

  // FEXCore's call-return prediction stack, with a guard page on each side, started a quarter
  // of the way up so an unbalanced guest has room both ways
  constexpr size_t Size = FEXCore::Core::InternalThreadState::CALLRET_STACK_SIZE;
  constexpr size_t Guard = FEXCore::Utils::FEX_PAGE_SIZE;
  void* alloc = mmap(nullptr, Size + 2 * Guard, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
  if (alloc == MAP_FAILED) {
    Die("cannot allocate the call-return stack");
  }
  auto base = reinterpret_cast<uint8_t*>(alloc) + Guard;
  mprotect(base, Size, PROT_READ | PROT_WRITE);
  ft->CallRetAlloc = alloc;
  ft->Thread->CallRetStackBase = base;

  // FEXCore decodes through the code segment descriptor: a flat 64-bit user CS at the
  // x86_64 kernel's selector, 0x2b (GDT index 5, RPL 3)
  auto& State = ft->Thread->CurrentFrame->State;
  State.segment_arrays[FEXCore::Core::CPUState::SEGMENT_ARRAY_INDEX_GDT] = GDT;
  State.segment_arrays[FEXCore::Core::CPUState::SEGMENT_ARRAY_INDEX_LDT] = GDT;
  State.cs_idx = (5 << 3) | 3;
  State.cs_cached = 0;
  return ft;
}

uint64_t& Reg(FEXCore::Core::CPUState& S, int r) {
  return S.gregs[r];
}

// x87 status word from FEX's split flags
uint16_t ReadFsw(const FEXCore::Core::CPUState& S) {
  return (uint16_t)((S.flags[X87FLAG_TOP_LOC] << 11) | (S.flags[X87FLAG_C0_LOC] << 8) | (S.flags[X87FLAG_C1_LOC] << 9) |
                    (S.flags[X87FLAG_C2_LOC] << 10) | (S.flags[X87FLAG_C3_LOC] << 14) | S.flags[X87FLAG_IE_LOC]);
}

void WriteFsw(FEXCore::Core::CPUState& S, uint16_t fsw) {
  S.flags[X87FLAG_IE_LOC] = fsw & 1;
  S.flags[X87FLAG_C0_LOC] = (fsw >> 8) & 1;
  S.flags[X87FLAG_C1_LOC] = (fsw >> 9) & 1;
  S.flags[X87FLAG_C2_LOC] = (fsw >> 10) & 1;
  S.flags[X87FLAG_TOP_LOC] = (fsw >> 11) & 7;
  S.flags[X87FLAG_C3_LOC] = (fsw >> 14) & 1;
}

class FexCpu final : public GuestCpu {
public:
  void Run(GuestThread* t, const GuestThreadStart& start) override {
    FexThread* ft = Fex(t);
    if (!ft) {
      ft = NewFexThread(t);
      t->CpuState = ft;
    }
    t->InCall.store(false);
    auto* Thread = ft->Thread;
    auto* Frame = Thread->CurrentFrame;
    auto& S = Frame->State;
    memset(S.gregs, 0, sizeof(S.gregs));
    memset(&S.xmm, 0, sizeof(S.xmm));
    memset(S.mm, 0, sizeof(S.mm));
    S.rip = start.Pc;
    Reg(S, REG_RSP) = start.Sp;
    static constexpr int ArgRegs[6] = {REG_RDI, REG_RSI, REG_RDX, REG_RCX, REG_R8, REG_R9};
    for (int i = 0; i < 6; i++) {
      Reg(S, ArgRegs[i]) = start.Args[i];
    }
    S.gs_cached = start.TsdBase;
    S.fs_cached = 0;
    S.FCW = 0x37F;
    S.AbridgedFTW = 0;
    S.mxcsr = 0x1F80;
    S.callret_sp = reinterpret_cast<uint64_t>(Thread->CallRetStackBase) + FEXCore::Core::InternalThreadState::CALLRET_STACK_SIZE / 4;
    Frame->InSyscallInfo = 0;
    ft->LastCallRip = 0;
    // IF and the reserved bit, as a new x86_64 thread starts
    CTX->SetFlagsFromCompactedEFLAGS(Thread, 0x202);
    CTX->ExecuteThread(Thread);
  }

  void Leave(GuestThread* t) override {
    auto* Frame = Fex(t)->Thread->CurrentFrame;
    Frame->InSyscallInfo = 0;
    t->InCall.store(false);
    // From a guest call the registers are in the frame already: skip the spill
    pd_fex_leave(Frame->ReturningStackLocation, Delegator->GetConfig().ThreadStopHandlerAddress);
  }

  void Destroy(GuestThread* t) override {
    FexThread* ft = Fex(t);
    t->CpuState = nullptr;
    munmap(ft->CallRetAlloc, FEXCore::Core::InternalThreadState::CALLRET_STACK_SIZE + 2 * FEXCore::Utils::FEX_PAGE_SIZE);
    CTX->DestroyThread(ft->Thread);
    delete ft;
  }

  bool CanInterrupt(GuestThread* t, void* hostContext, bool synchronous) override {
    FexThread* ft = Fex(t);
    if (!ft) {
      return false;
    }
    auto* uc = static_cast<ucontext_t*>(hostContext);
    const uint64_t pc = uc->uc_mcontext->__ss.__pc;
    if (!CTX->IsAddressInCodeBuffer(ft->Thread, pc)) {
      // the dispatcher, the compiler or a guest call: guest state is not at an instruction boundary
      return false;
    }
    if (synchronous) {
      return true;
    }
    if (ft->Thread->CurrentFrame->State.DeferredSignalRefCount.Load() != 0) {
      return false;
    }
    // The spill before a guest call and the fill after it belong to the call's syscall
    // instruction: restarting there could run the call twice, so wait for the call
    return CTX->RestoreRIPFromHostPC(ft->Thread, pc) != ft->LastCallRip;
  }

  void Interrupt(GuestThread* t, void* hostContext, int sig, const siginfo_t& info, const GuestSigAction& action,
                 uint32_t previousMask) override {
    FexThread* ft = Fex(t);
    auto* Thread = ft->Thread;
    auto* Frame = Thread->CurrentFrame;
    auto* uc = static_cast<ucontext_t*>(hostContext);
    auto& ss = uc->uc_mcontext->__ss;
    auto& ns = uc->uc_mcontext->__ns;
    const auto& Config = Delegator->GetConfig();
    // x0-x28, fp and lr sit one after another in the host thread state
    uint64_t* hostGPRs = &ss.__x[0];

    // Statically allocated guest registers live in host registers inside translated code.
    // Registers a guest call already spilled are in the frame.
    const uint32_t spilled = (uint32_t)(Frame->InSyscallInfo & 0xFFFF);
    Frame->State.rip = CTX->RestoreRIPFromHostPC(Thread, ss.__pc);
    for (size_t i = 0; i < Config.SRAGPRCount; i++) {
      const uint8_t host = Config.SRAGPRMapping[i];
      if (!(spilled & (1U << host))) {
        Frame->State.gregs[i] = hostGPRs[host];
      }
    }
    for (size_t i = 0; i < Config.SRAFPRCount; i++) {
      memcpy(&Frame->State.xmm.sse.data[i][0], &ns.__v[Config.SRAFPRMapping[i]], 16);
    }
    uint32_t eflags = CTX->ReconstructCompactedEFLAGS(Thread, true, hostGPRs, ss.__cpsr);
    CTX->SetFlagsFromCompactedEFLAGS(Thread, eflags);
    // the call-return stack pointer is pinned to x25 in translated code
    Frame->State.callret_sp = ss.__x[25];
    Frame->InSyscallInfo = 0;

    BuildSignalFrame(t, sig, info, action, previousMask);

    // Back in at the dispatcher, which loads the guest registers from the frame
    ss.__pc = Config.AbsoluteLoopTopAddressFillSRA;
    ss.__x[28] = reinterpret_cast<uint64_t>(Frame);
    ss.__x[1] = 0;
  }

  bool HostFault(GuestThread* t, int sig, siginfo_t* info, void* hostContext) override {
    FexThread* ft = Fex(t);
    if (sig != SIGBUS || !ft) {
      return false;
    }
    auto* uc = static_cast<ucontext_t*>(hostContext);
    auto& ss = uc->uc_mcontext->__ss;
    // x86 allows unaligned atomics and ordered loads, arm64 faults on them: FEXCore rewrites the access
    if ((reinterpret_cast<uint64_t>(info->si_addr) & 15) == 0 || !CTX->IsAddressInCodeBuffer(ft->Thread, ss.__pc)) {
      return false;
    }
    auto r = FEXCore::ArchHelpers::Arm64::HandleUnalignedAccess(ft->Thread, FEXCore::ArchHelpers::Arm64::UnalignedHandlerType::HalfBarrier,
                                                               ss.__pc, &ss.__x[0]);
    if (!r) {
      return false;
    }
    ss.__pc += *r;
    return true;
  }

  void ReportFault(GuestThread* t, int sig, siginfo_t* info, void* hostContext) override {
    auto* uc = static_cast<ucontext_t*>(hostContext);
    auto& ss = uc->uc_mcontext->__ss;
    char buf[512];
    uint64_t base = reinterpret_cast<uint64_t>(&pd_fex_leave);
    int n = snprintf(buf, sizeof(buf), "pdpolyglot: signal %d at pc 0x%llx (runtime%+lld) lr 0x%llx addr 0x%llx\n", sig,
                     (unsigned long long)ss.__pc, (long long)(ss.__pc - base), (unsigned long long)ss.__lr,
                     (unsigned long long)info->si_addr);
    write(2, buf, n);
    if (!t || !Fex(t)) {
      return;
    }
    auto* Thread = Fex(t)->Thread;
    if (CTX->IsAddressInCodeBuffer(Thread, ss.__pc)) {
      const auto* code = reinterpret_cast<const uint32_t*>(ss.__pc);
      n = snprintf(buf, sizeof(buf), "pdpolyglot: host code %08x %08x [%08x] %08x, si_code %d\n", code[-2], code[-1], code[0], code[1],
                   info->si_code);
      write(2, buf, n);
      for (int i = 0; i < 32; i += 4) {
        n = snprintf(buf, sizeof(buf), "pdpolyglot:   x%d 0x%llx x%d 0x%llx x%d 0x%llx x%d 0x%llx\n", i, (unsigned long long)(&ss.__x[0])[i],
                     i + 1, (unsigned long long)(&ss.__x[0])[i + 1], i + 2, (unsigned long long)(&ss.__x[0])[i + 2], i + 3,
                     (unsigned long long)(&ss.__x[0])[i + 3]);
        write(2, buf, n);
      }
    }
    auto& S = Thread->CurrentFrame->State;
    uint64_t gregs[16];
    memcpy(gregs, S.gregs, sizeof(gregs));
    uint64_t rip = S.rip;
    if (CTX->IsAddressInCodeBuffer(Thread, ss.__pc)) {
      // in translated code the guest registers are still in host registers
      rip = CTX->RestoreRIPFromHostPC(Thread, ss.__pc);
      const auto& Config = Delegator->GetConfig();
      for (size_t i = 0; i < Config.SRAGPRCount && i < 16; i++) {
        gregs[i] = ss.__x[Config.SRAGPRMapping[i]];
      }
    }
    char path[256] = "?";
    uint64_t start = 0;
    {
      mach_vm_address_t addr = rip;
      mach_vm_size_t size = 0;
      vm_region_basic_info_data_64_t vinfo;
      mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
      mach_port_t object = MACH_PORT_NULL;
      if (mach_vm_region(mach_task_self(), &addr, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&vinfo), &count,
                         &object) == KERN_SUCCESS) {
        start = addr - vinfo.offset;
        proc_regionfilename(getpid(), addr, path, sizeof(path));
      }
    }
    n = snprintf(buf, sizeof(buf), "pdpolyglot: guest rip 0x%llx = %s+0x%llx, gs 0x%llx\n", (unsigned long long)rip, path,
                 (unsigned long long)(rip - start), (unsigned long long)S.gs_cached);
    write(2, buf, n);
    static const char* Names[16] = {"rax", "rcx", "rdx", "rbx", "rsp", "rbp", "rsi", "rdi", "r8", "r9", "r10", "r11", "r12", "r13", "r14", "r15"};
    for (int i = 0; i < 16; i += 4) {
      n = snprintf(buf, sizeof(buf), "pdpolyglot:   %s 0x%llx %s 0x%llx %s 0x%llx %s 0x%llx\n", Names[i], (unsigned long long)gregs[i],
                   Names[i + 1], (unsigned long long)gregs[i + 1], Names[i + 2], (unsigned long long)gregs[i + 2], Names[i + 3],
                   (unsigned long long)gregs[i + 3]);
      write(2, buf, n);
    }
  }

  FEXCore::SignalDelegator* Delegator {};
};

FexCpu TheFexCpu;

} // namespace

void InitFexCpu(FEXCore::SignalDelegator* delegator) {
  GDT = new FEXCore::Core::CPUState::gdt_segment[32]();
  auto& CS = GDT[5];
  FEXCore::Core::CPUState::SetGDTBase(&CS, 0);
  FEXCore::Core::CPUState::SetGDTLimit(&CS, 0xF'FFFFU);
  CS.L = 1;
  CS.D = 0;
  CS.P = 1;
  CS.S = 1;
  CS.DPL = 3;
  TheFexCpu.Delegator = delegator;
  SetGuestCpu(&TheFexCpu);
}

void NoteGuestCall(FEXCore::Core::CpuStateFrame* Frame, uint64_t rip) {
  if (auto* t = static_cast<GuestThread*>(Frame->Thread->FrontendPtr)) {
    Fex(t)->LastCallRip = rip;
  }
}

void BuildSignalFrame(GuestThread* t, int sig, const siginfo_t& info, const GuestSigAction& action, uint32_t previousMask) {
  auto* Thread = Fex(t)->Thread;
  auto& S = Thread->CurrentFrame->State;
  const uint32_t eflags = CTX->ReconstructCompactedEFLAGS(Thread, false, nullptr, 0);

  bool wasOnAltStack;
  uint64_t sp = SignalStackTop(t, action, S.gregs[REG_RSP], &wasOnAltStack);
  const bool onAlt = sp != 0;
  if (!sp) {
    sp = S.gregs[REG_RSP];
  }
  sp -= RedZone;
  sp -= sizeof(GuestUcontext);
  const uint64_t uctxAddr = sp;
  sp -= sizeof(siginfo_t);
  const uint64_t infoAddr = sp;
  sp -= sizeof(X86Mcontext64);
  const uint64_t mctxAddr = sp;
  // 16 byte aligned, less the return address slot, as at any function entry
  const uint64_t fp = (sp & ~15ULL) - 8;

  X86Mcontext64 mc {};
  const bool fault = sig == SIGSEGV || sig == SIGBUS;
  mc.Es.TrapNo = sig == SIGSEGV ? 14 : sig == SIGBUS ? 17 : sig == SIGFPE ? 0 : sig == SIGILL ? 6 : sig == SIGTRAP ? 3 : 0;
  mc.Es.FaultVaddr = fault ? reinterpret_cast<uint64_t>(info.si_addr) : 0;
  auto& ss = mc.Ss;
  ss.Rax = S.gregs[REG_RAX];
  ss.Rbx = S.gregs[REG_RBX];
  ss.Rcx = S.gregs[REG_RCX];
  ss.Rdx = S.gregs[REG_RDX];
  ss.Rdi = S.gregs[REG_RDI];
  ss.Rsi = S.gregs[REG_RSI];
  ss.Rbp = S.gregs[REG_RBP];
  ss.Rsp = S.gregs[REG_RSP];
  ss.R8 = S.gregs[REG_R8];
  ss.R9 = S.gregs[REG_R9];
  ss.R10 = S.gregs[REG_R10];
  ss.R11 = S.gregs[REG_R11];
  ss.R12 = S.gregs[REG_R12];
  ss.R13 = S.gregs[REG_R13];
  ss.R14 = S.gregs[REG_R14];
  ss.R15 = S.gregs[REG_R15];
  ss.Rip = S.rip;
  ss.Rflags = eflags;
  ss.Cs = 0x2b;
  auto& fs = mc.Fs;
  fs.Fcw = S.FCW;
  fs.Fsw = ReadFsw(S);
  fs.Ftw = S.AbridgedFTW;
  fs.Mxcsr = S.mxcsr;
  fs.MxcsrMask = 0xFFFF;
  // the stack registers in ST order, relative to the top of the x87 stack
  const uint8_t top = S.flags[X87FLAG_TOP_LOC];
  for (int i = 0; i < 8; i++) {
    memcpy(fs.Stmm[i], &S.mm[(i + top) % 8], 16);
  }
  CTX->ReconstructXMMRegisters(Thread, reinterpret_cast<__uint128_t*>(fs.Xmm), nullptr);
  memcpy(reinterpret_cast<void*>(mctxAddr), &mc, sizeof(mc));

  siginfo_t si = info;
  si.si_signo = sig;
  if (!fault) {
    // sendsig reports the interrupted pc unless a fault has an address of its own
    si.si_addr = reinterpret_cast<void*>(S.rip);
  }
  memcpy(reinterpret_cast<void*>(infoAddr), &si, sizeof(si));

  GuestUcontext uc {};
  uc.OnStack = wasOnAltStack;
  uc.SigMask = previousMask;
  uc.StackSp = fp;
  uc.StackSize = onAlt ? t->AltSize : 0;
  uc.StackFlags = wasOnAltStack ? SS_ONSTACK : 0;
  uc.McSize = sizeof(X86Mcontext64);
  uc.Mcontext = mctxAddr;
  memcpy(reinterpret_cast<void*>(uctxAddr), &uc, sizeof(uc));

  S.gregs[REG_RDI] = action.Handler;
  S.gregs[REG_RSI] = (action.Flags & SA_SIGINFO) ? UC_FLAVOR : UC_TRAD;
  S.gregs[REG_RDX] = (uint64_t)sig;
  S.gregs[REG_RCX] = infoAddr;
  S.gregs[REG_R8] = uctxAddr;
  // sigreturn's token: the runtime does not check it
  S.gregs[REG_R9] = 0;
  S.gregs[REG_RSP] = fp;
  S.rip = action.Tramp;
  CTX->SetFlagsFromCompactedEFLAGS(Thread, eflags & ~(EFLAGS_DF | EFLAGS_TF));
  Log("signal %d to the guest handler 0x%llx at rip 0x%llx", sig, (unsigned long long)action.Handler, (unsigned long long)ss.Rip);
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
  auto* Thread = Fex(t)->Thread;
  auto& S = Thread->CurrentFrame->State;
  GuestUcontext uc;
  memcpy(&uc, reinterpret_cast<const void*>(uctxAddr), sizeof(uc));
  X86Mcontext64 mc;
  memcpy(&mc, reinterpret_cast<const void*>(uc.Mcontext), sizeof(mc));

  const auto& ss = mc.Ss;
  S.gregs[REG_RAX] = ss.Rax;
  S.gregs[REG_RBX] = ss.Rbx;
  S.gregs[REG_RCX] = ss.Rcx;
  S.gregs[REG_RDX] = ss.Rdx;
  S.gregs[REG_RDI] = ss.Rdi;
  S.gregs[REG_RSI] = ss.Rsi;
  S.gregs[REG_RBP] = ss.Rbp;
  S.gregs[REG_RSP] = ss.Rsp;
  S.gregs[REG_R8] = ss.R8;
  S.gregs[REG_R9] = ss.R9;
  S.gregs[REG_R10] = ss.R10;
  S.gregs[REG_R11] = ss.R11;
  S.gregs[REG_R12] = ss.R12;
  S.gregs[REG_R13] = ss.R13;
  S.gregs[REG_R14] = ss.R14;
  S.gregs[REG_R15] = ss.R15;
  S.rip = ss.Rip;
  uint32_t eflags = CTX->ReconstructCompactedEFLAGS(Thread, false, nullptr, 0);
  eflags = (eflags & ~EFLAGS_USER) | ((uint32_t)ss.Rflags & EFLAGS_USER);
  CTX->SetFlagsFromCompactedEFLAGS(Thread, eflags);

  const auto& fs = mc.Fs;
  S.FCW = fs.Fcw;
  WriteFsw(S, fs.Fsw);
  S.AbridgedFTW = fs.Ftw;
  S.mxcsr = fs.Mxcsr & 0xFFFF;
  const uint8_t top = S.flags[X87FLAG_TOP_LOC];
  for (int i = 0; i < 8; i++) {
    memcpy(&S.mm[(i + top) % 8], fs.Stmm[i], 16);
  }
  CTX->SetXMMRegistersFromState(Thread, reinterpret_cast<const __uint128_t*>(fs.Xmm), nullptr);

  SigreturnFinish(t, uc.SigMask, uc.OnStack & 1);
}

} // namespace pdpolyglot
