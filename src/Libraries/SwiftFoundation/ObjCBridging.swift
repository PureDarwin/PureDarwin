// ObjCBridging.swift - NSError as Error, Notification and Dictionary bridged to their Objective-C classes, and the spellings apps built against macOS bind
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import CoreFoundation

// an NSError thrown or caught from Objective-C is the Error itself
extension NSError: Error {
	@nonobjc public var _domain: String { return domain }
	@nonobjc public var _code: Int { return code }
	@nonobjc public var _userInfo: AnyObject? { return userInfo as NSDictionary }
	@nonobjc public func _getEmbeddedNSError() -> AnyObject? { return self }
}

public func _convertNSErrorToError(_ error: NSError?) -> Error {
	if let error = error { return error }
	return NSError(domain: "NSCocoaErrorDomain", code: 0, userInfo: [:])
}

public func _convertErrorToNSError(_ error: Error) -> NSError {
	return unsafeDowncast(_bridgeErrorToNSError(error), to: NSError.self)
}

// a Dictionary is bridged one pair at a time, keys and values each through their own bridge
extension Dictionary: _ObjectiveCBridgeable {
	public func _bridgeToObjectiveC() -> NSDictionary {
		return unsafeBitCast(_bridgeToObjectiveCImpl(), to: NSDictionary.self)
	}

	public static func _forceBridgeFromObjectiveC(_ d: NSDictionary, result: inout Dictionary?) {
		result = _unconditionallyBridgeFromObjectiveC(d)
	}

	public static func _conditionallyBridgeFromObjectiveC(_ x: NSDictionary, result: inout Dictionary?) -> Bool {
		var out = Dictionary(minimumCapacity: x.count)

		for k in x.allKeys {
			guard let key = Swift._conditionallyBridgeFromObjectiveC(k as AnyObject, Key.self),
			      let object = x.object(forKey: k),
			      let value = Swift._conditionallyBridgeFromObjectiveC(object as AnyObject, Value.self) else {
				result = nil
				return false
			}
			out[key] = value
		}
		result = out
		return true
	}

	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSDictionary?) -> Dictionary {
		var result: Dictionary?

		guard let source = source else { return Dictionary() }
		if !_conditionallyBridgeFromObjectiveC(source, result: &result) {
			fatalError("unable to bridge NSDictionary to Dictionary")
		}
		return result!
	}
}

extension Notification: _ObjectiveCBridgeable {
	public func _bridgeToObjectiveC() -> NSNotification {
		return NSNotification(name: name, object: object, userInfo: userInfo ?? [:])
	}

	public static func _forceBridgeFromObjectiveC(_ x: NSNotification, result: inout Notification?) {
		result = _unconditionallyBridgeFromObjectiveC(x)
	}

	public static func _conditionallyBridgeFromObjectiveC(_ x: NSNotification, result: inout Notification?) -> Bool {
		result = _unconditionallyBridgeFromObjectiveC(x)
		return true
	}

	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSNotification?) -> Notification {
		guard let source = source else { return Notification(name: Name("")) }
		return Notification(name: source.name, object: source.object, userInfo: source.userInfo)
	}
}

extension NSPredicate {
	public convenience init(format predicateFormat: __shared String, _ args: CVarArg...) {
		self.init(format: predicateFormat, arguments: getVaList(args))
	}
}

extension Data {
	// the Objective-C option type, which is what the apps built against macOS pass
	@_disfavoredOverload
	public init(contentsOf url: __shared URL, options: NSDataReadingOptions) throws {
		var readOptions: Data.ReadingOptions = []

		if options.contains(.mappedIfSafe) { readOptions.insert(.mappedIfSafe) }
		if options.contains(.uncached) { readOptions.insert(.uncached) }
		if options.contains(.mappedAlways) { readOptions.insert(.alwaysMapped) }
		try self.init(contentsOf: url, options: readOptions)
	}
}

extension StringProtocol {
	public func localizedCaseInsensitiveContains<T: StringProtocol>(_ other: T) -> Bool {
		let haystack = Array(String(self).lowercased().utf16)
		let needle = Array(String(other).lowercased().utf16)

		if needle.isEmpty { return false }
		if needle.count > haystack.count { return false }
		for start in 0...(haystack.count - needle.count) where Array(haystack[start..<start + needle.count]) == needle {
			return true
		}
		return false
	}
}

// the error protocols apps declare and read
public protocol LocalizedError: Error {
	var errorDescription: String? { get }
	var failureReason: String? { get }
	var recoverySuggestion: String? { get }
	var helpAnchor: String? { get }
}

extension LocalizedError {
	public var errorDescription: String? { return nil }
	public var failureReason: String? { return nil }
	public var recoverySuggestion: String? { return nil }
	public var helpAnchor: String? { return nil }
}

extension Error {
	public var localizedDescription: String {
		if let localized = self as? LocalizedError, let text = localized.errorDescription { return text }
		return _convertErrorToNSError(self).localizedDescription
	}
}

extension Data {
	@_disfavoredOverload
	public func base64EncodedString(options: NSDataBase64EncodingOptions) -> String {
		return (self as NSData).base64EncodedString(options: options)
	}
}

extension FileHandle {
	// nothing left to read is nil, as at the end of a pipe
	public func readToEnd() throws -> Data? {
		let data = readDataToEndOfFile
		return data.isEmpty ? nil : data
	}
}

// the String methods Foundation adds, over the UTF-16 view the Objective-C strings use
private func _pdSearch(_ text: [UInt16], _ target: [UInt16], _ options: NSString.CompareOptions, in span: Range<Int>) -> Range<Int>? {
	if target.isEmpty || target.count > span.count { return nil }
	let last = span.upperBound - target.count
	var starts = Array(span.lowerBound...last)

	if options.contains(.backwardsSearch) { starts.reverse() }
	for start in starts where Array(text[start..<start + target.count]) == target { return start..<start + target.count }
	return nil
}

private func folded(_ s: String, _ options: NSString.CompareOptions) -> [UInt16] {
	return Array((options.contains(.caseInsensitiveSearch) ? s.lowercased() : s).utf16)
}

extension StringProtocol {
	// String.CompareOptions is the Essentials type here, the search works on the Objective-C one with the same values
	public func range<T: StringProtocol>(of aString: T, options mask: String.CompareOptions, range searchRange: Range<Index>? = nil, locale: Locale? = nil) -> Range<Index>? {
		return range(of: aString, options: NSString.CompareOptions(rawValue: UInt(mask.rawValue)), range: searchRange, locale: locale)
	}

	public func replacingOccurrences<Target: StringProtocol, Replacement: StringProtocol>(of target: Target, with replacement: Replacement, options: String.CompareOptions, range searchRange: Range<Index>? = nil) -> String {
		return replacingOccurrences(of: target, with: replacement, options: NSString.CompareOptions(rawValue: UInt(options.rawValue)), range: searchRange)
	}
}

extension StringProtocol {
	public func range<T: StringProtocol>(of aString: T, options mask: NSString.CompareOptions = [], range searchRange: Range<Index>? = nil, locale: Locale? = nil) -> Range<Index>? {
		let whole = String(self)
		let text = folded(whole, mask)
		let span: Range<Int>

		if let r = searchRange {
			span = r.lowerBound.utf16Offset(in: self)..<r.upperBound.utf16Offset(in: self)
		} else {
			span = 0..<text.count
		}
		guard let found = _pdSearchSpan(text, folded(String(aString), mask), mask, span) else { return nil }
		// offsets count from this string's own start, which for a substring is not the start of its base
		let start = utf16.index(startIndex, offsetBy: found.lowerBound)
		let end = utf16.index(startIndex, offsetBy: found.upperBound)

		return start..<end
	}

	public func contains<T: StringProtocol>(_ other: T) -> Bool {
		return range(of: other) != nil
	}

	public func replacingOccurrences<Target: StringProtocol, Replacement: StringProtocol>(of target: Target, with replacement: Replacement, options: NSString.CompareOptions = [], range searchRange: Range<Index>? = nil) -> String {
		let whole = String(self)
		let text = Array(whole.utf16)
		let key = folded(String(target), options)
		let haystack = folded(whole, options)
		var out: [UInt16] = []
		var from = 0
		var limit = text.count

		if let r = searchRange {
			from = r.lowerBound.utf16Offset(in: self)
			limit = r.upperBound.utf16Offset(in: self)
		}
		out.append(contentsOf: text[0..<from])
		while from < limit, let hit = _pdSearchSpan(haystack, key, [], from..<limit) {
			out.append(contentsOf: text[from..<hit.lowerBound])
			out.append(contentsOf: Array(String(replacement).utf16))
			from = hit.upperBound
		}
		out.append(contentsOf: text[from...])
		return String(decoding: out, as: UTF16.self)
	}
}

func _pdSearchSpan(_ text: [UInt16], _ target: [UInt16], _ options: NSString.CompareOptions, _ span: Range<Int>) -> Range<Int>? {
	return _pdSearch(text, target, options, in: span)
}
