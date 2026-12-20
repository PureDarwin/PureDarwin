// fingerprintctl - enroll, show or remove your fingerprint with the fingerprint service
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "fp_client.h"

#include <readpassphrase.h>
#include <stdio.h>
#include <string.h>

static void
usage(void)
{
	fprintf(stderr, "usage: fingerprintctl enroll [NAME] [-u USER]\n"
	    "       fingerprintctl list [-u USER]\n"
	    "       fingerprintctl delete [-u USER]\n");
}

static void
show(const char *line, void *ctx)
{
	(void)ctx;
	printf("%s\n", line);
	fflush(stdout);
}

int
main(int argc, char **argv)
{
	const char *user = NULL, *label = "finger";
	char message[512], pw[256], got[64];
	int r;

	if (argc < 2) {
		usage();
		return 2;
	}
	for (int i = 2; i < argc; i++) {
		if (strcmp(argv[i], "-u") == 0 && i + 1 < argc)
			user = argv[++i];
		else if (strcmp(argv[1], "enroll") == 0 && argv[i][0] != '-')
			label = argv[i];
		else {
			usage();
			return 2;
		}
	}
	if (strcmp(argv[1], "enroll") == 0) {
		if (fp_prompt(message, sizeof(message)) != 0) {
			fprintf(stderr, "fingerprintctl: no fingerprint reader is available\n");
			return 1;
		}
		if (readpassphrase("Your password: ", pw, sizeof(pw), RPP_REQUIRE_TTY) == NULL) {
			fprintf(stderr, "fingerprintctl: no password given\n");
			return 1;
		}
		printf("Use the same finger for every sample.\n");
		r = fp_enroll(user, label, pw, show, NULL, message, sizeof(message));
		memset(pw, 0, sizeof(pw));
		if (r != 0) {
			fprintf(stderr, "fingerprintctl: %s\n", message);
			return 1;
		}
		printf("The finger is enrolled.\n");
		return 0;
	}
	if (strcmp(argv[1], "list") == 0) {
		if (fp_list(user, got, sizeof(got), message, sizeof(message)) != 0) {
			fprintf(stderr, "fingerprintctl: %s\n", message);
			return 1;
		}
		printf("%s\n", got[0] ? got : "No finger is enrolled.");
		return 0;
	}
	if (strcmp(argv[1], "delete") == 0) {
		if (fp_delete(user, message, sizeof(message)) != 0) {
			fprintf(stderr, "fingerprintctl: %s\n", message);
			return 1;
		}
		printf("%s\n", message);
		return 0;
	}
	usage();
	return 2;
}
