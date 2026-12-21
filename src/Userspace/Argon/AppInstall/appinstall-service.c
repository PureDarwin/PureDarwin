// appinstall-service.c - the root helper that puts apps into /Applications, takes them out and installs packages
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// launchd starts this as root for one client (Info.plist asks for _RoleAccount root, launchd/pd_role_root.c).
// Nobody is trusted for who they are, so the service trusts one thing: an authorization an administrator granted
// with a password, which pdauthd alone decides. With it the service does three operations and no others, and takes no
// command, only what each one names:
//
//   copy   <src> <dest>   src is read as the user whose message this is (the kernel's audit token, not a field
//                         of the message), so the service never reads what that user may not. dest must be
//                         /Applications/<name>.app and not exist. The copy is built under a hidden name and
//                         renamed into place, so a failure leaves nothing. Symbolic links that leave the bundle,
//                         device nodes, sockets and pipes make it fail. Everything is owned by root:admin,
//                         directories 0755, files 0755 or 0644, no setuid bit, no extended attributes.
//   remove <path>         /Applications/<name>.app and everything inside it, not following any link.
//   install <src> <sha256>  runs /usr/sbin/installer on the package, which runs the package's own scripts as root. So
//                         this needs a right of its own, PKG_RIGHT followed by the SHA-256 the administrator was asked
//                         about: a grant for the operations above does not install, and a grant for one package
//                         installs no other. src is read as the user and copied into a folder only root can enter,
//                         hashed on the way, and the copy is what runs, only when its hash is the approved one. A
//                         package swapped or changed at any moment is refused or has no effect. The scripts get a
//                         fresh environment with the user's name and home from the account database.
//
// copy and remove need RIGHT. The work is done by a copy of this program started for the one operation (--worker,
// --install), so that switching to the user's identity to read touches no other thread of the service. Every path below /Applications is handled with
// descriptors and O_NOFOLLOW, one component at a time.

#include "sha.h"

#include <Security/Authorization.h>
#include <dirent.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <mach-o/dyld.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <xpc/xpc.h>

#define RIGHT "org.puredarwin.appinstall.modify"
#define PKG_RIGHT "org.puredarwin.appinstall.package."
#define DIGEST_LEN 64
#define INSTALLER "/usr/sbin/installer"
// root's alone: the package being installed, the lock that keeps installs one at a time
#define STAGE "/var/db/org.puredarwin.appinstall"
#define EXIT_INSTALLER 200
#define INSTALLER_FAILED 1000
#define APPS "/Applications"
#define ADMIN_GID 80
#define MAX_DEPTH 64
#define MAX_ENTRIES 2000000

extern char **environ;

// ---- the worker: one operation, single threaded, root with the euid switched to the user to read ----

static uid_t g_uid;
static gid_t g_gid;
static long g_entries;
static int g_installing;
static pid_t g_client;
static const char *g_package, *g_digest;

static void record(const char *, uid_t, pid_t, OSStatus, int, const char *, const char *);

static void as_user(void) { if (seteuid(g_uid) != 0) _exit(70); }
static void as_root(void) { if (seteuid(0) != 0) _exit(70); }

// the end of an install. The worker logs it, the service may have left with its client by then
static void
install_end(int code)
{
	(void)!seteuid(0);
	record("install-ended", g_uid, g_client, errAuthorizationSuccess, code == EXIT_INSTALLER ? INSTALLER_FAILED : code,
	    g_package, g_digest);
	_exit(code);
}

// the failing step's errno goes to the parent through fd 1 and the worker ends
static void
fail(int err)
{
	char line[32];
	int n = snprintf(line, sizeof(line), "%d\n", err ? err : EIO);

	// an install's fd 1 is what the person reads, its errno goes back as the exit status alone
	if (g_installing)
		install_end(err ? err : EIO);
	(void)!write(1, line, (size_t)n);
	_exit(err ? err : EIO);
}

// a single name inside /Applications: no slash, not hidden, ".app", printable
static int
name_ok(const char *n)
{
	size_t len = strlen(n);

	if (len < 5 || len > 200 || n[0] == '.' || strcmp(n + len - 4, ".app") != 0)
		return 0;
	for (size_t i = 0; i < len; i++)
		if (n[i] == '/' || (unsigned char)n[i] < 0x20 || n[i] == 0x7f)
			return 0;
	return 1;
}

// the name of an item directly inside /Applications, or NULL
static const char *
apps_name(const char *path)
{
	if (strncmp(path, APPS "/", strlen(APPS) + 1) != 0)
		return NULL;
	path += strlen(APPS) + 1;
	return name_ok(path) ? path : NULL;
}

// /Applications as a descriptor, only when it is a real folder only root can change
static int
open_apps(void)
{
	struct stat st;
	int fd = open(APPS, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);

	if (fd < 0)
		fail(errno);
	if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != 0 || (st.st_mode & 022) != 0)
		fail(EPERM);
	return fd;
}

// removes name and what is inside it, never following a link or leaving the volume
static int
rmtree_at(int dfd, const char *name, dev_t dev, int depth)
{
	struct stat st;

	if (depth > MAX_DEPTH + 2 || fstatat(dfd, name, &st, AT_SYMLINK_NOFOLLOW) != 0)
		return depth > MAX_DEPTH + 2 ? ELOOP : errno;
	if (!S_ISDIR(st.st_mode))
		return unlinkat(dfd, name, 0) == 0 ? 0 : errno;
	if (st.st_dev != dev)
		return EXDEV;
	int fd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
	if (fd < 0)
		return errno;
	fchmod(fd, 0700);
	DIR *d = fdopendir(fd);
	if (d == NULL) {
		int e = errno;
		close(fd);
		return e;
	}
	int err = 0;
	struct dirent *de;
	while (err == 0 && (de = readdir(d)) != NULL) {
		if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
			continue;
		err = rmtree_at(fd, de->d_name, dev, depth + 1);
	}
	closedir(d);
	if (err == 0 && unlinkat(dfd, name, AT_REMOVEDIR) != 0)
		err = errno;
	return err;
}

// a link may point only inside the bundle: relative, any ".." only first, no more than its depth, no "." at all
static int
link_ok(const char *target, int depth)
{
	const char *p = target;
	int ups = 0;

	if (target[0] == 0 || target[0] == '/' || strlen(target) >= PATH_MAX)
		return 0;
	while (strncmp(p, "../", 3) == 0 || strcmp(p, "..") == 0) {
		ups++;
		p += p[2] ? 3 : 2;
	}
	if (ups > depth)
		return 0;
	while (*p) {
		const char *e = strchr(p, '/');
		size_t n = e ? (size_t)(e - p) : strlen(p);

		if ((n == 0 && e) || (n == 1 && p[0] == '.') || (n == 2 && p[0] == '.' && p[1] == '.'))
			return 0;
		if (n == 0)
			break;
		p += n + (e ? 1 : 0);
	}
	return 1;
}

static void
copy_file_data(int in, int out)
{
	static char buf[1 << 16];

	for (;;) {
		ssize_t r = read(in, buf, sizeof(buf));

		if (r < 0 && errno == EINTR)
			continue;
		if (r < 0)
			fail(errno);
		if (r == 0)
			return;
		for (ssize_t off = 0; off < r;) {
			ssize_t w = write(out, buf + off, (size_t)(r - off));

			if (w < 0 && errno == EINTR)
				continue;
			if (w <= 0)
				fail(errno ? errno : EIO);
			off += w;
		}
	}
}

// copies what is inside the directory sfd (opened as the user) into dfd (opened as root), depth is the bundle's
static void
copy_dir(int sfd, int dfd, int depth)
{
	if (depth > MAX_DEPTH)
		fail(ELOOP);
	as_user();
	int dup_fd = dup(sfd);
	DIR *d = dup_fd >= 0 ? fdopendir(dup_fd) : NULL;
	if (d == NULL)
		fail(errno ? errno : EMFILE);
	// the whole listing first, so a folder is not read while switching identity under it
	char **names = NULL;
	size_t n = 0, cap = 0;
	struct dirent *de;
	while ((de = readdir(d)) != NULL) {
		if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
			continue;
		if (n == cap) {
			cap = cap ? cap * 2 : 32;
			names = realloc(names, cap * sizeof(*names));
			if (names == NULL)
				fail(ENOMEM);
		}
		if ((names[n] = strdup(de->d_name)) == NULL)
			fail(ENOMEM);
		n++;
	}
	closedir(d);
	as_root();

	for (size_t i = 0; i < n; i++) {
		const char *name = names[i];
		struct stat st, fs;

		if (++g_entries > MAX_ENTRIES || strchr(name, '/') != NULL)
			fail(EFBIG);
		as_user();
		if (fstatat(sfd, name, &st, AT_SYMLINK_NOFOLLOW) != 0)
			fail(errno);
		if (S_ISDIR(st.st_mode)) {
			int nsfd = openat(sfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
			if (nsfd < 0)
				fail(errno);
			if (fstat(nsfd, &fs) != 0 || fs.st_ino != st.st_ino || fs.st_dev != st.st_dev)
				fail(EBUSY);
			as_root();
			if (mkdirat(dfd, name, 0700) != 0)
				fail(errno);
			int ndfd = openat(dfd, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
			if (ndfd < 0)
				fail(errno);
			copy_dir(nsfd, ndfd, depth + 1);
			as_root();
			fchown(ndfd, 0, ADMIN_GID);
			fchmod(ndfd, 0755);
			close(ndfd);
			close(nsfd);
		} else if (S_ISREG(st.st_mode)) {
			int in = openat(sfd, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
			if (in < 0)
				fail(errno);
			if (fstat(in, &fs) != 0 || !S_ISREG(fs.st_mode) || fs.st_ino != st.st_ino || fs.st_dev != st.st_dev)
				fail(EBUSY);
			as_root();
			int out = openat(dfd, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
			if (out < 0)
				fail(errno);
			copy_file_data(in, out);
			fchown(out, 0, ADMIN_GID);
			fchmod(out, (st.st_mode & 0111) ? 0755 : 0644);
			close(out);
			close(in);
		} else if (S_ISLNK(st.st_mode)) {
			char target[PATH_MAX];
			ssize_t len = readlinkat(sfd, name, target, sizeof(target) - 1);

			if (len < 0)
				fail(errno);
			target[len] = 0;
			// a link out of the bundle (to /etc, say) is not an app, and nothing here follows it
			if (strlen(target) != (size_t)len || !link_ok(target, depth))
				fail(EPERM);
			as_root();
			if (symlinkat(target, dfd, name) != 0)
				fail(errno);
			fchownat(dfd, name, 0, ADMIN_GID, AT_SYMLINK_NOFOLLOW);
		} else {
			fail(EPERM);
		}
		as_root();
		free(names[i]);
	}
	free(names);
}

// the user's identity for reading: group list from the account database, fixed for this worker
static void
become_user(uid_t uid, gid_t gid)
{
	struct passwd *pw = getpwuid(uid);
	gid_t groups[32];
	int ng = 32;

	g_uid = uid;
	g_gid = gid;
	if (pw != NULL && getgrouplist(pw->pw_name, (int)gid, (int *)groups, &ng) >= 0) {
		if (setgroups(ng, groups) != 0)
			fail(EPERM);
	} else if (setgroups(1, &gid) != 0) {
		fail(EPERM);
	}
	if (setegid(gid) != 0)
		fail(EPERM);
	// real and saved ids stay root so the effective one can go back and forth
}

static void
worker_copy(const char *src, const char *dest)
{
	const char *name = apps_name(dest);
	char temp[256];
	struct stat st;

	if (name == NULL || src[0] != '/')
		fail(EPERM);
	int apps = open_apps();
	snprintf(temp, sizeof(temp), ".%s.pdinstall", name);
	if (fstatat(apps, name, &st, AT_SYMLINK_NOFOLLOW) == 0)
		fail(EEXIST);
	// a leftover of an earlier failure is ours (only this service makes such names, in a folder only root writes)
	if (fstatat(apps, temp, &st, AT_SYMLINK_NOFOLLOW) == 0) {
		int e = rmtree_at(apps, temp, st.st_dev, 0);
		if (e != 0)
			fail(e);
	}

	// the source, as the user: a clean absolute path walked one component at a time without following links
	as_user();
	int sfd = open("/", O_RDONLY | O_DIRECTORY);
	if (sfd < 0)
		fail(errno);
	char path[PATH_MAX];
	if (strlen(src) >= sizeof(path))
		fail(ENAMETOOLONG);
	strlcpy(path, src, sizeof(path));
	char *save = NULL;
	for (char *c = strtok_r(path, "/", &save); c != NULL; c = strtok_r(NULL, "/", &save)) {
		if (strcmp(c, ".") == 0 || strcmp(c, "..") == 0)
			fail(EPERM);
		int next = openat(sfd, c, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
		if (next < 0)
			fail(errno);
		close(sfd);
		sfd = next;
	}
	if (strstr(src, "//") != NULL || src[strlen(src) - 1] == '/' || strlen(src) < 2)
		fail(EPERM);
	// a bundle, not a bare folder of loose files
	const char *base = strrchr(src, '/') + 1;
	if (strlen(base) < 5 || strcmp(base + strlen(base) - 4, ".app") != 0)
		fail(EPERM);
	as_root();

	if (mkdirat(apps, temp, 0700) != 0)
		fail(errno);
	int tfd = openat(apps, temp, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
	if (tfd < 0)
		fail(errno);
	copy_dir(sfd, tfd, 0);
	as_root();
	fchown(tfd, 0, ADMIN_GID);
	fchmod(tfd, 0755);
	fsync(tfd);
	close(tfd);
	if (renameat(apps, temp, apps, name) != 0)
		fail(errno);
	_exit(0);
}

static void
worker_remove(const char *path)
{
	const char *name = apps_name(path);
	struct stat st;

	if (name == NULL)
		fail(EPERM);
	int apps = open_apps();
	if (fstatat(apps, name, &st, AT_SYMLINK_NOFOLLOW) != 0)
		fail(errno);
	// an app is a folder; a link or a file under that name is not ours to remove
	if (!S_ISDIR(st.st_mode))
		fail(EPERM);
	int e = rmtree_at(apps, name, st.st_dev, 0);
	if (e != 0)
		fail(e);
	_exit(0);
}

// a failed copy takes its hidden folder with it: the parent calls this worker again to clean up
static void
worker_cleanup(const char *dest)
{
	const char *name = apps_name(dest);
	char temp[256];
	struct stat st;

	if (name == NULL)
		_exit(0);
	int apps = open_apps();
	snprintf(temp, sizeof(temp), ".%s.pdinstall", name);
	if (fstatat(apps, temp, &st, AT_SYMLINK_NOFOLLOW) == 0)
		rmtree_at(apps, temp, st.st_dev, 0);
	_exit(0);
}

// ---- a package: the same worker idea, but it outlives the service, so an app that quits leaves no half install ----

// opens a regular file as the user: a clean absolute path, one component at a time, not following any link
static int
open_file_as_user(const char *src)
{
	char path[PATH_MAX], *save = NULL, *c, *next;
	struct stat st;

	if (src[0] != '/' || strlen(src) < 2 || strlen(src) >= sizeof(path) || strstr(src, "//") != NULL)
		fail(EPERM);
	strlcpy(path, src, sizeof(path));
	as_user();
	int dfd = open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dfd < 0)
		fail(errno);
	for (c = strtok_r(path, "/", &save); c != NULL; c = next) {
		next = strtok_r(NULL, "/", &save);
		if (strcmp(c, ".") == 0 || strcmp(c, "..") == 0)
			fail(EPERM);
		int fd = openat(dfd, c, O_RDONLY | O_NOFOLLOW | O_CLOEXEC | (next ? O_DIRECTORY : O_NONBLOCK));
		if (fd < 0)
			fail(errno);
		close(dfd);
		dfd = fd;
	}
	as_root();
	if (fstat(dfd, &st) != 0)
		fail(errno);
	if (!S_ISREG(st.st_mode))
		fail(EFTYPE);
	return dfd;
}

// the staging folder, made for root alone, with the lock held for as long as this worker lives
static int
open_stage(void)
{
	struct stat st;

	if (mkdir(STAGE, 0700) != 0 && errno != EEXIST)
		fail(errno);
	int dfd = open(STAGE, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (dfd < 0)
		fail(errno);
	if (fstat(dfd, &st) != 0 || st.st_uid != 0 || (st.st_mode & 077) != 0)
		fail(EPERM);
	return dfd;
}

static void
copy_and_hash(int in, int out, char digest[DIGEST_LEN + 1])
{
	static char buf[1 << 16];
	uint8_t sum[32];
	struct sha h;

	shaInit(&h, 256);
	for (;;) {
		ssize_t n = read(in, buf, sizeof(buf));

		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0)
			fail(errno);
		if (n == 0)
			break;
		shaUpdate(&h, buf, (size_t)n);
		for (ssize_t off = 0; off < n;) {
			ssize_t w = write(out, buf + off, (size_t)(n - off));

			if (w < 0 && errno == EINTR)
				continue;
			if (w <= 0) {
				// the copy is no use to anybody, and a full disk wants its space back
				int err = errno ? errno : EIO;
				ftruncate(out, 0);
				fail(err);
			}
			off += w;
		}
	}
	shaFinal(&h, sum);
	for (int i = 0; i < 32; i++)
		snprintf(digest + 2 * i, 3, "%02x", sum[i]);
}

static int
install_main(int argc, char **argv)
{
	struct stat st;
	struct passwd *pw;
	char digest[DIGEST_LEN + 1], staged[PATH_MAX];
	char user[300], logname[300], home[1100], shell[1100];

	// --install uid gid package sha256 client, from the service alone, as for --worker
	if (geteuid() != 0 || argc != 7)
		return 1;
	g_installing = 1;
	g_uid = (uid_t)strtoul(argv[2], NULL, 10);
	g_package = argv[4];
	g_digest = argv[5];
	g_client = (pid_t)strtol(argv[6], NULL, 10);
	umask(022);
	signal(SIGPIPE, SIG_IGN);
	setsid();
	uid_t uid = (uid_t)strtoul(argv[2], NULL, 10);
	gid_t gid = (gid_t)strtoul(argv[3], NULL, 10);
	if ((pw = getpwuid(uid)) == NULL || pw->pw_dir == NULL || pw->pw_dir[0] != '/')
		fail(EPERM);
	// macOS runs a package's scripts as root with the name and home of the person who installs it
	snprintf(user, sizeof(user), "USER=%s", pw->pw_name);
	snprintf(logname, sizeof(logname), "LOGNAME=%s", pw->pw_name);
	snprintf(home, sizeof(home), "HOME=%s", pw->pw_dir);
	snprintf(shell, sizeof(shell), "SHELL=%s", pw->pw_shell && pw->pw_shell[0] ? pw->pw_shell : "/bin/sh");

	int stage = open_stage();
	int lock = openat(stage, "lock", O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (lock < 0)
		fail(errno);
	if (flock(lock, LOCK_EX | LOCK_NB) != 0)
		fail(EBUSY);
	// what a crash left behind, nobody else can be using it while the lock is ours
	if (fstatat(stage, "package", &st, AT_SYMLINK_NOFOLLOW) == 0)
		rmtree_at(stage, "package", st.st_dev, 0);
	if (mkdirat(stage, "package", 0700) != 0)
		fail(errno);
	int dir = openat(stage, "package", O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
	if (dir < 0)
		fail(errno);

	become_user(uid, gid);
	int in = open_file_as_user(argv[4]);
	// the package keeps its name, scripts and the log show it
	const char *name = strrchr(argv[4], '/') + 1;
	if (name[0] == '.' || name[0] == '-' || strlen(name) > 200)
		name = "package.pkg";
	int out = openat(dir, name, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
	if (out < 0)
		fail(errno);
	copy_and_hash(in, out, digest);
	close(in);
	int bad = close(out) != 0 ? EIO : strcmp(digest, argv[5]) != 0 ? ESTALE : 0;

	// all of root again, the scripts are not to run with the user's groups
	gid_t wheel = 0;
	as_root();
	if (setgroups(1, &wheel) != 0 || setegid(0) != 0)
		bad = bad ? bad : EPERM;

	int status = 0, rc = bad;
	if (bad == 0) {
		char *envp[] = { user, logname, home, shell, "PATH=/usr/bin:/bin:/usr/sbin:/sbin", NULL };
		posix_spawnattr_t attr;
		posix_spawn_file_actions_t fa;
		pid_t pid;

		snprintf(staged, sizeof(staged), STAGE "/package/%s", name);
		char *args[] = { INSTALLER, "-pkg", staged, "-target", "/", NULL };
		(void)!chdir("/");
		signal(SIGPIPE, SIG_DFL);
		posix_spawnattr_init(&attr);
		posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
		posix_spawn_file_actions_init(&fa);
		posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
		posix_spawn_file_actions_adddup2(&fa, 1, 1);
		posix_spawn_file_actions_adddup2(&fa, 2, 2);
		rc = posix_spawn(&pid, INSTALLER, &fa, &attr, args, envp);
		if (rc == 0) {
			while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
				;
			rc = WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : EXIT_INSTALLER;
		}
	}
	if (fstatat(stage, "package", &st, AT_SYMLINK_NOFOLLOW) == 0)
		rmtree_at(stage, "package", st.st_dev, 0);
	install_end(rc);
	return 1;
}

static int
worker_main(int argc, char **argv)
{
	// only a root process can do anything here, and only ours starts one: a user who runs this gets nothing
	if (geteuid() != 0 || argc < 6)
		return 1;
	umask(022);
	become_user((uid_t)strtoul(argv[3], NULL, 10), (gid_t)strtoul(argv[4], NULL, 10));
	as_root();
	if (strcmp(argv[2], "copy") == 0 && argc == 7)
		worker_copy(argv[5], argv[6]);
	else if (strcmp(argv[2], "remove") == 0 && argc == 6)
		worker_remove(argv[5]);
	else if (strcmp(argv[2], "cleanup") == 0)
		worker_cleanup(argv[5]);
	return 1;
}

// ---- the service ----

static int
run_worker(const char *op, uid_t uid, gid_t gid, const char *a, const char *b)
{
	char self[PATH_MAX], real[PATH_MAX], us[16], gs[16];
	uint32_t len = sizeof(self);
	int fds[2], status = 0, err = EIO;
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t attr;
	pid_t pid;

	if (_NSGetExecutablePath(self, &len) != 0 || realpath(self, real) == NULL || pipe(fds) != 0)
		return EIO;
	snprintf(us, sizeof(us), "%u", uid);
	snprintf(gs, sizeof(gs), "%u", gid);
	char *argv[8] = { real, "--worker", (char *)op, us, gs, (char *)a, (char *)b, NULL };
	char *envp[] = { "PATH=/usr/bin:/bin", NULL };
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_adddup2(&fa, fds[1], 1);
	posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
	posix_spawnattr_init(&attr);
	posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
	int rc = posix_spawn(&pid, real, &fa, &attr, argv, envp);
	posix_spawn_file_actions_destroy(&fa);
	posix_spawnattr_destroy(&attr);
	close(fds[1]);
	if (rc != 0) {
		close(fds[0]);
		return rc;
	}
	char line[32] = "";
	ssize_t n = read(fds[0], line, sizeof(line) - 1);
	close(fds[0]);
	if (n > 0)
		err = atoi(line);
	while (waitpid(pid, &status, 0) < 0 && errno == EINTR)
		;
	if (n <= 0)
		err = WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : EIO;
	return err;
}

// 0 when the form carries an authorization an administrator granted for the right
static OSStatus
authorized(const unsigned char *bytes, size_t len, const char *right)
{
	AuthorizationExternalForm form;
	AuthorizationRef ref = NULL;
	AuthorizationItem item = { right, 0, NULL, 0 };
	AuthorizationRights rights = { 1, &item };

	if (bytes == NULL || len != sizeof(form))
		return errAuthorizationInvalidRef;
	memcpy(&form, bytes, sizeof(form));
	OSStatus status = AuthorizationCreateFromExternalForm(&form, &ref);
	memset(&form, 0, sizeof(form));
	if (status != errAuthorizationSuccess)
		return status;
	status = AuthorizationCopyRights(ref, &rights, NULL, kAuthorizationFlagDefaults, NULL);
	AuthorizationFree(ref, kAuthorizationFlagDefaults);
	return status;
}

// what a message said, copied while the message is still the handler's: libxpc frees its contents when the handler
// returns, and the work runs later on the serial queue
struct job {
	xpc_connection_t peer;
	xpc_object_t reply;
	audit_token_t token;
	unsigned char form[sizeof(AuthorizationExternalForm)];
	size_t formlen;
	char op[16], a[PATH_MAX], b[PATH_MAX];
};

// what was asked, by whom and what came of it: one line each in a file only root reads. Paths come from a caller,
// so anything that is not printable is shown as ?
static void
record(const char *op, uid_t uid, pid_t pid, OSStatus auth, int err, const char *a, const char *b)
{
	char line[2 * PATH_MAX + 128];
	int n = snprintf(line, sizeof(line), "uid %u pid %d %s auth %d errno %d %s %s\n", uid, pid, op, (int)auth, err, a, b);
	int fd = open("/var/log/pdappinstall.log", O_WRONLY | O_APPEND | O_CREAT | O_NOFOLLOW, 0600);

	if (n < 0 || fd < 0)
		return;
	if ((size_t)n >= sizeof(line))
		n = (int)sizeof(line) - 1;
	for (int i = 0; i < n - 1; i++)
		if ((unsigned char)line[i] < 0x20 || line[i] == 0x7f)
			line[i] = '?';
	(void)!write(fd, line, (size_t)n);
	close(fd);
}

// the one install this service started. A service has one client, so there is never a second to tell apart, but the
// client is checked all the same
static struct {
	pid_t worker;
	int log;
	off_t shown;
	int done, result;
	uid_t uid;
	pid_t client;
	int clientversion;
} g_install = { .log = -1 };

// 64 lowercase hex digits
static int
digest_ok(const char *d)
{
	return strlen(d) == DIGEST_LEN && strspn(d, "0123456789abcdef") == DIGEST_LEN;
}

static int
start_install(uid_t uid, gid_t gid, const struct job *j)
{
	char self[PATH_MAX], real[PATH_MAX], us[16], gs[16], client[16], log[] = STAGE "/output.XXXXXX";
	uint32_t len = sizeof(self);
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t attr;

	if (g_install.worker != 0 && !g_install.done)
		return EBUSY;
	if (_NSGetExecutablePath(self, &len) != 0 || realpath(self, real) == NULL)
		return EIO;
	// what the installer prints goes to a file without a name: a pipe would break when the client leaves, and
	// the install with it
	if (mkdir(STAGE, 0700) != 0 && errno != EEXIST)
		return errno;
	int fd = mkstemp(log);
	if (fd < 0)
		return errno;
	unlink(log);
	fcntl(fd, F_SETFD, FD_CLOEXEC);
	fcntl(fd, F_SETFL, O_APPEND);
	snprintf(us, sizeof(us), "%u", uid);
	snprintf(gs, sizeof(gs), "%u", gid);
	snprintf(client, sizeof(client), "%d", (int)j->token.val[5]);
	char *argv[] = { real, "--install", us, gs, (char *)j->a, (char *)j->b, client, NULL };
	char *envp[] = { "PATH=/usr/bin:/bin", NULL };
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_adddup2(&fa, fd, 1);
	posix_spawn_file_actions_adddup2(&fa, fd, 2);
	posix_spawnattr_init(&attr);
	posix_spawnattr_setflags(&attr, POSIX_SPAWN_CLOEXEC_DEFAULT);
	pid_t pid;
	int rc = posix_spawn(&pid, real, &fa, &attr, argv, envp);
	posix_spawn_file_actions_destroy(&fa);
	posix_spawnattr_destroy(&attr);
	if (rc != 0) {
		close(fd);
		return rc;
	}
	if (g_install.log >= 0)
		close(g_install.log);
	g_install.worker = pid;
	g_install.log = fd;
	g_install.shown = 0;
	g_install.done = 0;
	g_install.uid = uid;
	g_install.client = (pid_t)j->token.val[5];
	g_install.clientversion = (int)j->token.val[7];
	return 0;
}

// what the install printed since the last time, after a short wait when that is nothing, and its result at the end
static int
progress(const struct job *j)
{
	char buf[16384];

	if (g_install.worker == 0 || g_install.uid != (uid_t)j->token.val[1] ||
	    g_install.client != (pid_t)j->token.val[5] || g_install.clientversion != (int)j->token.val[7]) {
		xpc_dictionary_set_bool(j->reply, "done", true);
		return EPERM;
	}
	for (int tries = 0;; tries++) {
		int status;

		// the exit is looked at before the output, so nothing printed at the very end is missed
		if (!g_install.done && waitpid(g_install.worker, &status, WNOHANG) == g_install.worker) {
			int code = WIFEXITED(status) ? WEXITSTATUS(status) : EIO;

			g_install.done = 1;
			g_install.result = code == EXIT_INSTALLER ? INSTALLER_FAILED : code;
			// a worker that was killed could not log its end
			if (!WIFEXITED(status))
				record("install-ended", g_install.uid, g_install.client, errAuthorizationSuccess, EIO, "", "");
		}
		ssize_t n = pread(g_install.log, buf, sizeof(buf), g_install.shown);
		if (n > 0) {
			g_install.shown += n;
			xpc_dictionary_set_data(j->reply, "output", buf, (size_t)n);
			return 0;
		}
		if (g_install.done) {
			xpc_dictionary_set_bool(j->reply, "done", true);
			return g_install.result;
		}
		if (tries == 10)
			return 0;
		usleep(30000);
	}
}

static void
handle(struct job *j)
{
	int err = EPERM;
	char right[sizeof(PKG_RIGHT) + DIGEST_LEN] = RIGHT;
	uid_t uid = (uid_t)j->token.val[1];
	gid_t gid = (gid_t)j->token.val[2];
	pid_t pid = (pid_t)j->token.val[5];
	// no token (pid 0) means the kernel did not vouch for anyone: that is not root, it is nobody
	OSStatus auth = errAuthorizationInvalidRef;
	int installing = strcmp(j->op, "install") == 0;

	if (strcmp(j->op, "progress") == 0) {
		// says only what an install this client was authorized for prints
		err = pid > 0 ? progress(j) : EPERM;
		auth = errAuthorizationSuccess;
		goto answer;
	}
	// a package's right carries the hash it was granted for, so the digest is part of what pdauthd checks
	if (installing) {
		if (!digest_ok(j->b))
			goto log;
		snprintf(right, sizeof(right), "%s%s", PKG_RIGHT, j->b);
	}
	if (pid > 0)
		auth = authorized(j->form, j->formlen, right);

	if (auth == errAuthorizationSuccess) {
		if (installing && j->a[0]) {
			err = start_install(uid, gid, j);
		} else if (strcmp(j->op, "copy") == 0 && j->a[0] && j->b[0]) {
			err = run_worker("copy", uid, gid, j->a, j->b);
			if (err != 0)
				run_worker("cleanup", uid, gid, j->b, NULL);
		} else if (strcmp(j->op, "remove") == 0 && j->a[0]) {
			err = run_worker("remove", uid, gid, j->a, NULL);
		}
	}
log:
	record(j->op, uid, pid, auth, err, j->a, j->b);
answer:
	xpc_dictionary_set_int64(j->reply, "errno", err);
	xpc_dictionary_set_int64(j->reply, "auth", auth);
	xpc_connection_send_message(j->peer, j->reply);
	xpc_release(j->reply);
	xpc_release(j->peer);
	memset(j, 0, sizeof(*j));
	free(j);
}

static dispatch_queue_t g_queue;

void xpc_dictionary_get_audit_token(xpc_object_t, audit_token_t *);

static void
peer_event(xpc_connection_t peer)
{
	xpc_connection_set_event_handler(peer, ^(xpc_object_t msg) {
		if (xpc_get_type(msg) != XPC_TYPE_DICTIONARY)
			return;
		struct job *j = calloc(1, sizeof(*j));
		const char *str;
		size_t len = 0;
		const void *bytes;

		if (j == NULL)
			return;
		j->reply = xpc_dictionary_create_reply(msg);
		if (j->reply == NULL) {
			free(j);
			return;
		}
		// who is asking: the kernel's audit token of this message, not anything the message says
		xpc_dictionary_get_audit_token(msg, &j->token);
		if ((bytes = xpc_dictionary_get_data(msg, "auth", &len)) != NULL && len == sizeof(j->form)) {
			memcpy(j->form, bytes, len);
			j->formlen = len;
		}
		if ((str = xpc_dictionary_get_string(msg, "op")) != NULL)
			strlcpy(j->op, str, sizeof(j->op));
		if ((str = xpc_dictionary_get_string(msg, "src")) != NULL || (str = xpc_dictionary_get_string(msg, "path")) != NULL)
			strlcpy(j->a, str, sizeof(j->a));
		if ((str = xpc_dictionary_get_string(msg, "dest")) != NULL || (str = xpc_dictionary_get_string(msg, "sha256")) != NULL)
			strlcpy(j->b, str, sizeof(j->b));
		j->peer = peer;
		xpc_retain(peer);
		// one operation at a time
		dispatch_async(g_queue, ^{
			handle(j);
		});
	});
	xpc_connection_resume(peer);
}

int
main(int argc, char **argv)
{
	if (argc >= 2 && strcmp(argv[1], "--worker") == 0)
		return worker_main(argc, argv);
	if (argc >= 2 && strcmp(argv[1], "--install") == 0)
		return install_main(argc, argv);
	g_queue = dispatch_queue_create("org.puredarwin.appinstall.work", DISPATCH_QUEUE_SERIAL);
	xpc_main((xpc_connection_handler_t)peer_event);
	return 0;
}
