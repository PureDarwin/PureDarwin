// base.h - XPC attribute, export and object-declaration macros
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef __XPC_BASE_H__
#define __XPC_BASE_H__

#include <sys/cdefs.h>
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <os/object.h>

#ifdef __APPLE__
#include <Availability.h>
#endif

// The old two-argument availability macro, for the declarations that still use it
#ifndef __OSX_AVAILABLE_STARTING
#define __OSX_AVAILABLE_STARTING(_osx, _ios)
#endif

#ifndef __BEGIN_DECLS
#ifdef __cplusplus
#define __BEGIN_DECLS extern "C" {
#define __END_DECLS }
#else
#define __BEGIN_DECLS
#define __END_DECLS
#endif
#endif

#if __has_attribute(visibility)
#define XPC_EXPORT extern __attribute__((visibility("default")))
#else
#define XPC_EXPORT extern
#endif

#define XPC_NOTHROW __attribute__((__nothrow__))
#define XPC_WARN_RESULT __attribute__((__warn_unused_result__))
#define XPC_MALLOC __attribute__((__malloc__))
#define XPC_PRINTF(fmt, args) __attribute__((__format__(printf, fmt, args)))

#define XPC_NONNULL1 __attribute__((__nonnull__(1)))
#define XPC_NONNULL2 __attribute__((__nonnull__(2)))
#define XPC_NONNULL3 __attribute__((__nonnull__(3)))
#define XPC_NONNULL4 __attribute__((__nonnull__(4)))
#define XPC_NONNULL5 __attribute__((__nonnull__(5)))
#define XPC_NONNULL6 __attribute__((__nonnull__(6)))
#define XPC_NONNULL_ALL __attribute__((__nonnull__))

// Functions that hand back an owned (+1) object
#if OS_OBJECT_USE_OBJC
#define XPC_RETURNS_RETAINED OS_OBJECT_RETURNS_RETAINED
#else
#define XPC_RETURNS_RETAINED
#endif

// What a debugger may call into to learn why the process aborted on API misuse
#define XPC_DEBUGGER_EXCL XPC_EXPORT XPC_NOTHROW

// Declares xpc_object_t and each derived handle type. Under Objective-C they are
// protocol-qualified object pointers, in C they are all the same opaque pointer.
#if OS_OBJECT_USE_OBJC
#define XPC_DECL(name) OS_OBJECT_DECL_SUBCLASS(name, xpc_object)
#else
#define XPC_DECL(name) typedef xpc_object_t name##_t
#endif

// The type of one of the static type descriptors such as _xpc_type_dictionary
#define XPC_TYPE(type) const struct _xpc_type_s type

// Turns the address of a statically allocated object into an xpc_object_t
#if OS_OBJECT_USE_OBJC
#define XPC_GLOBAL_OBJECT(object) ((OS_OBJECT_BRIDGE xpc_object_t)&(object))
#else
#define XPC_GLOBAL_OBJECT(object) ((xpc_object_t)&(object))
#endif

#endif // __XPC_BASE_H__
