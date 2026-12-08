// PDObservationTLS.c - the per-thread slot Observation keeps its tracking
// transaction in, on pthread keys instead of the Swift runtime TLS header
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: Apache-2.0 WITH Swift-exception
#include <pthread.h>

static pthread_key_t pd_obs_key;
static pthread_once_t pd_obs_once = PTHREAD_ONCE_INIT;

static void pd_obs_init(void)
{
	pthread_key_create(&pd_obs_key, 0);
}

__attribute__((visibility("hidden")))
void *_swift_observation_tls_get(void)
{
	pthread_once(&pd_obs_once, pd_obs_init);
	return pthread_getspecific(pd_obs_key);
}

__attribute__((visibility("hidden")))
void _swift_observation_tls_set(void *value)
{
	pthread_once(&pd_obs_once, pd_obs_init);
	pthread_setspecific(pd_obs_key, value);
}
