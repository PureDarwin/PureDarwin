// FoundationExtras.swift - Swift spellings of Foundation calls apps bind: file handles, sort descriptors, archives,
// ranges, calendar and locale names, and the async notification sequence
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation
@_spi(SwiftCorelibsFoundation) import FoundationEssentials

extension NSEnumerator: Sequence {
	public func makeIterator() -> NSFastEnumerationIterator { NSFastEnumerationIterator(self) }
}

extension FileHandle {
	public func read(upToCount count: Int) throws -> Data? {
		let d = readData(ofLength: count) as Data
		return d.isEmpty ? nil : d
	}

	@discardableResult
	public func seekToEnd() throws -> UInt64 { seekToEndOfFile }
}

extension NSSortDescriptor {
	public convenience init<Root, Value>(keyPath: KeyPath<Root, Value>, ascending: Bool) {
		guard let key = keyPath._kvcKeyPathString else { fatalError("no key path string for \(keyPath)") }
		self.init(key: key, ascending: ascending)
	}
}

extension NSKeyedUnarchiver {
	public static func unarchivedObject<DecodedObjectType>(ofClass cls: DecodedObjectType.Type, from data: Data) throws -> DecodedObjectType? where DecodedObjectType: NSObject, DecodedObjectType: NSCoding {
		let classes = NSSet(object: cls as AnyClass)
		return try NSKeyedUnarchiver.unarchivedObject(ofClasses: classes as! Set<AnyHashable>, from: data) as? DecodedObjectType
	}
}

extension NSDecimal {
	public init?(string: __shared String, locale: __shared Locale? = nil) {
		let n = NSDecimalNumber(string: string, locale: locale.map { $0 as NSLocale })
		if n == NSDecimalNumber.notANumber { return nil }
		self = n.decimalValue()
	}
}

extension Date {
	public func compare(_ other: Date) -> NSComparisonResult {
		if self < other { return .orderedAscending }
		if self > other { return .orderedDescending }
		return .orderedSame
	}
}

extension Calendar {
	public var shortWeekdaySymbols: [String] { (self as NSCalendar).shortWeekdaySymbols as? [String] ?? [] }
	public var standaloneWeekdaySymbols: [String] { (self as NSCalendar).standaloneWeekdaySymbols as? [String] ?? [] }
}

extension TimeZone {
	public func localizedName(for style: NSTimeZone.NameStyle, locale: Locale?) -> String? {
		return (self as NSTimeZone).localizedName(style, locale: locale.map { $0 as NSLocale } ?? NSLocale.current)
	}
}

extension Locale {
	// the Windows LCIDs of the common languages
	public static func windowsLocaleCode(fromIdentifier identifier: String) -> Int? {
		let table: [String: Int] = [
			"ar": 0x0401, "bg": 0x0402, "ca": 0x0403, "zh_TW": 0x0404, "zh-Hant": 0x0404, "cs": 0x0405, "da": 0x0406,
			"de": 0x0407, "de_DE": 0x0407, "el": 0x0408, "en": 0x0409, "en_US": 0x0409, "es": 0x0c0a, "es_ES": 0x0c0a,
			"fi": 0x040b, "fr": 0x040c, "fr_FR": 0x040c, "he": 0x040d, "hu": 0x040e, "is": 0x040f, "it": 0x0410, "it_IT": 0x0410,
			"ja": 0x0411, "ja_JP": 0x0411, "ko": 0x0412, "ko_KR": 0x0412, "nl": 0x0413, "nl_NL": 0x0413, "nb": 0x0414, "pl": 0x0415,
			"pt_BR": 0x0416, "pt": 0x0816, "pt_PT": 0x0816, "ro": 0x0418, "ru": 0x0419, "hr": 0x041a, "sk": 0x041b, "sv": 0x041d,
			"th": 0x041e, "tr": 0x041f, "uk": 0x0422, "id": 0x0421, "vi": 0x042a, "hi": 0x0439, "zh_CN": 0x0804, "zh-Hans": 0x0804,
			"en_GB": 0x0809, "es_MX": 0x080a, "fr_CA": 0x0c0c, "en_AU": 0x0c09, "en_CA": 0x1009,
		]
		let id = identifier.replacingOccurrences(of: "-", with: "_")
		let parts = id.split(separator: "_")
		// a bare language gets its neutral code, the primary language id alone
		if parts.count == 1, let v = table[id] { return v & 0x3ff }
		if let v = table[id] { return v }
		if let lang = parts.first, let v = table[String(lang)] { return v }
		return nil
	}
}

extension Locale.Language {
	public init(identifier: String) {
		let parts = identifier.replacingOccurrences(of: "_", with: "-").split(separator: "-").map(String.init)
		var script: Locale.Script?
		var region: Locale.Region?
		for p in parts.dropFirst() {
			if p.count == 4 { script = Locale.Script(p) } else if p.count == 2 || p.count == 3 { region = Locale.Region(p) }
		}
		self.init(languageCode: parts.first.map { Locale.LanguageCode($0) }, script: script, region: region)
	}

	public var languageCode: Locale.LanguageCode? { _components.languageCode }

	public var maximalIdentifier: String {
		var c = _components
		if c.script == nil, let code = c.languageCode?.identifier { c.script = _likelyScript(code).map { Locale.Script($0) } }
		if c.region == nil, let code = c.languageCode?.identifier { c.region = _likelyRegion(code).map { Locale.Region($0) } }
		return [c.languageCode?.identifier, c.script?.identifier, c.region?.identifier].compactMap { $0 }.joined(separator: "-")
	}

	public var characterDirection: NSLocale.LanguageDirection {
		guard let code = languageCode?.identifier else { return .unknown }
		return ["ar", "he", "fa", "ur", "yi", "ps", "sd", "ug", "dv", "ckb"].contains(code) ? .rightToLeft : .leftToRight
	}
}

private func _likelyScript(_ lang: String) -> String? {
	switch lang {
	case "ar", "fa", "ur", "ps": return "Arab"
	case "he", "yi": return "Hebr"
	case "ru", "uk", "bg", "sr", "mk", "be", "kk": return "Cyrl"
	case "el": return "Grek"
	case "zh": return "Hans"
	case "ja": return "Jpan"
	case "ko": return "Kore"
	case "th": return "Thai"
	case "hi", "mr", "ne": return "Deva"
	default: return "Latn"
	}
}

private func _likelyRegion(_ lang: String) -> String? {
	let t = ["en": "US", "fr": "FR", "de": "DE", "es": "ES", "it": "IT", "ja": "JP", "zh": "CN", "ko": "KR", "pt": "BR",
		"ru": "RU", "nl": "NL", "sv": "SE", "da": "DK", "fi": "FI", "nb": "NO", "pl": "PL", "tr": "TR", "ar": "EG", "he": "IL",
		"cs": "CZ", "el": "GR", "hu": "HU", "uk": "UA", "th": "TH", "vi": "VN", "id": "ID", "hi": "IN", "ro": "RO", "sk": "SK"]
	return t[lang]
}

extension NotificationCenter {
	// the posts of one notification as an async sequence
	public final class Notifications: AsyncSequence, @unchecked Sendable {
		public typealias Element = Notification
		let lock = NSLock()
		var pending: [Notification] = []
		var waiter: CheckedContinuation<Notification?, Never>?
		var token: NSObjectProtocol?
		weak var center: NotificationCenter?

		init() {}

		deinit {
			if let t = token { center?.removeObserver(t) }
		}

		func post(_ n: Notification) {
			lock.lock()
			if let w = waiter {
				waiter = nil
				lock.unlock()
				w.resume(returning: n)
			} else {
				pending.append(n)
				lock.unlock()
			}
		}

		func next() async -> Notification? {
			return await withCheckedContinuation { c in
				lock.lock()
				if !pending.isEmpty {
					let n = pending.removeFirst()
					lock.unlock()
					c.resume(returning: n)
				} else {
					waiter = c
					lock.unlock()
				}
			}
		}

		public struct Iterator: AsyncIteratorProtocol {
			let source: Notifications
			public mutating func next() async -> Notification? { await source.next() }
		}

		public func makeAsyncIterator() -> Iterator { Iterator(source: self) }
	}

	public func notifications(named name: Notification.Name, object: AnyObject? = nil) -> Notifications {
		let n = Notifications()
		n.center = self
		n.token = addObserver(forName: name, object: object, queue: nil) { [weak n] note in n?.post(note) }
		return n
	}
}

extension NSRange {
	public init<R: RangeExpression, S: AttributedStringProtocol>(_ region: R, in target: S) where R.Bound == AttributedString.Index {
		let r = region.relative(to: target.characters)
		let chars = target.characters
		let s = String(chars)
		let lo = chars.distance(from: chars.startIndex, to: r.lowerBound)
		let hi = chars.distance(from: chars.startIndex, to: r.upperBound)
		let i0 = s.index(s.startIndex, offsetBy: lo)
		let i1 = s.index(s.startIndex, offsetBy: hi)
		self.init(location: s.utf16.distance(from: s.startIndex, to: i0), length: s.utf16.distance(from: i0, to: i1))
	}
}

extension Range where Bound == AttributedString.Index {
	public init?<S: AttributedStringProtocol>(_ range: NSRange, in string: S) {
		let s = String(string.characters)
		guard range.location != NSNotFound, range.location + range.length <= s.utf16.count else { return nil }
		let u0 = s.utf16.index(s.utf16.startIndex, offsetBy: range.location)
		let u1 = s.utf16.index(u0, offsetBy: range.length)
		guard let c0 = u0.samePosition(in: s), let c1 = u1.samePosition(in: s) else { return nil }
		let lo = s.distance(from: s.startIndex, to: c0)
		let hi = s.distance(from: s.startIndex, to: c1)
		let chars = string.characters
		self = chars.index(chars.startIndex, offsetBy: lo)..<chars.index(chars.startIndex, offsetBy: hi)
	}
}
