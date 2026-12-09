// rnx.c - renamex_np(RENAME_EXCL): a rename to a new name works, onto an existing name is EEXIST
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// cc -o rnx rnx.c && ./rnx DIR, DIR on the volume to test (ext4 home, /tmp)
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <stdlib.h>
int main(int c, char **v)
{
	char a[1024], b[1024];
	snprintf(a, sizeof a, "%s/rnx.a", v[1]); snprintf(b, sizeof b, "%s/rnx.b", v[1]);
	unlink(a); unlink(b); close(open(a, O_CREAT | O_WRONLY, 0644));
	int r1 = renamex_np(a, b, RENAME_EXCL); int e1 = errno;
	close(open(a, O_CREAT | O_WRONLY, 0644));
	int r2 = renamex_np(a, b, RENAME_EXCL); int e2 = errno;
	printf("%s new: %s, existing: %s\n", v[1], r1 ? strerror(e1) : "ok", r2 ? strerror(e2) : "ok(clobbered!)");
	unlink(a); unlink(b);
	return !(r1 == 0 && r2 != 0 && e2 == EEXIST);
}
