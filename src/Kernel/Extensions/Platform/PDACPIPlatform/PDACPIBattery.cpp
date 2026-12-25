// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// control method batteries (PNP0C0A) and AC adapters (ACPI0003), published the way macOS publishes a battery:
// an IOPMPowerSource with AppleSmartBattery's keys, which IOKit's power sources API reads from the registry

#include <IOKit/IOLib.h>
#include <IOKit/pwr_mgt/IOPM.h>
#include <IOKit/pwr_mgt/IOPMPowerSource.h>
#include <kern/thread_call.h>

extern "C" {
#include <uacpi/uacpi.h>
#include <uacpi/notify.h>
#include <uacpi/namespace.h>
#include <uacpi/utilities.h>
}

extern "C" void kprintf(const char *fmt, ...);

// a field the firmware does not know reads as all ones
static const UInt64 kUnknown = 0xFFFFFFFFull;

// _BST's state bits
enum { kBstDischarging = 1, kBstCharging = 2, kBstCritical = 4 };

// how often the state is read, and how often for a while after it changed
static const UInt32 kPollSlowMs = 30000, kPollFastMs = 5000, kFastPolls = 6;

static const int kMaxBatteries = 4, kMaxAdapters = 4;

class PDACPIBattery : public IOPMPowerSource {
    OSDeclareDefaultStructors(PDACPIBattery);

public:
    uacpi_namespace_node *node;
    char path[64];
    bool haveInfo;
    bool mWh;                   // _BIX/_BIF power unit 0: capacities in mWh, rates in mW
    UInt64 design, lastFull, designVoltage, warn, low, cycles;
    UInt64 lastState;

    bool readInfo(void);
    void setPS(const OSSymbol *k, OSObject *o) { setPSProperty(k, o); }
    void setLoc(int l) { setLocation(l); }
    void refresh(bool ac);
};

OSDefineMetaClassAndStructors(PDACPIBattery, IOPMPowerSource);

static PDACPIBattery        *sBatteries[kMaxBatteries];
static int                   sBatteryCount;
static uacpi_namespace_node *sAdapters[kMaxAdapters];
static int                   sAdapterCount;
static thread_call_t         sPollCall;
static volatile UInt32       sInfoChanged;
static UInt32                sFastLeft;
static IOService            *sProvider;

static UInt64 pkg_int(uacpi_object_array &a, uacpi_size i)
{
    uacpi_u64 v = kUnknown;
    if (i >= a.count || uacpi_object_get_integer(a.objects[i], &v) != UACPI_STATUS_OK)
        return kUnknown;
    return v;
}

// a string field, which some firmware returns as a buffer or even an integer
static const OSSymbol *pkg_sym(uacpi_object_array &a, uacpi_size i)
{
    char buf[64];
    if (i >= a.count)
        return NULL;
    uacpi_data_view view;
    uacpi_u64 v;
    if (uacpi_object_get_string_or_buffer(a.objects[i], &view) == UACPI_STATUS_OK) {
        size_t n = 0;
        while (n < view.length && n < sizeof(buf) - 1 && view.const_text[n] != 0) {
            char c = view.const_text[n];
            buf[n++] = (c >= 0x20 && c < 0x7F) ? c : '?';
        }
        buf[n] = 0;
        // trailing blanks are common padding
        while (n > 0 && buf[n - 1] == ' ')
            buf[--n] = 0;
    } else if (uacpi_object_get_integer(a.objects[i], &v) == UACPI_STATUS_OK) {
        snprintf(buf, sizeof(buf), "%llu", (unsigned long long)v);
    } else {
        return NULL;
    }
    return buf[0] ? OSSymbol::withCString(buf) : NULL;
}

static void set_sym(PDACPIBattery *b, const char *key, const OSSymbol *s)
{
    if (s == NULL)
        return;
    const OSSymbol *k = OSSymbol::withCString(key);
    b->setPS(k, const_cast<OSSymbol *>(s));
    k->release();
    s->release();
}

static void set_num(PDACPIBattery *b, const char *key, long long v)
{
    const OSSymbol *k = OSSymbol::withCString(key);
    OSNumber *n = OSNumber::withNumber((unsigned long long)v, 32);
    b->setPS(k, n);
    n->release();
    k->release();
}

static void set_bool(PDACPIBattery *b, const char *key, bool v)
{
    const OSSymbol *k = OSSymbol::withCString(key);
    b->setPS(k, v ? kOSBooleanTrue : kOSBooleanFalse);
    k->release();
}

static bool known(UInt64 v)
{
    return v != kUnknown;
}

// _BIX, or _BIF on older firmware: what does not change while the battery stays in
bool PDACPIBattery::readInfo(void)
{
    uacpi_object *obj = NULL;
    uacpi_object_array a;
    bool bix = uacpi_eval_simple_package(node, "_BIX", &obj) == UACPI_STATUS_OK &&
               uacpi_object_get_package(obj, &a) == UACPI_STATUS_OK && a.count >= 20;
    if (!bix) {
        if (obj) uacpi_object_unref(obj);
        obj = NULL;
        if (uacpi_eval_simple_package(node, "_BIF", &obj) != UACPI_STATUS_OK ||
            uacpi_object_get_package(obj, &a) != UACPI_STATUS_OK || a.count < 13) {
            if (obj) uacpi_object_unref(obj);
            kprintf("PDACPIBattery: %s has neither _BIX nor _BIF\n", path);
            return false;
        }
    }
    // _BIX has a revision first, then _BIF's fields with the cycle count and sampling fields after the low level
    uacpi_size o = bix ? 1 : 0;
    mWh = pkg_int(a, o + 0) == 0;
    design = pkg_int(a, o + 1);
    lastFull = pkg_int(a, o + 2);
    designVoltage = pkg_int(a, o + 4);
    warn = pkg_int(a, o + 5);
    low = pkg_int(a, o + 6);
    cycles = bix ? pkg_int(a, 8) : kUnknown;
    uacpi_size s = bix ? 16 : 9;
    set_sym(this, kIOPMPSModelKey, pkg_sym(a, s + 0));
    set_sym(this, kIOPMPSSerialKey, pkg_sym(a, s + 1));
    set_sym(this, "DeviceName", pkg_sym(a, s + 0));
    set_sym(this, "BatteryType", pkg_sym(a, s + 2));
    set_sym(this, kIOPMPSManufacturerKey, pkg_sym(a, s + 3));
    uacpi_object_unref(obj);

    if (!known(lastFull) || lastFull == 0)
        lastFull = design;
    kprintf("PDACPIBattery: %s %s: unit %s design %llu full %llu voltage %llu cycles %lld\n", path, bix ? "_BIX" : "_BIF",
            mWh ? "mWh" : "mAh", design, lastFull, designVoltage, known(cycles) ? (long long)cycles : -1LL);
    haveInfo = true;
    return true;
}

// mWh to mAh (and mW to mA) at a voltage in mV, mAh passes through
static UInt64 to_mA(bool mWh, UInt64 v, UInt64 mV)
{
    if (!known(v))
        return kUnknown;
    if (!mWh)
        return v;
    if (!known(mV) || mV == 0)
        return kUnknown;
    return v * 1000 / mV;
}

void PDACPIBattery::refresh(bool ac)
{
    uacpi_u32 sta = 0x1F;
    // a method-less _STA means present; bit 4 is the battery's presence
    if (uacpi_eval_sta(node, &sta) == UACPI_STATUS_OK && !(sta & 0x10)) {
        if (batteryInstalled() || !properties->getObject(batteryInstalledKey)) {
            setBatteryInstalled(false);
            setExternalConnected(ac);
            setExternalChargeCapable(ac);
            setIsCharging(false);
            setCurrentCapacity(0);
            setMaxCapacity(0);
            set_bool(this, "FullyCharged", false);
            haveInfo = false;
            updateStatus();
            kprintf("PDACPIBattery: %s removed\n", path);
        }
        return;
    }
    if (!haveInfo && !readInfo())
        return;

    uacpi_object *obj = NULL;
    uacpi_object_array a;
    if (uacpi_eval_simple_package(node, "_BST", &obj) != UACPI_STATUS_OK ||
        uacpi_object_get_package(obj, &a) != UACPI_STATUS_OK || a.count < 4) {
        if (obj) uacpi_object_unref(obj);
        kprintf("PDACPIBattery: %s _BST failed\n", path);
        return;
    }
    UInt64 state = pkg_int(a, 0), rate = pkg_int(a, 1), remaining = pkg_int(a, 2), voltage = pkg_int(a, 3);
    uacpi_object_unref(obj);
    if (!known(state))
        state = 0;
    // a signed 16 bit rate shows up on some firmware for a discharge
    if (known(rate) && rate >= 0x8000 && rate <= 0xFFFF)
        rate = 0x10000 - rate;

    // the conversion uses the design voltage, so capacities stay steady as the cell voltage moves
    UInt64 refV = known(designVoltage) && designVoltage ? designVoltage : voltage;
    UInt64 curC = to_mA(mWh, remaining, refV), fullC = to_mA(mWh, lastFull, refV), designC = to_mA(mWh, design, refV);
    UInt64 rateA = to_mA(mWh, rate, known(voltage) && voltage ? voltage : refV);
    if (known(fullC) && known(curC) && curC > fullC)
        curC = fullC;

    bool charging = (state & kBstCharging) != 0;
    bool discharging = (state & kBstDischarging) != 0;
    // with no AC device to ask, the battery's own state says whether it is charging from somewhere
    bool external = sAdapterCount ? ac : !discharging;

    setBatteryInstalled(true);
    setExternalConnected(external);
    setExternalChargeCapable(external);
    setIsCharging(charging);
    setCurrentCapacity(known(curC) ? (unsigned)curC : 0);
    setMaxCapacity(known(fullC) ? (unsigned)fullC : 0);
    if (known(designC))
        set_num(this, kIOPMPSDesignCapacityKey, designC);
    if (known(voltage) && voltage)
        setVoltage((unsigned)voltage);
    else if (known(designVoltage))
        setVoltage((unsigned)designVoltage);
    int amps = known(rateA) ? (int)rateA : 0;
    setAmperage(discharging ? -amps : amps);
    if (known(cycles) && cycles)
        setCycleCount((unsigned)cycles);

    bool full = external && !charging && known(curC) && known(fullC) && fullC && curC * 100 >= fullC * 95;
    set_bool(this, "FullyCharged", full);

    // minutes, 65535 while there is no rate to estimate from, as AppleSmartBattery does
    int toEmpty = 65535, toFull = 65535;
    // in the firmware's own units, so no voltage enters the estimate
    if (known(rate) && rate > 0 && known(remaining)) {
        if (discharging)
            toEmpty = (int)(remaining * 60 / rate);
        else if (charging && known(lastFull) && lastFull > remaining)
            toFull = (int)((lastFull - remaining) * 60 / rate);
    }
    if (full)
        toFull = 0;
    set_num(this, "AvgTimeToEmpty", toEmpty);
    set_num(this, "AvgTimeToFull", toFull);
    set_num(this, "InstantTimeToEmpty", toEmpty);
    setTimeRemaining(discharging ? toEmpty : charging ? toFull : 0);

    // the warning and low levels are capacities in the same units
    UInt64 warnC = to_mA(mWh, warn, refV), lowC = to_mA(mWh, low, refV);
    setAtWarnLevel(discharging && known(warnC) && known(curC) && curC <= warnC);
    setAtCriticalLevel((state & kBstCritical) || (discharging && known(lowC) && known(curC) && curC <= lowC));

    set_num(this, "RawCurrentCapacity", remaining);
    set_num(this, "RawMaxCapacity", lastFull);
    set_num(this, "RawPresentRate", rate);
    set_num(this, "ACPIState", state);
    set_sym(this, "PowerUnit", OSSymbol::withCString(mWh ? "mWh" : "mAh"));

    if (state != lastState) {
        kprintf("PDACPIBattery: %s state 0x%llx remaining %llu rate %llu voltage %llu ac %d\n", path,
                state, remaining, rate, voltage, external);
        lastState = state;
    }
    updateStatus();
}

static bool adapter_online(void)
{
    bool online = false;
    for (int i = 0; i < sAdapterCount; i++) {
        uacpi_u64 v = 0;
        if (uacpi_eval_simple_integer(sAdapters[i], "_PSR", &v) == UACPI_STATUS_OK && v)
            online = true;
    }
    return online;
}

static bool sLastAc;
static bool sHaveAc;

static void poll(thread_call_param_t, thread_call_param_t)
{
    bool ac = adapter_online();
    if (sHaveAc && ac != sLastAc) {
        kprintf("PDACPIBattery: AC adapter %s\n", ac ? "online" : "offline");
        sFastLeft = kFastPolls;
    }
    sLastAc = ac;
    sHaveAc = true;

    bool infoChanged = OSCompareAndSwap(1, 0, &sInfoChanged);
    for (int i = 0; i < sBatteryCount; i++) {
        UInt64 before = sBatteries[i]->lastState;
        if (infoChanged)
            sBatteries[i]->haveInfo = false;
        sBatteries[i]->refresh(ac);
        if (sBatteries[i]->lastState != before)
            sFastLeft = kFastPolls;
    }

    UInt32 ms = kPollSlowMs;
    if (sFastLeft) {
        sFastLeft--;
        ms = kPollFastMs;
    }
    uint64_t deadline;
    clock_interval_to_deadline(ms, kMillisecondScale, &deadline);
    thread_call_enter_delayed(sPollCall, deadline);
}

// 0x80 the status changed, 0x81 the information did (a battery swapped), on either the battery or the adapter
static uacpi_status notified(uacpi_handle, uacpi_namespace_node *, uacpi_u64 value)
{
    if (value == 0x81)
        OSCompareAndSwap(0, 1, &sInfoChanged);
    if (value == 0x80 || value == 0x81) {
        sFastLeft = kFastPolls;
        // the firmware can notify while the handlers go in, the first read is still to come then
        if (sPollCall == NULL)
            return UACPI_STATUS_OK;
        thread_call_cancel(sPollCall);
        thread_call_enter(sPollCall);
    }
    return UACPI_STATUS_OK;
}

static uacpi_iteration_decision found_adapter(void *, uacpi_namespace_node *node, uacpi_u32)
{
    if (sAdapterCount >= kMaxAdapters)
        return UACPI_ITERATION_DECISION_BREAK;
    sAdapters[sAdapterCount++] = node;
    uacpi_install_notify_handler(node, notified, UACPI_NULL);
    const char *p = uacpi_namespace_node_generate_absolute_path(node);
    kprintf("PDACPIBattery: AC adapter %s\n", p ? p : "?");
    if (p) uacpi_free_absolute_path(p);
    return UACPI_ITERATION_DECISION_CONTINUE;
}

static uacpi_iteration_decision found_battery(void *, uacpi_namespace_node *node, uacpi_u32)
{
    if (sBatteryCount >= kMaxBatteries)
        return UACPI_ITERATION_DECISION_BREAK;
    PDACPIBattery *b = new PDACPIBattery;
    if (b == NULL || !b->init()) {
        OSSafeReleaseNULL(b);
        return UACPI_ITERATION_DECISION_CONTINUE;
    }
    b->node = node;
    b->lastState = kUnknown;
    const char *p = uacpi_namespace_node_generate_absolute_path(node);
    strlcpy(b->path, p ? p : "?", sizeof(b->path));
    if (p) uacpi_free_absolute_path(p);
    b->setName("AppleSmartBattery");
    b->setProperty("ACPIPath", b->path);
    b->setLoc(sBatteryCount);
    sBatteries[sBatteryCount++] = b;
    uacpi_install_notify_handler(node, notified, UACPI_NULL);
    kprintf("PDACPIBattery: battery %s\n", b->path);
    return UACPI_ITERATION_DECISION_CONTINUE;
}

// once the namespace is up and the EC runs, since battery methods read EC fields
void pd_acpi_battery_start(IOService *provider)
{
    sProvider = provider;
    uacpi_find_devices("ACPI0003", found_adapter, UACPI_NULL);
    uacpi_find_devices("PNP0C0A", found_battery, UACPI_NULL);
    if (sBatteryCount == 0 && sAdapterCount == 0)
        return;

    sPollCall = thread_call_allocate(poll, NULL);
    // the first read happens here, so the registry has the values when the service appears
    poll(NULL, NULL);
    for (int i = 0; i < sBatteryCount; i++) {
        sBatteries[i]->attach(sProvider);
        sBatteries[i]->registerService();
    }
}
