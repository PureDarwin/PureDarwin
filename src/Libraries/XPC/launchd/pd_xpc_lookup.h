// pd_xpc_lookup.h - how launchd tells a libxpc lookup of an XPC service from a plain bootstrap lookup
// SPDX-License-Identifier: MIT

#ifndef PD_XPC_LOOKUP_H
#define PD_XPC_LOOKUP_H

// the flag libxpc sets on bootstrap_look_up2 when it looks up an XPC service by name, the same value as libxpc's
// PD_XPC_LOOKUP_FLAG in xpc_internal.h
#define BOOTSTRAP_XPC_SERVICE (1 << 8)

// the sandbox_check filter type of such a lookup, which xpc-service-name and xpc-service-name-regex rules match
#define SANDBOX_FILTER_XPC_SERVICE_NAME ((sandbox_filter_type_t)12)

#endif
