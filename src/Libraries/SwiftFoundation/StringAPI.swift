//===----------------------------------------------------------------------===//
//
// This source file is part of the Swift.org open source project
//
// Copyright (c) 2014 - 2017 Apple Inc. and the Swift project authors
// Licensed under Apache License v2.0 with Runtime Library Exception
//
// See https://swift.org/LICENSE.txt for license information
// See https://swift.org/CONTRIBUTORS.txt for the list of Swift project authors
//
//===----------------------------------------------------------------------===//
// Adapted for PureDarwin from swift-5.4.3-RELEASE stdlib/public/Darwin/Foundation/NSStringAPI.swift:
// the String and StringProtocol methods apps call, over PD's NSString

@_exported import Foundation

extension String {
	public static func localizedStringWithFormat(_ format: String, _ arguments: CVarArg...) -> String {
		return withVaList(arguments) { NSString(format: format, locale: NSLocale.current, arguments: $0) as String }
	}

	public init(format: __shared String, locale: __shared Locale?, _ args: CVarArg...) {
		self = withVaList(args) { NSString(format: format, locale: locale.map { $0 as NSLocale }, arguments: $0) as String }
	}

	public init(format: __shared String, locale: __shared Locale?, arguments: __shared [CVarArg]) {
		self = withVaList(arguments) { NSString(format: format, locale: locale.map { $0 as NSLocale }, arguments: $0) as String }
	}
}

extension StringProtocol {
	var _ns: NSString { String(self) as NSString }

	public func canBeConverted(to encoding: String.Encoding) -> Bool {
		switch encoding {
		case .utf8, .utf16, .unicode, .utf16BigEndian, .utf16LittleEndian, .utf32, .utf32BigEndian, .utf32LittleEndian: return true
		case .ascii, .nonLossyASCII: return unicodeScalars.allSatisfy { $0.value < 0x80 }
		case .isoLatin1: return unicodeScalars.allSatisfy { $0.value < 0x100 }
		default:
			guard let e = NSStringEncoding(rawValue: encoding.rawValue) else { return false }
			return _ns.data(using: e, allowLossyConversion: false) != nil
		}
	}

	public func caseInsensitiveCompare<T: StringProtocol>(_ aString: T) -> NSComparisonResult {
		return _ns.caseInsensitiveCompare(String(aString))
	}

	public func localizedCompare<T: StringProtocol>(_ aString: T) -> NSComparisonResult {
		return _ns.localizedCompare(String(aString))
	}

	public func localizedCaseInsensitiveCompare<T: StringProtocol>(_ aString: T) -> NSComparisonResult {
		return _ns.localizedCaseInsensitiveCompare(String(aString))
	}

	// Finder-like ordering: case-insensitive, numbers by value
	public func localizedStandardCompare<T: StringProtocol>(_ string: T) -> NSComparisonResult {
		return _ns.compare(String(string), options: NSString.CompareOptions(rawValue: 1 | 64))
	}

	public var localizedUppercase: String { String(self).uppercased() }
	public var localizedLowercase: String { String(self).lowercased() }
	public var localizedCapitalized: String { _ns.capitalized }

	public func addingPercentEncoding(withAllowedCharacters allowedCharacters: CharacterSet) -> String? {
		var out = ""
		for b in String(self).utf8 {
			let s = Unicode.Scalar(b)
			if b < 0x80 && allowedCharacters.contains(s) {
				out.unicodeScalars.append(s)
			} else {
				out += "%" + String(b, radix: 16, uppercase: true).leftPadded(2)
			}
		}
		return out
	}

	public var removingPercentEncoding: String? {
		var bytes: [UInt8] = []
		var it = Array(String(self).utf8)[...]
		while let b = it.popFirst() {
			if b == UInt8(ascii: "%") {
				guard it.count >= 2, let v = UInt8(String(decoding: it.prefix(2), as: UTF8.self), radix: 16) else { return nil }
				bytes.append(v)
				it = it.dropFirst(2)
			} else {
				bytes.append(b)
			}
		}
		return String(validatingUTF8: bytes.map { CChar(bitPattern: $0) } + [0])
	}

	public func padding<T: StringProtocol>(toLength newLength: Int, withPad padString: T, startingAt padIndex: Int) -> String {
		return _ns.padding(toLength: newLength, with: String(padString), startingAt: padIndex)
	}

	public func enumerateSubstrings<R: RangeExpression>(in range: R, options opts: NSString.EnumerationOptions = [], _ body: @escaping (_ substring: String?, _ substringRange: Range<String.Index>, _ enclosingRange: Range<String.Index>, inout Bool) -> Void) where R.Bound == String.Index {
		let s = String(self)
		let r = range.relative(to: s)
		var parts: [(Range<String.Index>, Range<String.Index>)] = []
		let kind = opts.rawValue & 0xff
		switch kind {
		case NSString.EnumerationOptions.byLines.rawValue, NSString.EnumerationOptions.byParagraphs.rawValue:
			var start = r.lowerBound
			var i = start
			while i < r.upperBound {
				let c = s[i]
				if c.isNewline {
					let next = s.index(after: i)
					parts.append((start..<i, start..<next))
					start = next
				}
				i = s.index(after: i)
			}
			if start < r.upperBound { parts.append((start..<r.upperBound, start..<r.upperBound)) }
		case NSString.EnumerationOptions.byWords.rawValue:
			var i = r.lowerBound
			var encStart = i
			while i < r.upperBound {
				if s[i].isLetter || s[i].isNumber {
					var j = i
					while j < r.upperBound && (s[j].isLetter || s[j].isNumber || s[j] == "'") { j = s.index(after: j) }
					var k = j
					while k < r.upperBound && !(s[k].isLetter || s[k].isNumber) { k = s.index(after: k) }
					parts.append((i..<j, encStart..<k))
					i = k
					encStart = k
				} else {
					i = s.index(after: i)
				}
			}
		default:
			var i = r.lowerBound
			while i < r.upperBound {
				let next = s.index(after: i)
				parts.append((i..<next, i..<next))
				i = next
			}
		}
		if opts.contains(.reverse) { parts.reverse() }
		var stop = false
		for (sub, enc) in parts {
			body(opts.contains(.substringNotRequired) ? nil : String(s[sub]), sub, enc, &stop)
			if stop { break }
		}
	}
}

extension String {
	fileprivate func leftPadded(_ n: Int) -> String { count >= n ? self : String(repeating: "0", count: n - count) + self }
}
