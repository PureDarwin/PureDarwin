// displaymode.c - lists displays and their modes, switches a display's mode and keeps it across
// reboots, adds CVT modes and installs EDID overrides
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// The list comes from each IOFramebuffer's PDDisplayModes property. Changes go through the DRM
// framebuffer's mode client (type 'pddm'), which takes administrators only. Saved modes live in
// /Library/Preferences/org.puredarwin.displaymode.plist, EDID overrides in /Library/Displays/Overrides,
// and "displaymode apply" puts both back at boot.

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cvt.h"

#define PREFS_PATH	"/Library/Preferences/org.puredarwin.displaymode.plist"
#define OVERRIDES_DIR	"/Library/Displays/Overrides"
#define MAX_DISPLAYS	16
#define MAX_EDID	4096

// the mode client of PDDRMFramebuffer
#define MODE_CLIENT_TYPE	0x7064646dU	// 'pddm'
enum { kModeSet = 0, kModeAdd = 1, kModeSetEDID = 2, kModeSetPower = 4 };

// struct pd_drm_fb_mode in the kernel's pd_drm_fb.h, field for field
struct kmode {
	uint32_t width, height, refresh, preferred;
	uint32_t refresh_mhz, clock_khz;
	uint32_t hsync_start, hsync_end, htotal;
	uint32_t vsync_start, vsync_end, vtotal;
	uint32_t flags;
};
#define KMODE_PHSYNC	0x1
#define KMODE_PVSYNC	0x2
#define KMODE_INTERLACE	0x4
#define KMODE_CUSTOM	0x8

struct mode {
	uint32_t id, width, height, refresh_mhz;
	int preferred, current;
	int has_timing;
	struct kmode timing;
};

struct display {
	io_service_t service;
	char driver[64];
	char connector[48];
	char key[64];		// what the saved settings are filed under
	int controllable;	// a DRM framebuffer with the mode client
	uint8_t edid[MAX_EDID];
	size_t edid_len;
	struct mode *modes;
	int nmodes;
};

static struct display displays[MAX_DISPLAYS];
static int ndisplays;

static uint32_t
dict_u32(CFDictionaryRef dict, const char *name)
{
	CFStringRef key = CFStringCreateWithCString(NULL, name, kCFStringEncodingASCII);
	CFTypeRef value = CFDictionaryGetValue(dict, key);
	uint64_t n = 0;

	CFRelease(key);
	if (value != NULL && CFGetTypeID(value) == CFNumberGetTypeID())
		CFNumberGetValue((CFNumberRef)value, kCFNumberSInt64Type, &n);
	return (uint32_t)n;
}

static int
dict_bool(CFDictionaryRef dict, const char *name)
{
	CFStringRef key = CFStringCreateWithCString(NULL, name, kCFStringEncodingASCII);
	CFTypeRef value = CFDictionaryGetValue(dict, key);

	CFRelease(key);
	return value != NULL && CFGetTypeID(value) == CFBooleanGetTypeID() && CFBooleanGetValue((CFBooleanRef)value);
}

static void
dict_set_u32(CFMutableDictionaryRef dict, const char *name, uint32_t v)
{
	CFStringRef key = CFStringCreateWithCString(NULL, name, kCFStringEncodingASCII);
	int64_t n = v;
	CFNumberRef number = CFNumberCreate(NULL, kCFNumberSInt64Type, &n);

	CFDictionarySetValue(dict, key, number);
	CFRelease(number);
	CFRelease(key);
}

static void
property_string(io_service_t service, const char *name, char *out, size_t len)
{
	CFStringRef key = CFStringCreateWithCString(NULL, name, kCFStringEncodingASCII);
	CFTypeRef value = IORegistryEntryCreateCFProperty(service, key, NULL, 0);

	CFRelease(key);
	out[0] = '\0';
	if (value == NULL)
		return;
	if (CFGetTypeID(value) == CFStringGetTypeID())
		CFStringGetCString((CFStringRef)value, out, (CFIndex)len, kCFStringEncodingUTF8);
	else if (CFGetTypeID(value) == CFDataGetTypeID())
		snprintf(out, len, "%.*s", (int)CFDataGetLength((CFDataRef)value), CFDataGetBytePtr((CFDataRef)value));
	CFRelease(value);
}

// the EDID's manufacturer, product and serial: the same monitor gets the same key on any port
static void
edid_key(const uint8_t *e, size_t len, char *out, size_t outlen)
{
	uint16_t mfg;

	if (len < 128) {
		out[0] = '\0';
		return;
	}
	mfg = (uint16_t)(e[8] << 8 | e[9]);
	snprintf(out, outlen, "%c%c%c-%04x-%08x", '@' + ((mfg >> 10) & 0x1f), '@' + ((mfg >> 5) & 0x1f),
	    '@' + (mfg & 0x1f), e[10] | e[11] << 8,
	    (unsigned)(e[12] | e[13] << 8 | e[14] << 16 | (uint32_t)e[15] << 24));
}

// the monitor's name from its EDID display descriptor, empty when it has none
static void
edid_name(const uint8_t *e, size_t len, char *out, size_t outlen)
{
	out[0] = '\0';
	for (size_t off = 54; len >= 128 && off <= 108; off += 18) {
		if (e[off] == 0 && e[off + 1] == 0 && e[off + 3] == 0xfc) {
			size_t n = 0;
			for (size_t i = off + 5; i < off + 18 && e[i] != 0x0a && n + 1 < outlen; i++)
				out[n++] = (char)e[i];
			out[n] = '\0';
			return;
		}
	}
}

static void
free_displays(void)
{
	for (int i = 0; i < ndisplays; i++) {
		free(displays[i].modes);
		IOObjectRelease(displays[i].service);
	}
	memset(displays, 0, sizeof(displays));
	ndisplays = 0;
}

static void
read_modes(struct display *d)
{
	CFTypeRef modes = IORegistryEntryCreateCFProperty(d->service, CFSTR("PDDisplayModes"), NULL, 0);

	free(d->modes);
	d->modes = NULL;
	d->nmodes = 0;
	if (modes == NULL || CFGetTypeID(modes) != CFArrayGetTypeID()) {
		if (modes != NULL)
			CFRelease(modes);
		return;
	}
	CFIndex count = CFArrayGetCount((CFArrayRef)modes);
	d->modes = calloc((size_t)count + 1, sizeof(struct mode));
	for (CFIndex i = 0; d->modes != NULL && i < count; i++) {
		CFDictionaryRef m = CFArrayGetValueAtIndex((CFArrayRef)modes, i);
		struct mode *out = &d->modes[d->nmodes];

		if (CFGetTypeID(m) != CFDictionaryGetTypeID())
			continue;
		out->id = dict_u32(m, "ID");
		out->width = dict_u32(m, "Width");
		out->height = dict_u32(m, "Height");
		out->refresh_mhz = dict_u32(m, "RefreshMilliHz");
		out->preferred = dict_bool(m, "Preferred");
		out->current = dict_bool(m, "Current");
		out->timing.clock_khz = dict_u32(m, "PixelClockKHz");
		out->has_timing = out->timing.clock_khz != 0;
		out->timing.width = out->width;
		out->timing.height = out->height;
		out->timing.hsync_start = dict_u32(m, "HSyncStart");
		out->timing.hsync_end = dict_u32(m, "HSyncEnd");
		out->timing.htotal = dict_u32(m, "HTotal");
		out->timing.vsync_start = dict_u32(m, "VSyncStart");
		out->timing.vsync_end = dict_u32(m, "VSyncEnd");
		out->timing.vtotal = dict_u32(m, "VTotal");
		out->timing.flags = dict_u32(m, "Flags");
		d->nmodes++;
	}
	CFRelease(modes);
}

static void
read_edid(struct display *d)
{
	CFTypeRef edid = IORegistryEntryCreateCFProperty(d->service, CFSTR("IODisplayEDID"), NULL, 0);

	d->edid_len = 0;
	if (edid != NULL && CFGetTypeID(edid) == CFDataGetTypeID()) {
		d->edid_len = (size_t)CFDataGetLength((CFDataRef)edid);
		if (d->edid_len > sizeof(d->edid))
			d->edid_len = sizeof(d->edid);
		memcpy(d->edid, CFDataGetBytePtr((CFDataRef)edid), d->edid_len);
	}
	if (edid != NULL)
		CFRelease(edid);
}

static int
by_registry_id(const void *a, const void *b)
{
	uint64_t ia = 0, ib = 0;

	IORegistryEntryGetRegistryEntryID(((const struct display *)a)->service, &ia);
	IORegistryEntryGetRegistryEntryID(((const struct display *)b)->service, &ib);
	return ia < ib ? -1 : ia > ib;
}

// every IOFramebuffer, oldest first, so display numbers stay put while nothing is plugged in
static int
load_displays(void)
{
	io_iterator_t iter;
	io_service_t service;

	free_displays();
	if (IOServiceGetMatchingServices(kIOMasterPortDefault, IOServiceMatching("IOFramebuffer"), &iter) !=
	    KERN_SUCCESS)
		return -1;
	while ((service = IOIteratorNext(iter)) != IO_OBJECT_NULL) {
		struct display *d;
		io_name_t cls;

		if (ndisplays == MAX_DISPLAYS) {
			IOObjectRelease(service);
			continue;
		}
		d = &displays[ndisplays++];
		d->service = service;
		IOObjectGetClass(service, cls);
		snprintf(d->driver, sizeof(d->driver), "%s", cls);
		property_string(service, "PDDisplayConnectorName", d->connector, sizeof(d->connector));
		if (d->connector[0] == '\0')
			property_string(service, "PDDisplayConnectorType", d->connector, sizeof(d->connector));
		char control[16];
		property_string(service, "PDDisplayModeControl", control, sizeof(control));
		d->controllable = strcmp(control, "drm") == 0;
	}
	IOObjectRelease(iter);
	qsort(displays, (size_t)ndisplays, sizeof(displays[0]), by_registry_id);
	for (int i = 0; i < ndisplays; i++) {
		struct display *d = &displays[i];

		read_modes(d);
		read_edid(d);
		edid_key(d->edid, d->edid_len, d->key, sizeof(d->key));
		if (d->key[0] == '\0')
			snprintf(d->key, sizeof(d->key), "%s:%s", d->driver, d->connector[0] ? d->connector : "0");
	}
	return 0;
}

static struct display *
display_arg(const char *arg)
{
	char *end;
	long n = strtol(arg, &end, 10);

	if (*end != '\0' || n < 0 || n >= ndisplays) {
		fprintf(stderr, "displaymode: no display %s, displaymode list shows them\n", arg);
		return NULL;
	}
	return &displays[n];
}

static void
format_hz(uint32_t mhz, char *out, size_t len)
{
	if (mhz % 1000 == 0)
		snprintf(out, len, "%u", mhz / 1000);
	else
		snprintf(out, len, "%u.%03u", mhz / 1000, mhz % 1000);
	// 59.940 reads better as 59.94
	size_t n = strlen(out);
	while (strchr(out, '.') != NULL && n > 0 && out[n - 1] == '0')
		out[--n] = '\0';
}

static void
print_timing(const struct kmode *t)
{
	printf("        %u.%03u MHz  h %u %u %u %u  v %u %u %u %u  %chsync %cvsync%s\n", t->clock_khz / 1000,
	    t->clock_khz % 1000, t->width, t->hsync_start, t->hsync_end, t->htotal, t->height, t->vsync_start,
	    t->vsync_end, t->vtotal, (t->flags & KMODE_PHSYNC) ? '+' : '-', (t->flags & KMODE_PVSYNC) ? '+' : '-',
	    (t->flags & KMODE_INTERLACE) ? " interlace" : "");
}

static int
cmd_list(int verbose)
{
	if (ndisplays == 0) {
		printf("no framebuffers\n");
		return 1;
	}
	for (int i = 0; i < ndisplays; i++) {
		struct display *d = &displays[i];
		char name[16];

		edid_name(d->edid, d->edid_len, name, sizeof(name));
		printf("display %d: %s%s%s, %s%s%s\n", i, d->driver, d->connector[0] ? " " : "", d->connector,
		    name[0] ? name : "no EDID name", d->edid_len ? ", " : "", d->edid_len ? d->key : "");
		if (!d->controllable)
			printf("  this driver lists its modes only, displaymode cannot switch them\n");
		if (d->nmodes == 0)
			printf("  no mode list\n");
		for (int j = 0; j < d->nmodes; j++) {
			struct mode *m = &d->modes[j];
			char hz[16];

			format_hz(m->refresh_mhz, hz, sizeof(hz));
			printf("  %c %3u  %ux%u @ %s Hz%s%s\n", m->current ? '*' : ' ', m->id, m->width, m->height, hz,
			    m->preferred ? "  preferred" : "", (m->timing.flags & KMODE_CUSTOM) ? "  custom" : "");
			if (verbose && m->has_timing)
				print_timing(&m->timing);
		}
	}
	return 0;
}

// a parsed WxH[@Hz], refresh 0 for the highest
static int
parse_size(const char *arg, uint32_t *w, uint32_t *h, double *hz)
{
	char tail = 0;

	*hz = 0;
	if (sscanf(arg, "%ux%u@%lf%c", w, h, hz, &tail) == 3)
		return 0;
	*hz = 0;
	if (sscanf(arg, "%ux%u%c", w, h, &tail) == 2)
		return 0;
	return -1;
}

// the listed mode closest to the request: the highest refresh when hz is 0, else the nearest
// within half a Hz
static struct mode *
find_mode(struct display *d, uint32_t w, uint32_t h, double hz)
{
	struct mode *best = NULL;
	double best_diff = 0.5001;

	for (int i = 0; i < d->nmodes; i++) {
		struct mode *m = &d->modes[i];

		if (m->width != w || m->height != h)
			continue;
		if (hz == 0) {
			if (best == NULL || m->refresh_mhz > best->refresh_mhz)
				best = m;
		} else {
			double diff = fabs(m->refresh_mhz / 1000.0 - hz);
			if (diff < best_diff) {
				best = m;
				best_diff = diff;
			}
		}
	}
	return best;
}

static io_connect_t
open_client(struct display *d)
{
	io_connect_t conn = IO_OBJECT_NULL;
	kern_return_t kr;

	if (!d->controllable) {
		fprintf(stderr, "displaymode: %s cannot change modes from here\n", d->driver);
		return IO_OBJECT_NULL;
	}
	kr = IOServiceOpen(d->service, mach_task_self(), MODE_CLIENT_TYPE, &conn);
	if (kr != KERN_SUCCESS) {
		fprintf(stderr, "displaymode: cannot open the display's mode client (0x%x)%s\n", kr,
		    geteuid() != 0 ? ", run it as root" : "");
		return IO_OBJECT_NULL;
	}
	return conn;
}

static int
switch_mode(struct display *d, uint32_t id)
{
	io_connect_t conn = open_client(d);
	uint64_t in = id;
	kern_return_t kr;

	if (conn == IO_OBJECT_NULL)
		return -1;
	kr = IOConnectCallScalarMethod(conn, kModeSet, &in, 1, NULL, NULL);
	IOServiceClose(conn);
	if (kr != KERN_SUCCESS) {
		fprintf(stderr, "displaymode: the driver refused mode %u (0x%x), the link or the monitor may not take it\n",
		    id, kr);
		return -1;
	}
	return 0;
}

static int
set_power(io_connect_t conn, uint64_t enabled)
{
	kern_return_t kr = IOConnectCallScalarMethod(conn, kModeSetPower, &enabled, 1, NULL, NULL);
	if (kr != KERN_SUCCESS)
		fprintf(stderr, "displaymode: panel power %s failed (0x%x)\n",
		    enabled == 2 ? "toggle" : enabled ? "on" : "off", kr);
	return kr != KERN_SUCCESS;
}

static int
cmd_power(struct display *d, const char *state)
{
	const int toggle = strcmp(state, "toggle") == 0;
	if (!toggle && strcmp(state, "off") != 0 && strcmp(state, "on") != 0)
		return 2;
	io_connect_t conn = open_client(d);
	if (conn == IO_OBJECT_NULL)
		return 1;
	int result = set_power(conn, toggle ? 2 : strcmp(state, "on") == 0);
	IOServiceClose(conn);
	return result;
}

static int
add_mode(struct display *d, const struct kmode *t, uint32_t *id)
{
	io_connect_t conn = open_client(d);
	uint64_t out = 0;
	uint32_t count = 1;
	kern_return_t kr;

	if (conn == IO_OBJECT_NULL)
		return -1;
	kr = IOConnectCallMethod(conn, kModeAdd, NULL, 0, t, sizeof(*t), &out, &count, NULL, NULL);
	IOServiceClose(conn);
	if (kr != KERN_SUCCESS) {
		fprintf(stderr, "displaymode: the driver refused the custom mode (0x%x)\n", kr);
		return -1;
	}
	*id = (uint32_t)out;
	return 0;
}

static int
set_edid(struct display *d, const void *data, size_t len)
{
	io_connect_t conn = open_client(d);
	kern_return_t kr;

	if (conn == IO_OBJECT_NULL)
		return -1;
	kr = IOConnectCallStructMethod(conn, kModeSetEDID, data, len, NULL, NULL);
	IOServiceClose(conn);
	if (kr != KERN_SUCCESS) {
		fprintf(stderr, "displaymode: the driver refused the EDID (0x%x)\n", kr);
		return -1;
	}
	return 0;
}

static CFMutableDictionaryRef
load_prefs(void)
{
	CFMutableDictionaryRef prefs = NULL;
	FILE *f = fopen(PREFS_PATH, "rb");

	if (f != NULL) {
		char *buf = NULL;
		long len;

		if (fseek(f, 0, SEEK_END) == 0 && (len = ftell(f)) > 0 && len < (1 << 20) &&
		    fseek(f, 0, SEEK_SET) == 0 && (buf = malloc((size_t)len)) != NULL &&
		    fread(buf, 1, (size_t)len, f) == (size_t)len) {
			CFDataRef data = CFDataCreate(NULL, (const UInt8 *)buf, len);
			CFPropertyListRef plist = CFPropertyListCreateWithData(NULL, data,
			    kCFPropertyListMutableContainersAndLeaves, NULL, NULL);
			CFRelease(data);
			if (plist != NULL && CFGetTypeID(plist) == CFDictionaryGetTypeID())
				prefs = (CFMutableDictionaryRef)plist;
			else if (plist != NULL)
				CFRelease(plist);
		}
		free(buf);
		fclose(f);
	}
	if (prefs == NULL)
		prefs = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
	return prefs;
}

static int
save_prefs(CFDictionaryRef prefs)
{
	CFDataRef data = CFPropertyListCreateData(NULL, prefs, kCFPropertyListXMLFormat_v1_0, 0, NULL);
	char tmp[] = PREFS_PATH ".XXXXXX";
	int fd, ret = -1;

	if (data == NULL)
		return -1;
	mkdir("/Library", 0755);
	mkdir("/Library/Preferences", 0755);
	fd = mkstemp(tmp);
	if (fd >= 0) {
		ssize_t len = CFDataGetLength(data);
		if (write(fd, CFDataGetBytePtr(data), (size_t)len) == len && fchmod(fd, 0644) == 0 && close(fd) == 0 &&
		    rename(tmp, PREFS_PATH) == 0)
			ret = 0;
		else
			unlink(tmp);
	}
	CFRelease(data);
	if (ret != 0)
		fprintf(stderr, "displaymode: cannot write %s: %s\n", PREFS_PATH, strerror(errno));
	return ret;
}

static CFMutableDictionaryRef
prefs_displays(CFMutableDictionaryRef prefs)
{
	CFMutableDictionaryRef all = (CFMutableDictionaryRef)CFDictionaryGetValue(prefs, CFSTR("Displays"));

	if (all == NULL || CFGetTypeID(all) != CFDictionaryGetTypeID()) {
		all = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		CFDictionarySetValue(prefs, CFSTR("Displays"), all);
		CFRelease(all);
	}
	return all;
}

// files the display's mode, with its timing when it is a custom one that has to be added again
static int
remember(struct display *d, const struct mode *m)
{
	CFMutableDictionaryRef prefs = load_prefs();
	CFMutableDictionaryRef all = prefs_displays(prefs);
	CFMutableDictionaryRef entry = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
	    &kCFTypeDictionaryValueCallBacks);
	CFStringRef key = CFStringCreateWithCString(NULL, d->key, kCFStringEncodingUTF8);
	int ret;

	dict_set_u32(entry, "Width", m->width);
	dict_set_u32(entry, "Height", m->height);
	dict_set_u32(entry, "RefreshMilliHz", m->refresh_mhz);
	if (m->has_timing && (m->timing.flags & KMODE_CUSTOM)) {
		CFMutableDictionaryRef t = CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks,
		    &kCFTypeDictionaryValueCallBacks);
		dict_set_u32(t, "PixelClockKHz", m->timing.clock_khz);
		dict_set_u32(t, "HSyncStart", m->timing.hsync_start);
		dict_set_u32(t, "HSyncEnd", m->timing.hsync_end);
		dict_set_u32(t, "HTotal", m->timing.htotal);
		dict_set_u32(t, "VSyncStart", m->timing.vsync_start);
		dict_set_u32(t, "VSyncEnd", m->timing.vsync_end);
		dict_set_u32(t, "VTotal", m->timing.vtotal);
		dict_set_u32(t, "Flags", m->timing.flags & (KMODE_PHSYNC | KMODE_PVSYNC));
		CFDictionarySetValue(entry, CFSTR("Timing"), t);
		CFRelease(t);
	}
	CFDictionarySetValue(all, key, entry);
	ret = save_prefs(prefs);
	CFRelease(key);
	CFRelease(entry);
	CFRelease(prefs);
	if (ret == 0)
		printf("saved for %s in %s\n", d->key, PREFS_PATH);
	return ret;
}

static int
cmd_set(struct display *d, const char *size, int save)
{
	uint32_t w, h;
	double hz;
	struct mode *m;

	if (parse_size(size, &w, &h, &hz) != 0) {
		fprintf(stderr, "displaymode: %s is not WIDTHxHEIGHT[@HZ]\n", size);
		return 2;
	}
	m = find_mode(d, w, h, hz);
	if (m == NULL) {
		fprintf(stderr, "displaymode: the display lists no %s, add a timing with displaymode add\n", size);
		return 1;
	}
	struct mode chosen = *m;
	char text[16];
	format_hz(chosen.refresh_mhz, text, sizeof(text));
	if (!chosen.current && switch_mode(d, chosen.id) != 0)
		return 1;
	printf("%ux%u @ %s Hz%s\n", chosen.width, chosen.height, text, chosen.current ? ", already in use" : "");
	return save ? (remember(d, &chosen) != 0) : 0;
}

static int
parse_blanking(const char *arg, enum cvt_blanking *b)
{
	if (strcmp(arg, "-r") == 0 || strcmp(arg, "--reduced") == 0)
		*b = CVT_RB;
	else if (strcmp(arg, "-2") == 0 || strcmp(arg, "--reduced-v2") == 0)
		*b = CVT_RB2;
	else
		return -1;
	return 0;
}

static void
cvt_to_kmode(const struct cvt_timing *t, struct kmode *k)
{
	memset(k, 0, sizeof(*k));
	k->width = t->width;
	k->height = t->height;
	k->refresh = (uint32_t)lround(t->refresh_hz);
	k->refresh_mhz = (uint32_t)lround(t->refresh_hz * 1000);
	k->clock_khz = t->clock_khz;
	k->hsync_start = t->hsync_start;
	k->hsync_end = t->hsync_end;
	k->htotal = t->htotal;
	k->vsync_start = t->vsync_start;
	k->vsync_end = t->vsync_end;
	k->vtotal = t->vtotal;
	k->flags = (t->hsync_positive ? KMODE_PHSYNC : 0) | (t->vsync_positive ? KMODE_PVSYNC : 0);
}

// width height hz [-r | -2], the CVT timing for it
static int
parse_cvt(int argc, char **argv, struct cvt_timing *t, enum cvt_blanking *b)
{
	char *end;
	unsigned long w, h;
	double hz;

	*b = CVT_STANDARD;
	if (argc < 3)
		return -1;
	w = strtoul(argv[0], &end, 10);
	if (*end != '\0')
		return -1;
	h = strtoul(argv[1], &end, 10);
	if (*end != '\0')
		return -1;
	hz = strtod(argv[2], &end);
	if (*end != '\0')
		return -1;
	for (int i = 3; i < argc; i++) {
		if (parse_blanking(argv[i], b) != 0)
			return -1;
	}
	if (cvt_compute((uint32_t)w, (uint32_t)h, hz, *b, t) != 0) {
		fprintf(stderr, "displaymode: no CVT timing for %lux%lu at %g Hz\n", w, h, hz);
		return -2;
	}
	return 0;
}

static int
cmd_cvt(int argc, char **argv)
{
	static const char *names[] = { "CVT", "CVT-RB", "CVT-RB2" };
	struct cvt_timing t;
	enum cvt_blanking b;
	int ret = parse_cvt(argc, argv, &t, &b);

	if (ret == -1) {
		fprintf(stderr, "usage: displaymode cvt WIDTH HEIGHT HZ [-r | -2]\n");
		return 2;
	}
	if (ret != 0)
		return 1;
	printf("# %ux%u %s: %.3f Hz, %.3f kHz line rate, %.3f MHz pixel clock\n", t.width, t.height, names[b],
	    t.refresh_hz, t.hfreq_khz, t.clock_khz / 1000.0);
	printf("Modeline \"%ux%u_%.2f%s\" %.3f %u %u %u %u %u %u %u %u %chsync %cvsync\n", t.width, t.height,
	    t.refresh_hz, b == CVT_STANDARD ? "" : b == CVT_RB ? "R" : "R2", t.clock_khz / 1000.0, t.width,
	    t.hsync_start, t.hsync_end, t.htotal, t.height, t.vsync_start, t.vsync_end, t.vtotal,
	    t.hsync_positive ? '+' : '-', t.vsync_positive ? '+' : '-');
	return 0;
}

static int
cmd_add(struct display *d, int argc, char **argv)
{
	struct cvt_timing t;
	enum cvt_blanking b;
	struct kmode k;
	uint32_t id;
	int set = 0, n = 0;
	char *args[8];

	for (int i = 0; i < argc && n < 8; i++) {
		if (strcmp(argv[i], "-s") == 0)
			set = 1;
		else
			args[n++] = argv[i];
	}
	int ret = parse_cvt(n, args, &t, &b);
	if (ret == -1) {
		fprintf(stderr, "usage: displaymode add DISPLAY WIDTH HEIGHT HZ [-r | -2] [-s]\n");
		return 2;
	}
	if (ret != 0)
		return 1;
	cvt_to_kmode(&t, &k);
	if (add_mode(d, &k, &id) != 0)
		return 1;
	printf("added %ux%u @ %.3f Hz as mode %u\n", k.width, k.height, t.refresh_hz, id);
	if (!set)
		return 0;
	if (switch_mode(d, id) != 0)
		return 1;
	struct mode m = { .id = id, .width = k.width, .height = k.height, .refresh_mhz = k.refresh_mhz,
	    .has_timing = 1, .timing = k };
	m.timing.flags |= KMODE_CUSTOM;
	return remember(d, &m) != 0;
}

// the override file for a display: by manufacturer and product, or the connector for a monitor
// without an EDID
static void
override_path(struct display *d, char *out, size_t len)
{
	if (d->edid_len >= 128) {
		char key[64];
		edid_key(d->edid, d->edid_len, key, sizeof(key));
		key[8] = '\0';	// MFG-pppp without the serial
		snprintf(out, len, "%s/%s.bin", OVERRIDES_DIR, key);
	} else {
		snprintf(out, len, "%s/%s.bin", OVERRIDES_DIR, d->connector[0] ? d->connector : "display");
	}
}

static long
read_file(const char *path, uint8_t *buf, size_t max)
{
	FILE *f = fopen(path, "rb");
	size_t n;

	if (f == NULL)
		return -1;
	n = fread(buf, 1, max, f);
	fclose(f);
	return (long)n;
}

static int
cmd_edid(struct display *d, const char *file)
{
	if (d->edid_len == 0) {
		fprintf(stderr, "displaymode: the display has no EDID\n");
		return 1;
	}
	if (file != NULL) {
		FILE *f = fopen(file, "wb");
		if (f == NULL || fwrite(d->edid, 1, d->edid_len, f) != d->edid_len || fclose(f) != 0) {
			fprintf(stderr, "displaymode: cannot write %s\n", file);
			return 1;
		}
		return 0;
	}
	for (size_t i = 0; i < d->edid_len; i++)
		printf("%02x%s", d->edid[i], (i % 16 == 15 || i + 1 == d->edid_len) ? "\n" : " ");
	char path[256];
	override_path(d, path, sizeof(path));
	printf("override file: %s\n", path);
	return 0;
}

// installs FILE as the display's override and applies it, or with -c removes it
static int
cmd_override(struct display *d, const char *file)
{
	static uint8_t buf[MAX_EDID];
	char path[256];

	override_path(d, path, sizeof(path));
	if (strcmp(file, "-c") == 0) {
		if (unlink(path) != 0 && errno != ENOENT)
			fprintf(stderr, "displaymode: cannot remove %s: %s\n", path, strerror(errno));
		return set_edid(d, NULL, 0) != 0;
	}
	long len = read_file(file, buf, sizeof(buf));
	if (len < 128 || len % 128 != 0) {
		fprintf(stderr, "displaymode: %s is not an EDID (128 bytes a block)\n", file);
		return 1;
	}
	if (set_edid(d, buf, (size_t)len) != 0)
		return 1;
	mkdir("/Library/Displays", 0755);
	mkdir(OVERRIDES_DIR, 0755);
	FILE *f = fopen(path, "wb");
	if (f == NULL || fwrite(buf, 1, (size_t)len, f) != (size_t)len || fclose(f) != 0) {
		fprintf(stderr, "displaymode: applied, but cannot keep it in %s\n", path);
		return 1;
	}
	printf("applied and kept in %s\n", path);
	return 0;
}

// files a listed mode under a display key without switching, for the Settings service, which switched
// already: KEY WIDTHxHEIGHT@MILLIHZ
static int
cmd_save(const char *key, const char *mode)
{
	unsigned w, h, mhz;
	char tail;

	if (strlen(key) == 0 || strlen(key) >= sizeof(displays[0].key) ||
	    strspn(key, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789:-_") != strlen(key) ||
	    sscanf(mode, "%ux%u@%u%c", &w, &h, &mhz, &tail) != 3 || w == 0 || h == 0 || w > 16384 || h > 16384 ||
	    mhz == 0 || mhz > 1000000) {
		fprintf(stderr, "usage: displaymode save KEY WIDTHxHEIGHT@MILLIHZ\n");
		return 2;
	}
	static struct display d;
	struct mode m = { .width = w, .height = h, .refresh_mhz = mhz };
	snprintf(d.key, sizeof(d.key), "%s", key);
	return remember(&d, &m) != 0;
}

static int
cmd_forget(const char *arg)
{
	CFMutableDictionaryRef prefs = load_prefs();
	CFMutableDictionaryRef all = prefs_displays(prefs);
	int ret;

	if (arg == NULL) {
		CFDictionaryRemoveAllValues(all);
	} else {
		struct display *d = display_arg(arg);
		if (d == NULL) {
			CFRelease(prefs);
			return 2;
		}
		CFStringRef key = CFStringCreateWithCString(NULL, d->key, kCFStringEncodingUTF8);
		CFDictionaryRemoveValue(all, key);
		CFRelease(key);
	}
	ret = save_prefs(prefs);
	CFRelease(prefs);
	return ret != 0;
}

// waits until every framebuffer has published its modes, a DRM kext comes up after the console
static void
wait_for_displays(int seconds)
{
	for (int i = 0; i < seconds * 4; i++) {
		int ready = 0;
		load_displays();
		for (int j = 0; j < ndisplays; j++)
			ready += displays[j].nmodes > 0;
		if (ndisplays > 0 && ready == ndisplays)
			return;
		usleep(250000);
	}
}

// at boot: EDID overrides first (they change the mode list), then the saved modes
static int
cmd_apply(void)
{
	static uint8_t buf[MAX_EDID];
	CFMutableDictionaryRef prefs, all;
	int changed = 0, failed = 0;

	wait_for_displays(30);
	for (int i = 0; i < ndisplays; i++) {
		struct display *d = &displays[i];
		char path[256];
		long len;

		if (!d->controllable)
			continue;
		override_path(d, path, sizeof(path));
		len = read_file(path, buf, sizeof(buf));
		if (len < 128 || (d->edid_len == (size_t)len && memcmp(d->edid, buf, (size_t)len) == 0))
			continue;
		printf("displaymode: display %d takes the EDID in %s\n", i, path);
		failed |= set_edid(d, buf, (size_t)len) != 0;
		changed = 1;
	}
	if (changed) {
		// the probe runs in the kernel, the framebuffers publish the new lists when it is done
		sleep(2);
		wait_for_displays(10);
	}

	prefs = load_prefs();
	all = prefs_displays(prefs);
	for (int i = 0; i < ndisplays; i++) {
		struct display *d = &displays[i];
		CFStringRef key = CFStringCreateWithCString(NULL, d->key, kCFStringEncodingUTF8);
		CFDictionaryRef entry = CFDictionaryGetValue(all, key);
		struct mode *m;

		CFRelease(key);
		if (entry == NULL || CFGetTypeID(entry) != CFDictionaryGetTypeID() || !d->controllable)
			continue;
		uint32_t w = dict_u32(entry, "Width"), h = dict_u32(entry, "Height");
		double hz = dict_u32(entry, "RefreshMilliHz") / 1000.0;
		CFDictionaryRef t = CFDictionaryGetValue(entry, CFSTR("Timing"));

		m = find_mode(d, w, h, hz);
		if (m == NULL && t != NULL && CFGetTypeID(t) == CFDictionaryGetTypeID()) {
			struct kmode k = {
				.width = w, .height = h, .refresh_mhz = dict_u32(entry, "RefreshMilliHz"),
				.clock_khz = dict_u32(t, "PixelClockKHz"),
				.hsync_start = dict_u32(t, "HSyncStart"), .hsync_end = dict_u32(t, "HSyncEnd"),
				.htotal = dict_u32(t, "HTotal"), .vsync_start = dict_u32(t, "VSyncStart"),
				.vsync_end = dict_u32(t, "VSyncEnd"), .vtotal = dict_u32(t, "VTotal"),
				.flags = dict_u32(t, "Flags"),
			};
			uint32_t id;
			k.refresh = (k.refresh_mhz + 500) / 1000;
			if (add_mode(d, &k, &id) == 0) {
				read_modes(d);
				m = find_mode(d, w, h, hz);
			}
		}
		if (m == NULL) {
			printf("displaymode: display %d (%s) no longer lists its saved %ux%u, left as it is\n", i, d->key, w, h);
			continue;
		}
		if (m->current)
			continue;
		char text[16];
		format_hz(m->refresh_mhz, text, sizeof(text));
		printf("displaymode: display %d to %ux%u @ %s Hz\n", i, m->width, m->height, text);
		failed |= switch_mode(d, m->id) != 0;
	}
	CFRelease(prefs);
	return failed;
}

static void
usage(void)
{
	fprintf(stderr,
	    "usage: displaymode [list] [-v]                 displays and their modes, * marks the one in use\n"
	    "       displaymode set DISPLAY WxH[@HZ] [-n]   switch, the highest refresh without @HZ, and keep it\n"
	    "                                               across reboots (-n only switches)\n"
	    "       displaymode power DISPLAY on|off|toggle\n"
	    "                                               set panel power, toggle turns it off for two seconds (root)\n"
	    "       displaymode cvt W H HZ [-r | -2]        a CVT timing, -r reduced blanking, -2 reduced blanking v2\n"
	    "       displaymode add DISPLAY W H HZ [-r | -2] [-s]\n"
	    "                                               add that CVT timing as a mode, -s switches to it and keeps it\n"
	    "       displaymode edid DISPLAY [FILE]         the EDID as hex, or written to FILE\n"
	    "       displaymode override DISPLAY FILE | -c  use FILE as the display's EDID from now on, -c goes back\n"
	    "       displaymode forget [DISPLAY]            drop the saved mode, of every display without DISPLAY\n"
	    "       displaymode apply                       put the saved modes and EDID overrides back, run at boot\n"
	    "       displaymode save KEY WxH@MILLIHZ        keep a mode for the display filed under KEY, without switching\n"
	    "boot-arg pdfb_maxrefresh=0 lights displays at their preferred mode instead of its highest refresh\n");
}

int
main(int argc, char **argv)
{
	const char *cmd = argc > 1 ? argv[1] : "list";
	struct display *d;

	if (strcmp(cmd, "cvt") == 0)
		return cmd_cvt(argc - 2, argv + 2);
	if (strcmp(cmd, "-h") == 0 || strcmp(cmd, "help") == 0 || strcmp(cmd, "--help") == 0) {
		usage();
		return 0;
	}
	if (strcmp(cmd, "apply") == 0)
		return cmd_apply();
	if (strcmp(cmd, "save") == 0 && argc == 4)
		return cmd_save(argv[2], argv[3]);
	if (load_displays() != 0) {
		fprintf(stderr, "displaymode: cannot read the IORegistry\n");
		return 1;
	}
	if (strcmp(cmd, "list") == 0 || strcmp(cmd, "-v") == 0)
		return cmd_list(strcmp(cmd, "-v") == 0 || (argc > 2 && strcmp(argv[2], "-v") == 0));
	if (strcmp(cmd, "forget") == 0)
		return cmd_forget(argc > 2 ? argv[2] : NULL);
	if (argc < 3 || (d = display_arg(argv[2])) == NULL) {
		usage();
		return 2;
	}
	if (strcmp(cmd, "set") == 0 && argc >= 4)
		return cmd_set(d, argv[3], !(argc > 4 && strcmp(argv[4], "-n") == 0));
	if (strcmp(cmd, "power") == 0 && argc == 4)
		return cmd_power(d, argv[3]);
	if (strcmp(cmd, "add") == 0)
		return cmd_add(d, argc - 3, argv + 3);
	if (strcmp(cmd, "edid") == 0)
		return cmd_edid(d, argc > 3 ? argv[3] : NULL);
	if (strcmp(cmd, "override") == 0 && argc >= 4)
		return cmd_override(d, argv[3]);
	usage();
	return 2;
}
