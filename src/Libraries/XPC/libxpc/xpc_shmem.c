/*
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 *
 * xpc_shmem: a region of the calling task wrapped in a Mach memory entry,
 * so the receiver can map the same pages with xpc_shmem_map.
 */

#include <sys/types.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <xpc/xpc.h>
#include "xpc_internal.h"

xpc_object_t
xpc_shmem_create(void *region, size_t length)
{
	memory_object_size_t size = length;
	mach_port_t entry = MACH_PORT_NULL;
	xpc_u val = {0};
	kern_return_t kr;

	if (region == NULL || length == 0)
		return (NULL);

	kr = mach_make_memory_entry_64(mach_task_self(), &size,
	    (memory_object_offset_t)(uintptr_t)region,
	    VM_PROT_READ | VM_PROT_WRITE, &entry, MACH_PORT_NULL);
	if (kr != KERN_SUCCESS)
		return (NULL);

	val.port = entry;
	return (_xpc_prim_create(XPC_TYPE_SHMEM, val, (size_t)size));
}

size_t
xpc_shmem_map(xpc_object_t xshmem, void **region)
{
	struct xpc_object *xo = xshmem;
	mach_vm_address_t addr = 0;
	kern_return_t kr;

	if (region != NULL)
		*region = NULL;
	if (xo == NULL || xo->xo_xpc_type != XPC_TYPE_SHMEM || region == NULL)
		return (0);

	kr = mach_vm_map(mach_task_self(), &addr, xo->xo_size, 0,
	    VM_FLAGS_ANYWHERE, xo->xo_port, 0, FALSE,
	    VM_PROT_READ | VM_PROT_WRITE, VM_PROT_READ | VM_PROT_WRITE,
	    VM_INHERIT_NONE);
	if (kr != KERN_SUCCESS)
		return (0);

	*region = (void *)(uintptr_t)addr;
	return (xo->xo_size);
}
