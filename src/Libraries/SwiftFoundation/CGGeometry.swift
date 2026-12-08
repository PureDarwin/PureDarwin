// CGGeometry.swift - the geometry conveniences for the CoreFoundation CGPoint, CGSize and CGRect, in the module every import reaches
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import CoreFoundation

// CGFloat is Double here, the CoreGraphics module has no say in the Foundation build

extension CGPoint {
	public static let zero = CGPoint(x: 0, y: 0)

	public init(x: Int, y: Int) {
		self.init(x: Double(x), y: Double(y))
	}

}

extension CGSize {
	public static let zero = CGSize(width: 0, height: 0)

	public init(width: Int, height: Int) {
		self.init(width: Double(width), height: Double(height))
	}

}

extension CGRect {
	public static let zero = CGRect(origin: .zero, size: .zero)

	public init(x: Double, y: Double, width: Double, height: Double) {
		self.init(origin: CGPoint(x: x, y: y), size: CGSize(width: width, height: height))
	}


	public init(x: Int, y: Int, width: Int, height: Int) {
		self.init(x: Double(x), y: Double(y), width: Double(width), height: Double(height))
	}

	public var minX: Double { origin.x }
	public var minY: Double { origin.y }
	public var maxX: Double { origin.x + size.width }
	public var maxY: Double { origin.y + size.height }
	public var midX: Double { origin.x + size.width / 2 }
	public var midY: Double { origin.y + size.height / 2 }
	public var width: Double { size.width }
	public var height: Double { size.height }
}

extension CGPoint: Hashable {
	public static func == (a: CGPoint, b: CGPoint) -> Bool { a.x == b.x && a.y == b.y }
	public func hash(into h: inout Hasher) { h.combine(x); h.combine(y) }
}

extension CGSize: Hashable {
	public static func == (a: CGSize, b: CGSize) -> Bool { a.width == b.width && a.height == b.height }
	public func hash(into h: inout Hasher) { h.combine(width); h.combine(height) }
}

extension CGRect: Hashable {
	public static func == (a: CGRect, b: CGRect) -> Bool { a.origin == b.origin && a.size == b.size }
	public func hash(into h: inout Hasher) { h.combine(origin); h.combine(size) }
}
