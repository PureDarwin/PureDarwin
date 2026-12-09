// crashreporterd.h - shared declarations for the corpse crash reporter
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef CRASHREPORTERD_H
#define CRASHREPORTERD_H

#include <mach/mach.h>
#include <stdint.h>
#include <stdio.h>

#define CR_MAX_FRAMES 128

struct cr_sym {
	uint64_t addr;
	const char *name;
};

struct cr_image {
	uint64_t base, end, slide;
	char path[1024];
	uint8_t uuid[16];
	int has_uuid;

	// sections, as runtime addresses
	uint64_t unwind_info, unwind_size;
	uint64_t eh_frame, eh_size;
	uint64_t crash_info, crash_size;

	// __LINKEDIT tables, as runtime addresses
	uint64_t symtab, nsyms, strtab, strsize;
	uint64_t exports, exports_size;

	int syms_loaded;
	struct cr_sym *syms;
	size_t nsym;
	char *strbuf;
};

struct cr_task {
	task_t task;
	int arm64;
	struct cr_image *images;
	size_t nimages;
};

// registers in DWARF numbering, plus the pc
#define CR_NREGS 34
struct cr_regs {
	uint64_t r[CR_NREGS];
	uint64_t pc;
};

struct cr_frame {
	uint64_t pc;
	int image;
	const char *symbol;
	uint64_t symaddr;
};

int cr_read(task_t t, uint64_t addr, void *buf, size_t n);
int cr_read_string(task_t t, uint64_t addr, char *buf, size_t n);
uint64_t cr_read_ptr(task_t t, uint64_t addr, int *ok);

void cr_images_load(struct cr_task *ct);
void cr_images_free(struct cr_task *ct);
int cr_image_for_pc(struct cr_task *ct, uint64_t pc);
const char *cr_symbolicate(struct cr_task *ct, int img, uint64_t pc, uint64_t *symaddr);

int cr_unwind(struct cr_task *ct, const struct cr_regs *start, struct cr_frame *out, int max);

#endif
