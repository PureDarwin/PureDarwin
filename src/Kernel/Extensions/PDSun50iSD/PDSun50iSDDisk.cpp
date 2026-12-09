// PDSun50iSDDisk.cpp - block storage nub for the allwinner h616/h618 sd slot
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MIT

#include "PDSun50iSDDisk.h"

#include <IOKit/IOLib.h>
#include <IOKit/storage/IOStorage.h>

#define super IOBlockStorageDevice
OSDefineMetaClassAndStructors(PDSun50iSDDisk, IOBlockStorageDevice);

bool
PDSun50iSDDisk::initWithController(PDSun50iSD *controller)
{
	if (controller == NULL) {
		return false;
	}
	if (!init(NULL)) {
		return false;
	}

	fController = controller;
	setProperty(kIOBlockStorageDeviceTypeKey, kIOBlockStorageDeviceTypeGeneric);
	setName("sd0");
	setLocation("0");
	return true;
}

void
PDSun50iSDDisk::free(void)
{
	fController = NULL;
	super::free();
}

IOReturn
PDSun50iSDDisk::doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 block,
    UInt64 nblks, IOStorageAttributes *attributes,
    IOStorageCompletion *completion)
{
	(void)attributes;

	// an error return means not started and IOBlockStorageDriver completes the request itself:
	// completing here as well ran its completion twice, the second time on a freed context
	if (fController == NULL || buffer == NULL)
		return kIOReturnBadArgument;

	bool write = (buffer->getDirection() & kIODirectionOut) != 0;

	IOReturn prep = buffer->prepare();
	if (prep != kIOReturnSuccess)
		return prep;

	IOReturn ret = fController->readWrite(write, block, nblks, buffer);
	buffer->complete();

	IOStorage::complete(completion, ret,
	    ret == kIOReturnSuccess ? nblks * fController->blockSize() : 0);
	return kIOReturnSuccess;
}

IOReturn
PDSun50iSDDisk::doSynchronize(UInt64 block, UInt64 nblks,
    IOStorageSynchronizeOptions options)
{
	(void)block;
	(void)nblks;
	(void)options;
	// every transfer completes synchronously against the card
	return kIOReturnSuccess;
}

IOReturn PDSun50iSDDisk::doEjectMedia(void) { return kIOReturnUnsupported; }

IOReturn
PDSun50iSDDisk::doFormatMedia(UInt64 byteCapacity)
{
	(void)byteCapacity;
	return kIOReturnUnsupported;
}

UInt32
PDSun50iSDDisk::doGetFormatCapacities(UInt64 *capacities,
    UInt32 capacitiesMaxCount) const
{
	if (capacities != NULL && capacitiesMaxCount != 0 && fController != NULL) {
		capacities[0] = fController->blockCount() * fController->blockSize();
	}
	return 1;
}

char *PDSun50iSDDisk::getVendorString(void)   { return (char *)"Allwinner"; }
char *PDSun50iSDDisk::getProductString(void)  { return (char *)"SD Card"; }
char *PDSun50iSDDisk::getRevisionString(void) { return (char *)"1.0"; }
char *PDSun50iSDDisk::getAdditionalDeviceInfoString(void) { return (char *)""; }

IOReturn
PDSun50iSDDisk::reportBlockSize(UInt64 *blockSize)
{
	if (blockSize == NULL || fController == NULL) {
		return kIOReturnBadArgument;
	}
	*blockSize = fController->blockSize();
	return kIOReturnSuccess;
}

IOReturn
PDSun50iSDDisk::reportEjectability(bool *isEjectable)
{
	if (isEjectable != NULL) {
		*isEjectable = false;
	}
	return kIOReturnSuccess;
}

IOReturn
PDSun50iSDDisk::reportMaxValidBlock(UInt64 *maxBlock)
{
	if (maxBlock == NULL || fController == NULL) {
		return kIOReturnBadArgument;
	}
	UInt64 blocks = fController->blockCount();
	*maxBlock = blocks ? blocks - 1 : 0;
	return kIOReturnSuccess;
}

IOReturn
PDSun50iSDDisk::reportMediaState(bool *mediaPresent, bool *changedState)
{
	if (mediaPresent != NULL) {
		*mediaPresent = fController != NULL;
	}
	if (changedState != NULL) {
		*changedState = false;
	}
	return kIOReturnSuccess;
}

IOReturn
PDSun50iSDDisk::reportRemovability(bool *isRemovable)
{
	if (isRemovable != NULL) {
		*isRemovable = false;
	}
	return kIOReturnSuccess;
}

IOReturn
PDSun50iSDDisk::reportWriteProtection(bool *isWriteProtected)
{
	if (isWriteProtected != NULL) {
		*isWriteProtected = fController != NULL && fController->isReadOnly();
	}
	return kIOReturnSuccess;
}
