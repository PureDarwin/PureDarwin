// libsandbox1.c - /usr/lib/libsandbox.1.dylib: profiles compiled in one process and applied in another, over sandbox_init_with_parameters
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// a compiled profile carries its parameters and SBPL source as "key\0value\0...\0" then the source, the kernel blob is built at apply time

#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sandbox.h>

struct sandbox_params {
	char **kv;
	size_t count;
};

struct sandbox_profile {
	char *builtin;
	unsigned char *data;
	size_t size;
};

struct sandbox_params *
sandbox_create_params(void)
{
	return calloc(1, sizeof(struct sandbox_params));
}

int
sandbox_set_param(struct sandbox_params *p, const char *key, const char *value)
{
	char **kv;

	if (p == NULL || key == NULL || value == NULL)
		return -1;
	kv = realloc(p->kv, (p->count + 2) * sizeof(char *));
	if (kv == NULL)
		return -1;
	p->kv = kv;
	p->kv[p->count++] = strdup(key);
	p->kv[p->count++] = strdup(value);
	return 0;
}

void
sandbox_free_params(struct sandbox_params *p)
{
	if (p == NULL)
		return;
	for (size_t i = 0; i < p->count; i++)
		free(p->kv[i]);
	free(p->kv);
	free(p);
}

struct sandbox_profile *
sandbox_compile_string(const char *source, struct sandbox_params *p, char **error)
{
	struct sandbox_profile *prof;
	size_t size = 1 + strlen(source) + 1;
	unsigned char *d;

	if (error != NULL)
		*error = NULL;
	for (size_t i = 0; p != NULL && i < p->count; i++)
		size += strlen(p->kv[i]) + 1;
	prof = calloc(1, sizeof(*prof));
	if (prof == NULL || (prof->data = malloc(size)) == NULL) {
		free(prof);
		if (error != NULL)
			*error = strdup("out of memory");
		return NULL;
	}
	d = prof->data;
	for (size_t i = 0; p != NULL && i < p->count; i++) {
		size_t n = strlen(p->kv[i]) + 1;
		memcpy(d, p->kv[i], n);
		d += n;
	}
	*d++ = 0;
	memcpy(d, source, strlen(source) + 1);
	prof->size = size;
	return prof;
}

void
sandbox_free_profile(struct sandbox_profile *prof)
{
	if (prof == NULL)
		return;
	free(prof->builtin);
	free(prof->data);
	free(prof);
}

int
sandbox_apply(struct sandbox_profile *prof)
{
	const char *params[256];
	const char *d, *end;
	size_t n = 0;
	char *error = NULL;
	int r;

	if (prof == NULL || prof->data == NULL || prof->size == 0)
		return -1;
	d = (const char *)prof->data;
	end = d + prof->size;
	while (d < end && *d != 0 && n < 254) {
		params[n++] = d;
		d += strlen(d) + 1;
	}
	params[n & ~(size_t)1] = NULL;
	if (d >= end)
		return -1;
	r = sandbox_init_with_parameters(d + 1, 0, params, &error);
	sandbox_free_error(error);
	return r;
}
