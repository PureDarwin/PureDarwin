// pd_host_darwin_calls.h - Darwin calls dyld's syscall table names, declared so the table builds, never called on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_DARWIN_CALLS_H
#define PD_HOST_DARWIN_CALLS_H
#include <mach/mach.h>
#ifdef __cplusplus
extern "C" {
#endif
int proc_regionfilename(int pid, uint64_t address, void *buffer, uint32_t buffersize);
kern_return_t mach_port_insert_right(...);
kern_return_t mach_port_allocate(...);
kern_return_t mach_port_construct(...);
kern_return_t mach_port_destruct(...);
mach_msg_return_t mach_msg(...);
void mach_msg_destroy(mach_msg_header_t *msg);
void abort_with_payload(uint32_t ns, uint64_t code, void *payload, uint32_t size, const char *reason, uint64_t flags) __attribute__((noreturn));
kern_return_t task_register_dyld_image_infos(...);
kern_return_t task_unregister_dyld_image_infos(...);
kern_return_t task_get_dyld_image_infos(...);
kern_return_t task_register_dyld_shared_cache_image_info(...);
kern_return_t task_register_dyld_set_dyld_state(...);
kern_return_t task_register_dyld_get_process_state(...);
kern_return_t task_info(...);
kern_return_t thread_info(...);
int amfi_check_dyld_policy_self(uint64_t input_flags, uint64_t *output_flags);
int getattrlistbulk(int fd, void *alist, void *buf, size_t size, uint64_t options);
int getattrlist(const char *path, void *alist, void *buf, size_t size, unsigned int options);
int getfsstat(struct statfs *buf, int bufsize, int flags);
int openbyid_np(void *fsid, void *objid, int flags);
int pthread_key_init_np(int key, void (*destructor)(void *));
#ifdef __cplusplus
}
#endif
#endif
