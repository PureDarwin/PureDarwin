// crashtest.c - crashes on purpose in the way named on the command line, for crashreporterd
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <dlfcn.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

int nofp_entry(int depth, volatile int *p);

__attribute__((noinline)) static void
null_deref(void)
{
	volatile int *p = NULL;

	*p = 42;
}

// noinline and not a tail call, so null_call stays on the stack
__attribute__((noinline)) static int
null_call(int (*volatile *fn)(void))
{
	return (*fn)() + 1;
}

__attribute__((noinline)) static void
do_abort(void)
{
	abort();
}

__attribute__((noinline)) static int
recurse(int n)
{
	volatile char pad[256];

	pad[0] = (char)n;
	return recurse(n + 1) + pad[0];
}

static void *
thread_main(void *arg)
{
	(void)arg;
	null_deref();
	return NULL;
}

__attribute__((noinline)) static void
in_thread(void)
{
	pthread_t t;

	pthread_create(&t, NULL, thread_main, NULL);
	pthread_join(t, NULL);
}

// an uncaught NSException, through the runtime so no headers are needed
__attribute__((noinline)) static void
objc_throw(void)
{
	void *fw = dlopen("/System/Library/Frameworks/Foundation.framework/Foundation", RTLD_NOW);
	void *(*getClass)(const char *) = dlsym(RTLD_DEFAULT, "objc_getClass");
	void *(*sel)(const char *) = dlsym(RTLD_DEFAULT, "sel_registerName");
	void *(*send)(void *, void *, ...) = dlsym(RTLD_DEFAULT, "objc_msgSend");
	void *str, *name, *reason, *ex;

	if (!fw || !getClass || !sel || !send) {
		fprintf(stderr, "no Foundation: %s\n", dlerror());
		exit(2);
	}

	str = getClass("NSString");
	name = send(str, sel("stringWithUTF8String:"), "PDCrashTestException");
	reason = send(str, sel("stringWithUTF8String:"), "thrown on purpose by crashtest");
	ex = send(getClass("NSException"), sel("exceptionWithName:reason:userInfo:"), name, reason, NULL);
	send(ex, sel("raise"));
}

int
main(int argc, char **argv)
{
	const char *m = argc > 1 ? argv[1] : "";
	int (*volatile nothing)(void) = NULL;

	if (!strcmp(m, "null")) {
		null_deref();
	} else if (!strcmp(m, "call")) {
		return null_call(&nothing);
	} else if (!strcmp(m, "abort")) {
		do_abort();
	} else if (!strcmp(m, "stack")) {
		return recurse(0);
	} else if (!strcmp(m, "thread")) {
		in_thread();
	} else if (!strcmp(m, "objc")) {
		objc_throw();
	} else if (!strcmp(m, "nofp")) {
		return nofp_entry(3, NULL);
	} else {
		fprintf(stderr, "usage: crashtest null|call|abort|stack|thread|objc|nofp\n");
		return 1;
	}

	return 0;
}
