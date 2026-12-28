// pdauthd.h - where pdauthd listens and the dialog it runs, see pdauthd.c
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDAUTHD_H
#define PDAUTHD_H

// the Security framework speaks the same protocol on its own, compat/pd_security_unvendored.c
#define PDAUTH_SOCKET "/var/run/pdauthd.sock"
#define PDAUTH_HANDLE_LEN 32
// started by pdauthd only, as its own user: SecurityAgent <attempt> <program> <right>...
#define PDAUTH_AGENT "/System/Library/CoreServices/SecurityAgent.app/Contents/MacOS/SecurityAgent"
// the account the dialog runs as, uid 92 in the image, as macOS's _securityagent
#define PDAUTH_AGENT_USER "_securityagent"
#define PDAUTH_AGENT_UID 92
#define PDAUTH_AGENT_GID 92
// 1 when that uid belongs to that account and to nobody else
int pdauth_agent_account_ok(void);

#endif
