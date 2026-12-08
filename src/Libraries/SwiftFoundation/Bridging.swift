// Bridging.swift - Date, Data, URL and UUID as the value types of NSDate, NSData, NSURL and NSUUID
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import FoundationEssentials
import PDFoundationCF
@_exported import CoreFoundation
@_exported import Darwin
@_exported import Dispatch
@_exported import ObjectiveC

extension Date: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSDate

	public func _bridgeToObjectiveC() -> NSDate {
		NSDate(timeIntervalSinceReferenceDate: timeIntervalSinceReferenceDate)
	}

	public static func _forceBridgeFromObjectiveC(_ x: NSDate, result: inout Date?) {
		result = Date(timeIntervalSinceReferenceDate: x.timeIntervalSinceReferenceDate)
	}

	public static func _conditionallyBridgeFromObjectiveC(_ x: NSDate, result: inout Date?) -> Bool {
		_forceBridgeFromObjectiveC(x, result: &result)
		return true
	}

	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSDate?) -> Date {
		var result: Date?
		_forceBridgeFromObjectiveC(source!, result: &result)
		return result!
	}
}

extension Data: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSData

	public func _bridgeToObjectiveC() -> NSData {
		withUnsafeBytes { NSData(bytes: $0.baseAddress, length: $0.count) }
	}

	public static func _forceBridgeFromObjectiveC(_ x: NSData, result: inout Data?) {
		let n = x.length
		result = n == 0 ? Data() : Data(bytes: x.bytes, count: n)
	}

	public static func _conditionallyBridgeFromObjectiveC(_ x: NSData, result: inout Data?) -> Bool {
		_forceBridgeFromObjectiveC(x, result: &result)
		return true
	}

	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSData?) -> Data {
		var result: Data?
		_forceBridgeFromObjectiveC(source!, result: &result)
		return result!
	}
}

extension URL: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSURL

	public func _bridgeToObjectiveC() -> NSURL {
		if isFileURL {
			return NSURL(fileURLWithPath: path(percentEncoded: false), isDirectory: hasDirectoryPath)
		}
		if let base = baseURL, let url = NSURL(string: relativeString, relativeTo: base) {
			return url
		}
		if let url = NSURL(string: absoluteString) {
			return url
		}
		// a string Swift accepts and the Objective-C parser does not, kept as a path rather than trapping
		return NSURL(fileURLWithPath: absoluteString)
	}

	public static func _forceBridgeFromObjectiveC(_ x: NSURL, result: inout URL?) {
		result = _conditionalFromObjectiveC(x)
	}

	public static func _conditionallyBridgeFromObjectiveC(_ x: NSURL, result: inout URL?) -> Bool {
		result = _conditionalFromObjectiveC(x)
		return result != nil
	}

	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSURL?) -> URL {
		_conditionalFromObjectiveC(source!) ?? URL(fileURLWithPath: source!.path ?? "")
	}

	private static func _conditionalFromObjectiveC(_ x: NSURL) -> URL? {
		guard let s = x.relativeString as String? else { return nil }
		if let base = x.baseURL {
			return URL(string: s, relativeTo: base)
		}
		return URL(string: s)
	}
}

extension FoundationEssentials.UUID: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSUUID

	public func _bridgeToObjectiveC() -> NSUUID {
		var b = uuid
		return withUnsafePointer(to: &b) {
			$0.withMemoryRebound(to: UInt8.self, capacity: 16) { NSUUID(uuidBytes: $0) }
		}
	}

	public static func _forceBridgeFromObjectiveC(_ x: NSUUID, result: inout FoundationEssentials.UUID?) {
		var b: uuid_t = (0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
		withUnsafeMutablePointer(to: &b) {
			$0.withMemoryRebound(to: UInt8.self, capacity: 16) { x.getBytes($0) }
		}
		result = FoundationEssentials.UUID(uuid: b)
	}

	public static func _conditionallyBridgeFromObjectiveC(_ x: NSUUID, result: inout FoundationEssentials.UUID?) -> Bool {
		_forceBridgeFromObjectiveC(x, result: &result)
		return true
	}

	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSUUID?) -> FoundationEssentials.UUID {
		var result: FoundationEssentials.UUID?
		_forceBridgeFromObjectiveC(source!, result: &result)
		return result!
	}
}

// a time zone crosses as its identifier, an Objective-C zone this Foundation cannot name becomes GMT
extension TimeZone: _ObjectiveCBridgeable {
	public typealias _ObjectiveCType = NSTimeZone

	public func _bridgeToObjectiveC() -> NSTimeZone {
		NSTimeZone(name: identifier) ?? NSTimeZone(forSecondsFromGMT: secondsFromGMT())
	}

	public static func _forceBridgeFromObjectiveC(_ x: NSTimeZone, result: inout TimeZone?) {
		result = TimeZone(identifier: x.name) ?? TimeZone(secondsFromGMT: x.secondsFromGMT)
	}

	public static func _conditionallyBridgeFromObjectiveC(_ x: NSTimeZone, result: inout TimeZone?) -> Bool {
		_forceBridgeFromObjectiveC(x, result: &result)
		return result != nil
	}

	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSTimeZone?) -> TimeZone {
		var result: TimeZone?
		_forceBridgeFromObjectiveC(source!, result: &result)
		return result ?? TimeZone(secondsFromGMT: 0)!
	}
}
