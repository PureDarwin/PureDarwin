// PDQcomIrisSmmu.cpp - a context bank and a stream match for the codec on the system SMMU (core)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <IOKit/IOLib.h>

#include "PDQcomIris.h"

enum {
	// global register space 0
	kScr0 = 0x000,
	kIdr0 = 0x020,
	kIdr1 = 0x024,
	kSmr = 0x800,                   // + 4n
	kS2cr = 0xc00,                  // + 4n
	// global register space 1, one page on
	kCbar = 0x1000,                 // + 4n
	kCba2r = 0x1800,                // + 4n
	// inside a context bank
	kCbSctlr = 0x000,
	kCbTcr2 = 0x010,
	kCbTtbr0 = 0x020,               // 64-bit
	kCbTcr = 0x030,
	kCbMair0 = 0x038,
	kCbFsr = 0x058,
	kCbFar = 0x060,                 // 64-bit
	kCbFsynr0 = 0x068,
	kCbfrsynra = 0x1400,            // + 4n, global space 1: the stream a bank's fault came from (IHI 0062)
	kCbTlbiAsid = 0x610,
	kCbTlbSync = 0x7f0,
	kCbTlbStatus = 0x7f4,

	kSmrValid = 1u << 31,
	kS2crTypeMask = 3u << 16,       // 0: translate, bits 7:0 the bank
	kFsrFaults = 0xc00001fe,        // sc8280xp-display.md 16.2: bits 10:9 are a format field, not a fault

	// iris spec 13, the video stream
	kS2crIdle = 0x0000006d,         // written to the stream-to-context entry before the match entry
	kCbarStage1 = 0x0001f300,
	kCba2rVa64 = 1,
	kTcr2 = 0x00038011,
	// spec 13 has 0x0080351c: the same input size, but this driver's table walks are uncached. It
	// writes its tables through an uncached view, and pd_msm_smmu500.c records that cached walks
	// read stale entries on this SoC
	kTcr = 0x0080001c,
	kMair0 = 0xf404ff44,            // attribute 0 (0x44): normal memory, not cached
	kMair1 = 0xffffffff,
	kSctlr = 0x00001067,
	kCbActlr = 0x004,               // spec 13's global pass: read, written with bit 1 cleared
	kCbTtbr1 = 0x028,               // 64-bit: the address space id alone
	kCbMair1 = 0x03c,
	kDescTable = 3,
	kDescPage = 0xe43,              // valid page, read-write, outer shareable, AF, nG, attribute 0

	kTablePages = 264,              // root, level 2 tables and a level 3 table per 2 MB: 512 MB of addresses
};

static inline uint64_t
rdq(volatile uint8_t *base, uint32_t off)
{
	return *(volatile uint64_t *)(base + off);
}

static inline void
wrq(volatile uint8_t *base, uint32_t off, uint64_t v)
{
	*(volatile uint64_t *)(base + off) = v;
	__asm__ volatile ("dsb sy" ::: "memory");
}

// do two stream matches overlap: some id is matched by both
static bool
smrOverlap(uint32_t a, uint32_t b)
{
	uint32_t ida = a & 0x7fff, maska = (a >> 16) & 0x7fff;
	uint32_t idb = b & 0x7fff, maskb = (b >> 16) & 0x7fff;

	return ((ida ^ idb) & ~(maska | maskb) & 0x7fff) == 0;
}

bool
PDQcomIris::smmuFlush(void)
{
	volatile uint8_t *cb = fSmmu + 0x80000 + (uint32_t)fBank * 0x1000;
	uint32_t v;

	irisWr(cb, kCbTlbiAsid, (uint32_t)fBank);
	irisWr(cb, kCbTlbSync, 0);
	if (!irisPoll(cb, kCbTlbStatus, 1, 0, 10000, &v)) {
		say("smmu: bank %d tlb sync never completed", fBank);
		return false;
	}
	return true;
}

// the codec's stream (the node's iommus entry) routed to a bank with spec 13's values, in its order,
// on the lowest free match entry and bank. Spec 13's pass over every bank is not repeated: a driver
// that only adds its own route works (spec 14.3). Every write is read back, and detach restores them
bool
PDQcomIris::smmuAttach(void)
{
	uint32_t idr0 = irisRd(fSmmu, kIdr0), idr1 = irisRd(fSmmu, kIdr1), scr0 = irisRd(fSmmu, kScr0);
	uint32_t nsmr = idr0 & 0xff, ncb = idr1 & 0xff;
	uint32_t pagesize = (idr1 & (1u << 31)) != 0 ? 0x10000 : 0x1000;
	uint32_t npages = 1u << (((idr1 >> 28) & 7) + 1);
	uint32_t want = kSmrValid | (fStreamMask << 16) | fStreamId;
	uint8_t used[256];              // banks some valid stream match entry routes to
	volatile uint8_t *cb;

	if (fSmmuOn)
		return true;
	say("smmu: idr0 0x%08x idr1 0x%08x scr0 0x%08x", idr0, idr1, scr0);
	// the layout this file assumes is the one sc8280xp_dpu.c checks for: 4 KB pages, banks at +0x80000,
	// stream matching with 15-bit ids
	if (pagesize != 0x1000 || npages * pagesize != 0x80000 || (idr0 & (1u << 27)) == 0 || (idr0 & (1u << 8)) != 0 ||
	    nsmr == 0 || nsmr > 255 || ncb < 8 || fStreamId > 0x7fff || fStreamMask > 0x7fff) {
		say("smmu: not the layout this driver knows, leaving it alone");
		return false;
	}

	fSmr = -1;
	fBank = -1;
	bzero(used, sizeof(used));
	for (uint32_t i = 0; i < nsmr; i++) {
		uint32_t smr = irisRd(fSmmu, kSmr + 4 * i), s2cr = irisRd(fSmmu, kS2cr + 4 * i);

		if ((smr & kSmrValid) == 0) {
			if (fSmr < 0)
				fSmr = (int)i;
			continue;
		}
		if ((s2cr & kS2crTypeMask) == 0)
			used[s2cr & 0xff] = 1;
		if (smrOverlap(smr, want)) {
			say("smmu: group %u already matches the codec's stream (smr 0x%08x, s2cr 0x%08x): not touching it", i, smr, s2cr);
			return false;
		}
	}
	// the lowest bank no valid entry routes to. What such a bank's registers hold is not evidence of
	// use: the test equipment zeroed every bank's SCTLR without reading it (spec 13), and under
	// PureDarwin every stream the firmware set up, the display's and USB's included, has an entry.
	// The bank is reset below before it is programmed, and put back as found on detach
	for (uint32_t b = 0; b < ncb && fBank < 0; b++)
		if (!used[b])
			fBank = (int)b;
	if (fSmr < 0 || fBank < 0) {
		say("smmu: %s%s%s (%u entries scanned, %u banks)", fSmr < 0 ? "no free stream match entry" : "",
		    fSmr < 0 && fBank < 0 ? " and " : "", fBank < 0 ? "no context bank without a route to it" : "", nsmr, ncb);
		return false;
	}
	cb = fSmmu + 0x80000 + (uint32_t)fBank * 0x1000;

	// the tables: one allocation, zeroed, the root first. T0SZ 32 starts the walk at level 1
	if (!allocBuf(&fTables, kTablePages * 0x1000, 0)) {
		say("smmu: no memory for the tables");
		return false;
	}
	fNextTable = 1;

	fSavedSmr = irisRd(fSmmu, kSmr + 4 * (uint32_t)fSmr);
	fSavedS2cr = irisRd(fSmmu, kS2cr + 4 * (uint32_t)fSmr);
	fSavedCbar = irisRd(fSmmu, kCbar + 4 * (uint32_t)fBank);
	fSavedCba2r = irisRd(fSmmu, kCba2r + 4 * (uint32_t)fBank);
	fSavedCb[0] = irisRd(cb, kCbSctlr);
	fSavedCb[1] = irisRd(cb, kCbTcr2);
	fSavedCb[2] = irisRd(cb, kCbTcr);
	fSavedCb[3] = irisRd(cb, kCbMair0);
	fSavedCb[4] = irisRd(cb, kCbMair1);
	fSavedCb[5] = irisRd(cb, kCbActlr);
	fSavedTtbr = rdq(cb, kCbTtbr0);
	fSavedTtbr1 = rdq(cb, kCbTtbr1);
	say("smmu: taking entry %d (smr 0x%08x s2cr 0x%08x) and bank %d (cbar 0x%08x cba2r 0x%x sctlr 0x%x ttbr0 0x%llx)",
	    fSmr, fSavedSmr, fSavedS2cr, fBank, fSavedCbar, fSavedCba2r, fSavedCb[0], fSavedTtbr);
	fSmmuOn = true;

	// spec 13's order: the entry parked at 0x6d, the match, the bank, then the entry to the bank
	irisWr(fSmmu, kS2cr + 4 * (uint32_t)fSmr, kS2crIdle);
	irisWr(fSmmu, kSmr + 4 * (uint32_t)fSmr, want);
	if (irisRd(fSmmu, kSmr + 4 * (uint32_t)fSmr) != want || irisRd(fSmmu, kS2cr + 4 * (uint32_t)fSmr) != kS2crIdle) {
		say("smmu: entry %d did not take the match (smr 0x%08x, s2cr 0x%08x)", fSmr,
		    irisRd(fSmmu, kSmr + 4 * (uint32_t)fSmr), irisRd(fSmmu, kS2cr + 4 * (uint32_t)fSmr));
		goto fail;
	}
	// what spec 13's global pass did to every bank, for this bank only
	irisWr(cb, kCbSctlr, 0);
	irisWr(cb, kCbFsr, kFsrFaults);
	irisWr(cb, kCbActlr, irisRd(cb, kCbActlr) & ~2u);
	irisWr(fSmmu, kCba2r + 4 * (uint32_t)fBank, kCba2rVa64);
	irisWr(fSmmu, kCbar + 4 * (uint32_t)fBank, kCbarStage1);
	if (!smmuFlush())
		goto fail;
	irisWr(cb, kCbTcr2, kTcr2);
	irisWr(cb, kCbTcr, kTcr);
	wrq(cb, kCbTtbr0, fTables.phys | ((uint64_t)fBank << 48));
	wrq(cb, kCbTtbr1, (uint64_t)fBank << 48);
	irisWr(cb, kCbMair0, kMair0);
	irisWr(cb, kCbMair1, kMair1);
	if (irisRd(fSmmu, kCbar + 4 * (uint32_t)fBank) != kCbarStage1 || irisRd(fSmmu, kCba2r + 4 * (uint32_t)fBank) != kCba2rVa64 ||
	    irisRd(cb, kCbTcr) != kTcr || irisRd(cb, kCbMair0) != kMair0 ||
	    rdq(cb, kCbTtbr0) != (fTables.phys | ((uint64_t)fBank << 48))) {
		say("smmu: bank %d did not take its setup (cbar 0x%08x cba2r 0x%x tcr2 0x%08x tcr 0x%08x mair0 0x%08x ttbr0 0x%llx)", fBank,
		    irisRd(fSmmu, kCbar + 4 * (uint32_t)fBank), irisRd(fSmmu, kCba2r + 4 * (uint32_t)fBank),
		    irisRd(cb, kCbTcr2), irisRd(cb, kCbTcr), irisRd(cb, kCbMair0), rdq(cb, kCbTtbr0));
		goto fail;
	}
	irisWr(cb, kCbSctlr, kSctlr);
	if ((irisRd(cb, kCbSctlr) & 1) == 0 || (irisRd(cb, kCbFsr) & kFsrFaults) != 0) {
		say("smmu: bank %d sctlr 0x%08x fsr 0x%08x after enabling", fBank, irisRd(cb, kCbSctlr), irisRd(cb, kCbFsr));
		goto fail;
	}
	irisWr(fSmmu, kS2cr + 4 * (uint32_t)fSmr, (uint32_t)fBank);
	if (irisRd(fSmmu, kS2cr + 4 * (uint32_t)fSmr) != (uint32_t)fBank) {
		say("smmu: entry %d did not take the route (s2cr 0x%08x)", fSmr, irisRd(fSmmu, kS2cr + 4 * (uint32_t)fSmr));
		goto fail;
	}
	say("smmu: stream 0x%x mask 0x%x routed to bank %d, tables at 0x%llx, sctlr 0x%x", fStreamId, fStreamMask, fBank,
	    fTables.phys, irisRd(cb, kCbSctlr));
	return true;

fail:
	smmuDetach();
	return false;
}

// Detach in four parts, each logged before it is done (image 4's single detach never returned on
// hardware, with the machine still up), used when an attach fails half way: 0 the stream match entry back as found, 1 the bank switched
// off and its translations dropped, 2 the bank's two attribute registers back as found, 3 the tables
// freed. Called with the codec powered down. Part 2 writes nothing since spec 14.4.
// The bank's own registers are not put back as found: a bank no entry routes to holds content that
// was never initialised (bank 7 read SCTLR 0x38792714, TTBR0 0xffe4cb068a7b0012 on the X13s), and
// writing that back is the likeliest thing to have hung. It is left switched off with zero tables
void
PDQcomIris::smmuDetachPart(uint32_t part)
{
	if (!fSmmuOn) {
		say("  smmu: no route is held: skipped");
		return;
	}
	volatile uint8_t *cb = fSmmu + 0x80000 + (uint32_t)fBank * 0x1000;

	switch (part) {
	case 0:
		irisWr(fSmmu, kS2cr + 4 * (uint32_t)fSmr, kS2crIdle);
		irisWr(fSmmu, kSmr + 4 * (uint32_t)fSmr, fSavedSmr);
		irisWr(fSmmu, kS2cr + 4 * (uint32_t)fSmr, fSavedS2cr);
		say("smmu: entry %d reads match 0x%08x, stream-to-context 0x%08x", fSmr, irisRd(fSmmu, kSmr + 4 * (uint32_t)fSmr),
		    irisRd(fSmmu, kS2cr + 4 * (uint32_t)fSmr));
		break;
	case 1:
		irisWr(cb, kCbSctlr, 0);
		(void)irisRd(cb, kCbSctlr);
		smmuFlush();
		wrq(cb, kCbTtbr0, 0);
		wrq(cb, kCbTtbr1, 0);
		say("smmu: bank %d off, sctlr reads 0x%08x", fBank, irisRd(cb, kCbSctlr));
		break;
	case 2:
		// spec 14.4: writing the attribute registers back to the 0 they held hung the machine. They
		// stay as programmed. the bank has no entry routed to it, so the next attach takes it again
		say("smmu: bank %d attributes left as programmed (0x%08x 0x%x), nothing written", fBank,
		    irisRd(fSmmu, kCbar + 4 * (uint32_t)fBank), irisRd(fSmmu, kCba2r + 4 * (uint32_t)fBank));
		break;
	default:
		fSmmuOn = false;
		freeBuf(&fTables);
		say("smmu: tables freed");
		break;
	}
}

void
PDQcomIris::smmuDetach(void)
{
	if (!fSmmuOn)
		return;
	for (uint32_t part = 0; part < 4; part++)
		smmuDetachPart(part);
}

// 4 KB leaves below one level 1 root: iova bits 31:30 pick the root entry
bool
PDQcomIris::smmuMap(uint32_t iova, uint64_t phys, uint32_t size)
{
	volatile uint64_t *tables = (volatile uint64_t *)fTables.va;

	if (!fSmmuOn || ((iova | size) & 0xfff) != 0 || (phys & 0xfff) != 0 || phys + size > (1ull << 36))
		return false;
	for (uint32_t off = 0; off < size; off += 0x1000) {
		uint32_t va = iova + off;
		volatile uint64_t *t = tables;          // the root
		uint32_t index[2] = { va >> 30, (va >> 21) & 511 };

		for (int level = 0; level < 2; level++) {
			uint64_t e = t[index[level]];

			if (e == 0) {
				if (fNextTable >= kTablePages) {
					say("smmu: out of table pages at 0x%08x", va);
					return false;
				}
				e = (fTables.phys + (uint64_t)fNextTable++ * 0x1000) | kDescTable;
				t[index[level]] = e;
			}
			t = tables + ((e & ~0xfffull) - fTables.phys) / sizeof(uint64_t);
		}
		t[(va >> 12) & 511] = (phys + off) | kDescPage;
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	return true;
}

// for the failure report: a fault here means the firmware reached for an address with no mapping
void
PDQcomIris::smmuLogFault(void)
{
	if (!fSmmuOn)
		return;
	volatile uint8_t *cb = fSmmu + 0x80000 + (uint32_t)fBank * 0x1000;
	uint32_t fsr = irisRd(cb, kCbFsr);

	if ((fsr & kFsrFaults) == 0) {
		say("  smmu: no fault in bank %d (fsr 0x%08x)", fBank, fsr);
		return;
	}
	say("  smmu: bank %d fault: fsr 0x%08x far 0x%llx fsynr0 0x%08x, stream register 0x%08x reads 0x%08x", fBank, fsr, rdq(cb, kCbFar),
	    irisRd(cb, kCbFsynr0), (uint32_t)fSmmuPhys + kCbfrsynra + 4 * (uint32_t)fBank, irisRd(fSmmu, kCbfrsynra + 4 * (uint32_t)fBank));
	irisWr(cb, kCbFsr, fsr & kFsrFaults);
}

// the bank's fault registers at a named point of a run, cleared when a fault is set, so that the
// journal shows between which two points a fault was raised (spec 14.9, 14.11)
void
PDQcomIris::smmuFaultAt(const char *where)
{
	if (!fSmmuOn)
		return;
	volatile uint8_t *cb = fSmmu + 0x80000 + (uint32_t)fBank * 0x1000;
	uint32_t fsr = irisRd(cb, kCbFsr);

	if ((fsr & kFsrFaults) != 0) {
		say("  smmu: bank %d %s: fsr 0x%08x far 0x%llx fsynr0 0x%08x, stream register 0x%08x reads 0x%08x, cleared", fBank, where, fsr,
		    rdq(cb, kCbFar), irisRd(cb, kCbFsynr0), (uint32_t)fSmmuPhys + kCbfrsynra + 4 * (uint32_t)fBank,
		    irisRd(fSmmu, kCbfrsynra + 4 * (uint32_t)fBank));
		irisWr(cb, kCbFsr, fsr & kFsrFaults);
	} else {
		say("  smmu: bank %d %s: fsr 0x%08x far 0x%llx fsynr0 0x%08x (no fault)", fBank, where, fsr, rdq(cb, kCbFar),
		    irisRd(cb, kCbFsynr0));
	}
}

// the bank's fault status, read only and without a log line, for the resume sequence
uint32_t
PDQcomIris::smmuFsr(void)
{
	return fSmmuOn ? irisRd(fSmmu + 0x80000 + (uint32_t)fBank * 0x1000, kCbFsr) : 0;
}

// one buffer's leaves cleared and the bank's translations dropped. the rest of the tables stay.
// For a case that leaves the firmware running: its queues must stay mapped
bool
PDQcomIris::smmuUnmap(uint32_t iova, uint32_t size)
{
	volatile uint64_t *tables = (volatile uint64_t *)fTables.va;

	if (!fSmmuOn)
		return true;
	for (uint32_t off = 0; off < size; off += 0x1000) {
		uint32_t va = iova + off;
		volatile uint64_t *t = tables;
		uint32_t index[2] = { va >> 30, (va >> 21) & 511 };
		bool found = true;

		for (int level = 0; level < 2 && found; level++) {
			uint64_t e = t[index[level]];

			if ((e & 3) != 3 || (e & ~0xfffull) < fTables.phys ||
			    (e & ~0xfffull) >= fTables.phys + (uint64_t)kTablePages * 0x1000)
				found = false;
			else
				t = tables + ((e & ~0xfffull) - fTables.phys) / sizeof(uint64_t);
		}
		if (found)
			t[(va >> 12) & 511] = 0;
	}
	__asm__ volatile ("dsb sy" ::: "memory");
	return smmuFlush();
}
