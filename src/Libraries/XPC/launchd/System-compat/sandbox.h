#ifndef _PD_SANDBOX_COMPAT_H_
#define _PD_SANDBOX_COMPAT_H_

#include <sys/types.h>

typedef int sandbox_filter_type_t;

#define SANDBOX_FILTER_NONE        ((sandbox_filter_type_t)0)
#define SANDBOX_FILTER_PATH        ((sandbox_filter_type_t)1)
#define SANDBOX_FILTER_GLOBAL_NAME ((sandbox_filter_type_t)2)
#define SANDBOX_FILTER_LOCAL_NAME  ((sandbox_filter_type_t)3)

int sandbox_check(pid_t pid, const char *operation, sandbox_filter_type_t type, ...);

/* notifyd's pathwatch.c: real per-audit-token sandbox check variant. */
#include <mach/message.h>
/*
 * Flags are ORed into the filter type, so they sit above its low 16 bits, which the
 * check strips off (pd_sandbox_check.c). Neither changes an answer here. NO_REPORT is the
 * value Security's compat header uses, ALLOW_APPROVAL (diskarbitrationd) is a distinct
 * bit, not a verified copy of Apple's value.
 */
#define SANDBOX_CHECK_NO_REPORT 0x40000000
#define SANDBOX_CHECK_ALLOW_APPROVAL 0x00010000
int sandbox_check_by_audit_token(audit_token_t audit, const char *operation, sandbox_filter_type_t type, ...);

/*
 * Chain to the SDK's sandbox.h (src/Libraries/libsandbox) for sandbox_init().
 * Targets built -nostdinc (configd) have no later sandbox.h on the path, so
 * they get the same declaration here.
 */
#if __has_include_next(<sandbox.h>)
#include_next <sandbox.h>
#else
int sandbox_init(const char *profile, unsigned long flags, char **errorbuf);
#endif

#endif /* _PD_SANDBOX_COMPAT_H_ */
