// CRImages.c - loaded images of a corpse, their sections and symbols
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "crashreporterd.h"

#include <mach/mach_vm.h>
#include <stdlib.h>
#include <string.h>

#define MH_MAGIC_64 0xfeedfacf
#define LC_SEGMENT_64 0x19
#define LC_SYMTAB 0x2
#define LC_UUID 0x1b
#define LC_DYLD_INFO 0x22
#define LC_DYLD_INFO_ONLY 0x80000022
#define LC_DYLD_EXPORTS_TRIE 0x80000033
#define N_STAB 0xe0
#define N_TYPE 0x0e
#define N_SECT 0x0e

int
cr_read(task_t t, uint64_t addr, void *buf, size_t n)
{
	mach_vm_size_t got = 0;

	if (mach_vm_read_overwrite(t, addr, n, (mach_vm_address_t)(uintptr_t)buf, &got) != KERN_SUCCESS)
		return -1;

	return got == n ? 0 : -1;
}

int
cr_read_string(task_t t, uint64_t addr, char *buf, size_t n)
{
	size_t off = 0;

	buf[0] = 0;
	if (!addr || n < 2)
		return -1;

	// page by page, so a string near the end of a mapping still reads
	while (off < n - 1) {
		size_t chunk = 4096 - ((addr + off) & 4095);

		if (chunk > n - 1 - off)
			chunk = n - 1 - off;
		if (cr_read(t, addr + off, buf + off, chunk) != 0)
			break;

		buf[off + chunk] = 0;
		if (memchr(buf + off, 0, chunk))
			return 0;

		off += chunk;
	}

	buf[off] = 0;
	return off ? 0 : -1;
}

uint64_t
cr_read_ptr(task_t t, uint64_t addr, int *ok)
{
	uint64_t v = 0;

	*ok = cr_read(t, addr, &v, 8) == 0;
	return v;
}

struct seg {
	char name[16];
	uint64_t vmaddr, vmsize, fileoff;
};

static void
image_parse(struct cr_task *ct, struct cr_image *im)
{
	uint32_t hdr[8];
	uint8_t *cmds;
	uint32_t ncmds, size, off = 0;
	uint64_t text_vm = 0, link_vm = 0, link_off = 0;
	uint32_t symoff = 0, nsyms = 0, stroff = 0, strsize = 0, expoff = 0, expsize = 0;

	if (cr_read(ct->task, im->base, hdr, sizeof(hdr)) != 0 || hdr[0] != MH_MAGIC_64)
		return;

	ncmds = hdr[4], size = hdr[5];
	if (size > 1 << 20)
		return;

	cmds = malloc(size);
	if (!cmds || cr_read(ct->task, im->base + 32, cmds, size) != 0) {
		free(cmds);
		return;
	}

	// slide first, the section addresses depend on it
	for (uint32_t i = 0; i < ncmds && off + 8 <= size; i++) {
		uint32_t cmd = *(uint32_t *)(cmds + off), len = *(uint32_t *)(cmds + off + 4);

		if (len < 8 || off + len > size)
			break;
		if (cmd == LC_SEGMENT_64 && !strncmp((char *)cmds + off + 8, "__TEXT", 16)) {
			text_vm = *(uint64_t *)(cmds + off + 24);
			im->end = *(uint64_t *)(cmds + off + 32);
		}

		off += len;
	}

	im->slide = im->base - text_vm;
	im->end += im->base;

	off = 0;
	for (uint32_t i = 0; i < ncmds && off + 8 <= size; i++) {
		uint8_t *c = cmds + off;
		uint32_t cmd = *(uint32_t *)c, len = *(uint32_t *)(c + 4);

		if (len < 8 || off + len > size)
			break;

		if (cmd == LC_SEGMENT_64) {
			uint32_t nsect = *(uint32_t *)(c + 64);

			if (!strncmp((char *)c + 8, "__LINKEDIT", 16)) {
				link_vm = *(uint64_t *)(c + 24);
				link_off = *(uint64_t *)(c + 40);
			}

			for (uint32_t s = 0; s < nsect && 72 + (s + 1) * 80 <= len; s++) {
				uint8_t *sec = c + 72 + s * 80;
				uint64_t addr = *(uint64_t *)(sec + 32) + im->slide, ssz = *(uint64_t *)(sec + 40);

				if (!strncmp((char *)sec, "__unwind_info", 16)) {
					im->unwind_info = addr, im->unwind_size = ssz;
				} else if (!strncmp((char *)sec, "__eh_frame", 16)) {
					im->eh_frame = addr, im->eh_size = ssz;
				} else if (!strncmp((char *)sec, "__crash_info", 16)) {
					im->crash_info = addr, im->crash_size = ssz;
				}
			}
		} else if (cmd == LC_SYMTAB) {
			symoff = *(uint32_t *)(c + 8), nsyms = *(uint32_t *)(c + 12);
			stroff = *(uint32_t *)(c + 16), strsize = *(uint32_t *)(c + 20);
		} else if (cmd == LC_UUID && len >= 24) {
			memcpy(im->uuid, c + 8, 16);
			im->has_uuid = 1;
		} else if (cmd == LC_DYLD_INFO || cmd == LC_DYLD_INFO_ONLY) {
			expoff = *(uint32_t *)(c + 40), expsize = *(uint32_t *)(c + 44);
		} else if (cmd == LC_DYLD_EXPORTS_TRIE) {
			expoff = *(uint32_t *)(c + 8), expsize = *(uint32_t *)(c + 12);
		}

		off += len;
	}

	free(cmds);

	// file offsets in __LINKEDIT to runtime addresses
	if (link_vm) {
		uint64_t lbase = link_vm + im->slide;

		if (nsyms && symoff >= link_off) {
			im->symtab = lbase + symoff - link_off, im->nsyms = nsyms;
			im->strtab = lbase + stroff - link_off, im->strsize = strsize;
		}
		if (expsize && expoff >= link_off)
			im->exports = lbase + expoff - link_off, im->exports_size = expsize;
	}
}

static void
image_add(struct cr_task *ct, uint64_t base, const char *path)
{
	struct cr_image *im;

	for (size_t i = 0; i < ct->nimages; i++) {
		if (ct->images[i].base == base)
			return;
	}

	ct->images = realloc(ct->images, (ct->nimages + 1) * sizeof(*im));
	im = &ct->images[ct->nimages++];
	memset(im, 0, sizeof(*im));
	im->base = base;
	strlcpy(im->path, path, sizeof(im->path));
	image_parse(ct, im);
	if (im->end <= im->base)
		im->end = im->base + 4096;
}

static int
image_cmp(const void *a, const void *b)
{
	const struct cr_image *x = a, *y = b;

	return x->base < y->base ? -1 : x->base > y->base;
}

void
cr_images_load(struct cr_task *ct)
{
	struct task_dyld_info di;
	mach_msg_type_number_t cnt = TASK_DYLD_INFO_COUNT;
	uint32_t head[2];
	uint64_t array, dyld_base;
	char path[1024];
	int ok;

	if (task_info(ct->task, TASK_DYLD_INFO, (task_info_t)&di, &cnt) != KERN_SUCCESS || !di.all_image_info_addr)
		return;

	// dyld_all_image_infos: version, count, infoArray, then dyldImageLoadAddress at 32
	if (cr_read(ct->task, di.all_image_info_addr, head, 8) != 0)
		return;

	array = cr_read_ptr(ct->task, di.all_image_info_addr + 8, &ok);
	if (ok && array && head[1] < 8192) {
		for (uint32_t i = 0; i < head[1]; i++) {
			uint64_t ent[3];

			if (cr_read(ct->task, array + i * 24, ent, sizeof(ent)) != 0)
				break;
			if (cr_read_string(ct->task, ent[1], path, sizeof(path)) != 0)
				strlcpy(path, "???", sizeof(path));

			image_add(ct, ent[0], path);
		}
	}

	dyld_base = cr_read_ptr(ct->task, di.all_image_info_addr + 32, &ok);
	if (ok && dyld_base)
		image_add(ct, dyld_base, "/usr/lib/dyld");

	qsort(ct->images, ct->nimages, sizeof(*ct->images), image_cmp);
}

void
cr_images_free(struct cr_task *ct)
{
	for (size_t i = 0; i < ct->nimages; i++) {
		free(ct->images[i].syms);
		free(ct->images[i].strbuf);
	}

	free(ct->images);
	ct->images = NULL;
	ct->nimages = 0;
}

int
cr_image_for_pc(struct cr_task *ct, uint64_t pc)
{
	for (size_t i = 0; i < ct->nimages; i++) {
		if (pc >= ct->images[i].base && pc < ct->images[i].end)
			return (int)i;
	}

	return -1;
}

static uint64_t
uleb(const uint8_t **p, const uint8_t *end)
{
	uint64_t v = 0;
	int shift = 0;

	while (*p < end) {
		uint8_t b = *(*p)++;

		if (shift < 64)
			v |= (uint64_t)(b & 0x7f) << shift;

		shift += 7;
		if (!(b & 0x80))
			break;
	}

	return v;
}

struct symvec {
	struct cr_sym *v;
	size_t n, cap;
	char *names;
	size_t nlen, ncap;
};

static void
symvec_add(struct symvec *sv, uint64_t addr, const char *name, size_t len)
{
	if (sv->n == sv->cap) {
		sv->cap = sv->cap ? sv->cap * 2 : 256;
		sv->v = realloc(sv->v, sv->cap * sizeof(*sv->v));
	}
	if (sv->nlen + len + 1 > sv->ncap) {
		while (sv->nlen + len + 1 > sv->ncap)
			sv->ncap = sv->ncap ? sv->ncap * 2 : 4096;

		sv->names = realloc(sv->names, sv->ncap);
	}

	memcpy(sv->names + sv->nlen, name, len);
	sv->names[sv->nlen + len] = 0;

	// names are offsets until the buffer stops moving
	sv->v[sv->n].addr = addr;
	sv->v[sv->n].name = (const char *)(uintptr_t)sv->nlen;
	sv->n++;
	sv->nlen += len + 1;
}

static void
trie_walk(struct symvec *sv, const uint8_t *start, const uint8_t *end, const uint8_t *node,
    char *prefix, size_t plen, uint64_t base, int depth)
{
	const uint8_t *p = node;
	uint64_t tsize;
	uint8_t nchild;

	if (depth > 64 || p >= end)
		return;

	tsize = uleb(&p, end);
	if (tsize) {
		const uint8_t *t = p;
		uint64_t flags = uleb(&t, end);

		// skip re-exports, they have no address here
		if (!(flags & 0x08)) {
			uint64_t addr = uleb(&t, end);
			const char *n = prefix[0] == '_' ? prefix + 1 : prefix;

			symvec_add(sv, base + addr, n, strlen(n));
		}
	}

	p += tsize;
	if (p >= end)
		return;

	nchild = *p++;
	for (uint8_t i = 0; i < nchild && p < end; i++) {
		size_t l = strnlen((const char *)p, end - p);
		uint64_t child;

		if (plen + l >= 4096)
			return;

		memcpy(prefix + plen, p, l);
		prefix[plen + l] = 0;
		p += l + 1;
		child = uleb(&p, end);
		if (child < (uint64_t)(end - start))
			trie_walk(sv, start, end, start + child, prefix, plen + l, base, depth + 1);
	}
}

static int
sym_cmp(const void *a, const void *b)
{
	const struct cr_sym *x = a, *y = b;

	return x->addr < y->addr ? -1 : x->addr > y->addr;
}

static void
image_load_syms(struct cr_task *ct, struct cr_image *im)
{
	struct symvec sv = { 0 };

	im->syms_loaded = 1;

	if (im->nsyms && im->nsyms < (1 << 22) && im->strsize < (64 << 20)) {
		uint8_t *nl = malloc(im->nsyms * 16);
		char *str = malloc(im->strsize + 1);

		if (nl && str && cr_read(ct->task, im->symtab, nl, im->nsyms * 16) == 0 &&
		    cr_read(ct->task, im->strtab, str, im->strsize) == 0) {
			str[im->strsize] = 0;
			for (uint64_t i = 0; i < im->nsyms; i++) {
				uint8_t *e = nl + i * 16;
				uint32_t strx = *(uint32_t *)e;
				uint8_t type = e[4];
				uint64_t value = *(uint64_t *)(e + 8);
				const char *n;

				if ((type & N_STAB) || (type & N_TYPE) != N_SECT || strx >= im->strsize)
					continue;

				n = str + strx;
				if (*n == '_')
					n++;

				symvec_add(&sv, value + im->slide, n, strlen(n));
			}
		}

		free(nl);
		free(str);
	}

	// stripped images still carry their exports
	if (im->exports_size && im->exports_size < (32 << 20)) {
		uint8_t *t = malloc(im->exports_size);
		char *prefix = malloc(4096);

		if (t && prefix && cr_read(ct->task, im->exports, t, im->exports_size) == 0) {
			prefix[0] = 0;
			trie_walk(&sv, t, t + im->exports_size, t, prefix, 0, im->base, 0);
		}

		free(t);
		free(prefix);
	}

	for (size_t i = 0; i < sv.n; i++)
		sv.v[i].name = sv.names + (uintptr_t)sv.v[i].name;

	qsort(sv.v, sv.n, sizeof(*sv.v), sym_cmp);
	im->syms = sv.v, im->nsym = sv.n, im->strbuf = sv.names;
}

const char *
cr_symbolicate(struct cr_task *ct, int img, uint64_t pc, uint64_t *symaddr)
{
	struct cr_image *im;
	size_t lo = 0, hi;

	if (img < 0)
		return NULL;

	im = &ct->images[img];
	if (!im->syms_loaded)
		image_load_syms(ct, im);
	if (!im->nsym || pc < im->syms[0].addr)
		return NULL;

	hi = im->nsym;
	while (hi - lo > 1) {
		size_t mid = (lo + hi) / 2;

		if (im->syms[mid].addr <= pc) {
			lo = mid;
		} else {
			hi = mid;
		}
	}

	*symaddr = im->syms[lo].addr;
	return im->syms[lo].name;
}
