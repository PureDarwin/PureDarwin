// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
/*
 * PureDarwin console login helper.
 *
 * launchd opens StandardInPath with O_NOCTTY, so a direct /bin/zsh
 * LaunchDaemon has file descriptors for /dev/console but no controlling tty.
 * Keep the tty setup out of PID 1: launchd supervises this helper, and this
 * helper creates the console session then execs the real login shell.
 *
 * The tty setup follows the classic getty dance so it is robust on a serial
 * console (serial=3): open NON-BLOCKING so we never wedge in the tty open
 * waiting for carrier (DCD) - that carrier-wait is exactly the intermittent
 * "sometimes I get a shell, sometimes I don't" boot hang - then force CLOCAL
 * (ignore carrier), clear O_NONBLOCK, and acquire the controlling terminal.
 */
#include <sys/ioctl.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <termios.h>
#include <unistd.h>

static int g_trace_fd = -1;

static void
ctrace(const char *msg)
{
	if (g_trace_fd >= 0) {
		(void)write(g_trace_fd, msg, strlen(msg));
	}
}

/* The desktop's startup account, loginwindow's autoLoginUser, gets the console too. */
static struct passwd *
autologin_user(void)
{
	static const char key[] = "<key>autoLoginUser</key>";
	char buf[4096], name[256], *p, *e;
	ssize_t n;
	int fd = open("/Library/Preferences/com.apple.loginwindow.plist", O_RDONLY);

	if (fd < 0)
		return NULL;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return NULL;
	buf[n] = '\0';
	if ((p = strstr(buf, key)) == NULL || (p = strstr(p + sizeof(key) - 1, "<string>")) == NULL)
		return NULL;
	p += 8;
	if ((e = strstr(p, "</string>")) == NULL || e == p || (size_t)(e - p) >= sizeof(name))
		return NULL;
	memcpy(name, p, (size_t)(e - p));
	name[e - p] = '\0';
	return getpwnam(name);
}

int
main(void)
{
	const char *tty = "/dev/console";

	g_trace_fd = open(tty, O_WRONLY | O_NOCTTY | O_NONBLOCK);
	ctrace("pd-console-login: start\n");

	if (setsid() < 0 && errno != EPERM) {
		ctrace("pd-console-login: setsid failed\n");
		_exit(126);
	}
	ctrace("pd-console-login: setsid ok\n");

	/* Non-blocking open: never wait on carrier. */
	int fd = open(tty, O_RDWR | O_NOCTTY | O_NONBLOCK);
	if (fd < 0) {
		ctrace("pd-console-login: open failed\n");
		_exit(126);
	}
	ctrace("pd-console-login: open ok\n");

	/* Ignore modem carrier so reads/writes and the controlling-tty grab don't
	 * stall when DCD is deasserted on the serial line. */
	struct termios t;
	if (tcgetattr(fd, &t) == 0) {
		t.c_cflag |= CLOCAL;
		(void)tcsetattr(fd, TCSANOW, &t);
		ctrace("pd-console-login: CLOCAL set\n");
	} else {
		ctrace("pd-console-login: tcgetattr failed (continuing)\n");
	}

	/* Back to blocking for normal shell I/O. */
	int fl = fcntl(fd, F_GETFL, 0);
	if (fl >= 0) {
		(void)fcntl(fd, F_SETFL, fl & ~O_NONBLOCK);
	}

	if (ioctl(fd, TIOCSCTTY, 0) < 0) {
		ctrace("pd-console-login: TIOCSCTTY failed (continuing)\n");
	} else {
		ctrace("pd-console-login: TIOCSCTTY ok\n");
	}

	(void)dup2(fd, STDIN_FILENO);
	(void)dup2(fd, STDOUT_FILENO);
	(void)dup2(fd, STDERR_FILENO);
	if (fd > STDERR_FILENO) {
		(void)close(fd);
	}

	struct passwd *pw = autologin_user();

	if (pw != NULL && pw->pw_uid != 0) {
		if (setgid(pw->pw_gid) != 0 || initgroups(pw->pw_name, (int)pw->pw_gid) != 0 ||
		    setuid(pw->pw_uid) != 0) {
			ctrace("pd-console-login: cannot become the startup account\n");
			_exit(126);
		}
		setenv("HOME", pw->pw_dir, 1);
		setenv("USER", pw->pw_name, 1);
		setenv("LOGNAME", pw->pw_name, 1);
		if (chdir(pw->pw_dir) != 0)
			(void)chdir("/");
	} else {
		setenv("HOME", "/var/root", 1);
		setenv("USER", "root", 1);
		setenv("LOGNAME", "root", 1);
	}
	setenv("SHELL", "/bin/zsh", 1);
	setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
	setenv("TERM", "vt220", 0);
	{
		char runtime_dir[64];
		if (snprintf(runtime_dir, sizeof(runtime_dir), "/tmp/runtime-%u",
		             (unsigned)getuid()) < (int)sizeof(runtime_dir)) {
			if (mkdir(runtime_dir, 0700) < 0 && errno != EEXIST)
				ctrace("pd-console-login: XDG runtime mkdir failed\n");
			else if (chmod(runtime_dir, 0700) < 0)
				ctrace("pd-console-login: XDG runtime chmod failed\n");
			else
				setenv("XDG_RUNTIME_DIR", runtime_dir, 1);
		}
	}

	char *argv[] = { "/bin/zsh", "-l", NULL };
	ctrace("pd-console-login: exec /bin/zsh\n");
	execv(argv[0], argv);
	ctrace("pd-console-login: execv failed\n");
	_exit(127);
}
