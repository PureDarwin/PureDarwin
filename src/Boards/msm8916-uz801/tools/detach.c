// SPDX-License-Identifier: MIT
// detach CMD...: runs CMD in a session of its own, so it outlives the adb shell that started it
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>

int
main(int argc, char **argv)
{
	if (argc < 2) {
		fprintf(stderr, "usage: detach command [args...]\n");
		return 2;
	}
	pid_t pid = fork();
	if (pid < 0)
		return 1;
	if (pid > 0)
		return 0;
	setsid();
	int null = open("/dev/null", O_RDWR);
	// nothing left on the caller's terminal or pipe, a shell waiting on it would never return
	if (null >= 0) {
		dup2(null, 0);
		dup2(null, 1);
		dup2(null, 2);
	}
	execvp(argv[1], argv + 1);
	perror(argv[1]);
	return 127;
}
