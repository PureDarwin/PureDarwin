#ifndef XPC_PRIVATE_H_
#define XPC_PRIVATE_H_

#include <uuid/uuid.h>
#include <xpc/xpc.h>
/* Apple's xpc/private.h pulls pthread in, and callers such as Security's SecDb
 * rely on that rather than including it themselves. */
#include <pthread.h>

#ifdef __cplusplus
extern "C" {
#endif

int _xpc_runtime_is_app_sandboxed();

typedef struct _xpc_pipe_s* xpc_pipe_t;

/* A pipe is an XPC object: retain and release it with xpc_retain/xpc_release. */
xpc_pipe_t xpc_pipe_create(const char *name, uint64_t flags);
xpc_pipe_t xpc_pipe_create_from_port(mach_port_t port, uint64_t flags);
void xpc_pipe_invalidate(xpc_pipe_t pipe);
int xpc_pipe_routine(xpc_pipe_t pipe, xpc_object_t request, xpc_object_t *reply);
int xpc_pipe_simpleroutine(xpc_pipe_t pipe, xpc_object_t message);

xpc_object_t _od_rpc_call(const char *procname, xpc_object_t payload, xpc_pipe_t (*get_pipe)(bool));

xpc_object_t xpc_create_with_format(const char * format, ...);

xpc_object_t xpc_create_from_plist(void *data, size_t size);

void xpc_dictionary_get_audit_token(xpc_object_t, audit_token_t *);
int xpc_pipe_routine_reply(xpc_object_t);

void xpc_connection_set_target_uid(xpc_connection_t connection, uid_t uid);
void xpc_connection_set_instance(xpc_connection_t connection, uuid_t uid);
void xpc_dictionary_set_mach_send(xpc_object_t object, const char* key, mach_port_t port);

// This must be reesonably unique, because it is tested against all
// XPC dictionaries sent to launchd, and we want to minimize the possibility
// of false matches. The other dictionary keys do not need to be as unique.
#define XPC_PROCESS_ROUTINE_KEY_OP "process-routine-operation"
#define XPC_PROCESS_ROUTINE_KEY_LABEL "label"
#define XPC_PROCESS_ROUTINE_KEY_ERROR "error"
#define XPC_PROCESS_ROUTINE_KEY_HANDLE "handle"
#define XPC_PROCESS_ROUTINE_KEY_NAME "name"
#define XPC_PROCESS_ROUTINE_KEY_PATH "path"
#define XPC_PROCESS_ROUTINE_KEY_ARGV "argv"
#define XPC_PROCESS_ROUTINE_KEY_TYPE "type"
#define XPC_PROCESS_ROUTINE_KEY_PID "pid"
#define XPC_PROCESS_ROUTINE_KEY_RCDATA "rcdata"
#define XPC_PROCESS_ROUTINE_KEY_SIGNAL "signal"
#define XPC_PROCESS_ROUTINE_KEY_PRIORITY_BAND "priority band"
#define XPC_PROCESS_ROUTINE_KEY_MEMORY_LIMIT "memory limit"

// Completely random. Not sure what the "actual" one is
#define XPC_PIPE_FLAG_PRIVILEGED 7

typedef enum {
	XPC_PROCESS_JETSAM_SET_BAND,
	XPC_PROCESS_JETSAM_SET_MEMORY_LIMIT,
	XPC_PROCESS_SERVICE_ATTACH,
	XPC_PROCESS_SERVICE_DETACH,
	XPC_PROCESS_SERVICE_GET_PROPERTIES,
	XPC_PROCESS_SERVICE_KILL,
	// PureDarwin: start an app's bundled service that asks for _RoleAccount root, launchd/pd_role_root.c
	XPC_PROCESS_PD_ROLE_ROOT = 0x50440001
} xpc_process_command_t;


/*
 * The value of a code-signing entitlement on the peer of an XPC connection.
 * PureDarwin does not sign binaries and has no securityd, so a peer carries no
 * entitlements and this always reports none - the same reasoning as Security.c's
 * SecTask. Callers read NULL as "not entitled", which is accurate here.
 */
xpc_object_t
xpc_connection_copy_entitlement_value(xpc_connection_t connection,
                                      const char *entitlement);

// exits the process once no transaction is open, at once if none is
__OSX_AVAILABLE_STARTING(__MAC_10_7, __IPHONE_5_0)
XPC_EXPORT
void
xpc_transaction_exit_clean(void);

// the audit token of the peer's last message
__OSX_AVAILABLE_STARTING(__MAC_10_7, __IPHONE_5_0)
XPC_EXPORT XPC_NONNULL1
void
xpc_connection_get_audit_token(xpc_connection_t connection, audit_token_t *token);

// a dictionary, or a reply to original, filled from a format such as "{%string: %value}"
__OSX_AVAILABLE_STARTING(__MAC_10_7, __IPHONE_5_0)
XPC_EXPORT
xpc_object_t
xpc_create_with_format(const char *format, ...);

__OSX_AVAILABLE_STARTING(__MAC_10_7, __IPHONE_5_0)
XPC_EXPORT
xpc_object_t
xpc_create_reply_with_format(xpc_object_t original, const char *format, ...);

#ifdef __cplusplus
}
#endif

#endif

