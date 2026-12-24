// pd_autologin.c - names the account the console logs in without a password
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// getty runs this from its gettytab "ap" capability each time it starts. It prints one user name when
// the console should log that account in with `login -f`, and nothing when the console asks for a login.
//
// The answer comes from the account record itself (libpdaccounts' pda_console_autologin): the person
// loginwindow starts the desktop with, else the first person, and only while that account has no
// ShadowHashData. Setting a password in any way (passwd, Settings, Setup) writes that record, so the
// next time getty starts it asks for the password.
//
// With no dslocal people at all, the root account is the only one there is and a console that asked for
// its password could never be used, so it gets in as before. Without libpdaccounts the image has no
// dslocal accounts and the same holds.
//
// An install drive has no accounts of its own yet and writing disks takes root, so its console is root's.
//
// Run by hand it prints what getty would act on, which is how to check an image's console policy.
#include <dlfcn.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int
main(void)
{
	int (*autologin)(char *, size_t);
	char name[256];
	void *lib;
	int r;

	// only root can make a file in /, and pdinstall leaves this one off the system it installs
	if (access("/.pd-install-media", F_OK) == 0) {
		puts("root");
		return 0;
	}
	lib = dlopen("/usr/lib/libpdaccounts.dylib", RTLD_NOW | RTLD_LOCAL);
	if (lib == NULL) {
		// no accounts library, no accounts: the image has nobody to ask a password of
		if (access("/usr/lib/libpdaccounts.dylib", F_OK) != 0) {
			puts("root");
			return 0;
		}
		return 1;
	}
	autologin = (int (*)(char *, size_t))dlsym(lib, "pda_console_autologin");
	if (autologin == NULL)
		return 1;
	r = autologin(name, sizeof(name));
	if (r < 0)
		puts("root");
	else if (r > 0)
		puts(name);
	return 0;
}
