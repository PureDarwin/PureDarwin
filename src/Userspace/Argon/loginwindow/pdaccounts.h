// pdaccounts.h - local accounts stored the macOS way, one dslocal plist per user
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#ifndef PDACCOUNTS_H
#define PDACCOUNTS_H

#include <CoreFoundation/CoreFoundation.h>
#include <sys/types.h>

#define PDA_NODE "/var/db/dslocal/nodes/Default"
#define PDA_USERS PDA_NODE "/users"
#define PDA_GROUPS PDA_NODE "/groups"
#define PDA_INDEX PDA_NODE "/users.passwd"
#define PDA_FIRST_UID 501
#define PDA_LOGINWINDOW_PREFS "/Library/Preferences/com.apple.loginwindow.plist"
#define PDA_STAFF_GID 20
#define PDA_ADMIN_GID 80
#define PDA_FIRST_GID 501

// a user record as a mutable dictionary of attribute arrays, NULL when there is none
CFMutableDictionaryRef pda_copy_user(const char *name);

// the first string of an attribute, copied into buf
int pda_attr(CFDictionaryRef rec, const char *key, char *buf, size_t len);
void pda_set_attr(CFMutableDictionaryRef rec, const char *key, const char *value);

// writes the record root-only and refreshes the public index
int pda_write_user(CFDictionaryRef rec);
int pda_delete_user(const char *name);

// every user name, sorted, the caller releases the array
CFArrayRef pda_copy_user_names(void);
uid_t pda_next_uid(void);

// SALTED-SHA512-PBKDF2 in ShadowHashData, as macOS stores it
int pda_set_password(CFMutableDictionaryRef rec, const char *password);
int pda_check_password(CFDictionaryRef rec, const char *password);

// for root callers that only have a name, like sshd: 1 matches, 0 does not, -1 when dslocal has no such user
// an unknown user still costs one derivation so the answer can't be timed
int pda_verify_password(const char *name, const char *password);

// 1 when the account has a password set or is locked with "*", 0 when it has none, -1 when dslocal has no such user
// the console and anything else that asks "has this person chosen a password yet" reads the record here
int pda_has_password(const char *name);

// the account the console logs in without a password: loginwindow's autoLoginUser, else the first person
// (the lowest uid from PDA_FIRST_UID up), copied into buf
// 1 when that account has no password yet and so gets in, 0 when it has one, -1 when dslocal has no people
int pda_console_autologin(char *buf, size_t len);

// the hash-free passwd-format index libinfo reads for processes that are not root
int pda_write_index(void);

// the user whose uid this is, NULL when dslocal has none
CFMutableDictionaryRef pda_copy_user_by_uid(uid_t uid);

// group records sit beside the users, readable by everyone since they hold no secrets
CFMutableDictionaryRef pda_copy_group(const char *name);
int pda_write_group(CFDictionaryRef rec);
int pda_delete_group(const char *name);
CFArrayRef pda_copy_group_names(void);
gid_t pda_next_gid(void);

// a new group record, admin keeps macOS's gid 80
CFMutableDictionaryRef pda_new_group(const char *name, gid_t gid);

// membership by short name in the users attribute, creating admin when it is missing
int pda_group_add_member(const char *group, const char *user);
int pda_group_remove_member(const char *group, const char *user);
int pda_group_has_member(const char *group, const char *user);

// takes a user out of every group, for when the account goes
void pda_remove_from_all_groups(const char *user);

// a whole new account: record, home folder and admin membership, 0 or -1 with errno
// real and shell may be NULL, uid 0 picks the next free one
int pda_create_user(const char *name, const char *real, uid_t uid, const char *shell, const char *password, int admin);

// the record and its group memberships, and the home under /Users when remove_home is set
int pda_remove_user(const char *name, int remove_home);

// a short name dslocal takes as a record: letters, digits, '_', '-' and '.', with no leading '-' or '.'
int pda_valid_name(const char *name);

// one writer at a time over every record, for a read, change and write as one step: 0, or -1 with errno
// root only, held until pda_unlock or the process ends, taking it twice is fine
int pda_lock(void);
void pda_unlock(void);

// whether the account is somebody who logs in: not one whose shell is false or nologin, nor one with a locked
// password ("*" and no hash), which is what installers make for services
int pda_is_person(CFDictionaryRef rec);

// a uid or gid as text, whole and in range
int pda_parse_id(const char *text, uid_t *id);

// whether a record file is there at all, readable or not, so a damaged one is never taken for a free name
int pda_user_exists(const char *name);
int pda_group_exists(const char *name);

#endif
