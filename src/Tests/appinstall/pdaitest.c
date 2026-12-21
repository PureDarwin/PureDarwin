// pdaitest.c - drives the install helper the way Finder, xip and Archive Utility do, for the VM tests
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// pdaitest [-u USER -p PASSWORD] (copy SRC DEST | remove PATH)...   one authorization (the password dialog, or
//     USER and PASSWORD when run as root), then each operation through the helper, in order
// pdaitest [-u USER -p PASSWORD] pkg DIGEST PATH [SENT]   authorization for the package with SHA-256 DIGEST, then
//     installs PATH, telling the service SENT instead of DIGEST when that is given (what a cheating client would do)
// pdaitest [-u USER -p PASSWORD] pkgcopy DIGEST PATH      the same request with a grant for copying apps
// pdaitest probe DIR         exits 0 when the helper would be needed for DIR (what Finder checks first)
// It prints "DIALOG" before the dialog can appear, "OPEN <errno>" and "RESULT <errno> <text>" for each operation.
// This is Finder's code path below the window: pdai.c is the file Finder compiles, called in the same order
// (pdai_open once per job, then pdai_copy per item, then pdai_close).

#include "pdai.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

static void
show(void *ctx, const char *text, size_t len)
{
	(void)ctx;
	fwrite(text, 1, len, stdout);
	fflush(stdout);
}

int main(int argc, char **argv)
{
	pdai_session *s = NULL;
	const char *user = NULL, *pw = NULL;
	int err, i = 1, bad = 0;

	if (argc == 3 && strcmp(argv[1], "probe") == 0) {
		printf("needs helper: %d\n", pdai_needs_helper(argv[2]));
		return !pdai_needs_helper(argv[2]);
	}
	if (argc > 4 && strcmp(argv[1], "-u") == 0) {
		user = argv[2];
		pw = argv[4];
		i = 5;
	}
	if (i >= argc) {
		fprintf(stderr, "usage: pdaitest [-u user -p password] (copy SRC DEST | remove PATH)...\n"
		                "       pdaitest probe DIR\n");
		return 2;
	}
	printf("DIALOG\n");
	fflush(stdout);
	if (strncmp(argv[i], "pkg", 3) == 0 && i + 2 < argc) {
		err = strcmp(argv[i], "pkg") == 0 ? pdai_open_package_as(&s, argv[i + 1], user, pw) : pdai_open_as(&s, user, pw);
		printf("OPEN %d %s\n", err, err ? strerror(err) : "ok");
		if (err)
			return err;
		err = pdai_install(s, argv[i + 2], i + 3 < argc ? argv[i + 3] : argv[i + 1], show, NULL);
		printf("RESULT %d %s\n", err, err == PDAI_EINSTALLER ? "installer failed" : err ? strerror(err) : "ok");
		pdai_close(s);
		return err != 0;
	}
	err = pdai_open_as(&s, user, pw);
	printf("OPEN %d %s\n", err, err ? strerror(err) : "ok");
	fflush(stdout);
	if (err)
		return err;
	while (i < argc) {
		if (strcmp(argv[i], "copy") == 0 && i + 2 < argc) {
			printf("OP copy %s %s\n", argv[i + 1], argv[i + 2]);
			err = pdai_copy(s, argv[i + 1], argv[i + 2]);
			i += 3;
		} else if (strcmp(argv[i], "remove") == 0 && i + 1 < argc) {
			printf("OP remove %s\n", argv[i + 1]);
			err = pdai_remove(s, argv[i + 1]);
			i += 2;
		} else {
			fprintf(stderr, "pdaitest: bad operation %s\n", argv[i]);
			pdai_close(s);
			return 2;
		}
		printf("RESULT %d %s\n", err, err ? strerror(err) : "ok");
		fflush(stdout);
		bad |= err != 0;
	}
	pdai_close(s);
	return bad;
}
