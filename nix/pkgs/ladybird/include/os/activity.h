/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */
#ifndef __OS_ACTIVITY_H__
#define __OS_ACTIVITY_H__

#include <os/base.h>
#include <os/object.h>
#include <stdint.h>
#include <stdbool.h>

__BEGIN_DECLS

struct os_activity_s;
typedef uint64_t os_activity_id_t;
typedef struct os_activity_s *os_activity_t;

extern struct os_activity_s _os_activity_none __attribute__((weak_import));
extern struct os_activity_s _os_activity_current __attribute__((weak_import));

#define OS_ACTIVITY_NULL ((os_activity_t)0)
#define OS_ACTIVITY_NONE ((os_activity_t)&_os_activity_none)
#define OS_ACTIVITY_CURRENT ((os_activity_t)&_os_activity_current)

typedef uint32_t os_activity_flag_t;
enum {
    OS_ACTIVITY_FLAG_DEFAULT = 0,
    OS_ACTIVITY_FLAG_DETACHED = 0x1,
    OS_ACTIVITY_FLAG_IF_NONE_PRESENT = 0x2,
};

struct os_activity_scope_state_s {
    uint64_t opaque[2];
};
typedef struct os_activity_scope_state_s *os_activity_scope_state_t;

#define os_activity_create(description, parent_activity, flags) ((os_activity_t)0)
#define os_activity_initiate(description, flags, block) do { (void)(description); (void)(flags); (block)(); } while (0)
#define os_activity_initiate_f(description, flags, context, function) do { (void)(description); (void)(flags); (function)(context); } while (0)

static inline void os_activity_scope_enter(os_activity_t activity, os_activity_scope_state_t state) {
    (void)activity;
    if (state) { state->opaque[0] = 0; state->opaque[1] = 0; }
}

static inline void os_activity_scope_leave(os_activity_scope_state_t state) {
    (void)state;
}

static inline void os_activity_apply(os_activity_t activity, void (^block)(void)) {
    (void)activity;
    if (block) block();
}

static inline void os_activity_apply_f(os_activity_t activity, void *context, void (*function)(void *)) {
    (void)activity;
    if (function) function(context);
}

static inline os_activity_id_t os_activity_get_identifier(os_activity_t activity, os_activity_id_t *parent_id) {
    (void)activity;
    if (parent_id) *parent_id = 0;
    return 0;
}

__END_DECLS

#endif /* __OS_ACTIVITY_H__ */
