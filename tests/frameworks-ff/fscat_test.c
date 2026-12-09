// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <CoreFoundation/CoreFoundation.h>
#include <dlfcn.h>
#include <string.h>
#include <sys/stat.h>
#include "common.h"

// FSCatalogInfo offsets measured on a Mac: nodeFlags 0, dataLogicalSize 108, valence 140, permissions.mode at 56+10
int main(void)
{
    void *h = dlopen("/System/Library/Frameworks/CoreServices.framework/CoreServices", RTLD_NOW);
    int (*mk)(const unsigned char *, void *, unsigned char *) = h ? dlsym(h, "FSPathMakeRef") : NULL;
    int (*get)(const void *, unsigned, void *, void *, void *, void *) = h ? dlsym(h, "FSGetCatalogInfo") : NULL;
    CHECK(mk && get, "FSGetCatalogInfo exists");
    unsigned char ref[80], isDir = 0, info[148];
    struct stat st;
    stat("/etc/passwd", &st);
    CHECK(mk((const unsigned char *)"/etc/passwd", ref, &isDir) == 0, "ref for /etc/passwd");
    unsigned short name[256];
    memset(info, 0xaa, sizeof info);
    CHECK(get(ref, 0x3ffff, info, name, NULL, NULL) == 0, "catalog info");
    unsigned long long dls; memcpy(&dls, info + 108, 8);
    unsigned short mode; memcpy(&mode, info + 56 + 10, 2);
    CHECK(dls == (unsigned long long)st.st_size && (info[0] & 0x10) == 0, "data size %llu and not a directory", dls);
    CHECK(mode == (unsigned short)st.st_mode, "mode %o", mode);
    CHECK(name[0] == 6 && name[1] == 'p', "name is passwd, length %u", name[0]);
    stat("/tmp", &st);
    mk((const unsigned char *)"/tmp", ref, &isDir);
    get(ref, 0x3ffff, info, NULL, NULL, NULL);
    CHECK((info[0] & 0x10) != 0, "a directory has the directory flag");
    DONE("FSGetCatalogInfo");
}
