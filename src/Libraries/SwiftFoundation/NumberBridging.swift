// NumberBridging.swift - CGFloat as NSNumber and the init(truncating:) and init(exactly:) conversions
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

extension CGFloat: _ObjectiveCBridgeable {
	public init(truncating number: __shared NSNumber) { self.init(number.doubleValue) }

	public init?(exactly number: __shared NSNumber) {
		guard let d = Double(exactly: number) else { return nil }
		self.init(d)
	}

	public func _bridgeToObjectiveC() -> NSNumber { NSNumber(double: Double(self)) }
	public static func _forceBridgeFromObjectiveC(_ x: NSNumber, result: inout CGFloat?) { result = CGFloat(x.doubleValue) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNumber, result: inout CGFloat?) -> Bool {
		result = CGFloat(x.doubleValue)
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNumber?) -> CGFloat { CGFloat(source!.doubleValue) }
}

extension Int {
	public init(truncating number: __shared NSNumber) { self = Int(truncatingIfNeeded: number.longLongValue) }
	public init?(exactly number: __shared NSNumber) {
		var r: Int?
		guard Int._conditionallyBridgeFromObjectiveC(number, result: &r), let v = r else { return nil }
		self = v
	}
}

extension Int8 {
	public init(truncating number: __shared NSNumber) { self = Int8(truncatingIfNeeded: number.longLongValue) }
}

extension Int16 {
	public init(truncating number: __shared NSNumber) { self = Int16(truncatingIfNeeded: number.longLongValue) }
}

extension Int32 {
	public init(truncating number: __shared NSNumber) { self = Int32(truncatingIfNeeded: number.longLongValue) }
}

extension Int64 {
	public init(truncating number: __shared NSNumber) { self = number.longLongValue }
}

extension UInt {
	public init(truncating number: __shared NSNumber) { self = UInt(truncatingIfNeeded: number.unsignedLongLongValue) }
}

extension UInt8 {
	public init(truncating number: __shared NSNumber) { self = UInt8(truncatingIfNeeded: number.unsignedLongLongValue) }
}

extension UInt16 {
	public init(truncating number: __shared NSNumber) { self = UInt16(truncatingIfNeeded: number.unsignedLongLongValue) }
}

extension UInt32 {
	public init(truncating number: __shared NSNumber) { self = UInt32(truncatingIfNeeded: number.unsignedLongLongValue) }
}

extension UInt64 {
	public init(truncating number: __shared NSNumber) { self = number.unsignedLongLongValue }
}

extension Float {
	public init(truncating number: __shared NSNumber) { self = number.floatValue }
}

extension Double {
	public init(truncating number: __shared NSNumber) { self = number.doubleValue }
	public init?(exactly number: __shared NSNumber) {
		let d = number.doubleValue
		if Double(number.longLongValue) != d && d.rounded() == d { return nil }
		self = d
	}
}

extension Bool {
	public init(truncating number: __shared NSNumber) { self = number.boolValue }
}
