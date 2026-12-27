/* swc: libswc/xserver.c
 *
 * Copyright (c) 2013 Michael Forney
 *
 * Based in part upon xwayland/launcher.c from weston, which is
 *
 *     Copyright © 2011 Intel Corporation
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */

#include "xserver.h"
#include "internal.h"
#include "util.h"
#include "xwm.h"

#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <wayland-server.h>

#ifdef __APPLE__
// libnotify is in libSystem, the SDK here has no header for it
uint32_t notify_register_file_descriptor(const char *name, int *notify_fd, int flags, int *out_token);
#endif

#define LOCK_FMT "/tmp/.X%d-lock"
#define SOCKET_DIR "/tmp/.X11-unix"
#define SOCKET_FMT SOCKET_DIR "/X%d"
#define XWAYLAND_PATH "/usr/bin/Xwayland"
#ifdef __APPLE__
// A stopgap: our X server draws without the graphics card and has no DRI3, so where there is a card, the one of the
// Linux system elftrans-bootstrap made is used, once it is installed. It goes when ours can do the same
#define LINUX_SYSTEM "/var/linux/default"
#define ELFTRANS_PATH "/usr/bin/elftrans"
#endif
// loginwindow posts this after it lends the display to someone else
#define SESSION_NOTIFICATION "org.puredarwin.session.display"
// seconds without an X client before the server exits
#define IDLE_EXIT "10"
#define START_TIMEOUT_MS 30000

#ifndef SOCK_CLOEXEC
// Darwin takes no such flag, set_cloexec marks the descriptor right after
#define SOCK_CLOEXEC 0
#endif

static struct {
	int display;
	char display_name[16];
	int abstract_fd, unix_fd;
	bool open;
	// waits for the first X client while no server runs
	struct wl_event_source *listen_source[2];
	struct wl_event_source *ready_source, *retry_timer, *reap_timer, *start_timer;
	int ready_fd, wm_fd;
	pid_t pid, dead_pid;
	// who the server runs as, and who the listening socket was made for
	uid_t uid, socket_uid;
	unsigned failures;
	bool ready, xwm_initialized;
	// the running one is the Linux system's, and that one did not start in this session
	bool linux_server, linux_failed;
} xserver = {.abstract_fd = -1, .unix_fd = -1, .ready_fd = -1, .wm_fd = -1};

struct swc_xserver swc_xserver;

static void
arm(void);

static void
set_cloexec(int fd)
{
	if (fd >= 0)
		fcntl(fd, F_SETFD, FD_CLOEXEC);
}

static void
close_fd(int *fd)
{
	if (*fd >= 0)
		close(*fd);
	*fd = -1;
}

static void
remove_source(struct wl_event_source **source)
{
	if (*source)
		wl_event_source_remove(*source);
	*source = NULL;
}

static int
open_socket(struct sockaddr_un *addr)
{
	int fd;

	if ((fd = socket(PF_LOCAL, SOCK_STREAM | SOCK_CLOEXEC, 0)) < 0) {
		goto error0;
	}
	set_cloexec(fd);

	/* Unlink the socket location in case it was being used by a process which
	 * left around a stale lockfile. */
	unlink(addr->sun_path);

	if (bind(fd, (struct sockaddr *)addr, sizeof(*addr)) < 0) {
		goto error1;
	}

	// clients queue here while the server starts
	if (listen(fd, 64) < 0) {
		goto error2;
	}

	return fd;

error2:
	if (addr->sun_path[0]) {
		unlink(addr->sun_path);
	}
error1:
	close(fd);
error0:
	return -1;
}

// only our own directory with the sticky bit keeps another user from putting a socket in place of ours
static bool
prepare_socket_dir(void)
{
	struct stat st;

	if (mkdir(SOCKET_DIR, 01777) != 0 && errno != EEXIST)
		return false;
	if (lstat(SOCKET_DIR, &st) != 0 || !S_ISDIR(st.st_mode) ||
	    (st.st_uid != 0 && st.st_uid != geteuid())) {
		ERROR("%s belongs to someone else, no X11 programs\n", SOCKET_DIR);
		return false;
	}
	// the umask took the write bits from mkdir's mode
	if (st.st_uid == geteuid() && chmod(SOCKET_DIR, 01777) != 0)
		return false;
	return true;
}

// loginwindow gives the compositor's own socket to whoever is logged in, so its owner is the session's user
static uid_t
session_uid(void)
{
	const char *dir = getenv("XDG_RUNTIME_DIR"), *name = getenv("WAYLAND_DISPLAY");
	char path[1024];
	struct stat st;

	if (geteuid() != 0 || !dir || !name)
		return geteuid();
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	return stat(path, &st) == 0 ? st.st_uid : 0;
}

// in a user's session anyone may knock, the server itself only lets in the user it runs as, and root. One that
// would run as root, before the login, is not even started for anyone else
static void
set_socket_mode(void)
{
	char path[64];

	snprintf(path, sizeof(path), SOCKET_FMT, xserver.display);
	xserver.socket_uid = session_uid();
	chmod(path, xserver.socket_uid == 0 ? 0700 : 0777);
}

static bool
open_display(void)
{
	char lock_name[64], pid[12];
	int lock_fd;
	struct sockaddr_un addr = {.sun_family = AF_LOCAL};

	if (!prepare_socket_dir())
		return false;
	xserver.display = 0;

	/* Create X lockfile and server sockets */
	goto begin;

retry2:
	close_fd(&xserver.abstract_fd);
#ifdef __linux__
retry1:
#endif
	unlink(lock_name);
retry0:
	if (++xserver.display > 32) {
		ERROR("No open display in first 32\n");
		return false;
	}

begin:
	snprintf(lock_name, sizeof(lock_name), LOCK_FMT, xserver.display);
	lock_fd = open(lock_name, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0444);

	if (lock_fd == -1) {
		char *end;
		pid_t owner;
		ssize_t length;

		/* Check if the owning process is still alive. */
		if ((lock_fd = open(lock_name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK)) == -1) {
			goto retry0;
		}

		length = read(lock_fd, pid, sizeof(pid) - 1);
		close(lock_fd);
		if (length != sizeof(pid) - 1) {
			goto retry0;
		}

		pid[sizeof(pid) - 1] = '\0';
		owner = strtol(pid, &end, 10);

		if (end != pid + 10) {
			goto retry0;
		}

		// a lock with our own pid is left from before a reboot, pids repeat early in a boot
		if (owner != getpid() && (kill(owner, 0) == 0 || errno != ESRCH)) {
			goto retry0;
		}

		if (unlink(lock_name) != 0) {
			goto retry0;
		}

		goto begin;
	}

	snprintf(pid, sizeof(pid), "%10d\n", getpid());
	if (write(lock_fd, pid, sizeof(pid) - 1) != sizeof(pid) - 1) {
		ERROR("Failed to write PID file\n");
		unlink(lock_name);
		close(lock_fd);
		return false;
	}

	close(lock_fd);

#ifdef __linux__
	/* Bind to abstract socket */
	addr.sun_path[0] = '\0';
	snprintf(addr.sun_path + 1, sizeof(addr.sun_path) - 1, SOCKET_FMT,
	         xserver.display);
	if ((xserver.abstract_fd = open_socket(&addr)) < 0) {
		goto retry1;
	}
#endif

	/* Bind to unix socket */
	snprintf(addr.sun_path, sizeof(addr.sun_path), SOCKET_FMT, xserver.display);
	if ((xserver.unix_fd = open_socket(&addr)) < 0) {
		goto retry2;
	}
	set_socket_mode();

	snprintf(xserver.display_name, sizeof(xserver.display_name), ":%d",
	         xserver.display);
	setenv("DISPLAY", xserver.display_name, true);
	xserver.open = true;

	return true;
}

static void
close_display(void)
{
	char path[64];

	if (!xserver.open)
		return;
	xserver.open = false;
	close_fd(&xserver.abstract_fd);
	close_fd(&xserver.unix_fd);

	snprintf(path, sizeof(path), SOCKET_FMT, xserver.display);
	unlink(path);
	snprintf(path, sizeof(path), LOCK_FMT, xserver.display);
	unlink(path);

	unsetenv("DISPLAY");
}

// the child's descriptors, at fixed numbers so everything above them can be closed
enum {
	CHILD_WAYLAND = 3,
	CHILD_WM,
	CHILD_READY,
	CHILD_LISTEN,
	CHILD_LISTEN_ABSTRACT,
	CHILD_END,
};

// who the server runs as, looked up before the fork
struct identity {
	uid_t uid;
	gid_t gid;
	gid_t groups[16];
	int group_count;
};

static bool
look_up(uid_t uid, struct identity *who)
{
	struct passwd *pw = getpwuid(uid);
#ifdef __APPLE__
	int list[16];
#else
	gid_t list[16];
#endif

	if (!pw)
		return false;
	who->uid = uid;
	who->gid = pw->pw_gid;
	who->group_count = ARRAY_LENGTH(list);
	if (getgrouplist(pw->pw_name, pw->pw_gid, list, &who->group_count) < 0)
		who->group_count = ARRAY_LENGTH(list);
	for (int i = 0; i < who->group_count; i++)
		who->groups[i] = list[i];
	return true;
}

// the Linux system to run the X server of, NULL for our own
static const char *
linux_system(void)
{
#ifdef __APPLE__
	static char root[PATH_MAX];
	char path[PATH_MAX + 32];
	struct stat st;

	if (!swc_xserver.gpu || xserver.linux_failed || access(ELFTRANS_PATH, X_OK) != 0 || !realpath(LINUX_SYSTEM, root))
		return NULL;
	snprintf(path, sizeof(path), "%s/usr/bin/Xwayland", root);
	// only one root installed
	if (stat(root, &st) != 0 || st.st_uid != 0 || (st.st_mode & 022) || stat(path, &st) != 0 || !S_ISREG(st.st_mode) ||
	    st.st_uid != 0 || (st.st_mode & 022) || !(st.st_mode & 0111))
		return NULL;
	return root;
#else
	return NULL;
#endif
}

static void
run_server(const int fds[CHILD_END], const struct identity *who, const char *linux_root)
{
	char cache[PATH_MAX + 64], *path = XWAYLAND_PATH;
	char *argv[24], *envp[8], home[1100], wayland[32], wm[8], ready[8], listen_fd[8], abstract[8];
	int moved[CHILD_END], argc = 0, envc = 0, limit = getdtablesize();
	sigset_t none;

	// out of the way of the numbers they are about to get, then into place without close on exec
	for (int i = CHILD_WAYLAND; i < CHILD_END; i++) {
		moved[i] = fds[i] < 0 ? -1 : fcntl(fds[i], F_DUPFD, CHILD_END);
		if (fds[i] >= 0 && moved[i] < 0)
			_exit(126);
	}
	for (int i = CHILD_WAYLAND; i < CHILD_END; i++) {
		if (moved[i] >= 0 && dup2(moved[i], i) < 0)
			_exit(126);
	}
	// the server runs as the user and must not get at the compositor's devices
	for (int i = fds[CHILD_LISTEN_ABSTRACT] < 0 ? CHILD_LISTEN_ABSTRACT : CHILD_END; i < limit; i++)
		close(i);

	if (who->uid != geteuid() &&
	    (setgroups(who->group_count, who->groups) != 0 || setgid(who->gid) != 0 || setuid(who->uid) != 0 ||
	     setuid(0) == 0))
		_exit(126);
	chdir("/");

	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
	signal(SIGPIPE, SIG_DFL);

	snprintf(home, sizeof(home), "XDG_RUNTIME_DIR=/var/run/user/%u", (unsigned)who->uid);
	snprintf(wayland, sizeof(wayland), "WAYLAND_SOCKET=%d", CHILD_WAYLAND);
	envp[envc++] = home;
	envp[envc++] = wayland;
	envp[envc++] = "PATH=/usr/bin:/bin:/usr/sbin:/sbin";
	envp[envc++] = "LANG=en_US.UTF-8";
#ifdef __APPLE__
	if (linux_root) {
		snprintf(cache, sizeof(cache), "ELFTRANS_CACHE_DIR=%s/var/cache/elftrans", linux_root);
		envp[envc++] = cache;
		path = ELFTRANS_PATH;
		argv[argc++] = "elftrans";
		argv[argc++] = "--root";
		argv[argc++] = (char *)linux_root;
		argv[argc++] = XWAYLAND_PATH;
	}
#endif
	envp[envc] = NULL;

	snprintf(wm, sizeof(wm), "%d", CHILD_WM);
	snprintf(ready, sizeof(ready), "%d", CHILD_READY);
	snprintf(listen_fd, sizeof(listen_fd), "%d", CHILD_LISTEN);
	snprintf(abstract, sizeof(abstract), "%d", CHILD_LISTEN_ABSTRACT);
	if (!linux_root)
		argv[argc++] = "Xwayland";
	argv[argc++] = xserver.display_name;
	argv[argc++] = "-rootless";
	argv[argc++] = "-terminate";
	argv[argc++] = IDLE_EXIT;
	argv[argc++] = "-nolisten";
	argv[argc++] = "tcp";
	argv[argc++] = "-listenfd";
	argv[argc++] = listen_fd;
	if (fds[CHILD_LISTEN_ABSTRACT] >= 0) {
		argv[argc++] = "-listenfd";
		argv[argc++] = abstract;
	}
	argv[argc++] = "-displayfd";
	argv[argc++] = ready;
	argv[argc++] = "-wm";
	argv[argc++] = wm;
	argv[argc] = NULL;
	execve(path, argv, envp);
	_exit(127);
}

// the event loop here hears no SIGCHLD, so an ended server is collected from a timer
static int
handle_reap(void *data)
{
	pid_t pid = xserver.dead_pid;

	(void)data;
	if (pid > 0 && waitpid(pid, NULL, WNOHANG) == 0) {
		static int ticks;

		if (++ticks % 10 == 0)
			kill(pid, SIGKILL);
		wl_event_source_timer_update(xserver.reap_timer, 100);
		return 0;
	}
	xserver.dead_pid = 0;
	return 0;
}

static int
handle_retry(void *data)
{
	(void)data;
	arm();
	return 0;
}

// after the server is gone, by itself or not: forget it, and wait for the next X client
static void
server_ended(void)
{
	pid_t pid = xserver.pid;
	bool started = xserver.ready;

	if (pid <= 0)
		return;
	xserver.pid = 0;
	xserver.ready = false;
	remove_source(&xserver.ready_source);
	wl_event_source_timer_update(xserver.start_timer, 0);
	close_fd(&xserver.ready_fd);
	if (xserver.xwm_initialized) {
		xserver.xwm_initialized = false;
		xwm_finalize();
	}
	close_fd(&xserver.wm_fd);
	kill(pid, SIGTERM);
	// one not collected yet is waited for here, it has had its SIGKILL long ago
	if (xserver.dead_pid > 0) {
		kill(xserver.dead_pid, SIGKILL);
		waitpid(xserver.dead_pid, NULL, 0);
	}
	xserver.dead_pid = pid;
	wl_event_source_timer_update(xserver.reap_timer, 20);

	if (!started && xserver.linux_server) {
		ERROR("The Linux system's Xwayland did not start, using our own\n");
		xserver.linux_failed = true;
		arm();
		return;
	}

	// a server that cannot even start is tried less and less often
	xserver.failures = started ? 0 : xserver.failures + 1;
	if (xserver.failures == 0)
		arm();
	else
		wl_event_source_timer_update(xserver.retry_timer, 1000 << MIN(xserver.failures, 6));
}

static void
handle_client_destroy(struct wl_listener *listener, void *data)
{
	(void)listener;
	(void)data;
	swc_xserver.client = NULL;
	server_ended();
}

static struct wl_listener client_destroy_listener = {
    .notify = handle_client_destroy,
};

// ends in server_ended through the client's destroy listener
static void
stop_server(void)
{
	if (swc_xserver.client)
		wl_client_destroy(swc_xserver.client);
}

static int
handle_start_timeout(void *data)
{
	(void)data;
	if (xserver.pid > 0 && !xserver.ready) {
		ERROR("Xwayland did not start in time\n");
		stop_server();
	}
	return 0;
}

static void
wm_lost(void *data)
{
	(void)data;
	stop_server();
}

void
xserver_wm_lost(void)
{
	// not from inside the window manager's own event handler
	wl_event_loop_add_idle(swc.event_loop, wm_lost, NULL);
}

// the server writes its display number once it is up
static int
handle_ready(int fd, uint32_t mask, void *data)
{
	char buffer[64];
	ssize_t length = read(fd, buffer, sizeof(buffer));

	(void)mask;
	(void)data;
	if (length < 0 && (errno == EAGAIN || errno == EINTR))
		return 0;
	if (length > 0 && !memchr(buffer, '\n', length))
		return 0;
	remove_source(&xserver.ready_source);
	close_fd(&xserver.ready_fd);
	wl_event_source_timer_update(xserver.start_timer, 0);
	if (length <= 0) {
		stop_server();
		return 0;
	}

	// xcb owns the descriptor from here, whether it works or not
	fd = xserver.wm_fd;
	xserver.wm_fd = -1;
	if (!xwm_initialize(fd)) {
		ERROR("Failed to initialize X window manager\n");
		stop_server();
		return 0;
	}
	xserver.ready = true;
	xserver.xwm_initialized = true;
	return 0;
}

static bool
start_server(void)
{
	int wl[2], wm[2], ready[2], fds[CHILD_END], size = 1 << 20;
	struct identity who;
	const char *linux_root;
	pid_t pid;

	if (!look_up(session_uid(), &who))
		return false;
	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, wl) != 0)
		goto error0;
	if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, wm) != 0)
		goto error1;
	if (pipe(ready) != 0)
		goto error2;
	for (int i = 0; i < 2; i++) {
		set_cloexec(wl[i]);
		set_cloexec(wm[i]);
		set_cloexec(ready[i]);
		// room for the window manager's requests while the server is busy, writing them blocks the desktop
		setsockopt(wm[i], SOL_SOCKET, SO_SNDBUF, &size, sizeof(size));
		setsockopt(wm[i], SOL_SOCKET, SO_RCVBUF, &size, sizeof(size));
	}
	fcntl(ready[0], F_SETFL, O_NONBLOCK);

	xserver.uid = who.uid;
	fds[CHILD_WAYLAND] = wl[1];
	fds[CHILD_WM] = wm[1];
	fds[CHILD_READY] = ready[1];
	fds[CHILD_LISTEN] = xserver.unix_fd;
	fds[CHILD_LISTEN_ABSTRACT] = xserver.abstract_fd;

	if (!(xserver.ready_source = wl_event_loop_add_fd(swc.event_loop, ready[0], WL_EVENT_READABLE,
	                                                  handle_ready, NULL)))
		goto error3;

	linux_root = linux_system();
	xserver.linux_server = linux_root != NULL;
	pid = fork();
	if (pid == 0)
		run_server(fds, &who, linux_root);
	if (pid < 0) {
		ERROR("fork() failed when trying to start X server: %s\n", strerror(errno));
		goto error4;
	}

	close(wl[1]);
	close(wm[1]);
	close(ready[1]);
	xserver.pid = pid;
	swc_xserver.pid = pid;
	xserver.ready = false;
	xserver.ready_fd = ready[0];
	xserver.wm_fd = wm[0];
	wl_event_source_timer_update(xserver.start_timer, START_TIMEOUT_MS);

	if (!(swc_xserver.client = wl_client_create(swc.display, wl[0]))) {
		close(wl[0]);
		server_ended();
		return true;
	}
	wl_client_add_destroy_listener(swc_xserver.client, &client_destroy_listener);
	return true;

error4:
	remove_source(&xserver.ready_source);
error3:
	close(ready[0]);
	close(ready[1]);
error2:
	close(wm[0]);
	close(wm[1]);
error1:
	close(wl[0]);
	close(wl[1]);
error0:
	return false;
}

static void
disarm(void)
{
	remove_source(&xserver.listen_source[0]);
	remove_source(&xserver.listen_source[1]);
}

// an X client connected, the server takes over the sockets and accepts it itself
static int
handle_connection(int fd, uint32_t mask, void *data)
{
	(void)fd;
	(void)mask;
	(void)data;
	disarm();
	if (!start_server()) {
		ERROR("Could not start Xwayland: %s\n", strerror(errno));
		wl_event_source_timer_update(xserver.retry_timer, 5000);
	}
	return 0;
}

static void
arm(void)
{
	int fds[2] = {xserver.unix_fd, xserver.abstract_fd};

	if (!xserver.open || xserver.pid > 0)
		return;
	for (int i = 0; i < 2; i++) {
		if (fds[i] >= 0 && !xserver.listen_source[i])
			xserver.listen_source[i] =
			    wl_event_loop_add_fd(swc.event_loop, fds[i], WL_EVENT_READABLE, handle_connection, NULL);
	}
}

#ifdef __APPLE__
// the last user's server had the socket too, the next user's clients queue at one that only we have
static void
renew_socket(void)
{
	struct sockaddr_un addr = {.sun_family = AF_LOCAL};

	disarm();
	close_fd(&xserver.unix_fd);
	snprintf(addr.sun_path, sizeof(addr.sun_path), SOCKET_FMT, xserver.display);
	if ((xserver.unix_fd = open_socket(&addr)) < 0)
		ERROR("Could not open %s again: %s\n", addr.sun_path, strerror(errno));
	set_socket_mode();
	arm();
}

// a server started for one user never outlives their session, the next one gets a server of their own
static int
handle_session(int fd, uint32_t mask, void *data)
{
	int token;

	(void)mask;
	(void)data;
	while (read(fd, &token, sizeof(token)) == sizeof(token))
		;
	if (!xserver.open)
		return 0;
	if (xserver.pid > 0 && session_uid() != xserver.uid)
		stop_server();
	if (session_uid() != xserver.socket_uid) {
		xserver.linux_failed = false;
		renew_socket();
	}
	return 0;
}

static void
watch_session(void)
{
	int fd, token;

	if (notify_register_file_descriptor(SESSION_NOTIFICATION, &fd, 0, &token) != 0)
		return;
	set_cloexec(fd);
	fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	wl_event_loop_add_fd(swc.event_loop, fd, WL_EVENT_READABLE, handle_session, NULL);
}
#endif

bool
xserver_initialize(void)
{
	// an image can leave the server out, the desktop then has no DISPLAY
	if (access(XWAYLAND_PATH, X_OK) != 0)
		return false;
	xserver.retry_timer = wl_event_loop_add_timer(swc.event_loop, handle_retry, NULL);
	xserver.reap_timer = wl_event_loop_add_timer(swc.event_loop, handle_reap, NULL);
	xserver.start_timer = wl_event_loop_add_timer(swc.event_loop, handle_start_timeout, NULL);
	if (!xserver.retry_timer || !xserver.reap_timer || !xserver.start_timer || !open_display()) {
		ERROR("Failed to get X lockfile and sockets\n");
		return false;
	}
#ifdef __APPLE__
	watch_session();
#endif
	arm();
	return true;
}

void
xserver_finalize(void)
{
	bool was_open = xserver.open;

	// closed first so nothing is armed again
	close_display();
	if (!was_open)
		return;
	disarm();
	stop_server();
	if (xserver.dead_pid > 0)
		kill(xserver.dead_pid, SIGKILL);
	remove_source(&xserver.retry_timer);
	remove_source(&xserver.reap_timer);
	remove_source(&xserver.start_timer);
}
