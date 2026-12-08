// PDCalendarShims.m - NSCalendar behind plain C calls for the Swift Calendar backend on CoreFoundation
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
#include <limits.h>
#import <Foundation/Foundation.h>
#import "PDCalendarShims.h"

static const NSCalendarUnit kUnits[kPDCalFieldCount] = {
	NSCalendarUnitEra, NSCalendarUnitYear, NSCalendarUnitMonth, NSCalendarUnitDay, NSCalendarUnitHour, NSCalendarUnitMinute,
	NSCalendarUnitSecond, NSCalendarUnitNanosecond, NSCalendarUnitWeekday, NSCalendarUnitWeekdayOrdinal, NSCalendarUnitQuarter,
	NSCalendarUnitWeekOfMonth, NSCalendarUnitWeekOfYear, NSCalendarUnitYearForWeekOfYear, 0
};

unsigned long PDCalUnitOfField(int field)
{
	return (field >= 0 && field < kPDCalFieldCount) ? (unsigned long)kUnits[field] : 0;
}

static NSDateComponents *toNS(const PDCalFields *f)
{
	NSDateComponents *c = [[[NSDateComponents alloc] init] autorelease];

	for (int i = 0; i < kPDCalLeapMonth; i++)
		[c setValue:f->v[i] forComponent:kUnits[i]];
	if (f->v[kPDCalLeapMonth] != LONG_MAX)
		[c setLeapMonth:f->v[kPDCalLeapMonth] != 0];
	return c;
}

static void fromNS(NSDateComponents *c, unsigned long units, PDCalFields *out)
{
	for (int i = 0; i < kPDCalFieldCount; i++)
		out->v[i] = LONG_MAX;
	for (int i = 0; i < kPDCalLeapMonth; i++) {
		if (units & kUnits[i])
			out->v[i] = [c valueForComponent:kUnits[i]];
	}
	if (units & NSCalendarUnitMonth)
		out->v[kPDCalLeapMonth] = [c isLeapMonth] ? 1 : 0;
}

#define CAL ((NSCalendar *)calendar)
#define DATE(at) [NSDate dateWithTimeIntervalSinceReferenceDate:(at)]

Boolean PDCalComponents(CFCalendarRef calendar, unsigned long units, double at, PDCalFields *out)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
	NSDateComponents *c = [CAL components:(NSCalendarUnit)units fromDate:DATE(at)];

	if (c != nil)
		fromNS(c, units, out);
	[pool drain];
	return c != nil;
}

Boolean PDCalDateFromComponents(CFCalendarRef calendar, const PDCalFields *fields, CFTimeZoneRef zone, double *at)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
	NSCalendar *use = CAL;
	NSDate *d;

	if (zone != NULL && ![(NSTimeZone *)zone isEqual:[CAL timeZone]]) {
		use = [[CAL copy] autorelease];
		[use setTimeZone:(NSTimeZone *)zone];
	}
	d = [use dateFromComponents:toNS(fields)];
	if (d != nil)
		*at = [d timeIntervalSinceReferenceDate];
	[pool drain];
	return d != nil;
}

Boolean PDCalAdd(CFCalendarRef calendar, const PDCalFields *fields, Boolean wrap, double *at)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
	NSDate *d = [CAL dateByAddingComponents:toNS(fields) toDate:DATE(*at) options:wrap ? NSCalendarWrapComponents : 0];

	if (d != nil)
		*at = [d timeIntervalSinceReferenceDate];
	[pool drain];
	return d != nil;
}

Boolean PDCalDifference(CFCalendarRef calendar, unsigned long units, double from, double to, PDCalFields *out)
{
	NSAutoreleasePool *pool = [[NSAutoreleasePool alloc] init];
	NSDateComponents *c = [CAL components:(NSCalendarUnit)units fromDate:DATE(from) toDate:DATE(to) options:0];

	if (c != nil)
		fromNS(c, units, out);
	[pool drain];
	return c != nil;
}

static CFRange cfRange(NSRange r)
{
	return r.location == NSNotFound ? CFRangeMake(kCFNotFound, 0) : CFRangeMake((CFIndex)r.location, (CFIndex)r.length);
}

CFRange PDCalMinimumRange(CFCalendarRef calendar, unsigned long unit)
{
	return cfRange([CAL minimumRangeOfUnit:(NSCalendarUnit)unit]);
}

CFRange PDCalMaximumRange(CFCalendarRef calendar, unsigned long unit)
{
	return cfRange([CAL maximumRangeOfUnit:(NSCalendarUnit)unit]);
}

CFRange PDCalRange(CFCalendarRef calendar, unsigned long smaller, unsigned long larger, double at)
{
	return cfRange([CAL rangeOfUnit:(NSCalendarUnit)smaller inUnit:(NSCalendarUnit)larger forDate:DATE(at)]);
}

CFIndex PDCalOrdinality(CFCalendarRef calendar, unsigned long smaller, unsigned long larger, double at)
{
	NSUInteger o = [CAL ordinalityOfUnit:(NSCalendarUnit)smaller inUnit:(NSCalendarUnit)larger forDate:DATE(at)];

	return o == NSNotFound ? kCFNotFound : (CFIndex)o;
}

Boolean PDCalInterval(CFCalendarRef calendar, unsigned long unit, double at, double *start, double *length)
{
	NSDate *s = nil;
	NSTimeInterval l = 0;

	if (![CAL rangeOfUnit:(NSCalendarUnit)unit startDate:&s interval:&l forDate:DATE(at)])
		return false;
	*start = [s timeIntervalSinceReferenceDate];
	*length = l;
	return true;
}

Boolean PDCalIsWeekend(CFCalendarRef calendar, double at)
{
	return [CAL isDateInWeekend:DATE(at)];
}
