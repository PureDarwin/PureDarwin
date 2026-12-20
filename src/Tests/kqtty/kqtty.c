// kqtty.c - kevent EVFILT_READ/EVFILT_WRITE on stdin, stdout, /dev/console, a pty and a pipe
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// cc -o kqtty kqtty.c && ./kqtty, run once on the serial console and once in Terminal or over ssh.
// Every line must say ok, /dev/null answers EINVAL as on macOS (it has no kqueue filter there either).
#include <sys/event.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int fails;

static void
try(const char *what, int fd, int want)
{
	for (int f = 0; f < 2; f++) {
		struct kevent kev, out;
		int kq = kqueue(), r, err = 0;

		EV_SET(&kev, fd, f ? EVFILT_WRITE : EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, 0);
		r = kevent(kq, &kev, 1, &out, 1, &(struct timespec){ 0, 0 });
		if (r < 0)
			err = errno;
		else if (r == 1 && (out.flags & EV_ERROR))
			err = (int)out.data;
		if (err != want)
			fails++;
		printf("%-12s %-5s %s%s\n", what, f ? "write" : "read", err ? strerror(err) : "ok", err != want ? "  <- FAIL" : "");
		close(kq);
	}
}

int
main(void)
{
	int p[2], m = posix_openpt(O_RDWR | O_NOCTTY), s, n, c;

	grantpt(m);
	unlockpt(m);
	s = open(ptsname(m), O_RDWR | O_NOCTTY);
	pipe(p);
	try("stdin", 0, 0);
	try("stdout", 1, 0);
	try("pty-slave", s, 0);
	try("pty-master", m, 0);
	try("pipe-r", p[0], 0);
	try("pipe-w", p[1], 0);
	if ((c = open("/dev/console", O_RDWR | O_NOCTTY)) >= 0)
		try("/dev/console", c, 0);
	n = open("/dev/null", O_RDWR);
	try("/dev/null", n, EINVAL);
	printf("kqtty: %s\n", fails ? "FAIL" : "PASS");
	return fails != 0;
}
