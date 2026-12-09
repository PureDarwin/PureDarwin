// LaunchServicesPrivate.c - LaunchServices and Spotlight calls with nothing behind them here: no server connection to
// configure, no login item properties kept, no metadata store to write attributes to
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreFoundation/CoreFoundation.h>

const CFStringRef _kLSOpenOptionBackgroundLaunchKey = CFSTR("LSOpenOptionBackgroundLaunch");
const CFStringRef kLSSharedFileListLoginItemHidden = CFSTR("com.apple.loginitem.HideOnLaunch");

int _LSSetApplicationLaunchServicesServerConnectionStatus(uint64_t flags, void *block)
{
    return 0;
}

CFTypeRef LSSharedFileListItemCopyProperty(void *item, CFStringRef name)
{
    return NULL;
}

Boolean MDItemSetAttribute(void *item, CFStringRef name, CFTypeRef value)
{
    return false;
}

// CarbonCore's check for disabled compatibility fixes: none are
int _CSCheckFixDisable(void *fix)
{
    return 0;
}
