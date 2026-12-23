// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// switch.c - an upgrade in place: the names at the top of the disk change places
// ROOT/.pd-upgrade/switch lists them, one a line, "both", "old" or "new" and the name: whether the old system, the new
// one or both have it. The old one goes to ROOT/Previous System, the new one comes from ROOT/.pd-upgrade/root. Which
// of the renames are done is seen on the disk alone:
//   not in Previous System, in the stage       nothing done
//   in Previous System, in the stage           the old one is away
//   in Previous System, not in the stage       done
// "sbin" leaves first and comes back last, either way. In between the disk has no launchd, so a start without the
// installer stops in the kernel before anything can write

#include <fcntl.h>
#include "helper.h"

struct name { char name[NAME_MAX + 1]; int old, new; };
static const char *root;
static struct name names[256];
static int nnames, renames, stop_after = -1;

static int there(const char *dir, const char *name)
{
	char p[PATH_MAX];
	struct stat st;

	if (lstat(join(p, dir, name), &st) == 0)
		return 1;
	if (errno != ENOENT)
		die("stat", p);
	return 0;
}

static void sync_dir(const char *dir)
{
	int fd = open(dir, O_RDONLY);

	if (fd < 0)
		die("open", dir);
#ifdef __APPLE__
	if (fcntl(fd, F_FULLFSYNC) != 0)
		die("flush", dir);
#endif
	if (fsync(fd) != 0)
		die("flush", dir);
	close(fd);
}

// NAME in FROM must not be TO or a folder above it: a driver that renames a folder below itself loses all of it.
// A link in place of one of our folders could lead there, so they have to be real ones on this disk
static void check_move(const char *name, const char *from, const char *to)
{
	char a[PATH_MAX], up[PATH_MAX];
	struct stat src, top, st, last;

	if (lstat(join(a, from, name), &src) != 0)
		die("stat", a);
	if (lstat(root, &top) != 0)
		die("stat", root);
	if (lstat(from, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_dev != top.st_dev)
		fail("not a folder of this disk:", from);
	if (lstat(to, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_dev != top.st_dev)
		fail("not a folder of this disk:", to);
	if (snprintf(up, sizeof up, "%s", to) >= (int)sizeof up)
		fail("the path is too long:", to);
	for (;;) {
		if (st.st_dev == src.st_dev && st.st_ino == src.st_ino)
			fail("would be moved below itself:", a);
		if (st.st_dev == top.st_dev && st.st_ino == top.st_ino)
			return;
		last = st;
		if (strlen(up) + 4 > sizeof up)
			fail("the path is too long:", to);
		strcat(up, "/..");
		if (lstat(up, &st) != 0)
			die("stat", up);
		if (st.st_dev == last.st_dev && st.st_ino == last.st_ino)
			fail("not below the disk's top folder:", to);
	}
}

static void move(const char *name, const char *from, const char *to)
{
	char a[PATH_MAX], b[PATH_MAX];

	// a test stops here, as if the power went
	if (stop_after == renames)
		_exit(99);
	// both there cannot be the work of this list, nothing is renamed over
	if (there(to, name))
		fail("there is something else already at", join(b, to, name));
	check_move(name, from, to);
	if (rename(join(a, from, name), join(b, to, name)) != 0)
		die("rename", a);
	sync_dir(to);
	sync_dir(from);
	renames++;
}

static char prev[PATH_MAX], next[PATH_MAX];

// ROOT/NAME is empty after this, whichever system's it was
static void clear_name(const struct name *n)
{
	if (n->old && !there(prev, n->name) && there(root, n->name))
		move(n->name, root, prev);
	else if (n->new && !there(next, n->name) && there(root, n->name))
		move(n->name, root, next);
}

static void set_name(const struct name *n, int back)
{
	if (back) {
		if (n->new && !there(next, n->name))
			move(n->name, root, next);
		if (n->old && there(prev, n->name))
			move(n->name, prev, root);
	} else {
		if (n->old && !there(prev, n->name))
			move(n->name, root, prev);
		if (n->new && there(next, n->name))
			move(n->name, next, root);
	}
}

static int is_set(const struct name *n, int back)
{
	return back ? (!n->old || !there(prev, n->name)) && (!n->new || there(next, n->name))
	            : (!n->old || there(prev, n->name)) && (!n->new || !there(next, n->name));
}

static void read_names(void)
{
	char list[PATH_MAX], work[PATH_MAX], line[NAME_MAX + 32];
	FILE *f;
	int whole = 0;

	join(work, root, WORK);
	join(next, work, "root");
	join(prev, root, PREVIOUS);
	if ((f = fopen(join(list, work, "switch"), "r")) == NULL)
		die("open", list);
	while (fgets(line, sizeof line, f) != NULL) {
		struct name *n = &names[nnames];
		char *sp = strchr(line, ' ');

		line[strcspn(line, "\n")] = 0;
		if (strcmp(line, "end") == 0) {
			whole = 1;
			break;
		}
		// these hold what is moved
		if (sp != NULL && (strcmp(sp + 1, ".") == 0 || strcmp(sp + 1, "..") == 0 || strcmp(sp + 1, WORK) == 0 ||
		    strcmp(sp + 1, PREVIOUS) == 0))
			fail("a name that can't move is in", list);
		if (nnames == 256 || sp == NULL || sp[1] == 0 || strchr(sp + 1, '/') != NULL || strlen(sp + 1) > NAME_MAX)
			fail("a line is not as expected in", list);
		*sp = 0;
		strcpy(n->name, sp + 1);
		n->old = strcmp(line, "new") != 0;
		n->new = strcmp(line, "old") != 0;
		nnames++;
	}
	fclose(f);
	if (!whole || nnames == 0)
		fail("the list is not whole:", list);
}

static const struct name *find_name(const char *name)
{
	for (int i = 0; i < nnames; i++)
		if (strcmp(names[i].name, name) == 0)
			return &names[i];
	return NULL;
}

static void switch_names(int back)
{
	const struct name *first = find_name("sbin");
	int todo = 0;

	if (first == NULL || !first->old || !first->new)
		fail("both systems need", "/sbin");
	for (int i = 0; i < nnames; i++)
		todo += !is_set(&names[i], back);
	if (todo == 0)
		return;
	if (mkdir(prev, 0755) != 0 && errno != EEXIST)
		die("mkdir", prev);
	// before the first rename, a refusal in the middle would leave a disk that does not start
	for (int i = 0; i < nnames; i++) {
		if (there(root, names[i].name)) {
			check_move(names[i].name, root, prev);
			check_move(names[i].name, root, next);
		}
	}
	sync_dir(root);
	clear_name(first);
	for (int i = 0; i < nnames; i++)
		if (&names[i] != first)
			set_name(&names[i], back);
	set_name(first, back);
}

static const char *state(void)
{
	int old = 1, new = 1;

	for (int i = 0; i < nnames; i++) {
		old &= is_set(&names[i], 1);
		new &= is_set(&names[i], 0);
	}
	return old ? "old" : new ? "new" : "middle";
}

int cmd_switch(const char *cmd, const char *dir)
{
	root = dir;
#ifdef TEST_STOP
	if (getenv("STOP_AFTER") != NULL)
		stop_after = atoi(getenv("STOP_AFTER"));
#endif
	if (strcmp(cmd, "state") == 0) {
		char work[PATH_MAX];

		if (!there(join(work, root, WORK), "switch")) {
			puts("none");
			return 0;
		}
		read_names();
		puts(state());
		return 0;
	}
	read_names();
	switch_names(cmd[0] == 'b');
	return 0;
}
