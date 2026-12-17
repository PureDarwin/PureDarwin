/* Minimal PureDarwin chown(1). */
#include <sys/types.h>

#include <errno.h>
#include <fts.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void
usage(void)
{
	fprintf(stderr, "usage: chown [-fhv] [-R [-H | -L | -P]] owner[:group] file ...\n");
	exit(2);
}

static int
parse_id(const char *s, int is_group, uid_t *uid, gid_t *gid)
{
	char *end;
	unsigned long n;

	if (s == NULL || *s == '\0') {
		return 0;
	}
	errno = 0;
	n = strtoul(s, &end, 10);
	if (errno == 0 && end != s && *end == '\0') {
		if (is_group) {
			*gid = (gid_t)n;
		} else {
			*uid = (uid_t)n;
		}
		return 0;
	}
	if (is_group) {
		struct group *gr = getgrnam(s);
		if (gr == NULL) {
			fprintf(stderr, "chown: unknown group: %s\n", s);
			return -1;
		}
		*gid = gr->gr_gid;
	} else {
		struct passwd *pw = getpwnam(s);
		if (pw == NULL) {
			fprintf(stderr, "chown: unknown user: %s\n", s);
			return -1;
		}
		*uid = pw->pw_uid;
	}
	return 0;
}

static int
parse_owner(char *spec, uid_t *uid, gid_t *gid)
{
	char *sep;

	*uid = (uid_t)-1;
	*gid = (gid_t)-1;
	sep = strchr(spec, ':');
	if (sep == NULL) {
		sep = strchr(spec, '.');
	}
	if (sep != NULL) {
		*sep++ = '\0';
	}
	if (parse_id(spec, 0, uid, gid) != 0) {
		return -1;
	}
	if (sep != NULL && parse_id(sep, 1, uid, gid) != 0) {
		return -1;
	}
	if (*uid == (uid_t)-1 && *gid == (gid_t)-1) {
		fprintf(stderr, "chown: empty owner/group\n");
		return -1;
	}
	return 0;
}

static int fflag, hflag, vflag;

static int
change(const char *path, int nofollow, uid_t uid, gid_t gid)
{
	if ((nofollow ? lchown(path, uid, gid) : chown(path, uid, gid)) != 0) {
		if (!fflag)
			fprintf(stderr, "chown: %s: %s\n", path, strerror(errno));
		return 1;
	}
	if (vflag)
		printf("%s\n", path);
	return 0;
}

int
main(int argc, char **argv)
{
	uid_t uid;
	gid_t gid;
	int ch, Rflag = 0, follow = 'P', rc = 0;
	const char *prog = strrchr(argv[0], '/');
	int is_chgrp = strcmp(prog ? prog + 1 : argv[0], "chgrp") == 0;

	while ((ch = getopt(argc, argv, "HLPRfhv")) != -1) {
		switch (ch) {
		case 'H': case 'L': case 'P': follow = ch; break;
		case 'R': Rflag = 1; break;
		case 'f': fflag = 1; break;
		case 'h': hflag = 1; break;
		case 'v': vflag = 1; break;
		default: usage();
		}
	}
	argc -= optind;
	argv += optind;
	if (argc < 2)
		usage();
	if (is_chgrp) {
		uid = (uid_t)-1;
		gid = (gid_t)-1;
		if (parse_id(argv[0], 1, &uid, &gid) != 0)
			return 1;
	} else if (parse_owner(argv[0], &uid, &gid) != 0) {
		return 1;
	}
	argv++;

	if (!Rflag) {
		for (; *argv != NULL; argv++)
			rc |= change(*argv, hflag, uid, gid);
		return rc;
	}

	// -R walks each tree, links are changed themselves unless -H or -L follows them
	int opts = follow == 'L' ? FTS_LOGICAL : FTS_PHYSICAL;
	if (follow == 'H')
		opts |= FTS_COMFOLLOW;
	FTS *fts = fts_open(argv, opts | FTS_NOCHDIR, NULL);
	if (fts == NULL) {
		fprintf(stderr, "chown: %s\n", strerror(errno));
		return 1;
	}
	FTSENT *e;
	while ((e = fts_read(fts)) != NULL) {
		switch (e->fts_info) {
		case FTS_DP:
			continue;
		case FTS_DNR: case FTS_ERR: case FTS_NS:
			fprintf(stderr, "chown: %s: %s\n", e->fts_path, strerror(e->fts_errno));
			rc = 1;
			continue;
		case FTS_SL: case FTS_SLNONE:
			rc |= change(e->fts_accpath, 1, uid, gid);
			continue;
		default:
			rc |= change(e->fts_accpath, 0, uid, gid);
		}
	}
	fts_close(fts);
	return rc;
}
