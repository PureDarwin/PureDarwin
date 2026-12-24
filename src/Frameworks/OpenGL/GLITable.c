// GLITable.c - calls through the function table a CGL context starts with
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// Some programs, Steam's overlay is one, take a GL function out of the context instead of calling it by name. Which entry
// is which function is learned by watching them: PD_GLI_TRACE=file records each entry called with its arguments, and
// PD_GLI_MAP=file names entries, one "number function" a line. An entry without a name does nothing and returns 0.
#include "GLITable.h"

#include <fcntl.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern void *pd_cgl_egl_proc(const char *name) __attribute__((visibility("hidden")));

#if defined(__x86_64__)

extern const char pd_gli_stubs[] __attribute__((visibility("hidden")));

struct entry {
	const char *name;
	void *function;
	unsigned calls;
};

static struct entry entries[PD_GLI_SLOTS];
static pthread_once_t once = PTHREAD_ONCE_INIT;
static int trace = -1;

static void
load(void)
{
	const char *path = getenv("PD_GLI_MAP");
	FILE *f = path != NULL ? fopen(path, "r") : NULL;
	char name[96];
	unsigned slot;

	while (f != NULL && fscanf(f, "%u %95s", &slot, name) == 2)
		if (slot < PD_GLI_SLOTS)
			entries[slot].name = strdup(name);
	if (f != NULL)
		fclose(f);
	if ((path = getenv("PD_GLI_TRACE")) != NULL)
		trace = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
}

// registers: the six integer arguments, the first is the context's own, then from 8 on xmm0 to xmm7 in pairs
__attribute__((visibility("hidden"))) void *
pd_gli_find(uint64_t slot, const uint64_t *registers, const uint64_t *stack)
{
	struct entry *e = &entries[slot];
	unsigned call;

	pthread_once(&once, load);
	if (e->function == NULL) {
		// GL_VENDOR to GL_EXTENSIONS are only ever asked of glGetString
		if (e->name == NULL && registers[1] >= 0x1F00 && registers[1] <= 0x1F03)
			e->name = "glGetString";
		if (e->name != NULL)
			e->function = pd_cgl_egl_proc(e->name);
	}
	call = __sync_add_and_fetch(&e->calls, 1);
	if (trace >= 0 && call <= 12) {
		float x[4];
		char line[400];
		int n;

		for (int i = 0; i < 4; i++)
			memcpy(&x[i], &registers[8 + 2 * i], sizeof(x[i]));
		n = snprintf(line, sizeof(line), "%d entry %llu %s%s: %llx %llx %llx %llx %llx | %llx %llx %llx | %g %g %g %g\n", getpid(),
		    (unsigned long long)slot, e->name != NULL ? e->name : "?", e->name != NULL && e->function == NULL ? " missing" : "",
		    (unsigned long long)registers[1], (unsigned long long)registers[2], (unsigned long long)registers[3],
		    (unsigned long long)registers[4], (unsigned long long)registers[5], (unsigned long long)stack[0],
		    (unsigned long long)stack[1], (unsigned long long)stack[2], x[0], x[1], x[2], x[3]);
		write(trace, line, (size_t)n);
	}
	return e->function;
}

void
pd_gli_fill(void *slots[PD_GLI_SLOTS])
{
	for (int i = 0; i < PD_GLI_SLOTS; i++)
		slots[i] = (void *)(pd_gli_stubs + 16 * i);
}

#else

// no program for this processor was seen to use the table
void
pd_gli_fill(void *slots[PD_GLI_SLOTS])
{
	(void)slots;
}

#endif
