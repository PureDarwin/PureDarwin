// PDQcomSMEMService.h - qualcomm shared memory for the x1e80100
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_QCOM_SMEM_SERVICE_H
#define PD_QCOM_SMEM_SERVICE_H

#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>

enum {
	kPDQcomSMEMHostApps = 0,
	kPDQcomSMEMHostAdsp = 2,
	kPDQcomSMEMHostCount = 15,
};

// Only the pages of the partitions that the table of contents lists for the apps host and the
// global partition are ever read. Other pages of the region can abort the reader.
class PDQcomSMEMService : public IOService {
	OSDeclareDefaultStructors(PDQcomSMEMService)

public:
	// a retained service, NULL when it did not appear in time
	static PDQcomSMEMService *copy(uint64_t timeoutNs);

	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	// The item in the partition shared by the apps host and host, else in the global partition.
	// The pointer is device memory: use aligned volatile accesses. size has the padding removed.
	void *getItem(uint32_t host, uint32_t item, uint32_t *size);

private:
	struct Partition {
		uint32_t offset;
		uint32_t size;
		uint32_t cacheline;
		bool valid;
	};

	IOMemoryMap *fMap;
	volatile uint8_t *fBase;
	uint64_t fPhys;
	uint32_t fSize;
	uint8_t fReadable[64];
	Partition fHosts[kPDQcomSMEMHostCount];
	Partition fGlobal;

	void allow(uint32_t offset, uint32_t size);
	bool readable(uint32_t offset, uint32_t size) const;
	uint16_t rd16(uint32_t offset) const;
	uint32_t rd32(uint32_t offset) const;
	bool readTable(void);
	bool addPartition(uint32_t offset, uint32_t size, uint32_t cacheline, uint16_t host0, uint16_t host1,
	    uint32_t index);
	bool find(const Partition &part, uint32_t item, uint32_t *offset, uint32_t *size) const;
	void logItems(const Partition &part, uint32_t host) const;
};

#endif
