// ColorResolved.swift - Color.Resolved, its conversions to AppKit and CoreGraphics, and the color environment values
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import AppKit

extension Color {
	// a color in sRGB components, what a Color is in one environment
	// frozen as Apple's: clients pass and return it in registers
	@frozen public struct Resolved: Hashable, ShapeStyle, Sendable {
		public var red: Float
		public var green: Float
		public var blue: Float
		public var opacity: Float
		public init(colorSpace: RGBColorSpace = .sRGB, red: Float, green: Float, blue: Float, opacity: Float = 1) {
			self.red = red; self.green = green; self.blue = blue; self.opacity = opacity
		}
	}

	public func resolve(in environment: EnvironmentValues) -> Resolved {
		let c = resolve(environment.colorScheme)
		return Resolved(red: Float(c.r), green: Float(c.g), blue: Float(c.b), opacity: Float(c.a))
	}

	public init(_ resolved: Resolved) {
		self.init { _ in _RGBA(r: Double(resolved.red), g: Double(resolved.green), b: Double(resolved.blue), a: Double(resolved.opacity)) }
	}

	public init(_ cgColor: CGColor) {
		self.init(nsColor: NSColor(cgColor: cgColor) ?? .black)
	}

	public init<T: ShapeStyle & Hashable>(_ provider: T) where T.Resolved == Color.Resolved {
		self.init { scheme in
			var env = EnvironmentValues()
			env.colorScheme = scheme
			let r = provider.resolve(in: env)
			return _RGBA(r: Double(r.red), g: Double(r.green), b: Double(r.blue), a: Double(r.opacity))
		}
	}
}

extension NSColor {
	// the color as it looks in the light scheme
	public convenience init(_ color: Color) {
		let c = color.resolve(.light)
		self.init(srgbRed: CGFloat(c.r), green: CGFloat(c.g), blue: CGFloat(c.b), alpha: CGFloat(c.a))
	}
}

private struct _AccentColorKey: EnvironmentKey { static var defaultValue: Color? { nil } }
private struct _ForegroundColorKey: EnvironmentKey { static var defaultValue: Color? { nil } }
private struct _TintColorKey: EnvironmentKey { static var defaultValue: Color? { nil } }

extension EnvironmentValues {
	public var accentColor: Color? {
		get { self[_AccentColorKey.self] }
		set { self[_AccentColorKey.self] = newValue }
	}
	public var foregroundColor: Color? {
		get { self[_ForegroundColorKey.self] }
		set { self[_ForegroundColorKey.self] = newValue }
	}
	public var tintColor: Color? {
		get { self[_TintColorKey.self] }
		set { self[_TintColorKey.self] = newValue }
	}
}
