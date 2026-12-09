// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * PureDarwin: sandbox_check(). With no operation it asks Sandbox.kext whether the
 * process has a profile (1) or not (0), which is how sandboxed processes confirm
 * their own sandbox took (Chrome CHECKs it). Named operations query the policy. sandbox_init() lives in src/Libraries/libsandbox.
 */
#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "sandbox.h"
#include "pd_xpc_lookup.h"

#if PD_SANDBOX_CHECK_IN_LAUNCHD
// launchd runtime.c: the audit token of the request being served. libSystem builds this file too,
// without it (src/Libraries/libSystem/stub)
extern audit_token_t *runtime_get_caller_token(void);
#endif

extern int __mac_syscall(const char *policy, int call, void *arg);

// Sandbox.kext's check call: { int64 *result, pid, operation or 0, filter type, filter arg, flags
// [, pid version] }, see SB_CALL_APPLE_CHECK in libsandbox/sandbox_profile.h
#define PD_SB_POLICY "Sandbox"
#define PD_SB_CALL_CHECK 2
#define PD_SB_CHECK_PIDVERSION 0x00000001u
#define PD_SB_CHECK_BY_REFERENCE 0x80000000u
#define PD_SB_TYPE_MASK 0x0000ffffu

static int
pd_sandbox_is_sandboxed(pid_t pid)
{
    int64_t answer = 0;
    uint64_t args[6] = { (uint64_t)(uintptr_t)&answer, (uint64_t)pid, 0, 0, 0, 0 };

    if (__mac_syscall(PD_SB_POLICY, PD_SB_CALL_CHECK, args) != 0)
        return 0;
    return answer != 0;
}

// Asks Sandbox.kext about one operation. A path or service name filter passes its string; other filters
// pass nothing and the kext decides by the operation alone. 1 is a deny.
//
// The caller's flags (SANDBOX_CHECK_NO_REPORT and the like) come ORed into the type: the type is the
// low 16 bits, the flags go in their own word. None of them changes the answer here, and the top bit
// never reaches the kext as its by-reference flag, this shim has no by-reference form.
// pidversion: the requester's pid version from its audit token, -1 when unknown.
static int
pd_sandbox_check_op(pid_t pid, int64_t pidversion, const char *operation, sandbox_filter_type_t type_flags,
                    va_list arguments)
{
    const char *arg = NULL;
    uint32_t type = (uint32_t)type_flags & PD_SB_TYPE_MASK;
    uint32_t flags = ((uint32_t)type_flags & ~PD_SB_TYPE_MASK) & ~PD_SB_CHECK_BY_REFERENCE;

    if (operation == NULL && pidversion < 0)
        return pd_sandbox_is_sandboxed(pid);
    if (operation != NULL && (type == SANDBOX_FILTER_PATH || type == SANDBOX_FILTER_GLOBAL_NAME ||
        type == SANDBOX_FILTER_LOCAL_NAME || type == SANDBOX_FILTER_XPC_SERVICE_NAME))
        arg = va_arg(arguments, const char *);
    else
        type = SANDBOX_FILTER_NONE;
    if (pidversion >= 0)
        flags |= PD_SB_CHECK_PIDVERSION;

    uint64_t answer = 0;
    uint64_t args[7] = { (uintptr_t)&answer, (uint64_t)pid, (uintptr_t)operation,
                        (uint64_t)type, (uintptr_t)arg, flags, (uint64_t)(pidversion >= 0 ? pidversion : 0) };
    // no Sandbox policy to ask (no kext, or pdlinux: ENOSYS) is an unsandboxed process, other errors refuse
    if (__mac_syscall(PD_SB_POLICY, PD_SB_CALL_CHECK, args) != 0)
        return errno == ENOPOLICY || errno == ENOSYS ? 0 : 1;
    return answer != 0;
}

/*
 * Every operation goes to the kext, which fails closed: a process under a deny-default profile is
 * refused whatever the profile has no rule for (launchd's job-creation, mach-per-user-lookup ...).
 */
//
// launchd asks about the sender of the request it is serving (ldc->pid): that sender's audit token
// carries its pid version, which the kext then requires, so a pid reused after the sender exited
// does not stand in for it.
int
sandbox_check(pid_t pid, const char *operation, sandbox_filter_type_t type, ...)
{
    va_list arguments;
    int64_t pidversion = -1;
#if PD_SANDBOX_CHECK_IN_LAUNCHD
    audit_token_t *caller = runtime_get_caller_token();

    if (pid != 0 && caller != NULL && (pid_t)caller->val[5] == pid)
        pidversion = caller->val[7];
#endif
    va_start(arguments, type);
    int result = pd_sandbox_check_op(pid, pidversion, operation, type, arguments);
    va_end(arguments);
    return result;
}

/*
 * Per-audit-token variant, used by notifyd's pathwatch.c and by
 * diskarbitrationd's DAServer.c to ask whether a client may mount at a path.
 * Same answers as sandbox_check() above; the pid sits in the token's sixth word.
 */
int
sandbox_check_by_audit_token(audit_token_t audit, const char *operation,
                             sandbox_filter_type_t type, ...)
{
    va_list arguments;
    va_start(arguments, type);
    int result = pd_sandbox_check_op((pid_t)audit.val[5], audit.val[7], operation, type, arguments);
    va_end(arguments);
    return result;
}
