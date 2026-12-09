/*
 * pd_cdsa_prefix.h - what Apple's CDSA C++ sources expect their prefix header to bring in
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#ifdef __cplusplus
#include <Availability.h>
#include <os/availability.h>
#include <mach/mach.h>
#include <mach/mach_error.h>
#include <stdint.h>
#endif

#ifdef __cplusplus
/* Apple's Security.h pulls these in, ours is a smaller umbrella */
#include <Security/cssm.h>
#include <Security/oidsalg.h>
#include <Security/oidsattr.h>
#include <Security/oidscert.h>
#include <Security/oidscrl.h>
#include <Security/CodeSigning.h>
#include <stdlib.h>
#include <string.h>

/*
 * Two libsystem calls of Apple's that AtomicFile.cpp uses and PureDarwin does not carry.
 * There is no sandbox here to ask, and a unique name is all the temporary file needs.
 */
typedef enum { SANDBOX_FILTER_NONE = 0, SANDBOX_FILTER_PATH = 1 } sandbox_filter_type;
#define SANDBOX_CHECK_NO_REPORT 0x40000000

static inline int sandbox_check(int pid, const char *op, sandbox_filter_type type, ...)
{
    (void)pid; (void)op; (void)type;
    return 0;
}

#include <unistd.h>
#include <limits.h>
#define getwd(buf) getcwd((buf), PATH_MAX)

static inline char *_amkrtemp(const char *path)
{
    static const char alphabet[] = "abcdefghijklmnopqrstuvwxyz0123456789";
    size_t n = strlen(path);
    char *out = (char *)malloc(n + 10);

    if (out == NULL)
        return NULL;
    memcpy(out, path, n);
    out[n] = '.';
    for (size_t i = 0; i < 8; i++)
        out[n + 1 + i] = alphabet[arc4random_uniform(sizeof(alphabet) - 1)];
    out[n + 9] = 0;
    return out;
}
#endif
