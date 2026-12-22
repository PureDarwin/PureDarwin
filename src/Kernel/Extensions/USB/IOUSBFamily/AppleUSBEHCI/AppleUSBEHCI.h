// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
#ifndef _IOKIT_AppleUSBEHCI_H
#define _IOKIT_AppleUSBEHCI_H

#include <IOKit/IOService.h>
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IODMACommand.h>
#include <IOKit/pci/IOPCIDevice.h>
#include <IOKit/usb/IOUSBCommand.h>
#include <IOKit/usb/IOUSBControllerV3.h>
#include <IOKit/usb/IOUSBDevice.h>

#include "USBEHCI.h"

typedef struct EHCIGeneralTransferDescriptor
    *EHCIGeneralTransferDescriptorPtr;
typedef struct EHCIIsochTransferDescriptor
    *EHCIIsochTransferDescriptorPtr;
typedef struct EHCISplitIsochTransferDescriptor
    *EHCISplitIsochTransferDescriptorPtr;

struct EHCIGeneralTransferDescriptor
{
    EHCIGeneralTransferDescriptorSharedPtr pShared;
    IOPhysicalAddress pPhysical;
    EHCIGeneralTransferDescriptorPtr pLogicalNext;
    IOUSBCommand *command;
};

struct EHCIIsochTransferDescriptor
{
    EHCIIsochTransferDescriptorSharedPtr pShared;
    IOPhysicalAddress pPhysical;
};

struct EHCISplitIsochTransferDescriptor
{
    EHCISplitIsochTransferDescriptorSharedPtr pShared;
    IOPhysicalAddress pPhysical;
};

// allocation state of a USB address on this controller
enum {
    kEHCIAddrFree     = 0,
    kEHCIAddrReserved = 1,
    kEHCIAddrLive     = 2,
};

class AppleUSBEHCI : public IOUSBControllerV3
{
    OSDeclareDefaultStructors(AppleUSBEHCI)

public:
    virtual bool init(OSDictionary *propTable);
    virtual bool start(IOService *provider);
    virtual void stop(IOService *provider);
    virtual void free();

    virtual IOReturn UIMOpenPipe(USBDeviceAddress address, UInt8 speed, Endpoint *endpoint);
    virtual IOReturn UIMClosePipe(USBDeviceAddress address, Endpoint *endpoint);
    virtual IOReturn UIMAbortPipe(USBDeviceAddress address, Endpoint *endpoint);
    virtual IOReturn UIMClearPipeStall(USBDeviceAddress address, Endpoint *endpoint);
    virtual IOReturn UIMDeviceRequest(IOUSBDevRequest *request, USBDeviceAddress address);
    virtual IOReturn UIMReadWrite(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                                  Endpoint *endpoint, bool isWrite, UInt32 length, UInt32 *done);

    virtual IOReturn UIMInitialize(IOService *provider);
    virtual IOReturn UIMFinalize();
    virtual IOReturn UIMCreateControlEndpoint(UInt8 functionNumber,
                                             UInt8 endpointNumber,
                                             UInt16 maxPacketSize,
                                             UInt8 speed,
                                             USBDeviceAddress highSpeedHub,
                                             int highSpeedPort);
    virtual IOReturn UIMCreateBulkEndpoint(UInt8 functionNumber,
                                          UInt8 endpointNumber,
                                          UInt8 direction,
                                          UInt8 speed,
                                          UInt16 maxPacketSize,
                                          USBDeviceAddress highSpeedHub,
                                          int highSpeedPort);
    virtual IOReturn UIMCreateInterruptEndpoint(short functionAddress,
                                               short endpointNumber,
                                               UInt8 direction,
                                               short speed,
                                               UInt16 maxPacketSize,
                                               short pollingRate,
                                               USBDeviceAddress highSpeedHub,
                                               int highSpeedPort);
    virtual IOReturn UIMCreateIsochEndpoint(short functionAddress,
                                           short endpointNumber,
                                           UInt32 maxPacketSize,
                                           UInt8 direction,
                                           USBDeviceAddress highSpeedHub,
                                           int highSpeedPort);
    virtual UInt32 GetBandwidthAvailable();
    virtual UInt64 GetFrameNumber();
    virtual UInt32 GetFrameNumber32();
    virtual IOReturn GetFrameNumberWithTime(UInt64 *frameNumber, AbsoluteTime *theTime);
    static IOReturn GatedGetFrameNumberWithTime(OSObject *owner, void *arg0,
                                                void *arg1, void *arg2, void *arg3);
    virtual IODMACommand *GetNewDMACommand();

    virtual IOReturn ResetControllerState();
    virtual IOReturn RestartControllerFromReset();
    virtual IOReturn SaveControllerStateForSleep();
    virtual IOReturn RestoreControllerStateFromSleep();
    virtual IOReturn DozeController();
    virtual IOReturn WakeControllerFromDoze();
    virtual IOReturn UIMEnableAddressEndpoints(USBDeviceAddress address, bool enable);
    virtual IOReturn UIMEnableAllEndpoints(bool enable);
    virtual IOReturn EnableInterruptsFromController(bool enable);

    IOReturn DeallocateITD(EHCIIsochTransferDescriptorPtr descriptor);
    IOReturn DeallocateSITD(EHCISplitIsochTransferDescriptorPtr descriptor);

protected:
    IOPCIDevice *_device;
    IOMemoryDescriptor *_barDesc;
    IOMemoryMap *_deviceBase;
    // platform controllers on arm socs do not snoop the cpu caches
    bool _dmaCoherent;
    IOMemoryMap *_asyncQHMap;
    IOMemoryMap *_qTDMap;
    IOMemoryMap *_periodicListMap;
    IOMemoryMap *_intrQHMap;
    IOMemoryMap *_intrTDMap;
    volatile UInt8 *_capRegs;
    volatile UInt8 *_opRegs;
    UInt64 _frameNumber;
    UInt32 _bandwidthAvailable;
    UInt8 _capLength;
    UInt8 _rootHubPorts;
    // HCCPARAMS, kept because bit 0 decides whether CTRLDSSEGMENT is live.
    UInt32 _hccParams;
    bool _uimInitialized;
    IOBufferMemoryDescriptor *_asyncQHMem;
    EHCIAsyncQueueHeadPtr _asyncQH;
    USBPhysicalAddress32 _asyncQHPhys;
    IOBufferMemoryDescriptor *_qTDMem;
    EHCIGeneralTransferDescriptorSharedPtr _qTDPool;
    USBPhysicalAddress32 _qTDPoolPhys;
    IOBufferMemoryDescriptor *_periodicListMem;
    volatile USBPhysicalAddress32 *_periodicList;
    USBPhysicalAddress32 _periodicListPhys;
    IOBufferMemoryDescriptor *_intrQHMem;
    EHCIQueueHeadSharedPtr _intrQH;
    USBPhysicalAddress32 _intrQHPhys;
    IOBufferMemoryDescriptor *_intrTDMem;
    EHCIGeneralTransferDescriptorSharedPtr _intrTDPool;
    USBPhysicalAddress32 _intrTDPoolPhys;
    // address of the device on each root port, 0 when none
    UInt8 _portAddress[16];
    UInt8 _addrMaxPacket[128];
    // per address: kUSBDeviceSpeed*, and for a full- or low-speed device the high-speed hub whose
    // transaction translator carries its split transactions. Address 0 holds the device being addressed
    UInt8 _addrSpeed[128];
    UInt8 _addrTTHub[128];
    UInt8 _addrTTPort[128];
    // per address: kEHCIAddr* allocation state, the published device (retained), and the hub and
    // port it hangs off, hub 0 meaning a root port. _hubPortCount is non-zero once a hub is set up
    UInt8 _addrState[128];
    IOUSBDevice *_addrDevice[128];
    UInt8 _addrParent[128];
    UInt8 _addrParentPort[128];
    UInt8 _hubPortCount[128];
    UInt8 _hubPowerGoodMs[128];
    // enumeration attempts left on a hub port whose device failed to enumerate, refilled on a connect change
    UInt8 _hubPortRetries[128][16];
    UInt8 _intrDataToggle[128][16];
    // Bulk IN and OUT with the same endpoint number are distinct endpoints with
    // independent toggles, so the direction is part of the key.
    UInt8 _bulkDataToggle[128][16][2];
    // pdehcitrace=1 logs every bulk transfer
    UInt32 _bulkTrace;
    IOLock *_transferLock;
    // control and bulk callers waiting for _transferLock, interrupt polling yields to them
    volatile SInt32 _asyncWaiters;
    IODMACommand *_bulkDMA;
    UInt8 _nextAddress;
    bool _enumRunning;

    UInt8 capRead8(UInt32 offset);
    UInt16 capRead16(UInt32 offset);
    UInt32 capRead32(UInt32 offset);
    UInt32 opRead32(UInt32 offset);
    void opWrite32(UInt32 offset, UInt32 value);
    bool mapEHCIRegisters(IOPCIDevice *provider);
    bool mapPlatformRegisters(IOService *provider);
    void claimBIOSOwnership(void);
    bool haltController(void);
    bool resetController(void);
    bool setupAsyncSchedule(void);
    bool setupPeriodicSchedule(void);
    bool runController(bool run);
    bool enableAsyncSchedule(bool enable);
    bool enablePeriodicSchedule(bool enable);
    EHCIGeneralTransferDescriptorSharedPtr qTDAt(UInt32 index);
    USBPhysicalAddress32 qTDPhys(UInt32 index);
    void setQTDBuffer(EHCIGeneralTransferDescriptorSharedPtr qtd,
                      USBPhysicalAddress32 phys, UInt32 length);
    void fillQTD(EHCIGeneralTransferDescriptorSharedPtr qtd,
                 USBPhysicalAddress32 next, UInt32 pid, UInt32 dataToggle,
                 USBPhysicalAddress32 buffer, UInt32 length, bool interruptOnComplete);
    IOReturn waitForQTD(EHCIGeneralTransferDescriptorSharedPtr qtd,
                        UInt32 timeoutMs);
    IOReturn controlTransfer(USBDeviceAddress address, IOUSBDevRequest *request);
    IOReturn interruptTransfer(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                               Endpoint *endpoint, UInt32 length, UInt32 *done);
    IOReturn bulkTransfer(IOMemoryDescriptor *buffer, USBDeviceAddress address,
                          Endpoint *endpoint, bool isWrite, UInt32 length, UInt32 *done);
    bool buildDirectChain(IOMemoryDescriptor *buffer, UInt32 length, UInt32 maxPacket, bool isWrite,
                          UInt32 *tdIndex, UInt32 *tdLength, UInt32 *tdCount);
    IOReturn waitForBulkChain(const UInt32 *tdIndex, const UInt32 *tdLength,
                              UInt32 count, UInt32 timeoutMs, UInt32 *movedOut);
    static void enumThreadEntry(void *arg, wait_result_t);
    void enumThreadLoop(void);
    void enumeratePort(UInt32 port);
    IOUSBDevice *addressAndPublishDevice(const char *where, UInt32 port,
                                         UInt8 parentHub, UInt8 *outDeviceClass);
    void enumerateHub(USBDeviceAddress hubAddr);
    bool enumerateHubPort(USBDeviceAddress hubAddr, UInt8 port);
    IOReturn hubPortRequest(USBDeviceAddress hubAddr, UInt8 request, UInt16 feature, UInt8 port);
    bool hubPortStatus(USBDeviceAddress hubAddr, UInt8 port, UInt16 *status, UInt16 *change);
    void pollHubPorts(USBDeviceAddress hubAddr);
    UInt8 allocAddress(void);
    UInt8 childOnHubPort(UInt8 hubAddr, UInt8 port);
    void removeDevice(UInt8 address);
    UInt32 qhSpeedCaps(USBDeviceAddress address, bool control);
    UInt32 qhSplitCaps(USBDeviceAddress address, bool periodic);
    UInt32 portRead32(UInt32 port);
    void portWrite32(UInt32 port, UInt32 value);
    void releaseAsyncSchedule(void);
    void releasePeriodicSchedule(void);
    void releaseHardwareResources(void);
};

#endif
