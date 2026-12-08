// cv_usb.h - the PDControlVault user client as a cv_transport
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef CV_USB_H
#define CV_USB_H

#include "cv_session.h"

#include <stdint.h>

// opens the PDControlVault service fingerprintd found (root only, once), 0 on success; the
// transport stays valid until cv_usb_close
int cv_usb_open(uint32_t service, struct cv_transport *t);
// set once the device reported that it went away or the queue overflowed
int cv_usb_lost(void);
void cv_usb_close(void);

#endif
