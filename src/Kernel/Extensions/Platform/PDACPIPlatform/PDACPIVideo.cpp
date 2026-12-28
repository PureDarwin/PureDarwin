// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// the built-in panel as ACPI sees it (ACPI 6.5, appendix B): brightness keys arrive as notifications on the panel's
// device, and _BCL and _BCM set the level on machines whose graphics driver has no control of its own

#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>
#include <pexpert/pexpert.h>

extern "C" {
#include <uacpi/uacpi.h>
#include <uacpi/namespace.h>
#include <uacpi/notify.h>
#include <uacpi/utilities.h>
}

extern "C" void kprintf(const char *fmt, ...);

enum {
    kNotifyCycle = 0x85,
    kNotifyUp    = 0x86,
    kNotifyDown  = 0x87,
};
// _DOS: no display switching by the firmware, and no level changes of its own when the power source changes
static const uacpi_u64 kDosPolicy = 4;

static const unsigned kMaxLevels = 128;

// what IOGraphicsFamily's PDDisplayPanelACPI matches
class PDACPIBacklight : public IOService {
    OSDeclareDefaultStructors(PDACPIBacklight);

public:
    uacpi_namespace_node *node;
    UInt32 levels[kMaxLevels];      // in rising order
    unsigned count;
    UInt32 current;

    bool readLevels(void);
    IOReturn get(UInt32 *level, UInt32 *minimum, UInt32 *maximum);
    IOReturn set(UInt32 level);
    IOReturn callPlatformFunction(const OSSymbol *name, bool wait, void *p1, void *p2, void *p3, void *p4) override;
    using IOService::callPlatformFunction;
};

OSDefineMetaClassAndStructors(PDACPIBacklight, IOService);

static IOService *sExpert, *sPanel;
static PDACPIBacklight *sBacklight;
static const OSSymbol *sKeyFunction;

// boot-arg pdkeylog=1 logs every notification, EC query and GPIO event, to find out how a laptop reports its keys
bool pd_acpi_key_log(void)
{
    static int on = -1;

    if (on < 0) {
        int value = 0;
        PE_parse_boot_argn("pdkeylog", &value, sizeof(value));
        on = value != 0;
    }
    return on != 0;
}

bool PDACPIBacklight::readLevels(void)
{
    uacpi_object *obj = UACPI_NULL;
    uacpi_object_array a;

    // on some firmware this call is also what sends the keys to the system
    if (uacpi_eval_simple_package(node, "_BCL", &obj) != UACPI_STATUS_OK)
        return false;
    if (uacpi_object_get_package(obj, &a) == UACPI_STATUS_OK) {
        // the first two are the levels for mains and battery, the list of all levels follows
        for (uacpi_size i = 2; i < a.count && count < kMaxLevels; i++) {
            uacpi_u64 v = 0;
            unsigned at = 0;

            if (uacpi_object_get_integer(a.objects[i], &v) != UACPI_STATUS_OK || v > 100)
                continue;
            while (at < count && levels[at] < v)
                at++;
            if (at < count && levels[at] == v)
                continue;
            for (unsigned j = count; j > at; j--)
                levels[j] = levels[j - 1];
            levels[at] = (UInt32)v;
            count++;
        }
        uacpi_u64 full = 0;
        if (a.count > 0 && uacpi_object_get_integer(a.objects[0], &full) == UACPI_STATUS_OK)
            current = (UInt32)full;
    }
    uacpi_object_unref(obj);
    // a level of 0 may be a dark panel, the next one up is the lowest that is offered
    if (count > 1 && levels[0] == 0) {
        for (unsigned i = 1; i < count; i++)
            levels[i - 1] = levels[i];
        count--;
    }
    return count > 1;
}

IOReturn PDACPIBacklight::get(UInt32 *level, UInt32 *minimum, UInt32 *maximum)
{
    uacpi_u64 v = 0;

    if (uacpi_eval_simple_integer(node, "_BQC", &v) == UACPI_STATUS_OK && v <= 100)
        current = (UInt32)v;
    *level = current;
    *minimum = levels[0];
    *maximum = levels[count - 1];
    return kIOReturnSuccess;
}

IOReturn PDACPIBacklight::set(UInt32 level)
{
    UInt32 best = levels[0];

    // the firmware only knows the levels it listed
    for (unsigned i = 0; i < count; i++) {
        UInt32 d = levels[i] > level ? levels[i] - level : level - levels[i];
        UInt32 b = best > level ? best - level : level - best;
        if (d < b)
            best = levels[i];
    }

    uacpi_object *arg = uacpi_object_create_integer(best);
    if (arg == UACPI_NULL)
        return kIOReturnNoMemory;
    uacpi_object_array args = { &arg, 1 };
    uacpi_status st = uacpi_eval(node, "_BCM", &args, UACPI_NULL);
    uacpi_object_unref(arg);
    if (st != UACPI_STATUS_OK) {
        kprintf("PDACPIVideo: _BCM %u failed: %s\n", best, uacpi_status_to_string(st));
        return kIOReturnIOError;
    }
    current = best;
    return kIOReturnSuccess;
}

IOReturn PDACPIBacklight::callPlatformFunction(const OSSymbol *name, bool wait, void *p1, void *p2, void *p3, void *p4)
{
    if (name->isEqualTo("PDBacklightGet"))
        return get((UInt32 *)p1, (UInt32 *)p2, (UInt32 *)p3);
    if (name->isEqualTo("PDBacklightSet"))
        return set((UInt32)(uintptr_t)p1);
    return IOService::callPlatformFunction(name, wait, p1, p2, p3, p4);
}

// whichever driver has the panel, PDDisplayPanel steps its level
static uacpi_status notified(uacpi_handle, uacpi_namespace_node *, uacpi_u64 value)
{
    if (value != kNotifyUp && value != kNotifyDown && value != kNotifyCycle)
        return UACPI_STATUS_OK;
    if (sPanel == NULL) {
        OSDictionary *match = IOService::serviceMatching("PDDisplayPanel");
        if (match != NULL) {
            sPanel = IOService::copyMatchingService(match);
            match->release();
        }
    }
    // these come without a release
    if (sPanel != NULL && value != kNotifyCycle)
        sPanel->callPlatformFunction(sKeyFunction, false, (void *)(uintptr_t)(value == kNotifyUp), (void *)2, NULL, NULL);
    return UACPI_STATUS_OK;
}

static uacpi_status logged(uacpi_handle, uacpi_namespace_node *node, uacpi_u64 value)
{
    const uacpi_char *path = uacpi_namespace_node_generate_absolute_path(node);
    kprintf("PDACPIPlatform: notify %s 0x%llx\n", path ? path : "?", (unsigned long long)value);
    if (path)
        uacpi_free_absolute_path(path);

    // a WMI device says more about its event through _WED
    uacpi_namespace_node *wed = UACPI_NULL;
    if (uacpi_namespace_node_find(node, "_WED", &wed) != UACPI_STATUS_OK)
        return UACPI_STATUS_OK;
    uacpi_object *arg = uacpi_object_create_integer(value), *ret = UACPI_NULL;
    if (arg == UACPI_NULL)
        return UACPI_STATUS_OK;
    uacpi_object_array args = { &arg, 1 };
    if (uacpi_eval(node, "_WED", &args, &ret) == UACPI_STATUS_OK && ret != UACPI_NULL) {
        uacpi_u64 number;
        uacpi_data_view view;

        if (uacpi_object_get_integer(ret, &number) == UACPI_STATUS_OK) {
            kprintf("PDACPIPlatform: _WED gave 0x%llx\n", (unsigned long long)number);
        } else if (uacpi_object_get_string_or_buffer(ret, &view) == UACPI_STATUS_OK) {
            kprintf("PDACPIPlatform: _WED gave %u bytes:", (unsigned)view.length);
            for (uacpi_size i = 0; i < view.length && i < 16; i++)
                kprintf(" %02x", view.const_bytes[i]);
            kprintf("\n");
        }
        uacpi_object_unref(ret);
    }
    uacpi_object_unref(arg);
    return UACPI_STATUS_OK;
}

static uacpi_iteration_decision found_device(void *, uacpi_namespace_node *node, uacpi_u32)
{
    uacpi_namespace_node *bcl = UACPI_NULL, *bcm = UACPI_NULL, *dos = UACPI_NULL;

    if (uacpi_namespace_node_find(node, "_BCL", &bcl) != UACPI_STATUS_OK)
        return UACPI_ITERATION_DECISION_CONTINUE;

    uacpi_namespace_node *adapter = uacpi_namespace_node_parent(node);
    if (adapter != UACPI_NULL && uacpi_namespace_node_find(adapter, "_DOS", &dos) == UACPI_STATUS_OK) {
        uacpi_object *arg = uacpi_object_create_integer(kDosPolicy);
        if (arg != UACPI_NULL) {
            uacpi_object_array args = { &arg, 1 };
            uacpi_eval(adapter, "_DOS", &args, UACPI_NULL);
            uacpi_object_unref(arg);
        }
    }
    uacpi_install_notify_handler(node, notified, UACPI_NULL);

    PDACPIBacklight *b = new PDACPIBacklight;
    if (b == NULL || !b->init()) {
        OSSafeReleaseNULL(b);
        return UACPI_ITERATION_DECISION_CONTINUE;
    }
    b->node = node;
    bool levels = b->readLevels();
    const uacpi_char *path = uacpi_namespace_node_generate_absolute_path(node);
    kprintf("PDACPIVideo: panel %s, %u levels\n", path ? path : "?", b->count);
    // one built-in panel, the first that can be set
    if (levels && sBacklight == NULL && uacpi_namespace_node_find(node, "_BCM", &bcm) == UACPI_STATUS_OK) {
        sBacklight = b;
        b->setName("PDACPIBacklight");
        if (path)
            b->setProperty("ACPIPath", path);
        b->attach(sExpert);
    } else {
        b->release();
    }
    if (path)
        uacpi_free_absolute_path(path);
    return UACPI_ITERATION_DECISION_CONTINUE;
}

void pd_acpi_video_start(IOService *expert)
{
    sExpert = expert;
    sKeyFunction = OSSymbol::withCStringNoCopy("PDPanelBrightnessKey");
    if (pd_acpi_key_log())
        uacpi_install_notify_handler(uacpi_namespace_root(), logged, UACPI_NULL);
    uacpi_namespace_for_each_child(uacpi_namespace_root(), found_device, UACPI_NULL, UACPI_OBJECT_DEVICE_BIT,
                                   UACPI_MAX_DEPTH_ANY, UACPI_NULL);
    if (sBacklight != NULL)
        sBacklight->registerService();
}
