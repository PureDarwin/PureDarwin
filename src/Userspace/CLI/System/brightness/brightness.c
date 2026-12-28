// brightness.c - reads and sets the built-in screen's brightness and turns the screen off and on
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include "pdpanel.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int
usage(FILE *out)
{
	fprintf(out,
	    "usage: brightness            print the brightness of the built-in screen\n"
	    "       brightness 40         set it to 40 percent, 0 is the lowest level that can be seen\n"
	    "       brightness +10        10 percent brighter\n"
	    "       brightness -10        10 percent darker\n"
	    "       brightness off        turn the screen off, any key or the mouse turns it on again\n"
	    "       brightness on         turn the screen on\n");
	return out == stdout ? 0 : 2;
}

static int
result(kern_return_t kr, const char *what)
{
	if (kr == KERN_SUCCESS)
		return 0;
	if (kr == kIOReturnNotPrivileged)
		fprintf(stderr, "brightness: only root and the person logged in at the screen can change it\n");
	else if (kr == kIOReturnUnsupported)
		fprintf(stderr, "brightness: this screen cannot be %s from here\n", what);
	else
		fprintf(stderr, "brightness: the screen could not be %s (0x%x)\n", what, kr);
	return 1;
}

int
main(int argc, char **argv)
{
	struct pdpanel panel;
	int status;

	if (argc == 2 && (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0))
		return usage(stdout);
	if (argc > 2)
		return usage(stderr);
	if (argc == 2 && strcmp(argv[1], "on") != 0 && strcmp(argv[1], "off") != 0) {
		const char *digits = argv[1] + (argv[1][0] == '+' || argv[1][0] == '-');

		if (digits[0] == '\0' || strlen(digits) > 3 || strspn(digits, "0123456789") != strlen(digits) ||
		    atoi(digits) > 100)
			return usage(stderr);
	}

	if (pdpanel_open(&panel) != 0) {
		fprintf(stderr, "brightness: this machine has no built-in screen that can be controlled\n");
		return 1;
	}
	if (argc < 2) {
		status = 0;
		if (panel.level_service == IO_OBJECT_NULL) {
			fprintf(stderr, "brightness: this screen has no brightness control, only on and off\n");
			status = 1;
		} else {
			printf("%d%%%s\n", panel.percent, panel.on ? "" : ", the screen is off");
		}
	} else if (strcmp(argv[1], "on") == 0 || strcmp(argv[1], "off") == 0) {
		int on = argv[1][1] == 'n';
		status = result(pdpanel_set_power(&panel, on), on ? "turned on" : "turned off");
	} else {
		int percent = atoi(argv[1]);

		if (argv[1][0] == '+' || argv[1][0] == '-')
			percent += panel.percent;
		status = result(pdpanel_set_percent(&panel, percent), "dimmed");
	}
	pdpanel_close(&panel);
	return status;
}
