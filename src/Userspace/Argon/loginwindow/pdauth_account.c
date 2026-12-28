// pdauth_account.c - the account the system's dialogs run as, for pdauthd and loginwindow
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "pdaccounts.h"
#include "pdauthd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// an update leaves the agent's account out where its id is taken already, then the id is somebody else's
int
pdauth_agent_account_ok(void)
{
	static const char *const files[] = { "/etc/passwd", PDA_INDEX };
	int found = 0, other = 0;

	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		FILE *f = fopen(files[i], "re");
		char *line = NULL;
		size_t cap = 0;
		if (f == NULL)
			continue;
		while (getline(&line, &cap, f) > 0) {
			char *rest = line, *name = strsep(&rest, ":");
			strsep(&rest, ":");
			char *uid = strsep(&rest, ":"), *gid = strsep(&rest, ":");
			if (name[0] == '#' || uid == NULL || gid == NULL || atoi(uid) != PDAUTH_AGENT_UID)
				continue;
			if (strcmp(name, PDAUTH_AGENT_USER) == 0 && atoi(gid) == PDAUTH_AGENT_GID)
				found = 1;
			else
				other = 1;
		}
		free(line);
		fclose(f);
	}
	return found && !other;
}
