// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Probe for PDPolyglot, built for either guest: what the process sees about itself
#include <stdio.h>
#include <sys/sysctl.h>
#include <mach/mach_time.h>
#include <sys/time.h>
#include <unistd.h>

int main(void) {
  int translated = -1;
  size_t len = sizeof(translated);
  if (sysctlbyname("sysctl.proc_translated", &translated, &len, NULL, 0) != 0) {
    perror("sysctl.proc_translated");
  }
  char machine[64] = "";
  len = sizeof(machine);
  sysctlbyname("hw.machine", machine, &len, NULL, 0);
  struct timeval w0, w1;
  gettimeofday(&w0, NULL);
  uint64_t t0 = mach_absolute_time();
  usleep(100000);
  uint64_t t1 = mach_absolute_time();
  gettimeofday(&w1, NULL);
  long wall = (w1.tv_sec - w0.tv_sec) * 1000 + (w1.tv_usec - w0.tv_usec) / 1000;
#if defined(__x86_64__)
  const char* arch = "x86_64";
#elif defined(__arm64__)
  const char* arch = "arm64";
#else
  const char* arch = "other";
#endif
  printf("compiled for %s, hw.machine %s, sysctl.proc_translated %d, pid %d\n", arch, machine, translated, getpid());
  printf("usleep(100ms) took %llu ms of mach_absolute_time, %ld ms of gettimeofday\n", (unsigned long long)((t1 - t0) / 1000000), wall);
  return 0;
}
