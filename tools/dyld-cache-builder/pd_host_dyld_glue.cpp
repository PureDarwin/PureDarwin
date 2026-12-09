// pd_host_dyld_glue.cpp - definitions the published dyld-1335 sources declare and leave out, and libdyld calls the builder names
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <limits.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include <span>

#include "ChainedFixups.h"

#undef fcntl

// every pointer format the builder writes overrides it
mach_o::Error mach_o::ChainedFixups::PointerFormat::writeChainEntry(const Fixup& fixup, const void* nextLoc, uint64_t preferedLoadAddress,
                                                                    std::span<const MappedSegment*>) const
{
    (void)fixup;
    (void)nextLoc;
    (void)preferedLoadAddress;
    return mach_o::Error("chained fixup format cannot write chain entries");
}

// the Swift prespecialized dylib needs ld, PureDarwin caches have no Swift
const char* ldMakeDylibFromJSON(std::span<const char> jsonData, std::span<const char*> dylibList, const char* outputPath)
{
    (void)jsonData;
    (void)dylibList;
    (void)outputPath;
    return "no shared cache linker on this host";
}

// the builder runs outside any shared cache
extern "C" const void* _dyld_get_shared_cache_range(size_t* length)
{
    *length = 0;
    return nullptr;
}

extern "C" int _NSGetExecutablePath(char* buf, uint32_t* bufsize)
{
    ssize_t n = readlink("/proc/self/exe", buf, *bufsize);
    if ( n < 0 || (uint32_t)n >= *bufsize ) {
        *bufsize = PATH_MAX;
        return -1;
    }
    buf[n] = '\0';
    return 0;
}

extern "C" ssize_t __sendto(int fd, const void* buf, size_t len, int flags, const struct sockaddr* addr, socklen_t addrlen)
{
    return sendto(fd, buf, len, flags, addr, addrlen);
}

extern "C" kern_return_t task_info(...)
{
    return KERN_FAILURE;
}

// the builder and the cache tool run as no particular platform's process
extern "C" uint32_t dyld_get_active_platform(void)
{
    return 0;
}
