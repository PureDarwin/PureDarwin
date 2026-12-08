// Shapes.swift - Path, Shape and the stock shapes, Spacer, Divider, GeometryReader, Image and the stack views
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public struct Angle: Hashable, Comparable, Sendable {
	public var radians: Double
	public var degrees: Double { get { radians * 180 / .pi } set { radians = newValue * .pi / 180 } }
	public init() { radians = 0 }
	public init(radians: Double) { self.radians = radians }
	public init(degrees: Double) { radians = degrees * .pi / 180 }
	public static func radians(_ r: Double) -> Angle { Angle(radians: r) }
	public static func degrees(_ d: Double) -> Angle { Angle(degrees: d) }
	public static let zero = Angle()
	public static func < (a: Angle, b: Angle) -> Bool { a.radians < b.radians }
}

public struct Path: Sendable {
	enum Element: Sendable {
		case move(CGPoint), line(CGPoint), quad(CGPoint, CGPoint), curve(CGPoint, CGPoint, CGPoint), close
	}
	var elements: [Element] = []
	var current: CGPoint = .zero

	public init() {}
	public init(_ rect: CGRect) { addRect(rect) }
	public init(roundedRect rect: CGRect, cornerRadius: CGFloat) { addRoundedRect(in: rect, cornerRadius: cornerRadius) }
	public init(ellipseIn rect: CGRect) { addEllipse(in: rect) }
	public init(_ callback: (inout Path) -> Void) { callback(&self) }
	public init(_ path: CGPath) {
		final class Out { var p = Path() }
		let out = Out()
		CGPathApply(path, Unmanaged.passUnretained(out).toOpaque()) { info, e in
			let element: UnsafePointer<CGPathElement>? = e
			guard let info, let e = element else { return }
			let out = Unmanaged<Out>.fromOpaque(info).takeUnretainedValue()
			let points: UnsafeMutablePointer<CGPoint>? = e.pointee.points
			guard let pts = points else { return }
			// move, line, quad curve, cubic curve, close
			switch e.pointee.type.rawValue {
			case 0: out.p.move(to: pts[0])
			case 1: out.p.addLine(to: pts[0])
			case 2: out.p.addQuadCurve(to: pts[1], control: pts[0])
			case 3: out.p.addCurve(to: pts[2], control1: pts[0], control2: pts[1])
			case 4: out.p.closeSubpath()
			default: break
			}
		}
		self = out.p
	}

	public var isEmpty: Bool { elements.isEmpty }
	public var currentPoint: CGPoint? { elements.isEmpty ? nil : current }
	public var boundingRect: CGRect {
		var pts: [CGPoint] = []
		for e in elements {
			switch e {
			case .move(let p), .line(let p): pts.append(p)
			case .quad(let a, let b): pts += [a, b]
			case .curve(let a, let b, let c): pts += [a, b, c]
			case .close: break
			}
		}
		guard let f = pts.first else { return .zero }
		var minX = f.x, maxX = f.x, minY = f.y, maxY = f.y
		for p in pts { minX = min(minX, p.x); maxX = max(maxX, p.x); minY = min(minY, p.y); maxY = max(maxY, p.y) }
		return CGRect(x: minX, y: minY, width: maxX - minX, height: maxY - minY)
	}

	public mutating func move(to p: CGPoint) { elements.append(.move(p)); current = p }
	public mutating func addLine(to p: CGPoint) { elements.append(.line(p)); current = p }
	public mutating func addQuadCurve(to p: CGPoint, control: CGPoint) { elements.append(.quad(control, p)); current = p }
	public mutating func addCurve(to p: CGPoint, control1: CGPoint, control2: CGPoint) { elements.append(.curve(control1, control2, p)); current = p }
	public mutating func closeSubpath() { elements.append(.close) }
	public mutating func addLines(_ pts: [CGPoint]) {
		guard let f = pts.first else { return }
		move(to: f)
		for p in pts.dropFirst() { addLine(to: p) }
	}
	public mutating func addRect(_ r: CGRect) {
		move(to: CGPoint(x: r.minX, y: r.minY))
		addLine(to: CGPoint(x: r.maxX, y: r.minY))
		addLine(to: CGPoint(x: r.maxX, y: r.maxY))
		addLine(to: CGPoint(x: r.minX, y: r.maxY))
		closeSubpath()
	}
	public mutating func addRoundedRect(in r: CGRect, cornerSize: CGSize, style: RoundedCornerStyle = .circular) {
		let rx = min(cornerSize.width, r.width / 2), ry = min(cornerSize.height, r.height / 2)
		let k: CGFloat = 0.5522847498
		move(to: CGPoint(x: r.minX + rx, y: r.minY))
		addLine(to: CGPoint(x: r.maxX - rx, y: r.minY))
		addCurve(to: CGPoint(x: r.maxX, y: r.minY + ry), control1: CGPoint(x: r.maxX - rx + rx * k, y: r.minY), control2: CGPoint(x: r.maxX, y: r.minY + ry - ry * k))
		addLine(to: CGPoint(x: r.maxX, y: r.maxY - ry))
		addCurve(to: CGPoint(x: r.maxX - rx, y: r.maxY), control1: CGPoint(x: r.maxX, y: r.maxY - ry + ry * k), control2: CGPoint(x: r.maxX - rx + rx * k, y: r.maxY))
		addLine(to: CGPoint(x: r.minX + rx, y: r.maxY))
		addCurve(to: CGPoint(x: r.minX, y: r.maxY - ry), control1: CGPoint(x: r.minX + rx - rx * k, y: r.maxY), control2: CGPoint(x: r.minX, y: r.maxY - ry + ry * k))
		addLine(to: CGPoint(x: r.minX, y: r.minY + ry))
		addCurve(to: CGPoint(x: r.minX + rx, y: r.minY), control1: CGPoint(x: r.minX, y: r.minY + ry - ry * k), control2: CGPoint(x: r.minX + rx - rx * k, y: r.minY))
		closeSubpath()
	}
	public mutating func addRoundedRect(in r: CGRect, cornerRadius: CGFloat, style: RoundedCornerStyle = .circular) {
		addRoundedRect(in: r, cornerSize: CGSize(width: cornerRadius, height: cornerRadius), style: style)
	}
	public mutating func addEllipse(in r: CGRect) {
		let k: CGFloat = 0.5522847498
		let cx = r.midX, cy = r.midY, rx = r.width / 2, ry = r.height / 2
		move(to: CGPoint(x: cx + rx, y: cy))
		addCurve(to: CGPoint(x: cx, y: cy + ry), control1: CGPoint(x: cx + rx, y: cy + ry * k), control2: CGPoint(x: cx + rx * k, y: cy + ry))
		addCurve(to: CGPoint(x: cx - rx, y: cy), control1: CGPoint(x: cx - rx * k, y: cy + ry), control2: CGPoint(x: cx - rx, y: cy + ry * k))
		addCurve(to: CGPoint(x: cx, y: cy - ry), control1: CGPoint(x: cx - rx, y: cy - ry * k), control2: CGPoint(x: cx - rx * k, y: cy - ry))
		addCurve(to: CGPoint(x: cx + rx, y: cy), control1: CGPoint(x: cx + rx * k, y: cy - ry), control2: CGPoint(x: cx + rx, y: cy - ry * k))
		closeSubpath()
	}
	public mutating func addArc(center: CGPoint, radius: CGFloat, startAngle: Angle, endAngle: Angle, clockwise: Bool, transform: CGAffineTransform) {
		var p = Path()
		p.addArc(center: center, radius: radius, startAngle: startAngle, endAngle: endAngle, clockwise: clockwise)
		if elements.isEmpty { elements = p.applying(transform).elements } else {
			var q = p.applying(transform).elements
			if case .move(let m)? = q.first { q[0] = .line(m) }
			elements += q
		}
	}
	public mutating func addPath(_ p: Path, transform: CGAffineTransform) { addPath(p.applying(transform)) }
	public mutating func addArc(center: CGPoint, radius: CGFloat, startAngle: Angle, endAngle: Angle, clockwise: Bool) {
		var a0 = startAngle.radians, a1 = endAngle.radians
		// the y axis points down, so clockwise on screen is the increasing angle
		if clockwise { while a1 < a0 { a1 += 2 * .pi } } else { while a1 > a0 { a1 -= 2 * .pi } }
		let n = max(1, Int((abs(a1 - a0) / (.pi / 2)).rounded(.up)))
		let step = (a1 - a0) / Double(n)
		let start = CGPoint(x: center.x + radius * CGFloat(cos(a0)), y: center.y + radius * CGFloat(sin(a0)))
		if elements.isEmpty { move(to: start) } else { addLine(to: start) }
		for _ in 0..<n {
			let a = a0, b = a0 + step
			let k = 4.0 / 3.0 * tan((b - a) / 4)
			let p0 = CGPoint(x: center.x + radius * CGFloat(cos(a)), y: center.y + radius * CGFloat(sin(a)))
			let p3 = CGPoint(x: center.x + radius * CGFloat(cos(b)), y: center.y + radius * CGFloat(sin(b)))
			let c1 = CGPoint(x: p0.x - radius * CGFloat(k * sin(a)), y: p0.y + radius * CGFloat(k * cos(a)))
			let c2 = CGPoint(x: p3.x + radius * CGFloat(k * sin(b)), y: p3.y - radius * CGFloat(k * cos(b)))
			addCurve(to: p3, control1: c1, control2: c2)
			a0 = b
		}
	}
	public func applying(_ t: CGAffineTransform) -> Path {
		func m(_ p: CGPoint) -> CGPoint { CGPoint(x: t.a * p.x + t.c * p.y + t.tx, y: t.b * p.x + t.d * p.y + t.ty) }
		var out = Path()
		out.elements = elements.map { e in
			switch e {
			case .move(let a): return .move(m(a))
			case .line(let a): return .line(m(a))
			case .quad(let a, let b): return .quad(m(a), m(b))
			case .curve(let a, let b, let c): return .curve(m(a), m(b), m(c))
			case .close: return .close
			}
		}
		out.current = m(current)
		return out
	}
	public mutating func addPath(_ p: Path) { elements += p.elements; current = p.current }

	public func offsetBy(dx: CGFloat, dy: CGFloat) -> Path {
		var out = Path()
		func t(_ p: CGPoint) -> CGPoint { CGPoint(x: p.x + dx, y: p.y + dy) }
		for e in elements {
			switch e {
			case .move(let p): out.elements.append(.move(t(p)))
			case .line(let p): out.elements.append(.line(t(p)))
			case .quad(let a, let b): out.elements.append(.quad(t(a), t(b)))
			case .curve(let a, let b, let c): out.elements.append(.curve(t(a), t(b), t(c)))
			case .close: out.elements.append(.close)
			}
		}
		out.current = t(current)
		return out
	}

	func encoded(dx: CGFloat = 0, dy: CGFloat = 0) -> [Double] {
		var out: [Double] = []
		func pt(_ p: CGPoint) { out.append(Double(p.x + dx)); out.append(Double(p.y + dy)) }
		for e in elements {
			switch e {
			case .move(let p): out.append(0); pt(p); out += [0, 0, 0, 0]
			case .line(let p): out.append(1); pt(p); out += [0, 0, 0, 0]
			case .quad(let a, let b): out.append(2); pt(a); pt(b); out += [0, 0]
			case .curve(let a, let b, let c): out.append(3); pt(a); pt(b); pt(c)
			case .close: out += [4, 0, 0, 0, 0, 0, 0]
			}
		}
		return out
	}
}

public enum RoundedCornerStyle: Hashable, Sendable { case circular, continuous }

public protocol Shape: Animatable, View {
	func path(in rect: CGRect) -> Path
	static var role: ShapeRole { get }
	var layoutDirectionBehavior: LayoutDirectionBehavior { get }
	func sizeThatFits(_ proposal: ProposedViewSize) -> CGSize
}

public enum ShapeRole: Hashable, Sendable { case fill, stroke, separator }

public enum LayoutDirection: Hashable, CaseIterable, Sendable { case leftToRight, rightToLeft }

public enum LayoutDirectionBehavior: Hashable, Sendable {
	case fixed
	case mirrors(in: LayoutDirection)
	public static var mirrors: LayoutDirectionBehavior { .mirrors(in: .rightToLeft) }
}

extension Shape {
	public static var role: ShapeRole { .fill }
	public var layoutDirectionBehavior: LayoutDirectionBehavior { .mirrors }
	public func sizeThatFits(_ proposal: ProposedViewSize) -> CGSize { proposal.replacingUnspecifiedDimensions() }
}

@frozen
public struct _ShapeView<S: Shape, Style: ShapeStyle>: View, _PDPrimitive {
	public var shape: S
	public var style: Style
	public var fillStyle: FillStyle
	public init(shape: S, style: Style, fillStyle: FillStyle = FillStyle()) {
		self.shape = shape; self.style = style; self.fillStyle = fillStyle
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let shape = self.shape
		let f: _RGBA = (style is ForegroundStyle)
			? (env.foreground ?? _ForegroundStyle(base: nil, level: 0)).rgba(env.colorScheme)
			: _style(style, env)
		if let st = shape as? _PDStrokedShapeProtocol {
			return [_ShapeNode(path: { r in
				let local = CGRect(x: 0, y: 0, width: max(0, r.width), height: max(0, r.height))
				return st._pdBasePath(in: local).encoded(dx: r.minX, dy: r.minY)
			}, fill: nil, stroke: f, lineWidth: Double(st._pdLineWidth), evenOdd: fillStyle.isEOFilled)]
		}
		return [_ShapeNode(path: { r in
			let local = CGRect(x: 0, y: 0, width: max(0, r.width), height: max(0, r.height))
			return shape.path(in: local).encoded(dx: r.minX, dy: r.minY)
		}, fill: f, stroke: nil, lineWidth: 1, evenOdd: fillStyle.isEOFilled)]
	}
}

public struct _PDStrokedShapeView<S: Shape, Style: ShapeStyle>: View, _PDPrimitive {
	let shape: S
	let style: Style
	let lineWidth: CGFloat
	let inset: CGFloat
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let shape = self.shape, inset = self.inset
		let st: _RGBA = (style is ForegroundStyle)
			? (env.foreground ?? _ForegroundStyle(base: nil, level: 0)).rgba(env.colorScheme)
			: _style(style, env)
		return [_ShapeNode(path: { r in
			let local = CGRect(x: inset, y: inset, width: max(0, r.width - 2 * inset), height: max(0, r.height - 2 * inset))
			return shape.path(in: local).encoded(dx: r.minX, dy: r.minY)
		}, fill: nil, stroke: st, lineWidth: Double(lineWidth), evenOdd: false)]
	}
}

extension Shape {
	public var body: _ShapeView<Self, ForegroundStyle> { _ShapeView(shape: self, style: ForegroundStyle()) }
	public func fill<S: ShapeStyle>(_ style: S) -> _ShapeView<Self, S> { _ShapeView(shape: self, style: style) }
	public func stroke<S: ShapeStyle>(_ style: S, lineWidth: CGFloat = 1) -> _PDStrokedShapeView<Self, S> {
		_PDStrokedShapeView(shape: self, style: style, lineWidth: lineWidth, inset: 0)
	}
	public func strokeBorder<S: ShapeStyle>(_ style: S, lineWidth: CGFloat = 1) -> _PDStrokedShapeView<Self, S> {
		_PDStrokedShapeView(shape: self, style: style, lineWidth: lineWidth, inset: lineWidth / 2)
	}
}

@frozen public struct Rectangle: Shape {
	public init() {}
	public func path(in rect: CGRect) -> Path { Path(rect) }
}

public struct RoundedRectangle: Shape {
	public var cornerSize: CGSize
	public var style: RoundedCornerStyle
	public init(cornerSize: CGSize, style: RoundedCornerStyle = .circular) { self.cornerSize = cornerSize; self.style = style }
	public init(cornerRadius: CGFloat, style: RoundedCornerStyle = .circular) { cornerSize = CGSize(width: cornerRadius, height: cornerRadius); self.style = style }
	public func path(in rect: CGRect) -> Path { var p = Path(); p.addRoundedRect(in: rect, cornerSize: cornerSize, style: style); return p }
}

@frozen public struct Ellipse: Shape {
	public init() {}
	public func path(in rect: CGRect) -> Path { Path(ellipseIn: rect) }
}

@frozen public struct Circle: Shape {
	public init() {}
	public func path(in rect: CGRect) -> Path {
		let d = min(rect.width, rect.height)
		return Path(ellipseIn: CGRect(x: rect.midX - d / 2, y: rect.midY - d / 2, width: d, height: d))
	}
}

public struct Capsule: Shape {
	public var style: RoundedCornerStyle
	public init(style: RoundedCornerStyle = .circular) { self.style = style }
	public func path(in rect: CGRect) -> Path {
		let r = min(rect.width, rect.height) / 2
		var p = Path(); p.addRoundedRect(in: rect, cornerSize: CGSize(width: r, height: r)); return p
	}
}

// layout leaves

@frozen public struct Spacer: View, _PDPrimitive {
	public var minLength: CGFloat?
	public init(minLength: CGFloat? = nil) { self.minLength = minLength }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { [_SpacerNode(minLength)] }
}

@frozen public struct Divider: View, _PDPrimitive {
	public init() {}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		[_DividerNode(env.colorScheme == .dark ? _RGBA(r: 1, g: 1, b: 1, a: 0.1) : _RGBA(r: 0, g: 0, b: 0, a: 0.1))]
	}
}

final class _GeometryData {
	let size: CGSize
	let origin: CGPoint
	let spaces: [AnyHashable: CGPoint]
	init(_ size: CGSize, _ origin: CGPoint, _ spaces: [AnyHashable: CGPoint]) { self.size = size; self.origin = origin; self.spaces = spaces }
}

nonisolated(unsafe) var _geometryTable: [_GeometryData?] = Array(repeating: nil, count: 4096)
nonisolated(unsafe) var _geometryNext: UInt32 = 0

public struct GeometryProxy {
	let slot: UInt32
	let pad: (UInt32, UInt32, UInt32, UInt32, UInt32, UInt32, UInt32, UInt32, UInt32, UInt32, UInt32, UInt32) = (0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
	init(size: CGSize, origin: CGPoint, spaces: [AnyHashable: CGPoint]) {
		slot = _geometryNext
		_geometryTable[Int(slot)] = _GeometryData(size, origin, spaces)
		_geometryNext = (_geometryNext + 1) % UInt32(_geometryTable.count)
	}
	var data: _GeometryData { _geometryTable[Int(slot)] ?? _GeometryData(.zero, .zero, [:]) }
	public var size: CGSize { data.size }
	var origin: CGPoint { data.origin }
	var spaces: [AnyHashable: CGPoint] { data.spaces }
	public var safeAreaInsets: EdgeInsets { EdgeInsets() }
	public func frame(in space: some CoordinateSpaceProtocol) -> CGRect {
		switch space.coordinateSpace {
		case .local, ._reserved: return CGRect(origin: .zero, size: size)
		case .global: return CGRect(origin: origin, size: size)
		case .named(let n):
			let base = spaces[n] ?? .zero
			return CGRect(x: origin.x - base.x, y: origin.y - base.y, width: size.width, height: size.height)
		}
	}
}

@frozen public struct GeometryReader<Content: View>: View, _PDPrimitive {
	public var content: (GeometryProxy) -> Content
	public init(@ViewBuilder content: @escaping (GeometryProxy) -> Content) { self.content = content }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let content = self.content
		return [_DynamicNode { size, origin, spaces in
			_makeNode(content(GeometryProxy(size: size, origin: origin, spaces: spaces)), env)
		}]
	}
}

// stacks

@frozen public struct HStack<Content: View>: View, _PDPrimitive {
	@usableFromInline let alignment: VerticalAlignment
	@usableFromInline let spacing: CGFloat?
	@usableFromInline let content: Content
	public init(alignment: VerticalAlignment = .center, spacing: CGFloat? = nil, @ViewBuilder content: () -> Content) {
		self.alignment = alignment; self.spacing = spacing; self.content = content()
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		[_StackNode(axis: .horizontal, kids: _makeNodes(content, env), spacing: spacing, alignment: Alignment(horizontal: .center, vertical: alignment), lazy: false)]
	}
}

@frozen public struct VStack<Content: View>: View, _PDPrimitive {
	@usableFromInline let alignment: HorizontalAlignment
	@usableFromInline let spacing: CGFloat?
	@usableFromInline let content: Content
	public init(alignment: HorizontalAlignment = .center, spacing: CGFloat? = nil, @ViewBuilder content: () -> Content) {
		self.alignment = alignment; self.spacing = spacing; self.content = content()
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		[_StackNode(axis: .vertical, kids: _makeNodes(content, env), spacing: spacing, alignment: Alignment(horizontal: alignment, vertical: .center), lazy: false)]
	}
}

@frozen public struct LazyHStack<Content: View>: View, _PDPrimitive {
	@usableFromInline let alignment: VerticalAlignment
	@usableFromInline let spacing: CGFloat?
	@usableFromInline let content: Content
	public init(alignment: VerticalAlignment = .center, spacing: CGFloat? = nil, pinnedViews: PinnedScrollableViews = [], @ViewBuilder content: () -> Content) {
		self.alignment = alignment; self.spacing = spacing; self.content = content()
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		[_StackNode(axis: .horizontal, kids: _makeNodes(content, env), spacing: spacing, alignment: Alignment(horizontal: .center, vertical: alignment), lazy: true)]
	}
}

@frozen public struct LazyVStack<Content: View>: View, _PDPrimitive {
	@usableFromInline let alignment: HorizontalAlignment
	@usableFromInline let spacing: CGFloat?
	@usableFromInline let content: Content
	public init(alignment: HorizontalAlignment = .center, spacing: CGFloat? = nil, pinnedViews: PinnedScrollableViews = [], @ViewBuilder content: () -> Content) {
		self.alignment = alignment; self.spacing = spacing; self.content = content()
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		[_StackNode(axis: .vertical, kids: _makeNodes(content, env), spacing: spacing, alignment: Alignment(horizontal: alignment, vertical: .center), lazy: true)]
	}
}

@frozen public struct ZStack<Content: View>: View, _PDPrimitive {
	@usableFromInline let alignment: Alignment
	@usableFromInline let content: Content
	public init(alignment: Alignment = .center, @ViewBuilder content: () -> Content) { self.alignment = alignment; self.content = content() }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { [_ZStackNode(_makeNodes(content, env), alignment)] }
}

// the symbol drawing of SF Symbols is not available, so an image only takes its place in the layout
@frozen public struct Image: View, Equatable, _PDPrimitive {
	@usableFromInline final class _Provider {
		let systemName: String?, name: String?, bundle: Bundle?
		var image: AnyObject?
		var loaded = false
		let resizable: Bool
		init(_ s: String?, _ n: String?, bundle: Bundle? = nil, image: AnyObject? = nil, resizable: Bool = false) {
			systemName = s; name = n; self.bundle = bundle; self.image = image; loaded = image != nil; self.resizable = resizable
		}
		// the image itself, when there is one to draw
		var drawable: AnyObject? {
			if !loaded { loaded = true; if let name { image = _loadImage(name, bundle) } }
			return image
		}
	}
	@usableFromInline let provider: _Provider
	var systemName: String? { provider.systemName }
	var name: String? { provider.name }

	public enum TemplateRenderingMode: Sendable { case template, original }
	public enum ResizingMode: Sendable { case tile, stretch }
	public enum Orientation: UInt8, CaseIterable, Hashable, Sendable {
		case up, upMirrored, down, downMirrored, left, leftMirrored, right, rightMirrored
	}
	public func resizable(capInsets: EdgeInsets = EdgeInsets(), resizingMode: ResizingMode = .stretch) -> Image {
		Image(provider: _Provider(provider.systemName, provider.name, bundle: provider.bundle, image: provider.drawable, resizable: true))
	}
	init(provider: _Provider) { self.provider = provider }
	public func renderingMode(_ mode: TemplateRenderingMode?) -> Image { self }
	public func symbolRenderingMode(_ mode: SymbolRenderingMode?) -> Image { self }
	public func interpolation(_ interpolation: Interpolation) -> Image { self }
	public enum Interpolation: Sendable { case none, low, medium, high }
	public init(_internalSystemName: String) { self.init(systemName: _internalSystemName) }
	public init(systemName: String) { provider = _Provider(systemName, nil) }
	public init(_ name: String, bundle: Bundle? = nil) { provider = _Provider(nil, name, bundle: bundle) }
	public init(decorative cgImage: CGImage, scale: CGFloat, orientation: Image.Orientation = .up) { provider = _Provider(nil, nil, image: _imageFromCG(cgImage, scale)) }
	public static func == (lhs: Image, rhs: Image) -> Bool {
		lhs.systemName == rhs.systemName && lhs.name == rhs.name
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		if let image = provider.drawable { return [_ImageNode(image, _imageSize(image), provider.resizable)] }
		let size = (env.font ?? .body).size
		return [_FrameNode(_EmptyImageNode(), size + 3, size + 2, .center)]
	}
}

final class _ImageNode: _Node {
	let image: AnyObject, natural: CGSize, resizable: Bool
	init(_ i: AnyObject, _ n: CGSize, _ r: Bool) { image = i; natural = n; resizable = r }
	override func compute(_ p: _Prop) -> CGSize { resizable ? CGSize(width: p.w ?? natural.width, height: p.h ?? natural.height) : natural }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) { c.ops.append(.image(image, CGRect(origin: o, size: s))) }
}

final class _EmptyImageNode: _Node {
	override func compute(_ p: _Prop) -> CGSize { CGSize(width: p.w ?? 10, height: p.h ?? 10) }
}

public struct Label<Title: View, Icon: View>: View, _PDPrimitive {
	let title: Title, icon: Icon
	public init(@ViewBuilder title: () -> Title, @ViewBuilder icon: () -> Icon) { self.title = title(); self.icon = icon() }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		[_StackNode(axis: .horizontal, kids: _makeNodes(icon, env) + _makeNodes(title, env), spacing: nil, alignment: .center, lazy: false)]
	}
}

extension Label where Title == Text, Icon == Image {
	public init(_ title: LocalizedStringKey, systemImage name: String) { self.init(title: { Text(title) }, icon: { Image(systemName: name) }) }
	public init<S: StringProtocol>(_ title: S, systemImage name: String) { self.init(title: { Text(title) }, icon: { Image(systemName: name) }) }
}
