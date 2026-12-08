// AppKit.swift - the AppKit module re-exports what Swift apps expect to come with it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation
@_exported import CoreGraphics
@_exported import QuartzCore
import DeveloperToolsSupport

extension NSImage.Name: ExpressibleByStringLiteral {
	public init(stringLiteral value: String) { self.init(rawValue: value) }
}

// images and colors of asset catalog resources
extension NSImage {
	public convenience init(resource: ImageResource) {
		if let found = resource._bundle.image(forResource: resource._name) ?? NSImage(named: NSImage.Name(resource._name)),
		   let cg = found.cgImage(forProposedRect: nil, context: nil, hints: nil)?.takeUnretainedValue() {
			self.init(cgImage: cg, size: found.size)
		} else {
			self.init(size: NSSize(width: 16, height: 16))
		}
		_ = self.setName(resource._name)
	}
}

extension NSColor {
	public convenience init(resource: ColorResource) {
		let found = NSColor(named: resource._name, bundle: resource._bundle)?.usingColorSpace(.sRGB)
		self.init(srgbRed: found?.redComponent ?? 0.5, green: found?.greenComponent ?? 0.5,
			blue: found?.blueComponent ?? 0.5, alpha: found?.alphaComponent ?? 1)
	}
}


public protocol _AppKitKitNumericRawRepresentable: RawRepresentable where RawValue: FloatingPoint {}

extension _AppKitKitNumericRawRepresentable {
	public static func +(lhs: Self, rhs: RawValue) -> Self { Self(rawValue: lhs.rawValue + rhs)! }
	public static func +(lhs: RawValue, rhs: Self) -> Self { Self(rawValue: lhs + rhs.rawValue)! }
	public static func -(lhs: Self, rhs: RawValue) -> Self { Self(rawValue: lhs.rawValue - rhs)! }
	public static func -(lhs: Self, rhs: Self) -> RawValue { lhs.rawValue - rhs.rawValue }
	public static func +=(lhs: inout Self, rhs: RawValue) { lhs = lhs + rhs }
	public static func -=(lhs: inout Self, rhs: RawValue) { lhs = lhs - rhs }
}

extension NSLayoutPriority: _AppKitKitNumericRawRepresentable {}
extension NSStackViewVisibilityPriority: _AppKitKitNumericRawRepresentable, Comparable {
	public static func <(lhs: Self, rhs: Self) -> Bool { lhs.rawValue < rhs.rawValue }
}

extension IndexPath {
	public init(item: Int, section: Int) { self.init(indexes: [section, item]) }
	public var item: Int {
		get { self[1] }
		set { self[1] = newValue }
	}
	public var section: Int {
		get { self[0] }
		set { self[0] = newValue }
	}
}
