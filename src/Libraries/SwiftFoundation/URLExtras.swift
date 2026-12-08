// URLExtras.swift - URL resource values and directories, and Calendar, Locale and IndexPath bridged to their classes
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

extension URL {
	public func resourceValues(forKeys keys: Set<NSURLResourceKey>) throws -> URLResourceValues {
		let d = try (self as NSURL).resourceValues(forKeys: keys.map { $0.rawValue as NSString })
		var values: [NSURLResourceKey: Any] = [:]
		for (k, v) in d { if let key = k as? String { values[NSURLResourceKey(rawValue: key)] = v } }
		return URLResourceValues(keys: keys, values: values)
	}

	public mutating func setResourceValues(_ values: URLResourceValues) throws {
		for (k, v) in values._values {
			try (self as NSURL).setResourceValue(v, forKey: k)
		}
	}

	public func checkResourceIsReachable() throws -> Bool {
		try (self as NSURL).checkResourceIsReachable()
		return true
	}

	// no sandbox extensions on PD, every path is already reachable
	public func startAccessingSecurityScopedResource() -> Bool { true }
	public func stopAccessingSecurityScopedResource() {}

	public static var documentsDirectory: URL { _home("Documents") }
	public static var applicationSupportDirectory: URL { _home("Library/Application Support") }

	private static func _home(_ sub: String) -> URL {
		return URL(fileURLWithPath: NSHomeDirectory(), isDirectory: true).appendingPathComponent(sub, isDirectory: true)
	}
}

extension Calendar: _ObjectiveCBridgeable {
	public func _bridgeToObjectiveC() -> NSCalendar {
		let c = NSCalendar(calendarIdentifier: _nsIdentifier(identifier)) ?? NSCalendar.current as NSCalendar
		c.timeZone = timeZone as NSTimeZone
		if let l = locale { c.locale = l as NSLocale }
		c.firstWeekday = firstWeekday
		c.minimumDaysInFirstWeek = minimumDaysInFirstWeek
		return c
	}
	public static func _forceBridgeFromObjectiveC(_ x: NSCalendar, result: inout Calendar?) { result = _unconditionallyBridgeFromObjectiveC(x) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSCalendar, result: inout Calendar?) -> Bool {
		result = _unconditionallyBridgeFromObjectiveC(x)
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSCalendar?) -> Calendar {
		guard let source = source else { return Calendar.current }
		var c = Calendar(identifier: _swiftIdentifier(source.calendarIdentifier))
		c.timeZone = source.timeZone as TimeZone
		c.locale = source.locale as Locale
		c.firstWeekday = source.firstWeekday
		c.minimumDaysInFirstWeek = source.minimumDaysInFirstWeek
		return c
	}
}

private let _calendarIdentifiers: [(Calendar.Identifier, String)] = [
	(.gregorian, "gregorian"), (.buddhist, "buddhist"), (.chinese, "chinese"), (.coptic, "coptic"),
	(.ethiopicAmeteMihret, "ethiopic"), (.ethiopicAmeteAlem, "ethiopic-amete-alem"), (.hebrew, "hebrew"),
	(.iso8601, "iso8601"), (.indian, "indian"), (.islamic, "islamic"), (.islamicCivil, "islamic-civil"),
	(.japanese, "japanese"), (.persian, "persian"), (.republicOfChina, "roc"), (.islamicTabular, "islamic-tbla"),
	(.islamicUmmAlQura, "islamic-umalqura"),
]

private func _nsIdentifier(_ id: Calendar.Identifier) -> String {
	return _calendarIdentifiers.first { $0.0 == id }?.1 ?? "gregorian"
}

private func _swiftIdentifier(_ s: String) -> Calendar.Identifier {
	return _calendarIdentifiers.first { $0.1 == s }?.0 ?? .gregorian
}

extension Locale: _ObjectiveCBridgeable {
	public func _bridgeToObjectiveC() -> NSLocale { NSLocale(localeIdentifier: identifier) }
	public static func _forceBridgeFromObjectiveC(_ x: NSLocale, result: inout Locale?) { result = _unconditionallyBridgeFromObjectiveC(x) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSLocale, result: inout Locale?) -> Bool {
		result = _unconditionallyBridgeFromObjectiveC(x)
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSLocale?) -> Locale {
		guard let source = source else { return Locale.current }
		return Locale(identifier: source.localeIdentifier)
	}
}

extension IndexPath: _ObjectiveCBridgeable {
	public func _bridgeToObjectiveC() -> NSIndexPath {
		let a = Array(self)
		return a.withUnsafeBufferPointer { NSIndexPath(indexes: $0.baseAddress!, length: $0.count) }
	}
	public static func _forceBridgeFromObjectiveC(_ x: NSIndexPath, result: inout IndexPath?) { result = _unconditionallyBridgeFromObjectiveC(x) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSIndexPath, result: inout IndexPath?) -> Bool {
		result = _unconditionallyBridgeFromObjectiveC(x)
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSIndexPath?) -> IndexPath {
		guard let source = source else { return IndexPath() }
		var a = [Int](repeating: 0, count: source.length)
		a.withUnsafeMutableBufferPointer { source.getIndexes($0.baseAddress!, range: NSRange(location: 0, length: $0.count)) }
		return IndexPath(indexes: a)
	}
}
