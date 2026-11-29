// xpc.h - the XPC object model: types, containers, scalars and the type descriptors
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef __XPC_H__
#define __XPC_H__

#include <sys/types.h>
#include <sys/mman.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <unistd.h>
#include <uuid/uuid.h>
#include <mach/mach.h>
#include <bsm/audit.h>
#include <dispatch/dispatch.h>
#include <os/object.h>

#ifndef __XPC_INDIRECT__
#define __XPC_INDIRECT__
#define __XPC_XPC_H_OWNS_INDIRECT__
#endif

#include <xpc/base.h>

// The common handle for every XPC object. Under Objective-C the object
// protocols also make the handles retainable by ARC.
#if OS_OBJECT_USE_OBJC
OS_OBJECT_DECL(xpc_object);
#else
typedef void *xpc_object_t;
#endif

// Every concrete handle type below is a refinement of xpc_object_t.
XPC_DECL(xpc_connection);
XPC_DECL(xpc_endpoint);

__BEGIN_DECLS

// The descriptor of an object's type, compared against the XPC_TYPE_* constants
typedef const struct _xpc_type_s *xpc_type_t;

#ifdef __BLOCKS__
// Receives a message or an error object
typedef void (^xpc_handler_t)(xpc_object_t object);
#endif

// Receives each new peer connection a service listener accepts
typedef void (*xpc_connection_handler_t)(xpc_connection_t connection);

// The index that makes an array setter append rather than replace
#define XPC_ARRAY_APPEND ((size_t)(-1))

// The descriptors behind the type constants, compared by address
XPC_EXPORT XPC_TYPE(_xpc_type_connection);
XPC_EXPORT XPC_TYPE(_xpc_type_endpoint);
XPC_EXPORT XPC_TYPE(_xpc_type_null);
XPC_EXPORT XPC_TYPE(_xpc_type_bool);
XPC_EXPORT XPC_TYPE(_xpc_type_int64);
XPC_EXPORT XPC_TYPE(_xpc_type_uint64);
XPC_EXPORT XPC_TYPE(_xpc_type_double);
XPC_EXPORT XPC_TYPE(_xpc_type_date);
XPC_EXPORT XPC_TYPE(_xpc_type_data);
XPC_EXPORT XPC_TYPE(_xpc_type_string);
XPC_EXPORT XPC_TYPE(_xpc_type_uuid);
XPC_EXPORT XPC_TYPE(_xpc_type_fd);
XPC_EXPORT XPC_TYPE(_xpc_type_shmem);
XPC_EXPORT XPC_TYPE(_xpc_type_array);
XPC_EXPORT XPC_TYPE(_xpc_type_dictionary);
XPC_EXPORT XPC_TYPE(_xpc_type_error);

#define XPC_TYPE_CONNECTION (&_xpc_type_connection)
#define XPC_TYPE_ENDPOINT (&_xpc_type_endpoint)
#define XPC_TYPE_NULL (&_xpc_type_null)
#define XPC_TYPE_BOOL (&_xpc_type_bool)
#define XPC_TYPE_INT64 (&_xpc_type_int64)
#define XPC_TYPE_UINT64 (&_xpc_type_uint64)
#define XPC_TYPE_DOUBLE (&_xpc_type_double)
#define XPC_TYPE_DATE (&_xpc_type_date)
#define XPC_TYPE_DATA (&_xpc_type_data)
#define XPC_TYPE_STRING (&_xpc_type_string)
#define XPC_TYPE_UUID (&_xpc_type_uuid)
#define XPC_TYPE_FD (&_xpc_type_fd)
#define XPC_TYPE_SHMEM (&_xpc_type_shmem)
#define XPC_TYPE_ARRAY (&_xpc_type_array)
#define XPC_TYPE_DICTIONARY (&_xpc_type_dictionary)
#define XPC_TYPE_ERROR (&_xpc_type_error)

// The two shared boolean objects, which are never retained or freed
struct _xpc_bool_s;
XPC_EXPORT const struct _xpc_bool_s _xpc_bool_true;
XPC_EXPORT const struct _xpc_bool_s _xpc_bool_false;
#define XPC_BOOL_TRUE XPC_GLOBAL_OBJECT(_xpc_bool_true)
#define XPC_BOOL_FALSE XPC_GLOBAL_OBJECT(_xpc_bool_false)

// Error objects are dictionaries. The connection errors are declared in
// connection.h, and the description of any of them sits under this key.
struct _xpc_dictionary_s;
XPC_EXPORT const char *const _xpc_error_key_description;
#define XPC_ERROR_KEY_DESCRIPTION _xpc_error_key_description

// Object lifetime

XPC_EXPORT
xpc_object_t
xpc_retain(xpc_object_t object);

XPC_EXPORT
void
xpc_release(xpc_object_t object);

// Identity, comparison and copying

XPC_EXPORT XPC_WARN_RESULT
xpc_type_t
xpc_get_type(xpc_object_t object);

XPC_EXPORT XPC_WARN_RESULT
const char *
xpc_type_get_name(xpc_type_t type);

XPC_EXPORT XPC_WARN_RESULT
size_t
xpc_hash(xpc_object_t object);

XPC_EXPORT XPC_WARN_RESULT
bool
xpc_equal(xpc_object_t object1, xpc_object_t object2);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_copy(xpc_object_t object);

// The result is malloc'd and the caller frees it
XPC_EXPORT XPC_MALLOC XPC_WARN_RESULT
char *
xpc_copy_description(xpc_object_t object);

// Null

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_null_create(void);

// Booleans

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_bool_create(bool value);

XPC_EXPORT XPC_WARN_RESULT
bool
xpc_bool_get_value(xpc_object_t xbool);

// Signed, unsigned and floating point numbers

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_int64_create(int64_t value);

XPC_EXPORT XPC_WARN_RESULT
int64_t
xpc_int64_get_value(xpc_object_t xint);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_uint64_create(uint64_t value);

XPC_EXPORT XPC_WARN_RESULT
uint64_t
xpc_uint64_get_value(xpc_object_t xuint);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_double_create(double value);

XPC_EXPORT XPC_WARN_RESULT
double
xpc_double_get_value(xpc_object_t xdouble);

// Dates, in nanoseconds since the epoch

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_date_create(int64_t interval);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_date_create_from_current(void);

XPC_EXPORT XPC_WARN_RESULT
int64_t
xpc_date_get_value(xpc_object_t xdate);

// Data

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_data_create(const void *bytes, size_t length);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_data_create_with_dispatch_data(dispatch_data_t ddata);

XPC_EXPORT XPC_WARN_RESULT
size_t
xpc_data_get_length(xpc_object_t xdata);

XPC_EXPORT XPC_WARN_RESULT
const void *
xpc_data_get_bytes_ptr(xpc_object_t xdata);

XPC_EXPORT
size_t
xpc_data_get_bytes(xpc_object_t xdata, void *buffer, size_t off, size_t length);

// Strings

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_string_create(const char *string);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT XPC_PRINTF(1, 2)
xpc_object_t
xpc_string_create_with_format(const char *fmt, ...);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT XPC_PRINTF(1, 0)
xpc_object_t
xpc_string_create_with_format_and_arguments(const char *fmt, va_list ap);

XPC_EXPORT XPC_WARN_RESULT
size_t
xpc_string_get_length(xpc_object_t xstring);

XPC_EXPORT XPC_WARN_RESULT
const char *
xpc_string_get_string_ptr(xpc_object_t xstring);

// UUIDs

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_uuid_create(const uuid_t uuid);

XPC_EXPORT XPC_WARN_RESULT
const uint8_t *
xpc_uuid_get_bytes(xpc_object_t xuuid);

// File descriptors

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_fd_create(int fd);

XPC_EXPORT XPC_WARN_RESULT
int
xpc_fd_dup(xpc_object_t xfd);

// Shared memory

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_shmem_create(void *region, size_t length);

XPC_EXPORT XPC_WARN_RESULT
size_t
xpc_shmem_map(xpc_object_t xshmem, void **region);

// Arrays

#ifdef __BLOCKS__
typedef bool (^xpc_array_applier_t)(size_t index, xpc_object_t value);
#endif

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_array_create(const xpc_object_t *objects, size_t count);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_array_create_empty(void);

XPC_EXPORT XPC_WARN_RESULT
size_t
xpc_array_get_count(xpc_object_t xarray);

XPC_EXPORT
void
xpc_array_set_value(xpc_object_t xarray, size_t index, xpc_object_t value);

XPC_EXPORT
void
xpc_array_append_value(xpc_object_t xarray, xpc_object_t value);

XPC_EXPORT XPC_WARN_RESULT
xpc_object_t
xpc_array_get_value(xpc_object_t xarray, size_t index);

#ifdef __BLOCKS__
XPC_EXPORT XPC_WARN_RESULT
bool
xpc_array_apply(xpc_object_t xarray, xpc_array_applier_t applier);
#endif

XPC_EXPORT
void
xpc_array_set_bool(xpc_object_t xarray, size_t index, bool value);

XPC_EXPORT
void
xpc_array_set_int64(xpc_object_t xarray, size_t index, int64_t value);

XPC_EXPORT
void
xpc_array_set_uint64(xpc_object_t xarray, size_t index, uint64_t value);

XPC_EXPORT
void
xpc_array_set_double(xpc_object_t xarray, size_t index, double value);

XPC_EXPORT
void
xpc_array_set_date(xpc_object_t xarray, size_t index, int64_t value);

XPC_EXPORT
void
xpc_array_set_data(xpc_object_t xarray, size_t index, const void *bytes,
	size_t length);

XPC_EXPORT
void
xpc_array_set_string(xpc_object_t xarray, size_t index, const char *string);

XPC_EXPORT
void
xpc_array_set_uuid(xpc_object_t xarray, size_t index, const uuid_t uuid);

XPC_EXPORT
void
xpc_array_set_fd(xpc_object_t xarray, size_t index, int fd);

XPC_EXPORT
void
xpc_array_set_connection(xpc_object_t xarray, size_t index,
	xpc_connection_t connection);

XPC_EXPORT XPC_WARN_RESULT
bool
xpc_array_get_bool(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_WARN_RESULT
int64_t
xpc_array_get_int64(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_WARN_RESULT
uint64_t
xpc_array_get_uint64(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_WARN_RESULT
double
xpc_array_get_double(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_WARN_RESULT
int64_t
xpc_array_get_date(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_WARN_RESULT
const void *
xpc_array_get_data(xpc_object_t xarray, size_t index, size_t *length);

XPC_EXPORT XPC_WARN_RESULT
const char *
xpc_array_get_string(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_WARN_RESULT
const uint8_t *
xpc_array_get_uuid(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_WARN_RESULT
xpc_object_t
xpc_array_get_array(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_WARN_RESULT
xpc_object_t
xpc_array_get_dictionary(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_WARN_RESULT
int
xpc_array_dup_fd(xpc_object_t xarray, size_t index);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_connection_t
xpc_array_create_connection(xpc_object_t xarray, size_t index);

// Dictionaries

#ifdef __BLOCKS__
typedef bool (^xpc_dictionary_applier_t)(const char *key, xpc_object_t value);
#endif

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_dictionary_create(const char *const *keys, const xpc_object_t *values,
	size_t count);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_dictionary_create_empty(void);

// The reply dictionary for a message that arrived over a connection
XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_object_t
xpc_dictionary_create_reply(xpc_object_t original);

XPC_EXPORT
void
xpc_dictionary_set_value(xpc_object_t xdict, const char *key,
	xpc_object_t value);

XPC_EXPORT XPC_WARN_RESULT
xpc_object_t
xpc_dictionary_get_value(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
size_t
xpc_dictionary_get_count(xpc_object_t xdict);

#ifdef __BLOCKS__
XPC_EXPORT XPC_WARN_RESULT
bool
xpc_dictionary_apply(xpc_object_t xdict, xpc_dictionary_applier_t applier);
#endif

XPC_EXPORT XPC_WARN_RESULT
xpc_connection_t
xpc_dictionary_get_remote_connection(xpc_object_t xdict);

XPC_EXPORT
void
xpc_dictionary_set_bool(xpc_object_t xdict, const char *key, bool value);

XPC_EXPORT
void
xpc_dictionary_set_int64(xpc_object_t xdict, const char *key, int64_t value);

XPC_EXPORT
void
xpc_dictionary_set_uint64(xpc_object_t xdict, const char *key, uint64_t value);

XPC_EXPORT
void
xpc_dictionary_set_double(xpc_object_t xdict, const char *key, double value);

XPC_EXPORT
void
xpc_dictionary_set_date(xpc_object_t xdict, const char *key, int64_t value);

XPC_EXPORT
void
xpc_dictionary_set_data(xpc_object_t xdict, const char *key, const void *bytes,
	size_t length);

XPC_EXPORT
void
xpc_dictionary_set_string(xpc_object_t xdict, const char *key,
	const char *string);

XPC_EXPORT
void
xpc_dictionary_set_uuid(xpc_object_t xdict, const char *key, const uuid_t uuid);

XPC_EXPORT
void
xpc_dictionary_set_fd(xpc_object_t xdict, const char *key, int fd);

XPC_EXPORT
void
xpc_dictionary_set_connection(xpc_object_t xdict, const char *key,
	xpc_connection_t connection);

XPC_EXPORT
void
xpc_dictionary_set_mach_send(xpc_object_t xdict, const char *key,
	mach_port_t p);

XPC_EXPORT XPC_WARN_RESULT
bool
xpc_dictionary_get_bool(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
int64_t
xpc_dictionary_get_int64(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
uint64_t
xpc_dictionary_get_uint64(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
double
xpc_dictionary_get_double(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
int64_t
xpc_dictionary_get_date(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
const void *
xpc_dictionary_get_data(xpc_object_t xdict, const char *key, size_t *length);

XPC_EXPORT XPC_WARN_RESULT
const char *
xpc_dictionary_get_string(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
const uint8_t *
xpc_dictionary_get_uuid(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
xpc_object_t
xpc_dictionary_get_array(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
xpc_object_t
xpc_dictionary_get_dictionary(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
int
xpc_dictionary_dup_fd(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_WARN_RESULT
mach_port_t
xpc_dictionary_copy_mach_send(xpc_object_t xdict, const char *key);

XPC_EXPORT XPC_MALLOC XPC_RETURNS_RETAINED XPC_WARN_RESULT
xpc_connection_t
xpc_dictionary_create_connection(xpc_object_t xdict, const char *key);

// Transactions and service entry

XPC_EXPORT
void
xpc_transaction_begin(void);

XPC_EXPORT
void
xpc_transaction_end(void);

// Runs a service bundle's listener and never returns
XPC_EXPORT
void
xpc_main(xpc_connection_handler_t handler);

#ifdef __BLOCKS__
XPC_EXPORT
void
xpc_set_event_stream_handler(const char *stream, dispatch_queue_t targetq,
	xpc_handler_t handler);
#endif

__END_DECLS

#include <xpc/connection.h>
#include <xpc/endpoint.h>
#include <xpc/activity.h>
#include <xpc/debug.h>

#ifdef __XPC_XPC_H_OWNS_INDIRECT__
#undef __XPC_INDIRECT__
#undef __XPC_XPC_H_OWNS_INDIRECT__
#endif

#endif // __XPC_H__
