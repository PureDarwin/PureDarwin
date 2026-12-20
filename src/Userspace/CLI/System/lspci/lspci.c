/*
 * SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 The PureDarwin Project
 *
 * lspci - list PCI devices from the IORegistry in the layout Linux users know:
 *   bus:dev.fn class: vendor device (rev nn)
 * -n numbers only, -nn names and numbers, -v BARs, IRQ and driver, -k driver only,
 * -s [bus:]dev[.fn] select, -d [vendor]:[device] select.
 * Names come from /usr/share/misc/pci.ids when it is present.
 */
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PCI_IDS "/usr/share/misc/pci.ids"

struct dev {
	unsigned bus, slot, fn;
	unsigned vendor, device, rev, class_code, svendor, sdevice;
	char driver[128];
	char bars[6][64];
	int nbars;
};

static int opt_n, opt_v, opt_k;
static char *ids;
static size_t ids_len;

static void
load_ids(void)
{
	FILE *f = fopen(PCI_IDS, "r");
	if (f == NULL)
		return;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n > 0 && (ids = malloc((size_t)n + 1)) != NULL) {
		ids_len = fread(ids, 1, (size_t)n, f);
		ids[ids_len] = 0;
	}
	fclose(f);
}

/* copy one line's name text (after the hex id and spaces) */
static void
copy_name(const char *p, char *out, size_t outlen)
{
	while (*p == ' ' || *p == '\t')
		p++;
	size_t i = 0;
	while (p[i] && p[i] != '\n' && i + 1 < outlen) {
		out[i] = p[i];
		i++;
	}
	out[i] = 0;
}

static unsigned
hexn(const char *p, int n)
{
	unsigned v = 0;
	for (int i = 0; i < n; i++) {
		char c = p[i];
		v <<= 4;
		if (c >= '0' && c <= '9') v |= (unsigned)(c - '0');
		else if (c >= 'a' && c <= 'f') v |= (unsigned)(c - 'a' + 10);
		else if (c >= 'A' && c <= 'F') v |= (unsigned)(c - 'A' + 10);
		else return 0xffffffffu;
	}
	return v;
}

/* find vendor and device names. Vendor lines start at column 0, devices with one tab */
static void
lookup_ids(unsigned vendor, unsigned device, char *vname, size_t vl, char *dname, size_t dl)
{
	vname[0] = dname[0] = 0;
	if (ids == NULL)
		return;
	const char *p = ids, *end = ids + ids_len;
	int in_vendor = 0;
	while (p < end) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		if (nl == NULL)
			nl = end;
		if (*p == 'C' && p[1] == ' ')
			break; /* class section starts, no more vendors */
		if (*p != '#' && p + 4 < nl) {
			if (*p != '\t') {
				if (in_vendor)
					break;
				if (hexn(p, 4) == vendor) {
					in_vendor = 1;
					copy_name(p + 4, vname, vl);
				}
			} else if (in_vendor && p[1] != '\t' && p + 5 < nl && hexn(p + 1, 4) == device) {
				copy_name(p + 5, dname, dl);
				return;
			}
		}
		p = nl + 1;
	}
}

/* class names from pci.ids, with a built-in fallback for the base classes */
static void
lookup_class(unsigned cls, char *out, size_t ol)
{
	static const char *base[] = { "Unclassified device", "Mass storage controller", "Network controller",
		"Display controller", "Multimedia controller", "Memory controller", "Bridge",
		"Communication controller", "Generic system peripheral", "Input device controller",
		"Docking station", "Processor", "Serial bus controller", "Wireless controller",
		"Intelligent controller", "Satellite communications controller", "Encryption controller",
		"Signal processing controller", "Processing accelerators", "Non-Essential Instrumentation" };
	unsigned b = (cls >> 16) & 0xff, s = (cls >> 8) & 0xff;
	out[0] = 0;
	if (ids != NULL) {
		const char *p = strstr(ids, "\nC ");
		int in_class = 0;
		while (p != NULL && *p) {
			p++;
			const char *nl = strchr(p, '\n');
			if (nl == NULL)
				break;
			if (p[0] == 'C' && p[1] == ' ') {
				if (in_class)
					break;
				if (hexn(p + 2, 2) == b) {
					in_class = 1;
					copy_name(p + 4, out, ol);
				}
			} else if (in_class && p[0] == '\t' && p[1] != '\t' && hexn(p + 1, 2) == s) {
				copy_name(p + 3, out, ol);
				return;
			}
			p = nl;
		}
		if (out[0])
			return;
	}
	if (b < sizeof(base) / sizeof(base[0]))
		snprintf(out, ol, "%s", base[b]);
	else
		snprintf(out, ol, "Class %02x%02x", b, s);
}

static unsigned
prop_u32(io_registry_entry_t e, const char *key)
{
	CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingASCII);
	CFTypeRef v = IORegistryEntryCreateCFProperty(e, k, NULL, 0);
	CFRelease(k);
	unsigned r = 0;
	if (v != NULL && CFGetTypeID(v) == CFDataGetTypeID()) {
		const UInt8 *b = CFDataGetBytePtr(v);
		CFIndex n = CFDataGetLength(v);
		for (CFIndex i = 0; i < n && i < 4; i++)
			r |= (unsigned)b[i] << (8 * i);
	} else if (v != NULL && CFGetTypeID(v) == CFNumberGetTypeID()) {
		CFNumberGetValue(v, kCFNumberIntType, &r);
	}
	if (v != NULL)
		CFRelease(v);
	return r;
}

static void
fill_location(io_registry_entry_t e, struct dev *d)
{
	/* "pcidebug" is "bus:dev:fn", the first "reg" word is (bus << 16) | (dev << 11) | (fn << 8) */
	CFTypeRef v = IORegistryEntryCreateCFProperty(e, CFSTR("pcidebug"), NULL, 0);
	if (v != NULL && CFGetTypeID(v) == CFStringGetTypeID()) {
		char s[64];
		if (CFStringGetCString(v, s, sizeof(s), kCFStringEncodingASCII) &&
		    sscanf(s, "%u:%u:%u", &d->bus, &d->slot, &d->fn) == 3) {
			CFRelease(v);
			return;
		}
	}
	if (v != NULL)
		CFRelease(v);
	unsigned reg = prop_u32(e, "reg");
	d->bus = (reg >> 16) & 0xff;
	d->slot = (reg >> 11) & 0x1f;
	d->fn = (reg >> 8) & 0x7;
}

static void
fill_bars(io_registry_entry_t e, struct dev *d)
{
	/* "assigned-addresses": 5 words each, phys.hi, phys.mid, phys.lo, size.hi, size.lo */
	CFTypeRef v = IORegistryEntryCreateCFProperty(e, CFSTR("assigned-addresses"), NULL, 0);
	if (v == NULL || CFGetTypeID(v) != CFDataGetTypeID()) {
		if (v != NULL)
			CFRelease(v);
		return;
	}
	const UInt32 *w = (const UInt32 *)CFDataGetBytePtr(v);
	CFIndex n = CFDataGetLength(v) / 20;
	for (CFIndex i = 0; i < n && d->nbars < 6; i++, w += 5) {
		unsigned hi = w[0], space = (hi >> 24) & 3, reg = hi & 0xff;
		unsigned long long addr = ((unsigned long long)w[1] << 32) | w[2];
		unsigned long long size = ((unsigned long long)w[3] << 32) | w[4];
		const char *unit = "";
		unsigned long long sz = size;
		if (sz >= (1ULL << 30) && !(sz & ((1ULL << 30) - 1))) { sz >>= 30; unit = "G"; }
		else if (sz >= (1ULL << 20) && !(sz & ((1ULL << 20) - 1))) { sz >>= 20; unit = "M"; }
		else if (sz >= 1024 && !(sz & 1023)) { sz >>= 10; unit = "K"; }
		if (reg == 0x30)
			snprintf(d->bars[d->nbars++], 64, "Expansion ROM at %llx [size=%llu%s]", addr, sz, unit);
		else if (space == 1)
			snprintf(d->bars[d->nbars++], 64, "I/O ports at %llx [size=%llu%s]", addr, sz, unit);
		else
			snprintf(d->bars[d->nbars++], 64, "Memory at %llx (%s-bit%s) [size=%llu%s]", addr,
			    space == 3 ? "64" : "32", (hi & 0x40000000) ? ", prefetchable" : ", non-prefetchable",
			    sz, unit);
	}
	CFRelease(v);
}

static void
fill_driver(io_registry_entry_t e, struct dev *d)
{
	io_iterator_t it;
	d->driver[0] = 0;
	if (IORegistryEntryGetChildIterator(e, kIOServicePlane, &it) != KERN_SUCCESS)
		return;
	io_registry_entry_t c;
	while ((c = IOIteratorNext(it)) != 0) {
		if (d->driver[0] == 0) {
			CFTypeRef b = IORegistryEntryCreateCFProperty(c, CFSTR("CFBundleIdentifier"), NULL, 0);
			if (b != NULL && CFGetTypeID(b) == CFStringGetTypeID())
				CFStringGetCString(b, d->driver, sizeof(d->driver), kCFStringEncodingUTF8);
			if (b != NULL)
				CFRelease(b);
			if (d->driver[0] == 0) {
				io_name_t cls;
				if (IOObjectGetClass(c, cls) == KERN_SUCCESS)
					snprintf(d->driver, sizeof(d->driver), "%s", cls);
			}
		}
		IOObjectRelease(c);
	}
	IOObjectRelease(it);
}

static int
cmp_dev(const void *a, const void *b)
{
	const struct dev *x = a, *y = b;
	unsigned kx = (x->bus << 8) | (x->slot << 3) | x->fn, ky = (y->bus << 8) | (y->slot << 3) | y->fn;
	return kx < ky ? -1 : kx > ky;
}

static void
usage(void)
{
	fprintf(stderr, "usage: lspci [-n | -nn] [-v] [-k] [-s [bus:]dev[.fn]] [-d [vendor]:[device]]\n");
	exit(2);
}

int
main(int argc, char **argv)
{
	int sel_bus = -1, sel_slot = -1, sel_fn = -1, sel_v = -1, sel_d = -1, c;
	while ((c = getopt(argc, argv, "nvks:d:h")) != -1) {
		switch (c) {
		case 'n': opt_n++; break;
		case 'v': opt_v++; break;
		case 'k': opt_k++; break;
		case 's': {
			char *s = optarg, *colon = strchr(s, ':'), *dot;
			if (colon != NULL) {
				if (colon != s) sel_bus = (int)strtoul(s, NULL, 16);
				s = colon + 1;
			}
			dot = strchr(s, '.');
			if (*s && s != dot) sel_slot = (int)strtoul(s, NULL, 16);
			if (dot != NULL && dot[1]) sel_fn = (int)strtoul(dot + 1, NULL, 16);
			break;
		}
		case 'd': {
			char *colon = strchr(optarg, ':');
			if (colon == NULL) usage();
			if (colon != optarg) sel_v = (int)strtoul(optarg, NULL, 16);
			if (colon[1]) sel_d = (int)strtoul(colon + 1, NULL, 16);
			break;
		}
		default: usage();
		}
	}
	if (opt_n != 1)
		load_ids();

	io_iterator_t it;
	if (IOServiceGetMatchingServices(kIOMainPortDefault, IOServiceMatching("IOPCIDevice"), &it) != KERN_SUCCESS) {
		fprintf(stderr, "lspci: cannot read the IORegistry\n");
		return 1;
	}
	struct dev *devs = NULL;
	size_t n = 0, cap = 0;
	io_registry_entry_t e;
	while ((e = IOIteratorNext(it)) != 0) {
		if (n == cap) {
			cap = cap ? cap * 2 : 64;
			devs = realloc(devs, cap * sizeof(*devs));
			if (devs == NULL) return 1;
		}
		struct dev *d = &devs[n];
		memset(d, 0, sizeof(*d));
		fill_location(e, d);
		d->vendor = prop_u32(e, "vendor-id") & 0xffff;
		d->device = prop_u32(e, "device-id") & 0xffff;
		d->rev = prop_u32(e, "revision-id") & 0xff;
		d->class_code = prop_u32(e, "class-code") & 0xffffff;
		d->svendor = prop_u32(e, "subsystem-vendor-id") & 0xffff;
		d->sdevice = prop_u32(e, "subsystem-id") & 0xffff;
		if (opt_v || opt_k)
			fill_driver(e, d);
		if (opt_v)
			fill_bars(e, d);
		IOObjectRelease(e);
		if ((sel_bus >= 0 && (unsigned)sel_bus != d->bus) || (sel_slot >= 0 && (unsigned)sel_slot != d->slot) ||
		    (sel_fn >= 0 && (unsigned)sel_fn != d->fn) || (sel_v >= 0 && (unsigned)sel_v != d->vendor) ||
		    (sel_d >= 0 && (unsigned)sel_d != d->device))
			continue;
		n++;
	}
	IOObjectRelease(it);
	qsort(devs, n, sizeof(*devs), cmp_dev);

	for (size_t i = 0; i < n; i++) {
		struct dev *d = &devs[i];
		char cname[128], vname[128], dname[160];
		lookup_class(d->class_code, cname, sizeof(cname));
		lookup_ids(d->vendor, d->device, vname, sizeof(vname), dname, sizeof(dname));
		printf("%02x:%02x.%x ", d->bus, d->slot, d->fn);
		if (opt_n == 1) {
			printf("%04x: %04x:%04x", d->class_code >> 8, d->vendor, d->device);
		} else {
			printf("%s", cname);
			if (opt_n >= 2) printf(" [%04x]", d->class_code >> 8);
			/* the Linux forms: "Vendor Device", "Vendor Device dddd" or "Device vvvv:dddd" */
			if (!vname[0])
				printf(": Device %04x:%04x", d->vendor, d->device);
			else if (!dname[0])
				printf(": %s Device %04x", vname, d->device);
			else
				printf(": %s %s", vname, dname);
			if (opt_n >= 2) printf(" [%04x:%04x]", d->vendor, d->device);
		}
		if (d->rev) printf(" (rev %02x)", d->rev);
		if ((d->class_code & 0xff) && opt_v) printf(" (prog-if %02x)", d->class_code & 0xff);
		putchar('\n');
		if (opt_v || opt_k) {
			if (d->svendor && (opt_v || opt_k)) {
				char sv[128], sd[160];
				lookup_ids(d->svendor, 0x10000, sv, sizeof(sv), sd, sizeof(sd));
				if (sv[0])
					printf("\tSubsystem: %s Device [%04x:%04x]\n", sv, d->svendor, d->sdevice);
				else
					printf("\tSubsystem: Device [%04x:%04x]\n", d->svendor, d->sdevice);
			}
			for (int b = 0; b < d->nbars; b++)
				printf("\t%s\n", d->bars[b]);
			if (d->driver[0])
				printf("\tKernel driver in use: %s\n", d->driver);
			if (opt_v)
				putchar('\n');
		}
	}
	free(devs);
	return 0;
}
