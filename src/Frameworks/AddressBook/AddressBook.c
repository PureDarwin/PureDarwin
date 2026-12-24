// AddressBook.c - the framework apps link but call nothing from, there being no contacts store
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

#include <CoreFoundation/CoreFoundation.h>

typedef struct __ABAddressBookRef *ABAddressBookRef;

ABAddressBookRef ABGetSharedAddressBook(void)
{
    return NULL;
}

// property names and labels, the values Address Book stores them under
#define AB_STR(name, value) const CFStringRef name = CFSTR(value);
AB_STR(kABFirstNameProperty, "First")
AB_STR(kABLastNameProperty, "Last")
AB_STR(kABMiddleNameProperty, "Middle")
AB_STR(kABMaidenNameProperty, "Maiden")
AB_STR(kABNicknameProperty, "Nickname")
AB_STR(kABTitleProperty, "Title")
AB_STR(kABSuffixProperty, "Suffix")
AB_STR(kABOrganizationProperty, "Organization")
AB_STR(kABJobTitleProperty, "JobTitle")
AB_STR(kABBirthdayProperty, "Birthday")
AB_STR(kABNoteProperty, "Note")
AB_STR(kABAddressProperty, "Address")
AB_STR(kABPhoneProperty, "Phone")
AB_STR(kABURLsProperty, "URLs")
AB_STR(kABUIDProperty, "UID")
AB_STR(kABOtherDatesProperty, "ABDate")
AB_STR(kABRelatedNamesProperty, "ABRelatedNames")
AB_STR(kABPersonFlags, "ABPersonFlags")
AB_STR(kABDepartmentProperty, "ABDepartment")
AB_STR(kABHomePageProperty, "HomePage")
AB_STR(kABInstantMessageProperty, "InstantMessage")
AB_STR(kABModificationDateProperty, "Modification")
AB_STR(kABDatabaseChangedExternallyNotification, "kABDatabaseChangedExternallyNotification")
AB_STR(kABInsertedRecords, "kABInsertedRecords")
AB_STR(kABUpdatedRecords, "kABUpdatedRecords")
AB_STR(kABDeletedRecords, "kABDeletedRecords")
AB_STR(kABGroupNameProperty, "GroupName")
AB_STR(kABAddressStreetKey, "Street")
AB_STR(kABAddressCityKey, "City")
AB_STR(kABAddressStateKey, "State")
AB_STR(kABAddressZIPKey, "ZIP")
AB_STR(kABAddressCountryKey, "Country")
AB_STR(kABAddressHomeLabel, "_$!<Home>!$_")
AB_STR(kABAddressWorkLabel, "_$!<Work>!$_")
AB_STR(kABEmailHomeLabel, "_$!<Home>!$_")
AB_STR(kABEmailWorkLabel, "_$!<Work>!$_")
AB_STR(kABPhoneHomeLabel, "_$!<Home>!$_")
AB_STR(kABPhoneWorkLabel, "_$!<Work>!$_")
AB_STR(kABPhoneMobileLabel, "_$!<Mobile>!$_")
AB_STR(kABPhoneMainLabel, "_$!<Main>!$_")
AB_STR(kABPhoneHomeFAXLabel, "_$!<HomeFAX>!$_")
AB_STR(kABPhoneWorkFAXLabel, "_$!<WorkFAX>!$_")
AB_STR(kABPhonePagerLabel, "_$!<Pager>!$_")
AB_STR(kABHomePageLabel, "_$!<HomePage>!$_")
AB_STR(kABAnniversaryLabel, "_$!<Anniversary>!$_")
AB_STR(kABSpouseLabel, "_$!<Spouse>!$_")

typedef void *ABRecordRef, *ABPersonRef, *ABGroupRef, *ABMultiValueRef;

static CFArrayRef emptyArray(void)
{
    return CFArrayCreate(NULL, NULL, 0, &kCFTypeArrayCallBacks);
}

// the book is empty: no people, groups or me card
CFArrayRef ABCopyArrayOfAllPeople(ABAddressBookRef addressBook) { return emptyArray(); }
CFArrayRef ABCopyArrayOfAllGroups(ABAddressBookRef addressBook) { return emptyArray(); }
ABRecordRef ABCopyRecordForUniqueId(ABAddressBookRef addressBook, CFStringRef uniqueId) { return NULL; }
ABPersonRef ABGetMe(ABAddressBookRef addressBook) { return NULL; }
CFArrayRef ABGroupCopyArrayOfAllMembers(ABGroupRef group) { return emptyArray(); }
CFArrayRef ABGroupCopyArrayOfAllSubgroups(ABGroupRef group) { return emptyArray(); }
CFTypeRef ABRecordCopyValue(ABRecordRef record, CFStringRef property) { return NULL; }
CFIndex ABMultiValueCount(ABMultiValueRef multiValue) { return 0; }
CFTypeRef ABMultiValueCopyValueAtIndex(ABMultiValueRef multiValue, CFIndex index) { return NULL; }
CFStringRef ABMultiValueCopyLabelAtIndex(ABMultiValueRef multiValue, CFIndex index) { return NULL; }
CFStringRef ABMultiValueCopyPrimaryIdentifier(ABMultiValueRef multiValue) { return NULL; }
CFIndex ABMultiValueIndexForIdentifier(ABMultiValueRef multiValue, CFStringRef identifier) { return kCFNotFound; }

// street, then city, state and ZIP on one line, then country, the US layout
CFStringRef ABCreateFormattedAddressFromDictionary(ABAddressBookRef addressBook, CFDictionaryRef address)
{
    CFMutableStringRef out = CFStringCreateMutable(NULL, 0);
    CFStringRef street = address ? CFDictionaryGetValue(address, kABAddressStreetKey) : NULL;
    CFStringRef city = address ? CFDictionaryGetValue(address, kABAddressCityKey) : NULL;
    CFStringRef state = address ? CFDictionaryGetValue(address, kABAddressStateKey) : NULL;
    CFStringRef zip = address ? CFDictionaryGetValue(address, kABAddressZIPKey) : NULL;
    CFStringRef country = address ? CFDictionaryGetValue(address, kABAddressCountryKey) : NULL;
    if (street)
        CFStringAppend(out, street);
    if (city || state || zip) {
        if (CFStringGetLength(out))
            CFStringAppend(out, CFSTR("\n"));
        if (city)
            CFStringAppend(out, city);
        if (city && (state || zip))
            CFStringAppend(out, CFSTR(" "));
        if (state)
            CFStringAppend(out, state);
        if (state && zip)
            CFStringAppend(out, CFSTR(" "));
        if (zip)
            CFStringAppend(out, zip);
    }
    if (country) {
        if (CFStringGetLength(out))
            CFStringAppend(out, CFSTR("\n"));
        CFStringAppend(out, country);
    }
    return out;
}
