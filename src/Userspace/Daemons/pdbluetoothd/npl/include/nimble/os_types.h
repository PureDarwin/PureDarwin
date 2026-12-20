// os_types.h - NimBLE porting layer types on Darwin: pthreads, one timer thread for every callout
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_NPL_OS_TYPES_H
#define PD_NPL_OS_TYPES_H

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

// ticks are milliseconds
typedef uint32_t ble_npl_time_t;
typedef int32_t ble_npl_stime_t;
typedef int ble_npl_stack_t;

struct ble_npl_eventq;

struct ble_npl_event {
	ble_npl_event_fn *ev_cb;
	void *ev_arg;
	struct ble_npl_event *ev_next;
	struct ble_npl_eventq *ev_queue;     // where it waits, NULL when it does not
};

struct ble_npl_eventq {
	struct ble_npl_event *head, *tail;
	pthread_mutex_t lock;
	pthread_cond_t cond;
};

struct ble_npl_callout {
	struct ble_npl_event c_ev;
	struct ble_npl_eventq *c_evq;
	ble_npl_time_t c_ticks;              // when it fires
	bool c_active;
	struct ble_npl_callout *c_next;
};

struct ble_npl_mutex {
	pthread_mutex_t lock;                // recursive
	pthread_t owner;
	unsigned depth;
};

struct ble_npl_sem {
	pthread_mutex_t lock;
	pthread_cond_t cond;
	uint16_t count;
};

#endif
