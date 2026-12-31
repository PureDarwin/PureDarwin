// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot test: libdispatch on the workqueue. Prints the same lines natively and translated.
#include <dispatch/dispatch.h>
#include <mach/mach_time.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>

static uint64_t now_ms(void) {
  mach_timebase_info_data_t tb;
  mach_timebase_info(&tb);
  return mach_absolute_time() * tb.numer / tb.denom / 1000000;
}

int main(void) {
  dispatch_queue_t global = dispatch_get_global_queue(QOS_CLASS_DEFAULT, 0);

  // dispatch_async onto the global queue, waited for with a group
  __block _Atomic int ran = 0;
  dispatch_group_t group = dispatch_group_create();
  for (int i = 0; i < 64; i++) {
    dispatch_group_async(group, global, ^{
      atomic_fetch_add(&ran, 1);
    });
  }
  long waited = dispatch_group_wait(group, dispatch_time(DISPATCH_TIME_NOW, 10 * NSEC_PER_SEC));
  printf("group: %d of 64 blocks ran, wait %s\n", (int)ran, waited == 0 ? "ok" : "timed out");

  // dispatch_group_notify on a serial queue
  dispatch_queue_t serial = dispatch_queue_create("org.puredarwin.pdpolyglot.serial", DISPATCH_QUEUE_SERIAL);
  dispatch_semaphore_t done = dispatch_semaphore_create(0);
  static int order[16];
  __block int next = 0;
  for (int i = 0; i < 16; i++) {
    dispatch_async(serial, ^{
      order[next++] = i;
    });
  }
  dispatch_group_notify(group, serial, ^{
    dispatch_semaphore_signal(done);
  });
  dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
  int inOrder = 1;
  for (int i = 0; i < 16; i++) {
    inOrder &= order[i] == i;
  }
  printf("serial queue: %d blocks %s\n", next, inOrder ? "in order" : "out of order");

  // dispatch_apply across the pool
  __block _Atomic long sum = 0;
  dispatch_apply(1000, global, ^(size_t i) {
    atomic_fetch_add(&sum, (long)i);
  });
  printf("dispatch_apply sum %ld\n", (long)sum);

  // dispatch_after
  uint64_t t0 = now_ms();
  __block uint64_t fired = 0;
  dispatch_after(dispatch_time(DISPATCH_TIME_NOW, 200 * NSEC_PER_MSEC), global, ^{
    fired = now_ms();
    dispatch_semaphore_signal(done);
  });
  dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
  uint64_t after = fired - t0;
  printf("dispatch_after 200ms fired %s\n", after >= 190 && after < 5000 ? "on time" : "off time");

  // a timer source, delivered through kevent
  __block int ticks = 0;
  dispatch_source_t timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, serial);
  dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, 50 * NSEC_PER_MSEC), 50 * NSEC_PER_MSEC, 0);
  dispatch_source_set_event_handler(timer, ^{
    if (++ticks == 3) {
      dispatch_source_cancel(timer);
      dispatch_semaphore_signal(done);
    }
  });
  dispatch_resume(timer);
  dispatch_semaphore_wait(done, DISPATCH_TIME_FOREVER);
  printf("timer source ticked %d times\n", ticks);

  // the main queue, run by dispatch_main, which ends the main thread
  dispatch_async(dispatch_get_main_queue(), ^{
    printf("main queue ran, exiting\n");
    exit(0);
  });
  dispatch_main();
}
