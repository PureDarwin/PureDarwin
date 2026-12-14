// pdsys.h - ask an administrator, then have the root settings helper change one system-wide setting
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// A user cannot write /Library/Preferences. Settings asks for the "org.puredarwin.settings.system" right through
// Authorization (pdauthd and the SecurityAgent dialog, never a password in this process), then starts the relay in
// the helper app, which reaches the service launchd runs as root. The service checks the authorization itself and
// sets only the keys of its own table (settings-service.c), each value checked. Returns 0 or an errno: ECANCELED
// when the dialog was cancelled, EAUTH when the authorization was refused, EPERM for a file or key the service does
// not change, EINVAL for a value it does not take, ENXIO when the helper could not be started.

#ifndef PDSYS_H
#define PDSYS_H

#define PDSYS_RIGHT "org.puredarwin.settings.system"
#define PDSYS_SERVICE "org.puredarwin.settings.system"
#define PDSYS_TOOL "/Applications/.PDSettings.app/Contents/MacOS/pdsettings"

int pdsys_set(const char *file, const char *key, const char *value);
// the same with a name and password in the environment, which pdauthd takes only from a root caller (tests)
int pdsys_set_as(const char *file, const char *key, const char *value, const char *user, const char *password);

#endif
