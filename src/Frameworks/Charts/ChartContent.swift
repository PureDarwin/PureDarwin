// ChartContent.swift - Charts.framework: chart content, its builder, marks and mark styles
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation
import CoreGraphics
import SwiftUI

@MainActor @preconcurrency public protocol ChartContent {
	associatedtype Body: ChartContent
	@ChartContentBuilder var body: Body { get }
}

// primitive content has no body, the chart reads it through _PDChartPrimitive
extension Never: ChartContent {}

// one mark in data units, with the styles the modifiers set on it
struct _PDMark {
	enum Kind {
		// yStart and yEnd are points from the top of the plot, nil for the plot's edge
		case rule(x: Double, yStart: CGFloat?, yEnd: CGFloat?)
		case rect(x0: Double, x1: Double, y0: Double, y1: Double)
	}
	var kind: Kind
	// draws the mark's shape in a style chosen by foregroundStyle, nil for the default
	var paint: ((_PDMarkShape, _PDMarkPaint) -> AnyView)?
	var stroke: StrokeStyle?
	init(_ kind: Kind) { self.kind = kind; paint = nil; stroke = nil }
}

enum _PDMarkPaint { case fill, stroke(CGFloat) }

// content that adds its marks itself rather than through a body
protocol _PDChartPrimitive {
	func _pdMarks(_ out: inout [_PDMark])
}

func _pdBody<C: ChartContent>(_ c: C) -> Any { c.body }

func _pdCollect(_ c: Any, _ out: inout [_PDMark]) {
	if let p = c as? _PDChartPrimitive { p._pdMarks(&out); return }
	if let cc = c as? any ChartContent { _pdCollect(_pdBody(cc), &out) }
}

extension ChartContent {
	// an identity for the type's conformance, the chart needs nothing more from it
	public static var conformanceToChartContent: UnsafeRawPointer {
		unsafeBitCast(Self.self as Any.Type, to: UnsafeRawPointer.self)
	}

	public func foregroundStyle<S: ShapeStyle>(_ style: S) -> some ChartContent {
		_PDStyledContent(content: self, paint: { shape, how in
			switch how {
			case .fill: return AnyView(shape.fill(style))
			case .stroke(let w): return AnyView(shape.stroke(style, lineWidth: w))
			}
		}, stroke: nil)
	}

	public func lineStyle(_ style: StrokeStyle) -> some ChartContent {
		_PDStyledContent(content: self, paint: nil, stroke: style)
	}
}

// the innermost modifier wins, as on a view
struct _PDStyledContent<C: ChartContent>: ChartContent, _PDChartPrimitive {
	let content: C
	let paint: ((_PDMarkShape, _PDMarkPaint) -> AnyView)?
	let stroke: StrokeStyle?
	var body: Never { fatalError("primitive chart content has no body") }
	func _pdMarks(_ out: inout [_PDMark]) {
		var inner: [_PDMark] = []
		_pdCollect(content, &inner)
		for var m in inner {
			if m.paint == nil, let paint { m.paint = paint }
			if m.stroke == nil, let stroke { m.stroke = stroke }
			out.append(m)
		}
	}
}

// two pieces of content side by side, as the builders pair them
@frozen public struct BuilderPair<C0, C1> {
	@usableFromInline var c0: C0
	@usableFromInline var c1: C1
	@inlinable init(_ c0: C0, _ c1: C1) { self.c0 = c0; self.c1 = c1 }
}

extension BuilderPair: ChartContent, _PDChartPrimitive where C0: ChartContent, C1: ChartContent {
	public var body: Never { fatalError("primitive chart content has no body") }
	func _pdMarks(_ out: inout [_PDMark]) { _pdCollect(c0, &out); _pdCollect(c1, &out) }
}

public struct _PDEmptyChartContent: ChartContent, _PDChartPrimitive {
	public init() {}
	public var body: Never { fatalError("primitive chart content has no body") }
	func _pdMarks(_ out: inout [_PDMark]) {}
}

public struct _PDOptionalChartContent<C: ChartContent>: ChartContent, _PDChartPrimitive {
	let content: C?
	public init(_ content: C?) { self.content = content }
	public var body: Never { fatalError("primitive chart content has no body") }
	func _pdMarks(_ out: inout [_PDMark]) { if let content { _pdCollect(content, &out) } }
}

public struct _PDConditionalChartContent<T: ChartContent, F: ChartContent>: ChartContent, _PDChartPrimitive {
	let first: T?
	let second: F?
	public init(first: T) { self.first = first; second = nil }
	public init(second: F) { first = nil; self.second = second }
	public var body: Never { fatalError("primitive chart content has no body") }
	func _pdMarks(_ out: inout [_PDMark]) {
		if let first { _pdCollect(first, &out) }
		if let second { _pdCollect(second, &out) }
	}
}

@resultBuilder public struct ChartContentBuilder {
	public static func buildExpression<C: ChartContent>(_ content: C) -> C { content }
	public static func buildBlock() -> _PDEmptyChartContent { _PDEmptyChartContent() }
	public static func buildBlock<C: ChartContent>(_ content: C) -> C { content }
	public static func buildPartialBlock<C: ChartContent>(first: C) -> C { first }
	public static func buildPartialBlock<C0: ChartContent, C1: ChartContent>(accumulated: C0, next: C1) -> BuilderPair<C0, C1> {
		BuilderPair(accumulated, next)
	}
	public static func buildIf<C: ChartContent>(_ content: C?) -> _PDOptionalChartContent<C> { _PDOptionalChartContent(content) }
	public static func buildOptional<C: ChartContent>(_ content: C?) -> _PDOptionalChartContent<C> { _PDOptionalChartContent(content) }
	public static func buildEither<T: ChartContent, F: ChartContent>(first: T) -> _PDConditionalChartContent<T, F> { _PDConditionalChartContent(first: first) }
	public static func buildEither<T: ChartContent, F: ChartContent>(second: F) -> _PDConditionalChartContent<T, F> { _PDConditionalChartContent(second: second) }
	public static func buildLimitedAvailability<C: ChartContent>(_ content: C) -> C { content }
}

extension ForEach: ChartContent, _PDChartPrimitive where Content: ChartContent {
	public init(_ data: Data, id: KeyPath<Data.Element, ID>, @ChartContentBuilder content: @escaping (Data.Element) -> Content) {
		self = ForEach.create(data, id: id, content: content)
	}
	public var body: Never { fatalError("primitive chart content has no body") }
	func _pdMarks(_ out: inout [_PDMark]) {
		for e in data { _pdCollect(content(e), &out) }
	}
}

extension ForEach where ID == Data.Element.ID, Content: ChartContent, Data.Element: Identifiable {
	public init(_ data: Data, @ChartContentBuilder content: @escaping (Data.Element) -> Content) {
		self = ForEach.create(data, content: content)
	}
}

// marks

public struct RuleMark: ChartContent, _PDChartPrimitive {
	let x: Double?
	let yStart: CGFloat?
	let yEnd: CGFloat?
	public var body: Never { fatalError("primitive chart content has no body") }

	public init<X: Plottable>(x: PlottableValue<X>, yStart: CGFloat? = nil, yEnd: CGFloat? = nil) {
		self.x = _pdNumber(x.value)
		self.yStart = yStart
		self.yEnd = yEnd
	}

	func _pdMarks(_ out: inout [_PDMark]) {
		guard let x else { return }
		out.append(_PDMark(.rule(x: x, yStart: yStart, yEnd: yEnd)))
	}
}

public struct RectangleMark: ChartContent, _PDChartPrimitive {
	let x0: Double?, x1: Double?, y0: Double?, y1: Double?
	public var body: Never { fatalError("primitive chart content has no body") }

	public init<X: Plottable, Y: Plottable>(xStart: PlottableValue<X>, xEnd: PlottableValue<X>, yStart: PlottableValue<Y>, yEnd: PlottableValue<Y>) {
		x0 = _pdNumber(xStart.value); x1 = _pdNumber(xEnd.value)
		y0 = _pdNumber(yStart.value); y1 = _pdNumber(yEnd.value)
	}

	func _pdMarks(_ out: inout [_PDMark]) {
		guard let x0, let x1, let y0, let y1 else { return }
		out.append(_PDMark(.rect(x0: x0, x1: x1, y0: y0, y1: y1)))
	}
}
