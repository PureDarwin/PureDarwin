// Node.swift - the layout tree: nodes size themselves for a proposal, then place themselves and record what to draw
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

struct _Prop: Hashable {
	var w: CGFloat?
	var h: CGFloat?
	init(w: CGFloat?, h: CGFloat?) { self.w = w; self.h = h }
	init(_ s: CGSize) { w = s.width; h = s.height }
}

struct _RGBA: Equatable {
	var r: Double, g: Double, b: Double, a: Double
	func scaled(_ o: Double) -> _RGBA { _RGBA(r: r, g: g, b: b, a: a * o) }
}

enum _Op {
	case save
	case restore
	case alpha(Double)
	case clipRect(CGRect)
	case clipPath([Double])
	case fillRect(CGRect, _RGBA)
	case fillPath([Double], _RGBA, Bool)
	case strokePath([Double], _RGBA, Double)
	case text(_TextLayout, CGPoint, CGFloat)
	case image(AnyObject, CGRect)
}

struct _PrefBox {
	var value: Any
	var reduce: (Any, Any) -> Any
}

// what a placement pass collects: the draw list, the named coordinate spaces in scope and the preference values
final class _Ctx {
	var ops: [_Op] = []
	var spaces: [AnyHashable: CGPoint] = [:]
	var prefs: [[ObjectIdentifier: _PrefBox]] = [[:]]
	var depth = 0
	var controls: [_ControlSpec] = []
	var hits: [_HitRegion] = []
	var drags: [_DragRegion] = []
	var scrolls: [_ScrollRegion] = []
	var clip: CGRect?

	func addPref(_ id: ObjectIdentifier, _ box: _PrefBox) {
		let i = prefs.count - 1
		if let old = prefs[i][id] { prefs[i][id] = _PrefBox(value: box.reduce(old.value, box.value), reduce: box.reduce) } else { prefs[i][id] = box }
	}
}

enum _SpacingKind { case text, other, none }

class _Node {
	nonisolated(unsafe) static var gen = 0
	var memoGen = -1
	var memo: [_Prop: CGSize] = [:]
	var priority: Double { 0 }
	var spacingKind: _SpacingKind { .other }

	// the nodes this one stands for in a stack, which is itself unless it is a view that made several
	func flat() -> [_Node] { [self] }

	final func size(_ p: _Prop) -> CGSize {
		if memoGen != _Node.gen { memo = [:]; memoGen = _Node.gen }
		if let s = memo[p] { return s }
		let s = compute(p)
		memo[p] = s
		return s
	}
	func compute(_ p: _Prop) -> CGSize { .zero }
	func sizeInStack(_ axis: Axis, _ p: _Prop) -> CGSize { size(p) }
	func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {}
	func guideH(_ g: HorizontalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		switch g.id { case 0: return 0; case 1: return s.width / 2; default: return s.width }
	}
	func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		switch g.id { case 0: return 0; case 1: return s.height / 2; default: return s.height }
	}
}

func _clamp(_ v: CGFloat, _ lo: CGFloat?, _ hi: CGFloat?) -> CGFloat {
	var r = v
	if let lo { r = max(r, lo) }
	if let hi { r = min(r, hi) }
	return r
}

// the position of a child of size cs in a region of size s, so that the alignment guides coincide
func _alignedOrigin(_ o: CGPoint, _ s: CGSize, _ child: _Node, _ cs: CGSize, _ cp: _Prop, _ a: Alignment) -> CGPoint {
	let rx: CGFloat
	switch a.horizontal.id { case 0: rx = 0; case 1: rx = s.width / 2; default: rx = s.width }
	let ry: CGFloat
	switch a.vertical.id { case 0: ry = 0; case 1: ry = s.height / 2; case 2: ry = s.height; default: ry = s.height }
	return CGPoint(x: o.x + rx - child.guideH(a.horizontal, cs, cp), y: o.y + ry - child.guideV(a.vertical, cs, cp))
}

extension _Node {
	// the edges and centre of the node's own bounds
	func superGuideH(_ g: HorizontalAlignment, _ s: CGSize) -> CGFloat {
		switch g.id { case 0: return 0; case 1: return s.width / 2; default: return s.width }
	}
	func superGuideV(_ g: VerticalAlignment, _ s: CGSize) -> CGFloat {
		switch g.id { case 0: return 0; case 1: return s.height / 2; case 2: return s.height; default: return s.height }
	}
}

class _Wrap: _Node {
	let child: _Node
	init(_ c: _Node) { child = c }
	override var priority: Double { child.priority }
	override var spacingKind: _SpacingKind { child.spacingKind }
	override func compute(_ p: _Prop) -> CGSize { child.size(p) }
	var forwardsStack: Bool { false }
	override func sizeInStack(_ axis: Axis, _ p: _Prop) -> CGSize { forwardsStack ? child.sizeInStack(axis, p) : size(p) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) { child.place(o, s, p, c) }
	override func guideH(_ g: HorizontalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat { child.guideH(g, s, p) }
	override func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat { child.guideV(g, s, p) }
}

final class _EmptyNode: _Node {
	override var spacingKind: _SpacingKind { .none }
}

final class _PriorityNode: _Wrap {
	override var forwardsStack: Bool { true }
	let value: Double
	init(_ c: _Node, _ v: Double) { value = v; super.init(c) }
	override var priority: Double { value }
}

final class _PaddingNode: _Wrap {
	let t: CGFloat, l: CGFloat, b: CGFloat, r: CGFloat
	init(_ c: _Node, _ t: CGFloat, _ l: CGFloat, _ b: CGFloat, _ r: CGFloat) { self.t = t; self.l = l; self.b = b; self.r = r; super.init(c) }
	func inner(_ p: _Prop) -> _Prop { _Prop(w: p.w.map { $0 - l - r }, h: p.h.map { $0 - t - b }) }
	override func compute(_ p: _Prop) -> CGSize {
		let cs = child.size(inner(p))
		return CGSize(width: cs.width + l + r, height: cs.height + t + b)
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let cp = inner(p)
		child.place(CGPoint(x: o.x + l, y: o.y + t), child.size(cp), cp, c)
	}
	override func guideH(_ g: HorizontalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		superGuideH(g, s)
	}
	override func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		if g.id < 3 { return superGuideV(g, s) }
		let cp = inner(p); return child.guideV(g, child.size(cp), cp) + t
	}
}

final class _FrameNode: _Wrap {
	let width: CGFloat?, height: CGFloat?, alignment: Alignment
	init(_ c: _Node, _ w: CGFloat?, _ h: CGFloat?, _ a: Alignment) { width = w; height = h; alignment = a; super.init(c) }
	func inner(_ p: _Prop) -> _Prop { _Prop(w: width ?? p.w, h: height ?? p.h) }
	override func compute(_ p: _Prop) -> CGSize {
		let cs = child.size(inner(p))
		return CGSize(width: width ?? cs.width, height: height ?? cs.height)
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let cp = inner(p), cs = child.size(cp)
		child.place(_alignedOrigin(o, s, child, cs, cp, alignment), cs, cp, c)
	}
	func childOrigin(_ s: CGSize, _ p: _Prop) -> (CGPoint, CGSize, _Prop) {
		let cp = inner(p), cs = child.size(cp)
		return (_alignedOrigin(.zero, s, child, cs, cp, alignment), cs, cp)
	}
	override func guideH(_ g: HorizontalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat { superGuideH(g, s) }
	override func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		if g.id < 3 { return superGuideV(g, s) }
		let (o, cs, cp) = childOrigin(s, p); return o.y + child.guideV(g, cs, cp)
	}
}

final class _FlexFrameNode: _Wrap {
	let minW: CGFloat?, idealW: CGFloat?, maxW: CGFloat?, minH: CGFloat?, idealH: CGFloat?, maxH: CGFloat?, alignment: Alignment
	init(_ c: _Node, _ a: CGFloat?, _ b: CGFloat?, _ d: CGFloat?, _ e: CGFloat?, _ f: CGFloat?, _ g: CGFloat?, _ al: Alignment) {
		minW = a; idealW = b; maxW = d; minH = e; idealH = f; maxH = g; alignment = al; super.init(c)
	}
	func inner(_ p: _Prop) -> _Prop {
		_Prop(w: p.w.map { _clamp($0, minW, maxW) } ?? idealW, h: p.h.map { _clamp($0, minH, maxH) } ?? idealH)
	}
	func fit(_ v: CGFloat, _ proposed: CGFloat?, _ mn: CGFloat?, _ mx: CGFloat?) -> CGFloat {
		var r = v
		if let mx { r = max(r, min(proposed ?? r, mx)) }
		if let mn { r = max(r, mn) }
		if let mx { r = min(r, mx) }
		return r
	}
	override func compute(_ p: _Prop) -> CGSize {
		let cs = child.size(inner(p))
		return CGSize(width: fit(cs.width, p.w, minW, maxW), height: fit(cs.height, p.h, minH, maxH))
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let cp = inner(p), cs = child.size(cp)
		child.place(_alignedOrigin(o, s, child, cs, cp, alignment), cs, cp, c)
	}
	func childOrigin(_ s: CGSize, _ p: _Prop) -> (CGPoint, CGSize, _Prop) {
		let cp = inner(p), cs = child.size(cp)
		return (_alignedOrigin(.zero, s, child, cs, cp, alignment), cs, cp)
	}
	override func guideH(_ g: HorizontalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat { superGuideH(g, s) }
	override func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		if g.id < 3 { return superGuideV(g, s) }
		let (o, cs, cp) = childOrigin(s, p); return o.y + child.guideV(g, cs, cp)
	}
}

final class _FixedSizeNode: _Wrap {
	let h: Bool, v: Bool
	init(_ c: _Node, _ h: Bool, _ v: Bool) { self.h = h; self.v = v; super.init(c) }
	func inner(_ p: _Prop) -> _Prop { _Prop(w: h ? nil : p.w, h: v ? nil : p.h) }
	override func compute(_ p: _Prop) -> CGSize { child.size(inner(p)) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let cp = inner(p); child.place(o, child.size(cp), cp, c)
	}
	override func guideH(_ g: HorizontalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat { child.guideH(g, s, inner(p)) }
	override func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat { child.guideV(g, s, inner(p)) }
}

final class _OffsetNode: _Wrap {
	let dx: CGFloat, dy: CGFloat
	init(_ c: _Node, _ x: CGFloat, _ y: CGFloat) { dx = x; dy = y; super.init(c) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		child.place(CGPoint(x: o.x + dx, y: o.y + dy), s, p, c)
	}
}

final class _PositionNode: _Wrap {
	let x: CGFloat, y: CGFloat
	init(_ c: _Node, _ x: CGFloat, _ y: CGFloat) { self.x = x; self.y = y; super.init(c) }
	override func compute(_ p: _Prop) -> CGSize {
		let cs = child.size(p)
		return CGSize(width: p.w ?? cs.width, height: p.h ?? cs.height)
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let cs = child.size(p)
		child.place(CGPoint(x: o.x + x - cs.width / 2, y: o.y + y - cs.height / 2), cs, p, c)
	}
}

final class _AspectNode: _Wrap {
	let ratio: CGFloat?, fill: Bool
	init(_ c: _Node, _ r: CGFloat?, _ fill: Bool) { ratio = r; self.fill = fill; super.init(c) }
	func inner(_ p: _Prop) -> _Prop {
		let r: CGFloat
		if let ratio, ratio > 0 { r = ratio } else {
			let ideal = child.size(_Prop(w: nil, h: nil))
			r = ideal.height > 0 ? ideal.width / ideal.height : 1
		}
		switch (p.w, p.h) {
		case let (w?, h?):
			let fitW = min(w, h * r), fillW = max(w, h * r)
			let nw = fill ? fillW : fitW
			return _Prop(w: nw, h: nw / r)
		case let (w?, nil): return _Prop(w: w, h: w / r)
		case let (nil, h?): return _Prop(w: h * r, h: h)
		default: return p
		}
	}
	override func compute(_ p: _Prop) -> CGSize { child.size(inner(p)) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let cp = inner(p); child.place(o, child.size(cp), cp, c)
	}
}

final class _BackgroundNode: _Wrap {
	override var forwardsStack: Bool { true }
	let other: _Node, alignment: Alignment, over: Bool
	init(_ c: _Node, _ other: _Node, _ a: Alignment, over: Bool) { self.other = other; alignment = a; self.over = over; super.init(c) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let bp = _Prop(s)
		func other(_ c: _Ctx) {
			let bs = self.other.size(bp)
			self.other.place(_alignedOrigin(o, s, self.other, bs, bp, alignment), bs, bp, c)
		}
		if !over { other(c) }
		child.place(o, s, p, c)
		if over { other(c) }
	}
}

// draws its child with clipping, opacity or another state change around it
final class _StateNode: _Wrap {
	override var forwardsStack: Bool { true }
	let before: (CGRect) -> [_Op]
	init(_ c: _Node, _ b: @escaping (CGRect) -> [_Op]) { before = b; super.init(c) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		c.ops.append(.save)
		c.ops.append(contentsOf: before(CGRect(origin: o, size: s)))
		child.place(o, s, p, c)
		c.ops.append(.restore)
	}
}

final class _CoordSpaceNode: _Wrap {
	override var forwardsStack: Bool { true }
	let name: AnyHashable
	init(_ c: _Node, _ n: AnyHashable) { name = n; super.init(c) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let old = c.spaces[name]
		c.spaces[name] = o
		child.place(o, s, p, c)
		c.spaces[name] = old
	}
}

final class _PrefNode: _Wrap {
	override var forwardsStack: Bool { true }
	let id: ObjectIdentifier, box: _PrefBox
	init(_ c: _Node, _ id: ObjectIdentifier, _ b: _PrefBox) { self.id = id; box = b; super.init(c) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		child.place(o, s, p, c)
		c.addPref(id, box)
	}
}

final class _OnPrefNode: _Wrap {
	override var forwardsStack: Bool { true }
	let id: ObjectIdentifier, reduce: (Any, Any) -> Any, deflt: Any, call: (Any) -> Void
	init(_ c: _Node, _ id: ObjectIdentifier, _ r: @escaping (Any, Any) -> Any, _ d: Any, _ f: @escaping (Any) -> Void) { self.id = id; reduce = r; deflt = d; call = f; super.init(c) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		c.prefs.append([:])
		child.place(o, s, p, c)
		let scope = c.prefs.removeLast()
		call(scope[id]?.value ?? deflt)
		for (k, v) in scope { c.addPref(k, v) }
	}
}

// content that depends on the size it is given: the closure runs at placement
final class _DynamicNode: _Node {
	let make: (CGSize, CGPoint, [AnyHashable: CGPoint]) -> _Node
	let fallback: CGFloat
	let fillsProposal: Bool
	init(fallback: CGFloat = 10, _ m: @escaping (CGSize, CGPoint, [AnyHashable: CGPoint]) -> _Node) { make = m; self.fallback = fallback; fillsProposal = true }
	override func compute(_ p: _Prop) -> CGSize { CGSize(width: p.w ?? fallback, height: p.h ?? fallback) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let child = make(s, o, c.spaces)
		let cp = _Prop(s)
		child.place(o, child.size(cp), cp, c)
	}
}

final class _SpacerNode: _Node {
	let minLength: CGFloat?
	init(_ m: CGFloat?) { minLength = m }
	override var spacingKind: _SpacingKind { .none }
	override func compute(_ p: _Prop) -> CGSize { sizeInStack(.horizontal, p) }
	override func sizeInStack(_ axis: Axis, _ p: _Prop) -> CGSize {
		let m = minLength ?? 0
		if axis == .horizontal { return CGSize(width: max(m, p.w ?? m), height: 0) }
		return CGSize(width: 0, height: max(m, p.h ?? m))
	}
}

final class _ColorNode: _Node {
	let color: _RGBA
	init(_ c: _RGBA) { color = c }
	override func compute(_ p: _Prop) -> CGSize { CGSize(width: p.w ?? 10, height: p.h ?? 10) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		if color.a > 0 { c.ops.append(.fillRect(CGRect(origin: o, size: s), color)) }
	}
}

final class _DividerNode: _Node {
	let color: _RGBA
	init(_ c: _RGBA) { color = c }
	override func compute(_ p: _Prop) -> CGSize { sizeInStack(.vertical, p) }
	override func sizeInStack(_ axis: Axis, _ p: _Prop) -> CGSize {
		// the line runs across a vertical stack and down a horizontal one
		axis == .vertical ? CGSize(width: p.w ?? 10, height: 1) : CGSize(width: 1, height: p.h ?? 10)
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		c.ops.append(.fillRect(CGRect(origin: o, size: s), color))
	}
}

final class _ShapeNode: _Node {
	let path: (CGRect) -> [Double]
	let fill: _RGBA?
	let stroke: _RGBA?
	let lineWidth: Double
	let evenOdd: Bool
	init(path: @escaping (CGRect) -> [Double], fill: _RGBA?, stroke: _RGBA?, lineWidth: Double, evenOdd: Bool) {
		self.path = path; self.fill = fill; self.stroke = stroke; self.lineWidth = lineWidth; self.evenOdd = evenOdd
	}
	override func compute(_ p: _Prop) -> CGSize { CGSize(width: p.w ?? 10, height: p.h ?? 10) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let el = path(CGRect(origin: o, size: s))
		if let fill { c.ops.append(.fillPath(el, fill, evenOdd)) }
		if let stroke { c.ops.append(.strokePath(el, stroke, lineWidth)) }
	}
}

final class _TextNode: _Node {
	let layout: _TextLayout
	let alignment: Int
	init(_ l: _TextLayout, alignment: Int) { layout = l; self.alignment = alignment }
	override var spacingKind: _SpacingKind { .text }
	override func compute(_ p: _Prop) -> CGSize {
		let m = layout.measure(p.w.map { $0.isFinite ? $0 : -1 } ?? -1)
		return CGSize(width: m.width, height: m.height)
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		c.ops.append(.text(layout.sized(p.w.map { $0.isFinite ? $0 : -1 } ?? -1), o, s.width))
	}
	override func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		let m = layout.measure(p.w.map { $0.isFinite ? $0 : -1 } ?? -1)
		switch g.id {
		case 3: return m.firstBaseline
		case 4: return m.lastBaseline
		default: return super.guideV(g, s, p)
		}
	}
}

// stacks and layers

final class _StackNode: _Node {
	struct Plan { var sizes: [CGSize]; var props: [_Prop]; var main: [CGFloat]; var cross: [CGFloat]; var total: CGSize }
	let axis: Axis
	let spacing: CGFloat?
	let alignment: Alignment
	let lazy: Bool
	var plans: [_Prop: Plan] = [:]
	var plansGen = -1
	let rawKids: [_Node]
	var kids: [_Node] { rawKids.flatMap { $0.flat() } }

	init(axis: Axis, kids: [_Node], spacing: CGFloat?, alignment: Alignment, lazy: Bool) {
		self.axis = axis; rawKids = kids; self.spacing = spacing; self.alignment = alignment; self.lazy = lazy
	}

	func gap(_ i: Int, _ kids: [_Node]) -> CGFloat {
		let a = kids[i - 1], b = kids[i]
		if a.spacingKind == .none || b.spacingKind == .none { return 0 }
		if let spacing { return spacing }
		if axis == .vertical && a.spacingKind == .text && b.spacingKind == .text { return 0 }
		return 8
	}

	func plan(_ p: _Prop) -> Plan {
		if plansGen != _Node.gen { plans = [:]; plansGen = _Node.gen }
		if let pl = plans[p] { return pl }
		let kids = self.kids
		let horiz = axis == .horizontal
		let n = kids.count
		let mainP = horiz ? p.w : p.h
		let crossP = horiz ? p.h : p.w
		func prop(_ m: CGFloat?) -> _Prop { horiz ? _Prop(w: m, h: crossP) : _Prop(w: crossP, h: m) }
		func mainOf(_ s: CGSize) -> CGFloat { horiz ? s.width : s.height }
		func crossOf(_ s: CGSize) -> CGFloat { horiz ? s.height : s.width }
		var gaps = [CGFloat](repeating: 0, count: n)
		for i in 1..<max(n, 1) { gaps[i] = gap(i, kids) }
		let totalGap = gaps.reduce(0, +)
		var sizes = [CGSize](repeating: .zero, count: n)
		var props = [_Prop](repeating: prop(nil), count: n)
		if let mp = mainP {
			let flex: [CGFloat] = kids.map { k in
				let hi = mainOf(k.sizeInStack(axis, prop(.infinity))), lo = mainOf(k.sizeInStack(axis, prop(0)))
				return hi - lo
			}
			let order = (0..<n).sorted { a, b in
				if kids[a].priority != kids[b].priority { return kids[a].priority > kids[b].priority }
				if flex[a] != flex[b] { return flex[a] < flex[b] }
				return a < b
			}
			var remaining = mp - totalGap
			var left = n
			for i in order {
				let share = max(0, remaining) / CGFloat(left)
				props[i] = prop(share)
				sizes[i] = kids[i].sizeInStack(axis, props[i])
				remaining -= mainOf(sizes[i])
				left -= 1
			}
		} else {
			for i in 0..<n { sizes[i] = kids[i].sizeInStack(axis, props[i]) }
		}
		// main axis positions
		var mainPos = [CGFloat](repeating: 0, count: n)
		var x: CGFloat = 0
		for i in 0..<n { x += gaps[i]; mainPos[i] = x; x += mainOf(sizes[i]) }
		// cross axis positions on the alignment line
		var lo: CGFloat = 0, hi: CGFloat = 0
		var line = [CGFloat](repeating: 0, count: n)
		for i in 0..<n {
			let g: CGFloat = horiz ? kids[i].guideV(alignment.vertical, sizes[i], props[i]) : kids[i].guideH(alignment.horizontal, sizes[i], props[i])
			line[i] = -g
			lo = i == 0 ? -g : min(lo, -g)
			hi = i == 0 ? -g + crossOf(sizes[i]) : max(hi, -g + crossOf(sizes[i]))
		}
		var crossPos = line.map { $0 - lo }
		var crossTotal = n == 0 ? 0 : hi - lo
		if lazy, let cp = crossP, cp.isFinite, cp > crossTotal {
			let free = cp - crossTotal
			let shift: CGFloat
			switch horiz ? alignment.vertical.id : alignment.horizontal.id { case 0: shift = 0; case 2: shift = free; default: shift = free / 2 }
			crossPos = crossPos.map { $0 + shift }
			crossTotal = cp
		}
		let total = horiz ? CGSize(width: x, height: crossTotal) : CGSize(width: crossTotal, height: x)
		let pl = Plan(sizes: sizes, props: props, main: mainPos, cross: crossPos, total: total)
		plans[p] = pl
		return pl
	}

	override func compute(_ p: _Prop) -> CGSize { plan(p).total }

	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let pl = plan(p)
		let kids = self.kids
		let horiz = axis == .horizontal
		for i in 0..<kids.count {
			let org = horiz ? CGPoint(x: o.x + pl.main[i], y: o.y + pl.cross[i]) : CGPoint(x: o.x + pl.cross[i], y: o.y + pl.main[i])
			kids[i].place(org, pl.sizes[i], pl.props[i], c)
		}
	}
}

final class _ZStackNode: _Node {
	let kids: [_Node]
	let alignment: Alignment
	init(_ k: [_Node], _ a: Alignment) { kids = k; alignment = a }
	override var priority: Double { 0 }
	override func compute(_ p: _Prop) -> CGSize {
		var w: CGFloat = 0, h: CGFloat = 0
		for k in kids { let s = k.size(p); w = max(w, s.width); h = max(h, s.height) }
		return CGSize(width: w, height: h)
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		for k in kids {
			let ks = k.size(p)
			k.place(_alignedOrigin(o, s, k, ks, p, alignment), ks, p, c)
		}
	}
}

func _contains(_ r: CGRect, _ p: CGPoint) -> Bool { p.x >= r.minX && p.x < r.maxX && p.y >= r.minY && p.y < r.maxY }
func _intersects(_ a: CGRect, _ b: CGRect) -> Bool { a.minX < b.maxX && b.minX < a.maxX && a.minY < b.maxY && b.minY < a.maxY }
func _intersection(_ a: CGRect, _ b: CGRect) -> CGRect {
	let x0 = max(a.minX, b.minX), y0 = max(a.minY, b.minY), x1 = min(a.maxX, b.maxX), y1 = min(a.maxY, b.maxY)
	return x1 > x0 && y1 > y0 ? CGRect(x: x0, y: y0, width: x1 - x0, height: y1 - y0) : CGRect(x: x0, y: y0, width: 0, height: 0)
}

// sizes of the nearest scroll view or window, for containerRelativeFrame
nonisolated(unsafe) var _containers: [CGSize] = []

final class _ContainerFrameNode: _Wrap {
	let axes: Axis.Set, alignment: Alignment, length: (CGFloat, Axis) -> CGFloat
	init(_ c: _Node, _ axes: Axis.Set, _ a: Alignment, _ f: @escaping (CGFloat, Axis) -> CGFloat) { self.axes = axes; alignment = a; length = f; super.init(c) }
	func inner(_ p: _Prop) -> _Prop {
		let box = _containers.last
		let w = axes.contains(.horizontal) ? box.map { length($0.width, .horizontal) } ?? p.w : p.w
		let h = axes.contains(.vertical) ? box.map { length($0.height, .vertical) } ?? p.h : p.h
		return _Prop(w: w, h: h)
	}
	override func compute(_ p: _Prop) -> CGSize {
		let ip = inner(p), cs = child.size(ip)
		return CGSize(width: axes.contains(.horizontal) ? ip.w ?? cs.width : cs.width, height: axes.contains(.vertical) ? ip.h ?? cs.height : cs.height)
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let cp = inner(p), cs = child.size(cp)
		child.place(_alignedOrigin(o, s, child, cs, cp, alignment), cs, cp, c)
	}
}
