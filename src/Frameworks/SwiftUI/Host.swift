// Host.swift - NSHostingView draws a view tree into an AppKit view, App and WindowGroup open windows for one
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import AppKit
@_implementationOnly import _PDSwiftUIShims

// one layer-backed view per window: the tree is laid out for the view's bounds and its draw list replayed through CoreGraphics
@frozen public struct NSHostingSizingOptions: OptionSet, Sendable {
	public let rawValue: Int
	public init(rawValue: Int) { self.rawValue = rawValue }
	public static let minSize = NSHostingSizingOptions(rawValue: 1 << 0)
	public static let intrinsicContentSize = NSHostingSizingOptions(rawValue: 1 << 1)
	public static let maxSize = NSHostingSizingOptions(rawValue: 1 << 2)
	public static let preferredContentSize = NSHostingSizingOptions(rawValue: 1 << 4)
	public static let standardBounds: NSHostingSizingOptions = [.minSize, .intrinsicContentSize, .maxSize]
}

@frozen public struct NSHostingSceneBridgingOptions: OptionSet, Sendable {
	public let rawValue: Int
	public init(rawValue: Int) { self.rawValue = rawValue }
	public static let title = NSHostingSceneBridgingOptions(rawValue: 1 << 0)
	public static let toolbars = NSHostingSceneBridgingOptions(rawValue: 1 << 1)
	public static let all: NSHostingSceneBridgingOptions = [.title, .toolbars]
}

open class NSHostingView<Content: View>: NSView {
	open var rootView: Content { didSet { node = nil; needsDisplay = true; invalidateIntrinsicContentSize() } }
	open var sizingOptions: NSHostingSizingOptions = .standardBounds
	open var safeAreaRegions: SafeAreaRegions = .all
	var node: _Node?
	var ops: [_Op] = []
	var laidOutFor: CGSize = CGSize(width: -1, height: -1)
	var grewFor: CGSize = CGSize(width: -1, height: -1)
	public var colorScheme: ColorScheme = .light
	let runtime = _Runtime()
	var controlHost: PDControlHost?
	var lastSpecs: [_ControlSpec] = []
	var hits: [_HitRegion] = []
	var scrolls: [_ScrollRegion] = []
	var drags: [_DragRegion] = []
	var drag: _DragRegion?
	var dragStart = CGPoint(x: 0, y: 0)

	public init(rootView: Content) {
		self.rootView = rootView
		super.init(frame: NSRect(origin: .zero, size: .zero))
		runtime.onUpdate = { [weak self] in self?.invalidateLayout() }
	}

	// the tree changed under a view that reads state: lay it out again and draw it
	func invalidateLayout() {
		laidOutFor = CGSize(width: -1, height: -1)
		layoutTree()
		needsDisplay = true
		invalidateIntrinsicContentSize()
	}

	// Auto Layout sizes the view to the ideal size of its tree, as on macOS
	open override var intrinsicContentSize: NSSize {
		guard sizingOptions.contains(.intrinsicContentSize) else { return NSSize(width: -1, height: -1) }
		return idealSize
	}

	public required init?(coder: NSCoder) { fatalError("init(coder:) is not supported") }

	public override var isFlipped: Bool { true }

	public override func setFrameSize(_ newSize: NSSize) {
		super.setFrameSize(newSize)
		laidOutFor = CGSize(width: -1, height: -1)
		needsDisplay = true
	}

	var idealSize: CGSize {
		let n = node ?? _makeNode(rootView, environment)
		node = n
		return n.size(_Prop(w: nil, h: nil))
	}

	open func sizeThatFits(in size: CGSize) -> CGSize {
		let n = node ?? _makeNode(rootView, environment)
		node = n
		let w: CGFloat? = size.width.isFinite ? size.width : nil
		let h: CGFloat? = size.height.isFinite ? size.height : nil
		_containers = [CGSize(width: w ?? 0, height: h ?? 0)]
		return n.size(_Prop(w: w, h: h))
	}

	var environment: EnvironmentValues { var e = EnvironmentValues(); e.colorScheme = colorScheme; e.runtime = runtime; return e }

	// sizes and places the tree for the current bounds, which also runs what the tree reports through preferences
	public func layoutTree() {
		let size = bounds.size
		if node == nil { node = _makeNode(rootView, environment); runtime.sweep(); laidOutFor = CGSize(width: -1, height: -1) }
		if laidOutFor == size { return }
		let n = node!
		growWindowToMinimum(n)
		let p = _Prop(size)
		_containers = [size]
		let s = n.size(p)
		let ctx = _Ctx()
		n.place(CGPoint(x: (size.width - s.width) / 2, y: (size.height - s.height) / 2), s, p, ctx)
		ops = ctx.ops
		hits = ctx.hits
		drags = ctx.drags
		scrolls = ctx.scrolls
		syncControls(ctx.controls)
		laidOutFor = size
	}

	// the minimum size of the tree holds the window open, as the min-size constraints do on macOS: a scroll view takes up the height
	func growWindowToMinimum(_ n: _Node) {
		guard sizingOptions.contains(.minSize), window != nil else { return }
		let minimum = n.size(_Prop(w: 0, h: 0))
		// once per minimum, and on the next turn, when the views around this one are in place
		if grewFor == minimum { return }
		grewFor = minimum
		DispatchQueue.main.async { [weak self] in self?.growWindow(to: minimum) }
	}

	func growWindow(to minimum: CGSize) {
		guard let window, let content = window.contentView else { return }
		var inScrollView = false
		var v = superview
		while let s = v { if s is NSScrollView { inScrollView = true; break }; v = s.superview }
		let have = content.frame.size
		let dw = max(0, minimum.width - have.width)
		let dh = inScrollView ? 0 : max(0, minimum.height - have.height)
		if dw < 0.5 && dh < 0.5 { return }
		var f = window.frame
		f.size.width += dw
		f.size.height += dh
		f.origin.y -= dh
		window.setFrame(f, display: true)
	}

	// the view as drawn, saved as a PNG: the probe tools compare these with the Mac's
	public func _snapshotPNG(path: String) -> Bool { PDSnapshotPNG(self, path) }

	// the AppKit controls of the tree, made once and moved and updated as the tree changes
	func syncControls(_ specs: [_ControlSpec]) {
		lastSpecs = specs.sorted { ($0.frame.minY, $0.frame.minX) < ($1.frame.minY, $1.frame.minX) }
		let host = controlHost ?? PDControlHost(view: self)!
		controlHost = host
		host.setPointer({ [weak self] phase, x, y, clicks in self?.pointer(Int(phase), CGPoint(x: x, y: y), Int(clicks)) }, scroll: { [weak self] x, y, dy in self?.scroll(CGPoint(x: x, y: y), dy) })
		host.begin()
		for s in specs {
			if s.hidden { continue }
			if let clip = s.clip, !_intersects(clip, s.frame) { continue }
			switch s.kind {
			case 4:
				let titles = s.items.map { strdup($0.0)! }
				defer { for t in titles { free(t) } }
				var cstrs: [UnsafePointer<CChar>?] = titles.map { UnsafePointer($0) }
				s.title.withCString { t in cstrs.withUnsafeMutableBufferPointer { b in
					host.menuKey(s.key, title: t, items: b.baseAddress, count: s.items.count, frame: s.frame, enabled: s.enabled, select: { i in if i >= 0 && i < s.items.count { s.items[i].1() } })
				} }
			case 6: host.embedKey(s.key, view: s.nsview!, frame: s.frame)
			case 5: s.text.withCString { t in host.editorKey(s.key, text: t, frame: s.frame, enabled: s.enabled, change: { s.textAction?(String(cString: $0!)) }) }
			case 0: s.title.withCString { host.buttonKey(s.key, title: $0, frame: s.frame, enabled: s.enabled, action: { s.action?() }) }
			case 1: host.checkboxKey(s.key, on: s.on, frame: s.frame, enabled: s.enabled, action: { s.boolAction?($0) })
			case 2:
				s.text.withCString { t in s.placeholder.withCString { ph in
					host.textKey(s.key, text: t, placeholder: ph, frame: s.frame, enabled: s.enabled, change: { s.textAction?(String(cString: $0!)) }, submit: { s.submit?() })
				} }
			default: host.sliderKey(s.key, value: s.value, min: s.min, max: s.max, frame: s.frame, enabled: s.enabled, change: { s.numAction?($0) })
			}
		}
		host.end()
	}

	// a click on something that is not a control: the topmost region under it takes it
	func pointer(_ phase: Int, _ p: CGPoint, _ clicks: Int) {
		switch phase {
		case 0:
			var taken = false
			for h in hits.reversed() where _contains(h.rect, p) && (h.count == 0 || h.count == clicks) { h.action(); taken = true; break }
			_ = taken
			drag = drags.last { _contains($0.rect, p) }
			dragStart = p
			drag?.changed(_DragValue(location: p, startLocation: p, translation: .zero))
		case 1:
			if let d = drag { d.changed(_DragValue(location: p, startLocation: dragStart, translation: CGSize(width: p.x - dragStart.x, height: p.y - dragStart.y))) }
		default:
			if let d = drag { d.ended(_DragValue(location: p, startLocation: dragStart, translation: CGSize(width: p.x - dragStart.x, height: p.y - dragStart.y))) }
			drag = nil
		}
	}

	func scroll(_ p: CGPoint, _ dy: Double) {
		for r in scrolls.reversed() where _contains(r.rect, p) {
			let maxOff = max(0, r.contentHeight - r.rect.height)
			let cur = runtime.scroll[r.id] ?? 0
			runtime.scroll[r.id] = min(max(0, cur - CGFloat(dy) * 12), maxOff)
			invalidateLayout()
			return
		}
	}

	public override func viewDidMoveToWindow() {
		super.viewDidMoveToWindow()
		layoutTree()
	}

	public override func draw(_ dirtyRect: NSRect) {
		layoutTree()
		guard let ctx = NSGraphicsContext.current?.graphicsPort else { return }
		_replay(ops, ctx)
	}
}

func _replay(_ ops: [_Op], _ ctx: AnyObject) {
	for op in ops {
		switch op {
		case .save: PDCtxSave(ctx)
		case .restore: PDCtxRestore(ctx)
		case .alpha(let a): PDCtxAlpha(ctx, a)
		case .clipRect(let r): PDCtxClipRect(ctx, Double(r.minX), Double(r.minY), Double(r.width), Double(r.height))
		case .clipPath(let el): el.withUnsafeBufferPointer { PDCtxClipPath(ctx, $0.baseAddress, $0.count / 7) }
		case .fillRect(let r, let c): PDCtxFillRect(ctx, Double(r.minX), Double(r.minY), Double(r.width), Double(r.height), c.r, c.g, c.b, c.a)
		case .fillPath(let el, let c, let eo): el.withUnsafeBufferPointer { PDCtxFillPath(ctx, $0.baseAddress, $0.count / 7, c.r, c.g, c.b, c.a, eo ? 1 : 0) }
		case .strokePath(let el, let c, let w): el.withUnsafeBufferPointer { PDCtxStrokePath(ctx, $0.baseAddress, $0.count / 7, w, c.r, c.g, c.b, c.a) }
		case .text(let l, let o, let bw):
			l.pd.draw(in: ctx, x: Double(o.x), y: Double(o.y), boxWidth: Double(bw), width: l.width, limit: l.limit, truncation: l.truncation, spacing: l.spacing, minScale: l.minScale, alignment: l.align)
		case .image(let i, let r):
			(i as? NSImage)?.draw(in: r, from: .zero, operation: NSCompositingOperation(rawValue: 2), fraction: 1, respectFlipped: true, hints: [:])
		}
	}
}

// scenes and apps

public protocol Scene {
	associatedtype Body: Scene
	@SceneBuilder var body: Self.Body { get }
	static func _makeScene(scene: _GraphValue<Self>, inputs: _SceneInputs) -> _SceneOutputs
}

extension Never: Scene {}

@resultBuilder
public struct SceneBuilder {
	public static func buildBlock<Content: Scene>(_ content: Content) -> Content { content }
	public static func buildBlock<each C: Scene>(_ c: repeat each C) -> TupleScene<(repeat each C)> { TupleScene((repeat each c)) }
}

public struct TupleScene<T>: Scene {
	var value: T
	init(_ v: T) { value = v }
	public var body: Never { fatalError() }
}

struct _WindowSpec {
	var menus: [_MenuSpec] = []
	var title: String
	var make: () -> NSView
	var fitting: () -> CGSize
}

protocol _PDScene {
	func _windows() -> [_WindowSpec]
}

func _windows<S: Scene>(_ s: S) -> [_WindowSpec] {
	if let p = s as? _PDScene { return p._windows() }
	if let t = s as? _PDSceneTuple { return t._all() }
	return _windows(s.body)
}

protocol _PDSceneTuple { func _all() -> [_WindowSpec] }
extension TupleScene: _PDSceneTuple {
	func _all() -> [_WindowSpec] {
		Mirror(reflecting: value).children.flatMap { c -> [_WindowSpec] in (c.value as? any Scene).map { _anyWindows($0) } ?? [] }
	}
}
func _anyWindows(_ s: any Scene) -> [_WindowSpec] { _windows(s) }

public struct WindowGroup<Content: View>: Scene, _PDScene {
	let title: String
	let content: () -> Content
	public init(_ title: String? = nil, @ViewBuilder content: @escaping () -> Content) { self.title = title ?? ""; self.content = content }
	public init(id: String, @ViewBuilder content: @escaping () -> Content) { title = ""; self.content = content }
	public var body: Never { fatalError() }
	func _windows() -> [_WindowSpec] {
		let c = content
		return [_WindowSpec(title: title, make: { NSHostingView(rootView: c()) }, fitting: { NSHostingView(rootView: c()).idealSize })]
	}
}

public struct Settings<Content: View>: Scene {
	public init(@ViewBuilder content: () -> Content) {}
	public var body: Never { fatalError() }
}

// the settings window opens from the menu, not with the app, so it makes no window here
extension Settings: _PDScene {
	func _windows() -> [_WindowSpec] { [] }
}

public protocol App {
	associatedtype Body: Scene
	@SceneBuilder var body: Self.Body { get }
	init()
}

extension App {
	public static func main() {
		let app = Self()
		_runApp(_windows(app.body))
	}
}

func _runApp(_ specs: [_WindowSpec]) {
	let nsapp = NSApplication.shared
	var keep: [AnyObject] = []
	for (i, spec) in specs.enumerated() {
		let fit = spec.fitting()
		let size = CGSize(width: max(fit.width, 200), height: max(fit.height, 100))
		let window = NSWindow(contentRect: NSRect(origin: CGPoint(x: 100 + 30 * CGFloat(i), y: 100), size: size), styleMask: [.titled, .closable, .resizable, .miniaturizable], backing: .buffered, defer: false)
		window.title = spec.title.isEmpty ? ProcessInfo.processInfo.processName : spec.title
		let view = spec.make()
		view.frame = NSRect(origin: .zero, size: size)
		window.contentView = view
		window.makeKeyAndOrderFront(nil)
		keep.append(window)
	}
	for spec in specs { for m in spec.menus { _installMenu(m) } }
	nsapp.activateIgnoringOtherApps(true)
	nsapp.run()
	_ = keep
}

func _installMenu(_ m: _MenuSpec) {
	var cs = m.items.map { strdup($0.0)! }
	var ks = m.items.map { strdup($0.1)! }
	defer { for p in cs + ks { free(p) } }
	let c = cs.map { UnsafePointer($0) as UnsafePointer<CChar>? }
	let k = ks.map { UnsafePointer($0) as UnsafePointer<CChar>? }
	m.title.withCString { t in
		c.withUnsafeBufferPointer { cb in k.withUnsafeBufferPointer { kb in
			PDMenuInstall(t, cb.baseAddress, kb.baseAddress, m.items.count, { i in if i >= 0 && i < m.items.count { m.items[i].2() } })
		} }
	}
	_ = cs.count; cs = []; ks = []
}
