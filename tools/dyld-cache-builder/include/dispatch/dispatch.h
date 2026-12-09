// dispatch.h - the libdispatch calls the cache builder makes, over pthreads on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_DISPATCH_H
#define PD_HOST_DISPATCH_H
#include <stddef.h>
#include <stdint.h>
#include <Block.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct pd_dispatch_queue *dispatch_queue_t;
typedef struct pd_dispatch_queue *dispatch_object_t;
typedef struct pd_dispatch_source *dispatch_source_t;
typedef struct pd_dispatch_queue_attr *dispatch_queue_attr_t;
typedef const struct pd_dispatch_source_type *dispatch_source_type_t;
typedef long dispatch_once_t;
typedef struct pd_dispatch_semaphore *dispatch_semaphore_t;
typedef uint64_t dispatch_time_t;
typedef void (^dispatch_block_t)(void);
#define DISPATCH_QUEUE_SERIAL ((dispatch_queue_attr_t)0)
#define DISPATCH_QUEUE_CONCURRENT ((dispatch_queue_attr_t)1)
#define DISPATCH_APPLY_AUTO ((dispatch_queue_t)0)
#define DISPATCH_QUEUE_PRIORITY_DEFAULT 0
#define DISPATCH_QUEUE_PRIORITY_HIGH 2
#define DISPATCH_QUEUE_PRIORITY_LOW (-2)
#define DISPATCH_QUEUE_PRIORITY_BACKGROUND (-32768)
#define DISPATCH_TIME_NOW 0ull
#define DISPATCH_TIME_FOREVER (~0ull)
void dispatch_apply(size_t iterations, dispatch_queue_t queue, void (^block)(size_t));
void dispatch_apply_f(size_t iterations, dispatch_queue_t queue, void *context, void (*work)(void *, size_t));
dispatch_semaphore_t dispatch_semaphore_create(long value);
long dispatch_semaphore_wait(dispatch_semaphore_t sema, dispatch_time_t timeout);
long dispatch_semaphore_signal(dispatch_semaphore_t sema);
void dispatch_once(dispatch_once_t *predicate, dispatch_block_t block);
dispatch_queue_t dispatch_queue_create(const char *label, dispatch_queue_attr_t attr);
dispatch_queue_t dispatch_get_global_queue(long priority, unsigned long flags);
dispatch_queue_t dispatch_get_current_queue(void);
void dispatch_sync(dispatch_queue_t queue, dispatch_block_t block);
void dispatch_async_and_wait(dispatch_queue_t queue, dispatch_block_t block);
void dispatch_async(dispatch_queue_t queue, dispatch_block_t block);
void dispatch_retain(void *object);
void dispatch_release(void *object);
void dispatch_activate(void *object);
dispatch_source_t dispatch_source_create(dispatch_source_type_t type, uintptr_t handle, unsigned long mask, dispatch_queue_t queue);
void dispatch_source_set_event_handler(dispatch_source_t source, dispatch_block_t handler);
void dispatch_source_set_cancel_handler(dispatch_source_t source, dispatch_block_t handler);
void dispatch_source_cancel(dispatch_source_t source);
#define DISPATCH_SOURCE_TYPE_READ ((dispatch_source_type_t)1)
#define DISPATCH_SOURCE_TYPE_SIGNAL ((dispatch_source_type_t)2)
#ifdef __cplusplus
}
#endif
#endif
