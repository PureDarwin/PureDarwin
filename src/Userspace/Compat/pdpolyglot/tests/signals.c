// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot test: signals. Prints the same lines natively and translated.
#include <pthread.h>
#include <setjmp.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <unistd.h>

static volatile sig_atomic_t usr1, usr2, alarms, segvs, pipe_alarms;
static volatile int last_code;
static volatile uintptr_t last_addr;
static volatile uintptr_t handler_sp;
static sigjmp_buf jump;

static void on_usr1(int sig, siginfo_t* info, void* uc) {
  usr1++;
  last_code = info->si_signo;
}

static void on_usr2(int sig) {
  usr2++;
}

static void on_alarm(int sig) {
  alarms++;
}

static void on_segv(int sig, siginfo_t* info, void* uc) {
  segvs++;
  last_addr = (uintptr_t)info->si_addr;
  int here;
  handler_sp = (uintptr_t)&here;
  siglongjmp(jump, 1);
}

static int pipe_fds[2];
static void on_pipe_alarm(int sig) {
  pipe_alarms++;
  write(pipe_fds[1], "x", 1);
}

static void* thread_target(void* arg) {
  sigset_t set;
  sigemptyset(&set);
  sigaddset(&set, SIGUSR2);
  int sig = 0;
  sigwait(&set, &sig);
  return (void*)(long)sig;
}

int main(void) {
  // a SA_SIGINFO handler, raised synchronously
  struct sigaction sa;
  memset(&sa, 0, sizeof(sa));
  sa.sa_sigaction = on_usr1;
  sa.sa_flags = SA_SIGINFO;
  sigaction(SIGUSR1, &sa, NULL);
  raise(SIGUSR1);
  printf("SIGUSR1 handled %d time, si_signo %d\n", (int)usr1, last_code);

  // signal() and kill() to ourselves
  signal(SIGUSR2, on_usr2);
  kill(getpid(), SIGUSR2);
  printf("SIGUSR2 handled %d time\n", (int)usr2);

  // blocked, pending, then delivered on unblock
  sigset_t block, pend;
  sigemptyset(&block);
  sigaddset(&block, SIGUSR1);
  sigprocmask(SIG_BLOCK, &block, NULL);
  raise(SIGUSR1);
  sigpending(&pend);
  int was_pending = sigismember(&pend, SIGUSR1);
  int before = usr1;
  sigprocmask(SIG_UNBLOCK, &block, NULL);
  printf("blocked SIGUSR1 pending %d, handled on unblock %s\n", was_pending, usr1 == before + 1 ? "yes" : "no");

  // SIGALRM while sleeping in pause()
  signal(SIGALRM, on_alarm);
  alarm(1);
  pause();
  printf("SIGALRM woke pause, alarms %d\n", (int)alarms);

  // SIGALRM while spinning in translated code
  struct itimerval it;
  memset(&it, 0, sizeof(it));
  it.it_value.tv_usec = 100000;
  setitimer(ITIMER_REAL, &it, NULL);
  while (alarms < 2) {
  }
  printf("SIGALRM interrupted a busy loop, alarms %d\n", (int)alarms);

  // SA_RESTART: a read on a pipe is interrupted and restarted, and sees the handler's byte
  pipe(pipe_fds);
  memset(&sa, 0, sizeof(sa));
  sa.sa_handler = on_pipe_alarm;
  sa.sa_flags = SA_RESTART;
  sigaction(SIGALRM, &sa, NULL);
  it.it_value.tv_usec = 200000;
  setitimer(ITIMER_REAL, &it, NULL);
  char c = 0;
  ssize_t n = read(pipe_fds[0], &c, 1);
  printf("read restarted after SIGALRM: %zd byte '%c', handler ran %d time\n", n, c, (int)pipe_alarms);

  // a caught SIGSEGV, left with siglongjmp
  memset(&sa, 0, sizeof(sa));
  sa.sa_sigaction = on_segv;
  sa.sa_flags = SA_SIGINFO;
  sigaction(SIGSEGV, &sa, NULL);
  sigaction(SIGBUS, &sa, NULL);
  if (sigsetjmp(jump, 1) == 0) {
    *(volatile int*)16 = 1;
    printf("no fault?\n");
  }
  printf("SIGSEGV caught %d time at address %#lx\n", (int)segvs, (unsigned long)last_addr);

  // again on an alternate stack, the handler runs on it
  static char altstack[65536];
  stack_t ss;
  ss.ss_sp = altstack;
  ss.ss_size = sizeof(altstack);
  ss.ss_flags = 0;
  sigaltstack(&ss, NULL);
  sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
  sigaction(SIGSEGV, &sa, NULL);
  if (sigsetjmp(jump, 1) == 0) {
    *(volatile int*)32 = 1;
  }
  int on_alt = handler_sp >= (uintptr_t)altstack && handler_sp < (uintptr_t)altstack + sizeof(altstack);
  printf("SIGSEGV caught %d times at address %#lx, on the alternate stack %s\n", (int)segvs, (unsigned long)last_addr, on_alt ? "yes" : "no");

  // pthread_kill to a thread waiting in sigwait
  sigprocmask(SIG_BLOCK, &(sigset_t){1u << (SIGUSR2 - 1)}, NULL);
  pthread_t t;
  pthread_create(&t, NULL, thread_target, NULL);
  usleep(100000);
  pthread_kill(t, SIGUSR2);
  void* r;
  pthread_join(t, &r);
  printf("sigwait in a thread got signal %ld\n", (long)r);
  return 0;
}
