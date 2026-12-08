// Style.swift - Color, shape styles and Font
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import AppKit

// a style resolves to a concrete one in an environment, most styles resolve to themselves
public protocol ShapeStyle {
	// requirement order is witness table order: keep Apple's
	associatedtype Resolved: ShapeStyle = Self
	static func _makeView<S: Shape>(view: _GraphValue<_ShapeView<S, Self>>, inputs: _ViewInputs) -> _ViewOutputs
	func _apply(to shape: inout _ShapeStyle_Shape)
	static func _apply(to type: inout _ShapeStyle_ShapeType)
	func resolve(in environment: EnvironmentValues) -> Resolved
}

extension ShapeStyle where Resolved == Self {
	public func resolve(in environment: EnvironmentValues) -> Self { self }
}

// frozen as Apple's: clients pass it in registers, not by address
@frozen public struct Color: ShapeStyle, View, _PDPrimitive, @unchecked Sendable {
	@usableFromInline final class _Provider { let resolve: (ColorScheme) -> _RGBA; init(_ f: @escaping (ColorScheme) -> _RGBA) { resolve = f } }
	@usableFromInline let provider: _Provider
	var resolve: (ColorScheme) -> _RGBA { provider.resolve }
	init(_ f: @escaping (ColorScheme) -> _RGBA) { provider = _Provider(f) }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { [_ColorNode(resolve(env.colorScheme))] }

	public enum RGBColorSpace: Sendable { case sRGB, sRGBLinear, displayP3 }

	public init(_ space: RGBColorSpace = .sRGB, red: Double, green: Double, blue: Double, opacity: Double = 1) {
		self.init { _ in _RGBA(r: red, g: green, b: blue, a: opacity) }
	}
	public init(_ space: RGBColorSpace = .sRGB, white: Double, opacity: Double = 1) {
		self.init { _ in _RGBA(r: white, g: white, b: white, a: opacity) }
	}
	public init(hue: Double, saturation: Double, brightness: Double, opacity: Double = 1) {
		let (r, g, b) = _hsb(hue, saturation, brightness)
		self.init { _ in _RGBA(r: r, g: g, b: b, a: opacity) }
	}
	// a color of an asset catalog, which a bundle here does not have yet: a neutral one that follows the scheme
	public init(_ name: String, bundle: Bundle? = nil) {
		self.init { _neutral($0) }
	}
	public init(_ color: NSColor) { self.init(nsColor: color) }
	// a dynamic colour whose provider finds no catalog colour gets the same neutral one
	public init(nsColor: NSColor) {
		self.init { scheme in
			guard let c = nsColor.usingColorSpace(NSColorSpace.sRGB) else { return _neutral(scheme) }
			return _RGBA(r: Double(c.redComponent), g: Double(c.greenComponent), b: Double(c.blueComponent), a: Double(c.alphaComponent))
		}
	}
	public func opacity(_ o: Double) -> Color { Color { self.resolve($0).scaled(o) } }

	static func rgb(_ r: Double, _ g: Double, _ b: Double) -> Color { Color { _ in _RGBA(r: r / 255, g: g / 255, b: b / 255, a: 1) } }
	public static let clear = Color { _ in _RGBA(r: 0, g: 0, b: 0, a: 0) }
	public static let black = Color { _ in _RGBA(r: 0, g: 0, b: 0, a: 1) }
	public static let white = Color { _ in _RGBA(r: 1, g: 1, b: 1, a: 1) }
	public static let gray = rgb(142, 142, 147)
	public static let red = rgb(255, 59, 48)
	public static let orange = rgb(255, 149, 0)
	public static let yellow = rgb(255, 204, 0)
	public static let green = rgb(40, 205, 65)
	public static let mint = rgb(0, 199, 190)
	public static let teal = rgb(89, 173, 196)
	public static let cyan = rgb(85, 190, 240)
	public static let blue = rgb(0, 122, 255)
	public static let indigo = rgb(88, 86, 214)
	public static let purple = rgb(175, 82, 222)
	public static let pink = rgb(255, 45, 85)
	public static let brown = rgb(162, 132, 94)
	public static let primary = Color { $0 == .dark ? _RGBA(r: 1, g: 1, b: 1, a: 0.85) : _RGBA(r: 0, g: 0, b: 0, a: 0.85) }
	public static let secondary = Color { $0 == .dark ? _RGBA(r: 1, g: 1, b: 1, a: 0.5) : _RGBA(r: 0, g: 0, b: 0, a: 0.5) }
	public static let accentColor = rgb(0, 122, 255)
}

func _neutral(_ scheme: ColorScheme) -> _RGBA {
	scheme == .dark ? _RGBA(r: 0.85, g: 0.85, b: 0.85, a: 1) : _RGBA(r: 0.25, g: 0.25, b: 0.25, a: 1)
}

func _hsb(_ h: Double, _ s: Double, _ v: Double) -> (Double, Double, Double) {
	let i = Int(h * 6) % 6, f = h * 6 - floor(h * 6)
	let p = v * (1 - s), q = v * (1 - f * s), t = v * (1 - (1 - f) * s)
	switch i { case 0: return (v, t, p); case 1: return (q, v, p); case 2: return (p, v, t); case 3: return (p, q, v); case 4: return (t, p, v); default: return (v, p, q) }
}

// .primary, .secondary and the other levels of the foreground style
@frozen
public struct HierarchicalShapeStyle: ShapeStyle {
	@usableFromInline internal let _level: UInt32
	var level: Int { Int(_level) }
	public static let primary = HierarchicalShapeStyle(_level: 0)
	public static let secondary = HierarchicalShapeStyle(_level: 1)
	public static let tertiary = HierarchicalShapeStyle(_level: 2)
	public static let quaternary = HierarchicalShapeStyle(_level: 3)
	public static let quinary = HierarchicalShapeStyle(_level: 4)
}

extension ShapeStyle where Self == HierarchicalShapeStyle {
	public static var primary: HierarchicalShapeStyle { .primary }
	public static var secondary: HierarchicalShapeStyle { .secondary }
	public static var tertiary: HierarchicalShapeStyle { .tertiary }
	public static var quaternary: HierarchicalShapeStyle { .quaternary }
	public static var quinary: HierarchicalShapeStyle { .quinary }
}

extension ShapeStyle where Self == Color {
	public static var red: Color { .red }
	public static var orange: Color { .orange }
	public static var yellow: Color { .yellow }
	public static var green: Color { .green }
	public static var mint: Color { .mint }
	public static var teal: Color { .teal }
	public static var cyan: Color { .cyan }
	public static var blue: Color { .blue }
	public static var indigo: Color { .indigo }
	public static var purple: Color { .purple }
	public static var pink: Color { .pink }
	public static var brown: Color { .brown }
	public static var gray: Color { .gray }
	public static var black: Color { .black }
	public static var white: Color { .white }
	public static var clear: Color { .clear }
}

// what foregroundStyle stores
struct _ForegroundStyle {
	var base: Color?
	var level: Int
	func rgba(_ scheme: ColorScheme) -> _RGBA {
		let c = (base ?? Color.primary).resolve(scheme)
		if base != nil && level == 0 { return c }
		let factors: [Double] = [1, 0.5 / 0.85, 0.25 / 0.85, 0.1 / 0.85]
		return base == nil ? (level == 0 ? c : (Color.secondary.resolve(scheme)).scaled(level == 1 ? 1 : level == 2 ? 0.5 : 0.2)) : c.scaled(factors[min(level, 3)])
	}
}

public struct WindowBackgroundShapeStyle: ShapeStyle, Sendable {
	public init() {}
}
extension ShapeStyle where Self == WindowBackgroundShapeStyle {
	public static var windowBackground: WindowBackgroundShapeStyle { WindowBackgroundShapeStyle() }
}

public struct SeparatorShapeStyle: ShapeStyle, Sendable {
	public init() {}
}
extension ShapeStyle where Self == SeparatorShapeStyle {
	public static var separator: SeparatorShapeStyle { SeparatorShapeStyle() }
}

public struct FillShapeStyle: ShapeStyle, Sendable {
	public init() {}
}
extension ShapeStyle where Self == FillShapeStyle {
	public static var fill: FillShapeStyle { FillShapeStyle() }
}

public struct BackgroundStyle: ShapeStyle, Sendable {
	public init() {}
}
extension ShapeStyle where Self == BackgroundStyle {
	public static var background: BackgroundStyle { BackgroundStyle() }
}

@frozen public struct AnyGradient: ShapeStyle, Sendable {
	@usableFromInline let base: Color
	public init(_ gradient: Gradient) { self.base = gradient.stops.first?.color ?? .clear }
	init(base: Color) { self.base = base }
}

extension Color {
	public var gradient: AnyGradient { AnyGradient(base: self) }
}

public struct _ShadowShapeStyle<Base: ShapeStyle>: ShapeStyle {
	let base: Base
	public init(base: Base) { self.base = base }
}

public struct HierarchicalShapeStyleModifier<Base: ShapeStyle>: ShapeStyle {
	let base: Base
	let level: Int
	public init(base: Base, level: Int = 0) { self.base = base; self.level = level }
}

func _style(_ s: any ShapeStyle, _ env: EnvironmentValues) -> _RGBA {
	if let c = s as? Color { return c.resolve(env.colorScheme) }
	if let h = s as? HierarchicalShapeStyle {
		return _ForegroundStyle(base: env.foreground?.base, level: h.level).rgba(env.colorScheme)
	}
	if s is WindowBackgroundShapeStyle {
		return env.colorScheme == .dark ? _RGBA(r: 0.15, g: 0.15, b: 0.16, a: 1) : _RGBA(r: 0.93, g: 0.93, b: 0.94, a: 1)
	}
	if s is BackgroundStyle {
		return env.colorScheme == .dark ? _RGBA(r: 0.12, g: 0.12, b: 0.13, a: 1) : _RGBA(r: 1, g: 1, b: 1, a: 1)
	}
	if s is SeparatorShapeStyle {
		return env.colorScheme == .dark ? _RGBA(r: 1, g: 1, b: 1, a: 0.14) : _RGBA(r: 0, g: 0, b: 0, a: 0.12)
	}
	if s is FillShapeStyle {
		return env.colorScheme == .dark ? _RGBA(r: 1, g: 1, b: 1, a: 0.10) : _RGBA(r: 0, g: 0, b: 0, a: 0.06)
	}
	if let g = s as? AnyGradient {
		return g.base.resolve(env.colorScheme)
	}
	if s is Material {
		return env.colorScheme == .dark ? _RGBA(r: 0.18, g: 0.18, b: 0.20, a: 0.92) : _RGBA(r: 0.95, g: 0.95, b: 0.96, a: 0.92)
	}
	return _RGBA(r: 0, g: 0, b: 0, a: 0)
}

@frozen public enum TextAlignment: Hashable, CaseIterable, Sendable {
	case leading, center, trailing
	var id: Int {
		switch self {
		case .leading: return 0
		case .center: return 1
		case .trailing: return 2
		}
	}
}

@frozen public struct Font: Hashable, Sendable {
	@frozen public struct Weight: Hashable, Sendable {
		@usableFromInline let value: CGFloat
		public static let ultraLight = Weight(value: -0.8)
		public static let thin = Weight(value: -0.6)
		public static let light = Weight(value: -0.4)
		public static let regular = Weight(value: 0.0)
		public static let medium = Weight(value: 0.23)
		public static let semibold = Weight(value: 0.3)
		public static let bold = Weight(value: 0.4)
		public static let heavy = Weight(value: 0.56)
		public static let black = Weight(value: 0.62)
		var cssWeight: Int32 {
			switch value {
			case ..<(-0.7): return 100
			case ..<(-0.5): return 200
			case ..<(-0.2): return 300
			case ..<0.15: return 400
			case ..<0.26: return 500
			case ..<0.35: return 600
			case ..<0.48: return 700
			case ..<0.59: return 800
			default: return 900
			}
		}
	}

	public enum Design: Hashable, Sendable { case `default`, serif, rounded, monospaced }

	public enum TextStyle: Hashable, CaseIterable, Sendable {
		case largeTitle, title, title2, title3, headline, subheadline, body, callout, footnote, caption, caption2
	}

	// one reference, as Apple's
	struct _Value: Hashable { var size: CGFloat, weight: Weight, design: Design, isItalic: Bool, name: String? }
	@usableFromInline final class _Box: @unchecked Sendable { var v: _Value; init(_ v: _Value) { self.v = v } }
	@usableFromInline var provider: _Box
	var size: CGFloat { get { provider.v.size } set { if !isKnownUniquelyReferenced(&provider) { provider = _Box(provider.v) }; provider.v.size = newValue } }
	var weight: Weight { get { provider.v.weight } set { if !isKnownUniquelyReferenced(&provider) { provider = _Box(provider.v) }; provider.v.weight = newValue } }
	var design: Design { get { provider.v.design } set { if !isKnownUniquelyReferenced(&provider) { provider = _Box(provider.v) }; provider.v.design = newValue } }
	var isItalic: Bool { get { provider.v.isItalic } set { if !isKnownUniquelyReferenced(&provider) { provider = _Box(provider.v) }; provider.v.isItalic = newValue } }
	var name: String? { get { provider.v.name } set { if !isKnownUniquelyReferenced(&provider) { provider = _Box(provider.v) }; provider.v.name = newValue } }
	init(size: CGFloat, weight: Weight, design: Design, isItalic: Bool, name: String?) {
		provider = _Box(_Value(size: size, weight: weight, design: design, isItalic: isItalic, name: name))
	}
	public static func == (a: Font, b: Font) -> Bool { a.provider.v == b.provider.v }
	public func hash(into h: inout Hasher) { h.combine(provider.v) }

	@_silgen_name("$s7SwiftUI4FontVyACSo9CTFontRefacfC")
	public init(_ctFont font: NSFont) {
		let size = font.pointSize
		self.init(size: size > 0 ? size : 13, weight: .regular, design: .default, isItalic: false, name: font.fontName)
	}

	public static func system(size: CGFloat, weight: Weight = .regular, design: Design = .default) -> Font {
		Font(size: size, weight: weight, design: design, isItalic: false, name: nil)
	}
	public static func system(_ style: TextStyle, design: Design? = nil, weight: Weight? = nil) -> Font {
		var f = Font.style(style)
		if let design { f.design = design }
		if let weight { f.weight = weight }
		return f
	}
	public static func custom(_ name: String, size: CGFloat) -> Font { Font(size: size, weight: .regular, design: .default, isItalic: false, name: name) }
	public static func custom(_ name: String, fixedSize: CGFloat) -> Font { custom(name, size: fixedSize) }
	public static func custom(_ name: String, size: CGFloat, relativeTo textStyle: TextStyle) -> Font { custom(name, size: size) }

	static func style(_ s: TextStyle) -> Font {
		switch s {
		case .largeTitle: return .system(size: 26)
		case .title: return .system(size: 22)
		case .title2: return .system(size: 17)
		case .title3: return .system(size: 15)
		case .headline: return .system(size: 13, weight: .bold)
		case .subheadline: return .system(size: 11)
		case .body: return .system(size: 13)
		case .callout: return .system(size: 12)
		case .footnote: return .system(size: 10)
		case .caption: return .system(size: 10)
		case .caption2: return .system(size: 10, weight: .medium)
		}
	}
	public static let largeTitle = Font.style(.largeTitle)
	public static let title = Font.style(.title)
	public static let title2 = Font.style(.title2)
	public static let title3 = Font.style(.title3)
	public static let headline = Font.style(.headline)
	public static let subheadline = Font.style(.subheadline)
	public static let body = Font.style(.body)
	public static let callout = Font.style(.callout)
	public static let footnote = Font.style(.footnote)
	public static let caption = Font.style(.caption)
	public static let caption2 = Font.style(.caption2)

	public func weight(_ w: Weight) -> Font { var f = self; f.weight = w; return f }
	public func bold() -> Font { weight(.bold) }
	public func italic() -> Font { var f = self; f.isItalic = true; return f }
	public func monospaced() -> Font { var f = self; f.design = .monospaced; return f }
	public func monospacedDigit() -> Font { self }
	public func leading(_ l: Leading) -> Font { self }
	public enum Leading: Sendable { case standard, tight, loose }
}
