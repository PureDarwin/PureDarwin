// acpitables.c - saves the machine's ACPI tables as files, for a bug report about its hardware
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOKitLib.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define TABLES_CLIENT_TYPE	0x61637074U	// PDACPIPlatformExpert's 'acpt'
#define MAX_TABLE		(4u << 20)

static int
save(const char *dir, const char *name, const void *data, size_t len)
{
	char path[1024];
	int fd;

	snprintf(path, sizeof(path), "%s/%s.aml", dir, name);
	// the tables can hold serial numbers
	fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0 || write(fd, data, len) != (ssize_t)len) {
		fprintf(stderr, "acpitables: cannot write %s: %s\n", path, strerror(errno));
		if (fd >= 0)
			close(fd);
		return -1;
	}
	close(fd);
	printf("%s %zu bytes\n", path, len);
	return 0;
}

int
main(int argc, char **argv)
{
	io_service_t expert;
	io_connect_t conn;
	kern_return_t kr;
	unsigned char *table;
	unsigned secondary = 0;
	int status = 0;

	if (argc != 2 || argv[1][0] == '-') {
		fprintf(stderr, "usage: acpitables FOLDER\n"
		    "Saves the ACPI tables in a new folder. They can hold the machine's serial number.\n");
		return 2;
	}
	expert = IOServiceGetMatchingService(kIOMasterPortDefault, IOServiceMatching("PDACPIPlatformExpert"));
	if (expert == IO_OBJECT_NULL) {
		fprintf(stderr, "acpitables: this machine has no ACPI\n");
		return 1;
	}
	kr = IOServiceOpen(expert, mach_task_self(), TABLES_CLIENT_TYPE, &conn);
	IOObjectRelease(expert);
	if (kr != KERN_SUCCESS) {
		fprintf(stderr, kr == kIOReturnNotPrivileged ? "acpitables: run it as root\n" :
		    "acpitables: the tables cannot be read (0x%x)\n", kr);
		return 1;
	}
	if (mkdir(argv[1], 0700) != 0) {
		fprintf(stderr, "acpitables: cannot make %s: %s\n", argv[1], strerror(errno));
		return 1;
	}
	table = malloc(MAX_TABLE);
	if (table == NULL)
		return 1;
	for (uint64_t i = 0; ; i++) {
		uint64_t length = 0;
		uint32_t count = 1;
		size_t size = MAX_TABLE;
		char name[16];

		kr = IOConnectCallMethod(conn, 0, &i, 1, NULL, 0, &length, &count, table, &size);
		if (kr == kIOReturnNotFound)
			break;
		if (kr != KERN_SUCCESS || length > MAX_TABLE || length < 36) {
			fprintf(stderr, "acpitables: table %llu cannot be read (0x%x)\n", i, kr);
			status = 1;
			break;
		}
		if (memcmp(table, "SSDT", 4) == 0)
			snprintf(name, sizeof(name), "SSDT%u", ++secondary);
		else
			snprintf(name, sizeof(name), "%.4s", table);
		if (save(argv[1], name, table, (size_t)length) != 0) {
			status = 1;
			break;
		}
	}
	free(table);
	IOServiceClose(conn);
	return status;
}
