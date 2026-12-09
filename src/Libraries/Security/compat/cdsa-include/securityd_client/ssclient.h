/*
 * securityd_client/ssclient.h - the securityd client, of which code signing asks for a process's hosting port
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#ifndef PD_SSCLIENT_H
#define PD_SSCLIENT_H

#include <mach/mach.h>
#include <sys/types.h>

namespace Security {
namespace SecurityServer {

class ClientSession {
public:
    mach_port_t hostingPort(pid_t pid) { (void)pid; return MACH_PORT_NULL; }
};

}
}

#endif
