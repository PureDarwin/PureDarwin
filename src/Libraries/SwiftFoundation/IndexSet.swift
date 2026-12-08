// IndexSet.swift - a set of non-negative integers kept as sorted, disjoint ranges, bridged to NSIndexSet
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
@_exported import FoundationEssentials

public struct IndexSet: Hashable, Sendable, ExpressibleByArrayLiteral, BidirectionalCollection, SetAlgebra {
	// sorted, disjoint and not touching
	var ranges: [Range<Int>] = []

	public typealias Element = Int
	public typealias ArrayLiteralElement = Int

	// a position: the value, the range holding it and where that range sits
	public struct Index: Comparable, CustomStringConvertible, Sendable {
		let value: Int
		let extent: Range<Int>
		let rangeIndex: Int
		let rangeCount: Int

		public static func == (a: Index, b: Index) -> Bool { a.value == b.value && a.rangeIndex == b.rangeIndex }
		public static func < (a: Index, b: Index) -> Bool { a.rangeIndex < b.rangeIndex || (a.rangeIndex == b.rangeIndex && a.value < b.value) }
		public var description: String { "index \(value) in a range of \(extent) [range #\(rangeIndex + 1)/\(rangeCount)]" }
	}

	public init() {}
	public init(integer: Int) { ranges = [integer..<integer + 1] }
	public init(integersIn range: Range<Int>) { if !range.isEmpty { ranges = [range] } }
	public init(integersIn range: ClosedRange<Int>) { ranges = [range.lowerBound..<range.upperBound + 1] }
	public init(arrayLiteral elements: Int...) { for e in elements { insert(e) } }
	public init<S: Sequence>(_ s: S) where S.Element == Int { for e in s { insert(e) } }

	public var startIndex: Index {
		guard let r = ranges.first else { return endIndex }
		return Index(value: r.lowerBound, extent: r, rangeIndex: 0, rangeCount: ranges.count)
	}

	public var endIndex: Index {
		let last = ranges.last ?? 0..<0
		return Index(value: last.upperBound, extent: last, rangeIndex: ranges.count, rangeCount: ranges.count)
	}

	public subscript(i: Index) -> Int { i.value }

	public func index(after i: Index) -> Index {
		if i.value + 1 < i.extent.upperBound {
			return Index(value: i.value + 1, extent: i.extent, rangeIndex: i.rangeIndex, rangeCount: ranges.count)
		}
		let n = i.rangeIndex + 1
		if n < ranges.count { return Index(value: ranges[n].lowerBound, extent: ranges[n], rangeIndex: n, rangeCount: ranges.count) }
		return endIndex
	}

	public func index(before i: Index) -> Index {
		if i.rangeIndex < ranges.count && i.value > i.extent.lowerBound {
			return Index(value: i.value - 1, extent: i.extent, rangeIndex: i.rangeIndex, rangeCount: ranges.count)
		}
		let p = i.rangeIndex - 1
		return Index(value: ranges[p].upperBound - 1, extent: ranges[p], rangeIndex: p, rangeCount: ranges.count)
	}

	public func makeIterator() -> IndexingIterator<IndexSet> { IndexingIterator(_elements: self) }

	public var count: Int { ranges.reduce(0) { $0 + $1.count } }
	public var isEmpty: Bool { ranges.isEmpty }
	public var first: Int? { ranges.first?.lowerBound }
	public var last: Int? { ranges.last.map { $0.upperBound - 1 } }
	public var rangeView: [Range<Int>] { ranges }

	public func contains(_ integer: Int) -> Bool { ranges.contains { $0.contains(integer) } }
	public func contains(integersIn range: Range<Int>) -> Bool { range.isEmpty || ranges.contains { $0.lowerBound <= range.lowerBound && range.upperBound <= $0.upperBound } }

	public func integerGreaterThan(_ integer: Int) -> Int? { first { $0 > integer } }
	public func integerLessThan(_ integer: Int) -> Int? { reversed().first { $0 < integer } }
	public func integerGreaterThanOrEqualTo(_ integer: Int) -> Int? { first { $0 >= integer } }
	public func integerLessThanOrEqualTo(_ integer: Int) -> Int? { reversed().first { $0 <= integer } }

	public mutating func insert(integersIn range: Range<Int>) {
		guard !range.isEmpty else { return }
		var lo = range.lowerBound, hi = range.upperBound
		var out: [Range<Int>] = []
		var placed = false
		for r in ranges {
			if r.upperBound < lo { out.append(r) } else if r.lowerBound > hi {
				if !placed { out.append(lo..<hi); placed = true }
				out.append(r)
			} else {
				lo = Swift.min(lo, r.lowerBound)
				hi = Swift.max(hi, r.upperBound)
			}
		}
		if !placed { out.append(lo..<hi) }
		ranges = out
	}

	public mutating func insert(integersIn range: ClosedRange<Int>) { insert(integersIn: range.lowerBound..<range.upperBound + 1) }

	@discardableResult
	public mutating func insert(_ integer: Int) -> (inserted: Bool, memberAfterInsert: Int) {
		if contains(integer) { return (false, integer) }
		insert(integersIn: integer..<integer + 1)
		return (true, integer)
	}

	@discardableResult
	public mutating func update(with integer: Int) -> Int? {
		let had = contains(integer)
		insert(integer)
		return had ? integer : nil
	}

	public mutating func remove(integersIn range: Range<Int>) {
		var out: [Range<Int>] = []
		for r in ranges {
			if r.upperBound <= range.lowerBound || r.lowerBound >= range.upperBound { out.append(r); continue }
			if r.lowerBound < range.lowerBound { out.append(r.lowerBound..<range.lowerBound) }
			if r.upperBound > range.upperBound { out.append(range.upperBound..<r.upperBound) }
		}
		ranges = out
	}

	public mutating func remove(integersIn range: ClosedRange<Int>) { remove(integersIn: range.lowerBound..<range.upperBound + 1) }

	@discardableResult
	public mutating func remove(_ integer: Int) -> Int? {
		guard contains(integer) else { return nil }
		remove(integersIn: integer..<integer + 1)
		return integer
	}

	public mutating func removeAll() { ranges = [] }

	public func union(_ other: IndexSet) -> IndexSet { var s = self; s.formUnion(other); return s }
	public func intersection(_ other: IndexSet) -> IndexSet { var s = self; s.formIntersection(other); return s }
	public func subtracting(_ other: IndexSet) -> IndexSet { var s = self; s.subtract(other); return s }
	public func symmetricDifference(_ other: IndexSet) -> IndexSet { union(other).subtracting(intersection(other)) }

	public mutating func formUnion(_ other: IndexSet) { for r in other.ranges { insert(integersIn: r) } }
	public mutating func formIntersection(_ other: IndexSet) { self = IndexSet(filter { other.contains($0) }) }
	public mutating func subtract(_ other: IndexSet) { for r in other.ranges { remove(integersIn: r) } }
	public mutating func formSymmetricDifference(_ other: IndexSet) { self = symmetricDifference(other) }

	public mutating func shift(startingAt integer: Int, by delta: Int) {
		var out = IndexSet()
		for r in ranges {
			if r.upperBound <= integer { out.insert(integersIn: r); continue }
			if r.lowerBound < integer { out.insert(integersIn: r.lowerBound..<integer) }
			let lo = Swift.max(r.lowerBound, integer) + delta, hi = r.upperBound + delta
			if hi > Swift.max(lo, 0) { out.insert(integersIn: Swift.max(lo, 0)..<hi) }
		}
		self = out
	}

	public func hash(into h: inout Hasher) { h.combine(ranges.count); for r in ranges { h.combine(r.lowerBound); h.combine(r.upperBound) } }
	public static func == (a: IndexSet, b: IndexSet) -> Bool { a.ranges == b.ranges }
}

extension IndexSet: _ObjectiveCBridgeable {
	public func _bridgeToObjectiveC() -> NSIndexSet {
		let m = NSMutableIndexSet()
		for r in ranges { m.addIndexesInRange(NSRange(location: r.lowerBound, length: r.count)) }
		return m
	}
	public static func _forceBridgeFromObjectiveC(_ x: NSIndexSet, result: inout IndexSet?) { result = _unconditionallyBridgeFromObjectiveC(x) }
	public static func _conditionallyBridgeFromObjectiveC(_ x: NSIndexSet, result: inout IndexSet?) -> Bool {
		result = _unconditionallyBridgeFromObjectiveC(x)
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: NSIndexSet?) -> IndexSet {
		var s = IndexSet()
		guard let source = source else { return s }
		var i = source.firstIndex
		while i != NSNotFound {
			s.insert(i)
			i = source.indexGreaterThanIndex(i)
		}
		return s
	}
}
