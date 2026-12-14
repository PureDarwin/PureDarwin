// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// The Linux system calls FEXCore makes itself, on Darwin primitives.

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>

// libsystem_kernel's address wait/wake, what libpthread and os_unfair_lock use
extern int __ulock_wait(uint32_t operation, void* addr, uint64_t value, uint32_t timeout_us);
extern int __ulock_wake(uint32_t operation, void* addr, uint64_t wake_value);
#define UL_COMPARE_AND_WAIT 1
#define ULF_WAKE_ALL 0x00000100

#define LINUX_FUTEX_WAIT 0
#define LINUX_FUTEX_WAKE 1
#define LINUX_FUTEX_WAIT_BITSET 9
#define LINUX_FUTEX_WAKE_BITSET 10

static long futex(uint32_t* addr, int op, uint32_t val, const struct timespec* timeout) {
  switch (op & 0x7f) {
  case LINUX_FUTEX_WAIT:
  case LINUX_FUTEX_WAIT_BITSET: {
    uint32_t us = 0;
    if (timeout) {
      uint64_t t = (uint64_t)timeout->tv_sec * 1000000ULL + (uint64_t)timeout->tv_nsec / 1000;
      us = t == 0 ? 1 : (t > UINT32_MAX ? UINT32_MAX : (uint32_t)t);
    }
    int r = __ulock_wait(UL_COMPARE_AND_WAIT, addr, val, us);
    if (r < 0) {
      // errno is already set: ETIMEDOUT, EINTR or EFAULT
      return -1;
    }
    return 0;
  }
  case LINUX_FUTEX_WAKE:
  case LINUX_FUTEX_WAKE_BITSET: {
    // Bitset wakes can't pick waiters by class here: wake everyone, waiters recheck
    uint32_t flags = (val == 1 && (op & 0x7f) == LINUX_FUTEX_WAKE) ? 0 : ULF_WAKE_ALL;
    int r = __ulock_wake(UL_COMPARE_AND_WAIT | flags, addr, 0);
    if (r < 0 && errno == ENOENT) {
      return 0;
    }
    return r < 0 ? -1 : 1;
  }
  default: errno = ENOSYS; return -1;
  }
}

long pd_linux_syscall(long number, ...) {
  va_list ap;
  va_start(ap, number);
  long result;
  switch (number) {
  case SYS_futex: {
    uint32_t* addr = va_arg(ap, uint32_t*);
    int op = va_arg(ap, int);
    uint32_t val = va_arg(ap, uint32_t);
    const struct timespec* timeout = va_arg(ap, const struct timespec*);
    result = futex(addr, op, val, timeout);
    break;
  }
  case SYS_gettid: {
    uint64_t tid = 0;
    pthread_threadid_np(NULL, &tid);
    result = (long)tid;
    break;
  }
  case SYS_getcpu: {
    unsigned* cpu = va_arg(ap, unsigned*);
    unsigned* node = va_arg(ap, unsigned*);
    if (cpu) {
      *cpu = 0;
    }
    if (node) {
      *node = 0;
    }
    result = 0;
    break;
  }
  case SYS_rt_sigprocmask: {
    // Linux masks are 64 bits wide; Darwin's sigset_t holds signals 1-32
    int how = va_arg(ap, int);
    const uint64_t* set = va_arg(ap, const uint64_t*);
    uint64_t* oldset = va_arg(ap, uint64_t*);
    sigset_t ns, os;
    if (set) {
      ns = (sigset_t)(uint32_t)*set;
    }
    int linuxHow = how;
    int darwinHow = linuxHow == 0 ? SIG_BLOCK : linuxHow == 1 ? SIG_UNBLOCK : SIG_SETMASK;
    int r = pthread_sigmask(darwinHow, set ? &ns : NULL, &os);
    if (r != 0) {
      errno = r;
      result = -1;
      break;
    }
    if (oldset) {
      *oldset = (uint32_t)os;
    }
    result = 0;
    break;
  }
  default:
    errno = ENOSYS;
    result = -1;
    break;
  }
  va_end(ap);
  return result;
}
