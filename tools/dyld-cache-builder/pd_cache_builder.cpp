// pd_cache_builder.cpp - builds a dyld shared cache from a PureDarwin root on a Linux host, through dyld-1335's MRM builder API
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <string>
#include <vector>

#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#include <mach-o/fat.h>
#include <mach-o/loader.h>

#include "mrm_shared_cache_builder.h"

#undef fcntl

static const char* sRoot;
static size_t sRootLen;
static MRMSharedCacheBuilder* sBuilder;
static bool sVerbose;
static int sDylibs;
static int sSymlinks;

// the directories a dylib in the cache can come from
static const char* const sSearchDirs[] = {
    "/usr/lib",
    "/System/Library/Frameworks",
    "/System/Library/PrivateFrameworks",
    "/System/iOSSupport",
};

static void usage()
{
    fprintf(stderr, "usage: pd-cache-builder -root <dir> -output <dir> [-arch x86_64] [-exclude <install path>]... [-verbose]\n");
    exit(2);
}

// a thin x86_64 dylib, or a fat file with an x86_64 slice the builder picks out
static bool isDylib(const uint8_t* p, size_t size)
{
    if ( size < sizeof(mach_header_64) )
        return false;
    uint32_t magic = *(const uint32_t*)p;
    if ( magic == MH_MAGIC_64 )
        return ((const mach_header_64*)p)->filetype == MH_DYLIB;
    if ( magic == FAT_CIGAM ) {
        const fat_header* fh = (const fat_header*)p;
        uint32_t n = __builtin_bswap32(fh->nfat_arch);
        const fat_arch* fa = (const fat_arch*)(fh + 1);
        for ( uint32_t i = 0; i != n && (uint8_t*)&fa[i + 1] <= p + size; ++i ) {
            uint64_t off = __builtin_bswap32(fa[i].offset);
            if ( off + sizeof(mach_header_64) <= size && *(const uint32_t*)(p + off) == MH_MAGIC_64 )
                return ((const mach_header_64*)(p + off))->filetype == MH_DYLIB;
        }
    }
    return false;
}

static std::vector<std::string> sExcludes;

static bool excluded(const char* path)
{
    for ( const std::string& e : sExcludes ) {
        if ( e == path )
            return true;
    }
    return false;
}

static int visit(const char* fpath, const struct stat* sb, int type, struct FTW* ftw)
{
    (void)ftw;
    const char* path = fpath + sRootLen;
    if ( excluded(path) )
        return 0;
    if ( type == FTW_SL ) {
        char target[PATH_MAX];
        ssize_t n = readlink(fpath, target, sizeof(target) - 1);
        if ( n <= 0 )
            return 0;
        target[n] = '\0';
        if ( !addSymlink(sBuilder, path, target) )
            fprintf(stderr, "pd-cache-builder: could not add symlink %s\n", path);
        ++sSymlinks;
        return 0;
    }
    if ( type != FTW_F || !S_ISREG(sb->st_mode) || sb->st_size < (off_t)sizeof(mach_header_64) )
        return 0;
    int fd = open(fpath, O_RDONLY);
    if ( fd < 0 )
        return 0;
    uint32_t magic = 0;
    if ( pread(fd, &magic, 4, 0) != 4 || (magic != MH_MAGIC_64 && magic != FAT_CIGAM) ) {
        close(fd);
        return 0;
    }
    // the builder owns the buffer until destroySharedCacheBuilder, it may write to it
    void* p = mmap(nullptr, (size_t)sb->st_size, PROT_READ | PROT_WRITE, MAP_PRIVATE, fd, 0);
    close(fd);
    if ( p == MAP_FAILED )
        return 0;
    if ( !isDylib((const uint8_t*)p, (size_t)sb->st_size) ) {
        munmap(p, (size_t)sb->st_size);
        return 0;
    }
    if ( sVerbose )
        fprintf(stderr, "pd-cache-builder: adding %s\n", path);
    if ( !addOnDiskFile(sBuilder, path, (uint8_t*)p, (uint64_t)sb->st_size, NoFlags, (uint64_t)sb->st_ino, (uint64_t)sb->st_mtime) )
        fprintf(stderr, "pd-cache-builder: could not add %s\n", path);
    ++sDylibs;
    return 0;
}

static bool writeFile(const std::string& outDir, const char* path, const uint8_t* data, uint64_t size)
{
    std::string full = outDir + path;
    if ( mkdir(outDir.c_str(), 0755) != 0 && errno != EEXIST ) {
        fprintf(stderr, "pd-cache-builder: mkdir %s: %s\n", outDir.c_str(), strerror(errno));
        return false;
    }
    for ( size_t i = outDir.size() + 1; (i = full.find('/', i)) != std::string::npos; ++i ) {
        std::string dir = full.substr(0, i);
        if ( mkdir(dir.c_str(), 0755) != 0 && errno != EEXIST ) {
            fprintf(stderr, "pd-cache-builder: mkdir %s: %s\n", dir.c_str(), strerror(errno));
            return false;
        }
    }
    int fd = open(full.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if ( fd < 0 ) {
        fprintf(stderr, "pd-cache-builder: open %s: %s\n", full.c_str(), strerror(errno));
        return false;
    }
    uint64_t done = 0;
    while ( done < size ) {
        ssize_t n = write(fd, data + done, (size_t)(size - done));
        if ( n <= 0 ) {
            fprintf(stderr, "pd-cache-builder: write %s: %s\n", full.c_str(), strerror(errno));
            close(fd);
            return false;
        }
        done += (uint64_t)n;
    }
    close(fd);
    return true;
}

int main(int argc, const char* argv[])
{
    const char* outDir = nullptr;
    const char* arch = "x86_64";
    for ( int i = 1; i < argc; ++i ) {
        if ( strcmp(argv[i], "-root") == 0 && i + 1 < argc )
            sRoot = argv[++i];
        else if ( strcmp(argv[i], "-output") == 0 && i + 1 < argc )
            outDir = argv[++i];
        else if ( strcmp(argv[i], "-arch") == 0 && i + 1 < argc )
            arch = argv[++i];
        else if ( strcmp(argv[i], "-exclude") == 0 && i + 1 < argc )
            sExcludes.push_back(argv[++i]);
        else if ( strcmp(argv[i], "-verbose") == 0 )
            sVerbose = true;
        else
            usage();
    }
    if ( sRoot == nullptr || outDir == nullptr )
        usage();
    sRootLen = strlen(sRoot);
    while ( sRootLen > 1 && sRoot[sRootLen - 1] == '/' )
        --sRootLen;

    const char* archs[] = { arch };
    BuildOptions_v3 options = {};
    options.version = 3;
    options.updateName = "PureDarwin";
    options.deviceName = "PureDarwin";
    options.disposition = Customer;
    options.platform = macOS;
    options.archs = archs;
    options.numArchs = 1;
    options.verboseDiagnostics = sVerbose;
    // a cache built for the root it was made from, dylibs stay on disk next to it
    options.isLocallyBuiltCache = true;
    options.filesRemovedFromDisk = false;
    options.timePasses = sVerbose;
    options.printStats = sVerbose;
    sBuilder = createSharedCacheBuilder((const BuildOptions_v1*)&options);

    for ( const char* dir : sSearchDirs ) {
        std::string full = std::string(sRoot, sRootLen) + dir;
        struct stat sb;
        if ( lstat(full.c_str(), &sb) == 0 )
            nftw(full.c_str(), visit, 64, FTW_PHYS);
    }
    fprintf(stderr, "pd-cache-builder: %d dylibs, %d symlinks\n", sDylibs, sSymlinks);

    bool ok = runSharedCacheBuilder(sBuilder);

    uint64_t errorCount = 0;
    const char* const* errors = getErrors(sBuilder, &errorCount);
    for ( uint64_t i = 0; i != errorCount; ++i )
        fprintf(stderr, "pd-cache-builder: error: %s\n", errors[i]);

    uint64_t cacheCount = 0;
    const CacheResult* const* caches = getCacheResults(sBuilder, &cacheCount);
    for ( uint64_t i = 0; i != cacheCount; ++i ) {
        const CacheResult* r = caches[i];
        for ( uint64_t w = 0; w != r->numWarnings; ++w )
            fprintf(stderr, "pd-cache-builder: %s: warning: %s\n", r->loggingPrefix, r->warnings[w]);
        for ( uint64_t e = 0; e != r->numErrors; ++e )
            fprintf(stderr, "pd-cache-builder: %s: error: %s\n", r->loggingPrefix, r->errors[e]);
        if ( r->uuidString != nullptr )
            fprintf(stderr, "pd-cache-builder: %s: uuid %s\n", r->loggingPrefix, r->uuidString);
    }

    uint64_t fileCount = 0;
    const FileResult* const* files = getFileResults(sBuilder, &fileCount);
    int written = 0;
    for ( uint64_t i = 0; i != fileCount; ++i ) {
        const FileResult_v1* f = (const FileResult_v1*)files[i];
        if ( f->behavior != AddFile || f->data == nullptr )
            continue;
        if ( !writeFile(outDir, f->path, f->data, f->size) )
            ok = false;
        else
            fprintf(stderr, "pd-cache-builder: wrote %s (%llu bytes)\n", f->path, (unsigned long long)f->size);
        ++written;
    }
    destroySharedCacheBuilder(sBuilder);
    if ( written == 0 )
        ok = false;
    return ok ? 0 : 1;
}
