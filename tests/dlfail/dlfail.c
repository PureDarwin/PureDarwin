// dlfail.c - dlopen two images with a missing flat-namespace symbol in a row, then a good one, each failure returns NULL with a dlerror
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <dlfcn.h>
#include <stdio.h>
int main(int argc, char **argv) {
	const char *dir = argc > 1 ? argv[1] : ".";
	char p[1024];
	int fails = 0;
	for (int round = 0; round < 3; round++) {
		const char *names[] = { "bad1.dylib", "bad2.bundle", "badobjc1.bundle", "badobjc2.bundle", "badobjc3.bundle", "badobjc3.bundle", "bad1.dylib" };
		for (int i = 0; i < 7; i++) {
			snprintf(p, sizeof p, "%s/%s", dir, names[i]);
			void *h = dlopen(p, round == 1 ? RTLD_LAZY : RTLD_NOW);
			if (h) { printf("FAIL %s loaded\n", names[i]); fails++; dlclose(h); }
			else {
				const char *e = dlerror();
				if (e == NULL) { printf("FAIL %s: no dlerror\n", names[i]); fails++; }
				else printf("ok %s: %s\n", names[i], e);
			}
		}
	}
	snprintf(p, sizeof p, "%s/good.dylib", dir);
	void *h = dlopen(p, RTLD_NOW);
	int (*g)(void) = h ? (int (*)(void))dlsym(h, "good_value") : 0;
	if (!g || g() != 42) { printf("FAIL good.dylib %s\n", dlerror()); fails++; }
	else printf("ok good.dylib\n");
	printf(fails ? "FAILED\n" : "PASS\n");
	return fails != 0;
}
