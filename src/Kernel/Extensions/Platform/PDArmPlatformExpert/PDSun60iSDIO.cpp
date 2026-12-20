// PDSun60iSDIO.cpp - allwinner A733 SMHC1 SDIO enumeration probe
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// boot-arg pdsdio=1 powers the Orange Pi Zero 4 Wi-Fi module on SMHC1, enumerates it with CMD5/CMD3/CMD7
// and reads the CCCR and CIS with CMD52, PIO only, nothing else. it logs the vendor and device IDs and the
// function count. no driver, no firmware.
//
// sources, all archived in ~/pd-licaudit/manuals (SOURCES.txt):
//  UM   = Allwinner A733 User Manual V1.00, pages are the printed page numbers
//  SCH  = Xunlong Orange Pi Zero 4 schematic V1.0
//  SDIO = SD Card Association SDIO Simplified Specification Version 3.00
//  PHY  = SD Card Association Physical Layer Simplified Specification Version 3.01

#include <IOKit/IOLib.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IORegistryEntry.h>
#include <IOKit/IODeviceTreeSupport.h>
#include <kern/thread_call.h>
#include <pexpert/pexpert.h>
#include "PDSun60iSDIO.h"

// UM chapter 1 memory mapping table (p.6): GPIO, CCU, S_GPIO (R_PIO) and SMHC1 bases
#define PIO_BASE		0x02000000ULL
#define CCU_BASE		0x02002000ULL
#define R_PIO_BASE		0x07025000ULL
#define SMHC1_BASE		0x04021000ULL

// UM 4.1.6.130 SMHC1_CLK_REG 0x0D10 and 4.1.6.131 SMHC1_BGR_REG 0x0D1C (p.131-132)
#define CCU_SMHC1_CLK		0x0d10
#define CCU_SMHC1_BGR		0x0d1c
#define CCU_CLK_GATE		(1U << 31)	// SMHC1_CLK_GATING, source [26:24] 0 = SYS_CLK24M, N and M left at /1
#define CCU_BGR_RST		(1U << 16)	// SMHC1_RST, 1 = de-assert
#define CCU_BGR_GATE		(1U << 0)	// SMHC1_GATING

// UM 18.14.6 GPIO register list (p.1572): PG_CFG0 0x380, PG_PUL0 0x3B0
// PG0-PG5 select 0010 = SDC1 CLK/CMD/D0-D3, table 18-34 (p.1560) and 18.14.6.79 PG_CFG0 (p.1696)
// SCH sheet 7: PG0 SDC1-CLK, PG1 SDC1-CMD, PG2-PG5 SDC1-D0..D3 to the Wi-Fi module
#define PG_CFG0			0x0380
#define PG_PUL0			0x03b0		// 18.14.6.86 (p.1705), 2 bits a pin, 01 = pull-up
// UM 18.14.7 R_PIO register list (p.1574): PM_CFG0 0x30 (18.14.7.7 p.1800), PM_DAT 0x40 (18.14.7.8 p.1802)
// SCH sheet 16: PM1 = WL-REG-ON, module pin 12
#define PM_CFG0			0x0030
#define PM_DAT			0x0040
#define PM1			1

// UM 11.3.7.1 SMHC0-2 register list and 11.3.8 descriptions
#define SD_CTRL			0x00	// 11.3.8.1 p.436
#define SD_CLKDIV		0x04	// 11.3.8.2 p.437
#define SD_TMOUT		0x08	// 11.3.8.3 p.438
#define SD_CTYPE		0x0c	// 11.3.8.4 p.439
#define SD_CMD			0x18	// 11.3.8.7 p.440
#define SD_CMDARG		0x1c	// 11.3.8.8 p.443
#define SD_RESP0		0x20	// 11.3.8.9
#define SD_INTMASK		0x30	// 11.3.8.13
#define SD_RINTSTS		0x38	// 11.3.8.15 p.446
#define SD_STATUS		0x3c	// 11.3.8.16 p.449

#define CTRL_FIFO_AC_AHB	(1U << 31)
#define CTRL_DMA_RST		(1U << 2)
#define CTRL_FIFO_RST		(1U << 1)
#define CTRL_SOFT_RST		(1U << 0)
#define CLKDIV_CCLK_ENB		(1U << 16)
#define CMD_LOAD		(1U << 31)
#define CMD_PRG_CLK		(1U << 21)
#define CMD_SEND_INIT_SEQ	(1U << 15)
#define CMD_WAIT_PRE_OVER	(1U << 13)
#define CMD_CHK_RESP_CRC	(1U << 8)
#define CMD_RESP_RCV		(1U << 6)
#define INT_RTO			(1U << 8)
#define INT_RCE			(1U << 6)
#define INT_CC			(1U << 2)
#define INT_RE			(1U << 1)
#define STATUS_CARD_BUSY	(1U << 9)

// 24 MHz / (2 * 30) = 400 kHz identification clock, CCLK_DIV n divides by 2n (11.3.8.2 p.437)
#define CLKDIV_400K		30

static volatile uint8_t *sPio, *sCcu, *sRPio, *sSd;
static thread_call_t sCall;

static inline uint32_t rd(volatile uint8_t *b, uint32_t o) { return *(volatile uint32_t *)(b + o); }
static inline void wr(volatile uint8_t *b, uint32_t o, uint32_t v) { *(volatile uint32_t *)(b + o) = v; }

static volatile uint8_t *
sdio_map(uint64_t phys)
{
	IOMemoryDescriptor *d = IOMemoryDescriptor::withPhysicalAddress(phys, 0x1000, kIODirectionInOut);
	IOMemoryMap *m = d != NULL ? d->map(kIOMapInhibitCache) : NULL;

	if (d != NULL)
		d->release();
	return m != NULL ? (volatile uint8_t *)m->getVirtualAddress() : NULL;
}

static bool
sdio_is_a733(void)
{
	// any node whose compatible starts with allwinner,sun60i, as PDSun60iDVFS does for its THS node
	IORegistryIterator *it = IORegistryIterator::iterateOver(gIODTPlane, kIORegistryIterateRecursively);
	bool found = false;
	IORegistryEntry *e;

	if (it == NULL)
		return false;
	while (!found && (e = it->getNextObject()) != NULL) {
		OSData *c = OSDynamicCast(OSData, e->getProperty("compatible"));

		found = c != NULL && c->getLength() >= 16 &&
		    strncmp((const char *)c->getBytesNoCopy(), "allwinner,sun60i", 16) == 0;
	}
	it->release();
	return found;
}

// UM 11.3.6.1 step 3 (p.423): the change clock command, no command goes out on the bus
static bool
sdio_update_clock(void)
{
	wr(sSd, SD_CMD, CMD_LOAD | CMD_PRG_CLK | CMD_WAIT_PRE_OVER);
	for (int i = 0; i < 100000; i++) {
		if ((rd(sSd, SD_CMD) & CMD_LOAD) == 0)
			return true;
		IODelay(1);
	}
	return false;
}

// UM 11.3.6.1 step 4 (p.423): argument, then index and flags with CMD_LOAD, then poll the raw status
static int
sdio_cmd(uint32_t idx, uint32_t arg, uint32_t flags, uint32_t *resp)
{
	uint32_t st = 0;

	wr(sSd, SD_RINTSTS, 0xffffffffU);
	wr(sSd, SD_CMDARG, arg);
	wr(sSd, SD_CMD, CMD_LOAD | flags | idx);
	for (int i = 0; i < 100000; i++) {
		st = rd(sSd, SD_RINTSTS);
		if (st & (INT_CC | INT_RTO | INT_RE | INT_RCE))
			break;
		IODelay(1);
	}
	if ((st & INT_CC) == 0 || (st & (INT_RTO | INT_RE | INT_RCE)) != 0) {
		IOLog("PDSun60iSDIO: CMD%u arg %08x failed: rintsts %08x status %08x cmd %08x\n", idx, arg, st,
		    rd(sSd, SD_STATUS), rd(sSd, SD_CMD));
		return -1;
	}
	if (resp != NULL)
		*resp = rd(sSd, SD_RESP0);
	return 0;
}

// SDIO 5.1 (p.25) CMD52 argument: R/W [31], function [30:28], RAW [27], register [25:9], data [7:0]
// SDIO 5.2.1 (p.26) R5: flags [15:8], data [7:0]. 0xcb = COM_CRC, ILLEGAL, ERROR, FUNCTION_NUMBER, OUT_OF_RANGE
static int
sdio_read8(uint32_t fn, uint32_t addr, uint8_t *val)
{
	uint32_t r;

	if (sdio_cmd(52, (fn << 28) | ((addr & 0x1ffff) << 9), CMD_RESP_RCV | CMD_CHK_RESP_CRC, &r) != 0)
		return -1;
	if ((r >> 8) & 0xcb) {
		IOLog("PDSun60iSDIO: CMD52 fn %u addr %05x: R5 flags %02x\n", fn, addr, (r >> 8) & 0xff);
		return -1;
	}
	*val = r & 0xff;
	return 0;
}

static int
sdio_read24(uint32_t fn, uint32_t addr, uint32_t *val)
{
	uint8_t b0, b1, b2;

	if (sdio_read8(fn, addr, &b0) || sdio_read8(fn, addr + 1, &b1) || sdio_read8(fn, addr + 2, &b2))
		return -1;
	*val = b0 | (b1 << 8) | (b2 << 16);
	return 0;
}

// SDIO 16.2 (p.61): tuples are code, link, body, the chain ends at code FFh or link FFh.
// SDIO 16.6 (p.63) CISTPL_MANFID 20h: TPLMID_MANF and TPLMID_CARD, 16 bits each, low byte first
static int
sdio_cis_manfid(uint32_t cis, uint16_t *manf, uint16_t *card)
{
	uint8_t code, link, b[4];

	for (int n = 0; n < 64; n++) {
		if (sdio_read8(0, cis, &code))
			return -1;
		if (code == 0xff)
			return -1;
		if (sdio_read8(0, cis + 1, &link))
			return -1;
		if (code == 0x20 && link >= 4) {
			for (int i = 0; i < 4; i++) {
				if (sdio_read8(0, cis + 2 + i, &b[i]))
					return -1;
			}
			*manf = b[0] | (b[1] << 8);
			*card = b[2] | (b[3] << 8);
			return 0;
		}
		if (link == 0xff)
			return -1;
		cis += 2 + link;
	}
	return -1;
}

static void
sdio_probe(thread_call_param_t, thread_call_param_t)
{
	uint32_t v, ocr, rca, cis;
	uint8_t cccr, sdrev, cap;
	uint16_t manf, card;
	unsigned nfn;

	sPio = sdio_map(PIO_BASE);
	sCcu = sdio_map(CCU_BASE);
	sRPio = sdio_map(R_PIO_BASE);
	sSd = sdio_map(SMHC1_BASE);
	if (sPio == NULL || sCcu == NULL || sRPio == NULL || sSd == NULL) {
		IOLog("PDSun60iSDIO: register mapping failed\n");
		return;
	}

	// WL_REG_ON low first so the module starts from reset: PM1 select 0001 = output (PM_CFG0 [7:4])
	wr(sRPio, PM_DAT, rd(sRPio, PM_DAT) & ~(1U << PM1));
	wr(sRPio, PM_CFG0, (rd(sRPio, PM_CFG0) & ~(0xfU << (PM1 * 4))) | (1U << (PM1 * 4)));
	IOLog("PDSun60iSDIO: WL_REG_ON low, PM_CFG0 %08x PM_DAT %08x\n", rd(sRPio, PM_CFG0), rd(sRPio, PM_DAT));
	IOSleep(50);

	// pins: PG0-PG5 function 2 (SDC1), internal pull-ups on CMD and D0-D3 (PG1-PG5) next to SCH's 47K ones
	wr(sPio, PG_CFG0, (rd(sPio, PG_CFG0) & ~0x00ffffffU) | 0x00222222U);
	wr(sPio, PG_PUL0, (rd(sPio, PG_PUL0) & ~0x00000ffcU) | 0x00000554U);

	// UM 11.3.6.1 step 1 (p.423): reset, gate, then the module clock
	wr(sCcu, CCU_SMHC1_BGR, 0);
	IODelay(10);
	wr(sCcu, CCU_SMHC1_BGR, CCU_BGR_GATE);
	wr(sCcu, CCU_SMHC1_CLK, CCU_CLK_GATE);
	IODelay(10);
	wr(sCcu, CCU_SMHC1_BGR, CCU_BGR_GATE | CCU_BGR_RST);
	IODelay(10);
	IOLog("PDSun60iSDIO: PG_CFG0 %08x SMHC1_CLK %08x SMHC1_BGR %08x\n", rd(sPio, PG_CFG0),
	    rd(sCcu, CCU_SMHC1_CLK), rd(sCcu, CCU_SMHC1_BGR));

	// module power on: WL_REG_ON high (SCH sheet 16), then give it time before the first command
	wr(sRPio, PM_DAT, rd(sRPio, PM_DAT) | (1U << PM1));
	IOSleep(200);

	// UM 11.3.6.1 step 2 (p.423): reset controller, FIFO and DMA (bits clear themselves), AHB access for PIO.
	// polling only, so INTMASK stays 0 and INT_ENB off
	wr(sSd, SD_CTRL, CTRL_SOFT_RST | CTRL_FIFO_RST | CTRL_DMA_RST);
	for (int i = 0; i < 1000 && (rd(sSd, SD_CTRL) & 7); i++)
		IODelay(10);
	IOLog("PDSun60iSDIO: SMHC1 CTRL %08x STATUS %08x after reset\n", rd(sSd, SD_CTRL), rd(sSd, SD_STATUS));
	wr(sSd, SD_CTRL, rd(sSd, SD_CTRL) | CTRL_FIFO_AC_AHB);
	wr(sSd, SD_INTMASK, 0);
	wr(sSd, SD_RINTSTS, 0xffffffffU);
	wr(sSd, SD_TMOUT, 0xffffff40U);		// 11.3.8.3 default, maximum data timeout
	wr(sSd, SD_CTYPE, 0);			// 1-bit until the bus width is set in the CCCR

	// UM 11.3.6.1 step 3 (p.423): card clock on at 400 kHz
	wr(sSd, SD_CLKDIV, CLKDIV_400K);
	if (!sdio_update_clock()) {
		IOLog("PDSun60iSDIO: blocker: clock update did not finish, CMD %08x\n", rd(sSd, SD_CMD));
		return;
	}
	wr(sSd, SD_CLKDIV, CLKDIV_CCLK_ENB | CLKDIV_400K);
	if (!sdio_update_clock()) {
		IOLog("PDSun60iSDIO: blocker: clock enable did not finish, CMD %08x\n", rd(sSd, SD_CMD));
		return;
	}

	// PHY 4.2.3: CMD0 with the 74-clock init sequence (SMHC_CMD SEND_INIT_SEQ, 11.3.8.7 p.441)
	sdio_cmd(0, 0, CMD_SEND_INIT_SEQ, NULL);
	IODelay(1000);

	// SDIO 3.1.2 (p.7) and 3.2/3.3 (p.13-14): CMD5 arg 0 reads the OCR, R4 has no CRC.
	// R4: C [31], number of I/O functions [30:28], memory present [27], OCR [23:0]
	if (sdio_cmd(5, 0, CMD_RESP_RCV, &ocr) != 0) {
		IOLog("PDSun60iSDIO: blocker: no R4 to CMD5, the module did not answer\n");
		return;
	}
	IOLog("PDSun60iSDIO: CMD5 R4 %08x\n", ocr);
	// then CMD5 with the 3.2-3.4 V window until C (ready) is set
	v = ocr;
	for (int i = 0; i < 100 && (v & (1U << 31)) == 0; i++) {
		if (sdio_cmd(5, ocr & 0x00300000U, CMD_RESP_RCV, &v) != 0)
			return;
		IOSleep(10);
	}
	if ((v & (1U << 31)) == 0) {
		IOLog("PDSun60iSDIO: blocker: R4 never ready, last %08x\n", v);
		return;
	}
	nfn = (v >> 28) & 7;
	IOLog("PDSun60iSDIO: ready, R4 %08x, %u I/O function(s), memory %s\n", v, nfn, (v & (1U << 27)) ? "yes" : "no");

	// SDIO 3.1.2 (p.7), PHY 4.9.5 R6: CMD3 gives the RCA in [31:16]
	if (sdio_cmd(3, 0, CMD_RESP_RCV | CMD_CHK_RESP_CRC, &rca) != 0)
		return;
	rca >>= 16;
	// PHY 4.7.4 CMD7 selects the card at that RCA, R1b, wait for DAT0 to come back
	if (sdio_cmd(7, rca << 16, CMD_RESP_RCV | CMD_CHK_RESP_CRC, &v) != 0)
		return;
	for (int i = 0; i < 1000 && (rd(sSd, SD_STATUS) & STATUS_CARD_BUSY); i++)
		IODelay(100);
	IOLog("PDSun60iSDIO: RCA %04x selected, R1 %08x\n", rca, v);

	// SDIO 6.9 table 6-1 (p.32-33): 00h CCCR/SDIO revision, 01h SD revision, 08h card capability,
	// 09h-0Bh common CIS pointer
	if (sdio_read8(0, 0x00, &cccr) || sdio_read8(0, 0x01, &sdrev) || sdio_read8(0, 0x08, &cap) ||
	    sdio_read24(0, 0x09, &cis)) {
		IOLog("PDSun60iSDIO: blocker: CCCR read failed\n");
		return;
	}
	IOLog("PDSun60iSDIO: CCCR rev %x SDIO rev %x SD rev %x caps %02x common CIS %06x\n", cccr & 0xf, cccr >> 4,
	    sdrev & 0xf, cap, cis);
	if (sdio_cis_manfid(cis, &manf, &card) != 0) {
		IOLog("PDSun60iSDIO: blocker: no CISTPL_MANFID in the common CIS\n");
		return;
	}
	IOLog("PDSun60iSDIO: vendor %04x device %04x, %u function(s)\n", manf, card, nfn);

	// SDIO 6.10 (p.43): each function's FBR at n * 100h, its CIS pointer at 09h-0Bh
	for (unsigned fn = 1; fn <= nfn; fn++) {
		uint8_t iface;
		if (sdio_read8(0, fn * 0x100, &iface) || sdio_read24(0, fn * 0x100 + 0x09, &cis))
			continue;
		if (sdio_cis_manfid(cis, &manf, &card) == 0)
			IOLog("PDSun60iSDIO: function %u interface %x CIS %06x vendor %04x device %04x\n", fn, iface & 0xf,
			    cis, manf, card);
		else
			IOLog("PDSun60iSDIO: function %u interface %x CIS %06x\n", fn, iface & 0xf, cis);
	}
	IOLog("PDSun60iSDIO: done\n");
}

void
PDSun60iSDIO_start(void)
{
	uint32_t on = 0;

	if (!PE_parse_boot_argn("pdsdio", &on, sizeof(on)) || on == 0 || !sdio_is_a733())
		return;
	sCall = thread_call_allocate(sdio_probe, NULL);
	if (sCall != NULL)
		thread_call_enter(sCall);
}
