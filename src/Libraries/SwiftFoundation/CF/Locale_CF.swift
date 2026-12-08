// Locale_CF.swift - the Locale backend on CFLocale, standing where FoundationInternationalization's ICU one does
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import CoreFoundation
import FoundationEssentials

internal final class _LocaleCF: _LocaleProtocol, @unchecked Sendable {
	let locale: CFLocale
	let _prefs: LocalePreferences?
	let _identifier: String

	required init(identifier: String, prefs: LocalePreferences? = nil) {
		let canonical = swiftString(CFLocaleCreateCanonicalLocaleIdentifierFromString(nil, cfString(identifier))) ?? identifier
		locale = CFLocaleCreate(nil, localeIdentifier(canonical))
		_identifier = canonical
		_prefs = prefs
	}

	required init(name: String?, prefs: LocalePreferences, disableBundleMatching: Bool) {
		if let name {
			let canonical = swiftString(CFLocaleCreateCanonicalLocaleIdentifierFromString(nil, cfString(name))) ?? name
			locale = CFLocaleCreate(nil, localeIdentifier(canonical))
		} else {
			locale = CFLocaleCopyCurrent()
		}
		_identifier = swiftString(CFLocaleGetIdentifier(locale)) ?? "en_US"
		_prefs = prefs
	}

	required init(components: Locale.Components) {
		let id = components.icuIdentifier
		locale = CFLocaleCreate(nil, localeIdentifier(id))
		_identifier = swiftString(CFLocaleGetIdentifier(locale)) ?? "en_US"
		_prefs = nil
	}

	private func value(_ key: CFLocaleKey) -> String? {
		swiftString(CFLocaleGetValue(locale, key) as! CFString?)
	}

	private var calendarRef: CFCalendar {
		let c = CFCalendarCreateWithIdentifier(nil, CFCalendarIdentifier.gregorianCalendar)!
		CFCalendarSetLocale(c, locale)
		return c
	}

	func copy(newCalendarIdentifier identifier: Calendar.Identifier) -> any _LocaleProtocol {
		var id = _identifier
		if let at = id.firstIndex(of: "@") { id = String(id[..<at]) }
		return _LocaleCF(identifier: id + "@calendar=" + Self.cfCalendarName(identifier), prefs: _prefs)
	}

	static func cfCalendarName(_ id: Calendar.Identifier) -> String {
		switch id {
		case .gregorian: return "gregorian"
		case .buddhist: return "buddhist"
		case .chinese: return "chinese"
		case .coptic: return "coptic"
		case .ethiopicAmeteMihret: return "ethiopic"
		case .ethiopicAmeteAlem: return "ethiopic-amete-alem"
		case .hebrew: return "hebrew"
		case .indian: return "indian"
		case .islamic: return "islamic"
		case .islamicCivil: return "islamic-civil"
		case .islamicTabular: return "islamic-tbla"
		case .islamicUmmAlQura: return "islamic-umalqura"
		case .iso8601: return "iso8601"
		case .japanese: return "japanese"
		case .persian: return "persian"
		case .republicOfChina: return "roc"
		default: return "gregorian"
		}
	}

	var debugDescription: String { _identifier }
	var identifier: String { _identifier }

	private func display(_ key: CFLocaleKey, _ v: String) -> String? {
		swiftString(CFLocaleCopyDisplayNameForPropertyValue(locale, key, cfString(v)))
	}

	func identifierDisplayName(for value: String) -> String? { display(.identifier, value) }
	func languageCodeDisplayName(for value: String) -> String? { display(.languageCode, value) }
	func countryCodeDisplayName(for regionCode: String) -> String? { display(.countryCode, regionCode) }
	func scriptCodeDisplayName(for scriptCode: String) -> String? { display(.scriptCode, scriptCode) }
	func variantCodeDisplayName(for variantCode: String) -> String? { display(.variantCode, variantCode) }
	func calendarIdentifierDisplayName(for value: Calendar.Identifier) -> String? { display(.calendarIdentifier, Self.cfCalendarName(value)) }
	func currencyCodeDisplayName(for value: String) -> String? { display(.currencyCode, value) }
	func currencySymbolDisplayName(for value: String) -> String? { display(.currencySymbol, value) }
	func collationIdentifierDisplayName(for value: String) -> String? { display(.collationIdentifier, value) }
	func collatorIdentifierDisplayName(for collatorIdentifier: String) -> String? { display(.collatorIdentifier, collatorIdentifier) }

	var languageCode: String? { value(.languageCode) }
	var scriptCode: String? { value(.scriptCode) }
	var variantCode: String? { value(.variantCode) }
	var regionCode: String? { value(.countryCode) }

	var calendar: Calendar { Calendar.current }

	var calendarIdentifier: Calendar.Identifier {
		let name = value(.calendarIdentifier) ?? "gregorian"
		switch name {
		case "buddhist": return .buddhist
		case "chinese": return .chinese
		case "coptic": return .coptic
		case "ethiopic": return .ethiopicAmeteMihret
		case "ethiopic-amete-alem": return .ethiopicAmeteAlem
		case "hebrew": return .hebrew
		case "indian": return .indian
		case "islamic": return .islamic
		case "islamic-civil": return .islamicCivil
		case "islamic-tbla": return .islamicTabular
		case "islamic-umalqura": return .islamicUmmAlQura
		case "iso8601": return .iso8601
		case "japanese": return .japanese
		case "persian": return .persian
		case "roc": return .republicOfChina
		default: return .gregorian
		}
	}

	var collationIdentifier: String? { value(.collationIdentifier) }
	var usesMetricSystem: Bool { (CFLocaleGetValue(locale, .usesMetricSystem) as? Bool) ?? true }
	var decimalSeparator: String? { value(.decimalSeparator) }
	var groupingSeparator: String? { value(.groupingSeparator) }
	var currencySymbol: String? { value(.currencySymbol) }
	var currencyCode: String? { value(.currencyCode) }
	var collatorIdentifier: String? { value(.collatorIdentifier) ?? _identifier }
	var quotationBeginDelimiter: String? { value(.quotationBeginDelimiterKey) }
	var quotationEndDelimiter: String? { value(.quotationEndDelimiterKey) }
	var alternateQuotationBeginDelimiter: String? { value(.alternateQuotationBeginDelimiterKey) }
	var alternateQuotationEndDelimiter: String? { value(.alternateQuotationEndDelimiterKey) }

	var measurementSystem: Locale.MeasurementSystem { usesMetricSystem ? .metric : .us }
	var currency: Locale.Currency? { currencyCode.map { Locale.Currency($0) } }
	var numberingSystem: Locale.NumberingSystem { .latn }
	var availableNumberingSystems: [Locale.NumberingSystem] { [.latn] }

	var firstDayOfWeek: Locale.Weekday {
		switch CFCalendarGetFirstWeekday(calendarRef) {
		case 1: return .sunday
		case 2: return .monday
		case 3: return .tuesday
		case 4: return .wednesday
		case 5: return .thursday
		case 6: return .friday
		default: return .saturday
		}
	}

	var weekendRange: WeekendRange? { WeekendRange(onsetTime: 0, ceaseTime: 86400, start: 7, end: 1) }
	var minimumDaysInFirstWeek: Int { Int(CFCalendarGetMinimumDaysInFirstWeek(calendarRef)) }

	var language: Locale.Language {
		Locale.Language(components: .init(languageCode: languageCode.map { .init($0) }, script: scriptCode.map { .init($0) }, region: regionCode.map { .init($0) }))
	}

	func identifier(_ type: Locale.IdentifierType) -> String {
		switch type {
		case .icu: return _identifier
		case .cldr: return _identifier.split(separator: "@", omittingEmptySubsequences: false).joined(separator: "_u_")
		case .bcp47: return _identifier.split(separator: "_", omittingEmptySubsequences: false).joined(separator: "-")
		}
	}

	var hourCycle: Locale.HourCycle { .zeroToTwentyThree }
	var collation: Locale.Collation { .standard }
	var region: Locale.Region? { regionCode.map { Locale.Region($0) } }
	var timeZone: TimeZone? { nil }
	var subdivision: Locale.Subdivision? { nil }
	var variant: Locale.Variant? { variantCode.map { Locale.Variant($0) } }
	var temperatureUnit: LocalePreferences.TemperatureUnit { usesMetricSystem ? .celsius : .fahrenheit }

	var forceHourCycle: Locale.HourCycle? { nil }
	func forceFirstWeekday(_ calendar: Calendar.Identifier) -> Locale.Weekday? { nil }
	func forceMinDaysInFirstWeek(_ calendar: Calendar.Identifier) -> Int? { nil }
	var forceMeasurementSystem: Locale.MeasurementSystem? { nil }
	var forceTemperatureUnit: LocalePreferences.TemperatureUnit? { nil }

	var prefs: LocalePreferences? { _prefs }
	var identifierCapturingPreferences: String { _identifier }
}

@_dynamicReplacement(for: _localeICUClass())
package func _localeCFClass() -> _LocaleProtocol.Type {
	_LocaleCF.self
}
