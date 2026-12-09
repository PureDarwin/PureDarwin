// forward.c - PID 1's side of lookups a per-user launchd could not answer
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// A per-user launchd passes look_up2 and parent requests it cannot serve up to
// PID 1 with the client's reply port. PID 1 answers the client directly, in
// the reply format of the original routine, so system daemons are reachable
// from user and gui domains.

#include <mach/mach.h>
#include <bootstrap_priv.h>
#include "core.h"

// job.defs is subsystem 400, replies are +100
#define JOB_LOOK_UP2_REPLY_ID (400 + 4 + 100)
#define JOB_PARENT_REPLY_ID (400 + 6 + 100)

kern_return_t job_mig_look_up2(job_t j, mach_port_t srp, name_t servicename, mach_port_t *serviceportp,
    pid_t target_pid, uuid_t instance_id, uint64_t flags);
kern_return_t job_mig_parent(job_t j, mach_port_t srp, mach_port_t *parentport);

struct forward_port_reply {
	mach_msg_header_t head;
	mach_msg_body_t body;
	mach_msg_port_descriptor_t port;
};

static void
forward_reply(mach_port_t rp, mach_msg_id_t id, kern_return_t kr, mach_port_t port,
    mach_msg_type_name_t disposition)
{
	if (kr == KERN_SUCCESS) {
		struct forward_port_reply r = { 0 };
		r.head.msgh_bits = MACH_MSGH_BITS_COMPLEX | MACH_MSGH_BITS(MACH_MSG_TYPE_MOVE_SEND_ONCE, 0);
		r.head.msgh_size = sizeof(r);
		r.head.msgh_remote_port = rp;
		r.head.msgh_id = id;
		r.body.msgh_descriptor_count = 1;
		r.port.name = port;
		r.port.disposition = disposition;
		r.port.type = MACH_MSG_PORT_DESCRIPTOR;
		(void)mach_msg(&r.head, MACH_SEND_MSG, sizeof(r), 0, MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
		return;
	}
	mig_reply_error_t e = { 0 };
	e.Head.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_MOVE_SEND_ONCE, 0);
	e.Head.msgh_size = sizeof(e);
	e.Head.msgh_remote_port = rp;
	e.Head.msgh_id = id;
	e.NDR = NDR_record;
	e.RetCode = kr;
	(void)mach_msg(&e.Head, MACH_SEND_MSG, sizeof(e), 0, MACH_PORT_NULL, MACH_MSG_TIMEOUT_NONE, MACH_PORT_NULL);
}

kern_return_t
job_mig_look_up2_forward(job_t j, mach_port_t rp, name_t servicename,
    pid_t targetpid, uuid_t instanceid, uint64_t flags)
{
	if (j == NULL) {
		return BOOTSTRAP_NO_MEMORY;
	}
	mach_port_t sp = MACH_PORT_NULL;
	kern_return_t kr = job_mig_look_up2(j, rp, servicename, &sp, targetpid, instanceid, flags);
	if (kr != MIG_NO_REPLY) {
		forward_reply(rp, JOB_LOOK_UP2_REPLY_ID, kr, sp, MACH_MSG_TYPE_COPY_SEND);
	}
	return MIG_NO_REPLY;
}

kern_return_t
job_mig_parent_forward(job_t j, mach_port_t rp)
{
	if (j == NULL) {
		return BOOTSTRAP_NO_MEMORY;
	}
	mach_port_t pp = MACH_PORT_NULL;
	kern_return_t kr = job_mig_parent(j, rp, &pp);
	if (kr != MIG_NO_REPLY) {
		forward_reply(rp, JOB_PARENT_REPLY_ID, kr, pp, MACH_MSG_TYPE_MAKE_SEND);
	}
	return MIG_NO_REPLY;
}
