/*
 * securityd_client/cshosting.h - the guest hosting RPC calls, which fail here
 *
 * The cshosting protocol is a MIG interface that code hosts implement. No PureDarwin host does,
 * so a call reports failure and the engine turns that into "not a host".
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#ifndef PD_CSHOSTING_H
#define PD_CSHOSTING_H

#include <mach/mach.h>
#include <stdint.h>

/* the buffer types the MIG interface declares */
typedef uint32_t *GuestChain;
typedef char FilePathOut[1024];
typedef uint8_t HashDataOut[64];
typedef uint8_t *XMLBlobOut;

#define PD_CSHOSTING_CALL(name) \
    static inline kern_return_t cshosting_client_##name(mach_port_t host, ...) { (void)host; return KERN_FAILURE; }

PD_CSHOSTING_CALL(findGuest)
PD_CSHOSTING_CALL(identifyGuest)
PD_CSHOSTING_CALL(guestStatus)
PD_CSHOSTING_CALL(proxyHostingPort)

#endif
