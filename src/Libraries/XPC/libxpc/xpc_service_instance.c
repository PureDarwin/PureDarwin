/*
 * Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 *
 * Settings for on-demand service instances. launchd cannot start a
 * separate instance of an XPC service yet, so the settings are recorded
 * per instance and kickstart reports ENOTSUP. Attach handlers are kept
 * but never called, since nothing attaches.
 */

#include <sys/types.h>
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <Block.h>
#include <xpc/xpc.h>
#include "xpc_internal.h"

typedef void *xpc_service_t;
typedef void *xpc_service_instance_t;
typedef void (^xpc_service_attach_handler_t)(xpc_object_t);

static pthread_mutex_t instance_lock = PTHREAD_MUTEX_INITIALIZER;
static xpc_object_t instance_settings;

/* the recorded settings of one instance or service, created on first use */
static xpc_object_t
settings_for(const void *owner)
{
	char key[32];
	xpc_object_t d;

	snprintf(key, sizeof(key), "%p", owner);
	if (instance_settings == NULL)
		instance_settings = xpc_dictionary_create(NULL, NULL, 0);
	d = xpc_dictionary_get_value(instance_settings, key);
	if (d == NULL) {
		d = xpc_dictionary_create(NULL, NULL, 0);
		xpc_dictionary_set_value(instance_settings, key, d);
		xpc_release(d);
	}
	return (d);
}

void
xpc_service_instance_set_environment(xpc_service_instance_t instance,
    xpc_object_t environment)
{
	if (instance == NULL)
		return;
	pthread_mutex_lock(&instance_lock);
	if (environment != NULL)
		xpc_dictionary_set_value(settings_for(instance), "environment", environment);
	pthread_mutex_unlock(&instance_lock);
}

void
xpc_service_instance_set_path(xpc_service_instance_t instance, const char *path)
{
	if (instance == NULL)
		return;
	pthread_mutex_lock(&instance_lock);
	if (path != NULL)
		xpc_dictionary_set_string(settings_for(instance), "path", path);
	pthread_mutex_unlock(&instance_lock);
}

void
xpc_service_instance_set_start_suspended(xpc_service_instance_t instance)
{
	if (instance == NULL)
		return;
	pthread_mutex_lock(&instance_lock);
	xpc_dictionary_set_bool(settings_for(instance), "start-suspended", true);
	pthread_mutex_unlock(&instance_lock);
}

int
xpc_service_kickstart_with_flags(xpc_service_t service, uint64_t flags)
{
	(void)service;
	(void)flags;
	return (ENOTSUP);
}

void
xpc_service_set_attach_handler(xpc_service_t service,
    xpc_service_attach_handler_t handler)
{
	if (service == NULL)
		return;
	pthread_mutex_lock(&instance_lock);
	xpc_object_t d = settings_for(service);
	xpc_dictionary_set_bool(d, "attach-handler", handler != NULL);
	pthread_mutex_unlock(&instance_lock);
}

/*
 * The instance of a service that a connection should reach. Recorded with
 * the connection's other instance settings, launchd starts no instances.
 */
void
xpc_connection_set_oneshot_instance(xpc_connection_t connection,
    const uuid_t instance)
{
	if (connection == NULL || instance == NULL)
		return;
	pthread_mutex_lock(&instance_lock);
	xpc_dictionary_set_uuid(settings_for(connection), "oneshot-instance",
	    instance);
	pthread_mutex_unlock(&instance_lock);
}
