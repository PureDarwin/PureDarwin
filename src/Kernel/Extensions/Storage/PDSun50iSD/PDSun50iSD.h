// PDSun50iSD.h - allwinner h616/h618 sd card controller declarations
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT

#ifndef _PUREDARWIN_PDSUN50ISD_H
#define _PUREDARWIN_PDSUN50ISD_H

#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>

// smhc0 on the h616/h618, the orange pi zero 3's micro sd slot
// polled pio through the fifo, sd cards only

class PDSun50iSDDisk;

class PDSun50iSD : public IOService
{
	OSDeclareDefaultStructors(PDSun50iSD)

public:
	IOService *probe(IOService *provider, SInt32 *score) APPLE_KEXT_OVERRIDE;
	bool     start(IOService *provider) APPLE_KEXT_OVERRIDE;
	void     stop(IOService *provider) APPLE_KEXT_OVERRIDE;
	void     free(void) APPLE_KEXT_OVERRIDE;

	// backing for the block storage nub
	IOReturn readWrite(bool write, UInt64 block, UInt64 nblks,
	    IOMemoryDescriptor *buffer);
	UInt64   blockCount(void) const { return fBlockCount; }
	UInt32   blockSize(void) const  { return 512; }
	bool     isReadOnly(void) const { return fReadOnly; }

private:
	IOMemoryMap      *fRegMap;
	IOMemoryMap      *fCcuMap;
	IOMemoryMap      *fPioMap;
	volatile uint8_t *fRegs;
	volatile uint8_t *fCcu;
	volatile uint8_t *fPio;
	IOLock           *fLock;
	uint32_t         *fBounce;
	PDSun50iSDDisk   *fDisk;

	uint32_t fRCA;              // card address, already shifted for the arg
	uint32_t fModClk;           // ccu module clock register value in use
	uint32_t fBusWidth;
	uint64_t fBlockCount;
	bool     fBlockAddressed;   // sdhc and sdxc address in blocks
	bool     fReadOnly;

	uint32_t rd32(uint32_t off) const
	{
		return *(volatile uint32_t *)(fRegs + off);
	}
	void wr32(uint32_t off, uint32_t val) const
	{
		*(volatile uint32_t *)(fRegs + off) = val;
		__asm__ volatile ("dsb sy" ::: "memory");
	}

	bool     mapPhys(uint64_t pa, uint64_t len, IOMemoryMap **map,
	    volatile uint8_t **va);
	void     setupPinsAndBus(void);
	bool     resetController(void);
	bool     updateClock(bool on);
	bool     setClock(uint32_t modClk);
	void     recover(void);
	bool     command(uint32_t idx, uint32_t arg, uint32_t flags,
	    uint32_t *resp, uint32_t nblks = 0);
	bool     appCommand(uint32_t idx, uint32_t arg, uint32_t flags,
	    uint32_t *resp);
	bool     pio(bool write, uint32_t nblks);
	bool     waitDone(uint32_t bits, uint32_t timeoutMs);
	bool     identifyCard(void);
	bool     decodeCSD(const uint32_t *csd);
	IOReturn transferBlocks(bool write, UInt64 block, UInt32 nblks,
	    IOMemoryDescriptor *buffer, UInt64 bufferOffset);
};

#endif
