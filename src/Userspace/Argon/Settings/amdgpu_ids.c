// amdgpu_ids.c - AMD GPU marketing names from libdrm's amdgpu.ids, see amdgpu_ids.h
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The list is libdrm's data (MIT), read where the image installs it. Its rows are "device,\trevision,\tname" in hex,
// after comments (#) and a version line.

#include "amdgpu_ids.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *const places[] = {
	"/share/libdrm/amdgpu.ids",
	"/usr/share/libdrm/amdgpu.ids",
	"/usr/local/share/libdrm/amdgpu.ids",
};

static int
lookup(FILE *f, unsigned device, unsigned revision, char *out, size_t len)
{
	char line[256], any[128] = "";
	int exact = 0, rows = 0, agree = 1;

	while (!exact && fgets(line, sizeof(line), f) != NULL) {
		unsigned d, r;
		int at = 0;
		char *name;
		size_t n;

		if (line[0] == '#' || sscanf(line, "%x , %x ,%n", &d, &r, &at) != 2 || at == 0 || d != device)
			continue;
		name = line + at;
		name += strspn(name, " \t");
		n = strcspn(name, "\r\n");
		name[n] = 0;
		if (n == 0)
			continue;
		if (r == revision) {
			snprintf(out, len, "%s", name);
			exact = 1;
		} else if (rows++ == 0) {
			snprintf(any, sizeof(any), "%s", name);
		} else if (strcmp(any, name) != 0) {
			agree = 0;
		}
	}
	if (!exact && rows > 0 && agree && any[0])
		snprintf(out, len, "%s", any);
	return exact || (rows > 0 && agree && any[0]);
}

int
pd_amdgpu_name(const char *path, unsigned device, unsigned revision, char *out, size_t len)
{
	for (size_t i = 0; path == NULL && i < sizeof(places) / sizeof(places[0]); i++) {
		FILE *f = fopen(places[i], "r");

		if (f != NULL) {
			int found = lookup(f, device, revision, out, len);
			fclose(f);
			return found;
		}
	}
	if (path != NULL) {
		FILE *f = fopen(path, "r");
		int found = f != NULL && lookup(f, device, revision, out, len);

		if (f != NULL)
			fclose(f);
		return found;
	}
	return 0;
}
