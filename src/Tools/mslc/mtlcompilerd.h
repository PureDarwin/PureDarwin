// SPDX-License-Identifier: MIT
// the messages between Metal.framework and mtlcompilerd, which compiles Metal source for processes that may not run a compiler
#ifndef MTLCOMPILERD_H
#define MTLCOMPILERD_H

#include <mach/mach.h>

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

#endif
