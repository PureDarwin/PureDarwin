// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot: Darwin BSD and Mach calls from the guest to the host kernel.
//
// Both ABIs number the calls the same way and lay out their structures the same
// way, they only differ in registers:
// x86_64: syscall with RAX = class << 24 | number, arguments in RDI RSI RDX R10
// R8 R9 and then the stack above the return address. BSD calls report failure
// with CF set and the errno in RAX, a second value comes back in RDX.
// arm64: svc #0x80 with x16 = number (negative for Mach traps), arguments in
// x0-x7, failure is the C flag with the errno in x0, a second value in x1.
// The frontends move registers, this file decides what the guest sees.

#include "Common.h"
#include "Threads.h"

#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/sysctl.h>
#include <unistd.h>

namespace pdpolyglot {
namespace {

// BSD numbers, bsd/kern/syscalls.master
enum : uint32_t {
  SYS_exit_ = 1,
  SYS_fork_ = 2,
  SYS_open_ = 5,
  SYS_access_ = 33,
  SYS_sigaction_ = 46,
  SYS_sigaltstack_ = 53,
  SYS_readlink_ = 58,
  SYS_vfork_ = 66,
  SYS_mprotect_ = 74,
  SYS_statfs_ = 157,
  SYS_stat_ = 188,
  SYS_lstat_ = 190,
  SYS_pathconf_ = 191,
  SYS_sigprocmask_ = 48,
  SYS_gettimeofday_ = 116,
  SYS_sigsuspend_ = 111,
  SYS___pthread_sigmask_ = 329,
  SYS_sigsuspend_nocancel_ = 410,
  SYS_mmap_ = 197,
  SYS_kevent64_ = 369,
  SYS_kevent_qos_ = 374,
  SYS_kevent_id_ = 375,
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
  SYS_bsdthread_create_ = 360,
  SYS_bsdthread_terminate_ = 361,
  SYS_bsdthread_register_ = 366,
  SYS_workq_open_ = 367,
  SYS_workq_kernreturn_ = 368,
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
constexpr uint32_t MACH_mach_wait_until = 90;
constexpr uint32_t MACH_mk_timer_arm = 93;
constexpr uint32_t MACH_mk_timer_cancel = 94;
constexpr uint32_t MACH_mk_timer_arm_leeway = 95;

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

// The machine identity the guest expects. Returns -1 when the host answers.
int GuestSysctlByName(const char* name, void* old, size_t* oldlenp) {
  if (strcmp(name, "hw.machine") == 0) {
    return SysctlOut(old, oldlenp, Guest->Machine, strlen(Guest->Machine) + 1);
  }
  if (strcmp(name, "hw.cputype") == 0) {
    return SysctlOut(old, oldlenp, &Guest->CpuType, sizeof(Guest->CpuType));
  }
  if (strcmp(name, "hw.cpusubtype") == 0) {
    return SysctlOut(old, oldlenp, &Guest->CpuSubtype, sizeof(Guest->CpuSubtype));
  }
  if (Guest->Feature && strncmp(name, "hw.optional.", 12) == 0 && strcmp(name + 12, Guest->Feature) == 0) {
    const int one = 1;
    return SysctlOut(old, oldlenp, &one, sizeof(one));
  }
  return -1;
}

CallResult Ok(uint64_t v0, uint64_t v1 = 0) {
  return {v0, v1, false};
}

CallResult Err(int e) {
  return {(uint64_t)e, 0, true};
}

} // namespace

thread_local bool RewriteGuestPaths = true;

bool Restartable(uint32_t number) {
  switch (number) {
  case 3:   // read
  case 4:   // write
  case 5:   // open
  case 7:   // wait4
  case 27:  // recvmsg
  case 28:  // sendmsg
  case 29:  // recvfrom
  case 30:  // accept
  case 54:  // ioctl
  case 92:  // fcntl
  case 120: // readv
  case 121: // writev
  case 131: // flock
  case 133: // sendto
  case 153: // pread
  case 154: // pwrite
  case 396: // read_nocancel
  case 397: // write_nocancel
  case 398: // open_nocancel
  case 400: // wait4_nocancel
  case 401: // recvmsg_nocancel
  case 402: // sendmsg_nocancel
  case 403: // recvfrom_nocancel
  case 404: // accept_nocancel
  case 406: // fcntl_nocancel
  case 411: // readv_nocancel
  case 412: // writev_nocancel
  case 413: // sendto_nocancel
  case 414: // pread_nocancel
  case 415: // pwrite_nocancel
  case 463: // openat
  case 464: // openat_nocancel
    return true;
  default: return false;
  }
}

CallResult ForwardBSD(uint32_t number, uint64_t* args) {
  char pathBuf[1024];
  int pathArg = PathArgument(number);
  if (pathArg >= 0 && RewriteGuestPaths) {
    args[pathArg] = reinterpret_cast<uint64_t>(MapGuestPath(reinterpret_cast<const char*>(args[pathArg]), pathBuf, sizeof(pathBuf)));
  }

  // A frontend with a GuestCpu runs guest threads and delivers signals, see Threads.h
  if (Cpu()) {
    switch (number) {
    case SYS_sigaction_: return GuestSigaction(args);
    case SYS_sigaltstack_: return GuestSigaltstack(args);
    case SYS_sigprocmask_:
    case SYS___pthread_sigmask_: return GuestSigprocmask(number, args);
    case SYS_sigsuspend_:
    case SYS_sigsuspend_nocancel_:
      // the mask goes by value, the host keeps taking its faults while it waits
      args[0] = HostSignalMask((uint32_t)args[0]);
      break;
    case SYS_bsdthread_register_: return BsdthreadRegister(args);
    case SYS_bsdthread_create_: return BsdthreadCreate(args);
    case SYS_bsdthread_terminate_: return BsdthreadTerminate(args);
    case SYS_workq_open_: return WorkqOpen(args);
    case SYS_workq_kernreturn_: return WorkqKernreturn(args);
    case SYS_kevent64_:
    case SYS_kevent_qos_:
    case SYS_kevent_id_:
      // timers in mach units, which differ between guest and host
      args[1] = GuestKeventChanges(number, args[1], args[2]);
      break;
    case SYS_gettimeofday_: {
      // mach_get_times asks for mach_absolute_time too, which comes back in host units
      CallResult r = HostBSD(number, args);
      if (!r.Error && args[2]) {
        auto* mach = reinterpret_cast<uint64_t*>(args[2]);
        *mach = HostDeadlineToGuest(*mach);
      }
      return r;
    }
    case SYS_fork_:
    case SYS_vfork_: {
      // libc's fork, so that locks of the runtime another thread holds are free in the child
      const pid_t pid = fork();
      CallResult r = pid < 0 ? Err(errno) : pid == 0 ? Ok((uint64_t)getppid(), 1) : Ok((uint64_t)pid);
      if (pid == 0) {
        // the child: only this thread came along
        ThreadsAfterForkChild();
        SignalsAfterForkChild();
      }
      return r;
    }
    default: break;
    }
  }

  switch (number) {
  case SYS_vfork_:
    // A vfork child borrows the parent's memory, and with it the translator's
    // state: a real fork keeps the parent intact. Both return 1 in the second
    // value for the child.
    number = SYS_fork_;
    break;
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
    return Ok(0);
  }
  case SYS_bsdthread_register_:
    // The runtime's own libpthread owns the registration, guest threads come
    // in a later phase. No optional features.
    return Ok(0);
  case SYS_shared_region_check_np_:
    // No guest shared cache: dyld loads every image from disk
    return Err(EINVAL);
  case SYS_mmap_:
  case SYS_mprotect_: {
    // Guest code is read by the translator, never run: drop execute where W^X would refuse it
    int prot = (int)args[2];
    if ((prot & PROT_WRITE) && (prot & PROT_EXEC)) {
      args[2] = prot & ~PROT_EXEC;
    }
    break;
  }
  case SYS_sysctl_: {
    auto* name = reinterpret_cast<const int*>(args[0]);
    uint32_t namelen = (uint32_t)args[1];
    if (name && namelen == 2 && name[0] == CTL_HW && name[1] == HW_MACHINE && args[4] == 0) {
      int err = SysctlOut(reinterpret_cast<void*>(args[2]), reinterpret_cast<size_t*>(args[3]), Guest->Machine, strlen(Guest->Machine) + 1);
      return err ? Err(err) : Ok(0);
    }
    break;
  }
  case SYS_sysctlbyname_: {
    // sysctlbyname(name, namelen, old, oldlenp, new, newlen)
    auto* name = reinterpret_cast<const char*>(args[0]);
    if (name && args[4] == 0) {
      int err = GuestSysctlByName(name, reinterpret_cast<void*>(args[2]), reinterpret_cast<size_t*>(args[3]));
      if (err >= 0) {
        return err ? Err(err) : Ok(0);
      }
    }
    break;
  }
  default: break;
  }

  CallResult r = HostBSD(number, args);
  if (r.Error && Verbose) {
    Log("bsd %u -> errno %llu", number, (unsigned long long)r.Value0);
  }
  if (Verbose && (number == SYS_kevent64_ || number == SYS_kevent_qos_ || number == SYS_kevent_id_)) {
    // kevent64, kevent_qos, kevent_id: how dispatch talks to the kernel's event queues
    Log("kevent call %u fd/id 0x%llx nchanges %llu nevents %llu flags 0x%llx -> %s %llu", number, (unsigned long long)args[0],
        (unsigned long long)args[2], (unsigned long long)args[4], (unsigned long long)args[number == SYS_kevent64_ ? 5 : 7],
        r.Error ? "errno" : "result", (unsigned long long)r.Value0);
  }
  if (Verbose && number == SYS_mmap_ && !r.Error && (int)args[4] >= 0 && (args[2] & PROT_EXEC)) {
    // where guest code lands, to put a faulting rip into a library
    char path[1024] = "?";
    fcntl((int)args[4], F_GETPATH, path);
    Log("mmap %s offset 0x%llx at 0x%llx size 0x%llx", path, (unsigned long long)args[5], (unsigned long long)r.Value0,
        (unsigned long long)args[1]);
  }
  return r;
}

uint64_t ForwardMach(uint32_t number, uint64_t* args) {
  if (number == MACH_mach_timebase_info) {
    // Guest mach_absolute_time counts nanoseconds in both directions: the x86_64
    // commpage the FEXCore frontend builds says so, and arm64 guests take the
    // host's own nanosecond clock through the trap
    auto* info = reinterpret_cast<uint32_t*>(args[0]);
    info[0] = 1;
    info[1] = 1;
    return 0;
  }
  if (Cpu()) {
    // deadlines in guest nanoseconds become host mach time, see Time.cpp
    switch (number) {
    case MACH_mach_wait_until: args[0] = GuestDeadlineToHost(args[0]); break;
    case MACH_mk_timer_arm: args[1] = GuestDeadlineToHost(args[1]); break;
    case MACH_mk_timer_arm_leeway:
      // mk_timer_arm_leeway(name, flags, expire_time, leeway)
      args[2] = GuestDeadlineToHost(args[2]);
      args[3] = GuestIntervalToHost(args[3]);
      break;
    case MACH_mk_timer_cancel: {
      uint64_t r = HostMach(number, args);
      if (r == KERN_SUCCESS && args[1]) {
        auto* when = reinterpret_cast<uint64_t*>(args[1]);
        *when = HostDeadlineToGuest(*when);
      }
      return r;
    }
    default: break;
    }
  }
  return HostMach(number, args);
}

#if defined(__arm64__)

namespace {
CallResult HostSvc(int64_t number, const uint64_t* a) {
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
} // namespace

CallResult HostBSD(uint32_t number, const uint64_t* args) {
  return HostSvc(number, args);
}

uint64_t HostMach(uint32_t number, const uint64_t* args) {
  return HostSvc(-(int64_t)number, args).Value0;
}

#elif defined(__x86_64__)

// pd_host_syscall(rax, args[8], out[2]) returns the carry flag. Arguments 7 and 8
// go on the stack above a return address slot, where the kernel's munger reads
// them for both BSD calls and Mach traps.
extern "C" uint64_t pd_host_syscall(uint64_t rax, const uint64_t* args, uint64_t* out);
__asm__(".text\n"
        ".private_extern _pd_host_syscall\n"
        ".p2align 4\n"
        "_pd_host_syscall:\n"
        "  pushq %rbp\n"
        "  movq %rsp, %rbp\n"
        "  pushq %rbx\n"
        "  pushq %r12\n"
        "  movq %rdx, %r12\n"
        "  movq %rsi, %rbx\n"
        "  movq %rdi, %rax\n"
        "  subq $32, %rsp\n"
        "  movq 48(%rbx), %rcx\n"
        "  movq %rcx, 8(%rsp)\n"
        "  movq 56(%rbx), %rcx\n"
        "  movq %rcx, 16(%rsp)\n"
        "  movq 0(%rbx), %rdi\n"
        "  movq 8(%rbx), %rsi\n"
        "  movq 16(%rbx), %rdx\n"
        "  movq 24(%rbx), %r10\n"
        "  movq 32(%rbx), %r8\n"
        "  movq 40(%rbx), %r9\n"
        "  syscall\n"
        "  setc %cl\n"
        "  movzbl %cl, %ecx\n"
        "  movq %rax, 0(%r12)\n"
        "  movq %rdx, 8(%r12)\n"
        "  movq %rcx, %rax\n"
        "  addq $32, %rsp\n"
        "  popq %r12\n"
        "  popq %rbx\n"
        "  popq %rbp\n"
        "  retq\n");

CallResult HostBSD(uint32_t number, const uint64_t* args) {
  uint64_t out[2];
  uint64_t carry = pd_host_syscall((2ULL << 24) | number, args, out);
  return {out[0], out[1], carry != 0};
}

uint64_t HostMach(uint32_t number, const uint64_t* args) {
  uint64_t out[2];
  pd_host_syscall((1ULL << 24) | number, args, out);
  return out[0];
}

#else
#error PDPolyglot hosts are arm64 and x86_64
#endif

} // namespace pdpolyglot
