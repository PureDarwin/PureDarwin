/*
 * PureDarwin: sandbox_check(). With no operation it asks Sandbox.kext whether the
 * process has a profile (1) or not (0), which is how sandboxed processes confirm
 * their own sandbox took (Chrome CHECKs it). Named Mach lookups also query the
 * policy. sandbox_init() lives in src/Libraries/libsandbox.
 */
#include <errno.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "sandbox.h"

extern int __mac_syscall(const char *policy, int call, void *arg);

// Sandbox.kext's check call: { int64 *result, pid, operation or 0, filter type, filter arg, flags }
#define PD_SB_POLICY "Sandbox"
#define PD_SB_CALL_CHECK 2

static int
pd_sandbox_is_sandboxed(pid_t pid)
{
    int64_t answer = 0;
    uint64_t args[6] = { (uint64_t)(uintptr_t)&answer, (uint64_t)pid, 0, 0, 0, 0 };

    if (__mac_syscall(PD_SB_POLICY, PD_SB_CALL_CHECK, args) != 0)
        return 0;
    return answer != 0;
}

int
sandbox_check(pid_t pid, const char *operation, sandbox_filter_type_t type, ...)
{
    if (operation == NULL)
        return pd_sandbox_is_sandboxed(pid);
    if (strcmp(operation, "mach-lookup") != 0 ||
        (type != SANDBOX_FILTER_GLOBAL_NAME && type != SANDBOX_FILTER_LOCAL_NAME))
        return 0;

    va_list arguments;
    va_start(arguments, type);
    const char *service = va_arg(arguments, const char *);
    va_end(arguments);

    uint64_t answer = 0;
    uint64_t args[6] = { (uintptr_t)&answer, (uint64_t)pid, (uintptr_t)operation,
                        (uint64_t)type, (uintptr_t)service, 0 };
    if (__mac_syscall(PD_SB_POLICY, PD_SB_CALL_CHECK, args) != 0)
        return errno == ENOPOLICY ? 0 : 1;
    return answer != 0;
}

/*
 * Per-audit-token variant, used by notifyd's pathwatch.c and by
 * diskarbitrationd's DAServer.c to ask whether a client may mount at a path.
 * Same answers as sandbox_check() above.
 */
int
sandbox_check_by_audit_token(audit_token_t audit, const char *operation,
                             sandbox_filter_type_t type, ...)
{
    (void)type;
    // the pid sits in the token's sixth word
    if (operation == NULL)
        return pd_sandbox_is_sandboxed((pid_t)audit.val[5]);
    return 0;
}
