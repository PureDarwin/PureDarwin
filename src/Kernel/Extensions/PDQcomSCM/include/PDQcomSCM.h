// PDQcomSCM.h - qualcomm secure monitor calls
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PD_QCOM_SCM_H
#define PD_QCOM_SCM_H

#include <IOKit/IOService.h>
#include <IOKit/IOLocks.h>
#include <IOKit/IOBufferMemoryDescriptor.h>

enum {
	kPDQcomSCMArgVal = 0,
	kPDQcomSCMArgRO = 1,
	kPDQcomSCMArgRW = 2,
	kPDQcomSCMArgBufVal = 3,
	kPDQcomSCMMaxArgs = 10,
};

// local failures, a status from the secure world is passed through as it came
enum {
	kPDQcomSCMBadArgs = -22,
	kPDQcomSCMNoMemory = -12,
	kPDQcomSCMBusy = -16,
};

// The call is made with the lock held and is repeated while the secure world reports that an
// interrupt stopped it. Arguments past the third go to the secure world through a shared page.
class PDQcomSCM : public IOService {
	OSDeclareDefaultStructors(PDQcomSCM)

public:
	// a retained service, NULL when it did not appear in time
	static PDQcomSCM *copy(uint64_t timeoutNs);

	// function id of a standard SMC64 call
	static constexpr uint32_t
	fid(uint32_t owner, uint32_t svc, uint32_t cmd)
	{
		return 0x40000000u | owner << 24 | svc << 8 | cmd;
	}
	// the type of argument i, to be ORed into the arginfo
	static constexpr uint32_t
	argType(unsigned i, uint32_t type)
	{
		return (type & 3) << (4 + 2 * i);
	}
	static constexpr uint32_t
	argInfo(unsigned count)
	{
		return count & 0xf;
	}

	virtual bool start(IOService *provider) APPLE_KEXT_OVERRIDE;
	virtual void free(void) APPLE_KEXT_OVERRIDE;

	// returns the secure world status, res gets the three result words after it
	int64_t call(uint32_t fid, uint32_t arginfo, const uint64_t *args, unsigned nargs, uint64_t *res);
	unsigned lastResumes(void) const { return fResumes; }

	bool callAvailable(uint32_t fid);

	// peripheral authentication service, 0 on success
	int pasInitImage(uint32_t pas, uint64_t metadataPhys);
	int pasMemSetup(uint32_t pas, uint64_t phys, uint64_t size);
	int pasAuthAndReset(uint32_t pas);

	// hypervisor memory assign, svc 0xc cmd 0x16. The caller builds the arguments
	int64_t hypAssign(const uint64_t *args, unsigned nargs, uint32_t arginfo, uint64_t *res);

	// shared memory bridges. create takes four value arguments and returns the handle
	int shmBridgeEnable(void);
	int shmBridgeCreate(const uint64_t args[4], uint64_t *handle);
	int shmBridgeDelete(uint64_t handle);

private:
	IOLock *fLock;
	IOBufferMemoryDescriptor *fExtra;
	uint64_t fExtraPhys;
	unsigned fResumes;
};

#endif
