// secd.c - keychain item daemon, Apple's item server behind the com.apple.securityd.xpc service
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Apple's server.c also dispatches the iCloud sync, escrow and Octagon operations, none of which
// exist here. This front end serves the item operations Security.framework's client sends and
// answers everything else with errSecUnimplemented.

#include <CoreFoundation/CoreFoundation.h>
#include <Security/SecItem.h>
#include <Security/SecItemPriv.h>
#include <Security/SecTask.h>
#include <Security/SecuritydXPC.h>
#include <ipc/securityd_client.h>
#include <ipc/server_entitlement_helpers.h>
#include <utilities/SecCFError.h>
#include <utilities/SecCFWrappers.h>
#include <utilities/SecDb.h>
#include <utilities/SecXPCError.h>
#include <utilities/debugging.h>
#include "keychain/securityd/SecItemServer.h"
#include <bsm/libbsm.h>
#include <xpc/private.h>
#include <xpc/xpc.h>
#include <dispatch/dispatch.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// every client of one user also gets this group, standing in for the shared login keychain
#define PD_SHARED_ACCESS_GROUP CFSTR("com.apple.puredarwin.shared")

// PD_SECD_TRACE=1 logs every request and its outcome to stderr
static bool trace;

static CFDataRef copy_musr_for_uid(uid_t uid)
{
    // root keeps the single-user view, other users get a view of their own
    if (uid == 0)
        return NULL;
    uint8_t uuid[16] = { 0x50, 0x44, 0x55, 0x53, 0x45, 0x52, 0x00, 0x01 };
    memcpy(uuid + 12, &uid, sizeof(uid));
    return CFDataCreate(NULL, uuid, sizeof(uuid));
}

static bool fill_client(SecurityClient *client, xpc_connection_t connection)
{
    audit_token_t token = {};
    xpc_connection_get_audit_token(connection, &token);
    memset(client, 0, sizeof(*client));
    client->uid = xpc_connection_get_euid(connection);
    client->musr = copy_musr_for_uid(client->uid);
    client->task = SecTaskCreateWithAuditToken(NULL, token);

    CFMutableArrayRef groups = CFArrayCreateMutable(NULL, 0, &kCFTypeArrayCallBacks);
    CFArrayRef entitled = client->task ? SecTaskCopyAccessGroups(client->task) : NULL;
    if (entitled)
        CFArrayAppendArray(groups, entitled, CFRangeMake(0, CFArrayGetCount(entitled)));
    CFReleaseNull(entitled);
    if (!CFArrayContainsValue(groups, CFRangeMake(0, CFArrayGetCount(groups)), PD_SHARED_ACCESS_GROUP))
        CFArrayAppendValue(groups, PD_SHARED_ACCESS_GROUP);
    client->accessGroups = groups;
    client->applicationIdentifier = client->task ? SecTaskCopyApplicationIdentifier(client->task) : NULL;
    return true;
}

static void release_client(SecurityClient *client)
{
    CFReleaseNull(client->task);
    CFReleaseNull(client->accessGroups);
    CFReleaseNull(client->musr);
    CFReleaseNull(client->applicationIdentifier);
}

static void handle_message(xpc_connection_t connection, xpc_object_t event)
{
    xpc_object_t reply = xpc_dictionary_create_reply(event);
    if (!reply)
        return;
    uint64_t op = xpc_dictionary_get_uint64(event, kSecXPCKeyOperation);
    CFErrorRef error = NULL;
    SecurityClient client;
    fill_client(&client, connection);

    switch (op) {
    case sec_item_add_id:
    case sec_item_copy_matching_id: {
        CFDictionaryRef query = SecXPCDictionaryCopyDictionary(event, kSecXPCKeyQuery, &error);
        CFTypeRef result = NULL;
        if (query) {
            bool ok = op == sec_item_add_id ? _SecItemAdd(query, &client, &result, &error)
                                            : _SecItemCopyMatching(query, &client, &result, &error);
            if (ok && result)
                SecXPCDictionarySetPListWithRepair(reply, kSecXPCKeyResult, result, true, &error);
        }
        CFReleaseNull(result);
        CFReleaseNull(query);
        break;
    }
    case sec_item_update_id: {
        CFDictionaryRef query = SecXPCDictionaryCopyDictionary(event, kSecXPCKeyQuery, &error);
        CFDictionaryRef attrs = query ? SecXPCDictionaryCopyDictionary(event, kSecXPCKeyAttributesToUpdate, &error) : NULL;
        if (attrs)
            xpc_dictionary_set_bool(reply, kSecXPCKeyResult, _SecItemUpdate(query, attrs, &client, &error));
        CFReleaseNull(attrs);
        CFReleaseNull(query);
        break;
    }
    case sec_item_delete_id: {
        CFDictionaryRef query = SecXPCDictionaryCopyDictionary(event, kSecXPCKeyQuery, &error);
        if (query)
            xpc_dictionary_set_bool(reply, kSecXPCKeyResult, _SecItemDelete(query, &client, &error));
        CFReleaseNull(query);
        break;
    }
    default:
        SecError(errSecUnimplemented, &error, CFSTR("secd: operation %llu is not served"), (unsigned long long)op);
        break;
    }

    if (trace) {
        CFStringRef desc = error ? CFCopyDescription(error) : NULL;
        char buf[512] = "ok";
        if (desc)
            CFStringGetCString(desc, buf, sizeof(buf), kCFStringEncodingUTF8);
        fprintf(stderr, "secd: uid %d op %llu: %s\n", client.uid, (unsigned long long)op, buf);
        CFReleaseNull(desc);
    }
    if (error) {
        xpc_object_t xerr = SecCreateXPCObjectWithCFError(error);
        if (xerr) {
            xpc_dictionary_set_value(reply, kSecXPCKeyError, xerr);
            xpc_release(xerr);
        }
        CFReleaseNull(error);
    }
    xpc_connection_send_message(connection, reply);
    xpc_release(reply);
    release_client(&client);
}

int main(int argc, char *argv[])
{
    (void)argc;
    (void)argv;
    signal(SIGPIPE, SIG_IGN);
    trace = getenv("PD_SECD_TRACE") != NULL;
    _SecDbServerSetup();

    const char *name = getenv("PD_SECD_SERVICE");
    if (!name)
        name = kSecuritydXPCServiceName;
    dispatch_queue_t queue = dispatch_queue_create("com.apple.secd.xpc", DISPATCH_QUEUE_CONCURRENT);
    xpc_connection_t listener = xpc_connection_create_mach_service(name, queue, XPC_CONNECTION_MACH_SERVICE_LISTENER);
    if (!listener) {
        fprintf(stderr, "secd: cannot listen on %s\n", name);
        return 1;
    }
    xpc_connection_set_event_handler(listener, ^(xpc_object_t peer) {
        if (xpc_get_type(peer) != XPC_TYPE_CONNECTION)
            return;
        xpc_connection_t connection = (xpc_connection_t)peer;
        xpc_connection_set_target_queue(connection, queue);
        xpc_connection_set_event_handler(connection, ^(xpc_object_t event) {
            if (xpc_get_type(event) == XPC_TYPE_DICTIONARY)
                handle_message(connection, event);
        });
        xpc_connection_resume(connection);
    });
    xpc_connection_resume(listener);
    dispatch_main();
}
