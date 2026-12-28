/*
 * SettingsData.m - what the Settings panes read from the running system and write back to it.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#include <stdint.h>
#include <string.h>
#if __has_include(<notify.h>)
#include <notify.h>
#else
// libSystem exports notify(3) but this sdk does not ship its header
#define NOTIFY_STATUS_OK 0
uint32_t notify_post(const char *name);
uint32_t notify_register_check(const char *name, int *out_token);
uint32_t notify_register_file_descriptor(const char *name, int *notify_fd, int flags, int *out_token);
uint32_t notify_set_state(int token, uint64_t state64);
uint32_t notify_get_state(int token, uint64_t *state64);
uint32_t notify_cancel(int token);
#endif
#import "SettingsData.h"
#import "PDAccessibilityState.h"
#include "amdgpu_ids.h"
#include "pdsys.h"
#include <errno.h>
#include <math.h>
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <sys/mount.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <pwd.h>
#include <spawn.h>
#include <unistd.h>
#include <IOKit/IOKitLib.h>

extern char **environ;

NSString * const PDDockDomain = @"org.puredarwin.Dock";
NSString * const PDMenuBarDomain = @"org.puredarwin.MenuBar";

id PDPref(NSString *domain, NSString *key)
{
    CFPreferencesAppSynchronize((CFStringRef)domain);
    return [(id)CFPreferencesCopyAppValue((CFStringRef)key, (CFStringRef)domain) autorelease];
}

void PDSetPref(NSString *domain, NSString *key, id value)
{
    CFPreferencesSetAppValue((CFStringRef)key, (CFPropertyListRef)value, (CFStringRef)domain);
    CFPreferencesAppSynchronize((CFStringRef)domain);
    // the Dock re-reads its prefs only when told
    if ([domain isEqualToString:PDDockDomain])
        notify_post("org.puredarwin.Dock.prefs");
}

id PDGlobalPref(NSString *key)
{
    return PDPref((NSString *)kCFPreferencesAnyApplication, key);
}

void PDSetGlobalPref(NSString *key, id value)
{
    PDSetPref((NSString *)kCFPreferencesAnyApplication, key, value);
}

BOOL PDWindowStyleEnabled(NSString *key)
{
    id value = PDGlobalPref(key);

    return value ? [value boolValue] : YES;
}

// None turns PDWindowShadows off, the others are PDWindowShadowSize, nil for Default
NSArray *PDWindowShadowNames(void)
{
    return @[ @"None", @"Subtle", @"Default", @"Strong" ];
}

NSUInteger PDWindowShadowChoice(void)
{
    id size = PDGlobalPref(@"PDWindowShadowSize");
    NSUInteger i = [size isKindOfClass:[NSString class]] ? [PDWindowShadowNames() indexOfObject:size] : NSNotFound;

    if (!PDWindowStyleEnabled(@"PDWindowShadows"))
        return 0;
    return i == NSNotFound || i == 0 ? 2 : i;
}

void PDSetWindowShadowChoice(NSUInteger choice)
{
    PDSetGlobalPref(@"PDWindowShadows", choice == 0 ? @NO : nil);
    PDSetGlobalPref(@"PDWindowShadowSize", choice == 1 || choice == 3 ? PDWindowShadowNames()[choice] : nil);
}

// blur, offset and alpha go in bytes 1 to 3 of the compositor's state, 0 means its default (28, 10, 90)
static uint64_t shadowBytes(NSUInteger choice)
{
    if (choice == 1)
        return (16ull << 8) | (5ull << 16) | (55ull << 24);
    if (choice == 3)
        return (40ull << 8) | (14ull << 16) | (150ull << 24);
    return 0;
}

void PDPushWindowStyle(void)
{
    NSUInteger shadow = PDWindowShadowChoice();
    uint64_t style = (PDWindowStyleEnabled(@"PDWindowRoundedCorners") ? 0 : 1) | (shadow == 0 ? 2 : 0) | shadowBytes(shadow);
    int token;

    if (notify_register_check("org.puredarwin.WindowServer.windowstyle", &token) != NOTIFY_STATUS_OK)
        return;
    notify_set_state(token, style);
    notify_post("org.puredarwin.WindowServer.windowstyle");
    notify_cancel(token);
}

#define ACCESSIBILITY_DOMAIN @"com.apple.universalaccess"

BOOL PDAccessibilityEnabled(NSString *key)
{
    id value = PDPref(ACCESSIBILITY_DOMAIN, key);

    return [value respondsToSelector:@selector(boolValue)] && [value boolValue];
}

// the compositor runs as root and cannot read a person's choices, the menu bar sends the same ones at login
static void pushAccessibility(void)
{
    int token;

    if (notify_register_check(PDAccessibilityStateName, &token) != NOTIFY_STATUS_OK)
        return;
    notify_set_state(token, PDAccessibilityState());
    notify_post(PDAccessibilityStateName);
    notify_cancel(token);
}

static void accessibilityChanged(void)
{
    pushAccessibility();
    // AppKit reads the switches again in every app
    [[NSDistributedNotificationCenter defaultCenter] postNotificationName:@"org.puredarwin.accessibility.display" object:nil];
}

void PDSetAccessibility(NSString *key, BOOL on)
{
    PDSetPref(ACCESSIBILITY_DOMAIN, key, on ? @YES : nil);
    accessibilityChanged();
}

double PDAccessibilityNumber(NSString *key)
{
    id value = PDPref(ACCESSIBILITY_DOMAIN, key);

    return [value respondsToSelector:@selector(doubleValue)] ? [value doubleValue] : 0;
}

void PDSetAccessibilityNumber(NSString *key, NSNumber *value)
{
    PDSetPref(ACCESSIBILITY_DOMAIN, key, value);
    pushAccessibility();
}

BOOL PDKeyboardNavigation(void)
{
    return ([PDGlobalPref(@"AppleKeyboardUIMode") intValue] & 2) != 0;
}

void PDSetKeyboardNavigation(BOOL on)
{
    PDSetGlobalPref(@"AppleKeyboardUIMode", on ? @2 : nil);
    accessibilityChanged();
}

void PDSetKeyRepeat(NSString *key, NSNumber *steps)
{
    PDSetGlobalPref(key, steps);
    pushAccessibility();
}

static NSString *sysctlString(const char *name)
{
    char buf[1024];
    size_t len = sizeof(buf);

    if (sysctlbyname(name, buf, &len, NULL, 0) != 0 || len == 0)
        return nil;
    buf[MIN(len, sizeof(buf) - 1)] = 0;
    return [NSString stringWithUTF8String:buf];
}

static NSDictionary *systemVersion(void)
{
    return [NSDictionary dictionaryWithContentsOfFile:@"/System/Library/CoreServices/SystemVersion.plist"];
}

NSString *PDSystemVersion(void)
{
    // PureDarwin's own version, ProductVersion is the macOS version applications check
    return systemVersion()[@"ProductUserVisibleVersion"] ?: systemVersion()[@"ProductVersion"] ?: @"?";
}

NSString *PDProductName(void)
{
    return systemVersion()[@"ProductName"] ?: @"PureDarwin";
}

NSString *PDBuildVersion(void)
{
    return systemVersion()[@"ProductBuildVersion"] ?: @"?";
}

NSString *PDKernelVersion(void)
{
    struct utsname u;

    if (uname(&u) != 0)
        return @"Darwin";
    return [NSString stringWithFormat:@"%s %s", u.sysname, u.release];
}

// the first xnu-<digits> in kern.version, a plain scan since that's all it takes
static NSRange xnuTagRange(NSString *version)
{
    const char *s = [version UTF8String], *p = s;

    while (s != NULL && (p = strstr(p, "xnu-")) != NULL) {
        if (p[4] >= '0' && p[4] <= '9')
            return NSMakeRange(p - s, 4);
        p += 4;
    }
    return NSMakeRange(NSNotFound, 0);
}

NSString *PDXNUTag(void)
{
    NSString *version = sysctlString("kern.version");
    NSRange xnu = version != nil ? xnuTagRange(version) : NSMakeRange(NSNotFound, 0);
    NSString *rest;
    NSRange end;

    // a local build says xnu-build, which says nothing, so only a numbered tag is shown
    if (xnu.location == NSNotFound)
        return @"xnu";
    rest = [version substringFromIndex:xnu.location];
    // the whole source version, xnu-12377.121.6, up to the build number after ~
    end = [rest rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:@"~/: "]];
    return end.location != NSNotFound ? [rest substringToIndex:end.location] : rest;
}

NSString *PDProcessor(void)
{
    struct utsname u;
    int cpus = 0;
    size_t len = sizeof(cpus);

    sysctlbyname("hw.ncpu", &cpus, &len, NULL, 0);
    uname(&u);
    return [NSString stringWithFormat:NSLocalizedString(@"%1$d-core %2$s", @""), cpus > 0 ? cpus : 1, u.machine];
}

NSString *PDMemory(void)
{
    uint64_t bytes = 0;
    size_t len = sizeof(bytes);

    if (sysctlbyname("hw.memsize", &bytes, &len, NULL, 0) != 0 || bytes == 0)
        return NSLocalizedString(@"Unknown", @"");
    return [NSString stringWithFormat:NSLocalizedString(@"%llu GB", @""), (unsigned long long)((bytes + (1ULL << 29)) >> 30)];
}

static CFTypeRef property(io_registry_entry_t e, const char *key)
{
    CFStringRef name = CFStringCreateWithCString(kCFAllocatorDefault, key, kCFStringEncodingUTF8);
    CFTypeRef v = IORegistryEntryCreateCFProperty(e, name, kCFAllocatorDefault, 0);

    CFRelease(name);
    return v != NULL ? (CFTypeRef)[(id)v autorelease] : NULL;
}

static uint32_t wordProperty(io_registry_entry_t e, const char *key)
{
    CFTypeRef v = property(e, key);
    uint32_t w = 0;

    if (v != NULL && CFGetTypeID(v) == CFDataGetTypeID() && CFDataGetLength(v) >= 4)
        CFDataGetBytes(v, CFRangeMake(0, 4), (UInt8 *)&w);
    else if (v != NULL && CFGetTypeID(v) == CFNumberGetTypeID())
        CFNumberGetValue(v, kCFNumberSInt32Type, &w);
    return w;
}

static NSString *stringProperty(io_registry_entry_t e, const char *key)
{
    CFTypeRef v = property(e, key);

    if (v == NULL)
        return nil;
    if (CFGetTypeID(v) == CFStringGetTypeID())
        return [[(NSString *)v copy] autorelease];
    if (CFGetTypeID(v) == CFDataGetTypeID())
        return [[[NSString alloc] initWithBytes:CFDataGetBytePtr(v) length:strnlen((const char *)CFDataGetBytePtr(v), CFDataGetLength(v))
                                       encoding:NSUTF8StringEncoding] autorelease];
    if (CFGetTypeID(v) == CFNumberGetTypeID())
        return [(NSNumber *)v stringValue];
    return nil;
}

static void eachService(const char *cls, void (^visit)(io_service_t))
{
    io_iterator_t iter = IO_OBJECT_NULL;
    io_service_t s;

    if (IOServiceGetMatchingServices(MACH_PORT_NULL, IOServiceMatching(cls), &iter) != KERN_SUCCESS)
        return;
    while ((s = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
        visit(s);
        IOObjectRelease(s);
    }
    IOObjectRelease(iter);
}

// an AMD gpu's marketing name from libdrm's list, by device and revision id: amdgpu sets no model
static NSString *amdName(io_service_t d)
{
    char name[128];

    if (!pd_amdgpu_name(NULL, wordProperty(d, "device-id") & 0xffff, wordProperty(d, "revision-id") & 0xff, name, sizeof(name)))
        return nil;
    return [NSString stringWithUTF8String:name];
}

NSString *PDGraphics(void)
{
    __block NSString *result = nil;

    eachService("IOPCIDevice", ^(io_service_t d) {
        NSString *model;

        if (result != nil || wordProperty(d, "class-code") >> 16 != 0x03)
            return;
        model = stringProperty(d, "model");
        if ([model length] > 0) {
            result = model;
            return;
        }
        switch (wordProperty(d, "vendor-id") & 0xffff) {
            case 0x1002: result = amdName(d) ?: @"AMD Radeon"; break;
            case 0x10de: result = @"NVIDIA"; break;
            case 0x8086: result = @"Intel Graphics"; break;
            case 0x1af4: result = @"Virtio GPU"; break;
            case 0x1234: result = @"QEMU Standard VGA"; break;
            default: result = NSLocalizedString(@"Display controller", @""); break;
        }
    });
    return result ?: NSLocalizedString(@"Unknown", @"");
}

NSString *PDHostName(void)
{
    char host[256] = "";
    NSString *name;

    gethostname(host, sizeof(host));
    name = [NSString stringWithUTF8String:host];
    if ([name length] == 0)
        name = @"puredarwin";
    return [name hasSuffix:@".local"] ? name : [name stringByAppendingString:@".local"];
}

NSString *PDBootArgs(void)
{
    return sysctlString("kern.bootargs") ?: @"";
}

NSString *PDStartupDisk(void)
{
    struct statfs fs;

    if (statfs("/", &fs) != 0)
        return @"PureDarwin";
    return [NSString stringWithFormat:NSLocalizedString(@"PureDarwin · %1$s · %2$@", @""), fs.f_fstypename,
                                      [[NSString stringWithUTF8String:fs.f_mntfromname] lastPathComponent]];
}

NSString *PDTimeZone(void)
{
    char buf[1024];
    ssize_t n = readlink("/etc/localtime", buf, sizeof(buf) - 1);
    NSString *path;
    NSRange zi;

    if (n <= 0)
        return [[NSTimeZone localTimeZone] name] ?: @"UTC";
    buf[n] = 0;
    path = [NSString stringWithUTF8String:buf];
    zi = [path rangeOfString:@"zoneinfo/"];
    return zi.location != NSNotFound ? [path substringFromIndex:NSMaxRange(zi)] : path;
}

NSArray *PDTimeZoneChoices(void)
{
    static NSArray *choices;
    if (choices != nil)
        return choices;
    NSArray *common = @[
        @"UTC",
        @"Pacific/Honolulu", @"America/Anchorage", @"America/Los_Angeles", @"America/Vancouver",
        @"America/Denver", @"America/Phoenix", @"America/Chicago", @"America/Mexico_City",
        @"America/New_York", @"America/Detroit", @"America/Toronto", @"America/Halifax",
        @"America/Sao_Paulo", @"America/Argentina/Buenos_Aires",
        @"Europe/London", @"Europe/Dublin", @"Europe/Lisbon", @"Europe/Paris", @"Europe/Berlin",
        @"Europe/Amsterdam", @"Europe/Madrid", @"Europe/Rome", @"Europe/Zurich", @"Europe/Stockholm",
        @"Europe/Warsaw", @"Europe/Athens", @"Europe/Helsinki", @"Europe/Moscow",
        @"Africa/Cairo", @"Africa/Johannesburg",
        @"Asia/Dubai", @"Asia/Kolkata", @"Asia/Bangkok", @"Asia/Singapore",
        @"Asia/Hong_Kong", @"Asia/Shanghai", @"Asia/Tokyo", @"Asia/Seoul",
        @"Australia/Perth", @"Australia/Sydney", @"Australia/Melbourne", @"Pacific/Auckland",
    ];
    NSFileManager *fm = [NSFileManager defaultManager];
    NSMutableArray *avail = [NSMutableArray array];
    for (NSString *tz in common) {
        NSString *p = [@"/var/db/timezone/zoneinfo/" stringByAppendingString:tz];
        if ([fm fileExistsAtPath:p])
            [avail addObject:tz];
    }
    if ([avail count] == 0)
        [avail addObject:@"UTC"];
    choices = [avail copy];
    return choices;
}

int PDSetTimeZone(NSString *name)
{
    if ([name length] == 0 || [name rangeOfString:@".."].location != NSNotFound || [name hasPrefix:@"/"])
        return EINVAL;
    NSString *target = [@"/var/db/timezone/zoneinfo/" stringByAppendingString:name];
    if (access([target fileSystemRepresentation], R_OK) != 0)
        return ENOENT;
    if (access("/etc", W_OK) != 0)
        return EACCES;
    NSString *tmp = [NSString stringWithFormat:@"/etc/.localtime.%d", (int)getpid()];
    unlink([tmp fileSystemRepresentation]);
    if (symlink([target fileSystemRepresentation], [tmp fileSystemRepresentation]) != 0)
        return errno;
    if (rename([tmp fileSystemRepresentation], "/etc/localtime") != 0) {
        int e = errno;
        unlink([tmp fileSystemRepresentation]);
        return e;
    }
    tzset();
    [NSTimeZone resetSystemTimeZone];
    return 0;
}

int PDSetTimeZoneAsAdmin(NSString *name)
{
    int err = pdsys_set("/etc/localtime", "TZ", [name UTF8String]);
    if (err == 0) {
        tzset();
        [NSTimeZone resetSystemTimeZone];
    }
    return err;
}

NSSet *PDRunningProcesses(void)
{
    int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
    struct kinfo_proc *procs;
    size_t len = 0;
    NSMutableSet *names = [NSMutableSet set];

    if (sysctl(mib, 3, NULL, &len, NULL, 0) != 0)
        return names;
    len += 16 * sizeof(*procs);
    if ((procs = malloc(len)) == NULL)
        return names;
    if (sysctl(mib, 3, procs, &len, NULL, 0) == 0) {
        for (size_t i = 0; i < len / sizeof(*procs); i++)
            [names addObject:[NSString stringWithUTF8String:procs[i].kp_proc.p_comm]];
    }
    free(procs);
    return names;
}

// the desktop session itself can't be switched off from inside it
static BOOL lockedDaemon(NSString *label)
{
    return [label isEqualToString:@"org.puredarwin.argon"] || [label hasPrefix:@"com.apple.launchd"];
}

NSArray *PDLaunchDaemons(void)
{
    NSMutableArray *list = [NSMutableArray array];
    NSSet *running = PDRunningProcesses();

    for (NSString *dir in @[ @"/System/Library/LaunchDaemons", @"/Library/LaunchDaemons" ]) {
        for (NSString *name in [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:dir error:NULL] sortedArrayUsingSelector:@selector(compare:)]) {
            NSString *path = [dir stringByAppendingPathComponent:name];
            NSDictionary *plist;
            NSString *label, *program, *comm;

            if (![name hasSuffix:@".plist"] || (plist = [NSDictionary dictionaryWithContentsOfFile:path]) == nil)
                continue;
            label = plist[@"Label"] ?: [name stringByDeletingPathExtension];
            program = plist[@"Program"] ?: [plist[@"ProgramArguments"] firstObject] ?: @"";
            comm = [program lastPathComponent];
            if ([comm length] > MAXCOMLEN)
                comm = [comm substringToIndex:MAXCOMLEN];
            [list addObject:@{
                @"label": label,
                @"what": plist[@"ServiceDescription"] ?: program,
                @"path": path,
                // Disabled can hold other types in the wild, only a plain boolean counts
                @"disabled": @([plist[@"Disabled"] isKindOfClass:[NSNumber class]] && [plist[@"Disabled"] boolValue]),
                @"running": @([comm length] > 0 && [running containsObject:comm]),
                @"locked": @(lockedDaemon(label)),
            }];
        }
    }
    return list;
}

// launchd reads Disabled from the job's own plist, which is what launchctl -w used to rewrite
BOOL PDSetDaemonDisabled(NSString *path, BOOL disabled)
{
    NSMutableDictionary *plist = [NSMutableDictionary dictionaryWithContentsOfFile:path];
    NSData *data;

    if (plist == nil)
        return NO;
    if (disabled)
        plist[@"Disabled"] = @YES;
    else
        [plist removeObjectForKey:@"Disabled"];
    data = [NSPropertyListSerialization dataWithPropertyList:plist format:NSPropertyListXMLFormat_v1_0 options:0 error:NULL];
    return data != nil && [data writeToFile:path atomically:YES];
}

static NSString *familyFor(NSString *bundle, NSString *name)
{
    NSString *s = [[bundle stringByAppendingString:name] lowercaseString];
    NSArray *map = @[
        @[ @"usb", @"usb" ], @[ @"hid", @"input" ], @[ @"ps2", @"input" ], @[ @"audio", @"audio" ], @[ @"hda", @"audio" ],
        @[ @"ahci", @"storage" ], @[ @"nvme", @"storage" ], @[ @"storage", @"storage" ], @[ @"ext4", @"file system" ],
        @[ @"apfs", @"file system" ], @[ @"hfs", @"file system" ], @[ @"msdos", @"file system" ], @[ @"network", @"network" ],
        @[ @"e1000", @"network" ], @[ @"ethernet", @"network" ], @[ @"virtio", @"virtio" ], @[ @"framebuffer", @"display" ],
        @[ @"graphics", @"display" ], @[ @"radeon", @"display" ], @[ @"gop", @"display" ], @[ @"pci", @"bus" ], @[ @"acpi", @"platform" ],
    ];

    for (NSArray *m in map) {
        if ([s rangeOfString:m[0]].location != NSNotFound)
            return m[1];
    }
    return @"system";
}

NSArray *PDKernelExtensions(void)
{
    io_iterator_t iter = IO_OBJECT_NULL;
    io_registry_entry_t e;
    NSMutableSet *inUse = [NSMutableSet set];
    NSMutableArray *list = [NSMutableArray array];

    if (IORegistryCreateIterator(MACH_PORT_NULL, kIOServicePlane, kIORegistryIterateRecursively, &iter) == KERN_SUCCESS) {
        while ((e = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
            NSString *bundle = stringProperty(e, "CFBundleIdentifier");

            if ([bundle length] > 0)
                [inUse addObject:bundle];
            IOObjectRelease(e);
        }
        IOObjectRelease(iter);
    }
    for (NSString *name in [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:@"/System/Library/Extensions" error:NULL]
                               sortedArrayUsingSelector:@selector(caseInsensitiveCompare:)]) {
        NSString *plist = [NSString stringWithFormat:@"/System/Library/Extensions/%@/Contents/Info.plist", name];
        NSString *bundle;

        if (![name hasSuffix:@".kext"])
            continue;
        bundle = [NSDictionary dictionaryWithContentsOfFile:plist][@"CFBundleIdentifier"] ?: @"";
        [list addObject:@{
            @"name": [name stringByDeletingPathExtension],
            @"family": familyFor(bundle, name),
            @"state": [inUse containsObject:bundle] ? NSLocalizedString(@"in use", @"") : NSLocalizedString(@"not matched", @""),
        }];
        [inUse removeObject:bundle];
    }
    // drivers linked into the kernel collection without a bundle on disk
    for (NSString *bundle in [[inUse allObjects] sortedArrayUsingSelector:@selector(caseInsensitiveCompare:)]) {
        if ([bundle hasPrefix:@"__kernel__"] || [bundle isEqualToString:@"com.apple.kernel"])
            continue;
        [list addObject:@{ @"name": [[bundle componentsSeparatedByString:@"."] lastObject], @"family": familyFor(bundle, @""), @"state": NSLocalizedString(@"in use", @"") }];
    }
    return list;
}

NSArray *PDNetworkInterfaces(void)
{
    struct ifaddrs *all = NULL, *a;
    NSMutableArray *rows = [NSMutableArray array];

    if (getifaddrs(&all) != 0)
        return rows;
    for (a = all; a != NULL; a = a->ifa_next) {
        char text[INET_ADDRSTRLEN];

        if (a->ifa_addr == NULL || a->ifa_addr->sa_family != AF_INET || (a->ifa_flags & IFF_LOOPBACK))
            continue;
        inet_ntop(AF_INET, &((struct sockaddr_in *)a->ifa_addr)->sin_addr, text, sizeof(text));
        [rows addObject:@[ [NSString stringWithUTF8String:a->ifa_name],
                           [NSString stringWithFormat:NSLocalizedString(@"%1$s · %2$@", @""), text, (a->ifa_flags & IFF_RUNNING) ? NSLocalizedString(@"connected", @"") : NSLocalizedString(@"no link", @"")] ]];
    }
    freeifaddrs(all);
    return rows;
}

NSArray *PDNameServers(void)
{
    NSString *conf = [NSString stringWithContentsOfFile:@"/etc/resolv.conf" encoding:NSUTF8StringEncoding error:NULL];
    NSMutableArray *servers = [NSMutableArray array];

    for (NSString *line in [conf componentsSeparatedByString:@"\n"]) {
        NSArray *words = [line componentsSeparatedByCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];

        if ([words count] >= 2 && [words[0] isEqualToString:@"nameserver"])
            [servers addObject:words[1]];
    }
    return servers;
}

NSArray *PDAudioDevices(void)
{
    NSMutableArray *rows = [NSMutableArray array];

    eachService("IOAudioDevice", ^(io_service_t d) {
        NSString *name = stringProperty(d, "IOAudioDeviceName") ?: stringProperty(d, "IOAudioDeviceShortName") ?: NSLocalizedString(@"Audio device", @"");
        NSString *maker = stringProperty(d, "IOAudioDeviceManufacturerName");

        [rows addObject:@[ name, maker ?: @"IOAudioFamily" ]];
    });
    return rows;
}

NSArray *PDInputDevices(void)
{
    NSMutableArray *rows = [NSMutableArray array];

    eachService("IOHIDDevice", ^(io_service_t d) {
        NSString *product = stringProperty(d, "Product");
        NSString *transport = stringProperty(d, "Transport");

        if ([product length] > 0)
            [rows addObject:@[ product, transport ?: @"HID" ]];
    });
    return rows;
}

NSDictionary *PDBattery(void)
{
    __block NSDictionary *battery = nil;

    eachService("IOPMPowerSource", ^(io_service_t s) {
        uint32_t cur = wordProperty(s, "CurrentCapacity"), max = wordProperty(s, "MaxCapacity");

        if (battery == nil && max > 0)
            battery = @{ @"percent": @(cur * 100 / max), @"charging": @(wordProperty(s, "IsCharging") != 0) };
    });
    return battery;
}

NSDictionary *PDAccount(void)
{
    struct passwd *pw = getpwuid(getuid());
    NSString *gecos;

    if (pw == NULL)
        return @{ @"name": NSUserName() ?: @"root", @"short": NSUserName() ?: @"root", @"uid": @(getuid()), @"home": NSHomeDirectory(), @"shell": @"/bin/sh" };
    gecos = [[[NSString stringWithUTF8String:pw->pw_gecos ?: ""] componentsSeparatedByString:@","] firstObject];
    return @{
        @"name": [gecos length] > 0 ? gecos : [NSString stringWithUTF8String:pw->pw_name],
        @"short": [NSString stringWithUTF8String:pw->pw_name],
        @"uid": @(pw->pw_uid),
        @"home": [NSString stringWithUTF8String:pw->pw_dir],
        @"shell": [NSString stringWithUTF8String:pw->pw_shell],
    };
}

// the EFI system partition, by its GPT type
static NSString *espDevice(void)
{
    __block NSString *bsd = nil;

    eachService("IOMedia", ^(io_service_t m) {
        NSString *content = stringProperty(m, "Content");

        if (bsd == nil && [content caseInsensitiveCompare:@"C12A7328-F81F-11D2-BA4B-00A0C93EC93B"] == NSOrderedSame)
            bsd = stringProperty(m, "BSD Name");
    });
    return bsd;
}

static int run(NSArray *argv)
{
    char **args = calloc([argv count] + 1, sizeof(char *));
    pid_t pid;
    int status = -1;
    NSUInteger i;

    for (i = 0; i < [argv count]; i++)
        args[i] = (char *)[argv[i] UTF8String];
    if (posix_spawn(&pid, args[0], NULL, NULL, args, environ) == 0)
        waitpid(pid, &status, 0);
    free(args);
    return status;
}

static NSString * const PDArgonConf = @"/Library/Preferences/org.puredarwin.argon.conf";

// a pci gpu's name from its registry model, libdrm's list for AMD, or the vendor's with the device id
static NSString *gpuName(unsigned vendor, unsigned device)
{
    __block NSString *name = nil;

    eachService("IOPCIDevice", ^(io_service_t d) {
        uint32_t ids = wordProperty(d, "vendor-id"), dev = wordProperty(d, "device-id");

        if (name != nil || (ids & 0xffff) != vendor || (dev & 0xffff) != device)
            return;
        if ([stringProperty(d, "model") length] > 0)
            name = stringProperty(d, "model");
        else if (vendor == 0x1002)
            name = amdName(d);
    });
    if (name != nil)
        return name;
    switch (vendor) {
        case 0x1002: return [NSString stringWithFormat:@"AMD Radeon %04x", device];
        case 0x10de: return [NSString stringWithFormat:@"NVIDIA %04x", device];
        case 0x8086: return [NSString stringWithFormat:@"Intel Graphics %04x", device];
    }
    return [NSString stringWithFormat:@"GPU %04x:%04x", vendor, device];
}

NSArray *PDRenderChoices(void)
{
    NSMutableArray *list = [NSMutableArray arrayWithObjects:
        @[ @"auto", NSLocalizedString(@"Automatic", @"") ],
        @[ @"soft", NSLocalizedString(@"Software (llvmpipe)", @"") ], nil];
    NSMutableSet *nodes = [NSMutableSet set];
    size_t len = 0;
    char *text;

    // kern.pd_dri.devices lines are "minor busid vendor device ...", render nodes from 128
    if (sysctlbyname("kern.pd_dri.devices", NULL, &len, NULL, 0) == 0 && len > 0 && (text = calloc(1, len + 1)) != NULL) {
        if (sysctlbyname("kern.pd_dri.devices", text, &len, NULL, 0) == 0) {
            for (NSString *line in [[NSString stringWithUTF8String:text] componentsSeparatedByString:@"\n"]) {
                unsigned minor, vendor, device;
                char busid[64];

                if (sscanf([line UTF8String], "%u %63s %x %x", &minor, busid, &vendor, &device) != 4 || minor < 128)
                    continue;
                [nodes addObject:[NSString stringWithFormat:@"renderD%u", minor]];
                [list addObject:@[ [NSString stringWithFormat:@"%04x:%04x", vendor, device],
                                   [NSString stringWithFormat:@"%@ (renderD%u)", gpuName(vendor, device), minor] ]];
            }
        }
        free(text);
    }
    // render nodes the sysctl does not describe, a device tree gpu for one
    for (NSString *name in [[[NSFileManager defaultManager] contentsOfDirectoryAtPath:@"/dev/dri" error:NULL] sortedArrayUsingSelector:@selector(compare:)]) {
        if ([name hasPrefix:@"renderD"] && ![nodes containsObject:name])
            [list addObject:@[ [@"/dev/dri/" stringByAppendingString:name], name ]];
    }
    // virgl has no render node, mesa reaches it through IOVirtIOGPU
    if ([PDGraphics() isEqualToString:@"Virtio GPU"])
        [list addObject:@[ @"virpipe", NSLocalizedString(@"Virtio GPU (virgl)", @"") ]];
    return list;
}

static NSArray *argonLines(void)
{
    NSString *conf = [NSString stringWithContentsOfFile:PDArgonConf encoding:NSUTF8StringEncoding error:NULL];

    return conf != nil ? [conf componentsSeparatedByString:@"\n"] : @[];
}

NSString *PDRenderChoice(void)
{
    NSString *value = @"auto";

    // the last GPU= line wins, as in argon-session
    for (NSString *line in argonLines()) {
        if ([line hasPrefix:@"GPU="] && [line length] > 4)
            value = [line substringFromIndex:4];
    }
    return value;
}

// a KEY= line, written as the user when they may, else EACCES: then the AsAdmin setters ask
static int setArgonKey(NSString *key, NSString *value, NSString *fallback)
{
    NSMutableArray *keep = [NSMutableArray array];
    NSString *dir = [PDArgonConf stringByDeletingLastPathComponent];
    NSString *prefix = [key stringByAppendingString:@"="];
    NSFileManager *fm = [NSFileManager defaultManager];
    BOOL ok;

    for (NSString *line in argonLines()) {
        if ([line length] > 0 && ![line hasPrefix:prefix])
            [keep addObject:line];
    }
    if (![value isEqualToString:fallback])
        [keep addObject:[prefix stringByAppendingString:value]];
    [fm createDirectoryAtPath:dir withIntermediateDirectories:YES attributes:nil error:NULL];
    // the file is replaced or removed, both change the folder
    if (access([dir fileSystemRepresentation], W_OK) != 0)
        return errno == ENOENT ? ENOENT : EACCES;
    if ([keep count] == 0)
        ok = [fm removeItemAtPath:PDArgonConf error:NULL] || ![fm fileExistsAtPath:PDArgonConf];
    else
        ok = [[[keep componentsJoinedByString:@"\n"] stringByAppendingString:@"\n"] writeToFile:PDArgonConf atomically:YES
                                                                                     encoding:NSUTF8StringEncoding error:NULL];
    return ok ? 0 : EIO;
}

int PDSetRenderChoice(NSString *value)
{
    return setArgonKey(@"GPU", value, @"auto");
}

// the same through the root settings helper, after an administrator's password (the SecurityAgent dialog)
int PDSetRenderChoiceAsAdmin(NSString *value)
{
    return pdsys_set([PDArgonConf fileSystemRepresentation], "GPU", [value UTF8String]);
}

// pdpowerd.c describes the file
#define POWER_PREFS @"/Library/Preferences/org.puredarwin.power.plist"

NSString *PDPowerButton(void)
{
    id value = [NSDictionary dictionaryWithContentsOfFile:POWER_PREFS][@"PowerButton"];

    return [value isEqual:@"shutdown"] || [value isEqual:@"nothing"] ? value : @"ask";
}

int PDSetPowerButton(NSString *value)
{
    return pdsys_set([POWER_PREFS fileSystemRepresentation], "PowerButton", [value UTF8String]);
}

double PDPointerSpeed(void)
{
    double value = 1.0;

    // the last line wins, as in neuswc
    for (NSString *line in argonLines()) {
        if ([line hasPrefix:@"POINTER_SPEED="] && [[line substringFromIndex:14] doubleValue] > 0)
            value = [[line substringFromIndex:14] doubleValue];
    }
    return MIN(MAX(value, 0.1), 10.0);
}

// two decimals, the default written as "1" so it removes the line
static NSString *speedString(double speed)
{
    speed = MIN(MAX(speed, 0.1), 10.0);
    if (fabs(speed - 1.0) < 0.005)
        return @"1";
    return [NSString stringWithFormat:@"%.2f", speed];
}

int PDSetPointerSpeed(double speed)
{
    return setArgonKey(@"POINTER_SPEED", speedString(speed), @"1");
}

int PDSetPointerSpeedAsAdmin(double speed)
{
    return pdsys_set([PDArgonConf fileSystemRepresentation], "POINTER_SPEED", [speedString(speed) UTF8String]);
}

static pid_t processID(const char *comm)
{
    int mib[3] = { CTL_KERN, KERN_PROC, KERN_PROC_ALL };
    struct kinfo_proc *procs;
    size_t len = 0;
    pid_t pid = 0;

    if (sysctl(mib, 3, NULL, &len, NULL, 0) != 0)
        return 0;
    len += 16 * sizeof(*procs);
    if ((procs = malloc(len)) == NULL)
        return 0;
    if (sysctl(mib, 3, procs, &len, NULL, 0) == 0) {
        for (size_t i = 0; i < len / sizeof(*procs) && pid == 0; i++) {
            if (strcmp(procs[i].kp_proc.p_comm, comm) == 0)
                pid = procs[i].kp_proc.p_pid;
        }
    }
    free(procs);
    return pid;
}

BOOL PDRestartSession(void)
{
    pid_t compositor = processID("neuswc"), pid;
    NSString *script;
    char *args[4];
    posix_spawnattr_t attr;
    int err;

    if (compositor == 0)
        return NO;
    // the session ends when neuswc does, the helper's own session id keeps it alive past that
    script = [NSString stringWithFormat:@"sleep 1; kill %d; sleep 3; exec launchctl start org.puredarwin.argon", compositor];
    args[0] = "/bin/sh", args[1] = "-c", args[2] = (char *)[script UTF8String], args[3] = NULL;
    posix_spawnattr_init(&attr);
    posix_spawnattr_setflags(&attr, POSIX_SPAWN_SETSID);
    err = posix_spawn(&pid, args[0], NULL, &attr, args, environ);
    posix_spawnattr_destroy(&attr);
    return err == 0;
}

NSString *PDWriteBootArgs(NSString *args)
{
    NSString *dev = espDevice(), *mnt = @"/Volumes/EFI", *file;
    NSFileManager *fm = [NSFileManager defaultManager];
    BOOL ok;

    if (dev == nil)
        return NSLocalizedString(@"No EFI partition was found.", @"");
    [fm createDirectoryAtPath:mnt withIntermediateDirectories:YES attributes:nil error:NULL];
    // PureDarwin's mount handles msdos itself, there is no separate mount_msdos
    if (run(@[ @"/sbin/mount", @"-t", @"msdos", [@"/dev/" stringByAppendingString:dev], mnt ]) != 0)
        return [NSString stringWithFormat:NSLocalizedString(@"Could not mount the EFI partition (%@).", @""), dev];
    file = [mnt stringByAppendingPathComponent:@"EFI/BOOT/boot-args.txt"];
    ok = [[args stringByAppendingString:@"\n"] writeToFile:file atomically:NO encoding:NSUTF8StringEncoding error:NULL];
    unmount([mnt fileSystemRepresentation], 0);
    return ok ? nil : NSLocalizedString(@"The EFI partition is mounted read-only.", @"");
}
