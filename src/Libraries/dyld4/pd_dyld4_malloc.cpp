// pd_dyld4_malloc.cpp - malloc for the libc and libc++abi pieces linked into dyld, served by dyld's own allocator
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Apple's dyld links variants of libc that do not allocate. PureDarwin's libc
// archives (vasprintf, the gdtoa and xprintf tables) and libc++abi's demangler
// do, and the libsystem_kernel member that otherwise answers malloc forwards to
// a table only libSystem fills.
#include <string.h>
#include "Allocator.h"

extern "C" void* malloc(size_t size)
{
    return lsl::MemoryManager::defaultAllocator().malloc(size ? size : 1);
}

extern "C" void free(void* ptr)
{
    if ( ptr != nullptr )
        lsl::MemoryManager::defaultAllocator().free(ptr);
}

extern "C" void* realloc(void* ptr, size_t size)
{
    if ( ptr == nullptr )
        return malloc(size);
    if ( size == 0 ) {
        free(ptr);
        return nullptr;
    }
    lsl::Allocator& a = lsl::MemoryManager::defaultAllocator();
    if ( a.realloc(ptr, size) )
        return ptr;
    void* fresh = a.malloc(size);
    if ( fresh == nullptr )
        return nullptr;
    uint64_t old = lsl::Allocator::size(ptr);
    memcpy(fresh, ptr, old < size ? old : size);
    a.free(ptr);
    return fresh;
}
