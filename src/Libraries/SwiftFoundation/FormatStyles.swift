// FormatStyles.swift - the date, floating point and byte count format styles, formatted through PD's DateFormatter,
// NumberFormatter and NSByteCountFormatter
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

public enum NumberFormatStyleConfiguration {
	public struct Grouping: Codable, Hashable, Sendable, CustomStringConvertible {
		enum Option: Int, Codable, Hashable, Sendable {
			case automatic
			case hidden
		}

		var option: Option

		public static var automatic: Grouping { Grouping(option: .automatic) }
		public static var never: Grouping { Grouping(option: .hidden) }
		public var description: String { option == .automatic ? "automatic" : "never" }
	}

	public struct Precision: Codable, Hashable, Sendable {
		enum Option: Codable, Hashable, Sendable {
			case significantDigits(min: Int, max: Int?)
			case integerAndFractionalLength(minInt: Int?, maxInt: Int?, minFraction: Int?, maxFraction: Int?)
		}

		var option: Option

		static func bounds<R: RangeExpression>(_ r: R) -> (Int?, Int?) where R.Bound == Int {
			let range = r.relative(to: 0..<Int.max)
			let hi = range.upperBound == Int.max ? nil : range.upperBound - 1
			return (range.lowerBound, hi)
		}

		public static func significantDigits<R: RangeExpression>(_ limits: R) -> Precision where R.Bound == Int {
			let (lo, hi) = bounds(limits)
			return Precision(option: .significantDigits(min: lo ?? 1, max: hi))
		}

		public static func significantDigits(_ digits: Int) -> Precision {
			Precision(option: .significantDigits(min: digits, max: digits))
		}

		public static func integerAndFractionLength<R1: RangeExpression, R2: RangeExpression>(integerLimits: R1, fractionLimits: R2) -> Precision where R1.Bound == Int, R2.Bound == Int {
			let (il, ih) = bounds(integerLimits)
			let (fl, fh) = bounds(fractionLimits)
			return Precision(option: .integerAndFractionalLength(minInt: il, maxInt: ih, minFraction: fl, maxFraction: fh))
		}

		public static func integerAndFractionLength(integer: Int, fraction: Int) -> Precision {
			Precision(option: .integerAndFractionalLength(minInt: integer, maxInt: integer, minFraction: fraction, maxFraction: fraction))
		}

		public static func integerLength<R: RangeExpression>(_ limits: R) -> Precision where R.Bound == Int {
			let (lo, hi) = bounds(limits)
			return Precision(option: .integerAndFractionalLength(minInt: lo, maxInt: hi, minFraction: nil, maxFraction: nil))
		}

		public static func integerLength(_ length: Int) -> Precision {
			Precision(option: .integerAndFractionalLength(minInt: length, maxInt: length, minFraction: nil, maxFraction: nil))
		}

		public static func fractionLength<R: RangeExpression>(_ limits: R) -> Precision where R.Bound == Int {
			let (lo, hi) = bounds(limits)
			return Precision(option: .integerAndFractionalLength(minInt: nil, maxInt: nil, minFraction: lo, maxFraction: hi))
		}

		public static func fractionLength(_ length: Int) -> Precision {
			Precision(option: .integerAndFractionalLength(minInt: nil, maxInt: nil, minFraction: length, maxFraction: length))
		}
	}
}

// a number as text with the locale's separators, its digits limited by the precision asked for
func _formatNumber(_ value: Double, locale: Locale, grouping: NumberFormatStyleConfiguration.Grouping?, precision: NumberFormatStyleConfiguration.Precision?) -> String {
	if value.isNaN { return "NaN" }
	if value.isInfinite { return value < 0 ? "-\u{221E}" : "\u{221E}" }
	let f = NumberFormatter()
	f.locale = NSLocale(localeIdentifier: locale.identifier)
	f.numberStyle = NSNumberFormatterStyle(rawValue: 1)!
	let dec: String = f.decimalSeparator.isEmpty ? "." : f.decimalSeparator
	let grp: String = f.groupingSeparator.isEmpty ? "," : f.groupingSeparator
	var minInt = 1, minFrac = 0, maxFrac = 6
	var text: String
	switch precision?.option {
	case .significantDigits(let lo, let hi)?:
		text = String(format: "%.\(Swift.min(hi ?? 17, 17))g", Swift.abs(value))
		if text.contains("e") { text = String(format: "%f", Swift.abs(value)) }
		var parts = text.split(separator: ".", omittingEmptySubsequences: false).map(String.init)
		let digits = parts[0].trimmingCharacters(in: CharacterSet(charactersIn: "0")).count + (parts.count > 1 ? parts[1].count : 0)
		if digits < lo { parts.count > 1 ? (parts[1] += String(repeating: "0", count: lo - digits)) : parts.append(String(repeating: "0", count: lo - digits)) }
		text = parts.joined(separator: ".")
		maxFrac = -1
	case .integerAndFractionalLength(let il, _, let fl, let fh)?:
		minInt = il ?? 1
		minFrac = fl ?? 0
		maxFrac = fh ?? Swift.max(minFrac, 6)
		text = String(format: "%.\(maxFrac)f", Swift.abs(value))
	case nil:
		text = String(format: "%.\(maxFrac)f", Swift.abs(value))
	}
	var parts = text.split(separator: ".", omittingEmptySubsequences: false).map(String.init)
	var intPart = parts[0]
	var frac = parts.count > 1 ? parts[1] : ""
	if maxFrac >= 0 {
		while frac.count > minFrac && frac.hasSuffix("0") { frac.removeLast() }
	}
	if intPart.count < minInt { intPart = String(repeating: "0", count: minInt - intPart.count) + intPart }
	if grouping?.option != .hidden && intPart.count > 3 {
		var out = ""
		for (n, ch) in intPart.enumerated() {
			if n > 0 && (intPart.count - n) % 3 == 0 { out += grp }
			out.append(ch)
		}
		intPart = out
	}
	parts = [intPart]
	let negative = value < 0 && (Double(text) ?? 0) != 0
	return (negative ? "-" : "") + intPart + (frac.isEmpty ? "" : dec + frac)
}

// a floating point number as text: locale, precision and grouping
public struct FloatingPointFormatStyle<Value: BinaryFloatingPoint>: FormatStyle, ParseableFormatStyle, Codable, Hashable, Sendable {
	public var locale: Locale
	var _grouping: NumberFormatStyleConfiguration.Grouping?
	var _precision: NumberFormatStyleConfiguration.Precision?

	public init(locale: Locale = .autoupdatingCurrent) { self.locale = locale }

	public func grouping(_ group: NumberFormatStyleConfiguration.Grouping) -> FloatingPointFormatStyle {
		var s = self
		s._grouping = group
		return s
	}

	public func precision(_ p: NumberFormatStyleConfiguration.Precision) -> FloatingPointFormatStyle {
		var s = self
		s._precision = p
		return s
	}

	public func locale(_ locale: Locale) -> FloatingPointFormatStyle {
		var s = self
		s.locale = locale
		return s
	}

	public func format(_ value: Value) -> String {
		return _formatNumber(Double(value), locale: locale, grouping: _grouping, precision: _precision)
	}

	public var parseStrategy: FloatingPointParseStrategy<FloatingPointFormatStyle<Value>> { FloatingPointParseStrategy(format: self) }

	enum CodingKeys: String, CodingKey { case locale }

	public init(from decoder: Decoder) throws {
		let c = try decoder.container(keyedBy: CodingKeys.self)
		locale = Locale(identifier: try c.decode(String.self, forKey: .locale))
	}

	public func encode(to encoder: Encoder) throws {
		var c = encoder.container(keyedBy: CodingKeys.self)
		try c.encode(locale.identifier, forKey: .locale)
	}

	public static func == (a: Self, b: Self) -> Bool { a.locale.identifier == b.locale.identifier && a._grouping == b._grouping && a._precision == b._precision }
	public func hash(into h: inout Hasher) { h.combine(locale.identifier); h.combine(_grouping); h.combine(_precision) }
}

public struct FloatingPointParseStrategy<Format: FormatStyle>: ParseStrategy, Codable, Hashable, Sendable where Format.FormatInput: BinaryFloatingPoint, Format.FormatOutput == String, Format: Codable, Format: Hashable, Format: Sendable {
	public var formatStyle: Format
	public var lenient: Bool = true

	init(format: Format) { formatStyle = format }

	public func parse(_ value: String) throws -> Format.FormatInput {
		let f = NumberFormatter()
		f.numberStyle = NSNumberFormatterStyle(rawValue: 1)!
		if let n = f.number(from: value) { return Format.FormatInput(n.doubleValue) }
		if let d = Double(value.trimmingCharacters(in: .whitespaces)) { return Format.FormatInput(d) }
		throw CocoaError(.formatting)
	}
}

extension BinaryFloatingPoint {
	public func formatted<S: FormatStyle>(_ format: S) -> S.FormatOutput where Self == S.FormatInput {
		return format.format(self)
	}

}

extension BinaryInteger {
	public func formatted<S: FormatStyle>(_ format: S) -> S.FormatOutput where Self == S.FormatInput {
		return format.format(self)
	}

}

extension FormatStyle where Self == FloatingPointFormatStyle<Double> {
	public static var number: Self { Self() }
}

// a byte count as text, in the units and style asked for
public struct ByteCountFormatStyle: FormatStyle, Codable, Hashable, Sendable {
	public enum Style: Int, Codable, Hashable, Sendable {
		case file
		case memory
		case decimal
		case binary
	}

	public struct Units: OptionSet, Codable, Hashable, Sendable {
		public var rawValue: UInt
		public init(rawValue: UInt) { self.rawValue = rawValue }
		public static var bytes: Units { Units(rawValue: 1 << 0) }
		public static var kb: Units { Units(rawValue: 1 << 1) }
		public static var mb: Units { Units(rawValue: 1 << 2) }
		public static var gb: Units { Units(rawValue: 1 << 3) }
		public static var tb: Units { Units(rawValue: 1 << 4) }
		public static var pb: Units { Units(rawValue: 1 << 5) }
		public static var eb: Units { Units(rawValue: 1 << 6) }
		public static var zb: Units { Units(rawValue: 1 << 7) }
		public static var ybOrHigher: Units { Units(rawValue: 0x0FF << 8) }
		public static var all: Units { Units(rawValue: 0x0FFFF) }
		public static var `default`: Units { all }
	}

	public var style: Style
	public var allowedUnits: Units
	public var spellsOutZero: Bool
	public var includesActualByteCount: Bool
	public var locale: Locale

	public init(style: Style = .file, allowedUnits: Units = .all, spellsOutZero: Bool = true, includesActualByteCount: Bool = false, locale: Locale = .autoupdatingCurrent) {
		self.style = style
		self.allowedUnits = allowedUnits
		self.spellsOutZero = spellsOutZero
		self.includesActualByteCount = includesActualByteCount
		self.locale = locale
	}

	public func format(_ value: Int64) -> String {
		let f = NSByteCountFormatter()
		f.countStyle = NSByteCountFormatterCountStyle(rawValue: style.rawValue)!
		f.allowedUnits = NSByteCountFormatterUnits(rawValue: allowedUnits == .all ? 0 : allowedUnits.rawValue)
		f.allowsNonnumericFormatting = spellsOutZero
		f.includesActualByteCount = includesActualByteCount
		return f.string(fromByteCount: value)
	}

	public func locale(_ locale: Locale) -> ByteCountFormatStyle {
		var s = self
		s.locale = locale
		return s
	}

	enum CodingKeys: String, CodingKey { case style, allowedUnits, spellsOutZero, includesActualByteCount, locale }

	public init(from decoder: Decoder) throws {
		let c = try decoder.container(keyedBy: CodingKeys.self)
		style = try c.decode(Style.self, forKey: .style)
		allowedUnits = try c.decode(Units.self, forKey: .allowedUnits)
		spellsOutZero = try c.decode(Bool.self, forKey: .spellsOutZero)
		includesActualByteCount = try c.decode(Bool.self, forKey: .includesActualByteCount)
		locale = Locale(identifier: try c.decode(String.self, forKey: .locale))
	}

	public func encode(to encoder: Encoder) throws {
		var c = encoder.container(keyedBy: CodingKeys.self)
		try c.encode(style, forKey: .style)
		try c.encode(allowedUnits, forKey: .allowedUnits)
		try c.encode(spellsOutZero, forKey: .spellsOutZero)
		try c.encode(includesActualByteCount, forKey: .includesActualByteCount)
		try c.encode(locale.identifier, forKey: .locale)
	}

	public static func == (a: Self, b: Self) -> Bool {
		a.style == b.style && a.allowedUnits == b.allowedUnits && a.spellsOutZero == b.spellsOutZero && a.includesActualByteCount == b.includesActualByteCount && a.locale.identifier == b.locale.identifier
	}

	public func hash(into h: inout Hasher) { h.combine(style); h.combine(allowedUnits.rawValue) }
}

extension FormatStyle where Self == ByteCountFormatStyle {
	public static func byteCount(style: ByteCountFormatStyle.Style, allowedUnits: ByteCountFormatStyle.Units = .all, spellsOutZero: Bool = true, includesActualByteCount: Bool = false) -> Self {
		ByteCountFormatStyle(style: style, allowedUnits: allowedUnits, spellsOutZero: spellsOutZero, includesActualByteCount: includesActualByteCount)
	}
}

extension Date {
	// a date as text: either whole date and time styles, or the fields asked for, in the locale's order
	public struct FormatStyle: Foundation.FormatStyle, Codable, Hashable, Sendable {
		public struct DateStyle: Codable, Hashable, Sendable {
			let rawValue: UInt
			public static var omitted: DateStyle { DateStyle(rawValue: 0) }
			public static var numeric: DateStyle { DateStyle(rawValue: 1) }
			public static var abbreviated: DateStyle { DateStyle(rawValue: 2) }
			public static var long: DateStyle { DateStyle(rawValue: 3) }
			public static var complete: DateStyle { DateStyle(rawValue: 4) }
		}

		public struct TimeStyle: Codable, Hashable, Sendable {
			let rawValue: UInt
			public static var omitted: TimeStyle { TimeStyle(rawValue: 0) }
			public static var shortened: TimeStyle { TimeStyle(rawValue: 1) }
			public static var standard: TimeStyle { TimeStyle(rawValue: 2) }
			public static var complete: TimeStyle { TimeStyle(rawValue: 3) }
		}

		public struct Symbol: Codable, Hashable, Sendable {
			public struct Year: Codable, Hashable, Sendable {
				let pattern: String
				public static var defaultDigits: Year { Year(pattern: "y") }
				public static var twoDigits: Year { Year(pattern: "yy") }
				public static func padded(_ length: Int) -> Year { Year(pattern: String(repeating: "y", count: Swift.max(1, Swift.min(length, 10)))) }
			}

			public struct Month: Codable, Hashable, Sendable {
				enum Option: String, Codable, Hashable, Sendable {
					case defaultDigits = "M"
					case twoDigits = "MM"
					case abbreviated = "MMM"
					case wide = "MMMM"
					case narrow = "MMMMM"
				}
				let option: Option
				public static var defaultDigits: Month { Month(option: .defaultDigits) }
				public static var twoDigits: Month { Month(option: .twoDigits) }
				public static var abbreviated: Month { Month(option: .abbreviated) }
				public static var wide: Month { Month(option: .wide) }
				public static var narrow: Month { Month(option: .narrow) }
			}

			public struct Day: Codable, Hashable, Sendable {
				let pattern: String
				public static var defaultDigits: Day { Day(pattern: "d") }
				public static var twoDigits: Day { Day(pattern: "dd") }
				public static var ordinalOfDayInMonth: Day { Day(pattern: "F") }
			}

			public struct Weekday: Codable, Hashable, Sendable {
				enum Option: String, Codable, Hashable, Sendable {
					case abbreviated = "EEE"
					case wide = "EEEE"
					case narrow = "EEEEE"
					case short = "EEEEEE"
					case oneDigit = "e"
					case twoDigits = "ee"
				}
				let option: Option
				public static var abbreviated: Weekday { Weekday(option: .abbreviated) }
				public static var wide: Weekday { Weekday(option: .wide) }
				public static var narrow: Weekday { Weekday(option: .narrow) }
				public static var short: Weekday { Weekday(option: .short) }
				public static var oneDigit: Weekday { Weekday(option: .oneDigit) }
				public static var twoDigits: Weekday { Weekday(option: .twoDigits) }
			}

			public struct Hour: Codable, Hashable, Sendable {
				let pattern: String
				public struct AMPMStyle: Codable, Hashable, Sendable {
					let raw: UInt8
					public static var omitted: AMPMStyle { AMPMStyle(raw: 0) }
					public static var narrow: AMPMStyle { AMPMStyle(raw: 1) }
					public static var abbreviated: AMPMStyle { AMPMStyle(raw: 2) }
					public static var wide: AMPMStyle { AMPMStyle(raw: 3) }
				}
				public static var defaultDigitsNoAMPM: Hour { Hour(pattern: "J") }
				public static var twoDigitsNoAMPM: Hour { Hour(pattern: "JJ") }
				public static func defaultDigits(amPM: AMPMStyle) -> Hour { Hour(pattern: amPM.raw == 0 ? "J" : "j") }
				public static func twoDigits(amPM: AMPMStyle) -> Hour { Hour(pattern: amPM.raw == 0 ? "JJ" : "jj") }
			}

			public struct Minute: Codable, Hashable, Sendable {
				let pattern: String
				public static var defaultDigits: Minute { Minute(pattern: "m") }
				public static var twoDigits: Minute { Minute(pattern: "mm") }
			}

			public struct Second: Codable, Hashable, Sendable {
				let pattern: String
				public static var defaultDigits: Second { Second(pattern: "s") }
				public static var twoDigits: Second { Second(pattern: "ss") }
			}
		}

		var _dateStyle: DateStyle?
		var _timeStyle: TimeStyle?
		// the template fields in canonical order: era, year, month, weekday, day, hour, minute, second
		var _fields: [String: String] = [:]
		public var locale: Locale
		public var timeZone: TimeZone
		public var calendar: Calendar

		public init(date: DateStyle? = nil, time: TimeStyle? = nil, locale: Locale = .autoupdatingCurrent, calendar: Calendar = .autoupdatingCurrent, timeZone: TimeZone = .autoupdatingCurrent) {
			_dateStyle = date
			_timeStyle = time
			self.locale = locale
			self.calendar = calendar
			self.timeZone = timeZone
		}

		func with(_ key: String, _ pattern: String) -> FormatStyle {
			var s = self
			s._fields[key] = pattern
			return s
		}

		public func year(_ format: Symbol.Year = .defaultDigits) -> FormatStyle { with("y", format.pattern) }
		public func month(_ format: Symbol.Month = .abbreviated) -> FormatStyle { with("M", format.option.rawValue) }
		public func day(_ format: Symbol.Day = .defaultDigits) -> FormatStyle { with("d", format.pattern) }
		public func weekday(_ format: Symbol.Weekday = .abbreviated) -> FormatStyle { with("E", format.option.rawValue) }
		public func hour(_ format: Symbol.Hour = .defaultDigits(amPM: .abbreviated)) -> FormatStyle { with("j", format.pattern) }
		public func minute(_ format: Symbol.Minute = .twoDigits) -> FormatStyle { with("m", format.pattern) }
		public func second(_ format: Symbol.Second = .twoDigits) -> FormatStyle { with("s", format.pattern) }

		public func locale(_ locale: Locale) -> FormatStyle {
			var s = self
			s.locale = locale
			return s
		}

		var template: String {
			var t = ""
			if _fields.isEmpty {
				switch _dateStyle?.rawValue ?? 0 {
				case 1: t += "yMd"
				case 2: t += "yMMMd"
				case 3: t += "yMMMMd"
				case 4: t += "yMMMMEEEEd"
				default: break
				}
				switch _timeStyle?.rawValue ?? 0 {
				case 1: t += "jmm"
				case 2: t += "jmmss"
				case 3: t += "jmmssz"
				default: break
				}
				if t.isEmpty && _dateStyle == nil && _timeStyle == nil { t = "yMdjmm" }
			} else {
				for k in ["y", "M", "E", "d", "j", "m", "s"] { if let p = _fields[k] { t += p } }
			}
			return t
		}

		func format(_ value: Date, template t: String) -> String {
			if t.isEmpty { return "" }
			let f = DateFormatter()
			f.locale = NSLocale(localeIdentifier: locale.identifier)
			f.timeZone = NSTimeZone(name: timeZone.identifier) ?? NSTimeZone(forSecondsFromGMT: timeZone.secondsFromGMT())
			f.dateFormat = DateFormatter.dateFormat(fromTemplate: t, options: 0, locale: f.locale)
			return f.string(from: value)
		}

		public func format(_ value: Date) -> String {
			// whole date and time styles join their parts as the locale does, ", " after a numeric date and " at " otherwise
			if _fields.isEmpty, let d = _dateStyle, let tm = _timeStyle, d.rawValue != 0, tm.rawValue != 0 {
				var date = self
				date._timeStyle = .omitted
				var time = self
				time._dateStyle = .omitted
				return format(value, template: date.template) + (d.rawValue == 1 ? ", " : " at ") + format(value, template: time.template)
			}
			return format(value, template: template)
		}

		enum CodingKeys: String, CodingKey { case locale, timeZone }

		public init(from decoder: Decoder) throws {
			let c = try decoder.container(keyedBy: CodingKeys.self)
			locale = Locale(identifier: try c.decode(String.self, forKey: .locale))
			timeZone = TimeZone(identifier: try c.decode(String.self, forKey: .timeZone)) ?? .current
			calendar = .current
		}

		public func encode(to encoder: Encoder) throws {
			var c = encoder.container(keyedBy: CodingKeys.self)
			try c.encode(locale.identifier, forKey: .locale)
			try c.encode(timeZone.identifier, forKey: .timeZone)
		}

		public static func == (a: FormatStyle, b: FormatStyle) -> Bool {
			a._dateStyle == b._dateStyle && a._timeStyle == b._timeStyle && a._fields == b._fields && a.locale.identifier == b.locale.identifier && a.timeZone == b.timeZone
		}

		public func hash(into h: inout Hasher) { h.combine(_fields); h.combine(locale.identifier) }
	}

	public func formatted(date: FormatStyle.DateStyle, time: FormatStyle.TimeStyle) -> String {
		return FormatStyle(date: date, time: time).format(self)
	}

}

extension FormatStyle where Self == Date.FormatStyle {
	public static var dateTime: Date.FormatStyle { Date.FormatStyle() }
}
