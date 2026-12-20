// Axis.swift - Charts.framework: axis content, axis marks and their values
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation
import CoreGraphics
import SwiftUI

@MainActor @preconcurrency public protocol AxisContent {}
@MainActor @preconcurrency public protocol AxisMark {}

extension AxisMark {
	// an identity for the type's conformance, the axis needs nothing more from it
	public static var conformanceToAxisMark: UnsafeRawPointer {
		unsafeBitCast(Self.self as Any.Type, to: UnsafeRawPointer.self)
	}
}

// what an axis draws at one value
struct _PDAxisItem {
	var value: Double
	var grid: StrokeStyle?
	var tickLength: CGFloat?
	var tickStroke: StrokeStyle?
	var label: AnyView?
}

// the parts of an axis mark, gathered by walking the mark builder's result
enum _PDAxisElement {
	case grid(StrokeStyle)
	case tick(CGFloat, StrokeStyle)
	case label(AnyView)
}

protocol _PDAxisMarkPrimitive {
	func _pdElements(_ out: inout [_PDAxisElement])
}

func _pdCollectMarks(_ m: Any, _ out: inout [_PDAxisElement]) {
	if let p = m as? _PDAxisMarkPrimitive { p._pdElements(&out) }
}

// one AxisMarks: where its values fall and what it draws at each
struct _PDAxisMarksSpec {
	let values: AxisMarkValues
	let make: (AxisValue) -> [_PDAxisElement]
}

protocol _PDAxisContentPrimitive {
	func _pdAxis(_ out: inout [_PDAxisMarksSpec])
}

func _pdCollectAxis(_ c: Any, _ out: inout [_PDAxisMarksSpec]) {
	if let p = c as? _PDAxisContentPrimitive { p._pdAxis(&out) }
}

// a whole axis, automatic when no chartXAxis set one
struct _PDAxisSpec {
	let parts: [_PDAxisMarksSpec]

	static var automatic: _PDAxisSpec {
		_PDAxisSpec(parts: [_PDAxisMarksSpec(values: .automatic, make: { v in
			let text = _pdFormat(v.number, step: v.step)
			return [.grid(AxisGridLine.defaultStroke), .tick(AxisTick.Length.automatic.points, AxisTick.defaultStroke),
				.label(AnyView(Text(text).font(.caption).foregroundStyle(.secondary).fixedSize()))]
		})])
	}

	@MainActor func items(_ scale: _PDScale) -> [_PDAxisItem] {
		var out: [_PDAxisItem] = []
		for part in parts {
			let values = part.values.values(scale)
			for (i, v) in values.enumerated() {
				var item = _PDAxisItem(value: v)
				for e in part.make(AxisValue(number: v, step: scale.step, index: i, count: values.count)) {
					switch e {
					case .grid(let s): item.grid = s
					case .tick(let l, let s): item.tickLength = l; item.tickStroke = s
					case .label(let view): item.label = view
					}
				}
				out.append(item)
			}
		}
		return out
	}
}

extension BuilderPair: AxisMark, _PDAxisMarkPrimitive where C0: AxisMark, C1: AxisMark {
	func _pdElements(_ out: inout [_PDAxisElement]) { _pdCollectMarks(c0, &out); _pdCollectMarks(c1, &out) }
}

extension BuilderPair: AxisContent, _PDAxisContentPrimitive where C0: AxisContent, C1: AxisContent {
	func _pdAxis(_ out: inout [_PDAxisMarksSpec]) { _pdCollectAxis(c0, &out); _pdCollectAxis(c1, &out) }
}

public struct _PDEmptyAxisContent: AxisContent, AxisMark, _PDAxisMarkPrimitive, _PDAxisContentPrimitive {
	public init() {}
	func _pdElements(_ out: inout [_PDAxisElement]) {}
	func _pdAxis(_ out: inout [_PDAxisMarksSpec]) {}
}

@resultBuilder public struct AxisMarkBuilder {
	public static func buildExpression<C: AxisMark>(_ content: C) -> C { content }
	public static func buildBlock() -> _PDEmptyAxisContent { _PDEmptyAxisContent() }
	public static func buildBlock<C: AxisMark>(_ content: C) -> C { content }
	public static func buildPartialBlock<C: AxisMark>(first: C) -> C { first }
	public static func buildPartialBlock<C0: AxisMark, C1: AxisMark>(accumulated: C0, next: C1) -> BuilderPair<C0, C1> {
		BuilderPair(accumulated, next)
	}
}

@resultBuilder public struct AxisContentBuilder {
	public static func buildExpression<C: AxisContent>(_ content: C) -> C { content }
	public static func buildBlock() -> _PDEmptyAxisContent { _PDEmptyAxisContent() }
	public static func buildBlock<C: AxisContent>(_ content: C) -> C { content }
	public static func buildPartialBlock<C: AxisContent>(first: C) -> C { first }
	public static func buildPartialBlock<C0: AxisContent, C1: AxisContent>(accumulated: C0, next: C1) -> BuilderPair<C0, C1> {
		BuilderPair(accumulated, next)
	}
}

public struct AxisMarkPreset {
	enum Kind { case automatic, extended, aligned, inset }
	let kind: Kind
	public static var automatic: AxisMarkPreset { AxisMarkPreset(kind: .automatic) }
}

public struct AxisMarkPosition {
	enum Kind { case automatic, leading, trailing, top, bottom }
	let kind: Kind
	public static var automatic: AxisMarkPosition { AxisMarkPosition(kind: .automatic) }
}

public struct AxisMarkValues {
	enum Kind { case automatic }
	let kind: Kind
	public static var automatic: AxisMarkValues { AxisMarkValues(kind: .automatic) }

	// automatic values are the scale's own ticks
	func values(_ scale: _PDScale) -> [Double] { scale.ticks }
}

public struct AxisValueLabelOrientation {
	enum Kind { case automatic, horizontal, vertical }
	let kind: Kind
	public static var automatic: AxisValueLabelOrientation { AxisValueLabelOrientation(kind: .automatic) }
}

public struct AxisValueLabelCollisionResolution {
	enum Kind { case automatic, greedy, truncate, disabled }
	let kind: Kind
	public static var automatic: AxisValueLabelCollisionResolution { AxisValueLabelCollisionResolution(kind: .automatic) }
}

public struct AxisValue {
	let number: Double
	let step: Double
	public let index: Int
	public let count: Int

	public func `as`<P: Plottable>(_ type: P.Type) -> P? { _pdValue(number, as: P.self) }
}

public struct AxisMarks<Content: AxisMark>: AxisContent, _PDAxisContentPrimitive {
	let values: AxisMarkValues
	let content: (AxisValue) -> Content

	public init(preset: AxisMarkPreset = .automatic, position: AxisMarkPosition = .automatic, values: AxisMarkValues = .automatic, @AxisMarkBuilder content: @escaping (AxisValue) -> Content) {
		self.values = values
		self.content = content
	}

	func _pdAxis(_ out: inout [_PDAxisMarksSpec]) {
		let content = self.content
		out.append(_PDAxisMarksSpec(values: values, make: { v in
			var e: [_PDAxisElement] = []
			_pdCollectMarks(content(v), &e)
			return e
		}))
	}
}

public struct AxisGridLine: AxisMark, _PDAxisMarkPrimitive {
	static let defaultStroke = StrokeStyle(lineWidth: 0.5)
	let stroke: StrokeStyle
	public init(centered: Bool? = nil, stroke: StrokeStyle? = nil) { self.stroke = stroke ?? Self.defaultStroke }
	func _pdElements(_ out: inout [_PDAxisElement]) { out.append(.grid(stroke)) }
}

public struct AxisTick: AxisMark, _PDAxisMarkPrimitive {
	public struct Length {
		let points: CGFloat
		public static var automatic: Length { Length(points: 4) }
	}
	static let defaultStroke = StrokeStyle(lineWidth: 0.5)
	let length: Length
	let stroke: StrokeStyle
	public init(centered: Bool? = nil, length: Length = .automatic, stroke: StrokeStyle? = nil) {
		self.length = length
		self.stroke = stroke ?? Self.defaultStroke
	}
	func _pdElements(_ out: inout [_PDAxisElement]) { out.append(.tick(length.points, stroke)) }
}

public struct AxisValueLabel<Content: View>: AxisMark, _PDAxisMarkPrimitive {
	let content: Content
	public init(centered: Bool? = nil, anchor: UnitPoint? = nil, multiLabelAlignment: Alignment? = nil, collisionResolution: AxisValueLabelCollisionResolution = .automatic, offsetsMarks: Bool? = nil, orientation: AxisValueLabelOrientation = .automatic, horizontalSpacing: CGFloat? = nil, verticalSpacing: CGFloat? = nil, @ViewBuilder content: () -> Content) {
		self.content = content()
	}
	func _pdElements(_ out: inout [_PDAxisElement]) {
		out.append(.label(AnyView(content.font(.caption).foregroundStyle(.secondary).fixedSize())))
	}
}
