// CharacterSet.swift - a set of Unicode scalars, the predefined sets answering through NSCharacterSet
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
@_exported import FoundationEssentials

public struct CharacterSet: Hashable, Equatable, Sendable {
	indirect enum Repr: Hashable, Sendable {
		case predefined(Int)
		case scalars(Set<UInt32>)
		case ranges([ClosedRange<UInt32>])
		case union(Repr, Repr)
		case intersection(Repr, Repr)
		case inverted(Repr)
		case objc(NSCharacterSet)
	}

	var repr: Repr

	init(_ r: Repr) { repr = r }

	static func ns(_ id: Int) -> NSCharacterSet {
		switch id {
		case 0: return NSCharacterSet.alphanumericCharacterSet
		case 1: return NSCharacterSet.controlCharacterSet
		case 2: return NSCharacterSet.decimalDigitCharacterSet
		case 3: return NSCharacterSet.letterCharacterSet
		case 4: return NSCharacterSet.lowercaseLetterCharacterSet
		case 5: return NSCharacterSet.newlineCharacterSet
		case 6: return NSCharacterSet.punctuationCharacterSet
		case 7: return NSCharacterSet.uppercaseLetterCharacterSet
		case 8: return NSCharacterSet.whitespaceAndNewlineCharacterSet
		case 9: return NSCharacterSet.whitespaceCharacterSet
		default: return NSCharacterSet.whitespaceCharacterSet
		}
	}

	// the URL component sets: the unreserved and sub-delimiter characters of RFC 3986 plus what each component adds
	static func urlAllowed(_ id: Int) -> Set<UInt32> {
		var set = Set<UInt32>()
		for c in "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~!$&'()*+,;=".unicodeScalars { set.insert(c.value) }
		let extra: String
		switch id {
		case 11: extra = "[]:"
		case 12, 15: extra = ""
		case 13: extra = ":@/"
		default: extra = ":@/?"
		}
		for c in extra.unicodeScalars { set.insert(c.value) }
		if id == 15 { set.remove(UInt32(UInt8(ascii: ":"))) }
		return set
	}

	static func test(_ r: Repr, _ v: UInt32) -> Bool {
		switch r {
		case .predefined(16): return Unicode.Scalar(v).map(isSymbol) ?? false
		case .predefined(let id) where id >= 10: return urlAllowed(id).contains(v)
		case .predefined(let id): return ns(id).longCharacterIsMember(v)
		case .scalars(let s): return s.contains(v)
		case .ranges(let rs): return rs.contains { $0.contains(v) }
		case .union(let a, let b): return test(a, v) || test(b, v)
		case .intersection(let a, let b): return test(a, v) && test(b, v)
		case .inverted(let a): return !test(a, v)
		case .objc(let ns): return ns.longCharacterIsMember(v)
		}
	}

	public init() { repr = .scalars([]) }
	public init(charactersIn string: __shared String) { repr = .scalars(Set(string.unicodeScalars.map { $0.value })) }
	public init(charactersIn range: Range<Unicode.Scalar>) { repr = .ranges(range.lowerBound.value == range.upperBound.value ? [] : [range.lowerBound.value...(range.upperBound.value - 1)]) }
	public init(charactersIn range: ClosedRange<Unicode.Scalar>) { repr = .ranges([range.lowerBound.value...range.upperBound.value]) }

	public static var alphanumerics: CharacterSet { CharacterSet(.predefined(0)) }
	public static var controlCharacters: CharacterSet { CharacterSet(.predefined(1)) }
	public static var decimalDigits: CharacterSet { CharacterSet(.predefined(2)) }
	public static var letters: CharacterSet { CharacterSet(.predefined(3)) }
	public static var lowercaseLetters: CharacterSet { CharacterSet(.predefined(4)) }
	public static var newlines: CharacterSet { CharacterSet(.predefined(5)) }
	public static var punctuationCharacters: CharacterSet { CharacterSet(.predefined(6)) }
	public static var uppercaseLetters: CharacterSet { CharacterSet(.predefined(7)) }
	public static var whitespacesAndNewlines: CharacterSet { CharacterSet(.predefined(8)) }
	public static var whitespaces: CharacterSet { CharacterSet(.predefined(9)) }
	public static var urlFragmentAllowed: CharacterSet { CharacterSet(.predefined(10)) }
	public static var urlHostAllowed: CharacterSet { CharacterSet(.predefined(11)) }
	public static var urlPasswordAllowed: CharacterSet { CharacterSet(.predefined(12)) }
	public static var urlPathAllowed: CharacterSet { CharacterSet(.predefined(13)) }
	public static var urlQueryAllowed: CharacterSet { CharacterSet(.predefined(14)) }
	public static var urlUserAllowed: CharacterSet { CharacterSet(.predefined(15)) }
	// the Unicode symbol categories: math, currency, modifier and other symbols
	public static var symbols: CharacterSet { CharacterSet(.predefined(16)) }
	static func isSymbol(_ s: Unicode.Scalar) -> Bool {
		switch s.properties.generalCategory {
		case .mathSymbol, .currencySymbol, .modifierSymbol, .otherSymbol: return true
		default: return false
		}
	}

	public func contains(_ member: Unicode.Scalar) -> Bool { CharacterSet.test(repr, member.value) }
	public var inverted: CharacterSet { CharacterSet(.inverted(repr)) }
	public func union(_ other: CharacterSet) -> CharacterSet { CharacterSet(.union(repr, other.repr)) }
	public func intersection(_ other: CharacterSet) -> CharacterSet { CharacterSet(.intersection(repr, other.repr)) }
	public func subtracting(_ other: CharacterSet) -> CharacterSet { CharacterSet(.intersection(repr, .inverted(other.repr))) }

	public mutating func insert(charactersIn string: String) { repr = .union(repr, .scalars(Set(string.unicodeScalars.map { $0.value }))) }
	public mutating func remove(charactersIn string: String) { repr = .intersection(repr, .inverted(.scalars(Set(string.unicodeScalars.map { $0.value })))) }
	@discardableResult
	public mutating func insert(_ member: Unicode.Scalar) -> (inserted: Bool, memberAfterInsert: Unicode.Scalar) {
		let had = contains(member)
		repr = .union(repr, .scalars([member.value]))
		return (!had, member)
	}
	@discardableResult
	public mutating func remove(_ member: Unicode.Scalar) -> Unicode.Scalar? {
		guard contains(member) else { return nil }
		repr = .intersection(repr, .inverted(.scalars([member.value])))
		return member
	}
	public mutating func formUnion(_ other: CharacterSet) { repr = .union(repr, other.repr) }
	public mutating func formIntersection(_ other: CharacterSet) { repr = .intersection(repr, other.repr) }
	public mutating func subtract(_ other: CharacterSet) { repr = .intersection(repr, .inverted(other.repr)) }
	public mutating func invert() { repr = .inverted(repr) }
}

extension CharacterSet {
	@discardableResult
	public mutating func update(with newMember: Unicode.Scalar) -> Unicode.Scalar? {
		// macOS hands back the member whether or not it was there
		repr = .union(repr, .scalars([newMember.value]))
		return newMember
	}
}

// an NSCharacterSet that asks the Swift set
final class _PDSwiftCharacterSet: NSCharacterSet {
	var set = CharacterSet()
	override func characterIsMember(_ c: unichar) -> Bool { set.contains(Unicode.Scalar(UInt32(c)) ?? "\u{0}") }
	override func longCharacterIsMember(_ c: UTF32Char) -> Bool { Unicode.Scalar(c).map { set.contains($0) } ?? false }
}

extension CharacterSet: _ObjectiveCBridgeable {
	public func _bridgeToObjectiveC() -> NSCharacterSet {
		switch repr {
		case .predefined(let id) where id < 10: return CharacterSet.ns(id)
		case .objc(let ns): return ns
		default:
			let o = _PDSwiftCharacterSet()
			o.set = self
			return o
		}
	}
	public static func _forceBridgeFromObjectiveC(_ x: NSCharacterSet, result: inout CharacterSet?) { result = _unconditionallyBridgeFromObjectiveC(x) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSCharacterSet, result: inout CharacterSet?) -> Bool {
		result = _unconditionallyBridgeFromObjectiveC(x)
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSCharacterSet?) -> CharacterSet {
		guard let source = source else { return CharacterSet() }
		if let s = source as? _PDSwiftCharacterSet { return s.set }
		return CharacterSet(.objc(source.copy() as! NSCharacterSet))
	}
}

extension CharacterSet: ExpressibleByArrayLiteral {
	public init(arrayLiteral elements: Unicode.Scalar...) { repr = .scalars(Set(elements.map { $0.value })) }
}

extension StringProtocol {
	public func rangeOfCharacter(from set: CharacterSet, options: String.CompareOptions = [], range: Range<Index>? = nil) -> Range<Index>? {
		let span = range ?? startIndex..<endIndex
		var i = span.lowerBound
		var hit: Range<Index>?
		while i < span.upperBound {
			let next = index(after: i)
			if self[i..<next].unicodeScalars.contains(where: { set.contains($0) }) {
				hit = i..<next
				if !options.contains(.backwards) { return hit }
			}
			i = next
		}
		return hit
	}

	public func trimmingCharacters(in set: CharacterSet) -> String {
		var scalars = Array(String(self).unicodeScalars)
		while let l = scalars.last, set.contains(l) { scalars.removeLast() }
		var start = 0
		while start < scalars.count, set.contains(scalars[start]) { start += 1 }
		var out = String.UnicodeScalarView()
		out.append(contentsOf: scalars[start...])
		return String(out)
	}

	public func components(separatedBy set: CharacterSet) -> [String] {
		var out: [String] = []
		var cur = String.UnicodeScalarView()
		for s in String(self).unicodeScalars {
			if set.contains(s) { out.append(String(cur)); cur = String.UnicodeScalarView() } else { cur.append(s) }
		}
		out.append(String(cur))
		return out
	}
}
