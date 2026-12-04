// npl_darwin.c - the NimBLE porting layer (nimble/include/nimble/nimble_npl.h) on Darwin
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Event queues are a list under a mutex and a condition. Callouts sit in one list sorted by
// when they fire; a timer thread sleeps until the first and puts its event on its queue.
// Darwin has neither POSIX timers nor unnamed semaphores, so nothing here uses them.

#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "nimble/nimble_npl.h"
#include "nimble/nimble_npl_os_log.h"

int pd_npl_log_level = PD_NPL_LOG_INFO;
bool pd_npl_trace;

void
pd_npl_log_write(int level, const char *fmt, va_list args)
{
	// NimBLE's DEBUG dumps include raw ACL data, key material and passkey bits: never logged
	if (level == PD_NPL_LOG_DEBUG && (strcmp(fmt, "0x%02x ") == 0 ||
	    strstr(fmt, "passkey=") != NULL || strstr(fmt, "z=0x%02x") != NULL))
		return;
	if (!pd_npl_trace) {
		vfprintf(stderr, fmt, args);
		return;
	}

	char buf[1024];
	int n = vsnprintf(buf, sizeof(buf), fmt, args);
	if (n <= 0)
		return;
	if ((size_t)n >= sizeof(buf))
		buf[sizeof(buf) - 2] = '\n';
	static _Thread_local bool line_start = true;
	flockfile(stderr);
	for (const char *p = buf; *p != 0;) {
		if (line_start)
			fprintf(stderr, "nimble: %u ms ", ble_npl_time_get());
		const char *end = strchr(p, '\n');
		line_start = end != NULL;
		size_t len = line_start ? (size_t)(end - p) + 1 : strlen(p);
		fwrite(p, 1, len, stderr);
		p += len;
	}
	funlockfile(stderr);
}

static struct ble_npl_eventq dflt_evq;
static pthread_once_t dflt_once = PTHREAD_ONCE_INIT;

// ---- time: milliseconds since the first call ----

static uint64_t
mono_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000 + (uint64_t)ts.tv_nsec / 1000000;
}

static uint64_t time_base;

__attribute__((constructor)) static void
time_init(void)
{
	time_base = mono_ms() - 1;
}

ble_npl_time_t
ble_npl_time_get(void)
{
	return (ble_npl_time_t)(mono_ms() - time_base);
}

ble_npl_error_t
ble_npl_time_ms_to_ticks(uint32_t ms, ble_npl_time_t *out_ticks)
{
	*out_ticks = ms;
	return BLE_NPL_OK;
}

ble_npl_error_t
ble_npl_time_ticks_to_ms(ble_npl_time_t ticks, uint32_t *out_ms)
{
	*out_ms = ticks;
	return BLE_NPL_OK;
}

ble_npl_time_t
ble_npl_time_ms_to_ticks32(uint32_t ms)
{
	return ms;
}

uint32_t
ble_npl_time_ticks_to_ms32(ble_npl_time_t ticks)
{
	return ticks;
}

void
ble_npl_time_delay(ble_npl_time_t ticks)
{
	struct timespec ts = { ticks / 1000, (long)(ticks % 1000) * 1000000 };

	while (nanosleep(&ts, &ts) != 0 && errno == EINTR)
		;
}

// waits until ble_npl_time_get() reaches end; relative, so setting the wall clock moves nothing
static int
wait_until(pthread_cond_t *c, pthread_mutex_t *m, ble_npl_time_t end)
{
	ble_npl_stime_t left = (ble_npl_stime_t)(end - ble_npl_time_get());

	if (left <= 0)
		return ETIMEDOUT;
	struct timespec ts = { left / 1000, (long)(left % 1000) * 1000000 };
	return pthread_cond_timedwait_relative_np(c, m, &ts);
}

// ---- tasks and the OS ----

bool
ble_npl_os_started(void)
{
	return true;
}

void *
ble_npl_get_current_task_id(void)
{
	return (void *)pthread_self();
}

// ---- events and queues ----

void
ble_npl_event_init(struct ble_npl_event *ev, ble_npl_event_fn *fn, void *arg)
{
	memset(ev, 0, sizeof(*ev));
	ev->ev_cb = fn;
	ev->ev_arg = arg;
}

bool
ble_npl_event_is_queued(struct ble_npl_event *ev)
{
	return ev->ev_queue != NULL;
}

void *
ble_npl_event_get_arg(struct ble_npl_event *ev)
{
	return ev->ev_arg;
}

void
ble_npl_event_set_arg(struct ble_npl_event *ev, void *arg)
{
	ev->ev_arg = arg;
}

void
ble_npl_event_run(struct ble_npl_event *ev)
{
	ev->ev_cb(ev);
}

void
ble_npl_eventq_init(struct ble_npl_eventq *evq)
{
	pthread_mutexattr_t a;

	evq->head = evq->tail = NULL;
	pthread_mutexattr_init(&a);
	pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&evq->lock, &a);
	pthread_mutexattr_destroy(&a);
	pthread_cond_init(&evq->cond, NULL);
}

static void
dflt_init(void)
{
	ble_npl_eventq_init(&dflt_evq);
}

struct ble_npl_eventq *
ble_npl_eventq_dflt_get(void)
{
	pthread_once(&dflt_once, dflt_init);
	return &dflt_evq;
}

bool
ble_npl_eventq_is_empty(struct ble_npl_eventq *evq)
{
	pthread_mutex_lock(&evq->lock);
	bool e = evq->head == NULL;
	pthread_mutex_unlock(&evq->lock);
	return e;
}

void
ble_npl_eventq_put(struct ble_npl_eventq *evq, struct ble_npl_event *ev)
{
	pthread_mutex_lock(&evq->lock);
	if (ev->ev_queue == NULL) {
		ev->ev_next = NULL;
		ev->ev_queue = evq;
		if (evq->tail != NULL)
			evq->tail->ev_next = ev;
		else
			evq->head = ev;
		evq->tail = ev;
		pthread_cond_signal(&evq->cond);
	}
	pthread_mutex_unlock(&evq->lock);
}

// with evq->lock held
static void
unlink_event(struct ble_npl_eventq *evq, struct ble_npl_event *ev)
{
	struct ble_npl_event **pp = &evq->head, *prev = NULL;

	while (*pp != NULL && *pp != ev) {
		prev = *pp;
		pp = &(*pp)->ev_next;
	}
	if (*pp == NULL)
		return;
	*pp = ev->ev_next;
	if (evq->tail == ev)
		evq->tail = prev;
	ev->ev_next = NULL;
	ev->ev_queue = NULL;
}

void
ble_npl_eventq_remove(struct ble_npl_eventq *evq, struct ble_npl_event *ev)
{
	pthread_mutex_lock(&evq->lock);
	if (ev->ev_queue == evq)
		unlink_event(evq, ev);
	pthread_mutex_unlock(&evq->lock);
}

struct ble_npl_event *
ble_npl_eventq_get(struct ble_npl_eventq *evq, ble_npl_time_t tmo)
{
	struct ble_npl_event *ev;
	ble_npl_time_t end = ble_npl_time_get() + tmo;

	pthread_mutex_lock(&evq->lock);
	while (evq->head == NULL && tmo != 0) {
		if (tmo == BLE_NPL_TIME_FOREVER)
			pthread_cond_wait(&evq->cond, &evq->lock);
		else if (wait_until(&evq->cond, &evq->lock, end) == ETIMEDOUT)
			break;
	}
	ev = evq->head;
	if (ev != NULL)
		unlink_event(evq, ev);
	pthread_mutex_unlock(&evq->lock);
	return ev;
}

void
ble_npl_eventq_run(struct ble_npl_eventq *evq)
{
	struct ble_npl_event *ev = ble_npl_eventq_get(evq, BLE_NPL_TIME_FOREVER);

	if (ev != NULL)
		ble_npl_event_run(ev);
}

// ---- mutexes, recursive ----

ble_npl_error_t
ble_npl_mutex_init(struct ble_npl_mutex *mu)
{
	pthread_mutexattr_t a;

	if (mu == NULL)
		return BLE_NPL_INVALID_PARAM;
	pthread_mutexattr_init(&a);
	pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&mu->lock, &a);
	pthread_mutexattr_destroy(&a);
	mu->owner = NULL;
	mu->depth = 0;
	return BLE_NPL_OK;
}

ble_npl_error_t
ble_npl_mutex_pend(struct ble_npl_mutex *mu, ble_npl_time_t timeout)
{
	if (mu == NULL)
		return BLE_NPL_INVALID_PARAM;
	if (timeout == BLE_NPL_TIME_FOREVER) {
		pthread_mutex_lock(&mu->lock);
	} else {
		// no pthread_mutex_timedlock on Darwin: try, sleeping a millisecond between
		ble_npl_time_t end = ble_npl_time_get() + timeout;
		while (pthread_mutex_trylock(&mu->lock) != 0) {
			if ((ble_npl_stime_t)(ble_npl_time_get() - end) >= 0)
				return BLE_NPL_TIMEOUT;
			usleep(1000);
		}
	}
	mu->owner = pthread_self();
	mu->depth++;
	return BLE_NPL_OK;
}

ble_npl_error_t
ble_npl_mutex_release(struct ble_npl_mutex *mu)
{
	if (mu == NULL)
		return BLE_NPL_INVALID_PARAM;
	if (mu->depth == 0 || !pthread_equal(mu->owner, pthread_self()))
		return BLE_NPL_BAD_MUTEX;
	if (--mu->depth == 0)
		mu->owner = NULL;
	pthread_mutex_unlock(&mu->lock);
	return BLE_NPL_OK;
}

int
ble_npl_mutex_locked_by_cur_task(struct ble_npl_mutex *mu)
{
	return mu->depth > 0 && pthread_equal(mu->owner, pthread_self());
}

// ---- semaphores ----

ble_npl_error_t
ble_npl_sem_init(struct ble_npl_sem *sem, uint16_t tokens)
{
	if (sem == NULL)
		return BLE_NPL_INVALID_PARAM;
	pthread_mutex_init(&sem->lock, NULL);
	pthread_cond_init(&sem->cond, NULL);
	sem->count = tokens;
	return BLE_NPL_OK;
}

ble_npl_error_t
ble_npl_sem_pend(struct ble_npl_sem *sem, ble_npl_time_t timeout)
{
	ble_npl_time_t end = ble_npl_time_get() + timeout;
	ble_npl_error_t r = BLE_NPL_OK;

	if (sem == NULL)
		return BLE_NPL_INVALID_PARAM;
	pthread_mutex_lock(&sem->lock);
	while (sem->count == 0) {
		if (timeout == 0) {
			r = BLE_NPL_TIMEOUT;
			break;
		}
		if (timeout == BLE_NPL_TIME_FOREVER)
			pthread_cond_wait(&sem->cond, &sem->lock);
		else if (wait_until(&sem->cond, &sem->lock, end) == ETIMEDOUT && sem->count == 0) {
			r = BLE_NPL_TIMEOUT;
			break;
		}
	}
	if (r == BLE_NPL_OK)
		sem->count--;
	pthread_mutex_unlock(&sem->lock);
	return r;
}

ble_npl_error_t
ble_npl_sem_release(struct ble_npl_sem *sem)
{
	if (sem == NULL)
		return BLE_NPL_INVALID_PARAM;
	pthread_mutex_lock(&sem->lock);
	sem->count++;
	pthread_cond_signal(&sem->cond);
	pthread_mutex_unlock(&sem->lock);
	return BLE_NPL_OK;
}

uint16_t
ble_npl_sem_get_count(struct ble_npl_sem *sem)
{
	pthread_mutex_lock(&sem->lock);
	uint16_t c = sem->count;
	pthread_mutex_unlock(&sem->lock);
	return c;
}

// ---- callouts ----

static pthread_mutex_t co_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t co_cond = PTHREAD_COND_INITIALIZER;
static struct ble_npl_callout *co_list;
static pthread_once_t co_once = PTHREAD_ONCE_INIT;

static void *
co_thread(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&co_lock);
	for (;;) {
		struct ble_npl_callout *co = co_list;
		if (co == NULL) {
			pthread_cond_wait(&co_cond, &co_lock);
			continue;
		}
		if ((ble_npl_stime_t)(co->c_ticks - ble_npl_time_get()) > 0) {
			wait_until(&co_cond, &co_lock, co->c_ticks);
			continue;
		}
		co_list = co->c_next;
		co->c_next = NULL;
		co->c_active = false;
		if (co->c_evq != NULL)
			ble_npl_eventq_put(co->c_evq, &co->c_ev);
	}
	return NULL;
}

static void
co_start(void)
{
	pthread_t t;

	pthread_create(&t, NULL, co_thread, NULL);
	pthread_detach(t);
}

// with co_lock held
static void
co_unlink(struct ble_npl_callout *co)
{
	struct ble_npl_callout **pp = &co_list;

	while (*pp != NULL && *pp != co)
		pp = &(*pp)->c_next;
	if (*pp != NULL)
		*pp = co->c_next;
	co->c_next = NULL;
	co->c_active = false;
}

void
ble_npl_callout_init(struct ble_npl_callout *co, struct ble_npl_eventq *evq, ble_npl_event_fn *ev_cb, void *ev_arg)
{
	pthread_once(&co_once, co_start);
	memset(co, 0, sizeof(*co));
	ble_npl_event_init(&co->c_ev, ev_cb, ev_arg);
	co->c_evq = evq;
}

ble_npl_error_t
ble_npl_callout_reset(struct ble_npl_callout *co, ble_npl_time_t ticks)
{
	struct ble_npl_callout **pp;

	pthread_mutex_lock(&co_lock);
	co_unlink(co);
	co->c_ticks = ble_npl_time_get() + ticks;
	co->c_active = true;
	for (pp = &co_list; *pp != NULL && (ble_npl_stime_t)((*pp)->c_ticks - co->c_ticks) <= 0; pp = &(*pp)->c_next)
		;
	co->c_next = *pp;
	*pp = co;
	// one that fired and waits in its queue would run now, before its new time; under co_lock, so
	// co_thread cannot fire the new one in between (the lock order is co_lock, then the queue's)
	if (co->c_evq != NULL)
		ble_npl_eventq_remove(co->c_evq, &co->c_ev);
	pthread_cond_signal(&co_cond);
	pthread_mutex_unlock(&co_lock);
	return BLE_NPL_OK;
}

void
ble_npl_callout_stop(struct ble_npl_callout *co)
{
	pthread_mutex_lock(&co_lock);
	co_unlink(co);
	if (co->c_evq != NULL)
		ble_npl_eventq_remove(co->c_evq, &co->c_ev);
	pthread_mutex_unlock(&co_lock);
}

bool
ble_npl_callout_is_active(struct ble_npl_callout *co)
{
	pthread_mutex_lock(&co_lock);
	bool a = co->c_active;
	pthread_mutex_unlock(&co_lock);
	return a;
}

ble_npl_time_t
ble_npl_callout_get_ticks(struct ble_npl_callout *co)
{
	return co->c_ticks;
}

ble_npl_time_t
ble_npl_callout_remaining_ticks(struct ble_npl_callout *co, ble_npl_time_t now)
{
	ble_npl_stime_t left = (ble_npl_stime_t)(co->c_ticks - now);

	return left > 0 ? (ble_npl_time_t)left : 0;
}

void
ble_npl_callout_set_arg(struct ble_npl_callout *co, void *arg)
{
	co->c_ev.ev_arg = arg;
}

// ---- critical sections: one recursive lock for the whole host ----

static pthread_mutex_t crit_lock;
static pthread_once_t crit_once = PTHREAD_ONCE_INIT;
static __thread int crit_depth;

static void
crit_init(void)
{
	pthread_mutexattr_t a;

	pthread_mutexattr_init(&a);
	pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&crit_lock, &a);
	pthread_mutexattr_destroy(&a);
}

uint32_t
ble_npl_hw_enter_critical(void)
{
	pthread_once(&crit_once, crit_init);
	pthread_mutex_lock(&crit_lock);
	crit_depth++;
	return 0;
}

void
ble_npl_hw_exit_critical(uint32_t ctx)
{
	(void)ctx;
	crit_depth--;
	pthread_mutex_unlock(&crit_lock);
}

bool
ble_npl_hw_is_in_critical(void)
{
	return crit_depth > 0;
}
