// Calendar_CF.swift - the non-Gregorian Calendar backend on CFCalendar, standing where FoundationInternationalization's ICU one does
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import CoreFoundation
import FoundationEssentials
internal import _PDCalendarShims

private func unit(_ c: Calendar.Component) -> UInt {
	switch c {
	case .era: return PDCalUnitOfField(Int32(kPDCalEra))
	case .year: return PDCalUnitOfField(Int32(kPDCalYear))
	case .month: return PDCalUnitOfField(Int32(kPDCalMonth))
	case .day: return PDCalUnitOfField(Int32(kPDCalDay))
	case .hour: return PDCalUnitOfField(Int32(kPDCalHour))
	case .minute: return PDCalUnitOfField(Int32(kPDCalMinute))
	case .second: return PDCalUnitOfField(Int32(kPDCalSecond))
	case .weekday: return PDCalUnitOfField(Int32(kPDCalWeekday))
	case .weekdayOrdinal: return PDCalUnitOfField(Int32(kPDCalWeekdayOrdinal))
	case .quarter: return PDCalUnitOfField(Int32(kPDCalQuarter))
	case .weekOfMonth: return PDCalUnitOfField(Int32(kPDCalWeekOfMonth))
	case .weekOfYear: return PDCalUnitOfField(Int32(kPDCalWeekOfYear))
	case .yearForWeekOfYear: return PDCalUnitOfField(Int32(kPDCalYearForWeekOfYear))
	case .nanosecond: return PDCalUnitOfField(Int32(kPDCalNanosecond))
	default: return 0
	}
}

private func swiftRange(_ r: CFRange) -> Range<Int>? {
	r.location == kCFNotFound ? nil : r.location..<(r.location + r.length)
}

private func unset() -> PDCalFields {
	var f = PDCalFields()
	withUnsafeMutableBytes(of: &f.v) { p in
		for i in 0..<kPDCalFieldCount { p.storeBytes(of: Int.max, toByteOffset: i * MemoryLayout<Int>.stride, as: Int.self) }
	}
	return f
}

private func get(_ f: PDCalFields, _ i: Int) -> Int? {
	let v = withUnsafeBytes(of: f.v) { $0.load(fromByteOffset: i * MemoryLayout<Int>.stride, as: Int.self) }
	return v == Int.max ? nil : v
}

private func set(_ f: inout PDCalFields, _ i: Int, _ value: Int?) {
	withUnsafeMutableBytes(of: &f.v) { $0.storeBytes(of: value ?? Int.max, toByteOffset: i * MemoryLayout<Int>.stride, as: Int.self) }
}

internal final class _CalendarCF: _CalendarProtocol, @unchecked Sendable {
	let identifier: Calendar.Identifier
	let cal: CFCalendar
	let _locale: Locale?
	let _timeZone: TimeZone

	required init(identifier: Calendar.Identifier, timeZone: TimeZone?, locale: Locale?, firstWeekday: Int?, minimumDaysInFirstWeek: Int?, gregorianStartDate: Date?) {
		self.identifier = identifier
		// the identifiers CF has no calendar for act as Gregorian
		cal = CFCalendarCreateWithIdentifier(nil, CFCalendarIdentifier(rawValue: cfString(Self.name(identifier)))) ?? CFCalendarCreateWithIdentifier(nil, CFCalendarIdentifier.gregorianCalendar)!
		_locale = locale
		if let locale { CFCalendarSetLocale(cal, CFLocaleCreate(nil, CFLocaleIdentifier(rawValue: cfString(locale.identifier)))) }
		let zone = timeZone ?? TimeZone.current
		_timeZone = zone
		if let z = CFTimeZoneCreateWithName(nil, cfString(zone.identifier), false) { CFCalendarSetTimeZone(cal, z) }
		if let firstWeekday { CFCalendarSetFirstWeekday(cal, firstWeekday) }
		if let minimumDaysInFirstWeek { CFCalendarSetMinimumDaysInFirstWeek(cal, minimumDaysInFirstWeek) }
	}

	static func name(_ id: Calendar.Identifier) -> String {
		switch id {
		case .gregorian: return "gregorian"
		case .buddhist: return "buddhist"
		case .chinese: return "chinese"
		case .coptic: return "coptic"
		case .ethiopicAmeteMihret: return "ethiopic"
		case .ethiopicAmeteAlem: return "ethiopic-amete-alem"
		case .hebrew: return "hebrew"
		case .iso8601: return "iso8601"
		case .indian: return "indian"
		case .islamic: return "islamic"
		case .islamicCivil: return "islamic-civil"
		case .japanese: return "japanese"
		case .persian: return "persian"
		case .republicOfChina: return "roc"
		case .islamicTabular: return "islamic-tbla"
		case .islamicUmmAlQura: return "islamic-umalqura"
		default: return "gregorian"
		}
	}

	var locale: Locale? { _locale }
	var timeZone: TimeZone { _timeZone }
	var firstWeekday: Int { CFCalendarGetFirstWeekday(cal) }
	var minimumDaysInFirstWeek: Int { CFCalendarGetMinimumDaysInFirstWeek(cal) }

	func copy(changingLocale: Locale?, changingTimeZone: TimeZone?, changingFirstWeekday: Int?, changingMinimumDaysInFirstWeek: Int?) -> any _CalendarProtocol {
		_CalendarCF(identifier: identifier, timeZone: changingTimeZone ?? _timeZone, locale: changingLocale ?? _locale,
			firstWeekday: changingFirstWeekday ?? firstWeekday, minimumDaysInFirstWeek: changingMinimumDaysInFirstWeek ?? minimumDaysInFirstWeek,
			gregorianStartDate: nil)
	}

	func hash(into hasher: inout Hasher) {
		hasher.combine(identifier)
		hasher.combine(_timeZone)
		hasher.combine(firstWeekday)
		hasher.combine(minimumDaysInFirstWeek)
		hasher.combine(localeIdentifier)
	}

	func minimumRange(of component: Calendar.Component) -> Range<Int>? {
		let u = unit(component)
		return u == 0 ? nil : swiftRange(PDCalMinimumRange(cal, u))
	}

	func maximumRange(of component: Calendar.Component) -> Range<Int>? {
		let u = unit(component)
		return u == 0 ? nil : swiftRange(PDCalMaximumRange(cal, u))
	}

	func range(of smaller: Calendar.Component, in larger: Calendar.Component, for date: Date) -> Range<Int>? {
		let s = unit(smaller), l = unit(larger)
		return s == 0 || l == 0 ? nil : swiftRange(PDCalRange(cal, s, l, date.timeIntervalSinceReferenceDate))
	}

	func ordinality(of smaller: Calendar.Component, in larger: Calendar.Component, for date: Date) -> Int? {
		let s = unit(smaller), l = unit(larger)
		if s == 0 || l == 0 { return nil }
		let o = PDCalOrdinality(cal, s, l, date.timeIntervalSinceReferenceDate)
		return o == kCFNotFound ? nil : o
	}

	func dateInterval(of component: Calendar.Component, for date: Date) -> DateInterval? {
		let u = unit(component)
		var start = 0.0, length = 0.0
		guard u != 0, PDCalInterval(cal, u, date.timeIntervalSinceReferenceDate, &start, &length) else { return nil }
		return DateInterval(start: Date(timeIntervalSinceReferenceDate: start), duration: length)
	}

	func isDateInWeekend(_ date: Date) -> Bool {
		PDCalIsWeekend(cal, date.timeIntervalSinceReferenceDate)
	}

	private func fields(_ c: DateComponents) -> PDCalFields {
		var f = unset()
		set(&f, kPDCalEra, c.era)
		set(&f, kPDCalYear, c.year)
		set(&f, kPDCalMonth, c.month)
		set(&f, kPDCalDay, c.day)
		set(&f, kPDCalHour, c.hour)
		set(&f, kPDCalMinute, c.minute)
		set(&f, kPDCalSecond, c.second)
		set(&f, kPDCalNanosecond, c.nanosecond)
		set(&f, kPDCalWeekday, c.weekday)
		set(&f, kPDCalWeekdayOrdinal, c.weekdayOrdinal)
		set(&f, kPDCalQuarter, c.quarter)
		set(&f, kPDCalWeekOfMonth, c.weekOfMonth)
		set(&f, kPDCalWeekOfYear, c.weekOfYear)
		set(&f, kPDCalYearForWeekOfYear, c.yearForWeekOfYear)
		if let leap = c.isLeapMonth { set(&f, kPDCalLeapMonth, leap ? 1 : 0) }
		return f
	}

	private func units(_ s: Calendar.ComponentSet) -> UInt {
		var u: UInt = 0
		for (c, flag) in [(Calendar.Component.era, Calendar.ComponentSet.era), (.year, .year), (.month, .month), (.day, .day), (.hour, .hour), (.minute, .minute), (.second, .second),
			(.nanosecond, .nanosecond), (.weekday, .weekday), (.weekdayOrdinal, .weekdayOrdinal), (.quarter, .quarter), (.weekOfMonth, .weekOfMonth),
			(.weekOfYear, .weekOfYear), (.yearForWeekOfYear, .yearForWeekOfYear)] where s.contains(flag) {
			u |= unit(c)
		}
		if s.contains(.isLeapMonth) { u |= unit(.month) }
		return u
	}

	private func swift(_ f: PDCalFields, _ s: Calendar.ComponentSet, _ zone: TimeZone) -> DateComponents {
		var d = DateComponents()
		if s.contains(.era) { d.era = get(f, kPDCalEra) }
		if s.contains(.year) { d.year = get(f, kPDCalYear) }
		if s.contains(.month) { d.month = get(f, kPDCalMonth) }
		if s.contains(.day) { d.day = get(f, kPDCalDay) }
		if s.contains(.hour) { d.hour = get(f, kPDCalHour) }
		if s.contains(.minute) { d.minute = get(f, kPDCalMinute) }
		if s.contains(.second) { d.second = get(f, kPDCalSecond) }
		if s.contains(.nanosecond) { d.nanosecond = get(f, kPDCalNanosecond) }
		if s.contains(.weekday) { d.weekday = get(f, kPDCalWeekday) }
		if s.contains(.weekdayOrdinal) { d.weekdayOrdinal = get(f, kPDCalWeekdayOrdinal) }
		if s.contains(.quarter) { d.quarter = get(f, kPDCalQuarter) }
		if s.contains(.weekOfMonth) { d.weekOfMonth = get(f, kPDCalWeekOfMonth) }
		if s.contains(.weekOfYear) { d.weekOfYear = get(f, kPDCalWeekOfYear) }
		if s.contains(.yearForWeekOfYear) { d.yearForWeekOfYear = get(f, kPDCalYearForWeekOfYear) }
		if s.contains(.isLeapMonth), let l = get(f, kPDCalLeapMonth) { d.isLeapMonth = l != 0 }
		if s.contains(.timeZone) { d.timeZone = zone }
		if s.contains(.calendar) {
			var c = Calendar(identifier: identifier)
			c.timeZone = zone
			d.calendar = c
		}
		return d
	}

	func date(from components: DateComponents) -> Date? {
		var f = fields(components)
		var at = 0.0
		var zone: CFTimeZone? = nil
		if let z = components.timeZone { zone = CFTimeZoneCreateWithName(nil, cfString(z.identifier), false) }
		guard PDCalDateFromComponents(cal, &f, zone, &at) else { return nil }
		return Date(timeIntervalSinceReferenceDate: at)
	}

	func dateComponents(_ components: Calendar.ComponentSet, from date: Date, in timeZone: TimeZone) -> DateComponents {
		guard let z = CFTimeZoneCreateWithName(nil, cfString(timeZone.identifier), false) else { return dateComponents(components, from: date) }
		let saved = CFCalendarCopyTimeZone(cal)
		CFCalendarSetTimeZone(cal, z)
		defer { if let saved { CFCalendarSetTimeZone(cal, saved) } }
		return dateComponents(components, from: date, zone: timeZone)
	}

	func dateComponents(_ components: Calendar.ComponentSet, from date: Date) -> DateComponents {
		dateComponents(components, from: date, zone: _timeZone)
	}

	private func dateComponents(_ components: Calendar.ComponentSet, from date: Date, zone: TimeZone) -> DateComponents {
		var f = unset()
		guard PDCalComponents(cal, units(components), date.timeIntervalSinceReferenceDate, &f) else { return DateComponents() }
		return swift(f, components, zone)
	}

	func date(byAdding components: DateComponents, to date: Date, wrappingComponents: Bool) -> Date? {
		var f = fields(components)
		var at = date.timeIntervalSinceReferenceDate
		guard PDCalAdd(cal, &f, wrappingComponents, &at) else { return nil }
		return Date(timeIntervalSinceReferenceDate: at)
	}

	func dateComponents(_ components: Calendar.ComponentSet, from start: Date, to end: Date) -> DateComponents {
		var f = unset()
		guard PDCalDifference(cal, units(components), start.timeIntervalSinceReferenceDate, end.timeIntervalSinceReferenceDate, &f) else { return DateComponents() }
		return swift(f, components, _timeZone)
	}
}

@_dynamicReplacement(for: _calendarICUClass())
package func _calendarCFClass() -> _CalendarProtocol.Type? {
	_CalendarCF.self
}
