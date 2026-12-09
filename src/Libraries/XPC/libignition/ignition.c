// ignition.c - boot volume setup PID 1 runs before it starts any job
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <sys/types.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <sys/sysctl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ignition.h"

#define SYSTEM_VERSION_PLIST "/System/Library/CoreServices/SystemVersion.plist"

static int
ignition_mkdir(const char *path, mode_t mode)
{
	if (mkdir(path, mode) < 0 && errno != EEXIST) {
		fprintf(stderr, "ignition: mkdir %s: %s\n", path, strerror(errno));
		return 1;
	}
	// mkdir(2) drops the sticky bit, chmod keeps it
	if ((mode & S_ISVTX) && chmod(path, mode) < 0) {
		fprintf(stderr, "ignition: chmod %s: %s\n", path, strerror(errno));
		return 1;
	}
	return 0;
}

static int
ignition_mount_devfs(void)
{
	struct statfs sfs;
	if (statfs("/dev", &sfs) == 0 && strcmp(sfs.f_fstypename, "devfs") == 0) {
		// the kernel mounted it already
		return 0;
	}
	if (ignition_mkdir("/dev", 0755)) {
		return 1;
	}
	if (mount("devfs", "/dev", 0, NULL) < 0 && errno != EBUSY) {
		fprintf(stderr, "ignition: mount devfs on /dev: %s\n", strerror(errno));
		return 1;
	}
	return 0;
}

// launchd's sockets and the job's temporary files need these before any job runs
static int
ignition_var_skeleton(void)
{
	int bad = ignition_mkdir("/var", 0755);
	bad += ignition_mkdir("/var/tmp", 01777);
	return bad;
}

// <key>NAME</key> then the next <string>, CF is not up yet and the file is flat
static char *
ignition_plist_string(const char *contents, const char *name)
{
	char key[128];
	const char *p, *start, *end;

	if ((size_t)snprintf(key, sizeof(key), "<key>%s</key>", name) >= sizeof(key)) {
		return NULL;
	}
	if ((p = strstr(contents, key)) == NULL || (start = strstr(p, "<string>")) == NULL) {
		return NULL;
	}
	start += strlen("<string>");
	if ((end = strstr(start, "</string>")) == NULL) {
		return NULL;
	}
	return strndup(start, (size_t)(end - start));
}

// kern.osproductversion is write-once and PID 1 only, nothing else can set it
static int
ignition_publish_version(void)
{
	FILE *f = fopen(SYSTEM_VERSION_PLIST, "r");
	char *contents = NULL, *version;
	long size;
	int bad = 0;

	if (f == NULL) {
		return 1;
	}
	if (fseek(f, 0, SEEK_END) == 0 && (size = ftell(f)) > 0 &&
	    fseek(f, 0, SEEK_SET) == 0 && (contents = malloc((size_t)size + 1)) != NULL) {
		contents[fread(contents, 1, (size_t)size, f)] = '\0';
	}
	fclose(f);
	if (contents == NULL) {
		return 1;
	}
	if ((version = ignition_plist_string(contents, "ProductVersion")) != NULL) {
		if (sysctlbyname("kern.osproductversion", NULL, NULL, version, strlen(version) + 1) < 0) {
			fprintf(stderr, "ignition: kern.osproductversion: %s\n", strerror(errno));
			bad++;
		}
		free(version);
	}
	if (sysctlbyname("kern.osreleasetype", NULL, NULL, "User", sizeof("User")) < 0) {
		fprintf(stderr, "ignition: kern.osreleasetype: %s\n", strerror(errno));
		bad++;
	}
	free(contents);
	return bad;
}

int
ignition_boot(void)
{
	int bad = ignition_mount_devfs();
	bad += ignition_var_skeleton();
	bad += ignition_publish_version();
	return bad;
}
