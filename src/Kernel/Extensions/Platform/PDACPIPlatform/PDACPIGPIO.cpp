// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// events that reach ACPI through a pin of AMD's GPIO controller (ACPI 6.5, 5.6.5.3), on most AMD laptops the power
// button is one. Its _AEI lists the pins, and _Exx, _Lxx or _EVT is run when one fires. Register layout from the
// GPIO chapter of AMD's public processor programming references

#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <kern/thread_call.h>
#include <pexpert/pexpert.h>

extern "C" {
#include <uacpi/uacpi.h>
#include <uacpi/namespace.h>
#include <uacpi/resources.h>
#include <uacpi/utilities.h>
}

#include "PDACPIPlatformExpert.h"

extern "C" void kprintf(const char *fmt, ...);
bool pd_acpi_key_log(void);

// one register per pin, except that pin 63's place holds the interrupt master register
enum {
    kPinDebounceMask    = 0x000000FF,   // time in 3:0, unit in 4, kind in 6:5, large unit in 7
    kPinDebounceUnit    = 1u << 4,
    kPinDebounceGlitch  = 3u << 5,      // glitches of both kinds are removed
    kPinDebounceLarge   = 1u << 7,
    kPinLevel           = 1u << 8,
    kPinActiveLow       = 1u << 9,
    kPinActiveBoth      = 1u << 10,
    kPinInterruptOn     = 3u << 11,     // status and delivery
    kPinInput           = 1u << 16,
    kPinPullUp          = 1u << 20,
    kPinPullDown        = 1u << 21,
    kPinOutputOn        = 1u << 23,
    kPinStatus          = 3u << 28,     // interrupt and wake, written back as ones to clear them
    kPinInterruptStatus = 1u << 28,
};
static const UInt32 kMasterReg = 0xFC, kMasterEOI = 1u << 29;
static const UInt32 kStatusReg = 0x2F8;     // one bit for four pins, in two registers
static const unsigned kStatusBits = 46, kMasterPin = 63;

// how often a pin may fire within a second before it is left off, a level that never clears does it at once
static const UInt32 kMaxLevelRate = 20, kMaxEdgeRate = 200, kMaxStrayRate = 1000;

static const unsigned kMaxPins = 32;

struct PDGPIOPin {
    UInt16 pin;
    bool level;
    bool off;               // it fired too often
    volatile bool pending;
    char method[5];         // _Exx or _Lxx, empty for _EVT
    UInt32 fired;
    uint64_t since;
};

static uacpi_namespace_node *sNode;
static volatile UInt32 *sRegs;
static UInt32 sLength;
static PDGPIOPin sPins[kMaxPins];
static unsigned sPinCount;
static UInt32 sGsi, sIrqFlags;
static bool sHaveIrq;
static UInt32 sStray;
static uint64_t sStraySince, sSecond;
static IOSimpleLock *sLock;
static thread_call_t sEventCall, sAttachCall;
static IOService *sExpert, *sNub;

static inline UInt32 rd(UInt32 off) { return sRegs[off / 4]; }
static inline void wr(UInt32 off, UInt32 v) { sRegs[off / 4] = v; }

// true when it is over the limit within the running second
static bool too_often(UInt32 *count, uint64_t *since, UInt32 limit)
{
    uint64_t now = mach_absolute_time();

    if (now - *since > sSecond) {
        *since = now;
        *count = 0;
    }
    return ++*count > limit;
}

static void gpio_interrupt(OSObject *, void *, IOService *, int)
{
    bool any = false, ours = false;

    IOSimpleLockLock(sLock);
    uint64_t status = (uint64_t)rd(kStatusReg + 4) << 32 | rd(kStatusReg);

    for (unsigned group = 0; group < kStatusBits; group++) {
        if (!(status & (1ull << group)))
            continue;
        for (unsigned pin = group * 4; pin < group * 4 + 4; pin++) {
            if (pin == kMasterPin || pin * 4 + 4 > sLength)
                continue;
            UInt32 v = rd(pin * 4);
            if (!(v & kPinInterruptStatus))
                continue;
            any = true;

            PDGPIOPin *p = NULL;
            for (unsigned i = 0; i < sPinCount && p == NULL; i++) {
                if (sPins[i].pin == pin)
                    p = &sPins[i];
            }
            // nobody here serves this pin, left on it would keep the line asserted
            if (p == NULL || p->off) {
                wr(pin * 4, v & ~kPinInterruptOn);
                continue;
            }
            if (too_often(&p->fired, &p->since, p->level ? kMaxLevelRate : kMaxEdgeRate))
                p->off = true;
            // a level stays asserted until the method has run, so it is off until then
            if (p->level || p->off)
                v &= ~kPinInterruptOn;
            wr(pin * 4, v);
            p->pending = true;
            ours = true;
        }
    }
    wr(kMasterReg, rd(kMasterReg) | kMasterEOI);
    bool stray = !any && too_often(&sStray, &sStraySince, kMaxStrayRate);
    IOSimpleLockUnlock(sLock);

    // the line is held by something else that has no driver
    if (stray && sNub != NULL) {
        sNub->disableInterrupt(0);
        kprintf("PDACPIGPIO: gsi %u fires without a pin, turned off\n", sGsi);
    }
    if (ours)
        thread_call_enter(sEventCall);
}

static void run_method(PDGPIOPin *p)
{
    uacpi_status st;

    if (p->method[0] != 0) {
        st = uacpi_eval(sNode, p->method, UACPI_NULL, UACPI_NULL);
    } else {
        uacpi_object *arg = uacpi_object_create_integer(p->pin);
        uacpi_object_array args = { &arg, 1 };

        if (arg == UACPI_NULL)
            return;
        st = uacpi_eval(sNode, "_EVT", &args, UACPI_NULL);
        uacpi_object_unref(arg);
    }
    if (pd_acpi_key_log() || st != UACPI_STATUS_OK)
        kprintf("PDACPIGPIO: pin %u ran %s: %s\n", p->pin, p->method[0] != 0 ? p->method : "_EVT",
                uacpi_status_to_string(st));
}

static void gpio_events(thread_call_param_t, thread_call_param_t)
{
    for (unsigned i = 0; i < sPinCount; i++) {
        PDGPIOPin *p = &sPins[i];

        IOInterruptState s = IOSimpleLockLockDisableInterrupt(sLock);
        bool pending = p->pending, off = p->off;
        p->pending = false;
        IOSimpleLockUnlockEnableInterrupt(sLock, s);
        if (!pending)
            continue;

        run_method(p);
        if (off) {
            kprintf("PDACPIGPIO: pin %u does not stop firing, turned off\n", p->pin);
            continue;
        }
        if (p->level) {
            s = IOSimpleLockLockDisableInterrupt(sLock);
            wr(p->pin * 4, rd(p->pin * 4) | kPinStatus | kPinInterruptOn);
            IOSimpleLockUnlockEnableInterrupt(sLock, s);
        }
    }
}

// the closest time the pin's four bits can express, from the descriptor's units of 10 us
static UInt32 debounce_bits(UInt32 timeout)
{
    static const struct { UInt32 us, bits; } units[] = {
        { 61, 0 },
        { 244, kPinDebounceUnit },
        { 15600, kPinDebounceLarge },
        { 62500, kPinDebounceLarge | kPinDebounceUnit },
    };
    UInt32 us = timeout * 10;

    for (unsigned i = 0; i < 4; i++) {
        UInt32 n = (us + units[i].us / 2) / units[i].us;

        if (n > 15 && i < 3)
            continue;
        if (n < 1)
            n = 1;
        if (n > 15)
            n = 15;
        return n | units[i].bits | kPinDebounceGlitch;
    }
    return 0;
}

static uacpi_iteration_decision add_pin(void *, uacpi_resource *res)
{
    if (res->type != UACPI_RESOURCE_TYPE_GPIO_CONNECTION)
        return UACPI_ITERATION_DECISION_CONTINUE;

    const uacpi_resource_gpio_connection *g = &res->gpio_connection;
    if (g->type != UACPI_GPIO_CONNECTION_INTERRUPT)
        return UACPI_ITERATION_DECISION_CONTINUE;

    for (unsigned i = 0; i < g->pin_table_length && sPinCount < kMaxPins; i++) {
        UInt16 pin = g->pin_table[i];
        if (pin == kMasterPin || pin * 4u + 4 > sLength || (pin * 4u >= kStatusReg && pin * 4u < kStatusReg + 8)) {
            kprintf("PDACPIGPIO: no pin %u here\n", pin);
            continue;
        }

        PDGPIOPin *p = &sPins[sPinCount];
        uacpi_namespace_node *found = UACPI_NULL;
        p->pin = pin;
        p->level = g->intr.triggering == UACPI_TRIGGERING_LEVEL;
        if (pin <= 0xFF)
            snprintf(p->method, sizeof(p->method), "_%c%02X", p->level ? 'L' : 'E', pin);
        if (pin > 0xFF || uacpi_namespace_node_find(sNode, p->method, &found) != UACPI_STATUS_OK) {
            p->method[0] = 0;
            if (uacpi_namespace_node_find(sNode, "_EVT", &found) != UACPI_STATUS_OK) {
                kprintf("PDACPIGPIO: pin %u has no method\n", pin);
                continue;
            }
        }

        // programmed with its interrupt off, gpio_attach turns all of them on once the pins have settled
        UInt32 was = rd(pin * 4);
        UInt32 v = was & ~(kPinStatus | kPinInterruptOn | kPinLevel | kPinActiveLow | kPinActiveBoth | kPinOutputOn);
        if (p->level)
            v |= kPinLevel;
        if (g->intr.polarity == UACPI_POLARITY_ACTIVE_LOW)
            v |= kPinActiveLow;
        else if (g->intr.polarity == UACPI_POLARITY_ACTIVE_BOTH)
            v |= kPinActiveBoth;
        if (g->pull_configuration != UACPI_PIN_CONFIG_DEFAULT) {
            v &= ~(kPinPullUp | kPinPullDown);
            if (g->pull_configuration == UACPI_PIN_CONFIG_PULL_UP)
                v |= kPinPullUp;
            else if (g->pull_configuration == UACPI_PIN_CONFIG_PULL_DOWN)
                v |= kPinPullDown;
        }
        // without a time in the descriptor the firmware's own setting stays
        if (g->debounce_timeout != 0)
            v = (v & ~kPinDebounceMask) | debounce_bits(g->debounce_timeout);
        wr(pin * 4, v);
        sPinCount++;
        kprintf("PDACPIGPIO: pin %u %s, active %s, runs %s, register 0x%08x, was 0x%08x\n", pin,
                p->level ? "level" : "edge", v & kPinActiveBoth ? "both" : v & kPinActiveLow ? "low" : "high",
                p->method[0] != 0 ? p->method : "_EVT", v, was);
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}

// AppleAPIC's specifier flags (PICShared.h)
enum { kIrqLevel = 0x01, kIrqActiveLow = 0x02, kIrqShareable = 0x04 };

struct PDGPIORegs {
    uint64_t base, length;
};

static uacpi_iteration_decision find_regs(void *user, uacpi_resource *res)
{
    PDGPIORegs *r = (PDGPIORegs *)user;

    if (res->type == UACPI_RESOURCE_TYPE_FIXED_MEMORY32 && r->base == 0) {
        r->base = res->fixed_memory32.address;
        r->length = res->fixed_memory32.length;
    } else if (res->type == UACPI_RESOURCE_TYPE_EXTENDED_IRQ && res->extended_irq.num_irqs > 0 && !sHaveIrq) {
        sGsi = res->extended_irq.irqs[0];
        sIrqFlags = kIrqShareable | (res->extended_irq.triggering == UACPI_TRIGGERING_LEVEL ? kIrqLevel : 0) |
            (res->extended_irq.polarity == UACPI_POLARITY_ACTIVE_LOW ? kIrqActiveLow : 0);
        sHaveIrq = true;
    } else if (res->type == UACPI_RESOURCE_TYPE_IRQ && res->irq.num_irqs > 0 && !sHaveIrq) {
        sGsi = res->irq.irqs[0];
        sIrqFlags = kIrqShareable | (res->irq.triggering == UACPI_TRIGGERING_LEVEL ? kIrqLevel : 0) |
            (res->irq.polarity == UACPI_POLARITY_ACTIVE_LOW ? kIrqActiveLow : 0);
        sHaveIrq = true;
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}

// registerInterrupt waits for the ioapic's controller, so it has a thread of its own
static void gpio_attach(thread_call_param_t, thread_call_param_t)
{
    IOService *nub = new IOService;

    if (nub == NULL || !nub->init()) {
        OSSafeReleaseNULL(nub);
        return;
    }
    nub->setName("acpi-gpio");
    ((PDACPIPlatformExpert *)sExpert)->setNubInterruptVector(nub, sGsi, sIrqFlags);
    nub->attach(sExpert);
    sNub = nub;

    IOReturn r = nub->registerInterrupt(0, sExpert, (IOInterruptAction)gpio_interrupt, NULL);
    if (r != kIOReturnSuccess) {
        kprintf("PDACPIGPIO: no interrupt on gsi %u: 0x%x\n", sGsi, r);
        return;
    }
    // a new debounce or trigger setting can look like an edge, that must not become a button press
    IOSleep(200);
    IOInterruptState s = IOSimpleLockLockDisableInterrupt(sLock);
    for (unsigned i = 0; i < sPinCount; i++)
        wr(sPins[i].pin * 4u, rd(sPins[i].pin * 4u) | kPinStatus);
    for (unsigned i = 0; i < sPinCount; i++)
        wr(sPins[i].pin * 4u, (rd(sPins[i].pin * 4u) & ~kPinStatus) | kPinInterruptOn);
    wr(kMasterReg, rd(kMasterReg) | kMasterEOI);
    IOSimpleLockUnlockEnableInterrupt(sLock, s);
    r = nub->enableInterrupt(0);
    kprintf("PDACPIGPIO: %u event pins on gsi %u, flags 0x%x: 0x%x\n", sPinCount, sGsi, sIrqFlags, r);
}

static uacpi_iteration_decision found_controller(void *, uacpi_namespace_node *node, uacpi_u32)
{
    PDGPIORegs regs = { 0, 0 };
    uacpi_namespace_node *aei = UACPI_NULL;
    uacpi_u32 sta = 0xF;

    if (sNode != UACPI_NULL)
        return UACPI_ITERATION_DECISION_BREAK;
    if (uacpi_eval_sta(node, &sta) == UACPI_STATUS_OK && !(sta & 1))
        return UACPI_ITERATION_DECISION_CONTINUE;
    if (uacpi_namespace_node_find(node, "_AEI", &aei) != UACPI_STATUS_OK)
        return UACPI_ITERATION_DECISION_CONTINUE;
    uacpi_for_each_device_resource(node, "_CRS", find_regs, &regs);
    if (regs.base == 0 || regs.length < kStatusReg + 8 || !sHaveIrq) {
        kprintf("PDACPIGPIO: controller without registers or interrupt\n");
        return UACPI_ITERATION_DECISION_CONTINUE;
    }

    IODeviceMemory *mem = IODeviceMemory::withRange((IOPhysicalAddress)regs.base, (IOPhysicalLength)regs.length);
    IOMemoryMap *map = mem != NULL ? mem->map(kIOMapInhibitCache) : NULL;
    OSSafeReleaseNULL(mem);
    if (map == NULL)
        return UACPI_ITERATION_DECISION_CONTINUE;
    // mapped for good, the controller never goes away
    sRegs = (volatile UInt32 *)map->getVirtualAddress();
    sLength = (UInt32)regs.length;
    sNode = node;
    kprintf("PDACPIGPIO: AMD controller at 0x%llx+0x%llx\n", regs.base, regs.length);
    uacpi_for_each_device_resource(node, "_AEI", add_pin, UACPI_NULL);
    return UACPI_ITERATION_DECISION_BREAK;
}

// after the button's notify handler is in, so the first press already has a receiver
void pd_acpi_gpio_start(IOService *expert)
{
    int on = 1;

    // boot-arg pdgpio=0 leaves the controller as the firmware set it up
    if (PE_parse_boot_argn("pdgpio", &on, sizeof(on)) && on == 0)
        return;
    sExpert = expert;
    clock_interval_to_absolutetime_interval(1, kSecondScale, &sSecond);
    sLock = IOSimpleLockAlloc();
    sEventCall = thread_call_allocate(gpio_events, NULL);
    sAttachCall = thread_call_allocate(gpio_attach, NULL);
    if (sLock == NULL || sEventCall == NULL || sAttachCall == NULL)
        return;
    uacpi_find_devices("AMDI0030", found_controller, UACPI_NULL);
    uacpi_find_devices("AMDI0031", found_controller, UACPI_NULL);
    uacpi_find_devices("AMD0030", found_controller, UACPI_NULL);
    if (sPinCount != 0)
        thread_call_enter(sAttachCall);
}
