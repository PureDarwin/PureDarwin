// pd_soft_keybag.c - software stand-in for the AppleKeyStore keybag that wraps keychain item keys
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// There is no Secure Enclave or AppleKeyStore. Each item's bulk key is wrapped with AES key wrap
// (RFC 3394, the same 8 byte growth AppleKeyStore's wrap has) under a key for its protection class,
// derived with HMAC-SHA256 from a 256 bit master key in a root-only file. That keeps item secrets
// out of keychain-2.db by itself, but anyone who can read the key file can read every item.

#include <CoreFoundation/CoreFoundation.h>
#include <CommonCrypto/CommonHMAC.h>
#include <CommonCrypto/CommonSymmetricKeywrap.h>
#include <Security/SecBase.h>
#include <utilities/SecCFError.h>
#include <dispatch/dispatch.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "keychain/securityd/SecKeybagSupport.h"

#define PD_KEYBAG_DIR "/var/db/secd"
#define PD_KEYBAG_FILE PD_KEYBAG_DIR "/keybag.key"

static uint8_t master_key[32];
static bool master_loaded;

static bool read_all(int fd, uint8_t *buf, size_t len)
{
    while (len) {
        ssize_t n = read(fd, buf, len);
        if (n <= 0)
            return false;
        buf += n;
        len -= (size_t)n;
    }
    return true;
}

static void load_master_key(void)
{
    mkdir(PD_KEYBAG_DIR, 0700);
    int fd = open(PD_KEYBAG_FILE, O_RDONLY | O_NOFOLLOW);
    if (fd >= 0) {
        struct stat st;
        // a key file other users can read is not used, items it wrapped stay unreadable
        if (fstat(fd, &st) == 0 && st.st_size == sizeof(master_key) && (st.st_mode & 077) == 0)
            master_loaded = read_all(fd, master_key, sizeof(master_key));
        close(fd);
        return;
    }
    if (errno != ENOENT)
        return;
    arc4random_buf(master_key, sizeof(master_key));
    fd = open(PD_KEYBAG_FILE, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0)
        return;
    bool ok = write(fd, master_key, sizeof(master_key)) == (ssize_t)sizeof(master_key) && fsync(fd) == 0;
    close(fd);
    if (ok)
        master_loaded = true;
    else
        unlink(PD_KEYBAG_FILE);
}

static void class_key(keybag_handle_t keybag, keyclass_t keyclass, uint8_t out[CC_SHA256_DIGEST_LENGTH])
{
    static const char label[] = "puredarwin keybag class key";
    uint8_t info[sizeof(label) + 8];
    memcpy(info, label, sizeof(label));
    int32_t bag = keybag;
    uint32_t cls = (uint32_t)keyclass;
    memcpy(info + sizeof(label), &bag, 4);
    memcpy(info + sizeof(label) + 4, &cls, 4);
    CCHmac(kCCHmacAlgSHA256, master_key, sizeof(master_key), info, sizeof(info), out);
}

bool pd_soft_keybag_crypt(CFTypeRef operation, keybag_handle_t keybag, keyclass_t keyclass,
                          uint32_t textLength, const uint8_t *source, keyclass_t *actual_class,
                          CFMutableDataRef dest, CFErrorRef *error)
{
    static dispatch_once_t once;
    dispatch_once(&once, ^{ load_master_key(); });
    if (!master_loaded)
        return SecError(errSecNotAvailable, error, CFSTR("ks_crypt: keybag key %s unavailable"), PD_KEYBAG_FILE);

    uint8_t key[CC_SHA256_DIGEST_LENGTH];
    class_key(keybag, keyclass, key);
    size_t dest_len = (size_t)CFDataGetLength(dest);
    int rc;
    bool encrypt = CFEqual(operation, kAKSKeyOpEncrypt);
    if (encrypt) {
        if (dest_len < (size_t)textLength + 8 || textLength % 8 || textLength < 16) {
            memset(key, 0, sizeof(key));
            return SecError(errSecParam, error, CFSTR("ks_crypt: cannot wrap %u bytes (class %d)"), textLength, keyclass);
        }
        dest_len = CCSymmetricWrappedSize(kCCWRAPAES, textLength);
        rc = CCSymmetricKeyWrap(kCCWRAPAES, CCrfc3394_iv, CCrfc3394_ivLen, key, sizeof(key),
                                source, textLength, CFDataGetMutableBytePtr(dest), &dest_len);
    } else {
        if (textLength < 24 || dest_len + 8 < textLength) {
            memset(key, 0, sizeof(key));
            return SecError(errSecDecode, error, CFSTR("ks_crypt: cannot unwrap %u bytes (class %d)"), textLength, keyclass);
        }
        dest_len = CCSymmetricUnwrappedSize(kCCWRAPAES, textLength);
        rc = CCSymmetricKeyUnwrap(kCCWRAPAES, CCrfc3394_iv, CCrfc3394_ivLen, key, sizeof(key),
                                  source, textLength, CFDataGetMutableBytePtr(dest), &dest_len);
    }
    memset(key, 0, sizeof(key));
    if (rc != 0)
        return SecError(errSecDecode, error, CFSTR("ks_crypt: key %s failed (%d, class %d)"), encrypt ? "wrap" : "unwrap", rc, keyclass);
    CFDataSetLength(dest, (CFIndex)dest_len);
    if (encrypt && actual_class)
        *actual_class = keyclass;
    return true;
}
