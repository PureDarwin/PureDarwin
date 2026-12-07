// SPDX-License-Identifier: MIT
// Copyright (c) 2026 nyg

#include <IOKit/IOLib.h>
#include <IOKit/IOService.h>

extern "C" {
#include <uacpi/uacpi.h>
#include <uacpi/namespace.h>
#include <uacpi/resources.h>
#include <uacpi/types.h>
#include <uacpi/utilities.h>
}

#include "PDSPI.h"
#include "PDACPIPlatformExpert.h"

enum { kInterruptLevel = 0x01, kInterruptActiveLow = 0x02, kInterruptShareable = 0x04 };

class PDACPISPIDevice : public IOService {
    OSDeclareDefaultStructors(PDACPISPIDevice);

public:
    using IOService::callPlatformFunction;
    virtual IOReturn callPlatformFunction(const OSSymbol *function, bool waitForFunction, void *param1,
                                          void *param2, void *param3, void *param4) APPLE_KEXT_OVERRIDE;

    uacpi_namespace_node *fNode;
};

OSDefineMetaClassAndStructors(PDACPISPIDevice, IOService);

struct SPIConnection {
    bool found;
    char controller[128];
    UInt32 frequency;
    UInt16 chipSelect;
    UInt8 mode;
    UInt8 wordSize;
    bool haveInterrupt;
    UInt32 interrupt;
    UInt32 interruptFlags;
};

static PDACPIPlatformExpert *sExpert;

IOReturn
PDACPISPIDevice::callPlatformFunction(const OSSymbol *function, bool waitForFunction, void *param1,
                                       void *param2, void *param3, void *param4)
{
    if (!function->isEqualTo(kPDACPIEvaluate)) {
        return IOService::callPlatformFunction(function, waitForFunction, param1, param2, param3, param4);
    }

    const char *method = (const char *)param1;
    const UInt64 *argument = (const UInt64 *)param2;
    UInt64 *result = (UInt64 *)param3;
    uacpi_object *arg = UACPI_NULL;
    uacpi_object_array args = { UACPI_NULL, 0 };
    uacpi_status st;

    if (argument != NULL) {
        arg = uacpi_object_create_integer(*argument);
        if (arg == UACPI_NULL) {
            return kIOReturnNoMemory;
        }
        args.objects = &arg;
        args.count = 1;
    }
    if (result != NULL) {
        st = uacpi_eval_integer(fNode, method, &args, result);
    } else {
        st = uacpi_execute(fNode, method, &args);
    }
    if (arg != UACPI_NULL) {
        uacpi_object_unref(arg);
    }
    if (st != UACPI_STATUS_OK) {
        IOLog("ACPISPI: %s %s failed: %s\n", getName(), method, uacpi_status_to_string(st));
        return kIOReturnError;
    }
    return kIOReturnSuccess;
}

static uacpi_iteration_decision
readResource(void *user, uacpi_resource *res)
{
    SPIConnection *c = (SPIConnection *)user;

    if (res->type == UACPI_RESOURCE_TYPE_SERIAL_SPI_CONNECTION && !c->found &&
        res->spi_connection.common.source.string != UACPI_NULL) {
        const uacpi_resource_spi_connection *spi = &res->spi_connection;
        c->found = true;
        strlcpy(c->controller, spi->common.source.string, sizeof(c->controller));
        c->frequency = spi->connection_speed;
        c->chipSelect = spi->device_selection;
        c->wordSize = spi->data_bit_length;
        c->mode = (spi->polarity == UACPI_SPI_START_HIGH ? 2 : 0) | (spi->phase == UACPI_SPI_PHASE_SECOND ? 1 : 0);
    } else if (res->type == UACPI_RESOURCE_TYPE_EXTENDED_IRQ && !c->haveInterrupt &&
               res->extended_irq.num_irqs > 0) {
        const uacpi_resource_extended_irq *irq = &res->extended_irq;
        c->haveInterrupt = true;
        c->interrupt = irq->irqs[0];
        c->interruptFlags = (irq->triggering == UACPI_TRIGGERING_LEVEL ? kInterruptLevel : 0) |
                            (irq->polarity == UACPI_POLARITY_ACTIVE_LOW ? kInterruptActiveLow : 0) |
                            (irq->sharing == UACPI_SHARED ? kInterruptShareable : 0);
    }
    return UACPI_ITERATION_DECISION_CONTINUE;
}

static void
publish(uacpi_namespace_node *node, const char *path)
{
    SPIConnection c;
    uacpi_u32 sta = 0;
    uacpi_u64 adr = 0;
    uacpi_namespace_node *controller = UACPI_NULL;
    uacpi_id_string *hid = UACPI_NULL;

    if (uacpi_eval_sta(node, &sta) == UACPI_STATUS_OK && !(sta & 1)) {
        return;
    }
    bzero(&c, sizeof(c));
    uacpi_for_each_device_resource(node, "_CRS", readResource, &c);
    if (!c.found) {
        IOLog("ACPISPI: %s has no SPI connection\n", path);
        return;
    }
    if (uacpi_namespace_node_find(UACPI_NULL, c.controller, &controller) != UACPI_STATUS_OK ||
        uacpi_eval_simple_integer(controller, "_ADR", &adr) != UACPI_STATUS_OK) {
        IOLog("ACPISPI: %s controller %s has no _ADR\n", path, c.controller);
        return;
    }

    PDACPISPIDevice *dev = OSTypeAlloc(PDACPISPIDevice);
    if (dev == NULL || !dev->init()) {
        OSSafeReleaseNULL(dev);
        return;
    }
    dev->fNode = node;
    if (uacpi_eval_hid(node, &hid) == UACPI_STATUS_OK) {
        dev->setName(hid->value);
        uacpi_free_id_string(hid);
    }
    dev->setProperty("acpi-path", path);
    dev->setProperty(kPDSPIControllerADR, adr, 32);
    dev->setProperty(kPDSPIChipSelect, c.chipSelect, 32);
    dev->setProperty(kPDSPIFrequency, c.frequency, 32);
    dev->setProperty(kPDSPIMode, c.mode, 32);
    dev->setProperty(kPDSPIWordSize, c.wordSize, 32);
    if (c.haveInterrupt) {
        sExpert->setNubInterruptVector(dev, c.interrupt, c.interruptFlags);
    }
    if (dev->attach(sExpert)) {
        dev->registerService();
        IOLog("ACPISPI: %s on %s (_ADR 0x%llx), chip select %u, %u Hz, mode %u, %u-bit, interrupt %d flags 0x%x\n",
              path, c.controller, adr, c.chipSelect, c.frequency, c.mode, c.wordSize,
              c.haveInterrupt ? (int)c.interrupt : -1, c.interruptFlags);
    }
    dev->release();
}

static uacpi_iteration_decision
found(void *, uacpi_namespace_node *node, uacpi_u32)
{
    const uacpi_char *path = uacpi_namespace_node_generate_absolute_path(node);

    publish(node, path);
    uacpi_free_absolute_path(path);
    return UACPI_ITERATION_DECISION_CONTINUE;
}

void
pd_acpi_publish_spi(IOService *expert)
{
    sExpert = OSDynamicCast(PDACPIPlatformExpert, expert);
    if (sExpert == NULL) {
        return;
    }
    uacpi_find_devices("APP000D", found, UACPI_NULL);
}
