// pd_pan_mmu.c - the gpu page tables of address space 0, shared by every client for now
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// entry format read back on the board from the tables of a running gles client
// (spec/observations/h618-gpu-mmu.txt): four levels of 512 entries over 4 KB pages, a table entry
// is its address | 0x3 | bit 55, a page is its address | 0x2c5, with bits 53 and 54 set when
// the buffer is not executable

#include <linux/kernel.h>
#include <linux/slab.h>
#include <linux/string.h>
#include <linux/err.h>

#include "pd_fbsd_os.h"
#include "pd_pan.h"

#define PTE_TABLE	(0x3ull | (1ull << 55))
#define PTE_PAGE	0x2c5ull
#define PTE_NOEXEC	(3ull << 53)
#define PTE_ADDR	0x0000fffffffff000ull
#define TRANSTAB_FLAGS	0x7	// low bits of the transtab write in the trace

static void
clean(void *va, size_t size)
{
	uintptr_t a = (uintptr_t)va & ~(uintptr_t)63, end = (uintptr_t)va + size;

	for (; a < end; a += 64)
		__asm__ volatile("dc civac, %0" : : "r"(a) : "memory");
	__asm__ volatile("dsb sy" : : : "memory");
}

static u64 *
table_new(u64 *pa)
{
	u64 *t = pdos_malloc_contig(PAGE_SIZE, PAGE_SIZE, 0xffffffffull, pa);

	if (t != NULL) {
		memset(t, 0, PAGE_SIZE);
		clean(t, PAGE_SIZE);
	}
	return (t);
}

int
pd_pan_mmu_init(struct pd_pan_dev *p)
{
	u64 l1pa;

	p->l3 = kvcalloc(4 * 512, sizeof(*p->l3), GFP_KERNEL);
	if (p->l3 == NULL)
		return (-ENOMEM);
	p->l0 = table_new(&p->l0pa);
	p->l1 = table_new(&l1pa);
	if (p->l0 == NULL || p->l1 == NULL)
		return (-ENOMEM);
	// gpu addresses stay below 4 GB: one level 0 entry, four level 1 entries
	p->l0[0] = l1pa | PTE_TABLE;
	clean(p->l0, sizeof(u64));
	return (pd_pan_as_enable(p, p->l0pa | TRANSTAB_FLAGS));
}

static u64 *
leaf_slot(struct pd_pan_dev *p, u64 va)
{
	u32 i1 = (va >> 30) & 3, i2 = (va >> 21) & 511, i3 = (va >> 12) & 511;
	u32 l2i = i1 * 512 + i2;
	u64 pa;

	if (p->l2[i1] == NULL) {
		if ((p->l2[i1] = table_new(&pa)) == NULL)
			return (NULL);
		p->l1[i1] = pa | PTE_TABLE;
		clean(&p->l1[i1], sizeof(u64));
	}
	if (p->l3[l2i] == NULL) {
		if ((p->l3[l2i] = table_new(&pa)) == NULL)
			return (NULL);
		p->l2[i1][i2] = pa | PTE_TABLE;
		clean(&p->l2[i1][i2], sizeof(u64));
	}
	return (&p->l3[l2i][i3]);
}

int
pd_pan_mmu_map(struct pd_pan_dev *p, u64 va, u64 pa, size_t size, bool noexec)
{
	u64 attr = PTE_PAGE | (noexec ? PTE_NOEXEC : 0);

	if (va + size > 0x100000000ull)
		return (-EINVAL);
	mutex_lock(&p->mmu_lock);
	for (size_t o = 0; o < size; o += PAGE_SIZE) {
		u64 *e = leaf_slot(p, va + o);
		if (e == NULL) {
			mutex_unlock(&p->mmu_lock);
			return (-ENOMEM);
		}
		*e = ((pa + o) & PTE_ADDR) | attr;
		clean(e, sizeof(u64));
	}
	mutex_unlock(&p->mmu_lock);
	return (pd_pan_as_flush(p, va, size));
}

void
pd_pan_mmu_unmap(struct pd_pan_dev *p, u64 va, size_t size)
{
	mutex_lock(&p->mmu_lock);
	for (size_t o = 0; o < size; o += PAGE_SIZE) {
		u64 v = va + o;
		u64 *t = p->l3[((v >> 30) & 3) * 512 + ((v >> 21) & 511)];
		if (t != NULL) {
			t[(v >> 12) & 511] = 0;
			clean(&t[(v >> 12) & 511], sizeof(u64));
		}
	}
	mutex_unlock(&p->mmu_lock);
	pd_pan_as_flush(p, va, size);
}
