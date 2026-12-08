// Layout.swift - the Layout protocol: custom layouts size and place the nodes of their subviews
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public protocol LayoutValueKey {
	associatedtype Value
	static var defaultValue: Value { get }
}

public struct _LayoutTrait<K: LayoutValueKey>: _ViewTraitKey {
	public static var defaultValue: K.Value { K.defaultValue }
}

public struct LayoutProperties: Sendable {
	public var stackOrientation: Axis?
	public var isDefaultEmptyLayout: Bool
	public var isIdentityUnaryLayout: Bool
	public init() { stackOrientation = nil; isDefaultEmptyLayout = false; isIdentityUnaryLayout = false }
}

// the preferred space around a view: one length for every edge here
public struct ViewSpacing: CustomStringConvertible, Sendable {
	var spacing: CGFloat
	public static let zero = ViewSpacing(length: 0)
	public init() { spacing = 8 }
	init(length: CGFloat) { spacing = length }
	public func distance(to next: ViewSpacing, along axis: Axis) -> CGFloat { spacing }
	public mutating func formUnion(_ other: ViewSpacing, edges: Edge.Set = .all) { spacing = max(spacing, other.spacing) }
	public func union(_ other: ViewSpacing, edges: Edge.Set = .all) -> ViewSpacing { var s = self; s.formUnion(other, edges: edges); return s }
	public var description: String { "ViewSpacing(\(spacing))" }
}

// where a layout asked a subview to go, read back when the layout node places its children
final class _PlacementLog {
	var placed: [Int: (CGPoint, UnitPoint, ProposedViewSize)] = [:]
}

public struct LayoutSubview: Equatable {
	let node: _Node
	let index: Int
	let log: _PlacementLog

	public static func == (a: LayoutSubview, b: LayoutSubview) -> Bool { a.node === b.node }

	public func sizeThatFits(_ proposal: ProposedViewSize) -> CGSize { node.size(_Prop(w: proposal.width, h: proposal.height)) }

	public func dimensions(in proposal: ProposedViewSize) -> ViewDimensions {
		let s = sizeThatFits(proposal)
		return ViewDimensions(width: s.width, height: s.height)
	}

	public func place(at position: CGPoint, anchor: UnitPoint = .topLeading, proposal: ProposedViewSize) {
		log.placed[index] = (position, anchor, proposal)
	}

	public var priority: Double { node.priority }
	public var spacing: ViewSpacing { node.spacingKind == .none ? .zero : ViewSpacing() }

	public subscript<K: LayoutValueKey>(key: K.Type) -> K.Value {
		var n: _Node? = node
		while let x = n {
			if let v = x as? _LayoutValueNode, let value = v.values[ObjectIdentifier(K.self)] as? K.Value { return value }
			if let w = x as? _Wrap { n = w.child } else if let v = x as? _ViewNode { n = v.inner } else { n = nil }
		}
		return K.defaultValue
	}
}

public struct LayoutSubviews: Equatable, RandomAccessCollection {
	public typealias Index = Int
	public typealias SubSequence = LayoutSubviews
	let all: [LayoutSubview]
	let range: Range<Int>
	public var layoutDirection: LayoutDirection = .leftToRight

	init(_ all: [LayoutSubview], _ range: Range<Int>) { self.all = all; self.range = range }

	public static func == (a: LayoutSubviews, b: LayoutSubviews) -> Bool { a.range == b.range && a.all == b.all }
	public var startIndex: Int { range.lowerBound }
	public var endIndex: Int { range.upperBound }
	public subscript(index: Int) -> LayoutSubview { all[index] }
	public subscript(bounds: Range<Int>) -> LayoutSubviews { var s = LayoutSubviews(all, bounds); s.layoutDirection = layoutDirection; return s }
}

public protocol Layout: Animatable {
	static var layoutProperties: LayoutProperties { get }
	associatedtype Cache = Void
	typealias Subviews = LayoutSubviews
	func makeCache(subviews: Subviews) -> Cache
	func updateCache(_ cache: inout Cache, subviews: Subviews)
	func spacing(subviews: Subviews, cache: inout Cache) -> ViewSpacing
	func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) -> CGSize
	func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache)
	func explicitAlignment(of guide: HorizontalAlignment, in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) -> CGFloat?
	func explicitAlignment(of guide: VerticalAlignment, in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) -> CGFloat?
	static func _makeLayoutView(root: _GraphValue<Self>, inputs: _ViewInputs, body: (_Graph, _ViewInputs) -> _ViewListOutputs) -> _ViewOutputs
}

extension Layout {
	public static var layoutProperties: LayoutProperties { LayoutProperties() }
	public func updateCache(_ cache: inout Cache, subviews: Subviews) { cache = makeCache(subviews: subviews) }
	public func spacing(subviews: Subviews, cache: inout Cache) -> ViewSpacing {
		subviews.reduce(ViewSpacing.zero) { $0.union($1.spacing) }
	}
	public func explicitAlignment(of guide: HorizontalAlignment, in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) -> CGFloat? { nil }
	public func explicitAlignment(of guide: VerticalAlignment, in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) -> CGFloat? { nil }
	public static func _makeLayoutView(root: _GraphValue<Self>, inputs: _ViewInputs, body: (_Graph, _ViewInputs) -> _ViewListOutputs) -> _ViewOutputs { _ViewOutputs() }

	public func callAsFunction<V: View>(@ViewBuilder _ content: () -> V) -> some View {
		_VariadicView.Tree(root: _LayoutRoot(self), content: content())
	}
}

extension Layout where Cache == () {
	public func makeCache(subviews: Subviews) -> Cache { () }
}

@frozen public struct _LayoutRoot<L: Layout>: _VariadicView_UnaryViewRoot {
	@usableFromInline var layout: L
	@inlinable public init(_ layout: L) { self.layout = layout }
	public func body(children: _VariadicView.Children) -> Never { fatalError() }
	public static func _makeView(root: _GraphValue<_LayoutRoot<L>>, inputs: _ViewInputs, body: (_Graph, _ViewInputs) -> _ViewListOutputs) -> _ViewOutputs { _ViewOutputs() }
}

// a node for one use of a layout: the layout's cache lives as long as the node
final class _LayoutNode<L: Layout>: _Node {
	let layout: L
	let kids: [_Node]
	let log = _PlacementLog()
	var cache: L.Cache?
	lazy var subviews: LayoutSubviews = LayoutSubviews(kids.enumerated().map { LayoutSubview(node: $0.element, index: $0.offset, log: log) }, 0..<kids.count)

	init(_ l: L, _ k: [_Node]) { layout = l; kids = k }

	func withCache<R>(_ body: (inout L.Cache) -> R) -> R {
		var c = cache ?? layout.makeCache(subviews: subviews)
		let r = body(&c)
		cache = c
		return r
	}

	override func compute(_ p: _Prop) -> CGSize {
		withCache { layout.sizeThatFits(proposal: ProposedViewSize(width: p.w, height: p.h), subviews: subviews, cache: &$0) }
	}

	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let bounds = CGRect(origin: o, size: s)
		log.placed = [:]
		withCache { layout.placeSubviews(in: bounds, proposal: ProposedViewSize(width: p.w, height: p.h), subviews: subviews, cache: &$0) }
		for (i, k) in kids.enumerated() {
			// a subview the layout did not place goes to the middle of the bounds, as on macOS
			let (at, anchor, proposal) = log.placed[i] ?? (CGPoint(x: bounds.midX, y: bounds.midY), .center, .unspecified)
			let cp = _Prop(w: proposal.width, h: proposal.height)
			let cs = k.size(cp)
			k.place(CGPoint(x: at.x - anchor.x * cs.width, y: at.y - anchor.y * cs.height), cs, cp, c)
		}
	}

	override func guideH(_ g: HorizontalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		withCache { layout.explicitAlignment(of: g, in: CGRect(origin: .zero, size: s), proposal: ProposedViewSize(width: p.w, height: p.h), subviews: subviews, cache: &$0) } ?? super.guideH(g, s, p)
	}
	override func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		withCache { layout.explicitAlignment(of: g, in: CGRect(origin: .zero, size: s), proposal: ProposedViewSize(width: p.w, height: p.h), subviews: subviews, cache: &$0) } ?? super.guideV(g, s, p)
	}
}

// how a layout root turns the nodes of its content into the node of the layout
protocol _PDLayoutRoot {
	func _layoutNode(_ kids: [_Node]) -> _Node
}

extension _LayoutRoot: _PDLayoutRoot {
	func _layoutNode(_ kids: [_Node]) -> _Node { _pdLayoutNode(layout, kids) }
}

// the stack layouts become the stack nodes, any other layout a layout node
protocol _PDNodeLayout {
	func _pdNode(_ kids: [_Node]) -> _Node
}

func _pdLayoutNode<L: Layout>(_ l: L, _ kids: [_Node]) -> _Node {
	if let s = l as? _PDNodeLayout { return s._pdNode(kids) }
	return _LayoutNode(l, kids)
}

// a stack layout used through the protocol: its children are laid out by a stack node whose children report back where they went
final class _ReportNode: _Wrap {
	let subview: LayoutSubview
	init(_ s: LayoutSubview) { subview = s; super.init(s.node) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		subview.place(at: o, anchor: .topLeading, proposal: ProposedViewSize(width: s.width, height: s.height))
	}
}

func _stackSize(_ stack: _Node, _ proposal: ProposedViewSize) -> CGSize { stack.size(_Prop(w: proposal.width, h: proposal.height)) }

@frozen public struct HStackLayout: Layout, _PDNodeLayout {
	@usableFromInline var base: _HStackLayout
	@inlinable public init(alignment: VerticalAlignment = .center, spacing: CGFloat? = nil) { base = _HStackLayout(alignment: alignment, spacing: spacing) }
	public var alignment: VerticalAlignment { get { base.alignment } set { base.alignment = newValue } }
	public var spacing: CGFloat? { get { base.spacing } set { base.spacing = newValue } }
	public typealias Cache = Void
	func _pdNode(_ kids: [_Node]) -> _Node { _StackNode(axis: .horizontal, kids: kids, spacing: base.spacing, alignment: Alignment(horizontal: .center, vertical: base.alignment), lazy: false) }
	public func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout Void) -> CGSize { _stackSize(_pdNode(subviews.map { $0.node }), proposal) }
	public func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Void) {
		let n = _pdNode(subviews.map { _ReportNode($0) })
		let p = _Prop(w: proposal.width, h: proposal.height)
		n.place(bounds.origin, bounds.size, p, _Ctx())
	}
}

@frozen public struct VStackLayout: Layout, _PDNodeLayout {
	@usableFromInline var base: _VStackLayout
	@inlinable public init(alignment: HorizontalAlignment = .center, spacing: CGFloat? = nil) { base = _VStackLayout(alignment: alignment, spacing: spacing) }
	public var alignment: HorizontalAlignment { get { base.alignment } set { base.alignment = newValue } }
	public var spacing: CGFloat? { get { base.spacing } set { base.spacing = newValue } }
	public typealias Cache = Void
	func _pdNode(_ kids: [_Node]) -> _Node { _StackNode(axis: .vertical, kids: kids, spacing: base.spacing, alignment: Alignment(horizontal: base.alignment, vertical: .center), lazy: false) }
	public func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout Void) -> CGSize { _stackSize(_pdNode(subviews.map { $0.node }), proposal) }
	public func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Void) {
		let n = _pdNode(subviews.map { _ReportNode($0) })
		n.place(bounds.origin, bounds.size, _Prop(w: proposal.width, h: proposal.height), _Ctx())
	}
}

@frozen public struct ZStackLayout: Layout, _PDNodeLayout {
	public var alignment: Alignment
	@inlinable public init(alignment: Alignment = .center) { self.alignment = alignment }
	public typealias Cache = Void
	func _pdNode(_ kids: [_Node]) -> _Node { _ZStackNode(kids, alignment) }
	public func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout Void) -> CGSize { _stackSize(_pdNode(subviews.map { $0.node }), proposal) }
	public func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Void) {
		_pdNode(subviews.map { _ReportNode($0) }).place(bounds.origin, bounds.size, _Prop(w: proposal.width, h: proposal.height), _Ctx())
	}
}

// a layout chosen at run time
public struct AnyLayout: Layout, _PDNodeLayout {
	let box: any Layout
	public init<L: Layout>(_ layout: L) { box = (layout as? AnyLayout)?.box ?? layout }
	public struct Cache { var value: Any? }
	public var animatableData: EmptyAnimatableData { get { EmptyAnimatableData() } set {} }
	func _pdNode(_ kids: [_Node]) -> _Node { _pdLayoutNode(box, kids) }
	public func makeCache(subviews: Subviews) -> Cache { Cache(value: nil) }
	public func updateCache(_ cache: inout Cache, subviews: Subviews) { cache.value = nil }
	public func sizeThatFits(proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) -> CGSize { _stackSize(_pdNode(subviews.map { $0.node }), proposal) }
	public func placeSubviews(in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) {
		_pdNode(subviews.map { _ReportNode($0) }).place(bounds.origin, bounds.size, _Prop(w: proposal.width, h: proposal.height), _Ctx())
	}
	public func spacing(subviews: Subviews, cache: inout Cache) -> ViewSpacing { subviews.reduce(ViewSpacing.zero) { $0.union($1.spacing) } }
	public func explicitAlignment(of guide: HorizontalAlignment, in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) -> CGFloat? { nil }
	public func explicitAlignment(of guide: VerticalAlignment, in bounds: CGRect, proposal: ProposedViewSize, subviews: Subviews, cache: inout Cache) -> CGFloat? { nil }
}

// layoutValue(key:value:): the value rides on the node the layout reads its subviews from
final class _LayoutValueNode: _Wrap {
	override var forwardsStack: Bool { true }
	let values: [ObjectIdentifier: Any]
	init(_ c: _Node, _ v: [ObjectIdentifier: Any]) { values = v; super.init(c) }
}

struct _LayoutValueModifier<K: LayoutValueKey>: ViewModifier, _PDNodeModifier {
	let value: K.Value
	func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		let c = child(env)
		var values = (c as? _LayoutValueNode)?.values ?? [:]
		values[ObjectIdentifier(K.self)] = value
		return _LayoutValueNode(c, values)
	}
}

extension View {
	public func layoutValue<K: LayoutValueKey>(key: K.Type, value: K.Value) -> some View {
		modifier(_LayoutValueModifier<K>(value: value))
	}
}
