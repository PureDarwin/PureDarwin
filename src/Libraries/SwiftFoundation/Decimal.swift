// Decimal.swift - Swift Decimal (NSDecimal) value type operations and bridging
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

public typealias Decimal = NSDecimal

extension Decimal: ExpressibleByIntegerLiteral, Comparable, _ObjectiveCBridgeable {
	public typealias IntegerLiteralType = Int

	public init(_ value: Int) {
		let neg = value < 0
		let mag: UInt64 = neg ? UInt64(bitPattern: 0 &- Int64(value)) : UInt64(value)
		self = NSDecimalNumber(mantissa: mag, exponent: 0, isNegative: neg).decimalValue()
	}

	public init(integerLiteral value: Int) {
		self.init(value)
	}

	public init?<S: StringProtocol>(string: S, locale: Locale? = nil) {
		let num = NSDecimalNumber(string: String(string), locale: locale)
		var d = num.decimalValue()
		if NSDecimalIsNotANumber(&d) {
			return nil
		}
		self = d
	}

	public static var nan: Decimal {
		NSDecimalNumber.notANumber.decimalValue()
	}

	public var isNaN: Bool {
		var copy = self
		return NSDecimalIsNotANumber(&copy)
	}

	public static func + (lhs: Decimal, rhs: Decimal) -> Decimal {
		var a = lhs, b = rhs, r = Decimal()
		NSDecimalAdd(&r, &a, &b, .RoundPlain)
		return r
	}

	public static func - (lhs: Decimal, rhs: Decimal) -> Decimal {
		var a = lhs, b = rhs, r = Decimal()
		NSDecimalSubtract(&r, &a, &b, .RoundPlain)
		return r
	}

	public static func * (lhs: Decimal, rhs: Decimal) -> Decimal {
		var a = lhs, b = rhs, r = Decimal()
		NSDecimalMultiply(&r, &a, &b, .RoundPlain)
		return r
	}

	public static func / (lhs: Decimal, rhs: Decimal) -> Decimal {
		var a = lhs, b = rhs, r = Decimal()
		NSDecimalDivide(&r, &a, &b, .RoundPlain)
		return r
	}

	public static func == (lhs: Decimal, rhs: Decimal) -> Bool {
		var a = lhs, b = rhs
		if NSDecimalIsNotANumber(&a) || NSDecimalIsNotANumber(&b) { return false }
		return NSDecimalCompare(&a, &b) == .orderedSame
	}

	public static func < (lhs: Decimal, rhs: Decimal) -> Bool {
		var a = lhs, b = rhs
		if NSDecimalIsNotANumber(&a) || NSDecimalIsNotANumber(&b) { return false }
		return NSDecimalCompare(&a, &b) == .orderedAscending
	}

	public func _bridgeToObjectiveC() -> NSDecimalNumber {
		NSDecimalNumber(decimal: self)
	}

	public static func _forceBridgeFromObjectiveC(_ source: NSDecimalNumber, result: inout Decimal?) {
		result = source.decimalValue()
	}

	public static func _conditionallyBridgeFromObjectiveC(_ source: NSDecimalNumber, result: inout Decimal?) -> Bool {
		result = source.decimalValue()
		return true
	}

	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSDecimalNumber?) -> Decimal {
		source?.decimalValue() ?? Decimal(0)
	}

	public struct FormatStyle {
		public var locale: Locale
		public init(locale: Locale = .autoupdatingCurrent) { self.locale = locale }

		public struct Currency {
			public var currencyCode: String
			public var locale: Locale
			public init(code: String, locale: Locale = .autoupdatingCurrent) {
				self.currencyCode = code
				self.locale = locale
			}
			public func format(_ value: Decimal) -> String {
				var v = value
				return NSDecimalString(&v, locale)
			}
		}
	}
}
