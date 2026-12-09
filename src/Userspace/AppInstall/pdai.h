// pdai.h - ask an administrator, then have the root install helper copy into or remove from /Applications
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A user cannot write /Applications (root:admin 0755). The program that wants to (Finder, xip, Archive Utility)
// opens a session: that asks for the "org.puredarwin.appinstall.modify" right through Authorization (pdauthd and
// the SecurityAgent dialog, never a password in this process), then starts the relay in the helper app, which
// reaches the helper service launchd runs as root. The service checks the authorization itself and does only the
// two operations below, inside /Applications. All calls return 0 or an errno: ECANCELED when the dialog was
// cancelled, EAUTH when the authorization was refused, ENXIO when the helper could not be started.

#ifndef PDAI_H
#define PDAI_H

#include <stddef.h>

#define PDAI_RIGHT "org.puredarwin.appinstall.modify"
#define PDAI_ROOT "/Applications"
#define PDAI_TOOL "/Applications/.PDAppInstall.app/Contents/MacOS/pdappinstall"

typedef struct pdai_session pdai_session;

// whether dir is the protected folder (resolved: symlinks to /Applications count) and the caller cannot write it
int pdai_needs_helper(const char *dir);
// the hidden folder the service builds an item in before it renames it into place, for progress meters
void pdai_temp_path(const char *dest, char *out, size_t len);
// asks for authorization (a dialog when interaction is allowed) and starts the helper
int pdai_open(pdai_session **session);
// the same with a name and password in the environment, which pdauthd takes only from a root caller (tests)
int pdai_open_as(pdai_session **session, const char *user, const char *password);
// copies the bundle at src to dest, which must be /Applications/<Name>.app and not exist yet
int pdai_copy(pdai_session *session, const char *src, const char *dest);
// removes the bundle /Applications/<Name>.app
int pdai_remove(pdai_session *session, const char *path);
void pdai_close(pdai_session *session);

#endif
