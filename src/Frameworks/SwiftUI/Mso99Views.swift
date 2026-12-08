// Mso99Views.swift - additional clean-room SwiftUI types used by real macOS apps
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

// MARK: - ButtonBorderShape, Material, ContentTransition, Text.LineStyle

public struct ButtonBorderShape: Equatable, Sendable {
	let raw: Int
	let radius: CGFloat
	public static let automatic = ButtonBorderShape(raw: 0, radius: 0)
	public static let capsule = ButtonBorderShape(raw: 1, radius: 0)
	public static let roundedRectangle = ButtonBorderShape(raw: 2, radius: 6)
	public static let circle = ButtonBorderShape(raw: 3, radius: 0)
	public static func roundedRectangle(radius: CGFloat) -> ButtonBorderShape {
		ButtonBorderShape(raw: 2, radius: radius)
	}
}

public struct Material: ShapeStyle, Sendable {
	let level: Int
	public static let ultraThinMaterial = Material(level: 0)
	public static let thinMaterial = Material(level: 1)
	public static let regularMaterial = Material(level: 2)
	public static let thickMaterial = Material(level: 3)
	public static let ultraThickMaterial = Material(level: 4)
	public static let bar = Material(level: 5)
	public static let ultraThin = Material(level: 0)
	public static let thin = Material(level: 1)
	public static let regular = Material(level: 2)
	public static let thick = Material(level: 3)
	public static let ultraThick = Material(level: 4)
}

private struct _BackgroundMaterialKey: EnvironmentKey {
	static var defaultValue: Material? { nil }
}

extension EnvironmentValues {
	public var backgroundMaterial: Material? {
		get { self[_BackgroundMaterialKey.self] }
		set { self[_BackgroundMaterialKey.self] = newValue }
	}
}

extension ShapeStyle where Self == Material {
	public static var ultraThinMaterial: Material { .ultraThinMaterial }
	public static var thinMaterial: Material { .thinMaterial }
	public static var regularMaterial: Material { .regularMaterial }
	public static var thickMaterial: Material { .thickMaterial }
	public static var ultraThickMaterial: Material { .ultraThickMaterial }
	public static var bar: Material { .bar }
}

public struct ContentTransition: Equatable, Sendable {
	let raw: Int
	public static let identity = ContentTransition(raw: 0)
	public static let opacity = ContentTransition(raw: 1)
	public static let interpolate = ContentTransition(raw: 2)
	public static func numericText(countsDown: Bool = false) -> ContentTransition { ContentTransition(raw: countsDown ? 4 : 3) }
	public static func numericText(value: Double) -> ContentTransition { ContentTransition(raw: 5) }
}

extension Text {
	public struct LineStyle: Hashable, Sendable {
		public struct Pattern: Hashable, Sendable {
			let raw: Int
			public static let solid = Pattern(raw: 0)
			public static let dot = Pattern(raw: 1)
			public static let dash = Pattern(raw: 2)
			public static let dashDot = Pattern(raw: 3)
			public static let dashDotDot = Pattern(raw: 4)
		}
		let pattern: Pattern
		let color: Color?
		public init(pattern: Pattern = .solid, color: Color? = nil) {
			self.pattern = pattern
			self.color = color
		}
		public static let single = LineStyle(pattern: .solid)
	}
}

// MARK: - IDView & ViewTraitKey modifiers

@frozen public struct IDView<Content: View, ID: Hashable>: View, _PDPrimitive {
	public var content: Content
	public var id: ID
	public init(_ content: Content, id: ID) { self.content = content; self.id = id }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		_makeNodes(content, env.tag(id.hashValue))
	}
}

public protocol _ViewTraitKey {
	associatedtype Value
	static var defaultValue: Value { get }
}

public struct ZIndexTraitKey: _ViewTraitKey { public static var defaultValue: Double { 0 } }
public struct TransitionTraitKey: _ViewTraitKey { public static var defaultValue: AnyTransition { .identity } }
public struct LayoutPriorityTraitKey: _ViewTraitKey { public static var defaultValue: Double { 0 } }
public struct ListRowInsetsTraitKey: _ViewTraitKey { public static var defaultValue: EdgeInsets? { nil } }
public struct ListRowBackgroundTraitKey: _ViewTraitKey { public static var defaultValue: AnyView? { nil } }

@frozen public struct _TraitWritingModifier<Trait: _ViewTraitKey>: ViewModifier, _PDNodeModifier {
	public var value: Trait.Value
	public init(value: Trait.Value) { self.value = value }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		if Trait.self == LayoutPriorityTraitKey.self, let p = value as? Double { return _PriorityNode(child(env), p) }
		return child(env)
	}
}

// MARK: - Mask, BlendMode, ContentShape, GeometryAction, AlignmentWriting, InsetView modifiers

@frozen public struct _MaskEffect<Mask: View>: ViewModifier, _PDNodeModifier {
	public var mask: Mask
	public init(mask: Mask) { self.mask = mask }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { _StateNode(child(env)) { [.clipRect($0)] } }
}

@frozen public struct _MaskAlignmentEffect<Mask: View>: ViewModifier, _PDNodeModifier {
	// the alignment comes first, as callers built against the Mac lay it out
	public var alignment: Alignment
	public var mask: Mask
	public init(mask: Mask, alignment: Alignment = .center) { self.mask = mask; self.alignment = alignment }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { _StateNode(child(env)) { [.clipRect($0)] } }
}

public enum BlendMode: Hashable, Sendable {
	case normal, multiply, screen, overlay, darken, lighten, colorDodge, colorBurn, softLight, hardLight, difference, exclusion, hue, saturation, color, luminosity, sourceAtop, destinationOver, destinationOut, plusDarker, plusLighter
}

@frozen public struct _BlendModeEffect: ViewModifier, _PDNodeModifier, Equatable {
	public var blendMode: BlendMode
	public init(blendMode: BlendMode) { self.blendMode = blendMode }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _ContentShapeModifier<S: Shape>: ViewModifier, _PDNodeModifier {
	public var shape: S
	public var eoFill: Bool
	public init(shape: S, eoFill: Bool = false) { self.shape = shape; self.eoFill = eoFill }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

// content, then the inset properties, as on macOS (Word writes properties through the field offset)
public struct _InsetViewModifier<Inset: View>: ViewModifier, _PDNodeModifier {
	var content: Inset
	var properties: (regions: SafeAreaRegions, spacing: CGFloat?, edge: Edge, alignmentKey: UInt)
	public init(inset: Inset) { self.content = inset; self.properties = (.container, nil, .bottom, 0) }
	public var inset: Inset { content }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _InsettableBackgroundShapeModifier<Style, S>: ViewModifier, _PDNodeModifier {
	public var style: Style
	public var shape: S
	public var fillStyle: FillStyle
	public init(style: Style, shape: S, fillStyle: FillStyle = FillStyle()) {
		self.style = style; self.shape = shape; self.fillStyle = fillStyle
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		child(env)
	}
}

@frozen public struct _GeometryActionModifier<T: Equatable>: ViewModifier, _PDNodeModifier {
	public var transform: (GeometryProxy) -> T
	public var action: (T, T) -> Void
	public init(transform: @escaping (GeometryProxy) -> T, action: @escaping (T, T) -> Void) {
		self.transform = transform; self.action = action
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _AlignmentWritingModifier: ViewModifier, _PDNodeModifier {
	@usableFromInline internal var key: UInt64
	public var computeValue: (ViewDimensions) -> CGFloat
	public init(computeValue: @escaping (ViewDimensions) -> CGFloat) { self.key = 0; self.computeValue = computeValue }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

public struct ViewDimensions {
	public var width: CGFloat
	public var height: CGFloat
	public init(width: CGFloat = 0, height: CGFloat = 0) { self.width = width; self.height = height }
	public subscript(guide: HorizontalAlignment) -> CGFloat {
		switch guide {
		case .leading: return 0
		case .trailing: return width
		default: return width / 2
		}
	}
	public subscript(guide: VerticalAlignment) -> CGFloat {
		switch guide {
		case .top: return 0
		case .bottom: return height
		default: return height / 2
		}
	}
}

// MARK: - Shapes & ShapeStyle helpers

public struct _OpacityShapeStyle<Base: ShapeStyle>: ShapeStyle {
	public var base: Base
	public var opacity: Double
	public init(base: Base, opacity: Double) { self.base = base; self.opacity = opacity }
}

protocol _PDStrokedShapeProtocol {
	var _pdLineWidth: CGFloat { get }
	func _pdBasePath(in rect: CGRect) -> Path
}

@frozen public struct _StrokedShape<S: Shape>: Shape, _PDStrokedShapeProtocol {
	public var shape: S
	public var style: StrokeStyle
	public init(shape: S, style: StrokeStyle) { self.shape = shape; self.style = style }
	public func path(in rect: CGRect) -> Path { shape.path(in: rect) }
	var _pdLineWidth: CGFloat { style.lineWidth }
	func _pdBasePath(in rect: CGRect) -> Path { shape.path(in: rect) }
}

public struct _TrimmedShape<S: Shape>: Shape {
	public var shape: S
	public var startFraction: CGFloat
	public var endFraction: CGFloat
	public init(shape: S, startFraction: CGFloat = 0, endFraction: CGFloat = 1) {
		self.shape = shape; self.startFraction = startFraction; self.endFraction = endFraction
	}
	public func path(in rect: CGRect) -> Path { shape.path(in: rect) }
}

@frozen public struct RectangleCornerRadii: Equatable, Sendable {
	public var topLeading: CGFloat
	public var bottomLeading: CGFloat
	public var bottomTrailing: CGFloat
	public var topTrailing: CGFloat
	public init(topLeading: CGFloat = 0, bottomLeading: CGFloat = 0, bottomTrailing: CGFloat = 0, topTrailing: CGFloat = 0) {
		self.topLeading = topLeading
		self.bottomLeading = bottomLeading
		self.bottomTrailing = bottomTrailing
		self.topTrailing = topTrailing
	}
	public init(topLeft: CGFloat, topRight: CGFloat, bottomRight: CGFloat, bottomLeft: CGFloat) {
		self.topLeading = topLeft
		self.bottomLeading = bottomLeft
		self.bottomTrailing = bottomRight
		self.topTrailing = topRight
	}
}

public struct UnevenRoundedRectangle: InsettableShape, Equatable, Sendable {
	public var cornerRadii: RectangleCornerRadii
	public var style: RoundedCornerStyle
	public init(cornerRadii: RectangleCornerRadii, style: RoundedCornerStyle = .continuous) {
		self.cornerRadii = cornerRadii
		self.style = style
	}
	public init(topLeadingRadius: CGFloat = 0, bottomLeadingRadius: CGFloat = 0, bottomTrailingRadius: CGFloat = 0, topTrailingRadius: CGFloat = 0, style: RoundedCornerStyle = .continuous) {
		self.cornerRadii = RectangleCornerRadii(topLeading: topLeadingRadius, bottomLeading: bottomLeadingRadius, bottomTrailing: bottomTrailingRadius, topTrailing: topTrailingRadius)
		self.style = style
	}
	public func path(in rect: CGRect) -> Path {
		let r = max(cornerRadii.topLeading, cornerRadii.bottomLeading, cornerRadii.bottomTrailing, cornerRadii.topTrailing)
		return RoundedRectangle(cornerRadius: r, style: style).path(in: rect)
	}
	public func inset(by amount: CGFloat) -> UnevenRoundedRectangle { self }
}

extension Rectangle {
	@frozen public struct _Inset: InsettableShape {
		public var amount: CGFloat
		public func path(in rect: CGRect) -> Path { Rectangle().path(in: CGRectInset(rect, amount, amount)) }
		public func inset(by amount: CGFloat) -> Rectangle._Inset { Rectangle._Inset(amount: self.amount + amount) }
	}
}

extension RoundedRectangle {
	public struct _Inset: InsettableShape {
		public var base: RoundedRectangle
		public var amount: CGFloat
		public func path(in rect: CGRect) -> Path { base.path(in: CGRectInset(rect, amount, amount)) }
		public func inset(by amount: CGFloat) -> RoundedRectangle._Inset { RoundedRectangle._Inset(base: base, amount: self.amount + amount) }
	}
}

extension Capsule {
	public struct _Inset: InsettableShape {
		public var amount: CGFloat
		public func path(in rect: CGRect) -> Path { Capsule().path(in: CGRectInset(rect, amount, amount)) }
		public func inset(by amount: CGFloat) -> Capsule._Inset { Capsule._Inset(amount: self.amount + amount) }
	}
}

extension Circle {
	@frozen public struct _Inset: InsettableShape {
		public var amount: CGFloat
		public func path(in rect: CGRect) -> Path { Circle().path(in: CGRectInset(rect, amount, amount)) }
		public func inset(by amount: CGFloat) -> Circle._Inset { Circle._Inset(amount: self.amount + amount) }
	}
}

extension Ellipse {
	@frozen public struct _Inset: InsettableShape {
		public var amount: CGFloat
		public func path(in rect: CGRect) -> Path { Ellipse().path(in: CGRectInset(rect, amount, amount)) }
		public func inset(by amount: CGFloat) -> Ellipse._Inset { Ellipse._Inset(amount: self.amount + amount) }
	}
}

// MARK: - Gestures

public struct _EndedGesture<T: Gesture>: Gesture {
	public typealias Value = T.Value
	public var gesture: T
	public var action: (T.Value) -> Void
	public init(gesture: T, action: @escaping (T.Value) -> Void) { self.gesture = gesture; self.action = action }
}

public struct SimultaneousGesture<First: Gesture, Second: Gesture>: Gesture {
	public struct Value {
		public var first: First.Value?
		public var second: Second.Value?
	}
	public var first: First
	public var second: Second
	public init(_ first: First, _ second: Second) { self.first = first; self.second = second }
}

@frozen
@propertyWrapper
public struct GestureState<Value>: DynamicProperty {
	@usableFromInline internal var state: State<Value>
	@usableFromInline internal var reset: (Binding<Value>) -> Void
	public init(wrappedValue: Value) {
		self.state = State(wrappedValue: wrappedValue)
		self.reset = { $0.wrappedValue = wrappedValue }
	}
	public init(initialValue: Value) {
		self.init(wrappedValue: initialValue)
	}
	public init(wrappedValue: Value, resetTransaction: Transaction) {
		self.init(wrappedValue: wrappedValue)
	}
	public init(initialValue: Value, resetTransaction: Transaction) {
		self.init(wrappedValue: initialValue)
	}
	public init(wrappedValue: Value, reset: @escaping (Value, inout Transaction) -> Void) {
		self.init(wrappedValue: wrappedValue)
	}
	public init(initialValue: Value, reset: @escaping (Value, inout Transaction) -> Void) {
		self.init(wrappedValue: initialValue)
	}
	public var wrappedValue: Value { state.wrappedValue }
	public var projectedValue: GestureState<Value> { self }
}

// MARK: - GridItem, LazyVGrid, GroupBox

public struct GridItem {
	public enum Size {
		case fixed(CGFloat)
		case flexible(minimum: CGFloat = 10, maximum: CGFloat = .infinity)
		case adaptive(minimum: CGFloat, maximum: CGFloat = .infinity)
	}
	public var size: Size
	public var spacing: CGFloat?
	public var alignment: Alignment?
	public init(_ size: Size = .flexible(), spacing: CGFloat? = nil, alignment: Alignment? = nil) {
		self.size = size; self.spacing = spacing; self.alignment = alignment
	}
}

public struct LazyVGrid<Content: View>: View, _PDPrimitive {
	let columns: [GridItem]
	let alignment: HorizontalAlignment
	let spacing: CGFloat?
	let content: Content
	public init(columns: [GridItem], alignment: HorizontalAlignment = .center, spacing: CGFloat? = nil, pinnedViews: PinnedScrollableViews = [], @ViewBuilder content: () -> Content) {
		self.columns = columns; self.alignment = alignment; self.spacing = spacing; self.content = content()
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		[_StackNode(axis: .vertical, kids: _makeNodes(content, env), spacing: spacing ?? 8, alignment: Alignment(horizontal: alignment, vertical: .center), lazy: true)]
	}
}

public struct GroupBox<Label: View, Content: View>: View, _PDPrimitive {
	let label: Label
	let content: Content
	public init(@ViewBuilder content: () -> Content, @ViewBuilder label: () -> Label) {
		self.content = content(); self.label = label()
	}
	public init(@ViewBuilder content: () -> Content) where Label == EmptyView {
		self.content = content(); self.label = EmptyView()
	}
	public init<S: StringProtocol>(_ title: S, @ViewBuilder content: () -> Content) where Label == Text {
		self.content = content(); self.label = Text(title)
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var kids = _makeNodes(label, env)
		kids.append(contentsOf: _makeNodes(content, env))
		return [_StackNode(axis: .vertical, kids: kids, spacing: 6, alignment: .leading, lazy: false)]
	}
}

extension View {
	public func buttonBorderShape(_ shape: ButtonBorderShape) -> some View { self }
	public func contentTransition(_ transition: ContentTransition) -> some View { self }
	public func blendMode(_ blendMode: BlendMode) -> some View { modifier(_BlendModeEffect(blendMode: blendMode)) }
}

// MARK: - _VariadicView & _SizeFittingRoot

public protocol _VariadicView_Root {}
public protocol _VariadicView_ViewRoot: _VariadicView_Root {
	associatedtype Body: View
	@ViewBuilder func body(children: _VariadicView.Children) -> Self.Body
}
public protocol _VariadicView_MultiViewRoot: _VariadicView_ViewRoot {}
public protocol _VariadicView_UnaryViewRoot: _VariadicView_ViewRoot {}

public enum _VariadicView {
	public struct Children: RandomAccessCollection {
		public struct Element: View, Identifiable, _PDPrimitive {
			public let id: AnyHashable
			let node: _Node
			public var body: Never { fatalError() }
			func _nodes(_ env: EnvironmentValues) -> [_Node] { [node] }
		}
		var elements: [Element]
		public var startIndex: Int { 0 }
		public var endIndex: Int { elements.count }
		public subscript(position: Int) -> Element { elements[position] }
	}

	@frozen public struct Tree<Root: _VariadicView_Root, Content> {
		public var root: Root
		public var content: Content
		public init(_ root: Root, @ViewBuilder content: () -> Content) {
			self.root = root
			self.content = content()
		}
		public init(root: Root, content: Content) {
			self.root = root
			self.content = content
		}
	}
}

extension _VariadicView.Tree: View, _PDPrimitive where Root: _VariadicView_ViewRoot, Content: View {
	public typealias Body = Never
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let kids = _makeNodes(content, env)
		if let v = root as? _VStackLayout {
			return [_StackNode(axis: .vertical, kids: kids, spacing: v.spacing ?? 8, alignment: Alignment(horizontal: v.alignment, vertical: .center), lazy: false)]
		}
		if let h = root as? _HStackLayout {
			return [_StackNode(axis: .horizontal, kids: kids, spacing: h.spacing ?? 8, alignment: Alignment(horizontal: .center, vertical: h.alignment), lazy: false)]
		}
		if let z = root as? _ZStackLayout {
			return [_ZStackNode(kids, z.alignment)]
		}
		if let l = root as? _PDLayoutRoot { return [l._layoutNode(kids.flatMap { $0.flat() })] }
		if Root.Body.self != Never.self {
			let children = _VariadicView.Children(elements: kids.flatMap { $0.flat() }.enumerated().map { _VariadicView.Children.Element(id: AnyHashable($0.offset), node: $0.element) })
			return _makeNodes(root.body(children: children), env)
		}
		return kids
	}
}

extension _VStackLayout: _VariadicView_UnaryViewRoot { public func body(children: _VariadicView.Children) -> Never { fatalError() } }
extension _HStackLayout: _VariadicView_UnaryViewRoot { public func body(children: _VariadicView.Children) -> Never { fatalError() } }
extension _ZStackLayout: _VariadicView_UnaryViewRoot { public func body(children: _VariadicView.Children) -> Never { fatalError() } }

public struct _SizeFittingRoot: _VariadicView_UnaryViewRoot {
	public func body(children: _VariadicView.Children) -> Never { fatalError() }
	public var axes: Axis.Set
	public init(axes: Axis.Set = [.horizontal, .vertical]) { self.axes = axes }
}

// MARK: - Remaining gesture, coordinate space, and scroll types

public struct _ChangedGesture<T: Gesture>: Gesture {
	public typealias Value = T.Value
	public var gesture: T
	public var action: (T.Value) -> Void
	public init(gesture: T, action: @escaping (T.Value) -> Void) { self.gesture = gesture; self.action = action }
}

public struct _ModifiersGesture<T: Gesture>: Gesture {
	public typealias Value = T.Value
	public var gesture: T
	public init(gesture: T) { self.gesture = gesture }
}

public struct _CoordinateSpaceModifier<Name: Hashable>: ViewModifier, _PDNodeModifier {
	public var name: Name
	public init(name: Name) { self.name = name }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_CoordSpaceNode(child(env), AnyHashable(name))
	}
}

@frozen public struct ContentShapeKinds: OptionSet, Sendable {
	public let rawValue: Int
	public init(rawValue: Int) { self.rawValue = rawValue }
	public static let interaction = ContentShapeKinds(rawValue: 1 << 0)
	public static let dragPreview = ContentShapeKinds(rawValue: 1 << 1)
	public static let contextMenuPreview = ContentShapeKinds(rawValue: 1 << 2)
	public static let hoverEffect = ContentShapeKinds(rawValue: 1 << 3)
	public static let accessibility = ContentShapeKinds(rawValue: 1 << 4)
}

// frozen as in Apple's SwiftUI: clients build it inline, with eoFill before kind
@frozen public struct _ContentShapeKindModifier<S: Shape>: ViewModifier, _PDNodeModifier {
	public var shape: S
	public var eoFill: Bool
	public var kind: ContentShapeKinds
	public init(kind: ContentShapeKinds, shape: S, eoFill: Bool = false) {
		self.kind = kind; self.shape = shape; self.eoFill = eoFill
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

public struct _ValueTransactionModifier<Value: Equatable>: ViewModifier, _PDNodeModifier {
	public var value: Value
	public var transform: (inout Transaction) -> Void
	public init(value: Value, transform: @escaping (inout Transaction) -> Void) {
		self.value = value; self.transform = transform
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

public struct ScrollGeometry: Equatable, Sendable {
	public var contentOffset: CGPoint = .zero
	public var contentSize: CGSize = .zero
	public var contentInsets: EdgeInsets = EdgeInsets()
	public var containerSize: CGSize = .zero
	var bounds: CGRect = .zero
	public var visibleRect: CGRect { CGRect(origin: contentOffset, size: containerSize) }
	public init() {}
}

public struct ScrollPosition: Equatable, Sendable {
	public var isPositionedByUser: Bool = false
	var storage: (UInt64, UInt64, UInt64, UInt64, UInt64, UInt64, UInt64, UInt64, UInt64, UInt64) = (0, 0, 0, 0, 0, 0, 0, 0, 0, 0)
	public static func == (a: ScrollPosition, b: ScrollPosition) -> Bool { a.isPositionedByUser == b.isPositionedByUser }
	public init(idType: Any.Type = Never.self) {}
	public init(id: (some Hashable)? = Optional<Int>.none, anchor: UnitPoint? = nil) {}
	public init(edge: Edge) {}
	public init(x: CGFloat? = nil, y: CGFloat? = nil) {}
	public init(point: CGPoint) {}
}

public protocol ScrollTargetBehavior {}
public struct ViewAlignedScrollTargetBehavior: ScrollTargetBehavior {
	var limit: UInt8 = 0
	public init() {}
}


// MARK: - PresentationMode, MenuOrder, TabBarPlacement & EnvironmentValues extras

public struct PresentationMode: Sendable {
	public var isPresented: Bool
	public mutating func dismiss() { isPresented = false }
	public init(isPresented: Bool = false) { self.isPresented = isPresented }
}

public struct MenuOrder: Equatable, Hashable, Sendable {
	let raw: UInt8
	public static let automatic = MenuOrder(raw: 0)
	public static let priority = MenuOrder(raw: 1)
	public static let fixed = MenuOrder(raw: 2)
}

public struct TabBarPlacement: Equatable, Hashable, Sendable {
	let raw: Int
	public static let bottomBar = TabBarPlacement(raw: 0)
	public static let sidebar = TabBarPlacement(raw: 1)
}

private struct _PDButtonBorderShapeKey: EnvironmentKey { static let defaultValue = ButtonBorderShape.automatic }
private struct _PDControlSizeKey: EnvironmentKey { static let defaultValue = ControlSize.regular }
private struct _PDContentTransitionKey: EnvironmentKey { static let defaultValue = ContentTransition.identity }
private struct _PDTintKey: EnvironmentKey { static let defaultValue: AnyShapeStyle? = nil }
private struct _PDMenuOrderKey: EnvironmentKey { static let defaultValue = MenuOrder.automatic }
private struct _PDTabBarPlacementKey: EnvironmentKey { static let defaultValue: TabBarPlacement? = nil }

extension EnvironmentValues {
	public var _buttonBorderShape: ButtonBorderShape {
		get { self[_PDButtonBorderShapeKey.self] }
		set { self[_PDButtonBorderShapeKey.self] = newValue }
	}
	public var controlSize: ControlSize {
		get { self[_PDControlSizeKey.self] }
		set { self[_PDControlSizeKey.self] = newValue }
	}
	public var contentTransition: ContentTransition {
		get { self[_PDContentTransitionKey.self] }
		set { self[_PDContentTransitionKey.self] = newValue }
	}
	public var tint: AnyShapeStyle? {
		get { self[_PDTintKey.self] }
		set { self[_PDTintKey.self] = newValue }
	}
	public var presentationMode: Binding<PresentationMode> {
		Binding.constant(PresentationMode())
	}
	public var menuOrder: MenuOrder {
		get { self[_PDMenuOrderKey.self] }
		set { self[_PDMenuOrderKey.self] = newValue }
	}
	public var tabBarPlacement: TabBarPlacement? {
		get { self[_PDTabBarPlacementKey.self] }
		set { self[_PDTabBarPlacementKey.self] = newValue }
	}
}

// MARK: - TimelineView & TimelineSchedule

public enum TimelineScheduleMode: Hashable, Sendable {
	case normal
	case lowFrequency
}

public protocol TimelineSchedule {
	associatedtype Entries: Sequence where Entries.Element == Date
	func entries(from startDate: Date, mode: TimelineScheduleMode) -> Entries
}

public struct AnimationTimelineSchedule: TimelineSchedule, Sendable {
	public let minimumInterval: Double?
	public let paused: Bool
	public init(minimumInterval: Double? = nil, paused: Bool = false) {
		self.minimumInterval = minimumInterval
		self.paused = paused
	}
	public func entries(from startDate: Date, mode: TimelineScheduleMode) -> [Date] {
		[startDate]
	}
}

public struct EveryMinuteTimelineSchedule: TimelineSchedule, Sendable {
	public init() {}
	public func entries(from startDate: Date, mode: TimelineScheduleMode) -> [Date] {
		[startDate]
	}
}

extension TimelineSchedule where Self == AnimationTimelineSchedule {
	public static var animation: AnimationTimelineSchedule { AnimationTimelineSchedule() }
	public static func animation(minimumInterval: Double? = nil, paused: Bool = false) -> AnimationTimelineSchedule {
		AnimationTimelineSchedule(minimumInterval: minimumInterval, paused: paused)
	}
}

extension TimelineSchedule where Self == EveryMinuteTimelineSchedule {
	public static var everyMinute: EveryMinuteTimelineSchedule { EveryMinuteTimelineSchedule() }
}

public struct TimelineView<Schedule: TimelineSchedule, Content> {
	public struct Context: Sendable {
		public enum Cadence: Hashable, Comparable, Sendable {
			case live
			case seconds
			case minutes
		}
		public let date: Date
		public let cadence: Cadence
		public init(date: Date = Date(), cadence: Cadence = .live) {
			self.date = date
			self.cadence = cadence
		}
	}
	let schedule: Schedule
	let content: (Context) -> Content
}

extension TimelineView where Content: View {
	public init(_ schedule: Schedule, @ViewBuilder content: @escaping (TimelineView<Schedule, Content>.Context) -> Content) {
		self.schedule = schedule
		self.content = content
	}
}

extension TimelineView: View, _PDPrimitive where Content: View {
	public typealias Body = Never
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		_makeNodes(content(Context(date: Date(), cadence: .live)), env)
	}
}

// the trait a tag writes, read back by pickers, lists and tab views
public struct TagValueTraitKey<V: Hashable>: _ViewTraitKey {
	public enum Value { case untagged, tagged(V) }
	public static var defaultValue: Value { .untagged }
}

@frozen public struct _TagTraitWritingModifier<V: Hashable>: ViewModifier, _PDNodeModifier {
	public var tag: V
	public init(tag: V) { self.tag = tag }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { _TagNode(child(env), AnyHashable(tag)) }
}
