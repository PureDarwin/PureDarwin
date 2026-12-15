/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */

/*
 * uptime: the time, how long the system has been up, the logged-in users and the load
 * averages, in the layout of the macOS uptime(1) line. Apple's w carries uptime too but
 * needs libxo, which PureDarwin does not ship yet.
 */
#include <sys/types.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <utmpx.h>

int
main(int argc, char *argv[])
{
	struct timeval boot;
	size_t len = sizeof(boot);
	int mib[2] = { CTL_KERN, KERN_BOOTTIME };
	time_t now, up;
	struct utmpx *u;
	int users = 0;
	double load[3];
	char clock[16];

	(void)argv;
	if (argc > 1) {
		fprintf(stderr, "usage: uptime\n");
		return 1;
	}
	time(&now);
	strftime(clock, sizeof(clock), "%k:%M", localtime(&now));
	printf("%s ", clock);

	if (sysctl(mib, 2, &boot, &len, NULL, 0) == 0 && boot.tv_sec != 0) {
		long days, hours, mins;

		up = now - boot.tv_sec + 30;
		days = up / 86400;
		up %= 86400;
		hours = up / 3600;
		mins = (up % 3600) / 60;
		printf(" up");
		if (days > 0)
			printf(" %ld day%s,", days, days > 1 ? "s" : "");
		if (hours > 0 && mins > 0)
			printf(" %2ld:%02ld,", hours, mins);
		else if (hours > 0)
			printf(" %ld hr%s,", hours, hours > 1 ? "s" : "");
		else if (mins > 0)
			printf(" %ld min%s,", mins, mins > 1 ? "s" : "");
		else
			printf(" %ld secs,", (long)(up % 60));
	}

	setutxent();
	while ((u = getutxent()) != NULL)
		if (u->ut_type == USER_PROCESS)
			users++;
	endutxent();
	printf(" %d user%s", users, users != 1 ? "s" : "");

	if (getloadavg(load, 3) == 3)
		printf(", load averages: %.2f %.2f %.2f", load[0], load[1], load[2]);
	printf("\n");
	return 0;
}
