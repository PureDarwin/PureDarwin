// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "xf86drmPuredarwin.h"
#include "libdrm_macros.h"

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <errno.h>
#include <mach/mach.h>
#include <stdlib.h>
#include <sys/fileport.h>
#include <string.h>

static const char *
device_class(const drmPuredarwinDevice *device)
{
    return device->class_name[0] ? device->class_name : "IOVirtIOGPU";
}

int
drmPuredarwinGetDevices(drmPuredarwinDevice devices[], int max_devices)
{
    io_iterator_t iterator = IO_OBJECT_NULL;
    io_object_t service;
    int count = 0;
    kern_return_t kr;

    if (max_devices < 0 || (max_devices > 0 && devices == NULL))
        return -EINVAL;

    kr = IOServiceGetMatchingServices(kIOMasterPortDefault,
                                      IOServiceMatching("IOVirtIOGPU"),
                                      &iterator);
    if (kr != KERN_SUCCESS)
        return -ENODEV;

    while ((service = IOIteratorNext(iterator)) != IO_OBJECT_NULL) {
        io_name_t name;
        io_name_t class_name;

        if (devices != NULL && count < max_devices) {
            memset(&devices[count], 0, sizeof(devices[count]));
            if (IORegistryEntryGetName(service, name) == KERN_SUCCESS)
                strncpy(devices[count].name, name,
                        sizeof(devices[count].name) - 1);
            if (IOObjectGetClass(service, class_name) == KERN_SUCCESS)
                strncpy(devices[count].class_name, class_name,
                        sizeof(devices[count].class_name) - 1);
        }
        count++;
        IOObjectRelease(service);
    }
    IOObjectRelease(iterator);

    return count;
}

int
drmPuredarwinOpen(const char *class_name, uint32_t user_client_type,
                  uint32_t *connection)
{
    io_service_t service = IO_OBJECT_NULL;
    io_connect_t connect = IO_OBJECT_NULL;
    kern_return_t kr;

    if (connection == NULL)
        return -EINVAL;
    *connection = 0;

    service = IOServiceGetMatchingService(kIOMasterPortDefault,
        IOServiceMatching(class_name ? class_name : "IOVirtIOGPU"));
    if (service == IO_OBJECT_NULL)
        return -ENODEV;

    kr = IOServiceOpen(service, mach_task_self(), user_client_type, &connect);
    IOObjectRelease(service);
    if (kr != KERN_SUCCESS)
        return -EIO;

    *connection = (uint32_t)connect;
    return 0;
}

int
drmPuredarwinClose(uint32_t connection)
{
    if (connection == 0)
        return -EINVAL;
    return IOServiceClose((io_connect_t)connection) == KERN_SUCCESS ? 0 : -EIO;
}

drm_public int
drmPuredarwinOpenRenderNode(const char *path)
{
    static const char prefix[] = "/dev/dri/renderD";
    if (!path || strncmp(path, prefix, sizeof(prefix) - 1) != 0)
        return -ENODEV;

    const char *minor_text = path + sizeof(prefix) - 1;
    if (strlen(minor_text) != 3 ||
        strspn(minor_text, "0123456789") != 3)
        return -ENODEV;
    unsigned minor = (unsigned)strtoul(minor_text, NULL, 10);
    if (minor < 128 || minor > 255)
        return -ENODEV;

    // Brackish assigns a registry ID pair to each render minor.
    uint64_t registry_id = UINT64_C(0x100000001) + 2 * (minor - 128);
    io_service_t service = IOServiceGetMatchingService(kIOMasterPortDefault,
        IORegistryEntryIDMatching(registry_id));
    if (service == IO_OBJECT_NULL)
        return -ENODEV;

    io_connect_t connection = IO_OBJECT_NULL;
    kern_return_t kr = IOServiceOpen(service, mach_task_self(), 0x5044524d, &connection);
    IOObjectRelease(service);
    if (kr != KERN_SUCCESS)
        return -EACCES;

    uint64_t port = 0;
    uint32_t count = 1;
    kr = IOConnectCallScalarMethod(connection, 0, NULL, 0, &port, &count);
    IOServiceClose(connection);
    if (kr != KERN_SUCCESS || count != 1 || port == 0 || port > UINT32_MAX)
        return -EIO;

    int fd = fileport_makefd((mach_port_t)port);
    int error = errno;
    mach_port_deallocate(mach_task_self(), (mach_port_t)port);
    return fd >= 0 ? fd : -error;
}
