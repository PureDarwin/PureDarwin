// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// pdupgradehelper: what pdupgrade needs beyond a shell
//   to a new root partition: OLD is the old system's root, only read, NEW the new one's
//     size OLD MANIFEST                 bytes and files that nix and copy will bring over
//     nix OLD NEW LIST                  the person's own store, before the new system goes into it
//     copy OLD MANIFEST NEW LIST        what is the person's, into the new system
//     compare OLD NEW LIST              everything on LIST against where it came from
//   in place: STAGE is the new system's top level, on the same filesystem as ROOT
//     carry ROOT MANIFEST STAGE         what is the person's, as second names of the same files
//     switch ROOT, back ROOT            the names at the top change places, see switch.c
//     state ROOT                        where that stands: none, old, middle, new
//   both
//     seed ROOT MANIFEST STAGE          make what STAGE/private has and ROOT/private lacks, but nothing removed there
//     table ...                         see table.c
// one line on stdout for each thing a person should know, "<what> <path>":
//   kept      the person's, in the new system        new       the system's version of a kept file, beside it as .pd-new
//   previous  only with the old system now           replaced  a changed system file, the changed one is with the old system
//   kext      an own kernel extension, not taken     restored  was missing in /etc, the new system's is there now
//   account   a system account that was added        removed   an account that was deleted before and stays deleted
//   lost      could not be read                      differs   the copy is not like the file it came from
#include "helper.h"

void die(const char *what, const char *path)
{
	fprintf(stderr, "pdupgradehelper: %s %s: %s\n", what, path, strerror(errno));
	exit(1);
}

void fail(const char *what, const char *path)
{
	fprintf(stderr, "pdupgradehelper: %s %s\n", what, path);
	exit(1);
}

char *join(char *out, const char *dir, const char *name)
{
	if (snprintf(out, PATH_MAX, "%s/%s", dir, name) >= PATH_MAX)
		fail("the path is too long:", name);
	return out;
}

void report(const char *what, const char *rel)
{
	printf("%s /", what);
	// a name can hold a newline
	for (; *rel; rel++)
		putchar((unsigned char)*rel < 32 || *rel == 127 ? '?' : *rel);
	putchar('\n');
}

int main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "";
	int rc = 2;

	if (strcmp(cmd, "table") == 0)
		rc = cmd_table(argc - 2, argv + 2);
	else if (argc == 3 && (strcmp(cmd, "switch") == 0 || strcmp(cmd, "back") == 0 || strcmp(cmd, "state") == 0))
		rc = cmd_switch(cmd, argv[2]);
	else
		rc = cmd_files(argc - 1, argv + 1);
	if (rc == 2)
		fputs("usage: pdupgradehelper size OLD MANIFEST | nix OLD NEW LIST | copy OLD MANIFEST NEW LIST | compare OLD NEW LIST\n"
		    "       pdupgradehelper carry|seed ROOT MANIFEST STAGE | switch|back|state ROOT | table ...\n", stderr);
	if (fflush(stdout) != 0 || ferror(stdout))
		die("write", "the report");
	return rc;
}
