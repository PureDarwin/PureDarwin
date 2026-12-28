#ifndef _PD_HID_EVENT_QUEUE_H
#define _PD_HID_EVENT_QUEUE_H

#include <IOKit/IOTypes.h>

/*
 * The raw event queues behind /dev/usb_hid_kbd and /dev/usb_hid_mouse. Key
 * events carry USB HID usages whatever the transport, so a PS/2 driver has to
 * translate its scan codes to usages before pushing here.
 */

struct PDHIDKbdEvent {
    UInt32 sequence;
    UInt8  usage;
    UInt8  down;
    UInt8  reserved[2];
};

struct PDHIDMouseEvent {
    UInt32 sequence;
    UInt8  mouseIndex;
    UInt8  buttons;
    SInt8  dx;
    SInt8  dy;
    SInt8  wheel;
    UInt8  flags;
    UInt16 absY;
};

// an absolute record holds 0..0xffff screen fractions, absY above and absX in the dx/dy bytes
#define kPDHIDMouseAbsolute 0x01

// each driver publishes once as it starts and unpublishes once as it stops, the node goes with the last one
void PDHIDPublishKeyboardDevice(void);
void PDHIDUnpublishKeyboardDevice(void);
void PDHIDPublishMouseDevice(void);
void PDHIDUnpublishMouseDevice(void);
// the PS/2 pair also have ps2_kbd and ps2_mouse
void PDHIDPublishPS2KeyboardDevice(void);
void PDHIDUnpublishPS2KeyboardDevice(void);
void PDHIDPublishPS2MouseDevice(void);
void PDHIDUnpublishPS2MouseDevice(void);
void PDHIDPushKeyboardEvent(UInt8 usage, bool down);

/* True while a userspace client holds /dev/usb_hid_kbd open. A compositor or
 * X server reading the raw HID queue is the sole owner of the keyboard for as
 * long as it runs, so the driver must stop feeding the same keys to the
 * console keyboard path as well. */
bool PDHIDKeyboardIsGrabbed(void);

void PDHIDPushMouseEvent(UInt8 mouseIndex, UInt8 buttons, SInt8 dx, SInt8 dy, SInt8 wheel);

// a brightness key of any keyboard, whatever it calls it. Goes to the panel's driver, not into the queue
void PDHIDBrightnessKey(bool up, bool down);

// boot-arg pdkeylog=1: keys nothing here knows are logged, to find out what a laptop's keyboard sends
bool PDHIDKeyLog(void);

// for tablets and other absolute pointers, x and y run 0 to 0xffff across the screen
void PDHIDPushAbsoluteMouseEvent(UInt8 mouseIndex, UInt8 buttons, UInt16 x, UInt16 y, SInt8 wheel);

/* Claims the next mouseIndex. Shared so a PS/2 and a USB mouse cannot both
 * report as device 0. */
UInt8 PDHIDAllocateMouseIndex(void);

/* No ADB keycode corresponds to this usage. */
#define kPDHIDNoADBCode 0xFF

/*
 * HID keyboard usage -> ADB keycode for the console path, covering both the
 * ordinary keys and the 0xE0-0xE7 modifiers.
 */
UInt8 PDHIDUsageToADB(UInt8 usage);

// lock LED bits in the HID 1.11 appendix B.1 boot keyboard output report order
#define kPDHIDLEDNumLock    0x01
#define kPDHIDLEDCapsLock   0x02
#define kPDHIDLEDScrollLock 0x04

// called with the current lock LED bits on the kernel's console thread call, with the handler lock held. It
// must not wait for a HID work loop: a driver unregisters under its work loop gate (didTerminate, stop), and
// unregistering takes that lock, so a handler hands an output report to a thread call of its own.
typedef void (*PDHIDLEDHandler)(void *target, UInt8 leds);

// a keyboard driver registers to have its LEDs follow the kernel's lock state
bool PDHIDRegisterLEDHandler(PDHIDLEDHandler handler, void *target);

// waits for a running handler call to finish before returning (it takes the handler lock)
void PDHIDUnregisterLEDHandler(PDHIDLEDHandler handler, void *target);

UInt8 PDHIDKeyboardLEDState(void);

#endif
