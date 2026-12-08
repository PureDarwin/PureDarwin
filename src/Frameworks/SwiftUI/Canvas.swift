// Canvas.swift - Canvas and GraphicsContext, immediate drawing into the view's draw list
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public enum ColorRenderingMode: Hashable, Sendable { case nonLinear, linear, extendedLinear }

// the affine maths here, since the CoreGraphics overlay leaves it out
func _affine(_ a: CGFloat, _ b: CGFloat, _ c: CGFloat, _ d: CGFloat, _ tx: CGFloat, _ ty: CGFloat) -> CGAffineTransform {
	var t = CGAffineTransform()
	t.a = a; t.b = b; t.c = c; t.d = d; t.tx = tx; t.ty = ty
	return t
}

// m then t, as CGAffineTransformConcat
func _concat(_ m: CGAffineTransform, _ t: CGAffineTransform) -> CGAffineTransform {
	_affine(m.a * t.a + m.b * t.c, m.a * t.b + m.b * t.d, m.c * t.a + m.d * t.c, m.c * t.b + m.d * t.d,
		m.tx * t.a + m.ty * t.c + t.tx, m.tx * t.b + m.ty * t.d + t.ty)
}

func _apply(_ p: CGPoint, _ t: CGAffineTransform) -> CGPoint { CGPoint(x: t.a * p.x + t.c * p.y + t.tx, y: t.b * p.x + t.d * p.y + t.ty) }

public struct GraphicsContext {
	final class _Box {
		var ops: [_Op] = []
		let scheme: ColorScheme
		let symbols: [AnyHashable: _Node]
		init(_ scheme: ColorScheme, _ symbols: [AnyHashable: _Node]) { self.scheme = scheme; self.symbols = symbols }
	}
	let box: _Box
	public var transform: CGAffineTransform
	public var opacity: Double = 1

	init(_ box: _Box, _ transform: CGAffineTransform) { self.box = box; self.transform = transform }

	public struct GradientOptions: OptionSet, Sendable {
		public let rawValue: UInt32
		public init(rawValue: UInt32) { self.rawValue = rawValue }
		public static let `repeat` = GradientOptions(rawValue: 1)
		public static let mirror = GradientOptions(rawValue: 2)
		public static let linearColor = GradientOptions(rawValue: 4)
	}

	public struct Shading {
		let color: Color?
		let gradient: Gradient?
		public static func color(_ color: Color) -> Shading { Shading(color: color, gradient: nil) }
		public static func linearGradient(_ gradient: Gradient, startPoint: CGPoint, endPoint: CGPoint, options: GradientOptions = GradientOptions()) -> Shading {
			Shading(color: nil, gradient: gradient)
		}
		// gradients have no op of their own yet, so they paint in their middle colour
		func rgba(_ scheme: ColorScheme, _ opacity: Double) -> _RGBA? {
			var c: _RGBA
			if let color { c = color.resolve(scheme) }
			else if let stops = gradient?.stops, !stops.isEmpty { c = stops[stops.count / 2].color.resolve(scheme) }
			else { return nil }
			c.a *= opacity
			return c
		}
	}

	public struct ResolvedSymbol {
		let node: _Node
		public var size: CGSize
	}

	public mutating func translateBy(x: CGFloat, y: CGFloat) { transform = _concat(_affine(1, 0, 0, 1, x, y), transform) }
	public mutating func scaleBy(x: CGFloat, y: CGFloat) { transform = _concat(_affine(x, 0, 0, y, 0, 0), transform) }
	public mutating func rotate(by angle: Angle) { let r = CGFloat(angle.radians); transform = _concat(_affine(cos(r), sin(r), -sin(r), cos(r), 0, 0), transform) }
	public mutating func concatenate(_ matrix: CGAffineTransform) { transform = _concat(matrix, transform) }

	public func fill(_ path: Path, with shading: Shading, style: FillStyle = FillStyle()) {
		guard let c = shading.rgba(box.scheme, opacity) else { return }
		box.ops.append(.fillPath(path.applying(transform).encoded(), c, style.isEOFilled))
	}

	public func stroke(_ path: Path, with shading: Shading, lineWidth: CGFloat = 1) {
		guard let c = shading.rgba(box.scheme, opacity) else { return }
		let scale = sqrt(abs(transform.a * transform.d - transform.b * transform.c))
		box.ops.append(.strokePath(path.applying(transform).encoded(), c, Double(lineWidth * scale)))
	}

	public func resolveSymbol<ID: Hashable>(id: ID) -> ResolvedSymbol? {
		guard let node = box.symbols[AnyHashable(id)] else { return nil }
		return ResolvedSymbol(node: node, size: node.size(_Prop(w: nil, h: nil)))
	}

	// the symbol is laid out at its own size with the anchor on the point
	public func draw(_ symbol: ResolvedSymbol, at point: CGPoint, anchor: UnitPoint = .center) {
		let p0 = CGPoint(x: point.x - symbol.size.width * anchor.x, y: point.y - symbol.size.height * anchor.y)
		let q = _apply(p0, transform)
		let ctx = _Ctx()
		symbol.node.place(q, symbol.size, _Prop(symbol.size), ctx)
		if opacity < 1 { box.ops.append(.save); box.ops.append(.alpha(opacity)) }
		box.ops += ctx.ops
		if opacity < 1 { box.ops.append(.restore) }
	}
}

final class _CanvasNode: _Node {
	let renderer: (inout GraphicsContext, CGSize) -> Void
	let scheme: ColorScheme
	let symbols: [AnyHashable: _Node]
	init(_ renderer: @escaping (inout GraphicsContext, CGSize) -> Void, _ scheme: ColorScheme, _ symbols: [AnyHashable: _Node]) {
		self.renderer = renderer; self.scheme = scheme; self.symbols = symbols
	}
	override func compute(_ p: _Prop) -> CGSize { CGSize(width: p.w ?? 10, height: p.h ?? 10) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let box = GraphicsContext._Box(scheme, symbols)
		var g = GraphicsContext(box, _affine(1, 0, 0, 1, o.x, o.y))
		renderer(&g, s)
		c.ops.append(.save)
		c.ops.append(.clipRect(CGRect(origin: o, size: s)))
		c.ops += box.ops
		c.ops.append(.restore)
	}
}

public struct Canvas<Symbols: View>: View, _PDPrimitive {
	let renderer: (inout GraphicsContext, CGSize) -> Void
	let symbols: Symbols
	public var body: Never { fatalError() }

	public init(opaque: Bool = false, colorMode: ColorRenderingMode = .nonLinear, rendersAsynchronously: Bool = false, renderer: @escaping (inout GraphicsContext, CGSize) -> Void, @ViewBuilder symbols: () -> Symbols) {
		self.renderer = renderer
		self.symbols = symbols()
	}

	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var table: [AnyHashable: _Node] = [:]
		for n in _makeNodes(symbols, env).flatMap({ $0.flat() }) {
			if let t = n as? _TagNode { table[t.tag] = t.child }
		}
		return [_CanvasNode(renderer, env.colorScheme, table)]
	}
}

extension Canvas where Symbols == EmptyView {
	public init(opaque: Bool = false, colorMode: ColorRenderingMode = .nonLinear, rendersAsynchronously: Bool = false, renderer: @escaping (inout GraphicsContext, CGSize) -> Void) {
		self.renderer = renderer
		self.symbols = EmptyView()
	}
}
