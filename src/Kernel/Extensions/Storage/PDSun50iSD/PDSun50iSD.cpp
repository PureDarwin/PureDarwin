// PDSun50iSD.cpp - allwinner h616/h618 sd card controller
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT
// register layout and the reset, clock update and command sequences follow FreeBSD's
// aw_mmc (BSD-2-Clause), clock, gate and pin values come from a register dump of the board

#include "PDSun50iSD.h"
#include "PDSun50iSDDisk.h"

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOMemoryDescriptor.h>

#define super IOService
OSDefineMetaClassAndStructors(PDSun50iSD, IOService);

// smhc0, the micro sd slot, smhc1 is the sdio wifi and is left alone
#define kSMHC0Phys		0x04020000ULL

// ccu, h616 manual and the board dump: smhc0 clock at 0x830, gates and resets at 0x84c
#define kCcuPhys		0x03001000ULL
#define kCcuSMHC0Clk		0x830
#define kCcuSMHCBgr		0x84c
#define kCcuBgrGate0		(1u << 0)
#define kCcuBgrReset0		(1u << 16)
// gate, osc24m, /2, /15: 800 khz, 400 khz at the card with the new timing /2 (dump, Linux at ident)
#define kModClkIdent		0x8000010eu
// gate, pll_peri0 2x (1.2 ghz), /24: 50 mhz, 25 mhz at the card (source as in the dump's smhc1 clock)
#define kModClkXfer		0x81000017u

// pio, port f at 5 * 0x24, pf0-pf5 function 2 is smhc0 (dump: port g sits at 6 * 0x24)
#define kPioPhys		0x0300b000ULL
#define kPioPFCfg0		0xb4
#define kPioPFPull0		0xd0

// smhc registers
#define kGCTL			0x00
#define kGCTL_SOFT_RST		(1u << 0)
#define kGCTL_FIFO_RST		(1u << 1)
#define kGCTL_DMA_RST		(1u << 2)
#define kGCTL_RESET		(kGCTL_SOFT_RST | kGCTL_FIFO_RST | kGCTL_DMA_RST)
#define kGCTL_INT_ENB		(1u << 4)
#define kGCTL_DMA_ENB		(1u << 5)
#define kGCTL_FIFO_AHB		(1u << 31)
#define kCKCR			0x04
#define kCKCR_DIV		0xffu
#define kCKCR_ENB		(1u << 16)
#define kCKCR_LOW_POWER		(1u << 17)
#define kCKCR_MASK_DATA0	(1u << 31)
#define kTMOR			0x08
#define kBWDR			0x0c
#define kBWDR_4BIT		1
#define kBKSR			0x10
#define kBYCR			0x14
#define kCMDR			0x18
#define kCMDR_RESP_RCV		(1u << 6)
#define kCMDR_LONG_RESP		(1u << 7)
#define kCMDR_CHK_CRC		(1u << 8)
#define kCMDR_DATA		(1u << 9)
#define kCMDR_WRITE		(1u << 10)
#define kCMDR_AUTO_STOP		(1u << 12)
#define kCMDR_WAIT_PRE		(1u << 13)
#define kCMDR_INIT_SEQ		(1u << 15)
#define kCMDR_PRG_CLK		(1u << 21)
#define kCMDR_LOAD		(1u << 31)
#define kCAGR			0x1c
#define kRESP0			0x20
#define kIMKR			0x30
#define kRISR			0x38
#define kINT_RESP_ERR		(1u << 1)
#define kINT_CMD_DONE		(1u << 2)
#define kINT_DATA_OVER		(1u << 3)
#define kINT_RESP_CRC		(1u << 6)
#define kINT_DATA_CRC		(1u << 7)
#define kINT_RESP_TIMEOUT	(1u << 8)
#define kINT_DATA_TIMEOUT	(1u << 9)
#define kINT_FIFO_RUN		(1u << 11)
#define kINT_HW_LOCKED		(1u << 12)
#define kINT_START_BIT		(1u << 13)
#define kINT_AUTO_STOP		(1u << 14)
#define kINT_END_BIT		(1u << 15)
#define kINT_ERRORS		(kINT_RESP_ERR | kINT_RESP_CRC | kINT_DATA_CRC | \
				 kINT_RESP_TIMEOUT | kINT_DATA_TIMEOUT | kINT_FIFO_RUN | \
				 kINT_HW_LOCKED | kINT_START_BIT | kINT_END_BIT)
#define kSTAR			0x3c
#define kSTAR_FIFO_EMPTY	(1u << 2)
#define kSTAR_FIFO_FULL		(1u << 3)
#define kSTAR_CARD_BUSY		(1u << 9)
#define kSTAR_FSM_BUSY		(1u << 10)
#define kDBGC			0x50
#define kFUNS			0x44
#define kA12A			0x58
#define kNTSR			0x5c
#define kNTSR_NEW_TIMING	(1u << 31)
#define kHWRST			0x78
#define kIDST			0x88
#define kFIFO			0x200

// command flags for command()
#define kRsp			(1u << 0)
#define kRsp136			(1u << 1)
#define kRspCrc			(1u << 2)
#define kRspBusy		(1u << 3)
#define kData			(1u << 4)
#define kDataWrite		(1u << 5)
#define kR1			(kRsp | kRspCrc)
#define kR1b			(kRsp | kRspCrc | kRspBusy)
#define kR2			(kRsp | kRsp136 | kRspCrc)
#define kR3			(kRsp)
#define kR7			(kRsp | kRspCrc)

// sd commands
#define kCMD_GO_IDLE		0
#define kCMD_ALL_SEND_CID	2
#define kCMD_SEND_REL_ADDR	3
#define kCMD_SELECT_CARD	7
#define kCMD_SEND_IF_COND	8
#define kCMD_SEND_CSD		9
#define kCMD_SET_BLOCKLEN	16
#define kCMD_READ_SINGLE	17
#define kCMD_READ_MULTI		18
#define kCMD_WRITE_SINGLE	24
#define kCMD_WRITE_MULTI	25
#define kCMD_APP		55
#define kACMD_SET_BUS_WIDTH	6
#define kACMD_SD_SEND_OP_COND	41

#define kMaxBlocksPerCmd	128

IOService *
PDSun50iSD::probe(IOService *provider, SInt32 *score)
{
	IODeviceMemory *mem = provider->getDeviceMemoryWithIndex(0);
	OSData *reg = OSDynamicCast(OSData, provider->getProperty("reg"));
	uint64_t pa = mem != NULL ? mem->getPhysicalAddress() : 0;

	// no translated window: take the first cell of reg (#address-cells is 1 on the soc bus)
	if (mem == NULL && reg != NULL && reg->getLength() >= 4) {
		// the loader may have stored the cell in host order already
		uint32_t cell = *(const uint32_t *)reg->getBytesNoCopy();
		pa = (cell & 3) == 0 && cell < 0x10000000U ? cell : OSSwapInt32(cell);
	}
	IOLog("PDSun50iSD: probing %s at 0x%llx\n", provider->getName(), pa);
	if (pa != kSMHC0Phys)
		return NULL;
	return super::probe(provider, score);
}

bool
PDSun50iSD::mapPhys(uint64_t pa, uint64_t len, IOMemoryMap **map, volatile uint8_t **va)
{
	IOMemoryDescriptor *desc = IOMemoryDescriptor::withPhysicalAddress(
	    (IOPhysicalAddress)pa, (IOByteCount)len, kIODirectionInOut);

	if (desc == NULL)
		return false;
	*map = desc->map(kIOMapInhibitCache);
	desc->release();
	if (*map == NULL)
		return false;
	*va = (volatile uint8_t *)(*map)->getVirtualAddress();
	return true;
}

bool
PDSun50iSD::start(IOService *provider)
{
	if (!super::start(provider))
		return false;

	fRegMap = provider->mapDeviceMemoryWithIndex(0, kIOMapInhibitCache);
	if (fRegMap != NULL)
		fRegs = (volatile uint8_t *)fRegMap->getVirtualAddress();
	else if (!mapPhys(kSMHC0Phys, 0x1000, &fRegMap, &fRegs)) {
		IOLog("PDSun50iSD: cannot map registers\n");
		return false;
	}
	if (!mapPhys(kCcuPhys, 0x1000, &fCcuMap, &fCcu) ||
	    !mapPhys(kPioPhys, 0x400, &fPioMap, &fPio)) {
		IOLog("PDSun50iSD: cannot map the ccu or pio\n");
		return false;
	}

	fLock = IOLockAlloc();
	fBounce = (uint32_t *)IOMalloc(kMaxBlocksPerCmd * 512);
	if (fLock == NULL || fBounce == NULL)
		return false;

	fReadOnly = false;
	fBusWidth = 0;
	fModClk = kModClkIdent;

	setupPinsAndBus();
	if (!resetController() || !setClock(kModClkIdent) || !identifyCard()) {
		IOLog("PDSun50iSD: no usable card\n");
		return false;
	}

	IOLog("PDSun50iSD: %llu blocks of 512 bytes (%llu MB), %s addressing, %s bus\n",
	    fBlockCount, (fBlockCount * 512) / (1024 * 1024),
	    fBlockAddressed ? "block" : "byte", fBusWidth ? "4 bit" : "1 bit");

	fDisk = new PDSun50iSDDisk;
	if (fDisk == NULL || !fDisk->initWithController(this)) {
		OSSafeReleaseNULL(fDisk);
		return false;
	}
	if (!fDisk->attach(this)) {
		OSSafeReleaseNULL(fDisk);
		return false;
	}
	fDisk->registerService();

	registerService();
	return true;
}

void
PDSun50iSD::stop(IOService *provider)
{
	if (fDisk != NULL) {
		fDisk->detach(this);
		OSSafeReleaseNULL(fDisk);
	}
	super::stop(provider);
}

void
PDSun50iSD::free(void)
{
	if (fBounce != NULL) {
		IOFree(fBounce, kMaxBlocksPerCmd * 512);
		fBounce = NULL;
	}
	if (fLock != NULL) {
		IOLockFree(fLock);
		fLock = NULL;
	}
	OSSafeReleaseNULL(fPioMap);
	OSSafeReleaseNULL(fCcuMap);
	OSSafeReleaseNULL(fRegMap);
	super::free();
}

// u-boot may leave all of this set up, setting it again is harmless
void
PDSun50iSD::setupPinsAndBus(void)
{
	volatile uint32_t *bgr = (volatile uint32_t *)(fCcu + kCcuSMHCBgr);
	volatile uint32_t *cfg = (volatile uint32_t *)(fPio + kPioPFCfg0);
	volatile uint32_t *pull = (volatile uint32_t *)(fPio + kPioPFPull0);

	*cfg = (*cfg & ~0x00ffffffu) | 0x00222222u;
	// pull-ups on clk, cmd and dat0-3, two bits per pin
	*pull = (*pull & ~0xfffu) | 0x555u;

	*bgr |= kCcuBgrGate0;
	__asm__ volatile ("dsb sy" ::: "memory");
	IODelay(10);
	*bgr |= kCcuBgrReset0;
	__asm__ volatile ("dsb sy" ::: "memory");
	IODelay(10);
}

bool
PDSun50iSD::resetController(void)
{
	int i;

	wr32(kGCTL, rd32(kGCTL) | kGCTL_RESET);
	for (i = 0; i < 1000; i++) {
		if ((rd32(kGCTL) & kGCTL_RESET) == 0)
			break;
		IODelay(100);
	}
	if (i == 1000) {
		IOLog("PDSun50iSD: controller reset timed out\n");
		return false;
	}
	// card hardware reset pulse, FreeBSD needs it on the h616
	wr32(kHWRST, 0);
	wr32(kHWRST, 1);

	wr32(kTMOR, 0xffffffffu);
	wr32(kIMKR, 0);
	wr32(kRISR, 0xffffffffu);
	wr32(kDBGC, 0xdeb);
	wr32(kFUNS, 0xceaa0000u);
	wr32(kIDST, 0xffffffffu);
	// polled, the cpu reads and writes the fifo itself
	wr32(kGCTL, (rd32(kGCTL) & ~(kGCTL_INT_ENB | kGCTL_DMA_ENB)) | kGCTL_FIFO_AHB);
	wr32(kNTSR, rd32(kNTSR) | kNTSR_NEW_TIMING);
	wr32(kBWDR, fBusWidth);
	return true;
}

// the card clock only changes after the controller loads it with a clock-only command
bool
PDSun50iSD::updateClock(bool on)
{
	uint32_t ck = rd32(kCKCR) & ~(kCKCR_ENB | kCKCR_LOW_POWER | kCKCR_MASK_DATA0);

	if (on)
		ck |= kCKCR_ENB;
	wr32(kCKCR, ck);
	wr32(kCMDR, kCMDR_LOAD | kCMDR_PRG_CLK | kCMDR_WAIT_PRE);
	for (int i = 0; i < 100000; i++) {
		if ((rd32(kCMDR) & kCMDR_LOAD) == 0) {
			wr32(kRISR, 0xffffffffu);
			return true;
		}
		IODelay(10);
	}
	wr32(kRISR, 0xffffffffu);
	IOLog("PDSun50iSD: clock update timed out\n");
	return false;
}

bool
PDSun50iSD::setClock(uint32_t modClk)
{
	if (!updateClock(false))
		return false;
	wr32(kCKCR, rd32(kCKCR) & ~kCKCR_DIV);
	*(volatile uint32_t *)(fCcu + kCcuSMHC0Clk) = modClk;
	__asm__ volatile ("dsb sy" ::: "memory");
	IODelay(100);
	fModClk = modClk;
	return updateClock(true);
}

void
PDSun50iSD::recover(void)
{
	if (resetController())
		setClock(fModClk);
}

bool
PDSun50iSD::waitDone(uint32_t bits, uint32_t timeoutMs)
{
	for (uint32_t us = 0; us < timeoutMs * 1000; us += 10) {
		uint32_t st = rd32(kRISR);
		if (st & kINT_ERRORS)
			return false;
		if ((st & bits) == bits)
			return true;
		IODelay(10);
	}
	return false;
}

// 128 words per 512 byte block through the fifo, polled on the fifo level
bool
PDSun50iSD::pio(bool write, uint32_t nblks)
{
	uint32_t *p = fBounce;
	uint32_t words = nblks * 128;
	uint32_t wait = write ? kSTAR_FIFO_FULL : kSTAR_FIFO_EMPTY;

	for (uint32_t w = 0; w < words; w++) {
		uint32_t spins = 0;
		while (rd32(kSTAR) & wait) {
			if ((rd32(kRISR) & kINT_ERRORS) || ++spins > 1000000)
				return false;
			IODelay(1);
		}
		if (write)
			*(volatile uint32_t *)(fRegs + kFIFO) = *p++;
		else
			*p++ = *(volatile uint32_t *)(fRegs + kFIFO);
	}
	return true;
}

bool
PDSun50iSD::command(uint32_t idx, uint32_t arg, uint32_t flags, uint32_t *resp,
    uint32_t nblks)
{
	uint32_t cmd = kCMDR_LOAD | kCMDR_WAIT_PRE | idx;
	bool ok;

	if (idx == kCMD_GO_IDLE)
		cmd |= kCMDR_INIT_SEQ;
	if (flags & kRsp)
		cmd |= kCMDR_RESP_RCV;
	if (flags & kRsp136)
		cmd |= kCMDR_LONG_RESP;
	if (flags & kRspCrc)
		cmd |= kCMDR_CHK_CRC;

	for (int i = 0; (rd32(kSTAR) & (kSTAR_FSM_BUSY | kSTAR_CARD_BUSY)) != 0; i++) {
		// a held state machine does not clear with more waiting
		if (i > 1000) {
			IOLog("PDSun50iSD: cmd%u stuck behind status %08x\n", idx, rd32(kSTAR));
			recover();
			return false;
		}
		IODelay(10);
	}

	if (flags & kData) {
		cmd |= kCMDR_DATA;
		if (flags & kDataWrite)
			cmd |= kCMDR_WRITE;
		if (nblks > 1)
			cmd |= kCMDR_AUTO_STOP;
		wr32(kGCTL, rd32(kGCTL) | kGCTL_FIFO_RST);
		wr32(kBKSR, 512);
		wr32(kBYCR, nblks * 512);
	}
	wr32(kA12A, (cmd & kCMDR_AUTO_STOP) ? 0 : 0xffff);
	wr32(kRISR, 0xffffffffu);
	wr32(kCAGR, arg);
	wr32(kCMDR, cmd);

	ok = waitDone(kINT_CMD_DONE, 1000);
	if (ok && resp != NULL) {
		if (flags & kRsp136) {
			// resp[0] holds bits 127:96
			resp[0] = rd32(kRESP0 + 12);
			resp[1] = rd32(kRESP0 + 8);
			resp[2] = rd32(kRESP0 + 4);
			resp[3] = rd32(kRESP0);
		} else {
			resp[0] = rd32(kRESP0);
		}
	}
	if (ok && (flags & kData)) {
		ok = pio(flags & kDataWrite, nblks);
		if (ok)
			ok = waitDone(nblks > 1 ? kINT_AUTO_STOP : kINT_DATA_OVER, 2000);
	}
	// the card holds dat0 low while busy, after r1b and while programming a write
	if (ok && (flags & (kRspBusy | kDataWrite))) {
		int ms = 0;
		while ((rd32(kSTAR) & kSTAR_CARD_BUSY) && ms++ < 2000)
			IODelay(1000);
		ok = ms < 2000;
	}

	if (!ok) {
		if (idx != kCMD_SEND_IF_COND)
			IOLog("PDSun50iSD: cmd%u arg %08x failed risr %08x status %08x\n",
			    idx, arg, rd32(kRISR), rd32(kSTAR));
		recover();
	}
	wr32(kRISR, 0xffffffffu);
	return ok;
}

bool
PDSun50iSD::appCommand(uint32_t idx, uint32_t arg, uint32_t flags, uint32_t *resp)
{
	uint32_t r[4];

	if (!command(kCMD_APP, fRCA, kR1, r))
		return false;
	return command(idx, arg, flags, resp);
}

// csd[0] holds bits 127:96, positions below follow the sd physical layer spec
bool
PDSun50iSD::decodeCSD(const uint32_t *csd)
{
	uint32_t structure = csd[0] >> 30;

	if (structure == 1) {
		uint32_t csize = ((csd[1] & 0x3f) << 16) | (csd[2] >> 16);
		fBlockCount = ((uint64_t)csize + 1) * 1024;
	} else if (structure == 0) {
		uint32_t csize = ((csd[1] & 0x3ff) << 2) | (csd[2] >> 30);
		uint32_t mult = (csd[2] >> 15) & 0x7;
		uint32_t readbl = (csd[1] >> 16) & 0xf;
		fBlockCount = (((uint64_t)csize + 1) << (mult + 2) << readbl) / 512;
	} else {
		IOLog("PDSun50iSD: unknown csd structure %u\n", structure);
		return false;
	}
	return fBlockCount != 0;
}

bool
PDSun50iSD::identifyCard(void)
{
	uint32_t resp[4], ocr = 0;
	bool v2, ready = false;

	fRCA = 0;
	command(kCMD_GO_IDLE, 0, 0, NULL);
	IODelay(2000);

	// only sd 2.0 and later echo the check pattern, those may be high capacity
	v2 = command(kCMD_SEND_IF_COND, 0x1aa, kR7, resp) && (resp[0] & 0xfff) == 0x1aa;

	for (int i = 0; i < 1000; i++) {
		uint32_t arg = 0x00ff8000u | (v2 ? (1u << 30) : 0u);
		if (!appCommand(kACMD_SD_SEND_OP_COND, arg, kR3, resp))
			return false;
		ocr = resp[0];
		if (ocr & (1u << 31)) {
			ready = true;
			break;
		}
		IOSleep(10);
	}
	if (!ready) {
		IOLog("PDSun50iSD: card never left initialisation\n");
		return false;
	}
	fBlockAddressed = (ocr & (1u << 30)) != 0;

	if (!command(kCMD_ALL_SEND_CID, 0, kR2, resp))
		return false;
	if (!command(kCMD_SEND_REL_ADDR, 0, kR1, resp))
		return false;
	fRCA = resp[0] & 0xffff0000u;

	if (!command(kCMD_SEND_CSD, fRCA, kR2, resp) || !decodeCSD(resp))
		return false;
	if (!command(kCMD_SELECT_CARD, fRCA, kR1b, resp))
		return false;

	if (appCommand(kACMD_SET_BUS_WIDTH, 2, kR1, resp)) {
		fBusWidth = kBWDR_4BIT;
		wr32(kBWDR, fBusWidth);
	}
	if (!command(kCMD_SET_BLOCKLEN, 512, kR1, resp))
		return false;

	return setClock(kModClkXfer);
}

IOReturn
PDSun50iSD::transferBlocks(bool write, UInt64 block, UInt32 nblks,
    IOMemoryDescriptor *buffer, UInt64 bufferOffset)
{
	uint32_t idx, arg, resp[4];
	IOByteCount bytes = (IOByteCount)nblks * 512;

	if (write) {
		idx = nblks > 1 ? kCMD_WRITE_MULTI : kCMD_WRITE_SINGLE;
		if (buffer->readBytes(bufferOffset, fBounce, bytes) != bytes)
			return kIOReturnIOError;
	} else {
		idx = nblks > 1 ? kCMD_READ_MULTI : kCMD_READ_SINGLE;
	}
	arg = fBlockAddressed ? (uint32_t)block : (uint32_t)(block * 512);

	if (!command(idx, arg, kR1 | kData | (write ? kDataWrite : 0), resp, nblks))
		return kIOReturnIOError;

	if (!write && buffer->writeBytes(bufferOffset, fBounce, bytes) != bytes)
		return kIOReturnIOError;
	return kIOReturnSuccess;
}

IOReturn
PDSun50iSD::readWrite(bool write, UInt64 block, UInt64 nblks,
    IOMemoryDescriptor *buffer)
{
	IOReturn ret = kIOReturnSuccess;
	UInt64 done = 0;

	if (fRegs == NULL || buffer == NULL)
		return kIOReturnNoDevice;
	if (write && fReadOnly)
		return kIOReturnNotWritable;
	if (block + nblks > fBlockCount)
		return kIOReturnBadArgument;

	IOLockLock(fLock);
	while (done < nblks) {
		UInt32 chunk = (UInt32)IOMin(nblks - done, (UInt64)kMaxBlocksPerCmd);

		ret = transferBlocks(write, block + done, chunk, buffer, done * 512);
		if (ret != kIOReturnSuccess) {
			IOLog("PDSun50iSD: %s failed at block %llu\n",
			    write ? "write" : "read", block + done);
			break;
		}
		done += chunk;
	}
	IOLockUnlock(fLock);
	return ret;
}
