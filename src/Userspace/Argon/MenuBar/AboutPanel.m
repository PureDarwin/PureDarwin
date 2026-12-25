/*
 * AboutPanel.m - the About PureDarwin window opened from the beak menu.
 *
 * Copyright (c) 2026 The PureDarwin Project
 *
 * SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
 */

#import "AboutPanel.h"
#include <sys/sysctl.h>
#include <sys/utsname.h>
#include <sys/attr.h>
#include <unistd.h>
#include <IOKit/IOKitLib.h>

#define PANEL_W 280
#define PANEL_H 384
#define ROW_H 16

static NSFont *font(NSString *name, CGFloat size)
{
    NSFont *f = [NSFont fontWithName:name size:size];

    return f != nil ? f : [NSFont systemFontOfSize:size];
}

// greys follow the appearance, light value to dark value after the demo's dark windows
static NSColor *grey(int v)
{
    static const int dark[][2] = {
        { 0x1b, 0xe6 }, { 0x4a, 0xc8 }, { 0x6e, 0xa0 }, { 0x8a, 0x96 }, { 0xec, 0x26 }, { 0xc4, 0x55 },
        { 0xfa, 0x3a }, { 0xe2, 0x14 }, { 0xd6, 0x14 },
    };
    int night = v;

    for (unsigned i = 0; i < sizeof(dark) / sizeof(dark[0]); i++)
        if (dark[i][0] == v)
            night = dark[i][1];
    return [NSColor colorWithName:nil dynamicProvider:^NSColor *(NSAppearance *a) {
        return [NSColor colorWithCalibratedWhite:([a _isDark] ? night : v) / 255.0 alpha:1];
    }];
}

static BOOL darkNow(void)
{
    return [[NSAppearance currentDrawingAppearance] _isDark];
}

static NSString *sysctlString(const char *name)
{
    char buf[512];
    size_t len = sizeof(buf);

    if (sysctlbyname(name, buf, &len, NULL, 0) != 0 || len == 0)
        return nil;
    buf[sizeof(buf) - 1] = 0;
    return [NSString stringWithUTF8String:buf];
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

// "Darwin 25.5.0 (xnu-12377)", the xnu tag cut from kern.version at its first dot
static NSString *kernelVersion(void)
{
    struct utsname u;
    NSString *version = sysctlString("kern.version");
    NSRange xnu = version != nil ? xnuTagRange(version) : NSMakeRange(NSNotFound, 0);
    NSString *tag = nil;

    if (uname(&u) != 0)
        return @"Darwin";
    if (xnu.location != NSNotFound) {
        NSString *rest = [version substringFromIndex:xnu.location];
        NSRange end = [rest rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:@".~/: "]];

        tag = end.location != NSNotFound ? [rest substringToIndex:end.location] : rest;
    }
    if (tag != nil)
        return [NSString stringWithFormat:@"%s %s (%@)", u.sysname, u.release, tag];
    return [NSString stringWithFormat:@"%s %s", u.sysname, u.release];
}

// the strings of a device tree property, which holds them NUL-separated
static NSArray<NSString *> *dtStrings(io_registry_entry_t entry, CFStringRef key)
{
    NSMutableArray *out = [NSMutableArray array];
    CFTypeRef value = IORegistryEntryCreateCFProperty(entry, key, kCFAllocatorDefault, 0);

    if (value != NULL && CFGetTypeID(value) == CFDataGetTypeID()) {
        const char *p = (const char *)CFDataGetBytePtr(value), *end = p + CFDataGetLength(value);

        while (p < end) {
            size_t n = strnlen(p, end - p);

            if (n > 0)
                [out addObject:[[NSString alloc] initWithBytes:p length:n encoding:NSUTF8StringEncoding] ?: @""];
            p += n + 1;
        }
    }
    if (value != NULL)
        CFRelease(value);
    return out;
}

// "allwinner,sun60i-a733" -> "Allwinner A733", "qcom,sc8280xp" -> "Qualcomm SC8280XP"
static NSString *armSoC(void)
{
    NSDictionary *vendors = @{ @"allwinner": @"Allwinner", @"qcom": @"Qualcomm", @"rockchip": @"Rockchip",
                               @"brcm": @"Broadcom", @"apple": @"Apple", @"nvidia": @"NVIDIA", @"mediatek": @"MediaTek",
                               @"amlogic": @"Amlogic", @"samsung": @"Samsung", @"fsl": @"NXP", @"nxp": @"NXP",
                               @"ti": @"Texas Instruments", @"sophgo": @"Sophgo", @"starfive": @"StarFive" };
    io_registry_entry_t root = IORegistryEntryFromPath(kIOMainPortDefault, "IODeviceTree:/");
    NSString *soc = nil;

    if (root == MACH_PORT_NULL)
        return nil;
    for (NSString *c in [[dtStrings(root, CFSTR("compatible")) reverseObjectEnumerator] allObjects]) {
        NSArray *parts = [c componentsSeparatedByString:@","];
        NSString *vendor = parts.count == 2 ? vendors[parts[0]] : nil;

        if (vendor == nil)
            continue;
        NSString *model = parts[1];
        NSRange dash = [model rangeOfString:@"-" options:NSBackwardsSearch];

        // allwinner's sunNNi- family prefix and similar, the chip name is the last part
        if (dash.location != NSNotFound && [model hasPrefix:@"sun"])
            model = [model substringFromIndex:dash.location + 1];
        soc = [NSString stringWithFormat:@"%@ %@", vendor, model.uppercaseString];
        break;
    }
    IOObjectRelease(root);
    return soc;
}

// "2x Cortex-A76 + 6x Cortex-A55" from each cpu node's compatible, in device tree order
static NSString *armCores(void)
{
    io_registry_entry_t cpus = IORegistryEntryFromPath(kIOMainPortDefault, "IODeviceTree:/cpus");
    io_iterator_t it = MACH_PORT_NULL;
    io_registry_entry_t cpu;
    NSMutableArray *order = [NSMutableArray array];
    NSMutableDictionary *count = [NSMutableDictionary dictionary];

    if (cpus == MACH_PORT_NULL)
        return nil;
    if (IORegistryEntryGetChildIterator(cpus, kIODeviceTreePlane, &it) == KERN_SUCCESS) {
        while ((cpu = IOIteratorNext(it)) != MACH_PORT_NULL) {
            NSArray *type = dtStrings(cpu, CFSTR("device_type"));
            NSArray *compat = dtStrings(cpu, CFSTR("compatible"));

            if ([type.firstObject isEqualToString:@"cpu"] && compat.count > 0) {
                NSArray *parts = [compat.firstObject componentsSeparatedByString:@","];
                NSString *core = parts.lastObject;

                if ([core hasPrefix:@"cortex-"])
                    core = [@"Cortex-" stringByAppendingString:[core substringFromIndex:7].uppercaseString];
                else if ([core hasPrefix:@"neoverse-"])
                    core = [@"Neoverse-" stringByAppendingString:[core substringFromIndex:9].uppercaseString];
                else if (core.length > 0)
                    core = core.capitalizedString;
                if (count[core] == nil)
                    [order addObject:core];
                count[core] = @([count[core] intValue] + 1);
            }
            IOObjectRelease(cpu);
        }
        IOObjectRelease(it);
    }
    IOObjectRelease(cpus);
    if (order.count == 0)
        return nil;
    NSMutableArray *parts = [NSMutableArray array];
    for (NSString *core in order)
        [parts addObject:[NSString stringWithFormat:@"%dx %@", [count[core] intValue], core]];
    return [parts componentsJoinedByString:@" + "];
}

// x86: vendor and model from CPUID (machdep.cpu.brand_string), without the trademark marks.
// arm: the SoC vendor and model and its core types from the device tree, else the kernel's brand string.
static NSString *processor(void)
{
    struct utsname u;
    char brand[256] = { 0 };
    int cpus = 0;
    size_t len = sizeof(cpus);

    sysctlbyname("hw.ncpu", &cpus, &len, NULL, 0);
    if (cpus < 1)
        cpus = 1;
    uname(&u);
    if (strncmp(u.machine, "arm", 3) == 0) {
        NSString *soc = armSoC(), *cores = armCores();

        if (soc != nil && cores != nil)
            return [NSString stringWithFormat:@"%@, %@", soc, cores];
        if (cores != nil)
            return cores;
        if (soc != nil)
            return [NSString stringWithFormat:NSLocalizedString(@"%1$@, %2$d cores", @""), soc, cpus];
    }
    len = sizeof(brand) - 1;
    if (sysctlbyname("machdep.cpu.brand_string", brand, &len, NULL, 0) == 0 && brand[0] != '\0') {
        NSMutableString *name = [NSMutableString stringWithUTF8String:brand];

        for (NSString *mark in @[ @"(R)", @"(r)", @"(TM)", @"(tm)", @" CPU", @" Processor" ])
            [name replaceOccurrencesOfString:mark withString:@"" options:0 range:NSMakeRange(0, name.length)];
        while ([name replaceOccurrencesOfString:@"  " withString:@" " options:0 range:NSMakeRange(0, name.length)] > 0)
            ;
        NSString *model = [name stringByTrimmingCharactersInSet:[NSCharacterSet whitespaceCharacterSet]];

        if (model.length > 0) {
            if ([model rangeOfString:@"-core" options:NSCaseInsensitiveSearch].location != NSNotFound)
                return model;
            return [NSString stringWithFormat:NSLocalizedString(@"%1$d-core %2$@", @""), cpus, model];
        }
    }
    return [NSString stringWithFormat:NSLocalizedString(@"%1$d-core %2$s", @""), cpus, u.machine];
}

static NSString *memory(void)
{
    uint64_t bytes = 0;
    size_t len = sizeof(bytes);

    if (sysctlbyname("hw.memsize", &bytes, &len, NULL, 0) != 0 || bytes == 0)
        return NSLocalizedString(@"Unknown", @"");
    return [NSString stringWithFormat:NSLocalizedString(@"%llu GB", @""), (unsigned long long)((bytes + (1ULL << 29)) >> 30)];
}

static uint32_t dataWord(CFTypeRef data)
{
    uint32_t v = 0;

    if (data != NULL && CFGetTypeID(data) == CFDataGetTypeID() && CFDataGetLength(data) >= 4)
        CFDataGetBytes(data, CFRangeMake(0, 4), (UInt8 *)&v);
    return v;
}

static NSString *stringOf(CFTypeRef v)
{
    if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID())
        return [[(NSString *)v copy] autorelease];
    return nil;
}

// the first drm gpu's IOAccelerator, by its model or else its vendor-name
static NSString *acceleratorName(void)
{
    io_iterator_t iter = IO_OBJECT_NULL;
    io_service_t accel;
    NSString *result = nil;

    if (IOServiceGetMatchingServices(MACH_PORT_NULL, IOServiceMatching("IOAccelerator"), &iter) != KERN_SUCCESS)
        return nil;
    while (result == nil && (accel = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
        CFTypeRef model = IORegistryEntryCreateCFProperty(accel, CFSTR("model"), kCFAllocatorDefault, 0);
        CFTypeRef vendor = IORegistryEntryCreateCFProperty(accel, CFSTR("vendor-name"), kCFAllocatorDefault, 0);
        CFTypeRef driver = IORegistryEntryCreateCFProperty(accel, CFSTR("drm-driver"), kCFAllocatorDefault, 0);

        if (stringOf(driver) != nil) {
            result = stringOf(model);
            if ([result length] == 0)
                result = stringOf(vendor);
            if ([result length] == 0)
                result = nil;
        }
        if (driver != NULL)
            CFRelease(driver);
        if (model != NULL)
            CFRelease(model);
        if (vendor != NULL)
            CFRelease(vendor);
        IOObjectRelease(accel);
    }
    IOObjectRelease(iter);
    return result;
}

// the first PCI display controller, by its model string or else its vendor, else the first drm gpu
static NSString *graphics(void)
{
    io_iterator_t iter = IO_OBJECT_NULL;
    io_service_t dev;
    NSString *result = nil;

    if (IOServiceGetMatchingServices(MACH_PORT_NULL, IOServiceMatching("IOPCIDevice"), &iter) != KERN_SUCCESS)
        return NSLocalizedString(@"Unknown", @"");
    while (result == nil && (dev = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
        CFTypeRef cls = IORegistryEntryCreateCFProperty(dev, CFSTR("class-code"), kCFAllocatorDefault, 0);
        CFTypeRef model = IORegistryEntryCreateCFProperty(dev, CFSTR("model"), kCFAllocatorDefault, 0);
        CFTypeRef vendor = IORegistryEntryCreateCFProperty(dev, CFSTR("vendor-id"), kCFAllocatorDefault, 0);

        if ((dataWord(cls) >> 16) == 0x03) {
            if (model != NULL && CFGetTypeID(model) == CFDataGetTypeID())
                result = [[[NSString alloc] initWithBytes:CFDataGetBytePtr(model) length:strnlen((const char *)CFDataGetBytePtr(model), CFDataGetLength(model))
                                                 encoding:NSUTF8StringEncoding] autorelease];
            else if (model != NULL && CFGetTypeID(model) == CFStringGetTypeID())
                result = [[(NSString *)model copy] autorelease];
            if ([result length] == 0) {
                switch (dataWord(vendor) & 0xffff) {
                    case 0x1002: result = @"AMD Radeon"; break;
                    case 0x10de: result = @"NVIDIA"; break;
                    case 0x8086: result = @"Intel Graphics"; break;
                    case 0x1af4: result = @"Virtio GPU"; break;
                    case 0x1234: result = @"QEMU Standard VGA"; break;
                    case 0x15ad: result = @"VMware SVGA"; break;
                    default: result = NSLocalizedString(@"Display controller", @""); break;
                }
            }
        }
        if (cls != NULL)
            CFRelease(cls);
        if (model != NULL)
            CFRelease(model);
        if (vendor != NULL)
            CFRelease(vendor);
        IOObjectRelease(dev);
    }
    IOObjectRelease(iter);
    if (result == nil)
        result = acceleratorName();
    return result != nil ? result : NSLocalizedString(@"Unknown", @"");
}

// the root volume's name, PureDarwin when the filesystem keeps none
static NSString *startupDisk(void)
{
    struct attrlist list = { ATTR_BIT_MAP_COUNT, 0, 0, ATTR_VOL_INFO | ATTR_VOL_NAME, 0, 0, 0 };
    struct {
        uint32_t length;
        attrreference_t name;
        char buf[256];
    } __attribute__((packed)) reply;

    if (getattrlist("/", &list, &reply, sizeof(reply), 0) == 0 && reply.name.attr_length > 1) {
        NSString *name = [NSString stringWithUTF8String:(char *)&reply.name + reply.name.attr_dataoffset];

        if ([name length] > 0 && ![name isEqualToString:@"/"])
            return name;
    }
    return @"PureDarwin";
}

@interface AboutView : NSView {
    NSArray *_rows;
    NSString *_version;
    NSString *_product;
    NSRect _button;
    BOOL _pressed;
}
@end

@implementation AboutView

- (instancetype)initWithFrame:(NSRect)frame
{
    NSDictionary *sv = [NSDictionary dictionaryWithContentsOfFile:@"/System/Library/CoreServices/SystemVersion.plist"];

    if ((self = [super initWithFrame:frame]) == nil)
        return nil;
    // the product the plist names, PureDarwin on PD and Argon on Linux
    _product = [sv[@"ProductName"] ?: @"PureDarwin" copy];
    _version = [[NSString alloc] initWithFormat:NSLocalizedString(@"Version %1$@ (%2$@)", @""), sv[@"ProductUserVisibleVersion"] ?: sv[@"ProductVersion"] ?: @"?", sv[@"ProductBuildVersion"] ?: @"?"];
    NSMutableArray *rows = [NSMutableArray arrayWithObject:@[ NSLocalizedString(@"Kernel", @""), kernelVersion() ]];
    const char *desktop = getenv("XDG_CURRENT_DESKTOP");

    // the session names its desktop, Argon under argon-session
    if (desktop != NULL && desktop[0] != '\0')
        [rows addObject:@[ NSLocalizedString(@"Desktop", @""), [NSString stringWithUTF8String:desktop] ]];
    [rows addObjectsFromArray:@[
        @[ NSLocalizedString(@"Processor", @""), processor() ],
        @[ NSLocalizedString(@"Memory", @""), memory() ],
        @[ NSLocalizedString(@"Graphics", @""), graphics() ],
        @[ NSLocalizedString(@"Startup Disk", @""), startupDisk() ],
    ]];
    _rows = [rows copy];
    return self;
}

- (void)dealloc
{
    [_rows release];
    [_version release];
    [_product release];
    [super dealloc];
}

- (BOOL)isFlipped
{
    return YES;
}

- (void)drawCentered:(NSString *)text at:(CGFloat)y attributes:(NSDictionary *)attrs
{
    NSSize size = [text sizeWithAttributes:attrs];

    [text drawAtPoint:NSMakePoint(floor((PANEL_W - size.width) / 2), y) withAttributes:attrs];
}

- (void)drawRect:(NSRect)dirty
{
    NSImage *logo = [[[NSImage alloc] initWithContentsOfFile:[[NSBundle mainBundle] pathForResource:darkNow() ? @"logo-large-white" : @"logo-large" ofType:@"png"]] autorelease];
    NSDictionary *key = @{ NSFontAttributeName: font(@"Inter-SemiBold", 11), NSForegroundColorAttributeName: grey(0x1b) };
    NSDictionary *value = @{ NSFontAttributeName: font(@"Inter-Regular", 11), NSForegroundColorAttributeName: grey(0x4a) };
    NSDictionary *fine = @{ NSFontAttributeName: font(@"Inter-Regular", 10), NSForegroundColorAttributeName: grey(0x8a) };
    NSDictionary *label = @{ NSFontAttributeName: font(@"Inter-Regular", 12), NSForegroundColorAttributeName: grey(0x1b) };
    CGFloat keyW = 0, valueW = 0, x, y;
    NSSize size;

    [[NSBezierPath bezierPathWithRoundedRect:[self bounds] xRadius:8 yRadius:8] addClip];
    [grey(0xec) setFill];
    NSRectFill([self bounds]);

    [logo drawInRect:NSMakeRect((PANEL_W - 96) / 2, 40, 96, 96) fromRect:NSZeroRect operation:NSCompositeSourceOver fraction:1 respectFlipped:YES hints:nil];
    [self drawCentered:_product at:146 attributes:@{ NSFontAttributeName: font(@"Inter-Bold", 22), NSForegroundColorAttributeName: grey(0x1b) }];
    [self drawCentered:_version at:176 attributes:@{ NSFontAttributeName: font(@"Inter-Regular", 11), NSForegroundColorAttributeName: grey(0x6e) }];

    // two columns, names right-aligned against the values, the pair centred like the demo's grid
    for (NSArray *row in _rows) {
        keyW = MAX(keyW, [row[0] sizeWithAttributes:key].width);
        valueW = MAX(valueW, [row[1] sizeWithAttributes:value].width);
    }
    valueW = MIN(valueW, PANEL_W - 44 - keyW - 8);
    x = floor((PANEL_W - keyW - 8 - valueW) / 2);
    y = 204;
    for (NSArray *row in _rows) {
        size = [row[0] sizeWithAttributes:key];
        [row[0] drawAtPoint:NSMakePoint(x + keyW - size.width, y) withAttributes:key];
        [row[1] drawInRect:NSMakeRect(x + keyW + 8, y, valueW + 1, ROW_H) withAttributes:value];
        y += ROW_H;
    }

    // the demo's More Info button, a white pill with a hairline border
    size = [NSLocalizedString(@"More Info…", @"") sizeWithAttributes:label];
    _button = NSMakeRect(floor((PANEL_W - size.width - 28) / 2), y + 16, ceil(size.width) + 28, 22);
    [grey(0xc4) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:_button xRadius:6 yRadius:6] fill];
    [(_pressed ? (darkNow() ? grey(0x50) : grey(0xe2)) : grey(0xfa)) setFill];
    [[NSBezierPath bezierPathWithRoundedRect:NSInsetRect(_button, 1, 1) xRadius:5 yRadius:5] fill];
    [NSLocalizedString(@"More Info…", @"") drawAtPoint:NSMakePoint(NSMinX(_button) + 14, NSMinY(_button) + floor((22 - size.height) / 2)) withAttributes:label];

    [self drawCentered:NSLocalizedString(@"© The PureDarwin Project", @"") at:NSMaxY(_button) + 14 attributes:fine];
    [self drawCentered:@"Icons: Trenta, CC-BY-SA-4.0" at:NSMaxY(_button) + 28 attributes:fine];
}

// MenuBar runs in the background, so its panel is often not key when clicked
- (BOOL)acceptsFirstMouse:(NSEvent *)event
{
    return YES;
}

// the menu that opens the panel works from the keyboard, so the panel has to as well
- (BOOL)acceptsFirstResponder
{
    return YES;
}

- (void)keyDown:(NSEvent *)event
{
    NSString *c = [event charactersIgnoringModifiers];

    if ([c isEqualToString:@"\e"])
        [[self window] performClose:nil];
    else if ([c isEqualToString:@"\r"])
        [self moreInfo];
    else
        [super keyDown:event];
}

- (BOOL)performKeyEquivalent:(NSEvent *)event
{
    if (([event modifierFlags] & NSCommandKeyMask) && [[event charactersIgnoringModifiers] isEqualToString:@"w"]) {
        [[self window] performClose:nil];
        return YES;
    }
    return [super performKeyEquivalent:event];
}

// the title bar is gone, so the panel's whole background moves the window
- (void)mouseDown:(NSEvent *)event
{
    NSPoint p = [self convertPoint:[event locationInWindow] fromView:nil];

    if (!NSPointInRect(p, _button)) {
        [[self window] performWindowDragWithEvent:event];
        return;
    }
    _pressed = YES;
    [self display];
    _pressed = NO;
    [self setNeedsDisplay:YES];
    [self moreInfo];
}

// the full hardware report, like the System Report macOS opens from here
- (void)moreInfo
{
    [[NSWorkspace sharedWorkspace] launchApplication:@"/Applications/Utilities/System Information.app"];
}

@end

@implementation AboutPanel

+ (AboutPanel *)sharedPanel
{
    static AboutPanel *panel;

    if (panel == nil)
        panel = [[AboutPanel alloc] init];
    return panel;
}

- (void)show
{
    NSRect screen = [[NSScreen mainScreen] visibleFrame];

    if (_window == nil) {
        _window = [[NSWindow alloc] initWithContentRect:NSMakeRect(0, 0, PANEL_W, PANEL_H)
                                              styleMask:NSTitledWindowMask | NSClosableWindowMask | NSFullSizeContentViewWindowMask
                                                backing:NSBackingStoreBuffered
                                                  defer:NO];
        [_window setTitle:NSLocalizedString(@"About PureDarwin", @"")];
        [_window setTitlebarAppearsTransparent:YES];
        [_window setTitleVisibility:NSWindowTitleHidden];
        [_window setReleasedWhenClosed:NO];
        [_window setContentView:[[[AboutView alloc] initWithFrame:NSMakeRect(0, 0, PANEL_W, PANEL_H)] autorelease]];
    }
    [_window setFrameOrigin:NSMakePoint(floor(NSMidX(screen) - PANEL_W / 2), floor(NSMidY(screen) - PANEL_H / 2 + 40))];
    [_window makeKeyAndOrderFront:nil];
    [_window makeFirstResponder:[_window contentView]];
}

@end
