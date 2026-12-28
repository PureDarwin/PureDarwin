// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// the raw tables that describe the machine's devices, for bug reports. Root only, since tables can hold serial
// numbers, and not as a property, which everybody could read. MSDM and SLIC hold licence keys and are never given out

#include <IOKit/IOLib.h>
#include <IOKit/IOUserClient.h>

extern "C" {
#include <uacpi/uacpi.h>
#include <uacpi/tables.h>
#include <uacpi/acpi.h>
}

#include "PDACPIPlatformExpert.h"

static const char *const kTables[] = { "DSDT", "SSDT", "FACP", "APIC", "ECDT" };

class PDACPITablesClient : public IOUserClient {
    OSDeclareDefaultStructors(PDACPITablesClient);

    static IOReturn read(OSObject *target, void *reference, IOExternalMethodArguments *args);

public:
    IOReturn clientClose(void) override;
    IOReturn externalMethod(uint32_t selector, IOExternalMethodArguments *args, IOExternalMethodDispatch *dispatch,
                            OSObject *target, void *reference) override;
};

OSDefineMetaClassAndStructors(PDACPITablesClient, IOUserClient);

IOReturn PDACPITablesClient::clientClose(void)
{
    terminate();
    return kIOReturnSuccess;
}

// in: the number of the table. out: its length and as much of it as fits
IOReturn PDACPITablesClient::read(OSObject *, void *, IOExternalMethodArguments *args)
{
    uint64_t left = args->scalarInput[0];

    for (unsigned i = 0; i < sizeof(kTables) / sizeof(kTables[0]); i++) {
        for (uacpi_size n = 0; ; n++) {
            uacpi_table table;

            if (uacpi_table_find_nth_by_signature(kTables[i], n, &table) != UACPI_STATUS_OK)
                break;
            if (left-- != 0) {
                uacpi_table_unref(&table);
                continue;
            }
            UInt32 length = table.hdr->length;
            IOReturn ret = kIOReturnSuccess;

            args->scalarOutput[0] = length;
            if (args->structureOutputDescriptor != NULL) {
                IOMemoryDescriptor *md = args->structureOutputDescriptor;
                IOByteCount size = md->getLength() < length ? md->getLength() : length;

                ret = md->prepare(kIODirectionIn);
                if (ret == kIOReturnSuccess) {
                    if (md->writeBytes(0, table.ptr, size) != size)
                        ret = kIOReturnVMError;
                    md->complete(kIODirectionIn);
                }
                args->structureOutputDescriptorSize = (uint32_t)size;
            } else if (args->structureOutput != NULL) {
                if (args->structureOutputSize > length)
                    args->structureOutputSize = length;
                bcopy(table.ptr, args->structureOutput, args->structureOutputSize);
            }
            uacpi_table_unref(&table);
            return ret;
        }
    }
    return kIOReturnNotFound;
}

IOReturn PDACPITablesClient::externalMethod(uint32_t selector, IOExternalMethodArguments *args,
                                            IOExternalMethodDispatch *, OSObject *, void *reference)
{
    static const IOExternalMethodDispatch method = { &PDACPITablesClient::read, 1, 0, 1, kIOUCVariableStructureSize };

    if (selector != 0)
        return kIOReturnBadArgument;
    if (clientHasPrivilege(current_task(), kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
        return kIOReturnNotPrivileged;
    return IOUserClient::externalMethod(selector, args, (IOExternalMethodDispatch *)&method, this, reference);
}

// the form with properties, the one without loses the reason of a refusal
IOReturn PDACPIPlatformExpert::newUserClient(task_t owningTask, void *securityID, UInt32 type,
                                             OSDictionary *properties, IOUserClient **handler)
{
    if (type != kPDACPITablesClientType)
        return IOACPIPlatformExpert::newUserClient(owningTask, securityID, type, properties, handler);
    if (IOUserClient::clientHasPrivilege(securityID, kIOClientPrivilegeAdministrator) != kIOReturnSuccess)
        return kIOReturnNotPrivileged;

    PDACPITablesClient *client = new PDACPITablesClient;
    if (client == NULL)
        return kIOReturnNoMemory;
    if (!client->initWithTask(owningTask, securityID, type) || !client->attach(this)) {
        client->release();
        return kIOReturnError;
    }
    if (!client->start(this)) {
        client->detach(this);
        client->release();
        return kIOReturnError;
    }
    *handler = client;
    return kIOReturnSuccess;
}
