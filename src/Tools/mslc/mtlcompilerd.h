// SPDX-License-Identifier: MIT
// the messages between Metal.framework and mtlcompilerd, which compiles Metal source for processes that may not run a compiler
#ifndef MTLCOMPILERD_H
#define MTLCOMPILERD_H

#include <mach/mach.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// the XPC service Metal reaches its compiler through on macOS. Clients look it up as an XPC service, which is the
// name a sandbox profile's xpc-service-name filter lists
#define MTLCOMPILERD_SERVICE "com.apple.MTLCompilerService"

enum {
    MTLCOMPILERD_COMPILE = 0x4d544301,
};

// one out of line buffer: the source, then the macros as #define lines
struct mtlcompilerd_request {
    mach_msg_header_t head;
    mach_msg_body_t body;
    mach_msg_ool_descriptor_t payload;
    uint32_t source_length;
    uint32_t macros_length;
    mach_msg_trailer_t trailer;
};

// the out of line buffer is the metallib when the result is KERN_SUCCESS, else the compiler's messages
struct mtlcompilerd_reply {
    mach_msg_header_t head;
    mach_msg_body_t body;
    mach_msg_ool_descriptor_t data;
    kern_return_t result;
    mach_msg_trailer_t trailer;
};

// mslc writes the section offsets in little-endian order. Check that the entire
// function table and AIR payload survived the file read and Mach transfer.
static inline uint64_t mtlcompilerd_read_u64(const uint8_t *bytes) {
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; i++)
        value |= (uint64_t)bytes[i] << (8 * i);
    return value;
}

static inline int mtlcompilerd_valid_library(const void *data, size_t length) {
    const uint8_t *bytes = (const uint8_t *)data;
    if (!bytes || length < 0x58 || memcmp(bytes, "MTLB", 4) != 0)
        return 0;

    uint64_t list = mtlcompilerd_read_u64(bytes + 0x18);
    uint64_t list_length = mtlcompilerd_read_u64(bytes + 0x20);
    uint64_t air = mtlcompilerd_read_u64(bytes + 0x48);
    uint64_t air_length = mtlcompilerd_read_u64(bytes + 0x50);
    return list >= 0x58 && list <= air && air <= length &&
        list_length >= 4 && list_length <= air - list &&
        air_length > 0 && air_length == length - air;
}

#endif
