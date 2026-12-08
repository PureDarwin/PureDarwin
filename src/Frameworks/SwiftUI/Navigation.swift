// Navigation.swift - ScrollView, List, NavigationSplitView, NavigationStack, sheets, alerts, toolbars and menus
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

// taps and scrolling are the host view's: nodes register the regions they want, the topmost one at a point wins

struct _HitRegion {
	var rect: CGRect
	var action: () -> Void
	var count = 0
}

struct _DragRegion {
	var rect: CGRect
	var changed: (_DragValue) -> Void
	var ended: (_DragValue) -> Void
}

struct _DragValue {
	var location: CGPoint
	var startLocation: CGPoint
	var translation: CGSize
}

struct _ScrollRegion {
	var rect: CGRect
	var id: Int
	var contentHeight: CGFloat
	var contentWidth: CGFloat
	var runtime: _Runtime?
}

final class _HitNode: _Wrap {
	let action: () -> Void
	let count: Int
	init(_ c: _Node, _ a: @escaping () -> Void, count: Int = 0) { action = a; self.count = count; super.init(c) }
	override var forwardsStack: Bool { true }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		child.place(o, s, p, c)
		c.hits.append(_HitRegion(rect: CGRect(origin: o, size: s), action: action, count: count))
	}
}

// a node that is the tag of its content in a list
final class _TagNode: _Wrap {
	let tag: AnyHashable
	init(_ c: _Node, _ t: AnyHashable) { tag = t; super.init(c) }
	override var forwardsStack: Bool { true }
}

// a rectangle drawn under its child, as a list row's highlight
final class _FillNode: _Wrap {
	let color: _RGBA
	let radius: CGFloat
	init(_ c: _Node, _ color: _RGBA, radius: CGFloat = 0) { self.color = color; self.radius = radius; super.init(c) }
	override var forwardsStack: Bool { true }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		if color.a > 0 {
			if radius > 0 {
				var path = Path(); path.addRoundedRect(in: CGRect(origin: o, size: s), cornerRadius: radius)
				c.ops.append(.fillPath(path.encoded(), color, false))
			} else { c.ops.append(.fillRect(CGRect(origin: o, size: s), color)) }
		}
		child.place(o, s, p, c)
	}
}

final class _ScrollNode: _Node {
	let content: _Node
	let axis: Axis
	let id: Int
	weak var runtime: _Runtime?
	init(_ c: _Node, axis: Axis, id: Int, runtime: _Runtime?) { content = c; self.axis = axis; self.id = id; self.runtime = runtime }
	func inner(_ p: _Prop) -> _Prop { axis == .vertical ? _Prop(w: p.w, h: nil) : _Prop(w: nil, h: p.h) }
	override func compute(_ p: _Prop) -> CGSize {
		_containers.append(CGSize(width: p.w ?? _containers.last?.width ?? 0, height: p.h ?? _containers.last?.height ?? 0))
		defer { _containers.removeLast() }
		let cs = content.size(inner(p))
		return axis == .vertical ? CGSize(width: p.w ?? cs.width, height: p.h ?? cs.height) : CGSize(width: p.w ?? cs.width, height: p.h ?? cs.height)
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		_containers.append(s)
		defer { _containers.removeLast() }
		let ip = inner(_Prop(s))
		let cs = content.size(ip)
		let maxOff = axis == .vertical ? max(0, cs.height - s.height) : max(0, cs.width - s.width)
		let off = min(max(0, runtime?.scroll[id] ?? 0), maxOff)
		let rect = CGRect(origin: o, size: s)
		c.ops.append(.save)
		c.ops.append(.clipRect(rect))
		let saved = c.clip
		c.clip = saved.map { _intersection($0, rect) } ?? rect
		let origin = axis == .vertical ? CGPoint(x: o.x, y: o.y - off) : CGPoint(x: o.x - off, y: o.y)
		content.place(origin, cs, ip, c)
		c.clip = saved
		c.ops.append(.restore)
		c.scrolls.append(_ScrollRegion(rect: rect, id: id, contentHeight: axis == .vertical ? cs.height : cs.width, contentWidth: 0, runtime: runtime))
	}
}

public struct ScrollIndicatorVisibility: Hashable, Sendable {
	let raw: Int
	public static let automatic = ScrollIndicatorVisibility(raw: 0)
	public static let visible = ScrollIndicatorVisibility(raw: 1)
	public static let hidden = ScrollIndicatorVisibility(raw: 2)
	public static let never = ScrollIndicatorVisibility(raw: 3)
}

public struct ScrollView<Content: View>: View, _PDPrimitive {
	let axes: Axis.Set
	let content: Content
	public init(_ axes: Axis.Set = .vertical, showsIndicators: Bool = true, @ViewBuilder content: () -> Content) { self.axes = axes; self.content = content() }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let kids = _makeNodes(content, env.tag(0))
		let axis: Axis = axes.contains(.horizontal) && !axes.contains(.vertical) ? .horizontal : .vertical
		let inner: _Node = axis == .vertical
			? _StackNode(axis: .vertical, kids: kids, spacing: 0, alignment: .leading, lazy: true)
			: _StackNode(axis: .horizontal, kids: kids, spacing: 0, alignment: .center, lazy: false)
		return [_ScrollNode(inner, axis: axis, id: env.identity, runtime: env.runtime)]
	}
}

// List: rows in a scroll view, each a tap target that sets the selection

public struct List<SelectionValue: Hashable, Content: View>: View, _PDPrimitive {
	let content: Content
	let selection: Binding<SelectionValue?>?
	let multiple: Binding<Set<SelectionValue>>?
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var e = env.tag(0)
		e.inList = true
		let kids = _makeNodes(content, e)
		let rows = _listRows(kids, selection: selection, multiple: multiple, env: env)
		let col = _StackNode(axis: .vertical, kids: rows, spacing: 0, alignment: .leading, lazy: true)
		return [_ScrollNode(col, axis: .vertical, id: env.identity, runtime: env.runtime)]
	}
}

func _listRows<S: Hashable>(_ kids: [_Node], selection: Binding<S?>?, multiple: Binding<Set<S>>?, env: EnvironmentValues) -> [_Node] {
	let accent = Color.accentColor.resolve(env.colorScheme)
	let sep = env.colorScheme == .dark ? _RGBA(r: 1, g: 1, b: 1, a: 0.1) : _RGBA(r: 0, g: 0, b: 0, a: 0.08)
	var rows: [_Node] = []
	for k in kids.flatMap({ $0.flat() }) {
		var inner: _Node = k
		var tag: S?
		if let t = k as? _TagNode, let v = t.tag.base as? S { tag = v }
		let selected = tag.map { v in selection?.wrappedValue == v || (multiple?.wrappedValue.contains(v) ?? false) } ?? false
		inner = _PaddingNode(inner, 4, 10, 4, 10)
		inner = _FlexFrameNode(inner, nil, nil, .infinity, 24, nil, nil, .leading)
		if selected { inner = _FillNode(inner, accent.scaled(0.9), radius: 5) }
		if let tag {
			inner = _HitNode(inner) {
				if let selection { selection.wrappedValue = tag }
				else if let multiple { var s = multiple.wrappedValue; if s.contains(tag) { s.remove(tag) } else { s.insert(tag) }; multiple.wrappedValue = s }
			}
		}
		rows.append(inner)
		_ = sep
	}
	return rows
}

extension List where SelectionValue == Never {
	public init(@ViewBuilder content: () -> Content) { self.content = content(); selection = nil; multiple = nil }
}

extension List {
	public init(selection: Binding<SelectionValue?>?, @ViewBuilder content: () -> Content) { self.content = content(); self.selection = selection; multiple = nil }
	public init(selection: Binding<Set<SelectionValue>>?, @ViewBuilder content: () -> Content) { self.content = content(); self.selection = nil; multiple = selection }
	public init(selection: Binding<SelectionValue>, @ViewBuilder content: () -> Content) {
		self.content = content()
		self.selection = Binding(get: { selection.wrappedValue }, set: { if let v = $0 { selection.wrappedValue = v } })
		multiple = nil
	}
}

extension List where SelectionValue == Never {
	public init<Data: RandomAccessCollection, RowContent: View>(_ data: Data, @ViewBuilder rowContent: @escaping (Data.Element) -> RowContent) where Data.Element: Identifiable, Content == ForEach<Data, Data.Element.ID, RowContent> {
		self.init { ForEach(data, content: rowContent) }
	}
}

extension List {
	public init<Data: RandomAccessCollection, RowContent: View>(_ data: Data, selection: Binding<SelectionValue?>?, @ViewBuilder rowContent: @escaping (Data.Element) -> RowContent) where Data.Element: Identifiable, Content == ForEach<Data, Data.Element.ID, RowContent> {
		self.init(selection: selection) { ForEach(data, content: rowContent) }
	}
}


extension View {
	public func listSectionSeparator(_ visibility: Visibility, edges: VerticalEdge.Set = .all) -> some View { self }
	public func listRowSeparator(_ visibility: Visibility, edges: VerticalEdge.Set = .all) -> some View { self }
	public func listRowInsets(_ insets: EdgeInsets?) -> some View { self }
	public func tag<V: Hashable>(_ tag: V) -> some View { modifier(_TagTraitWritingModifier(tag: tag)) }
	public func onTapGesture(count: Int = 1, perform action: @escaping () -> Void) -> some View { _mod { env, child in _HitNode(child(env), action, count: count == 1 ? 0 : count) } }
	public func scrollIndicators(_ visibility: ScrollIndicatorVisibility, axes: Axis.Set = [.vertical, .horizontal]) -> some View { self }
}
