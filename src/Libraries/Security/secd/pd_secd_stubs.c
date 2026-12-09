// pd_secd_stubs.c - what secd's item server calls in subsystems this build leaves out
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreFoundation/CoreFoundation.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// no AppleKeyStore, so no hardware AES key
bool hwaes_key_available(void)
{
    return false;
}

// the version 12 keychain schema is a developer switch on macOS, off here
static int v12_disabled(void)
{
    return 0;
}
int (*checkV12DevEnabled)(void) = v12_disabled;

// no iCloud Keychain, so no view syncs
bool SOSViewInSOSSystem(CFStringRef view)
{
    (void)view;
    return false;
}

// keychain backups wrap item keys with AppleKeyStore backup bags, which do not exist here
bool SecDbBackupCreateOrLoadBackupInfrastructure(CFErrorRef *error)
{
    if (error)
        *error = NULL;
    return false;
}

void SecDbResetBackupManager(void)
{
}

// analytics, power log and diagnostic triggers are not collected
void LKAReportKeychainUpgradeOutcome(int fromversion, int toversion, int outcome)
{
    (void)fromversion;
    (void)toversion;
    (void)outcome;
}

void LKAReportKeychainUpgradeOutcomeWithError(int fromversion, int toversion, int outcome, CFErrorRef error)
{
    (void)fromversion;
    (void)toversion;
    (void)outcome;
    (void)error;
}

void LKABackupReportStart(bool hasKeybag, bool hasPasscode, bool isEMCS)
{
    (void)hasKeybag;
    (void)hasPasscode;
    (void)isEMCS;
}

void LKABackupReportEnd(bool hasBackup, CFErrorRef error)
{
    (void)hasBackup;
    (void)error;
}

void LKAForceClose(void)
{
}

bool SecPLShouldLogRegisteredEvent(CFStringRef event)
{
    (void)event;
    return false;
}

void SecABCTrigger(CFStringRef type, CFStringRef subtype, CFStringRef subtypeContext, CFDictionaryRef payload)
{
    (void)type;
    (void)subtype;
    (void)subtypeContext;
    (void)payload;
}

// libc has no timingsafe_bcmp yet, the item server compares digests with it
int timingsafe_bcmp(const void *b1, const void *b2, size_t len)
{
    const uint8_t *p1 = b1, *p2 = b2;
    uint8_t diff = 0;
    for (size_t i = 0; i < len; i++)
        diff |= p1[i] ^ p2[i];
    return diff != 0;
}
