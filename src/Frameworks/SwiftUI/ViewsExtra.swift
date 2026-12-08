// ViewsExtra.swift - Namespace, MatchedGeometry, ProgressView, LinearGradient, ShapeViews, ViewThatFits, etc.
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import Combine

private var _pdNextNamespaceID: Int = 1

@frozen
@propertyWrapper
public struct Namespace: DynamicProperty {
	@frozen public struct ID: Hashable {
		@usableFromInline var id: Int
		@usableFromInline init(_ id: Int) { self.id = id }
	}
	@usableFromInline var id: Int
	public init() {
		self.id = _pdNextNamespaceID
		_pdNextNamespaceID &+= 1
	}
	public var wrappedValue: Namespace.ID { Namespace.ID(id) }
}

@frozen public struct MatchedGeometryProperties: OptionSet, Sendable {
	public let rawValue: UInt32
	public init(rawValue: UInt32) { self.rawValue = rawValue }
	public static let position = MatchedGeometryProperties(rawValue: 1 << 0)
	public static let size = MatchedGeometryProperties(rawValue: 1 << 1)
	public static let frame: MatchedGeometryProperties = [.position, .size]
}

@frozen public struct _MatchedGeometryEffect<ID: Hashable>: ViewModifier, _PDNodeModifier {
	public var id: ID
	public var namespace: Namespace.ID
	public var properties: MatchedGeometryProperties
	public var anchor: UnitPoint
	public var isSource: Bool
	public init(id: ID, in namespace: Namespace.ID, properties: MatchedGeometryProperties = .frame, anchor: UnitPoint = .center, isSource: Bool = true) {
		self.id = id
		self.namespace = namespace
		self.properties = properties
		self.anchor = anchor
		self.isSource = isSource
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

extension View {
	public func matchedGeometryEffect<ID: Hashable>(
		id: ID,
		in namespace: Namespace.ID,
		properties: MatchedGeometryProperties = .frame,
		anchor: UnitPoint = .center,
		isSource: Bool = true
	) -> some View {
		modifier(_MatchedGeometryEffect(id: id, in: namespace, properties: properties, anchor: anchor, isSource: isSource))
	}
}

public struct AnyShapeStyle: ShapeStyle {
	let color: Color?
	public init<S: ShapeStyle>(_ style: S) {
		self.color = style as? Color
	}
}

@frozen public struct TintShapeStyle: ShapeStyle {
	public init() {}
}

extension ShapeStyle where Self == TintShapeStyle {
	public static var tint: TintShapeStyle { TintShapeStyle() }
}

public struct Gradient: Equatable, Sendable {
	public struct ColorSpace: Hashable, Sendable {
		let raw: Int
		public static let device = ColorSpace(raw: 0)
		public static let perceptual = ColorSpace(raw: 1)
	}
	public struct Stop: Equatable, Sendable {
		public var color: Color
		public var location: CGFloat
		public init(color: Color, location: CGFloat) {
			self.color = color
			self.location = location
		}
	}
	public var stops: [Stop]
	public init(stops: [Stop]) { self.stops = stops }
	public init(colors: [Color]) {
		if colors.count <= 1 {
			self.stops = colors.map { Stop(color: $0, location: 0) }
		} else {
			let n = CGFloat(colors.count - 1)
			self.stops = colors.enumerated().map { Stop(color: $0.element, location: CGFloat($0.offset) / n) }
		}
	}
}

public struct LinearGradient: ShapeStyle, View, _PDPrimitive, Equatable {
	let gradient: Gradient
	let startPoint: UnitPoint
	let endPoint: UnitPoint
	public init(gradient: Gradient, startPoint: UnitPoint, endPoint: UnitPoint) {
		self.gradient = gradient
		self.startPoint = startPoint
		self.endPoint = endPoint
	}
	public init(colors: [Color], startPoint: UnitPoint, endPoint: UnitPoint) {
		self.init(gradient: Gradient(colors: colors), startPoint: startPoint, endPoint: endPoint)
	}
	public init(stops: [Gradient.Stop], startPoint: UnitPoint, endPoint: UnitPoint) {
		self.init(gradient: Gradient(stops: stops), startPoint: startPoint, endPoint: endPoint)
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let c = gradient.stops.first?.color ?? .clear
		return _makeNodes(c, env)
	}
}

@frozen public struct StrokeStyle: Equatable, Sendable {
	public var lineWidth: CGFloat
	public var lineCap: CGLineCap
	public var lineJoin: CGLineJoin
	public var miterLimit: CGFloat
	public var dash: [CGFloat]
	public var dashPhase: CGFloat
	public init(
		lineWidth: CGFloat = 1,
		lineCap: CGLineCap = kCGLineCapButt,
		lineJoin: CGLineJoin = kCGLineJoinMiter,
		miterLimit: CGFloat = 10,
		dash: [CGFloat] = [],
		dashPhase: CGFloat = 0
	) {
		self.lineWidth = lineWidth
		self.lineCap = lineCap
		self.lineJoin = lineJoin
		self.miterLimit = miterLimit
		self.dash = dash
		self.dashPhase = dashPhase
	}
}

public protocol InsettableShape: Shape {
	associatedtype InsetShape: InsettableShape
	func inset(by amount: CGFloat) -> Self.InsetShape
}

extension Rectangle: InsettableShape {
	public func inset(by amount: CGFloat) -> Rectangle._Inset { Rectangle._Inset(amount: amount) }
}
extension Circle: InsettableShape {
	public func inset(by amount: CGFloat) -> Circle._Inset { Circle._Inset(amount: amount) }
}
extension Ellipse: InsettableShape {
	public func inset(by amount: CGFloat) -> Ellipse._Inset { Ellipse._Inset(amount: amount) }
}
extension Capsule: InsettableShape {
	public func inset(by amount: CGFloat) -> Capsule._Inset { Capsule._Inset(amount: amount) }
}
extension RoundedRectangle: InsettableShape {
	public func inset(by amount: CGFloat) -> RoundedRectangle._Inset { RoundedRectangle._Inset(base: self, amount: amount) }
}

@frozen public struct FillShapeView<Content: Shape, Style: ShapeStyle, Background: View>: View, _PDPrimitive {
	@usableFromInline internal var view: ModifiedContent<_ShapeView<Content, Style>, _BackgroundModifier<Background>>
	public init(shape: Content, style: Style, fillStyle: FillStyle = FillStyle(), background: Background) {
		self.view = ModifiedContent(
			content: _ShapeView(shape: shape, style: style, fillStyle: fillStyle),
			modifier: _BackgroundModifier(background: background)
		)
	}
	public var shape: Content { get { view.content.shape } set { view.content.shape = newValue } }
	public var style: Style { get { view.content.style } set { view.content.style = newValue } }
	public var fillStyle: FillStyle { get { view.content.fillStyle } set { view.content.fillStyle = newValue } }
	public var background: Background { get { view.modifier.background } set { view.modifier.background = newValue } }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		_makeNodes(view, env)
	}
}

@frozen public struct StrokeShapeView<Content: Shape, Style: ShapeStyle, Background: View>: View, _PDPrimitive {
	@usableFromInline internal var view: ModifiedContent<_ShapeView<_StrokedShape<Content>, Style>, _BackgroundModifier<Background>>
	public init(shape: Content, style: Style, strokeStyle: StrokeStyle = StrokeStyle(), isAntialiased: Bool = true, background: Background) {
		self.view = ModifiedContent(
			content: _ShapeView(shape: _StrokedShape(shape: shape, style: strokeStyle), style: style, fillStyle: FillStyle(eoFill: false, antialiased: isAntialiased)),
			modifier: _BackgroundModifier(background: background)
		)
	}
	public var shape: Content { get { view.content.shape.shape } set { view.content.shape.shape = newValue } }
	public var style: Style { get { view.content.style } set { view.content.style = newValue } }
	public var strokeStyle: StrokeStyle { get { view.content.shape.style } set { view.content.shape.style = newValue } }
	public var background: Background { get { view.modifier.background } set { view.modifier.background = newValue } }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		_makeNodes(view, env)
	}
}

@frozen public struct StrokeBorderShapeView<Content: InsettableShape, Style: ShapeStyle, Background: View>: View, _PDPrimitive {
	public var shape: Content
	@usableFromInline internal var view: ModifiedContent<_ShapeView<_StrokedShape<Content.InsetShape>, Style>, _BackgroundModifier<Background>>
	public init(shape: Content, style: Style, strokeStyle: StrokeStyle = StrokeStyle(), isAntialiased: Bool = true, background: Background) {
		self.shape = shape
		self.view = ModifiedContent(
			content: _ShapeView(shape: _StrokedShape(shape: shape.inset(by: strokeStyle.lineWidth / 2), style: strokeStyle), style: style, fillStyle: FillStyle(eoFill: false, antialiased: isAntialiased)),
			modifier: _BackgroundModifier(background: background)
		)
	}
	public var style: Style { get { view.content.style } set { view.content.style = newValue } }
	public var strokeStyle: StrokeStyle { get { view.content.shape.style } set { view.content.shape.style = newValue } }
	public var background: Background { get { view.modifier.background } set { view.modifier.background = newValue } }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		_makeNodes(view, env)
	}
}

public struct ProgressView<Label: View, CurrentValueLabel: View>: View, _PDPrimitive {
	let fraction: Double?
	let label: Label?
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		if let l = label { return _makeNodes(l, env) }
		return [_EmptyNode()]
	}
}

extension ProgressView where CurrentValueLabel == EmptyView {
	public init() where Label == EmptyView { self.fraction = nil; self.label = nil }
}

extension ProgressView where Label == EmptyView, CurrentValueLabel == EmptyView {
	public init<V: BinaryFloatingPoint>(value: V?, total: V = 1.0) {
		self.fraction = value.map { Double($0) / Double(total) }
		self.label = nil
	}
}

extension ProgressView where CurrentValueLabel == EmptyView {
	public init(@ViewBuilder label: () -> Label) {
		self.fraction = nil; self.label = label()
	}
	public init<V: BinaryFloatingPoint>(value: V?, total: V = 1.0, @ViewBuilder label: () -> Label) {
		self.fraction = value.map { Double($0) / Double(total) }
		self.label = label()
	}
}

extension ProgressView where Label == Text, CurrentValueLabel == EmptyView {
	public init<S: StringProtocol>(_ title: S) {
		self.fraction = nil; self.label = Text(title)
	}
	public init<S: StringProtocol, V: BinaryFloatingPoint>(_ title: S, value: V?, total: V = 1.0) {
		self.fraction = value.map { Double($0) / Double(total) }
		self.label = Text(title)
	}
}

public struct ViewThatFits<Content: View>: View, _PDPrimitive {
	let axes: Axis.Set
	let content: Content
	public init(in axes: Axis.Set = [.horizontal, .vertical], @ViewBuilder content: () -> Content) {
		self.axes = axes
		self.content = content()
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let kids = _makeNodes(content, env)
		return kids.isEmpty ? [] : [_FitsNode(kids, axes)]
	}
}

// the first child whose ideal size fits the proposal on the given axes, or the last one
final class _FitsNode: _Node {
	let kids: [_Node], axes: Axis.Set
	init(_ k: [_Node], _ a: Axis.Set) { kids = k; axes = a }
	func pick(_ p: _Prop) -> _Node {
		for k in kids.dropLast() {
			let ideal = k.size(_Prop(w: axes.contains(.horizontal) ? nil : p.w, h: axes.contains(.vertical) ? nil : p.h))
			let fitsW = !axes.contains(.horizontal) || p.w.map { ideal.width <= $0 } ?? true
			let fitsH = !axes.contains(.vertical) || p.h.map { ideal.height <= $0 } ?? true
			if fitsW && fitsH { return k }
		}
		return kids[kids.count - 1]
	}
	override func compute(_ p: _Prop) -> CGSize { pick(p).size(p) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) { pick(p).place(o, s, p, c) }
}

@frozen
@propertyWrapper
public struct ScaledMetric<Value: BinaryFloatingPoint>: DynamicProperty {
	@usableFromInline internal var _dynamicTypeSize: Environment<DynamicTypeSize>
	@usableFromInline internal var _pixelLength: Environment<CGFloat>
	@usableFromInline internal var value: Value
	@usableFromInline internal var textStyle: Font.TextStyle
	public init(wrappedValue: Value, relativeTo textStyle: Font.TextStyle) {
		self._dynamicTypeSize = Environment(\.dynamicTypeSize)
		self._pixelLength = Environment(\.displayScale)
		self.value = wrappedValue
		self.textStyle = textStyle
	}
	public init(wrappedValue: Value) {
		self.init(wrappedValue: wrappedValue, relativeTo: .body)
	}
	public var wrappedValue: Value { value }
}

@frozen public struct PinnedScrollableViews: OptionSet, Sendable {
	public let rawValue: UInt32
	public init(rawValue: UInt32) { self.rawValue = rawValue }
	public static let sectionHeaders = PinnedScrollableViews(rawValue: 1 << 0)
	public static let sectionFooters = PinnedScrollableViews(rawValue: 1 << 1)
}

public struct SubscriptionView<PublisherType: Publisher, Content: View>: View, _PDPrimitive where PublisherType.Failure == Never {
	public var content: Content
	public var publisher: PublisherType
	public var action: (PublisherType.Output) -> Void
	public init(content: Content, publisher: PublisherType, action: @escaping (PublisherType.Output) -> Void) {
		self.content = content
		self.publisher = publisher
		self.action = action
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		_makeNodes(content, env)
	}
}
