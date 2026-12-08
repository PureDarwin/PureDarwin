// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// PureDarwin ColorSync display identity and profile discovery.
#ifndef COLORSYNC_COLORSYNC_H
#define COLORSYNC_COLORSYNC_H

#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>

CF_EXTERN_C_BEGIN

CF_EXPORT CFUUIDRef CGDisplayCreateUUIDFromDisplayID(uint32_t displayID);
CF_EXPORT uint32_t CGDisplayGetDisplayIDFromUUID(CFUUIDRef uuid);

CF_EXPORT const CFStringRef kColorSyncCustomProfiles;
CF_EXPORT const CFStringRef kColorSyncFactoryProfiles;
CF_EXPORT const CFStringRef kColorSyncDeviceDefaultProfileID;
CF_EXPORT const CFStringRef kColorSyncDeviceProfileURL;
CF_EXPORT const CFStringRef kColorSyncDisplayDeviceClass;

CF_EXPORT CFDictionaryRef ColorSyncDeviceCopyDeviceInfo(CFStringRef deviceClass, CFUUIDRef deviceID);

CF_EXTERN_C_END

#endif
