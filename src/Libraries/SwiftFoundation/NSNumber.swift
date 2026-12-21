// NSNumber.swift - Swift numbers as NSNumber, over the accessors PD's NSNumber has
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

// Int, UInt and the fixed width integers go through the 64 bit accessors: the value is checked to fit
// when bridging back, as the conditional bridge must fail rather than truncate

// what an NSNumber holds, as an integer only when it is exactly one: 3.7 is not an Int and 2 is not a Bool
private func isFloating(_ x: NSNumber) -> Bool {
	let t = String(cString: x.objCType)
	return t == "f" || t == "d"
}

private func exactSigned(_ x: NSNumber) -> Int64? {
	guard isFloating(x) else { return x.longLongValue }
	let d = x.doubleValue
	guard d == d.rounded(.towardZero), d >= -9.223372036854775808e18, d < 9.223372036854775808e18 else { return nil }
	return Int64(d)
}

private func exactUnsigned(_ x: NSNumber) -> UInt64? {
	guard isFloating(x) else { return x.unsignedLongLongValue }
	let d = x.doubleValue
	guard d == d.rounded(.towardZero), d >= 0, d < 1.8446744073709552e19 else { return nil }
	return UInt64(d)
}

extension Int: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(longLong: Int64(self)) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout Int?) { result = Int(truncatingIfNeeded: x.longLongValue) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout Int?) -> Bool {
		result = exactSigned(x).flatMap { Int(exactly: $0) }
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> Int { Int(truncatingIfNeeded: source!.longLongValue) }
}

extension Int8: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(longLong: Int64(self)) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout Int8?) { result = Int8(truncatingIfNeeded: x.longLongValue) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout Int8?) -> Bool {
		result = exactSigned(x).flatMap { Int8(exactly: $0) }
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> Int8 { Int8(truncatingIfNeeded: source!.longLongValue) }
}

extension Int16: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(longLong: Int64(self)) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout Int16?) { result = Int16(truncatingIfNeeded: x.longLongValue) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout Int16?) -> Bool {
		result = exactSigned(x).flatMap { Int16(exactly: $0) }
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> Int16 { Int16(truncatingIfNeeded: source!.longLongValue) }
}

extension Int32: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(longLong: Int64(self)) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout Int32?) { result = Int32(truncatingIfNeeded: x.longLongValue) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout Int32?) -> Bool {
		result = exactSigned(x).flatMap { Int32(exactly: $0) }
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> Int32 { Int32(truncatingIfNeeded: source!.longLongValue) }
}

extension Int64: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(longLong: self) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout Int64?) { result = x.longLongValue }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout Int64?) -> Bool {
		result = exactSigned(x)
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> Int64 { source!.longLongValue }
}

extension UInt: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(unsignedLongLong: UInt64(self)) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt?) { result = UInt(truncatingIfNeeded: x.unsignedLongLongValue) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt?) -> Bool {
		result = exactUnsigned(x).flatMap { UInt(exactly: $0) }
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> UInt { UInt(truncatingIfNeeded: source!.unsignedLongLongValue) }
}

extension UInt8: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(unsignedLongLong: UInt64(self)) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt8?) { result = UInt8(truncatingIfNeeded: x.unsignedLongLongValue) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt8?) -> Bool {
		result = exactUnsigned(x).flatMap { UInt8(exactly: $0) }
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> UInt8 { UInt8(truncatingIfNeeded: source!.unsignedLongLongValue) }
}

extension UInt16: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(unsignedLongLong: UInt64(self)) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt16?) { result = UInt16(truncatingIfNeeded: x.unsignedLongLongValue) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt16?) -> Bool {
		result = exactUnsigned(x).flatMap { UInt16(exactly: $0) }
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> UInt16 { UInt16(truncatingIfNeeded: source!.unsignedLongLongValue) }
}

extension UInt32: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(unsignedLongLong: UInt64(self)) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt32?) { result = UInt32(truncatingIfNeeded: x.unsignedLongLongValue) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt32?) -> Bool {
		result = exactUnsigned(x).flatMap { UInt32(exactly: $0) }
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> UInt32 { UInt32(truncatingIfNeeded: source!.unsignedLongLongValue) }
}

extension UInt64: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(unsignedLongLong: self) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt64?) { result = x.unsignedLongLongValue }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout UInt64?) -> Bool {
		result = exactUnsigned(x)
		return result != nil
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> UInt64 { source!.unsignedLongLongValue }
}

extension Double: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(double: self) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout Double?) { result = x.doubleValue }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout Double?) -> Bool {
		result = x.doubleValue
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> Double { source!.doubleValue }
}

extension Float: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(float: self) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout Float?) { result = x.floatValue }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout Float?) -> Bool {
		result = x.floatValue
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> Float { source!.floatValue }
}

extension Bool: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSNumber
	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(bool: self) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout Bool?) { result = x.boolValue }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout Bool?) -> Bool {
		// a boolean reads as 0 through the integer accessors, boolValue tells it apart
		let value: Double = isFloating(x) ? x.doubleValue : (x.longLongValue == 0 && x.boolValue ? 1 : Double(x.longLongValue))
		guard value == 0 || value == 1 else { return false }
		result = value == 1
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> Bool { source!.boolValue }
}

extension NSNumber: ExpressibleByIntegerLiteral, ExpressibleByFloatLiteral, ExpressibleByBooleanLiteral {
	public required convenience init(integerLiteral value: Int) { self.init(longLong: Int64(value)) }
	public required convenience init(floatLiteral value: Double) { self.init(double: value) }
	public required convenience init(booleanLiteral value: Bool) { self.init(bool: value) }
}

// NSNumber(value:) for every number type, over the initializers PD's NSNumber has
extension NSNumber {
	public convenience init(value: Int8) { self.init(char: value) }
	public convenience init(value: UInt8) { self.init(unsignedChar: value) }
	public convenience init(value: Int16) { self.init(short: value) }
	public convenience init(value: UInt16) { self.init(unsignedShort: value) }
	public convenience init(value: Int32) { self.init(int: value) }
	public convenience init(value: UInt32) { self.init(unsignedInt: value) }
	public convenience init(value: Int64) { self.init(longLong: value) }
	public convenience init(value: UInt64) { self.init(unsignedLongLong: value) }
	public convenience init(value: Int) { self.init(longLong: Int64(value)) }
	public convenience init(value: UInt) { self.init(unsignedLongLong: UInt64(value)) }
	public convenience init(value: Float) { self.init(float: value) }
	public convenience init(value: Double) { self.init(double: value) }
	public convenience init(value: Bool) { self.init(bool: value) }
}
