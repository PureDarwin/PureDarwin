// PDCalendarShims.h - the NSCalendar operations CFCalendar's variadic functions stand in for, as plain C calls
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#ifndef PDCALENDARSHIMS_H
#define PDCALENDARSHIMS_H

#include <CoreFoundation/CoreFoundation.h>

CF_EXTERN_C_BEGIN

// the date component fields in a fixed order, an unset one is LONG_MAX
enum {
	kPDCalEra, kPDCalYear, kPDCalMonth, kPDCalDay, kPDCalHour, kPDCalMinute, kPDCalSecond, kPDCalNanosecond,
	kPDCalWeekday, kPDCalWeekdayOrdinal, kPDCalQuarter, kPDCalWeekOfMonth, kPDCalWeekOfYear, kPDCalYearForWeekOfYear,
	kPDCalLeapMonth, kPDCalFieldCount
};

typedef struct {
	long v[kPDCalFieldCount];
} PDCalFields;

// the NSCalendar unit bit of a field, 0 for none
unsigned long PDCalUnitOfField(int field);

Boolean PDCalComponents(CFCalendarRef calendar, unsigned long units, double at, PDCalFields *out);
Boolean PDCalDateFromComponents(CFCalendarRef calendar, const PDCalFields *fields, CFTimeZoneRef zone, double *at);
Boolean PDCalAdd(CFCalendarRef calendar, const PDCalFields *fields, Boolean wrap, double *at);
Boolean PDCalDifference(CFCalendarRef calendar, unsigned long units, double from, double to, PDCalFields *out);
CFRange PDCalMinimumRange(CFCalendarRef calendar, unsigned long unit);
CFRange PDCalMaximumRange(CFCalendarRef calendar, unsigned long unit);
CFRange PDCalRange(CFCalendarRef calendar, unsigned long smaller, unsigned long larger, double at);
CFIndex PDCalOrdinality(CFCalendarRef calendar, unsigned long smaller, unsigned long larger, double at);
Boolean PDCalInterval(CFCalendarRef calendar, unsigned long unit, double at, double *start, double *length);
Boolean PDCalIsWeekend(CFCalendarRef calendar, double at);

CF_EXTERN_C_END

#endif
