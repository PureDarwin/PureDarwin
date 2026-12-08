// TimeZone_CF.swift - the TimeZone backend on CFTimeZone, standing where FoundationInternationalization's ICU one does
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import CoreFoundation
import FoundationEssentials

internal final class _TimeZoneCF: _TimeZoneProtocol, @unchecked Sendable {
	let zone: CFTimeZone

	required init?(identifier: String) {
		guard let z = CFTimeZoneCreateWithName(nil, cfString(identifier), false) else { return nil }
		zone = z
	}

	required init?(secondsFromGMT: Int) {
		// CFTimeZone limits offsets to a day, as the ICU backend does
		guard abs(secondsFromGMT) <= 18 * 3600, let z = CFTimeZoneCreateWithTimeIntervalFromGMT(nil, TimeInterval(secondsFromGMT)) else { return nil }
		zone = z
	}

	var identifier: String { swiftString(CFTimeZoneGetName(zone)) ?? "GMT" }

	func secondsFromGMT(for date: Date) -> Int {
		Int(CFTimeZoneGetSecondsFromGMT(zone, date.timeIntervalSinceReferenceDate))
	}

	func rawAndDaylightSavingTimeOffset(for date: Date, repeatedTimePolicy: TimeZone.DaylightSavingTimePolicy, skippedTimePolicy: TimeZone.DaylightSavingTimePolicy) -> (rawOffset: Int, daylightSavingOffset: TimeInterval) {
		let at = date.timeIntervalSinceReferenceDate
		let dst = CFTimeZoneGetDaylightSavingTimeOffset(zone, at)
		return (Int(CFTimeZoneGetSecondsFromGMT(zone, at)) - Int(dst), dst)
	}

	func abbreviation(for date: Date) -> String? {
		swiftString(CFTimeZoneCopyAbbreviation(zone, date.timeIntervalSinceReferenceDate))
	}

	func isDaylightSavingTime(for date: Date) -> Bool {
		CFTimeZoneIsDaylightSavingTime(zone, date.timeIntervalSinceReferenceDate)
	}

	func daylightSavingTimeOffset(for date: Date) -> TimeInterval {
		CFTimeZoneGetDaylightSavingTimeOffset(zone, date.timeIntervalSinceReferenceDate)
	}

	func nextDaylightSavingTimeTransition(after date: Date) -> Date? {
		let t = CFTimeZoneGetNextDaylightSavingTimeTransition(zone, date.timeIntervalSinceReferenceDate)
		// CF answers 0 when there is none
		return t > date.timeIntervalSinceReferenceDate ? Date(timeIntervalSinceReferenceDate: t) : nil
	}

	func localizedName(for style: TimeZone.NameStyle, locale: Locale?) -> String? {
		let cfStyle: CFTimeZoneNameStyle
		switch style {
		case .standard: cfStyle = .standard
		case .shortStandard: cfStyle = .shortStandard
		case .daylightSaving: cfStyle = .daylightSaving
		case .shortDaylightSaving: cfStyle = .shortDaylightSaving
		case .generic: cfStyle = .generic
		case .shortGeneric: cfStyle = .shortGeneric
		@unknown default: cfStyle = .standard
		}
		let loc = CFLocaleCreate(nil, localeIdentifier((locale ?? Locale.current).identifier))
		return swiftString(CFTimeZoneCopyLocalizedName(zone, cfStyle, loc))
	}

	var data: Data? {
		guard let d = CFTimeZoneGetData(zone), let p = CFDataGetBytePtr(d) else { return nil }
		return Data(bytes: p, count: CFDataGetLength(d))
	}
}

@_dynamicReplacement(for: _timeZoneICUClass())
package func _timeZoneCFClass() -> _TimeZoneProtocol.Type? {
	_TimeZoneCF.self
}
