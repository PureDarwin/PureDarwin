// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PDPolyglot test: pthreads. Prints the same lines natively and translated.
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define THREADS 4
#define ROUNDS 20000

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static long locked_count;
static _Atomic long atomic_count;
static __thread long tls_value;
static uint64_t tids[THREADS];

static void* worker(void* arg) {
  long id = (long)arg;
  tls_value = id * 1000;
  pthread_threadid_np(NULL, &tids[id]);
  for (int i = 0; i < ROUNDS; i++) {
    pthread_mutex_lock(&lock);
    locked_count++;
    pthread_mutex_unlock(&lock);
    atomic_fetch_add(&atomic_count, 1);
  }
  // each thread sees its own copy
  return (void*)(tls_value + id);
}

// ping-pong through a condition variable
static pthread_mutex_t pp_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pp_cond = PTHREAD_COND_INITIALIZER;
static int turn, volleys;

static void* pong(void* arg) {
  for (int i = 0; i < 500; i++) {
    pthread_mutex_lock(&pp_lock);
    while (turn != 1) {
      pthread_cond_wait(&pp_cond, &pp_lock);
    }
    volleys++;
    turn = 0;
    pthread_cond_signal(&pp_cond);
    pthread_mutex_unlock(&pp_lock);
  }
  return NULL;
}

static pthread_once_t once = PTHREAD_ONCE_INIT;
static int once_runs;
static void once_fn(void) {
  once_runs++;
}

static pthread_key_t key;
static _Atomic int destructor_runs;
static void key_destructor(void* v) {
  atomic_fetch_add(&destructor_runs, 1);
}

static void* keyed(void* arg) {
  pthread_once(&once, once_fn);
  pthread_setspecific(key, arg);
  return pthread_getspecific(key);
}

static void* named(void* arg) {
  pthread_setname_np("pd-worker");
  char name[64] = "";
  pthread_getname_np(pthread_self(), name, sizeof(name));
  return strcmp(name, "pd-worker") == 0 ? (void*)1 : NULL;
}

int main(void) {
  pthread_t t[THREADS];
  for (long i = 0; i < THREADS; i++) {
    if (pthread_create(&t[i], NULL, worker, (void*)i) != 0) {
      printf("pthread_create failed\n");
      return 1;
    }
  }
  long sum = 0;
  for (int i = 0; i < THREADS; i++) {
    void* r;
    pthread_join(t[i], &r);
    sum += (long)r;
  }
  int distinct = 1;
  uint64_t self;
  pthread_threadid_np(NULL, &self);
  for (int i = 0; i < THREADS; i++) {
    for (int j = 0; j < THREADS; j++) {
      if ((i != j && tids[i] == tids[j]) || tids[i] == self || tids[i] == 0) {
        distinct = 0;
      }
    }
  }
  printf("mutex count %ld, atomic count %ld, expected %d\n", locked_count, (long)atomic_count, THREADS * ROUNDS);
  printf("thread-local results sum %ld, thread ids distinct %s\n", sum, distinct ? "yes" : "no");

  pthread_t p;
  pthread_create(&p, NULL, pong, NULL);
  for (int i = 0; i < 500; i++) {
    pthread_mutex_lock(&pp_lock);
    turn = 1;
    pthread_cond_signal(&pp_cond);
    while (turn != 0) {
      pthread_cond_wait(&pp_cond, &pp_lock);
    }
    pthread_mutex_unlock(&pp_lock);
  }
  pthread_join(p, NULL);
  printf("condition variable volleys %d\n", volleys);

  pthread_key_create(&key, key_destructor);
  pthread_t k[3];
  for (long i = 0; i < 3; i++) {
    pthread_create(&k[i], NULL, keyed, (void*)(i + 1));
  }
  long keysum = 0;
  for (int i = 0; i < 3; i++) {
    void* r;
    pthread_join(k[i], &r);
    keysum += (long)r;
  }
  printf("pthread_once ran %d time, keys sum %ld, destructors %d\n", once_runs, keysum, (int)destructor_runs);

  pthread_t n;
  void* ok;
  pthread_create(&n, NULL, named, NULL);
  pthread_join(n, &ok);
  printf("thread name %s\n", ok ? "set" : "lost");

  // detached threads that outlive their creator's interest
  for (int i = 0; i < 8; i++) {
    pthread_t d;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_create(&d, &a, keyed, (void*)1);
    pthread_attr_destroy(&a);
  }
  usleep(200000);
  printf("detached threads done, destructors %d\n", (int)destructor_runs);
  return 0;
}
