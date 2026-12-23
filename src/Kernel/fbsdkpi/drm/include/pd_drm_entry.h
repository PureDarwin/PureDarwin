// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// around a system call into linux code
#ifndef _PD_DRM_ENTRY_H_
#define _PD_DRM_ENTRY_H_

#include <linux/errno.h>
#include <linux/sched.h>

// data is the kernel's copy of what linux code reads through the fake user address window
static inline struct task_struct *
pd_drm_enter(void *data, size_t len)
{
	struct task_struct *task;

	linux_set_current(curthread);
	task = current;
	task->bsd_ioctl_data = data;
	task->bsd_ioctl_len = len;
	task->bsd_interrupt_value = 0;
	return task;
}

// linux's codes for a call a signal cut short stay inside the kernel, userspace gets EINTR and tries again
static inline long
pd_drm_leave(struct task_struct *task, long ret)
{
	task->bsd_ioctl_data = NULL;
	task->bsd_ioctl_len = 0;
	task->bsd_interrupt_value = 0;
	if (ret == -ERESTARTSYS || ret == -ERESTARTNOINTR || ret == -ERESTARTNOHAND ||
	    ret == -ERESTART_RESTARTBLOCK)
		return -EINTR;
	return ret;
}

#endif
