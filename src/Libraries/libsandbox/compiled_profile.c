/* compiled_profile.c - loading compiled sandbox profiles */
/* Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause */

#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include "sandbox_profile.h"
#include "sbpl.h"

extern int __mac_syscall(const char *policy, int call, void *arg);

/* The profile layout is shared with callers that serialize compiled SBPL. */
struct sandbox_profile {
	char *builtin;
	const uint8_t *data;
	size_t size;
};

struct sandbox_params {
	const char **values;
	size_t count;
};

struct sandbox_params *
sandbox_create_params(void)
{
	return calloc(1, sizeof(struct sandbox_params));
}

int
sandbox_set_param(struct sandbox_params *params, const char *key, const char *value)
{
	if (params == NULL || key == NULL || value == NULL || *key == '\0') {
		errno = EINVAL;
		return -1;
	}
	for (size_t i = 0; i < params->count; i += 2) {
		if (strcmp(params->values[i], key) == 0) {
			params->values[i + 1] = value;
			return 0;
		}
	}
	if (params->count > SIZE_MAX / sizeof(*params->values) - 3) {
		errno = ENOMEM;
		return -1;
	}
	const char **values = realloc(params->values, (params->count + 3) * sizeof(*values));
	if (values == NULL)
		return -1;
	values[params->count++] = key;
	values[params->count++] = value;
	values[params->count] = NULL;
	params->values = values;
	return 0;
}

void
sandbox_free_params(struct sandbox_params *params)
{
	if (params != NULL) {
		free(params->values);
		free(params);
	}
}

struct sandbox_profile *
sandbox_compile_string(const char *source, struct sandbox_params *params, char **error)
{
	void *blob = NULL;
	size_t size = 0;
	if (error != NULL)
		*error = NULL;
	if (source == NULL) {
		if (error != NULL)
			*error = strdup("no profile given");
		errno = EINVAL;
		return NULL;
	}
	if (sbpl_compile(source, params ? params->values : NULL, NULL, &blob, &size, error) != 0) {
		errno = EINVAL;
		return NULL;
	}
	struct sandbox_profile *profile = calloc(1, sizeof(*profile));
	if (profile == NULL) {
		free(blob);
		if (error != NULL)
			*error = strdup("out of memory");
		errno = ENOMEM;
		return NULL;
	}
	profile->data = blob;
	profile->size = size;
	return profile;
}

int
sandbox_apply(struct sandbox_profile *profile)
{
	if (profile == NULL || profile->builtin != NULL || profile->data == NULL ||
	    profile->size < sizeof(struct sb_profile_header) ||
	    profile->size > SB_PROFILE_MAX_SIZE) {
		errno = EINVAL;
		return -1;
	}
	struct sb_set_profile_args args = {
		.profile = (uint64_t)(uintptr_t)profile->data,
		.size = profile->size,
	};
	return __mac_syscall(SB_POLICY_NAME, SB_CALL_SET_PROFILE, &args);
}

void
sandbox_free_profile(struct sandbox_profile *profile)
{
	if (profile != NULL) {
		free((void *)profile->data);
		free(profile);
	}
}
