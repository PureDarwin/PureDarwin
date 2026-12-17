// pd_libdyld4_extras.c - names PureDarwin's libSystem has always exported from libdyld that dyld-1335's libdyld does not define
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>
#include <mach-o/loader.h>
#include <mach-o/getsect.h>
#include <mach-o/dyld.h>

#define PD_PACK_VERSION(maj, min, pat) (((maj) << 16) | (((min) & 0xff) << 8) | ((pat) & 0xff))

// the running OS as dyld packs versions, from kern.osproductversion
static uint32_t
pd_os_version(void)
{
	static uint32_t cached;
	char buf[64];
	size_t len = sizeof(buf);
	unsigned int maj = 26, min = 5, pat = 0;

	if (cached != 0)
		return cached;
	if (sysctlbyname("kern.osproductversion", buf, &len, NULL, 0) == 0 && len > 1 && buf[0] != '\0') {
		unsigned int a = 0, b = 0, c = 0;
		int n = sscanf(buf, "%u.%u.%u", &a, &b, &c);
		if (n >= 2) {
			maj = a;
			min = b;
			pat = n >= 3 ? c : 0;
		}
	}
	cached = PD_PACK_VERSION(maj, min, pat);
	return cached;
}

typedef struct {
	uint32_t platform;
	uint32_t version;
} pd_build_version_t;

// compiler-rt's @available asks this, only the macOS entry of a set means anything here
bool
_availability_version_check(uint32_t count, pd_build_version_t versions[])
{
	uint32_t os = pd_os_version();

	if (versions == NULL)
		return false;
	for (uint32_t i = 0; i < count; i++) {
		if (versions[i].platform == PLATFORM_MACOS)
			return versions[i].version <= os;
	}
	return false;
}

struct os_system_version_s {
	unsigned int major;
	unsigned int minor;
	unsigned int patch;
};

int
os_system_version_get_current_version(struct os_system_version_s *v)
{
	uint32_t os = pd_os_version();

	if (v == NULL)
		return -1;
	v->major = os >> 16;
	v->minor = (os >> 8) & 0xff;
	v->patch = os & 0xff;
	return 0;
}

// a segment of the main executable by name
const struct segment_command_64 *
getsegbyname(const char *segname)
{
	const struct mach_header_64 *mh = (const struct mach_header_64 *)_dyld_get_image_header(0);
	const struct load_command *lc;

	if (mh == NULL || segname == NULL)
		return NULL;
	lc = (const struct load_command *)(mh + 1);
	for (uint32_t i = 0; i < mh->ncmds; i++) {
		if (lc->cmd == LC_SEGMENT_64) {
			const struct segment_command_64 *sg = (const struct segment_command_64 *)lc;
			if (strncmp(sg->segname, segname, sizeof(sg->segname)) == 0)
				return sg;
		}
		lc = (const struct load_command *)((const char *)lc + lc->cmdsize);
	}
	return NULL;
}

// dyld2's lookup by name, which old binaries and Wine's preloader still call.
// dyld4 keeps only a table for pre-LC_MAIN programs, this answers the common names.
#include <dlfcn.h>
#include <string.h>

// private, declared in mach-o/dyld_priv.h, Wine's preloader looks it up by name
extern intptr_t _dyld_get_image_slide(const struct mach_header *mh);

int
_dyld_func_lookup(const char *name, void **address)
{
	static const struct {
		const char *name;
		void *fn;
	} table[] = {
		{ "__dyld_dlopen", (void *)&dlopen },
		{ "__dyld_dlsym", (void *)&dlsym },
		{ "__dyld_dladdr", (void *)&dladdr },
		{ "__dyld_dlclose", (void *)&dlclose },
		{ "__dyld_dlerror", (void *)&dlerror },
		{ "__dyld_image_count", (void *)&_dyld_image_count },
		{ "__dyld_get_image_header", (void *)&_dyld_get_image_header },
		{ "__dyld_get_image_name", (void *)&_dyld_get_image_name },
		{ "__dyld_get_image_vmaddr_slide", (void *)&_dyld_get_image_vmaddr_slide },
		{ "__dyld_register_func_for_add_image", (void *)&_dyld_register_func_for_add_image },
		{ "__dyld_register_func_for_remove_image", (void *)&_dyld_register_func_for_remove_image },
		{ "__dyld_NSGetExecutablePath", (void *)&_NSGetExecutablePath },
		{ "__dyld_get_image_slide", (void *)&_dyld_get_image_slide },
	};

	for (size_t i = 0; i < sizeof(table) / sizeof(table[0]); i++) {
		if (strcmp(name, table[i].name) == 0) {
			*address = table[i].fn;
			return 1;
		}
	}
	*address = NULL;
	return 0;
}
