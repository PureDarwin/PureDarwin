// Text.swift - Text and the text layout the layout tree measures and draws
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
@_implementationOnly import _PDSwiftUIShims

struct _TextLayout {
	let pd: PDText
	var limit: Int
	var truncation: Int32
	var spacing: Double
	var minScale: Double
	var width: Double = -1
	var align: Int32 = 0
	var plain = ""

	func measure(_ w: CGFloat) -> (width: CGFloat, height: CGFloat, firstBaseline: CGFloat, lastBaseline: CGFloat) {
		let m = pd.measureWidth(Double(w), limit: limit, truncation: truncation, spacing: spacing, minScale: minScale)
		return (CGFloat(m.width).rounded(.up), CGFloat(m.height), CGFloat(m.firstBaseline), CGFloat(m.lastBaseline))
	}
	func sized(_ w: CGFloat) -> _TextLayout { var l = self; l.width = Double(w); return l }
}

// Foundation has a protocol of the same name, its conformances give the same argument types
public protocol _FormatSpecifiable: Equatable {
	associatedtype _Arg: CVarArg
	var _arg: _Arg { get }
	var _specifier: String { get }
}

extension Int: SwiftUI._FormatSpecifiable { public var _arg: Int64 { Int64(self) }; public var _specifier: String { "%lld" } }
extension Int32: SwiftUI._FormatSpecifiable { public var _arg: Int32 { self }; public var _specifier: String { "%d" } }
extension Int64: SwiftUI._FormatSpecifiable { public var _arg: Int64 { self }; public var _specifier: String { "%lld" } }
extension UInt: SwiftUI._FormatSpecifiable { public var _arg: UInt64 { UInt64(self) }; public var _specifier: String { "%llu" } }
extension Double: SwiftUI._FormatSpecifiable { public var _arg: Double { self }; public var _specifier: String { "%lf" } }
extension Float: SwiftUI._FormatSpecifiable { public var _arg: Double { Double(self) }; public var _specifier: String { "%f" } }
extension CGFloat: SwiftUI._FormatSpecifiable { public var _arg: Double { Double(self) }; public var _specifier: String { "%lf" } }

@frozen public struct LocalizedStringKey: ExpressibleByStringInterpolation, Equatable, Sendable {
	public struct StringInterpolation: StringInterpolationProtocol {
		var result: String = ""
		public init(literalCapacity: Int, interpolationCount: Int) {
			result.reserveCapacity(literalCapacity)
		}
		public mutating func appendLiteral(_ literal: String) {
			result += literal
		}
		public mutating func appendInterpolation(_ string: String) {
			result += string
		}
		public mutating func appendInterpolation(_ text: Text) {
			result += text.runs.map { $0.s }.joined()
		}
		public mutating func appendInterpolation<T: SwiftUI._FormatSpecifiable>(_ value: T, specifier: String = "") {
			result += String(describing: value)
		}
		public mutating func appendInterpolation<T>(_ value: T) {
			result += String(describing: value)
		}
	}
	@usableFromInline struct FormatArgument: Equatable, @unchecked Sendable {}
	@usableFromInline var key: String
	@usableFromInline var hasFormatting: Bool
	@usableFromInline var arguments: [FormatArgument]
	var string: String { key }
	public init(_ value: String) { key = value; hasFormatting = false; arguments = [] }
	public init(stringLiteral value: String) { key = value; hasFormatting = false; arguments = [] }
	public init(stringInterpolation: StringInterpolation) {
		key = stringInterpolation.result
		hasFormatting = false
		arguments = []
	}
}

@usableFromInline final class _AnyTextStorage: @unchecked Sendable {
	var runs: [Text.Run]
	init(_ runs: [Text.Run]) { self.runs = runs }
}

@frozen public struct Text: View, _PDPrimitive {
	public enum TruncationMode: Sendable { case head, tail, middle }

	struct Run {
		var s: String
		var font: Font?
		var weight: Font.Weight?
		var italic = false
		var mono = false
		var color: Color?
		var tracking: CGFloat?
		var kerning: CGFloat?
		var background: Color?
	}

	@frozen @usableFromInline enum Storage {
		case verbatim(String)
		case anyTextStorage(_AnyTextStorage)
	}
	@usableFromInline struct Modifier {}

	@usableFromInline var storage: Storage
	@usableFromInline var modifiers: [Modifier]

	var runs: [Run] {
		get {
			switch storage {
			case .verbatim(let s): return [Run(s: s)]
			case .anyTextStorage(let box): return box.runs
			}
		}
		set {
			storage = .anyTextStorage(_AnyTextStorage(newValue))
		}
	}

	public var body: Never { fatalError() }

	init(runs: [Run]) {
		self.storage = .anyTextStorage(_AnyTextStorage(runs))
		self.modifiers = []
	}

	public init(_ key: LocalizedStringKey) {
		self.storage = .anyTextStorage(_AnyTextStorage(Text.markdown(key.string)))
		self.modifiers = []
	}
	@_disfavoredOverload
	public init<S: StringProtocol>(_ content: S) {
		self.storage = .verbatim(String(content))
		self.modifiers = []
	}
	public init(verbatim content: String) {
		self.storage = .verbatim(content)
		self.modifiers = []
	}

	// the inline markup a localized string literal carries: **bold**, *italic* and `code`
	static func markdown(_ s: String) -> [Run] {
		var out: [Run] = []
		var cur = Run(s: "")
		var bold = false, italic = false, code = false
		func flush() {
			if !cur.s.isEmpty { out.append(cur) }
			cur = Run(s: "")
			cur.weight = bold ? .bold : nil
			cur.italic = italic
			cur.mono = code
		}
		let ch = Array(s)
		var i = 0
		while i < ch.count {
			let c = ch[i]
			if c == "\\", i + 1 < ch.count { cur.s.append(ch[i + 1]); i += 2; continue }
			if c == "*" && i + 1 < ch.count && ch[i + 1] == "*" { flush(); bold.toggle(); cur.weight = bold ? .bold : nil; i += 2; continue }
			if c == "*" { flush(); italic.toggle(); cur.italic = italic; i += 1; continue }
			if c == "`" { flush(); code.toggle(); cur.mono = code; i += 1; continue }
			cur.s.append(c)
			i += 1
		}
		flush()
		return out.isEmpty ? [Run(s: "")] : out
	}

	public static func + (l: Text, r: Text) -> Text { Text(runs: l.runs + r.runs) }

	func mapRuns(_ f: (inout Run) -> Void) -> Text {
		var rs = runs
		for i in rs.indices { f(&rs[i]) }
		return Text(runs: rs)
	}

	public func font(_ font: Font?) -> Text { mapRuns { $0.font = font } }
	public func bold() -> Text { mapRuns { $0.weight = .bold } }
	public func italic() -> Text { mapRuns { $0.italic = true } }
	public func fontWeight(_ w: Font.Weight?) -> Text { mapRuns { $0.weight = w } }
	public func foregroundColor(_ c: Color?) -> Text { mapRuns { $0.color = c } }
	public func foregroundStyle<S: ShapeStyle>(_ s: S) -> Text {
		if let c = s as? Color { return mapRuns { $0.color = c } }
		if let h = s as? HierarchicalShapeStyle { return mapRuns { $0.color = h.level == 0 ? Color.primary : Color.secondary } }
		return self
	}
	public func tracking(_ t: CGFloat) -> Text { mapRuns { $0.tracking = t } }
	public func kerning(_ k: CGFloat) -> Text { mapRuns { $0.kerning = k } }
	public func monospacedDigit() -> Text { self }
	public func underline(_ active: Bool = true) -> Text { self }
	public func strikethrough(_ active: Bool = true) -> Text { self }
	public func monospaced(_ on: Bool = true) -> Text { mapRuns { $0.mono = on } }

	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var cstrings: [UnsafeMutablePointer<CChar>] = []
		var specs: [PDTextRun] = []
		defer { for p in cstrings { free(p) } }
		for r in runs {
			var f = r.font ?? env.font ?? .body
			if let w = r.weight ?? env.fontWeight { f.weight = w }
			if r.mono { f.design = .monospaced }
			let color: _RGBA
			if let c = r.color { color = c.resolve(env.colorScheme) } else { color = (env.foreground ?? _ForegroundStyle(base: nil, level: 0)).rgba(env.colorScheme) }
			let s = strdup(r.s)!
			cstrings.append(s)
			var spec = PDTextRun()
			spec.utf8 = UnsafePointer(s)
			spec.size = Double(f.size)
			spec.weight = f.weight.cssWeight
			spec.design = Int32(f.design == .serif ? 1 : f.design == .rounded ? 2 : f.design == .monospaced ? 3 : 0)
			spec.italic = (f.isItalic || r.italic || env.italic) ? 1 : 0
			spec.tracking = Double(r.tracking ?? env.tracking)
			spec.kerning = Double(r.kerning ?? env.kerning)
			spec.r = color.r; spec.g = color.g; spec.b = color.b; spec.a = color.a
			spec.fontName = nil
			if let n = f.name { spec.fontName = UnsafePointer(strdup(n)) }
			specs.append(spec)
		}
		let pd = specs.withUnsafeBufferPointer { PDText(runs: $0.baseAddress, count: $0.count) }!
		for s in specs { if let n = s.fontName { free(UnsafeMutablePointer(mutating: n)) } }
		let layout = _TextLayout(pd: pd, limit: env.lineLimit ?? 0,
			truncation: env.truncationMode == .head ? 1 : env.truncationMode == .middle ? 2 : 0,
			spacing: Double(env.lineSpacing), minScale: Double(env.minimumScaleFactor), align: Int32(env.multilineTextAlignment.id), plain: runs.map { $0.s }.joined())
		return [_TextNode(layout, alignment: env.multilineTextAlignment.id)]
	}
}
