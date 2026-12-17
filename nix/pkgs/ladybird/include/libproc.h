#pragma once
#include_next <libproc.h>
#include <mach/message.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
extern int __proc_info(int callnum, int pid, uint32_t flavor, uint64_t arg, void *buffer, int buffersize);
static inline int proc_signal_with_audittoken(audit_token_t *audittoken, int sig) {
    return __proc_info(0x11, 0, (uint32_t)sig, 0, audittoken, (int)sizeof(audit_token_t));
}
#ifdef __cplusplus
}
#endif
