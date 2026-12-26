/*
 * Copyright 2018, Haiku, Inc. All rights reserved.
 * Distributed under the terms of the MIT License.
 */

#include <thread.h>

extern "C" {
#include <sys/systm.h>
#include <sys/kthread.h>
}


extern "C" {
void *pd_thread_fbsd_for_id(thread_id id);
thread_id pd_thread_id_for_fbsd(const void *fbsd_thread);
}

int
kthread_add(void (*func)(void *), void *arg, void* p,
	struct thread **newtdp, int flags, int pages, const char *fmt, ...)
{
	va_list ap;
	char name[B_OS_NAME_LENGTH];
	va_start(ap, fmt);
	vsnprintf(name, sizeof(name), fmt, ap);
	va_end(ap);

	thread_id id = spawn_kernel_thread((status_t (*)(void *))func, /* HACK! */
		name, B_NORMAL_PRIORITY, arg);
	if (id < 0)
		return id;
	if (newtdp != NULL) {
		*newtdp = (struct thread *)pd_thread_fbsd_for_id(id);
		if (*newtdp == NULL)
			return B_NO_MEMORY;
	}
	return 0;
}


void
sched_prio(struct thread* td, u_char prio)
{
	thread_id id = pd_thread_id_for_fbsd(td);
	if (id > 0)
		set_thread_priority(id, prio);
}


void
sched_add(struct thread* td, int /* flags */)
{
	thread_id id = pd_thread_id_for_fbsd(td);
	if (id > 0)
		resume_thread(id);
}


void
kthread_exit()
{
	thread_exit();
}
