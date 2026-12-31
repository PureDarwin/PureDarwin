// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot test: workqueue threads the kernel retires while they are idle, then new ones.
// The new ones go on libpthread's list behind the ones that left it. Prints the same lines natively and translated.
#include <dispatch/dispatch.h>
#include <mach/mach.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static _Atomic int destroyed;

static void count_destroyed(void *value) {
  free(value);
  atomic_fetch_add(&destroyed, 1);
}

static int threads(void) {
  thread_act_array_t list;
  mach_msg_type_number_t count = 0;
  if (task_threads(mach_task_self(), &list, &count) != KERN_SUCCESS) {
    return -1;
  }
  for (mach_msg_type_number_t i = 0; i < count; i++) {
    mach_port_deallocate(mach_task_self(), list[i]);
  }
  vm_deallocate(mach_task_self(), (vm_address_t)list, count * sizeof(*list));
  return (int)count;
}

int main(void) {
  static pthread_key_t key;
  pthread_key_create(&key, count_destroyed);
  for (int round = 1; round <= 3; round++) {
    __block _Atomic int ran = 0;
    dispatch_group_t group = dispatch_group_create();
    for (int i = 0; i < 24; i++) {
      dispatch_group_async(group, dispatch_get_global_queue(QOS_CLASS_DEFAULT, 2), ^{
        if (pthread_getspecific(key) == NULL) {
          pthread_setspecific(key, malloc(16));
        }
        usleep(100000);
        atomic_fetch_add(&ran, 1);
      });
    }
    dispatch_group_wait(group, DISPATCH_TIME_FOREVER);
    int busy = threads(), idle = busy;
    for (int s = 0; s < 40 && idle >= busy; s++) {
      sleep(1);
      idle = threads();
    }
    printf("round %d: %d blocks, idle threads %s, their keys %s\n", round, (int)ran, idle < busy ? "left" : "stayed",
           atomic_exchange(&destroyed, 0) > 0 ? "destroyed" : "kept");
    fflush(stdout);
  }
  return 0;
}
