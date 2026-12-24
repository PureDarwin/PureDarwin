// CRUnwind.c - stack walking for a corpse thread, compact unwind, __eh_frame and frame pointers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include "crashreporterd.h"

#include <stdlib.h>
#include <string.h>

// DWARF register numbers
#define X86_RBP 6
#define X86_RSP 7
#define X86_RA 16
#define A64_FP 29
#define A64_LR 30
#define A64_SP 31

#define SPREG(ct) ((ct)->arm64 ? A64_SP : X86_RSP)
#define FPREG(ct) ((ct)->arm64 ? A64_FP : X86_RBP)
#define RAREG(ct) ((ct)->arm64 ? A64_LR : X86_RA)

static int
rd64(struct cr_task *ct, uint64_t a, uint64_t *v)
{
	return cr_read(ct->task, a, v, 8);
}

// caller registers from a caller frame record at fp
static int
step_fp(struct cr_task *ct, struct cr_regs *r)
{
	uint64_t fp = r->r[FPREG(ct)], nfp, ret;

	if (!fp || (fp & 7) || rd64(ct, fp, &nfp) || rd64(ct, fp + 8, &ret))
		return -1;

	r->r[FPREG(ct)] = nfp;
	r->r[SPREG(ct)] = fp + 16;
	r->pc = ret;
	return 0;
}

// --- __eh_frame ---

struct ehp {
	const uint8_t *p, *end;
	uint64_t base;	// runtime address of the buffer start
	const uint8_t *buf;
};

static uint64_t
ehp_uleb(struct ehp *e)
{
	uint64_t v = 0;
	int s = 0;

	while (e->p < e->end) {
		uint8_t b = *e->p++;

		if (s < 64)
			v |= (uint64_t)(b & 0x7f) << s;

		s += 7;
		if (!(b & 0x80))
			break;
	}

	return v;
}

static int64_t
ehp_sleb(struct ehp *e)
{
	int64_t v = 0;
	int s = 0;
	uint8_t b = 0;

	while (e->p < e->end) {
		b = *e->p++;
		if (s < 64)
			v |= (int64_t)(b & 0x7f) << s;

		s += 7;
		if (!(b & 0x80))
			break;
	}

	if (s < 64 && (b & 0x40))
		v |= -((int64_t)1 << s);

	return v;
}

static uint64_t
ehp_ptr(struct ehp *e, uint8_t enc)
{
	uint64_t here = e->base + (e->p - e->buf), v = 0;

	if (enc == 0xff)
		return 0;

	switch (enc & 0x0f) {
	case 0x00:
		if (e->p + 8 <= e->end)
			memcpy(&v, e->p, 8);

		e->p += 8;
		break;
	case 0x01:
		v = ehp_uleb(e);
		break;
	case 0x02: {
		uint16_t x = 0;

		if (e->p + 2 <= e->end)
			memcpy(&x, e->p, 2);

		e->p += 2, v = x;
		break;
	}
	case 0x03: {
		uint32_t x = 0;

		if (e->p + 4 <= e->end)
			memcpy(&x, e->p, 4);

		e->p += 4, v = x;
		break;
	}
	case 0x09:
		v = (uint64_t)ehp_sleb(e);
		break;
	case 0x0a: {
		int16_t x = 0;

		if (e->p + 2 <= e->end)
			memcpy(&x, e->p, 2);

		e->p += 2, v = (uint64_t)(int64_t)x;
		break;
	}
	case 0x0b: {
		int32_t x = 0;

		if (e->p + 4 <= e->end)
			memcpy(&x, e->p, 4);

		e->p += 4, v = (uint64_t)(int64_t)x;
		break;
	}
	case 0x0c:
		if (e->p + 8 <= e->end)
			memcpy(&v, e->p, 8);

		e->p += 8;
		break;
	}

	if ((enc & 0x70) == 0x10)
		v += here;

	return v;
}

struct cie {
	uint64_t code_align;
	int64_t data_align;
	uint64_t ra;
	uint8_t fde_enc;
	int has_z;
	const uint8_t *insn, *insn_end;
};

struct cfa_state {
	int cfa_reg;
	int64_t cfa_off;
	uint8_t kind[CR_NREGS];	// 0 same, 1 at cfa+off, 2 undefined, 3 val cfa+off, 4 in register
	int64_t off[CR_NREGS];
};

static int
parse_cie(struct ehp *e, const uint8_t *at, struct cie *c)
{
	struct ehp x = *e;
	uint32_t len, id;
	const char *aug;
	uint8_t ver;

	x.p = at;
	if (x.p + 8 > x.end)
		return -1;

	memcpy(&len, x.p, 4);
	if (len == 0 || len == 0xffffffff)
		return -1;

	memcpy(&id, x.p + 4, 4);
	if (id != 0)
		return -1;

	x.end = x.p + 4 + len < x.end ? x.p + 4 + len : x.end;
	x.p += 8;
	ver = *x.p++;
	aug = (const char *)x.p;
	x.p += strnlen(aug, x.end - x.p) + 1;
	memset(c, 0, sizeof(*c));
	c->code_align = ehp_uleb(&x);
	c->data_align = ehp_sleb(&x);
	c->ra = ver == 1 ? *x.p++ : ehp_uleb(&x);
	if (aug[0] == 'z') {
		uint64_t alen = ehp_uleb(&x);
		const uint8_t *aend = x.p + alen;

		c->has_z = 1;
		for (const char *a = aug + 1; *a && x.p < aend; a++) {
			if (*a == 'P') {
				uint8_t enc = *x.p++;

				ehp_ptr(&x, enc);
			} else if (*a == 'L') {
				x.p++;
			} else if (*a == 'R') {
				c->fde_enc = *x.p++;
			}
		}

		x.p = aend;
	}

	c->insn = x.p, c->insn_end = x.end;
	return 0;
}

static void
cfa_run(struct cfa_state *s, const struct cfa_state *init, const struct cie *c,
    const uint8_t *p, const uint8_t *end, uint64_t loc, uint64_t pc, struct ehp *e)
{
	struct cfa_state stack[8];
	int sp = 0;
	struct ehp x = *e;

	x.p = p, x.end = end;
	while (x.p < x.end && loc <= pc) {
		uint8_t op = *x.p++, low = op & 0x3f;
		uint64_t reg;

		switch (op >> 6) {
		case 1:
			loc += low * c->code_align;
			continue;
		case 2:
			reg = low;
			if (reg < CR_NREGS)
				s->kind[reg] = 1, s->off[reg] = (int64_t)ehp_uleb(&x) * c->data_align;
			else
				ehp_uleb(&x);

			continue;
		case 3:
			if (low < CR_NREGS && init)
				s->kind[low] = init->kind[low], s->off[low] = init->off[low];

			continue;
		}

		switch (op) {
		case 0x00:
			break;
		case 0x01:
			loc = ehp_ptr(&x, c->fde_enc);
			break;
		case 0x02:
			loc += *x.p++ * c->code_align;
			break;
		case 0x03: {
			uint16_t d = 0;

			memcpy(&d, x.p, 2);
			x.p += 2, loc += d * c->code_align;
			break;
		}
		case 0x04: {
			uint32_t d = 0;

			memcpy(&d, x.p, 4);
			x.p += 4, loc += d * c->code_align;
			break;
		}
		case 0x05:
			reg = ehp_uleb(&x);
			if (reg < CR_NREGS)
				s->kind[reg] = 1, s->off[reg] = (int64_t)ehp_uleb(&x) * c->data_align;
			else
				ehp_uleb(&x);

			break;
		case 0x06:
			reg = ehp_uleb(&x);
			if (reg < CR_NREGS && init)
				s->kind[reg] = init->kind[reg], s->off[reg] = init->off[reg];

			break;
		case 0x07:
			reg = ehp_uleb(&x);
			if (reg < CR_NREGS)
				s->kind[reg] = 2;

			break;
		case 0x08:
			reg = ehp_uleb(&x);
			if (reg < CR_NREGS)
				s->kind[reg] = 0;

			break;
		case 0x09: {
			uint64_t r2;

			reg = ehp_uleb(&x), r2 = ehp_uleb(&x);
			if (reg < CR_NREGS)
				s->kind[reg] = 4, s->off[reg] = (int64_t)r2;

			break;
		}
		case 0x0a:
			if (sp < 8)
				stack[sp++] = *s;

			break;
		case 0x0b:
			if (sp > 0) {
				int r = s->cfa_reg;
				int64_t o = s->cfa_off;

				// the CFA rule is not part of the remembered state
				*s = stack[--sp];
				s->cfa_reg = r, s->cfa_off = o;
			}

			break;
		case 0x0c:
			s->cfa_reg = (int)ehp_uleb(&x);
			s->cfa_off = (int64_t)ehp_uleb(&x);
			break;
		case 0x0d:
			s->cfa_reg = (int)ehp_uleb(&x);
			break;
		case 0x0e:
			s->cfa_off = (int64_t)ehp_uleb(&x);
			break;
		case 0x0f:
		case 0x10:
		case 0x16: {
			uint64_t n;

			if (op != 0x0f)
				ehp_uleb(&x);

			n = ehp_uleb(&x);
			x.p += n;

			// expressions are not evaluated, give up on the CFA
			if (op == 0x0f)
				s->cfa_reg = -1;

			break;
		}
		case 0x11:
			reg = ehp_uleb(&x);
			if (reg < CR_NREGS)
				s->kind[reg] = 1, s->off[reg] = ehp_sleb(&x) * c->data_align;
			else
				ehp_sleb(&x);

			break;
		case 0x12:
			s->cfa_reg = (int)ehp_uleb(&x);
			s->cfa_off = ehp_sleb(&x) * c->data_align;
			break;
		case 0x13:
			s->cfa_off = ehp_sleb(&x) * c->data_align;
			break;
		case 0x14:
			reg = ehp_uleb(&x);
			if (reg < CR_NREGS)
				s->kind[reg] = 3, s->off[reg] = (int64_t)ehp_uleb(&x) * c->data_align;
			else
				ehp_uleb(&x);

			break;
		case 0x2e:
			ehp_uleb(&x);
			break;
		default:
			return;
		}
	}
}

// one FDE at fde (offset into the buffer), applied to r if it covers pc
static int
eh_step_fde(struct cr_task *ct, struct ehp *e, const uint8_t *fde, uint64_t pc, struct cr_regs *r)
{
	struct ehp x = *e;
	struct cie c;
	struct cfa_state init, s;
	uint32_t len, cptr;
	uint64_t start, range, cfa, nr[CR_NREGS];

	x.p = fde;
	if (x.p + 8 > x.end)
		return -1;

	memcpy(&len, x.p, 4);
	memcpy(&cptr, x.p + 4, 4);
	if (len == 0 || len == 0xffffffff || cptr == 0 || fde + 4 < e->buf + cptr)
		return -1;
	if (parse_cie(e, fde + 4 - cptr, &c) != 0)
		return -1;

	x.end = x.p + 4 + len < x.end ? x.p + 4 + len : x.end;
	x.p += 8;
	start = ehp_ptr(&x, c.fde_enc);
	range = ehp_ptr(&x, c.fde_enc & 0x0f);
	if (pc < start || pc >= start + range)
		return 1;

	if (c.has_z)
		x.p += ehp_uleb(&x);

	memset(&init, 0, sizeof(init));
	init.cfa_reg = -1;
	cfa_run(&init, NULL, &c, c.insn, c.insn_end, start, ~0ULL, e);
	s = init;
	cfa_run(&s, &init, &c, x.p, x.end, start, pc, e);
	if (s.cfa_reg < 0 || s.cfa_reg >= CR_NREGS)
		return -1;

	cfa = r->r[s.cfa_reg] + s.cfa_off;
	memcpy(nr, r->r, sizeof(nr));
	for (int i = 0; i < CR_NREGS; i++) {
		if (s.kind[i] == 1) {
			if (rd64(ct, cfa + s.off[i], &nr[i]))
				return -1;
		} else if (s.kind[i] == 3) {
			nr[i] = cfa + s.off[i];
		} else if (s.kind[i] == 4 && s.off[i] < CR_NREGS) {
			nr[i] = r->r[s.off[i]];
		}
	}

	if (c.ra >= CR_NREGS || s.kind[c.ra] == 2)
		return -1;

	r->pc = nr[c.ra];
	memcpy(r->r, nr, sizeof(nr));
	r->r[SPREG(ct)] = cfa;
	return 0;
}

static uint8_t *
section_copy(struct cr_task *ct, uint64_t addr, uint64_t size)
{
	uint8_t *b;

	if (!addr || !size || size > (64 << 20))
		return NULL;

	b = malloc(size);
	if (b && cr_read(ct->task, addr, b, size) != 0) {
		free(b);
		b = NULL;
	}

	return b;
}

static int
eh_step(struct cr_task *ct, struct cr_image *im, uint64_t fde_off, int scan, uint64_t pc, struct cr_regs *r)
{
	uint8_t *buf = section_copy(ct, im->eh_frame, im->eh_size);
	struct ehp e;
	int rv = -1;

	if (!buf)
		return -1;

	e.buf = buf, e.p = buf, e.end = buf + im->eh_size, e.base = im->eh_frame;
	if (!scan) {
		if (fde_off < im->eh_size)
			rv = eh_step_fde(ct, &e, buf + fde_off, pc, r);
	} else {
		// no compact entry, look through every FDE
		const uint8_t *p = buf;

		while (p + 8 <= e.end) {
			uint32_t len, id;

			memcpy(&len, p, 4);
			if (len == 0 || len == 0xffffffff)
				break;

			memcpy(&id, p + 4, 4);
			if (id != 0) {
				rv = eh_step_fde(ct, &e, p, pc, r);
				if (rv <= 0)
					break;
			}

			p += 4 + len;
		}

		if (rv > 0)
			rv = -1;
	}

	free(buf);
	return rv;
}

// --- compact unwind ---

static int
compact_lookup(struct cr_task *ct, struct cr_image *im, uint64_t pc, uint32_t *enc, uint64_t *fstart)
{
	uint8_t *u = section_copy(ct, im->unwind_info, im->unwind_size);
	uint64_t sz = im->unwind_size, target = pc - im->base;
	uint32_t *h, ncommon, common_off, index_off, nindex, lo = 0, hi, page_off, base_off;
	int rv = -1;

	if (!u)
		return -1;
	if (sz < 28)
		goto out;

	h = (uint32_t *)u;
	common_off = h[1], ncommon = h[2], index_off = h[5], nindex = h[6];
	if (h[0] != 1 || nindex < 2 || index_off + nindex * 12ULL > sz)
		goto out;

	// first level, the last entry is a sentinel
	hi = nindex - 1;
	if (target < *(uint32_t *)(u + index_off) || target >= *(uint32_t *)(u + index_off + hi * 12))
		goto out;

	while (hi - lo > 1) {
		uint32_t mid = (lo + hi) / 2;

		if (*(uint32_t *)(u + index_off + mid * 12) <= target) {
			lo = mid;
		} else {
			hi = mid;
		}
	}

	base_off = *(uint32_t *)(u + index_off + lo * 12);
	page_off = *(uint32_t *)(u + index_off + lo * 12 + 4);
	if (!page_off || page_off + 8 > sz)
		goto out;

	if (*(uint32_t *)(u + page_off) == 2) {
		uint16_t eoff = *(uint16_t *)(u + page_off + 4), n = *(uint16_t *)(u + page_off + 6);
		uint8_t *ents = u + page_off + eoff;
		int best = -1;

		if (page_off + eoff + n * 8ULL > sz)
			goto out;

		for (int i = 0; i < n; i++) {
			if (*(uint32_t *)(ents + i * 8) <= target)
				best = i;
		}

		if (best < 0)
			goto out;

		*fstart = im->base + *(uint32_t *)(ents + best * 8);
		*enc = *(uint32_t *)(ents + best * 8 + 4);
		rv = 0;
	} else if (*(uint32_t *)(u + page_off) == 3) {
		uint16_t eoff = *(uint16_t *)(u + page_off + 4), n = *(uint16_t *)(u + page_off + 6);
		uint16_t encoff = *(uint16_t *)(u + page_off + 8), nenc = *(uint16_t *)(u + page_off + 10);
		uint32_t *ents = (uint32_t *)(u + page_off + eoff), idx;
		int best = -1;

		if (page_off + eoff + n * 4ULL > sz)
			goto out;

		for (int i = 0; i < n; i++) {
			if (base_off + (ents[i] & 0xffffff) <= target)
				best = i;
		}

		if (best < 0)
			goto out;

		*fstart = im->base + base_off + (ents[best] & 0xffffff);
		idx = ents[best] >> 24;
		if (idx < ncommon) {
			if (common_off + (idx + 1) * 4ULL > sz)
				goto out;

			*enc = *(uint32_t *)(u + common_off + idx * 4);
		} else {
			if (idx - ncommon >= nenc || page_off + encoff + (idx - ncommon + 1) * 4ULL > sz)
				goto out;

			*enc = *(uint32_t *)(u + page_off + encoff + (idx - ncommon) * 4);
		}

		rv = 0;
	}

out:
	free(u);
	return rv;
}

static const int x86_compact_reg[7] = { -1, 3, 12, 13, 14, 15, 6 };

static int
step_x86_compact(struct cr_task *ct, struct cr_image *im, uint32_t enc, uint64_t fstart, uint64_t pc, struct cr_regs *r)
{
	uint32_t mode = enc & 0x0f000000;

	if (mode == 0x01000000) {
		uint64_t rbp = r->r[X86_RBP], saved = rbp - ((enc >> 16) & 0xff) * 8;
		uint32_t regs = enc & 0x7fff;

		for (int i = 0; i < 5; i++, regs >>= 3) {
			int reg = regs & 7;

			if (reg && rd64(ct, saved, &r->r[x86_compact_reg[reg]]))
				return -1;

			saved += 8;
		}

		if (rd64(ct, rbp + 8, &r->pc) || rd64(ct, rbp, &r->r[X86_RBP]))
			return -1;

		r->r[X86_RSP] = rbp + 16;
		return 0;
	}

	if (mode == 0x02000000 || mode == 0x03000000) {
		uint64_t stack = ((enc >> 16) & 0xff), sp = r->r[X86_RSP], saved;
		uint32_t count = (enc >> 10) & 7, perm = enc & 0x3ff, pu[6] = { 0 };
		int regs[6] = { 0 }, used[7] = { 0 };

		if (mode == 0x02000000) {
			stack *= 8;
		} else {
			uint32_t sub;

			if (cr_read(ct->task, fstart + stack, &sub, 4))
				return -1;

			stack = sub + ((enc >> 13) & 7) * 8;
		}

		// the register permutation, Lehmer coded
		switch (count) {
		case 6:
		case 5:
			pu[0] = perm / 120, perm -= pu[0] * 120;
			pu[1] = perm / 24, perm -= pu[1] * 24;
			pu[2] = perm / 6, perm -= pu[2] * 6;
			pu[3] = perm / 2, perm -= pu[3] * 2;
			pu[4] = perm;
			break;
		case 4:
			pu[0] = perm / 60, perm -= pu[0] * 60;
			pu[1] = perm / 12, perm -= pu[1] * 12;
			pu[2] = perm / 3, perm -= pu[2] * 3;
			pu[3] = perm;
			break;
		case 3:
			pu[0] = perm / 20, perm -= pu[0] * 20;
			pu[1] = perm / 4, perm -= pu[1] * 4;
			pu[2] = perm;
			break;
		case 2:
			pu[0] = perm / 5, perm -= pu[0] * 5;
			pu[1] = perm;
			break;
		case 1:
			pu[0] = perm;
			break;
		}

		for (uint32_t i = 0; i < count; i++) {
			uint32_t renum = 0;

			for (int u = 1; u < 7; u++) {
				if (used[u])
					continue;

				if (renum == pu[i]) {
					regs[i] = u, used[u] = 1;
					break;
				}

				renum++;
			}
		}

		saved = sp + stack - 8 - 8 * count;
		for (uint32_t i = 0; i < count; i++) {
			if (regs[i] && rd64(ct, saved, &r->r[x86_compact_reg[regs[i]]]))
				return -1;

			saved += 8;
		}

		if (rd64(ct, sp + stack - 8, &r->pc))
			return -1;

		r->r[X86_RSP] = sp + stack;
		return 0;
	}

	if (mode == 0x04000000)
		return eh_step(ct, im, enc & 0xffffff, 0, pc, r);

	return -1;
}

static int
step_a64_compact(struct cr_task *ct, struct cr_image *im, uint32_t enc, int first, uint64_t pc, struct cr_regs *r)
{
	uint32_t mode = enc & 0x0f000000;

	if (mode == 0x04000000) {
		uint64_t fp = r->r[A64_FP], saved = fp - 8;

		for (int pair = 0; pair < 5; pair++) {
			if (!(enc & (1u << pair)))
				continue;

			if (rd64(ct, saved, &r->r[19 + pair * 2]) || rd64(ct, saved - 8, &r->r[20 + pair * 2]))
				return -1;

			saved -= 16;
		}

		return step_fp(ct, r);
	}

	if (mode == 0x02000000) {
		uint64_t size = ((enc >> 12) & 0xfff) * 16;

		// frameless code keeps its return address in lr, only trustworthy at the top
		if (!first)
			return -1;

		r->r[A64_SP] += size;
		r->pc = r->r[A64_LR];
		return 0;
	}

	if (mode == 0x03000000)
		return eh_step(ct, im, enc & 0xffffff, 0, pc, r);

	return -1;
}

static int
step(struct cr_task *ct, struct cr_regs *r, int first)
{
	uint64_t pc = first ? r->pc : r->pc - 1, fstart = 0;
	int img = cr_image_for_pc(ct, pc);
	uint32_t enc = 0;

	if (img >= 0) {
		struct cr_image *im = &ct->images[img];

		if (compact_lookup(ct, im, pc, &enc, &fstart) == 0 && enc) {
			int rv = ct->arm64 ? step_a64_compact(ct, im, enc, first, pc, r)
			    : step_x86_compact(ct, im, enc, fstart, pc, r);

			if (rv == 0)
				return 0;
		}

		if (im->eh_frame && eh_step(ct, im, 0, 1, pc, r) == 0)
			return 0;
	}

	return step_fp(ct, r);
}

// after a call to an address with no memory, NULL for one, the caller's registers are all still there
static int
step_bad_call(struct cr_task *ct, struct cr_regs *r)
{
	uint8_t b;

	if (cr_read(ct->task, r->pc, &b, 1) == 0)
		return -1;

	if (ct->arm64) {
		r->pc = r->r[A64_LR];
		return 0;
	}

	if (rd64(ct, r->r[X86_RSP], &r->pc))
		return -1;

	r->r[X86_RSP] += 8;
	return 0;
}

int
cr_unwind(struct cr_task *ct, const struct cr_regs *start, struct cr_frame *out, int max)
{
	struct cr_regs r = *start;
	int n = 0;

	if (max > 1 && step_bad_call(ct, &r) == 0) {
		out[n].pc = start->pc;
		out[n].image = -1;
		out[n].symbol = NULL;
		n++;
	}

	// below the first page is the end marker, not code
	while (n < max && r.pc >= 4096) {
		uint64_t prev_sp = r.r[SPREG(ct)], look;

		out[n].pc = r.pc;
		look = n ? r.pc - 1 : r.pc;
		out[n].image = cr_image_for_pc(ct, look);
		out[n].symbol = cr_symbolicate(ct, out[n].image, look, &out[n].symaddr);
		n++;

		if (step(ct, &r, n == 1) != 0)
			break;

		// the stack only grows toward lower addresses
		if (n > 1 && r.r[SPREG(ct)] <= prev_sp)
			break;
	}

	return n;
}
