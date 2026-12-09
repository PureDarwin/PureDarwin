// mach.h - the few Mach VM calls and types the cache builder uses, over mmap on the Linux host
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_HOST_MACH_H
#define PD_HOST_MACH_H
#include <stdint.h>
#include <stddef.h>
#include <sys/mman.h>
#include <mach/machine.h>
#include <mach/vm_prot.h>

typedef int kern_return_t;
typedef unsigned int mach_port_t;
typedef mach_port_t task_t;
typedef mach_port_t vm_map_t;
typedef mach_port_t task_read_t;
typedef uintptr_t vm_address_t;
typedef uintptr_t vm_offset_t;
typedef uintptr_t vm_size_t;
typedef uint64_t mach_vm_address_t;
typedef uint64_t mach_vm_size_t;
typedef uint64_t mach_vm_offset_t;
typedef unsigned int natural_t;
typedef int integer_t;
typedef natural_t mach_msg_type_number_t;
typedef int boolean_t;

typedef mach_port_t *mach_port_name_array_t;
typedef mach_port_t mach_port_name_t;
typedef int mach_msg_option_t;
typedef unsigned int mach_msg_size_t;
typedef unsigned int mach_msg_timeout_t;
typedef unsigned int mach_msg_bits_t;
typedef int mach_msg_id_t;
typedef int mach_msg_return_t;
typedef struct {
    mach_msg_bits_t msgh_bits;
    mach_msg_size_t msgh_size;
    mach_port_t msgh_remote_port;
    mach_port_t msgh_local_port;
    mach_port_name_t msgh_voucher_port;
    mach_msg_id_t msgh_id;
} mach_msg_header_t;

typedef mach_port_t vm_map_read_t;
typedef mach_port_t memory_object_t;
typedef unsigned int vm_inherit_t;
#define MEMORY_OBJECT_NULL 0
#define VM_INHERIT_DEFAULT 1
#define KERN_SUCCESS 0
#define KERN_INVALID_ADDRESS 1
#define KERN_NO_SPACE 3
#define KERN_FAILURE 5
#define MACH_PORT_NULL 0
#define TASK_NULL 0
#define VM_FLAGS_FIXED 0x0000
#define VM_FLAGS_ANYWHERE 0x0001
#define VM_FLAGS_OVERWRITE 0x4000
#define VM_FLAGS_PURGABLE 0x0002
#define VM_MAKE_TAG(t) ((t) << 24)
#define VM_MEMORY_DYLD 60
#define VM_MEMORY_DYLD_MALLOC 61
#define VM_MEMORY_SHARED_PMAP 32
#define PAGE_SIZE 4096
#define PAGE_MASK (PAGE_SIZE - 1)
#define vm_page_size ((vm_size_t)4096)
#define vm_page_mask ((vm_size_t)4095)

#define round_page(x) (((uintptr_t)(x) + PAGE_MASK) & ~(uintptr_t)PAGE_MASK)
#define trunc_page(x) ((uintptr_t)(x) & ~(uintptr_t)PAGE_MASK)

static inline mach_port_t mach_task_self(void) { return 1; }

static inline kern_return_t pd_host_vm_allocate(uint64_t *addr, uint64_t size, int flags)
{
    int mflags = MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE;
    void *hint = 0;
    if ( !(flags & VM_FLAGS_ANYWHERE) ) {
        hint = (void *)(uintptr_t)*addr;
        mflags |= MAP_FIXED_NOREPLACE;
    }
    void *p = mmap(hint, (size_t)size, PROT_READ | PROT_WRITE, mflags, -1, 0);
    if ( p == MAP_FAILED )
        return KERN_NO_SPACE;
    *addr = (uint64_t)(uintptr_t)p;
    return KERN_SUCCESS;
}

static inline kern_return_t vm_allocate(vm_map_t t, vm_address_t *addr, vm_size_t size, int flags)
{
    (void)t;
    uint64_t a = *addr;
    kern_return_t kr = pd_host_vm_allocate(&a, size, flags);
    *addr = (vm_address_t)a;
    return kr;
}

static inline kern_return_t mach_vm_allocate(vm_map_t t, mach_vm_address_t *addr, mach_vm_size_t size, int flags)
{
    (void)t;
    return pd_host_vm_allocate(addr, size, flags);
}

static inline kern_return_t vm_deallocate(vm_map_t t, vm_address_t addr, vm_size_t size)
{
    (void)t;
    return munmap((void *)addr, size) == 0 ? KERN_SUCCESS : KERN_INVALID_ADDRESS;
}

static inline kern_return_t mach_vm_deallocate(vm_map_t t, mach_vm_address_t addr, mach_vm_size_t size)
{
    (void)t;
    return munmap((void *)(uintptr_t)addr, (size_t)size) == 0 ? KERN_SUCCESS : KERN_INVALID_ADDRESS;
}

static inline kern_return_t vm_protect(vm_map_t t, vm_address_t addr, vm_size_t size, boolean_t setMax, vm_prot_t prot)
{
    (void)t; (void)setMax;
    return mprotect((void *)addr, size, prot & 7) == 0 ? KERN_SUCCESS : KERN_FAILURE;
}

static inline kern_return_t mach_vm_protect(vm_map_t t, mach_vm_address_t addr, mach_vm_size_t size, boolean_t setMax, vm_prot_t prot)
{
    return vm_protect(t, (vm_address_t)addr, (vm_size_t)size, setMax, prot);
}

static inline const char *mach_error_string(kern_return_t kr) { (void)kr; return "mach error"; }
static inline kern_return_t mach_vm_map(vm_map_t t, mach_vm_address_t *addr, mach_vm_size_t size, mach_vm_offset_t mask,
                                        int flags, memory_object_t obj, uint64_t off, boolean_t copy,
                                        vm_prot_t cur, vm_prot_t max, vm_inherit_t inh)
{
    (void)t; (void)mask; (void)obj; (void)off; (void)copy; (void)cur; (void)max; (void)inh;
    return pd_host_vm_allocate(addr, size, flags);
}
#endif
