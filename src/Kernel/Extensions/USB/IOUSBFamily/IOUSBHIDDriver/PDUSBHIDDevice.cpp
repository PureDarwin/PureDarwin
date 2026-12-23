#include "PDUSBHIDDevice.h"
#include "PDHIDEventQueue.h"
#include "IOHIDInterface.h"
#include "IOHIDElement.h"
#include "IOHIDUsageTables.h"

#include <IOKit/IOLib.h>
#include <IOKit/usb/IOUSBDevice.h>
#include <kern/thread.h>

#define super IOHIDDevice
OSDefineMetaClassAndStructors(PDUSBHIDDevice, IOHIDDevice);

// PureDarwin's IOUSBFamily leaves GetDevice/GetInterfaceNumber/GetLocationID unimplemented
// (the kernel collection binds them to panic): read what the nubs publish instead
static UInt32
pdNumberProperty(const IORegistryEntry *entry, const char *key)
{
	OSNumber *n = entry ? OSDynamicCast(OSNumber, entry->getProperty(key)) : NULL;

	return n ? n->unsigned32BitValue() : 0;
}

enum {
	kHIDDescriptorReport = 0x22,
	kHIDRequestGetReport = 0x01,
	kHIDRequestSetReport = 0x09,
	kHIDRequestSetIdle = 0x0a,
	kHIDRequestSetProtocol = 0x0b,
	kHIDMaxReportDescriptor = 4096,
};

// HID 1.11: a six-byte header followed by bNumDescriptors three-byte entries.
static inline uint16_t
pdUSBHIDReportDescriptorLength(const uint8_t *bytes, size_t length)
{
    if (!bytes || length < 6 || bytes[1] != 0x21 || bytes[0] < 6 || bytes[0] > length)
        return 0;
    size_t end = bytes[0];
    if ((size_t)bytes[5] > (end - 6) / 3)
        return 0;
    for (size_t i = 0; i < bytes[5]; ++i) {
        size_t off = 6 + 3 * i;
        if (bytes[off] == 0x22)
            return (uint16_t)(bytes[off + 1] | ((uint16_t)bytes[off + 2] << 8));
    }
    return 0;
}

// walks the short items of a report descriptor (HID 1.11 section 6.2.2.2) for a Report ID or the LED page
static bool
pdReportDescriptorHasIDsOrLEDs(const UInt8 *d, size_t len)
{
	size_t i = 0;

	while (i < len) {
		UInt8 prefix = d[i];
		size_t size = (prefix & 3) == 3 ? 4 : (prefix & 3);

		if (prefix == 0xfe) {
			if (i + 1 >= len) break;
			i += 3 + d[i + 1];
			continue;
		}
		if ((prefix & 0xfc) == 0x84) return true;
		if ((prefix & 0xfc) == 0x04 && size && i + 1 < len && d[i + 1] == 0x08 &&
		    (size == 1 || (i + 2 < len && d[i + 2] == 0)))
			return true;
		i += 1 + size;
	}
	return false;
}

IOReturn
PDUSBHIDDevice::classRequest(bool in, UInt8 request, UInt16 value, void *data, UInt16 length, UInt32 *done)
{
	IOUSBDevRequest req;
	IOReturn kr;

	bzero(&req, sizeof(req));
	req.bmRequestType = in ? 0xa1 : 0x21;	// class, interface
	req.bRequest = request;
	req.wValue = value;
	req.wIndex = (UInt16)pdNumberProperty(fInterface, "bInterfaceNumber");
	req.wLength = length;
	req.pData = data;
	kr = fInterface->DeviceRequest(&req);
	if (done != NULL) {
		*done = req.wLenDone;
	}
	return kr;
}

bool
PDUSBHIDDevice::handleStart(IOService *provider)
{
    IOUSBFindEndpointRequest pipeReq;
    IOUSBDevRequest req;
    uint8_t hid[255];
    UInt16 requested = kHIDMaxReportDescriptor;
    void *buf = NULL;
    thread_t th;
    IOUSBInterface *interface = OSDynamicCast(IOUSBInterface, provider);

    if (!super::handleStart(provider)) return false;
    setProperty("HIDDefaultBehavior", kOSBooleanTrue);
    if (!interface || !interface->open(this)) {
        IOLog("PDUSBHIDDevice: cannot open the interface\n");
        return false;
    }
    fInterface = interface;
    fInterface->retain();

    // a boot interface may have been left in boot protocol by firmware. The
    // report descriptor describes report protocol, including report IDs/NKRO.
    if (pdNumberProperty(fInterface, "bInterfaceSubClass") == 1 &&
        classRequest(false, kHIDRequestSetProtocol, 1, NULL, 0, NULL) != kIOReturnSuccess) {
        IOLog("PDUSBHIDDevice: cannot select report protocol\n");
        goto fail;
    }
    bzero(&req, sizeof(req));
    bzero(hid, sizeof(hid));
    req.bmRequestType = 0x81;
    req.bRequest = 6;
    req.wValue = 0x21 << 8;
    req.wIndex = (UInt16)pdNumberProperty(fInterface, "bInterfaceNumber");
    req.wLength = 9;
    req.pData = hid;
    if (fInterface->DeviceRequest(&req) == kIOReturnSuccess && req.wLenDone >= 6) {
        if (hid[0] > req.wLenDone) {
            req.wLength = hid[0];
            req.wLenDone = 0;
            if (fInterface->DeviceRequest(&req) != kIOReturnSuccess)
                goto fail;
        }
        requested = pdUSBHIDReportDescriptorLength(hid, req.wLenDone);
        if (!requested || requested > kHIDMaxReportDescriptor)
            goto fail;
    }
    // QEMU devices may not implement GET_DESCRIPTOR(HID). The controller's
    // actual short-transfer length still bounds this fallback report read.
    buf = IOMalloc(requested);
    if (!buf) goto fail;
    bzero(buf, requested);
    bzero(&req, sizeof(req));
    req.bmRequestType = 0x81;
    req.bRequest = 6;
    req.wValue = kHIDDescriptorReport << 8;
    req.wIndex = (UInt16)pdNumberProperty(fInterface, "bInterfaceNumber");
    req.wLength = requested;
    req.pData = buf;
    if (fInterface->DeviceRequest(&req) != kIOReturnSuccess ||
        !req.wLenDone || req.wLenDone > requested) {
        IOLog("PDUSBHIDDevice: no valid report descriptor\n");
        goto fail;
    }
    fDescriptor = OSData::withBytes(buf, req.wLenDone);
    IOFree(buf, requested);
    buf = NULL;
    if (!fDescriptor) goto fail;

    bzero(&pipeReq, sizeof(pipeReq));
    pipeReq.type = kUSBInterrupt;
    pipeReq.direction = kUSBIn;
    fInPipe = fInterface->FindNextPipe(NULL, &pipeReq, true);
    if (!fInPipe) {
        IOLog("PDUSBHIDDevice: no interrupt-IN pipe\n");
        goto fail;
    }
    fMaxPacket = (fInPipe->GetMaxPacketSize() & 0x7ff) *
        (1 + ((fInPipe->GetMaxPacketSize() >> 11) & 3));
    if (!fMaxPacket || fMaxPacket > 3072) goto fail;
    fReadBuffer = IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task, kIODirectionIn, fMaxPacket);
    if (!fReadBuffer) goto fail;

    classRequest(false, kHIDRequestSetIdle, 0, NULL, 0, NULL);

    // IOHIDEventDriver drives the LEDs a descriptor declares. A boot keyboard that declares none
    // still takes the one-byte LED output report of HID 1.11 appendix B.1
    if (pdNumberProperty(fInterface, "bInterfaceSubClass") == 1 &&
        pdNumberProperty(fInterface, "bInterfaceProtocol") == 1 &&
        !pdReportDescriptorHasIDsOrLEDs((const UInt8 *)fDescriptor->getBytesNoCopy(), fDescriptor->getLength()))
        fLEDHandler = PDHIDRegisterLEDHandler(&PDUSBHIDDevice::setLEDs, this);
    fRunning = true;
    fPolling = true;
    retain();
    if (kernel_thread_start(&PDUSBHIDDevice::pollThread, this, &th) != KERN_SUCCESS) {
        fPolling = false;
        release();
        goto fail;
    }
    thread_deallocate(th);
    IOLog("PDUSBHIDDevice: USB %04x:%04x interface %u descriptor %u bytes endpoint %u packet %u\n",
        (unsigned)pdNumberProperty(fInterface->getProvider(), "idVendor"),
        (unsigned)pdNumberProperty(fInterface->getProvider(), "idProduct"),
        (unsigned)pdNumberProperty(fInterface, "bInterfaceNumber"),
        (unsigned)fDescriptor->getLength(), fInPipe->GetEndpointNumber(), fMaxPacket);
    return true;
fail:
    if (buf) IOFree(buf, requested);
    fRunning = false;
    if (fLEDHandler) PDHIDUnregisterLEDHandler(&PDUSBHIDDevice::setLEDs, this);
    fLEDHandler = false;
    fInterface->close(this);
    return false;
}

void
PDUSBHIDDevice::handleStop(IOService *provider)
{
	fRunning = false;
	if (fLEDHandler) {
		PDHIDUnregisterLEDHandler(&PDUSBHIDDevice::setLEDs, this);
		fLEDHandler = false;
	}
	// a read waits for the next report, abort it until the reader has left its loop,
	// then once more for one queued between its check of fRunning and its Read. Reads have no
	// timeout, so give up after 2 s: the reader holds a reference and leaves once its read ends
	for (int i = 0; fPolling; i++) {
		if (i == 200) {
			IOLog("PDUSBHIDDevice: the reader did not stop, going on\n");
			break;
		}
		if (fInPipe != NULL)
			fInPipe->Abort();
		IOSleep(10);
	}
	if (fInPipe != NULL)
		fInPipe->Abort();
	if (fInterface != NULL && fInterface->isOpen(this)) {
		fInterface->close(this);
	}
	super::handleStop(provider);
}

void
PDUSBHIDDevice::free(void)
{
	OSSafeReleaseNULL(fPadElements);
	OSSafeReleaseNULL(fReadBuffer);
	OSSafeReleaseNULL(fInPipe);
	OSSafeReleaseNULL(fDescriptor);
	OSSafeReleaseNULL(fInterface);
	super::free();
}

// The parsed elements sit in the interface that start() publishes, after this device began to read
bool
PDUSBHIDDevice::findTouchpad(void)
{
	OSIterator *clients;
	OSObject *client;

	if (fPadElements != NULL) return true;
	if (fNotTouchpad) return false;
	clients = getClientIterator();
	while (clients != NULL && (client = clients->getNextObject()) != NULL) {
		IOHIDInterface *interface = OSDynamicCast(IOHIDInterface, client);

		if (interface == NULL) continue;
		if (pdNumberProperty(this, kIOHIDPrimaryUsagePageKey) == kHIDPage_Digitizer &&
		    pdNumberProperty(this, kIOHIDPrimaryUsageKey) == kHIDUsage_Dig_TouchPad) {
			fPadElements = interface->createMatchingElements();
			fPadIndex = PDHIDAllocateMouseIndex();
			IOLog("PDUSBHIDDevice: touchpad, mouse %u\n", fPadIndex);
		}
		fNotTouchpad = fPadElements == NULL;
		break;
	}
	OSSafeReleaseNULL(clients);
	return fPadElements != NULL;
}

// No gesture service sits above the raw mouse queue, so a touchpad's frames become mouse events here
void
PDUSBHIDDevice::touchpadReport(UInt32 reportID)
{
	PDTouchpadFrame frame = {};
	PDTouchpadMotion motion;
	IOHIDElement *contact = NULL;
	SInt64 sumX = 0, sumY = 0;
	SInt32 x = 0, y = 0;
	bool touch = false, finger = true, current = false;
	clock_sec_t sec;
	clock_usec_t usec;

	// a contact's elements share their parent collection and follow each other
	for (unsigned int i = 0; i <= fPadElements->getCount(); i++) {
		IOHIDElement *e = OSDynamicCast(IOHIDElement, fPadElements->getObject(i));
		IOHIDElement *parent = e ? e->getParentElement() : NULL;
		UInt32 page, usage;

		if (parent != contact || e == NULL) {
			if (touch && finger) {
				sumX += x;
				sumY += y;
				frame.fingers++;
			}
			touch = false;
			finger = true;
			contact = parent;
		}
		if (e == NULL || e->getReportID() != reportID || e->getType() == kIOHIDElementTypeFeature ||
		    e->getType() == kIOHIDElementTypeCollection)
			continue;
		current = true;
		page = e->getUsagePage();
		usage = e->getUsage();
		if (page == kHIDPage_Button) {
			frame.pressed |= e->getValue() != 0;
		} else if (page == kHIDPage_Digitizer && usage == kHIDUsage_Dig_TipSwitch) {
			touch = e->getValue() != 0;
		} else if (page == kHIDPage_Digitizer && usage == kHIDUsage_Dig_TouchValid) {
			finger = e->getValue() != 0;    // clear for a palm
		} else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_X) {
			x = (SInt32)e->getValue();
			frame.width = (SInt32)(e->getLogicalMax() - e->getLogicalMin());
		} else if (page == kHIDPage_GenericDesktop && usage == kHIDUsage_GD_Y) {
			y = (SInt32)e->getValue();
		}
	}
	if (!current) return;
	if (frame.fingers) {
		frame.x = (SInt32)(sumX / frame.fingers);
		frame.y = (SInt32)(sumY / frame.fingers);
	}
	clock_get_system_microtime(&sec, &usec);
	frame.ms = (UInt64)sec * 1000 + usec / 1000;

	UInt32 held = fPad.buttons;

	motion = fPad.frame(frame);
	// the queue carries signed bytes, a large motion goes out in several steps
	while (motion.dx || motion.dy || motion.wheel || motion.buttons != held) {
		SInt32 dx = motion.dx > 127 ? 127 : motion.dx < -127 ? -127 : motion.dx;
		SInt32 dy = motion.dy > 127 ? 127 : motion.dy < -127 ? -127 : motion.dy;
		SInt32 wheel = motion.wheel > 127 ? 127 : motion.wheel < -127 ? -127 : motion.wheel;

		held = motion.buttons;
		PDHIDPushMouseEvent(fPadIndex, (UInt8)held, (SInt8)dx, (SInt8)dy, (SInt8)wheel);
		motion.dx -= dx;
		motion.dy -= dy;
		motion.wheel -= wheel;
	}
	if (motion.tap) {
		PDHIDPushMouseEvent(fPadIndex, (UInt8)motion.tap, 0, 0, 0);
		PDHIDPushMouseEvent(fPadIndex, 0, 0, 0, 0);
	}
}

void
PDUSBHIDDevice::pollThread(void *arg, wait_result_t wr)
{
	PDUSBHIDDevice *self = (PDUSBHIDDevice *)arg;

	(void)wr;
	self->pollLoop();
	self->fPolling = false;
	self->release();
	thread_terminate(current_thread());
}

void
PDUSBHIDDevice::pollLoop(void)
{
	while (fRunning) {
		IOByteCount done = fMaxPacket;
		IOReturn kr = fInPipe->Read(fReadBuffer, 0, 0, fMaxPacket, (IOUSBCompletion *)NULL, &done);

		if (kr == kIOReturnSuccess && done > 0 && done <= fMaxPacket && fRunning) {
			IOBufferMemoryDescriptor *report =
			    IOBufferMemoryDescriptor::withBytes(fReadBuffer->getBytesNoCopy(), done, kIODirectionNone);

			if (report != NULL) {
				handleReport(report, kIOHIDReportTypeInput);
				if (findTouchpad())     // a touchpad's descriptor has report IDs
					touchpadReport(*(const UInt8 *)report->getBytesNoCopy());
				report->release();
			}
		} else if (kr == kIOReturnNotAttached || kr == kIOReturnNoDevice) {
			break;
		} else if (kr == kIOUSBPipeStalled) {
			fInPipe->ClearPipeStall(true);
			IOSleep(10);
		} else if (kr != kIOReturnSuccess) {
			IOSleep(10);
		}
	}
}

// SET_REPORT (HID 1.11 section 7.2.2) of output report 0 carrying the lock LED bits
void
PDUSBHIDDevice::setLEDs(void *target, UInt8 leds)
{
	PDUSBHIDDevice *self = (PDUSBHIDDevice *)target;
	IOReturn kr;

	if (!self->fRunning) return;
	kr = self->classRequest(false, kHIDRequestSetReport, 0x0200, &leds, 1, NULL);
	if (kr != kIOReturnSuccess)
		IOLog("PDUSBHIDDevice: SET_REPORT LEDs 0x%02x failed 0x%x\n", leds, kr);
}

IOReturn
PDUSBHIDDevice::newReportDescriptor(IOMemoryDescriptor **descriptor) const
{
	IOBufferMemoryDescriptor *md;

	if (fDescriptor == NULL) {
		return kIOReturnNotReady;
	}
	md = IOBufferMemoryDescriptor::withBytes(fDescriptor->getBytesNoCopy(), fDescriptor->getLength(),
	    kIODirectionNone);
	if (md == NULL) {
		return kIOReturnNoMemory;
	}
	*descriptor = md;
	return kIOReturnSuccess;
}

OSString *
PDUSBHIDDevice::newTransportString() const
{
	return OSString::withCString("USB");
}

OSNumber *
PDUSBHIDDevice::newVendorIDNumber() const
{
	IORegistryEntry *dev = fInterface ? fInterface->getProvider() : NULL;

	return dev ? OSNumber::withNumber(pdNumberProperty(dev, "idVendor"), 32) : NULL;
}

OSNumber *
PDUSBHIDDevice::newProductIDNumber() const
{
	IORegistryEntry *dev = fInterface ? fInterface->getProvider() : NULL;

	return dev ? OSNumber::withNumber(pdNumberProperty(dev, "idProduct"), 32) : NULL;
}

OSNumber *
PDUSBHIDDevice::newLocationIDNumber() const
{
	IORegistryEntry *dev = fInterface ? fInterface->getProvider() : NULL;

	return dev ? OSNumber::withNumber(pdNumberProperty(dev, "locationID"), 32) : NULL;
}

// Report type: input 1, output 2, feature 3 in the request's high byte, the ID in the low byte
IOReturn
PDUSBHIDDevice::getReport(IOMemoryDescriptor *report, IOHIDReportType reportType, IOOptionBits options)
{
	if (!report || report->getLength() > 0xffff || reportType > kIOHIDReportTypeFeature)
		return kIOReturnBadArgument;
	UInt32 done = 0, len = (UInt32)report->getLength();
	void *buf = IOMalloc(len ? len : 1);
	IOReturn kr;

	if (buf == NULL) {
		return kIOReturnNoMemory;
	}
	kr = classRequest(true, kHIDRequestGetReport, (UInt16)(((reportType + 1) << 8) | (options & 0xff)), buf,
	    (UInt16)len, &done);
	if (kr == kIOReturnSuccess) {
		if (done > len || report->writeBytes(0, buf, done) != done)
			kr = kIOReturnOverrun;
	}
	IOFree(buf, len ? len : 1);
	return kr;
}

IOReturn
PDUSBHIDDevice::setReport(IOMemoryDescriptor *report, IOHIDReportType reportType, IOOptionBits options)
{
	if (!report || report->getLength() > 0xffff || reportType > kIOHIDReportTypeFeature)
		return kIOReturnBadArgument;
	UInt32 len = (UInt32)report->getLength();
	void *buf = IOMalloc(len ? len : 1);
	IOReturn kr;

	if (buf == NULL) {
		return kIOReturnNoMemory;
	}
	report->readBytes(0, buf, len);
	kr = classRequest(false, kHIDRequestSetReport, (UInt16)(((reportType + 1) << 8) | (options & 0xff)), buf,
	    (UInt16)len, NULL);
	IOFree(buf, len ? len : 1);
	return kr;
}

bool
PDUSBHIDDevice::willTerminate(IOService *provider, IOOptionBits options)
{
	fRunning = false;
	if (fInPipe) {
	    fInPipe->Abort();
	}
	return super::willTerminate(provider, options);
}

bool
PDUSBHIDDevice::didTerminate(IOService *provider, IOOptionBits options, bool *defer)
{
	if (fInterface && fInterface->isOpen(this)) {
	    fInterface->close(this);
	}
	return super::didTerminate(provider, options, defer);
}
