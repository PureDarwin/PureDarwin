// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// shared by defaults, plutil and PlistBuddy: loading and saving property lists, and printing them
// in the layouts the macOS tools use

#ifndef PD_PLISTCOMMON_H
#define PD_PLISTCOMMON_H

#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>

// a CF string as a malloc'd UTF-8 C string
char *pl_cstr(CFStringRef s);
CFStringRef pl_cfstr(const char *s);

// the whole file, or stdin for "-"
CFDataRef pl_read_file(const char *path);
int pl_write_file(const char *path, CFDataRef data);

// parse any format CF reads (xml1, binary1, openstep), mutable containers; NULL and *err set on failure
CFPropertyListRef pl_parse(CFDataRef data, CFPropertyListFormat *fmt, char **err);
CFPropertyListRef pl_load(const char *path, CFPropertyListFormat *fmt, char **err);
CFDataRef pl_serialize(CFPropertyListRef pl, CFPropertyListFormat fmt);
int pl_save(const char *path, CFPropertyListRef pl, CFPropertyListFormat fmt);

// the NeXTSTEP style layout defaults read prints
void pl_print_openstep(FILE *f, CFTypeRef v, int indent);
// the layout plutil -p prints
void pl_print_human(FILE *f, CFTypeRef v, int indent);
// JSON, 0 when the value has no JSON form (data, dates)
int pl_print_json(FILE *f, CFTypeRef v, int indent, int pretty);

// the type name plutil -type and defaults read-type use
const char *pl_type_name(CFTypeRef v);

// "yes"/"true"/"1" and their opposites, -1 when neither
int pl_parse_bool(const char *s);
CFDateRef pl_parse_date(const char *s);
CFDataRef pl_parse_hex(const char *s);

#endif
