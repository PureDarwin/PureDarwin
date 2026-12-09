/*
 * pd_cdsa_modules.c - entry points of the CSSM add-in modules that are not built
 *
 * CSSM's static module table names the Apple plug-ins and the MDS installer. Those that
 * are vendored but not built (apple_csp, x509_cl, x509_tp, the keychain data layers, MDS) answer
 * that the module cannot be loaded.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */
#include <stdint.h>
#include <stddef.h>
#include <mach/mach.h>

/* the CDSA objects are built with mach_msg_overwrite renamed to this: libSystem here has no overwrite
   receive, and a plain receive does what the callers need */
mach_msg_return_t pd_mach_msg_overwrite(mach_msg_header_t *msg, mach_msg_option_t option, mach_msg_size_t send_size,
    mach_msg_size_t rcv_size, mach_port_name_t rcv_name, mach_msg_timeout_t timeout, mach_port_name_t notify,
    mach_msg_header_t *rcv_msg, mach_msg_size_t rcv_limit)
{
    (void)rcv_msg; (void)rcv_limit;
    return mach_msg(msg, option, send_size, rcv_size, rcv_name, timeout, notify);
}

#define CSSMERR_ADDIN_LOAD_FAILED ((int32_t)0x80010000 + 0x0102)

#define MODULE(name) \
    int32_t CSSM_SPI_ModuleLoad__##name(void) { return CSSMERR_ADDIN_LOAD_FAILED; } \
    int32_t CSSM_SPI_ModuleUnload__##name(void) { return CSSMERR_ADDIN_LOAD_FAILED; } \
    int32_t CSSM_SPI_ModuleAttach__##name(void) { return CSSMERR_ADDIN_LOAD_FAILED; } \
    int32_t CSSM_SPI_ModuleDetach__##name(void) { return CSSMERR_ADDIN_LOAD_FAILED; }

MODULE(apple_csp)
MODULE(apple_cspdl)
MODULE(apple_file_dl)
MODULE(apple_x509_cl)
MODULE(apple_x509_tp)
MODULE(sd_cspdl)

int32_t MDS_Initialize(void) { return CSSMERR_ADDIN_LOAD_FAILED; }
int32_t MDS_Terminate(void) { return CSSMERR_ADDIN_LOAD_FAILED; }
int32_t MDS_Install(void) { return CSSMERR_ADDIN_LOAD_FAILED; }
int32_t MDS_InstallFile(void) { return CSSMERR_ADDIN_LOAD_FAILED; }
int32_t MDS_RemoveSubservice(void) { return CSSMERR_ADDIN_LOAD_FAILED; }
