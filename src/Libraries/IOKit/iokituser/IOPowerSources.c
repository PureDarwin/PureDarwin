/*
 * IOPowerSources - power-source enumeration.
 *
 * Apple builds these descriptions in powerd and hands them out through
 * SCDynamicStore. PureDarwin has no powerd, so they are built here, on each
 * call, from the IOPMPowerSource services in the registry (PDACPIBattery
 * publishes AppleSmartBattery's keys).
 */

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>

CFTypeRef IOPSCopyPowerSourcesInfo(void);
CFArrayRef IOPSCopyPowerSourcesList(CFTypeRef blob);
CFDictionaryRef IOPSGetPowerSourceDescription(CFTypeRef blob, CFTypeRef ps);

static CFTypeRef
psProperty(CFDictionaryRef props, const char *key)
{
	CFStringRef k = CFStringCreateWithCString(kCFAllocatorDefault, key, kCFStringEncodingUTF8);
	CFTypeRef v = CFDictionaryGetValue(props, k);
	CFRelease(k);
	return v;
}

static int
psInt(CFDictionaryRef props, const char *key, int fallback)
{
	CFTypeRef v = psProperty(props, key);
	int n;

	if (v == NULL || CFGetTypeID(v) != CFNumberGetTypeID() || !CFNumberGetValue(v, kCFNumberIntType, &n)) {
		return fallback;
	}
	return n;
}

static Boolean
psBool(CFDictionaryRef props, const char *key)
{
	CFTypeRef v = psProperty(props, key);

	return v != NULL && CFGetTypeID(v) == CFBooleanGetTypeID() && CFBooleanGetValue(v);
}

static void
psSetInt(CFMutableDictionaryRef d, CFStringRef key, int value)
{
	CFNumberRef n = CFNumberCreate(kCFAllocatorDefault, kCFNumberIntType, &value);
	CFDictionarySetValue(d, key, n);
	CFRelease(n);
}

static void
psCopyString(CFMutableDictionaryRef d, CFStringRef key, CFDictionaryRef props, const char *from)
{
	CFTypeRef v = psProperty(props, from);

	if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID()) {
		CFDictionarySetValue(d, key, v);
	}
}

// one IOPMPowerSource's registry properties as an IOPS description, as powerd would build it
static CFDictionaryRef
psDescription(CFDictionaryRef props, int index)
{
	CFMutableDictionaryRef d = CFDictionaryCreateMutable(kCFAllocatorDefault, 0,
	    &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	int cur = psInt(props, "CurrentCapacity", 0), max = psInt(props, "MaxCapacity", 0);
	Boolean present = psBool(props, "BatteryInstalled");
	Boolean external = psBool(props, "ExternalConnected");
	Boolean charging = psBool(props, "IsCharging");
	Boolean charged = psBool(props, "FullyCharged");
	int toEmpty = psInt(props, "AvgTimeToEmpty", 65535), toFull = psInt(props, "AvgTimeToFull", 65535);
	char name[32];

	snprintf(name, sizeof(name), "InternalBattery-%d", index);
	CFStringRef s = CFStringCreateWithCString(kCFAllocatorDefault, name, kCFStringEncodingUTF8);
	CFDictionarySetValue(d, CFSTR("Name"), s);
	CFRelease(s);
	CFDictionarySetValue(d, CFSTR("Type"), CFSTR("InternalBattery"));
	CFDictionarySetValue(d, CFSTR("Transport Type"), CFSTR("Internal"));
	CFDictionarySetValue(d, CFSTR("Power Source State"), external ? CFSTR("AC Power") : CFSTR("Battery Power"));
	psSetInt(d, CFSTR("Power Source ID"), index + 1);
	CFDictionarySetValue(d, CFSTR("Is Present"), present ? kCFBooleanTrue : kCFBooleanFalse);
	CFDictionarySetValue(d, CFSTR("Is Charging"), charging ? kCFBooleanTrue : kCFBooleanFalse);
	if (charged) {
		CFDictionarySetValue(d, CFSTR("Is Charged"), kCFBooleanTrue);
	}
	// capacities are a percentage in IOPS, the registry has them in mAh
	int percent = max > 0 ? (int)(((long long)cur * 100 + max / 2) / max) : 0;
	psSetInt(d, CFSTR("Current Capacity"), percent > 100 ? 100 : percent);
	psSetInt(d, CFSTR("Max Capacity"), 100);
	// minutes, -1 while still calculating, 0 when it does not apply
	psSetInt(d, CFSTR("Time to Empty"), external ? 0 : (toEmpty == 65535 ? -1 : toEmpty));
	psSetInt(d, CFSTR("Time to Full Charge"), charged ? 0 : charging ? (toFull == 65535 ? -1 : toFull) : 0);
	int design = psInt(props, "DesignCapacity", 0);
	if (design > 0) {
		psSetInt(d, CFSTR("DesignCapacity"), design);
		psSetInt(d, CFSTR("Nominal Capacity"), max);
		// Apple calls a battery below 80 percent of its design capacity one to service
		CFDictionarySetValue(d, CFSTR("BatteryHealth"), max * 100 >= design * 80 ? CFSTR("Good") : CFSTR("Check Battery"));
	}
	int v = psInt(props, "Voltage", 0);
	if (v > 0) {
		psSetInt(d, CFSTR("Voltage"), v);
	}
	psSetInt(d, CFSTR("Current"), psInt(props, "Amperage", 0));
	psCopyString(d, CFSTR("Hardware Serial Number"), props, "Serial");
	psCopyString(d, CFSTR("DeviceName"), props, "DeviceName");
	return d;
}

/*
 * The blob is an array of the descriptions, and a power source is one of its
 * dictionaries. Callers only CFRelease the blob and pass its sources back.
 */
CFTypeRef
IOPSCopyPowerSourcesInfo(void)
{
	CFMutableArrayRef list = CFArrayCreateMutable(kCFAllocatorDefault, 0, &kCFTypeArrayCallBacks);
	io_iterator_t it = IO_OBJECT_NULL;
	io_service_t s;
	int index = 0;

	if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOPMPowerSource"), &it) != KERN_SUCCESS) {
		return list;
	}
	while ((s = IOIteratorNext(it)) != IO_OBJECT_NULL) {
		CFMutableDictionaryRef props = NULL;
		if (IORegistryEntryCreateCFProperties(s, &props, kCFAllocatorDefault, 0) == KERN_SUCCESS && props != NULL) {
			// a power source driver that has not filled anything in yet is left out
			if (CFDictionaryContainsKey(props, CFSTR("BatteryInstalled"))) {
				CFDictionaryRef d = psDescription(props, index++);
				CFArrayAppendValue(list, d);
				CFRelease(d);
			}
			CFRelease(props);
		}
		IOObjectRelease(s);
	}
	IOObjectRelease(it);
	return list;
}

CFArrayRef
IOPSCopyPowerSourcesList(CFTypeRef blob)
{
	if (blob == NULL || CFGetTypeID(blob) != CFArrayGetTypeID()) {
		return CFArrayCreate(kCFAllocatorDefault, NULL, 0, &kCFTypeArrayCallBacks);
	}
	return CFArrayCreateCopy(kCFAllocatorDefault, (CFArrayRef)blob);
}

CFDictionaryRef
IOPSGetPowerSourceDescription(CFTypeRef blob, CFTypeRef ps)
{
	// not a Copy/Create function, the dictionary belongs to the blob
	if (blob == NULL || ps == NULL || CFGetTypeID(blob) != CFArrayGetTypeID() || CFGetTypeID(ps) != CFDictionaryGetTypeID()) {
		return NULL;
	}
	CFArrayRef list = (CFArrayRef)blob;
	if (!CFArrayContainsValue(list, CFRangeMake(0, CFArrayGetCount(list)), ps)) {
		return NULL;
	}
	return (CFDictionaryRef)ps;
}

// power-source change notifications arrive on the notify(3) name powerd posts
// nothing posts it on PureDarwin yet, so the source is real but stays quiet: poll the info instead
#include <mach/mach.h>
#include <stdlib.h>

// libnotify from libSystem, its header is not on this library's include path
#define NOTIFY_STATUS_OK 0
uint32_t notify_register_mach_port(const char *name, mach_port_t *notify_port, int flags, int *out_token);
uint32_t notify_cancel(int token);

typedef void (*IOPowerSourceCallbackType)(void *context);

#define kIOPSNotifyAnyPowerSource "com.apple.system.powersources"

struct psNotification {
	IOPowerSourceCallbackType callback;
	void *context;
	int token;
};

static void
psCallout(CFMachPortRef port, void *msg, CFIndex size, void *info)
{
	(void)port;
	(void)msg;
	(void)size;
	struct psNotification *n = info;
	n->callback(n->context);
}

static void
psRelease(const void *info)
{
	struct psNotification *n = (struct psNotification *)info;
	notify_cancel(n->token);
	free(n);
}

CFRunLoopSourceRef IOPSNotificationCreateRunLoopSource(IOPowerSourceCallbackType callback, void *context);

CFRunLoopSourceRef
IOPSNotificationCreateRunLoopSource(IOPowerSourceCallbackType callback, void *context)
{
	mach_port_t port = MACH_PORT_NULL;

	if (callback == NULL) {
		return NULL;
	}
	struct psNotification *n = calloc(1, sizeof(*n));
	if (n == NULL) {
		return NULL;
	}
	n->callback = callback;
	n->context = context;
	if (notify_register_mach_port(kIOPSNotifyAnyPowerSource, &port, 0, &n->token) != NOTIFY_STATUS_OK) {
		free(n);
		return NULL;
	}
	CFMachPortContext ctx = { 0, n, NULL, psRelease, NULL };
	Boolean shouldFree = false;
	CFMachPortRef mp = CFMachPortCreateWithPort(kCFAllocatorDefault, port, psCallout, &ctx, &shouldFree);
	if (mp == NULL) {
		psRelease(n);
		return NULL;
	}
	CFRunLoopSourceRef source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, mp, 0);
	CFRelease(mp);
	return source;
}

/* On battery while a present battery says the machine is not on external power. */
static Boolean
psOnBattery(int *minutes)
{
	CFTypeRef blob = IOPSCopyPowerSourcesInfo();
	CFArrayRef list = blob;
	Boolean onBattery = false;

	*minutes = -1;
	for (CFIndex i = 0; i < CFArrayGetCount(list); i++) {
		CFDictionaryRef d = CFArrayGetValueAtIndex(list, i);
		CFTypeRef present = CFDictionaryGetValue(d, CFSTR("Is Present"));
		CFTypeRef state = CFDictionaryGetValue(d, CFSTR("Power Source State"));
		if (present == kCFBooleanTrue && state != NULL && CFEqual(state, CFSTR("Battery Power"))) {
			CFNumberRef n = CFDictionaryGetValue(d, CFSTR("Time to Empty"));
			onBattery = true;
			if (n != NULL) {
				CFNumberGetValue(n, kCFNumberIntType, minutes);
			}
		}
	}
	CFRelease(blob);
	return onBattery;
}

CFStringRef
IOPSGetProvidingPowerSourceType(CFTypeRef snapshot)
{
	int minutes;

	(void)snapshot;
	return psOnBattery(&minutes) ? CFSTR("Battery Power") : CFSTR("AC Power");
}

CFTimeInterval
IOPSGetTimeRemainingEstimate(void)
{
	int minutes;

	if (!psOnBattery(&minutes)) {
		return -2.0; /* kIOPSTimeRemainingUnlimited */
	}
	return minutes < 0 ? -1.0 /* kIOPSTimeRemainingUnknown */ : minutes * 60.0;
}
