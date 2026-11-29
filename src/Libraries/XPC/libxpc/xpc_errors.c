// xpc_errors.c - the well-known XPC_ERROR_* objects and their description key
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <sys/types.h>
#include <mach/mach.h>
#include <xpc/xpc.h>
#include "xpc_internal.h"

OS_OBJECT_OBJC_CLASS_DECL(xpc_object);

// The key an error object holds its description string under
const char *const _xpc_error_key_description = "XPCErrorDescription";

struct _xpc_dictionary_s {
	struct xpc_object object;
};

// Each error is a one-entry dictionary of type XPC_TYPE_ERROR, built at
// compile time with the global refcount so retain and release leave it alone.
#define PD_XPC_ERROR(name, text)                                             \
	static const struct xpc_object name##_string = {                         \
		.header = {                                                          \
			.isa = &OS_xpc_object_class,                                     \
			.ref_cnt = _OS_OBJECT_GLOBAL_REFCNT,                             \
			.xref_cnt = _OS_OBJECT_GLOBAL_REFCNT                             \
		},                                                                   \
		.xo_xpc_type = XPC_TYPE_STRING,                                      \
		.xo_size = sizeof(text) - 1,                                         \
		.xo_u = { .str = text }                                              \
	};                                                                       \
	static struct xpc_dict_pair name##_pair = {                              \
		.key = "XPCErrorDescription",                                        \
		.value = (struct xpc_object *)&name##_string,                        \
		.xo_link = { .tqe_next = NULL,                                       \
		    .tqe_prev = (struct xpc_dict_pair **)&name.object.xo_u.dict.tqh_first } \
	};                                                                       \
	const struct _xpc_dictionary_s name = { .object = {                      \
		.header = {                                                          \
			.isa = &OS_xpc_object_class,                                     \
			.ref_cnt = _OS_OBJECT_GLOBAL_REFCNT,                             \
			.xref_cnt = _OS_OBJECT_GLOBAL_REFCNT                             \
		},                                                                   \
		.xo_xpc_type = XPC_TYPE_ERROR,                                       \
		.xo_size = 1,                                                        \
		.xo_u = { .dict = { .tqh_first = &name##_pair,                       \
		    .tqh_last = &name##_pair.xo_link.tqe_next } }                    \
	} }

PD_XPC_ERROR(_xpc_error_connection_interrupted, "Connection interrupted");
PD_XPC_ERROR(_xpc_error_connection_invalid, "Connection invalid");
PD_XPC_ERROR(_xpc_error_termination_imminent, "Process will exit soon");
