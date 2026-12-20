// pd_symbolication.c - a symbolicator for another task: images from dyld's image list, symbols from their in-memory symtabs
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
//
// libproc asks for the images a task has loaded, the functions in them, and to hear when the task
// reaches main, loads a library or exits. dyld on PD does not message a monitor, so main is caught
// by parking the entry point in a branch-to-self until the task gets there, and loads and exit are
// polled from dyld's image list and the process table.

#include <Block.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <libproc.h>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach-o/dyld_images.h>
#include <mach-o/loader.h>
#include <mach-o/nlist.h>
#include <sys/proc.h>
#include <sys/proc_info.h>

#include <CoreSymbolication/CoreSymbolication.h>

extern char *__cxa_demangle(const char *mangled, char *buf, size_t *len, int *status);
extern int proc_pidinfo(int pid, int flavor, uint64_t arg, void *buffer, int buffersize);

const CSArchitecture kCSArchitectureArm = { CPU_TYPE_ARM, CPU_SUBTYPE_ARM_ALL };
const CSArchitecture kCSArchitectureArm64 = { CPU_TYPE_ARM64, CPU_SUBTYPE_ARM64_ALL };
const CSArchitecture kCSArchitectureArm64_32 = { CPU_TYPE_ARM64_32, CPU_SUBTYPE_ARM64_32_V8 };

enum { SYM_FUNC = 1, SYM_UNNAMED = 2, SYM_OBJC = 4, SYM_DEMANGLED = 8 };

typedef struct {
	uint64_t addr;
	uint64_t size;
	const char *raw;	// nlist name as stored, NULL when only a function start names it
	const char *name;	// leading underscore dropped, C++ demangled
	uint32_t flags;
} pd_sym_t;

typedef struct {
	uint64_t lo, hi;
	bool code;
} pd_sect_t;

struct pd_sc;

typedef struct {
	struct pd_sc *sc;
	char *path;
	const char *name;
	uint64_t base, slide, lo, hi;
	CSArchitecture arch;
	uint32_t filetype;
	bool gone;
	uintptr_t udata;
	uint8_t *cmds;
	uint32_t ncmds, sizeofcmds;
	bool loaded;
	pd_sym_t *syms;
	size_t nsyms;
	char *strtab;
	char **reexports;
	int nreexports;
} pd_owner_t;

typedef struct pd_sc {
	task_t task;
	pid_t pid;
	CSArchitecture arch;
	uint32_t flags;
	CSNotificationBlock notify;
	pthread_mutex_t lock;
	pd_owner_t **owners;
	size_t nowners;
	mach_vm_address_t aii;
	uint64_t stamp;
	uint32_t count;
	pthread_t thread;
	bool thread_started;
	volatile bool quit;
} pd_sc_t;

#define SC(r) ((pd_sc_t *)(r).obj)
#define OWNER(r) ((pd_owner_t *)(r).obj)

static CSTypeRef mkref(void *o, uintptr_t i) { return (CSTypeRef){ o, i }; }

static bool rread(task_t task, uint64_t addr, void *buf, size_t n)
{
	mach_vm_size_t got = 0;
	return mach_vm_read_overwrite(task, addr, n, (mach_vm_address_t)buf, &got) == KERN_SUCCESS && got == n;
}

static char *rstr(task_t task, uint64_t addr)
{
	char buf[1024];
	size_t n = 0;
	if (addr == 0)
		return NULL;
	while (n < sizeof(buf) - 1) {
		// read in small steps so a string near the end of a mapping still reads
		size_t step = 64 - ((addr + n) & 63);
		if (n + step > sizeof(buf) - 1)
			step = sizeof(buf) - 1 - n;
		if (!rread(task, addr + n, buf + n, step))
			break;
		void *z = memchr(buf + n, 0, step);
		if (z)
			return strdup(buf);
		n += step;
	}
	buf[n] = 0;
	return n ? strdup(buf) : NULL;
}

static CSArchitecture host_arch(void)
{
#if defined(__arm64__)
	return kCSArchitectureArm64;
#else
	return (CSArchitecture){ CPU_TYPE_X86_64, CPU_SUBTYPE_X86_64_ALL };
#endif
}

bool CSIsNull(CSTypeRef r) { return r.obj == NULL; }

bool CSArchitectureIs64Bit(CSArchitecture a) { return (a.cpu_type & CPU_ARCH_ABI64) != 0; }

bool CSArchitectureMatchesArchitecture(CSArchitecture a, CSArchitecture b)
{
	return a.cpu_type == b.cpu_type;
}

const char *CSDemangleSymbolName(const char *mangled)
{
	int st = 0;
	if (mangled == NULL)
		return NULL;
	if (mangled[0] == '_' && mangled[1] == '_' && mangled[2] == 'Z')
		mangled++;
	return __cxa_demangle(mangled, NULL, NULL, &st);
}

// owners

static pd_owner_t *owner_create(pd_sc_t *sc, uint64_t base, const char *path)
{
	struct mach_header_64 mh;
	if (!rread(sc->task, base, &mh, sizeof(mh)) || mh.magic != MH_MAGIC_64)
		return NULL;
	pd_owner_t *o = calloc(1, sizeof(*o));
	o->sc = sc;
	o->base = base;
	o->filetype = mh.filetype;
	o->arch = (CSArchitecture){ mh.cputype, mh.cpusubtype };
	o->ncmds = mh.ncmds;
	o->sizeofcmds = mh.sizeofcmds;
	o->cmds = malloc(mh.sizeofcmds);
	if (!rread(sc->task, base + sizeof(mh), o->cmds, mh.sizeofcmds)) {
		free(o->cmds);
		free(o);
		return NULL;
	}
	o->path = strdup(path ? path : "???");
	const char *slash = strrchr(o->path, '/');
	o->name = slash ? slash + 1 : o->path;
	o->lo = UINT64_MAX;

	// slide from __TEXT, extent from every mapped segment but __PAGEZERO
	uint8_t *p = o->cmds;
	for (uint32_t i = 0; i < o->ncmds && p + sizeof(struct load_command) <= o->cmds + o->sizeofcmds; i++) {
		struct load_command *lc = (struct load_command *)p;
		if (lc->cmd == LC_SEGMENT_64) {
			struct segment_command_64 *seg = (struct segment_command_64 *)p;
			if (strcmp(seg->segname, SEG_TEXT) == 0)
				o->slide = base - seg->vmaddr;
		} else if (lc->cmd == LC_REEXPORT_DYLIB) {
			struct dylib_command *dc = (struct dylib_command *)p;
			o->reexports = realloc(o->reexports, sizeof(char *) * (o->nreexports + 1));
			o->reexports[o->nreexports++] = strdup((char *)p + dc->dylib.name.offset);
		}
		p += lc->cmdsize;
	}
	p = o->cmds;
	for (uint32_t i = 0; i < o->ncmds && p + sizeof(struct load_command) <= o->cmds + o->sizeofcmds; i++) {
		struct load_command *lc = (struct load_command *)p;
		if (lc->cmd == LC_SEGMENT_64) {
			struct segment_command_64 *seg = (struct segment_command_64 *)p;
			if (seg->initprot != 0 && seg->vmsize != 0) {
				if (seg->vmaddr + o->slide < o->lo)
					o->lo = seg->vmaddr + o->slide;
				if (seg->vmaddr + o->slide + seg->vmsize > o->hi)
					o->hi = seg->vmaddr + o->slide + seg->vmsize;
			}
		}
		p += lc->cmdsize;
	}
	if (o->lo == UINT64_MAX)
		o->lo = o->hi = base;
	return o;
}

static int sym_cmp(const void *a, const void *b)
{
	const pd_sym_t *x = a, *y = b;
	if (x->addr != y->addr)
		return x->addr < y->addr ? -1 : 1;
	// named before unnamed, so the dedup keeps the name
	return (x->raw == NULL) - (y->raw == NULL);
}

static void owner_load_symbols(pd_owner_t *o)
{
	if (o->loaded)
		return;
	o->loaded = true;

	pd_sect_t sects[256];
	int nsects = 0;
	struct symtab_command *st = NULL;
	struct linkedit_data_command *fs = NULL;
	uint64_t le_base = 0, text_vmaddr = 0;
	bool have_le = false;

	uint8_t *p = o->cmds;
	for (uint32_t i = 0; i < o->ncmds; i++) {
		struct load_command *lc = (struct load_command *)p;
		if (lc->cmd == LC_SEGMENT_64) {
			struct segment_command_64 *seg = (struct segment_command_64 *)p;
			struct section_64 *s = (struct section_64 *)(seg + 1);
			if (strcmp(seg->segname, SEG_LINKEDIT) == 0) {
				le_base = seg->vmaddr + o->slide - seg->fileoff;
				have_le = true;
			}
			if (strcmp(seg->segname, SEG_TEXT) == 0)
				text_vmaddr = seg->vmaddr + o->slide;
			for (uint32_t j = 0; j < seg->nsects && nsects < 256; j++, nsects++) {
				uint32_t type = s[j].flags & SECTION_TYPE;
				sects[nsects].lo = s[j].addr + o->slide;
				sects[nsects].hi = s[j].addr + o->slide + s[j].size;
				sects[nsects].code = (s[j].flags & (S_ATTR_PURE_INSTRUCTIONS | S_ATTR_SOME_INSTRUCTIONS)) &&
				    type != S_SYMBOL_STUBS;
			}
		} else if (lc->cmd == LC_SYMTAB) {
			st = (struct symtab_command *)p;
		} else if (lc->cmd == LC_FUNCTION_STARTS) {
			fs = (struct linkedit_data_command *)p;
		}
		p += lc->cmdsize;
	}
	if (!have_le)
		return;

	task_t task = o->sc->task;
	size_t cap = 0, n = 0;
	pd_sym_t *syms = NULL;

	if (st && st->nsyms && st->strsize) {
		struct nlist_64 *nl = malloc(sizeof(*nl) * st->nsyms);
		o->strtab = malloc(st->strsize + 1);
		if (rread(task, le_base + st->symoff, nl, sizeof(*nl) * st->nsyms) &&
		    rread(task, le_base + st->stroff, o->strtab, st->strsize)) {
			o->strtab[st->strsize] = 0;
			for (uint32_t i = 0; i < st->nsyms; i++) {
				if ((nl[i].n_type & N_STAB) || (nl[i].n_type & N_TYPE) != N_SECT)
					continue;
				if (nl[i].n_sect == NO_SECT || nl[i].n_sect > nsects || !sects[nl[i].n_sect - 1].code)
					continue;
				if (nl[i].n_un.n_strx == 0 || nl[i].n_un.n_strx >= st->strsize)
					continue;
				// _mh_execute_header and the like sit in __TEXT ahead of any code
				pd_sect_t *sec = &sects[nl[i].n_sect - 1];
				if (nl[i].n_value + o->slide < sec->lo || nl[i].n_value + o->slide >= sec->hi)
					continue;
				if (n == cap)
					syms = realloc(syms, sizeof(*syms) * (cap = cap ? cap * 2 : 256));
				syms[n].addr = nl[i].n_value + o->slide;
				syms[n].raw = o->strtab + nl[i].n_un.n_strx;
				syms[n].flags = SYM_FUNC;
				n++;
			}
		} else {
			free(o->strtab);
			o->strtab = NULL;
		}
		free(nl);
	}

	// stripped functions still have a start, they show as unnamed
	if (fs && fs->datasize) {
		uint8_t *d = malloc(fs->datasize);
		if (rread(task, le_base + fs->dataoff, d, fs->datasize)) {
			uint64_t addr = text_vmaddr;
			for (uint32_t k = 0; k < fs->datasize && d[k];) {
				uint64_t delta = 0;
				int shift = 0;
				do {
					delta |= (uint64_t)(d[k] & 0x7f) << shift;
					shift += 7;
				} while (d[k++] & 0x80 && k < fs->datasize);
				addr += delta;
				if (n == cap)
					syms = realloc(syms, sizeof(*syms) * (cap = cap ? cap * 2 : 256));
				syms[n].addr = addr;
				syms[n].raw = NULL;
				syms[n].flags = SYM_FUNC | SYM_UNNAMED;
				n++;
			}
		}
		free(d);
	}

	qsort(syms, n, sizeof(*syms), sym_cmp);
	size_t m = 0;
	for (size_t i = 0; i < n; i++) {
		if (m && syms[m - 1].addr == syms[i].addr) {
			// prefer an exported looking name over ltmp and local labels
			if (syms[i].raw && syms[m - 1].raw && syms[m - 1].raw[0] != '_' && syms[i].raw[0] == '_')
				syms[m - 1] = syms[i];
			continue;
		}
		syms[m++] = syms[i];
	}
	n = m;

	for (size_t i = 0; i < n; i++) {
		uint64_t end = 0;
		for (int s = 0; s < nsects; s++)
			if (syms[i].addr >= sects[s].lo && syms[i].addr < sects[s].hi)
				end = sects[s].hi;
		if (i + 1 < n && (end == 0 || syms[i + 1].addr < end))
			end = syms[i + 1].addr;
		syms[i].size = end > syms[i].addr ? end - syms[i].addr : 0;

		const char *r = syms[i].raw;
		if (r == NULL) {
			syms[i].name = NULL;
		} else if (r[0] == '_' && r[1] == '_' && r[2] == 'Z') {
			const char *dm = CSDemangleSymbolName(r);
			syms[i].name = dm ? dm : r + 1;
			if (dm)
				syms[i].flags |= SYM_DEMANGLED;
		} else {
			syms[i].name = r[0] == '_' ? r + 1 : r;
			if ((r[0] == '-' || r[0] == '+') && r[1] == '[')
				syms[i].flags |= SYM_OBJC;
		}
	}
	o->syms = syms;
	o->nsyms = n;
}

static void owner_free(pd_owner_t *o)
{
	for (size_t i = 0; i < o->nsyms; i++)
		if (o->syms[i].flags & SYM_DEMANGLED)
			free((void *)o->syms[i].name);
	for (int i = 0; i < o->nreexports; i++)
		free(o->reexports[i]);
	free(o->reexports);
	free(o->syms);
	free(o->strtab);
	free(o->cmds);
	free(o->path);
	free(o);
}

static void sc_add(pd_sc_t *sc, pd_owner_t *o)
{
	sc->owners = realloc(sc->owners, sizeof(*sc->owners) * (sc->nowners + 1));
	sc->owners[sc->nowners++] = o;
}

static pd_owner_t *sc_find_base(pd_sc_t *sc, uint64_t base)
{
	for (size_t i = 0; i < sc->nowners; i++)
		if (!sc->owners[i]->gone && sc->owners[i]->base == base)
			return sc->owners[i];
	return NULL;
}

// image list, true when it changed
static bool sc_refresh(pd_sc_t *sc)
{
	struct dyld_all_image_infos aii;
	if (sc->aii == 0) {
		struct task_dyld_info di;
		mach_msg_type_number_t cnt = TASK_DYLD_INFO_COUNT;
		if (task_info(sc->task, TASK_DYLD_INFO, (task_info_t)&di, &cnt) != KERN_SUCCESS || di.all_image_info_addr == 0)
			return false;
		sc->aii = di.all_image_info_addr;
	}
	memset(&aii, 0, sizeof(aii));
	if (!rread(sc->task, sc->aii, &aii, sizeof(aii)))
		return false;
	// dyld clears the array pointer while it edits the list
	if (aii.infoArray == NULL || aii.infoArrayCount == 0)
		return false;
	uint64_t stamp = aii.version >= 13 ? aii.infoArrayChangeTimestamp : 0;
	if (sc->nowners && stamp == sc->stamp && aii.infoArrayCount == sc->count)
		return false;

	uint32_t cnt = aii.infoArrayCount;
	struct dyld_image_info *infos = malloc(sizeof(*infos) * cnt);
	if (!rread(sc->task, (uint64_t)aii.infoArray, infos, sizeof(*infos) * cnt)) {
		free(infos);
		return false;
	}
	sc->stamp = stamp;
	sc->count = cnt;

	bool *seen = calloc(sc->nowners + cnt + 1, sizeof(bool));
	size_t before = sc->nowners;
	for (uint32_t i = 0; i < cnt; i++) {
		uint64_t base = (uint64_t)infos[i].imageLoadAddress;
		pd_owner_t *o = sc_find_base(sc, base);
		if (o == NULL) {
			char *path = rstr(sc->task, (uint64_t)infos[i].imageFilePath);
			o = owner_create(sc, base, path);
			free(path);
			if (o == NULL)
				continue;
			sc_add(sc, o);
			seen = realloc(seen, sizeof(bool) * (sc->nowners + cnt + 1));
		}
		for (size_t k = 0; k < sc->nowners; k++)
			if (sc->owners[k] == o)
				seen[k] = true;
	}
	uint64_t dyld_base = (uint64_t)aii.dyldImageLoadAddress;
	if (dyld_base) {
		pd_owner_t *o = sc_find_base(sc, dyld_base);
		if (o == NULL) {
			char *path = aii.version >= 15 ? rstr(sc->task, (uint64_t)aii.dyldPath) : NULL;
			o = owner_create(sc, dyld_base, path ? path : "/usr/lib/dyld");
			free(path);
			if (o)
				sc_add(sc, o);
		}
		for (size_t k = 0; k < sc->nowners; k++)
			if (sc->owners[k] == o)
				seen[k] = true;
	}
	for (size_t k = 0; k < before; k++)
		if (!seen[k])
			sc->owners[k]->gone = true;
	free(seen);
	free(infos);
	for (size_t k = 0; k < sc->nowners; k++)
		if (sc->owners[k]->filetype == MH_EXECUTE)
			sc->arch = sc->owners[k]->arch;
	return true;
}

static void lock(pd_sc_t *sc) { pthread_mutex_lock(&sc->lock); }
static void unlock(pd_sc_t *sc) { pthread_mutex_unlock(&sc->lock); }

// symbolicator

CSSymbolicatorRef CSSymbolicatorCreateWithTaskFlagsAndNotification(task_t task, uint32_t flags, CSNotificationBlock notify)
{
	pid_t pid = 0;
	if (pid_for_task(task, &pid) != KERN_SUCCESS)
		return kCSNull;
	pd_sc_t *sc = calloc(1, sizeof(*sc));
	pthread_mutexattr_t a;
	pthread_mutexattr_init(&a);
	pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
	pthread_mutex_init(&sc->lock, &a);
	pthread_mutexattr_destroy(&a);
	sc->task = task;
	sc->pid = pid;
	sc->flags = flags;
	sc->arch = host_arch();
	sc->notify = notify ? Block_copy(notify) : NULL;
	lock(sc);
	sc_refresh(sc);
	unlock(sc);
	return mkref(sc, 0);
}

pid_t CSSymbolicatorGetPid(CSSymbolicatorRef s) { return SC(s) ? SC(s)->pid : -1; }
task_t CSSymbolicatorGetTask(CSSymbolicatorRef s) { return SC(s) ? SC(s)->task : MACH_PORT_NULL; }
CSArchitecture CSSymbolicatorGetArchitecture(CSSymbolicatorRef s) { return SC(s) ? SC(s)->arch : host_arch(); }

// read every symtab now, while the task is there to read, so stacks print after it exits
static void sc_sync(pd_sc_t *sc)
{
	lock(sc);
	sc_refresh(sc);
	for (size_t i = 0; i < sc->nowners; i++)
		if (!sc->owners[i]->gone)
			owner_load_symbols(sc->owners[i]);
	unlock(sc);
}

typedef bool (^owner_pred_t)(pd_owner_t *o);

static long foreach_owner(pd_sc_t *sc, owner_pred_t pred, CSSymbolOwnerIterator it)
{
	long n = 0;
	if (sc == NULL)
		return 0;
	lock(sc);
	sc_refresh(sc);
	for (size_t i = 0; i < sc->nowners; i++) {
		pd_owner_t *o = sc->owners[i];
		if (o->gone || (pred && !pred(o)))
			continue;
		n++;
		if (it)
			it(mkref(o, 0));
	}
	unlock(sc);
	return n;
}

long CSSymbolicatorForeachSymbolOwnerAtTime(CSSymbolicatorRef s, uint64_t t, CSSymbolOwnerIterator it)
{
	return foreach_owner(SC(s), NULL, it);
}

long CSSymbolicatorForeachSymbolOwnerWithFlagsAtTime(CSSymbolicatorRef s, uint32_t flags, uint64_t t, CSSymbolOwnerIterator it)
{
	return foreach_owner(SC(s), ^bool(pd_owner_t *o) {
		return !(flags & kCSSymbolOwnerIsAOut) || o->filetype == MH_EXECUTE;
	}, it);
}

long CSSymbolicatorForeachSymbolOwnerWithPathAtTime(CSSymbolicatorRef s, const char *path, uint64_t t, CSSymbolOwnerIterator it)
{
	return foreach_owner(SC(s), ^bool(pd_owner_t *o) { return strcmp(o->path, path) == 0; }, it);
}

long CSSymbolicatorForeachSymbolOwnerWithNameAtTime(CSSymbolicatorRef s, const char *name, uint64_t t, CSSymbolOwnerIterator it)
{
	return foreach_owner(SC(s), ^bool(pd_owner_t *o) { return strcmp(o->name, name) == 0; }, it);
}

CSSymbolOwnerRef CSSymbolicatorGetAOutSymbolOwner(CSSymbolicatorRef s)
{
	__block CSSymbolOwnerRef r = kCSNull;
	CSSymbolicatorForeachSymbolOwnerWithFlagsAtTime(s, kCSSymbolOwnerIsAOut, kCSNow, ^(CSSymbolOwnerRef o) {
		if (CSIsNull(r))
			r = o;
	});
	return r;
}

static long owner_foreach_named(pd_owner_t *o, const char *name, bool mangled, CSSymbolIterator it, int depth);

static pd_owner_t *sc_find_path(pd_sc_t *sc, const char *path)
{
	for (size_t i = 0; i < sc->nowners; i++)
		if (!sc->owners[i]->gone && strcmp(sc->owners[i]->path, path) == 0)
			return sc->owners[i];
	return NULL;
}

static long owner_foreach_named(pd_owner_t *o, const char *name, bool mangled, CSSymbolIterator it, int depth)
{
	long n = 0;
	lock(o->sc);
	owner_load_symbols(o);
	for (size_t i = 0; i < o->nsyms; i++) {
		pd_sym_t *s = &o->syms[i];
		if (s->raw == NULL)
			continue;
		const char *cand = mangled ? s->raw : s->name;
		// a mangled request may name the symbol with or without its leading underscore
		if (strcmp(cand, name) == 0 || (mangled && s->raw[0] == '_' && strcmp(s->raw + 1, name) == 0)) {
			n++;
			if (it)
				it(mkref(o, i + 1));
		}
	}
	// an umbrella like libSystem.B.dylib answers for what it re-exports
	if (n == 0 && depth < 4) {
		for (int r = 0; r < o->nreexports; r++) {
			pd_owner_t *sub = sc_find_path(o->sc, o->reexports[r]);
			if (sub)
				n += owner_foreach_named(sub, name, mangled, it, depth + 1);
		}
	}
	unlock(o->sc);
	return n;
}

static long sc_foreach_named(pd_sc_t *sc, const char *name, bool mangled, CSSymbolIterator it)
{
	long n = 0;
	if (sc == NULL)
		return 0;
	lock(sc);
	sc_refresh(sc);
	for (size_t i = 0; i < sc->nowners; i++)
		if (!sc->owners[i]->gone)
			n += owner_foreach_named(sc->owners[i], name, mangled, it, 4);
	unlock(sc);
	return n;
}

long CSSymbolicatorForeachSymbolWithNameAtTime(CSSymbolicatorRef s, const char *name, uint64_t t, CSSymbolIterator it)
{
	return sc_foreach_named(SC(s), name, false, it);
}

long CSSymbolicatorForeachSymbolWithMangledNameAtTime(CSSymbolicatorRef s, const char *name, uint64_t t, CSSymbolIterator it)
{
	return sc_foreach_named(SC(s), name, true, it);
}

static pd_owner_t *sc_owner_at(pd_sc_t *sc, uint64_t addr)
{
	for (size_t i = 0; i < sc->nowners; i++) {
		pd_owner_t *o = sc->owners[i];
		if (!o->gone && addr >= o->lo && addr < o->hi)
			return o;
	}
	return NULL;
}

CSSymbolOwnerRef CSSymbolicatorGetSymbolOwnerWithAddressAtTime(CSSymbolicatorRef s, mach_vm_address_t addr, uint64_t t)
{
	pd_sc_t *sc = SC(s);
	if (sc == NULL)
		return kCSNull;
	lock(sc);
	pd_owner_t *o = sc_owner_at(sc, addr);
	if (o == NULL && sc_refresh(sc))
		o = sc_owner_at(sc, addr);
	unlock(sc);
	return o ? mkref(o, 0) : kCSNull;
}

CSSymbolRef CSSymbolicatorGetSymbolWithAddressAtTime(CSSymbolicatorRef s, mach_vm_address_t addr, uint64_t t)
{
	CSSymbolOwnerRef o = CSSymbolicatorGetSymbolOwnerWithAddressAtTime(s, addr, t);
	return CSIsNull(o) ? kCSNull : CSSymbolOwnerGetSymbolWithAddress(o, addr);
}

// owners

const char *CSSymbolOwnerGetName(CSSymbolOwnerRef o) { return OWNER(o) ? OWNER(o)->name : NULL; }
const char *CSSymbolOwnerGetPath(CSSymbolOwnerRef o) { return OWNER(o) ? OWNER(o)->path : NULL; }
mach_vm_address_t CSSymbolOwnerGetBaseAddress(CSSymbolOwnerRef o) { return OWNER(o) ? OWNER(o)->base : 0; }
CSArchitecture CSSymbolOwnerGetArchitecture(CSSymbolOwnerRef o) { return OWNER(o) ? OWNER(o)->arch : host_arch(); }
uintptr_t CSSymbolOwnerGetTransientUserData(CSSymbolOwnerRef o) { return OWNER(o) ? OWNER(o)->udata : 0; }
void CSSymbolOwnerSetTransientUserData(CSSymbolOwnerRef o, uintptr_t v) { if (OWNER(o)) OWNER(o)->udata = v; }

long CSSymbolOwnerForeachSymbol(CSSymbolOwnerRef r, CSSymbolIterator it)
{
	pd_owner_t *o = OWNER(r);
	if (o == NULL)
		return 0;
	lock(o->sc);
	owner_load_symbols(o);
	size_t n = o->nsyms;
	for (size_t i = 0; i < n && it; i++)
		it(mkref(o, i + 1));
	unlock(o->sc);
	return (long)n;
}

long CSSymbolOwnerForeachSymbolWithName(CSSymbolOwnerRef r, const char *name, CSSymbolIterator it)
{
	return OWNER(r) ? owner_foreach_named(OWNER(r), name, false, it, 0) : 0;
}

long CSSymbolOwnerForeachSymbolWithMangledName(CSSymbolOwnerRef r, const char *name, CSSymbolIterator it)
{
	return OWNER(r) ? owner_foreach_named(OWNER(r), name, true, it, 0) : 0;
}

CSSymbolRef CSSymbolOwnerGetSymbolWithAddress(CSSymbolOwnerRef r, mach_vm_address_t addr)
{
	pd_owner_t *o = OWNER(r);
	if (o == NULL)
		return kCSNull;
	lock(o->sc);
	owner_load_symbols(o);
	size_t lo = 0, hi = o->nsyms;
	while (lo < hi) {
		size_t mid = (lo + hi) / 2;
		if (o->syms[mid].addr <= addr)
			lo = mid + 1;
		else
			hi = mid;
	}
	CSSymbolRef res = kCSNull;
	if (lo > 0) {
		pd_sym_t *s = &o->syms[lo - 1];
		if (addr < s->addr + s->size)
			res = mkref(o, lo);
	}
	unlock(o->sc);
	return res;
}

// symbols

static pd_sym_t *SYM(CSSymbolRef r)
{
	pd_owner_t *o = OWNER(r);
	return (o && r.idx && r.idx <= o->nsyms) ? &o->syms[r.idx - 1] : NULL;
}

const char *CSSymbolGetName(CSSymbolRef r) { pd_sym_t *s = SYM(r); return s ? s->name : NULL; }
const char *CSSymbolGetMangledName(CSSymbolRef r) { pd_sym_t *s = SYM(r); return s ? s->raw : NULL; }
CSSymbolOwnerRef CSSymbolGetSymbolOwner(CSSymbolRef r) { return SYM(r) ? mkref(r.obj, 0) : kCSNull; }
bool CSSymbolIsFunction(CSSymbolRef r) { pd_sym_t *s = SYM(r); return s && (s->flags & SYM_FUNC); }
bool CSSymbolIsDyldStub(CSSymbolRef r) { return false; }
bool CSSymbolIsUnnamed(CSSymbolRef r) { pd_sym_t *s = SYM(r); return !s || s->name == NULL; }
bool CSSymbolIsObjcMethod(CSSymbolRef r) { pd_sym_t *s = SYM(r); return s && (s->flags & SYM_OBJC); }
bool CSSymbolIsThumb(CSSymbolRef r) { return false; }
bool CSSymbolIsArm(CSSymbolRef r) { return false; }

CSRange CSSymbolGetRange(CSSymbolRef r)
{
	pd_sym_t *s = SYM(r);
	return s ? (CSRange){ s->addr, s->size } : (CSRange){ 0, 0 };
}

// task watching

static void sc_notify(pd_sc_t *sc, uint32_t type, CSSymbolOwnerRef owner)
{
	if (sc->notify == NULL)
		return;
	CSNotificationData d;
	memset(&d, 0, sizeof(d));
	d.symbolicator = mkref(sc, 0);
	d.u.dyldLoad.symbolOwner = owner;
	sc->notify(type, d);
}

static bool task_gone(pd_sc_t *sc)
{
	struct proc_bsdinfo bi;
	int r = proc_pidinfo(sc->pid, PROC_PIDTBSDINFO, 0, &bi, sizeof(bi));
	return r <= 0 || bi.pbi_status == SZOMB;
}

static void nap(pd_sc_t *sc, useconds_t us)
{
	if (!sc->quit)
		usleep(us);
}

// the main executable, before dyld has listed anything, found by walking the task's mappings
static uint64_t find_main_header(pd_sc_t *sc)
{
	mach_vm_address_t addr = 0;
	for (;;) {
		mach_vm_size_t size = 0;
		vm_region_basic_info_data_64_t info;
		mach_msg_type_number_t cnt = VM_REGION_BASIC_INFO_COUNT_64;
		mach_port_t obj = MACH_PORT_NULL;
		if (mach_vm_region(sc->task, &addr, &size, VM_REGION_BASIC_INFO_64, (vm_region_info_t)&info, &cnt, &obj) != KERN_SUCCESS)
			return 0;
		if (info.protection & VM_PROT_READ) {
			struct mach_header_64 mh;
			if (rread(sc->task, addr, &mh, sizeof(mh)) && mh.magic == MH_MAGIC_64 && mh.filetype == MH_EXECUTE)
				return addr;
		}
		addr += size;
	}
}

static uint64_t entry_point(pd_sc_t *sc, uint64_t base)
{
	pd_owner_t *o = owner_create(sc, base, "a.out");
	uint64_t entry = 0;
	if (o == NULL)
		return 0;
	uint8_t *p = o->cmds;
	for (uint32_t i = 0; i < o->ncmds; i++) {
		struct load_command *lc = (struct load_command *)p;
		if (lc->cmd == LC_MAIN)
			entry = base + ((struct entry_point_command *)p)->entryoff;
		p += lc->cmdsize;
	}
	owner_free(o);
	return entry;
}

#if defined(__arm64__)
static const uint8_t park_insn[4] = { 0x00, 0x00, 0x00, 0x14 };	// b .
#else
static const uint8_t park_insn[2] = { 0xeb, 0xfe };		// jmp .
#endif

static bool poke(task_t task, uint64_t addr, const void *bytes, size_t n)
{
	mach_vm_address_t page = addr & ~(mach_vm_address_t)(vm_page_size - 1);
	mach_vm_size_t len = ((addr + n + vm_page_size - 1) & ~(mach_vm_address_t)(vm_page_size - 1)) - page;
	if (mach_vm_protect(task, page, len, FALSE, VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY) != KERN_SUCCESS)
		return false;
	kern_return_t kr = mach_vm_write(task, addr, (vm_offset_t)bytes, (mach_msg_type_number_t)n);
	mach_vm_protect(task, page, len, FALSE, VM_PROT_READ | VM_PROT_EXECUTE);
	return kr == KERN_SUCCESS;
}

static bool thread_at(task_t task, uint64_t pc)
{
	thread_act_array_t threads;
	mach_msg_type_number_t n = 0;
	bool hit = false;
	if (task_threads(task, &threads, &n) != KERN_SUCCESS)
		return false;
	for (mach_msg_type_number_t i = 0; i < n; i++) {
#if defined(__arm64__)
		arm_thread_state64_t ts;
		mach_msg_type_number_t c = ARM_THREAD_STATE64_COUNT;
		if (!hit && thread_get_state(threads[i], ARM_THREAD_STATE64, (thread_state_t)&ts, &c) == KERN_SUCCESS &&
		    arm_thread_state64_get_pc(ts) == pc)
			hit = true;
#else
		x86_thread_state64_t ts;
		mach_msg_type_number_t c = x86_THREAD_STATE64_COUNT;
		if (!hit && thread_get_state(threads[i], x86_THREAD_STATE64, (thread_state_t)&ts, &c) == KERN_SUCCESS &&
		    ts.__rip == pc)
			hit = true;
#endif
		mach_port_deallocate(mach_task_self(), threads[i]);
	}
	vm_deallocate(mach_task_self(), (vm_address_t)threads, n * sizeof(thread_act_t));
	return hit;
}

// park the entry point, let the task run to it, then hand it over stopped
static void wait_for_main(pd_sc_t *sc)
{
	uint64_t base = find_main_header(sc);
	uint64_t entry = base ? entry_point(sc, base) : 0;
	uint8_t saved[sizeof(park_insn)];
	if (entry == 0 || !rread(sc->task, entry, saved, sizeof(saved)) || !poke(sc->task, entry, park_insn, sizeof(park_insn))) {
		sc_notify(sc, kCSNotificationTaskMain, kCSNull);
		return;
	}
	while (!sc->quit && !task_gone(sc)) {
		if (thread_at(sc->task, entry)) {
			task_suspend(sc->task);
			poke(sc->task, entry, saved, sizeof(saved));
			sc_sync(sc);
			sc_notify(sc, kCSNotificationTaskMain, kCSNull);
			task_resume(sc->task);
			return;
		}
		nap(sc, 1000);
	}
	if (sc->quit && !task_gone(sc))
		poke(sc->task, entry, saved, sizeof(saved));
}

static void *watch_thread(void *arg)
{
	pd_sc_t *sc = arg;
	bool premain;

	lock(sc);
	premain = !sc_refresh(sc) && sc->nowners == 0;
	unlock(sc);
	if (premain)
		wait_for_main(sc);
	else
		sc_sync(sc);

	while (!sc->quit) {
		if (task_gone(sc)) {
			sc_notify(sc, kCSNotificationTaskExit, kCSNull);
			break;
		}
		lock(sc);
		bool changed = sc_refresh(sc);
		unlock(sc);
		if (changed) {
			// stop the task so probes land in the new library before it runs much
			task_suspend(sc->task);
			sc_sync(sc);
			sc_notify(sc, kCSNotificationDyldLoad, kCSNull);
			task_resume(sc->task);
		}
		nap(sc, 20000);
	}
	return NULL;
}

void CSSymbolicatorSubscribeToTaskMainNotification(CSSymbolicatorRef s)
{
	pd_sc_t *sc = SC(s);
	if (sc == NULL || sc->notify == NULL || !(sc->flags & kCSSymbolicatorTrackDyldActivity) || sc->thread_started)
		return;
	if (pthread_create(&sc->thread, NULL, watch_thread, sc) == 0)
		sc->thread_started = true;
}

void CSRelease(CSTypeRef r)
{
	pd_sc_t *sc = SC(r);
	// libproc only releases symbolicators, owners and symbols live as long as theirs
	if (sc == NULL)
		return;
	sc->quit = true;
	if (sc->thread_started)
		pthread_join(sc->thread, NULL);
	for (size_t i = 0; i < sc->nowners; i++)
		owner_free(sc->owners[i]);
	free(sc->owners);
	if (sc->notify)
		Block_release(sc->notify);
	mach_port_deallocate(mach_task_self(), sc->task);
	pthread_mutex_destroy(&sc->lock);
	free(sc);
}
