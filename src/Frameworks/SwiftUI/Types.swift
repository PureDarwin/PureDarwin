// Types.swift - geometry and alignment value types of the SwiftUI API
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

@frozen public enum Axis: Int8, CaseIterable, Sendable {
	case horizontal, vertical

	@frozen public struct Set: OptionSet, Sendable {
		public let rawValue: Int8
		public init(rawValue: Int8) { self.rawValue = rawValue }
		public static let horizontal = Set(rawValue: 1)
		public static let vertical = Set(rawValue: 2)
	}
}

@frozen public enum Edge: Int8, CaseIterable, Sendable {
	case top, leading, bottom, trailing

	@frozen public struct Set: OptionSet, Sendable {
		public let rawValue: Int8
		public init(rawValue: Int8) { self.rawValue = rawValue }
		public static let top = Set(rawValue: 1)
		public static let leading = Set(rawValue: 2)
		public static let bottom = Set(rawValue: 4)
		public static let trailing = Set(rawValue: 8)
		public init(_ e: Edge) { rawValue = Int8(1) << e.rawValue }
		public static let all: Set = [.top, .leading, .bottom, .trailing]
		public static let horizontal: Set = [.leading, .trailing]
		public static let vertical: Set = [.top, .bottom]
	}
}

@frozen public struct EdgeInsets: Equatable, Sendable {
	public var top: CGFloat
	public var leading: CGFloat
	public var bottom: CGFloat
	public var trailing: CGFloat
	public init(top: CGFloat, leading: CGFloat, bottom: CGFloat, trailing: CGFloat) {
		self.top = top; self.leading = leading; self.bottom = bottom; self.trailing = trailing
	}
	public init() { self.init(top: 0, leading: 0, bottom: 0, trailing: 0) }
	public init(_all length: CGFloat) { self.init(top: length, leading: length, bottom: length, trailing: length) }
}

@frozen public struct HorizontalAlignment: Equatable, Sendable {
	let id: Int
	public static let leading = HorizontalAlignment(id: 0)
	public static let center = HorizontalAlignment(id: 1)
	public static let trailing = HorizontalAlignment(id: 2)
}

@frozen public struct VerticalAlignment: Equatable, Sendable {
	let id: Int
	public static let top = VerticalAlignment(id: 0)
	public static let center = VerticalAlignment(id: 1)
	public static let bottom = VerticalAlignment(id: 2)
	public static let firstTextBaseline = VerticalAlignment(id: 3)
	public static let lastTextBaseline = VerticalAlignment(id: 4)
}

@frozen public struct Alignment: Equatable, Sendable {
	public var horizontal: HorizontalAlignment
	public var vertical: VerticalAlignment
	public init(horizontal: HorizontalAlignment, vertical: VerticalAlignment) {
		self.horizontal = horizontal; self.vertical = vertical
	}
	public static let center = Alignment(horizontal: .center, vertical: .center)
	public static let leading = Alignment(horizontal: .leading, vertical: .center)
	public static let trailing = Alignment(horizontal: .trailing, vertical: .center)
	public static let top = Alignment(horizontal: .center, vertical: .top)
	public static let bottom = Alignment(horizontal: .center, vertical: .bottom)
	public static let topLeading = Alignment(horizontal: .leading, vertical: .top)
	public static let topTrailing = Alignment(horizontal: .trailing, vertical: .top)
	public static let bottomLeading = Alignment(horizontal: .leading, vertical: .bottom)
	public static let bottomTrailing = Alignment(horizontal: .trailing, vertical: .bottom)
	public static let centerFirstTextBaseline = Alignment(horizontal: .center, vertical: .firstTextBaseline)
	public static let centerLastTextBaseline = Alignment(horizontal: .center, vertical: .lastTextBaseline)
	public static let leadingFirstTextBaseline = Alignment(horizontal: .leading, vertical: .firstTextBaseline)
	public static let leadingLastTextBaseline = Alignment(horizontal: .leading, vertical: .lastTextBaseline)
	public static let trailingFirstTextBaseline = Alignment(horizontal: .trailing, vertical: .firstTextBaseline)
	public static let trailingLastTextBaseline = Alignment(horizontal: .trailing, vertical: .lastTextBaseline)
}

@frozen public struct UnitPoint: Hashable, Sendable {
	public var x: CGFloat
	public var y: CGFloat
	public init() { x = 0; y = 0 }
	public init(x: CGFloat, y: CGFloat) { self.x = x; self.y = y }
	public static let zero = UnitPoint(x: 0, y: 0)
	public static let center = UnitPoint(x: 0.5, y: 0.5)
	public static let leading = UnitPoint(x: 0, y: 0.5)
	public static let trailing = UnitPoint(x: 1, y: 0.5)
	public static let top = UnitPoint(x: 0.5, y: 0)
	public static let bottom = UnitPoint(x: 0.5, y: 1)
	public static let topLeading = UnitPoint(x: 0, y: 0)
	public static let topTrailing = UnitPoint(x: 1, y: 0)
	public static let bottomLeading = UnitPoint(x: 0, y: 1)
	public static let bottomTrailing = UnitPoint(x: 1, y: 1)
}

public struct ProposedViewSize: Equatable, Sendable {
	public var width: CGFloat?
	public var height: CGFloat?
	public init(width: CGFloat?, height: CGFloat?) { self.width = width; self.height = height }
	public init(_ size: CGSize) { width = size.width; height = size.height }
	public static let zero = ProposedViewSize(width: 0, height: 0)
	public static let unspecified = ProposedViewSize(width: nil, height: nil)
	public static let infinity = ProposedViewSize(width: .infinity, height: .infinity)
	public func replacingUnspecifiedDimensions(by size: CGSize = CGSize(width: 10, height: 10)) -> CGSize {
		CGSize(width: width ?? size.width, height: height ?? size.height)
	}
}

// The Mac enum has a second payload case, which gives it a separate tag byte (41 bytes)
public enum CoordinateSpace: Hashable {
	case global
	case local
	case named(AnyHashable)
	case _reserved(Int)
}

public protocol CoordinateSpaceProtocol {
	var coordinateSpace: CoordinateSpace { get }
}

public struct GlobalCoordinateSpace: CoordinateSpaceProtocol {
	public init() {}
	public var coordinateSpace: CoordinateSpace { .global }
}

public struct LocalCoordinateSpace: CoordinateSpaceProtocol {
	public init() {}
	public var coordinateSpace: CoordinateSpace { .local }
}

public struct NamedCoordinateSpace: CoordinateSpaceProtocol, Hashable {
	public let coordinateSpace: CoordinateSpace
	init(name: AnyHashable) { coordinateSpace = .named(name) }
	var name: AnyHashable {
		if case .named(let n) = coordinateSpace { return n }
		return AnyHashable(0)
	}
}

extension CoordinateSpaceProtocol where Self == GlobalCoordinateSpace {
	public static var global: GlobalCoordinateSpace { GlobalCoordinateSpace() }
}

extension CoordinateSpaceProtocol where Self == LocalCoordinateSpace {
	public static var local: LocalCoordinateSpace { LocalCoordinateSpace() }
}

extension CoordinateSpaceProtocol where Self == NamedCoordinateSpace {
	public static func named(_ name: some Hashable) -> NamedCoordinateSpace { NamedCoordinateSpace(name: AnyHashable(name)) }
}

extension CoordinateSpace: CoordinateSpaceProtocol {
	public var coordinateSpace: CoordinateSpace { self }
}

@frozen public struct SafeAreaRegions: OptionSet, Sendable {
	public let rawValue: UInt
	public init(rawValue: UInt) { self.rawValue = rawValue }
	public static let container = SafeAreaRegions(rawValue: 1 << 0)
	public static let keyboard = SafeAreaRegions(rawValue: 1 << 1)
	public static let all: SafeAreaRegions = [.container, .keyboard]
}
