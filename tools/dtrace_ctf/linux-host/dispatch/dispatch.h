// dispatch.h - the dispatch semaphores the CTF tools' barrier uses, on POSIX semaphores
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#pragma once
#include <semaphore.h>
#include <stdlib.h>
typedef sem_t *dispatch_semaphore_t;
#define DISPATCH_TIME_FOREVER 0
static inline dispatch_semaphore_t dispatch_semaphore_create(long v) { sem_t *s = malloc(sizeof(*s)); sem_init(s, 0, v); return s; }
static inline long dispatch_semaphore_wait(dispatch_semaphore_t s, int t) { (void)t; return sem_wait(s); }
static inline long dispatch_semaphore_signal(dispatch_semaphore_t s) { return sem_post(s); }
