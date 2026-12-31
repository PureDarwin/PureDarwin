// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot test: how programs end, and fork beside busy threads. Prints the same lines
// natively and translated.
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static void null_write(void) {
  *(volatile int*)8 = 1;
}

static void protected_write(void) {
  char* p = mmap(NULL, 65536, PROT_READ, MAP_PRIVATE | MAP_ANON, -1, 0);
  *(volatile char*)p = 1;
}

static void null_call(void) {
  void (*volatile f)(void) = NULL;
  f();
}

static void trap(void) {
  __builtin_trap();
}

static void quit(void) {
  exit(42);
}

static void* crash_thread(void* arg) {
  null_write();
  return NULL;
}

static void crash_in_thread(void) {
  pthread_t t;
  pthread_create(&t, NULL, crash_thread, NULL);
  pthread_join(t, NULL);
}

static void run(const char* name, void (*fn)(void)) {
  fflush(stdout);
  pid_t pid = fork();
  if (pid == 0) {
    fn();
    _exit(0);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  if (WIFEXITED(status)) {
    printf("%s: exit %d\n", name, WEXITSTATUS(status));
    return;
  }
  int sig = WTERMSIG(status);
  // the two CPUs raise different signals for a trap instruction and for page zero
  const char* what = sig == SIGILL || sig == SIGTRAP ? "a trap" : sig == SIGSEGV || sig == SIGBUS ? "a memory fault" : strsignal(sig);
  printf("%s: ended by %s\n", name, what);
}

static _Atomic int stop;
static _Atomic long allocations;

static void* allocate(void* arg) {
  while (!stop) {
    free(malloc(100 + allocations % 5000));
    allocations++;
  }
  return NULL;
}

int main(void) {
  run("null write", null_write);
  run("read-only write", protected_write);
  run("null call", null_call);
  run("trap", trap);
  run("abort", abort);
  run("exit", quit);
  run("fault in a thread", crash_in_thread);

  // children of a process whose other threads hold and release locks all the time
  pthread_t t[3];
  for (int i = 0; i < 3; i++) {
    pthread_create(&t[i], NULL, allocate, NULL);
  }
  int good = 0;
  for (int i = 0; i < 20; i++) {
    pid_t pid = fork();
    if (pid == 0) {
      char* p = malloc(1000);
      strcpy(p, "child");
      _exit(strcmp(p, "child") == 0 && getppid() > 0 ? 7 : 1);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    good += WIFEXITED(status) && WEXITSTATUS(status) == 7;
  }
  stop = 1;
  for (int i = 0; i < 3; i++) {
    pthread_join(t[i], NULL);
  }
  printf("forks beside busy threads: %d of 20 fine\n", good);
  return 0;
}
