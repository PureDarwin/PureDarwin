// Navigation2.swift - NavigationSplitView, NavigationStack and links, sheets and alerts, toolbars, menus and commands
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

func _asNode(_ kids: [_Node], _ axis: Axis = .horizontal) -> _Node {
	kids.count == 1 ? kids[0] : (kids.isEmpty ? _EmptyNode() : _StackNode(axis: axis, kids: kids, spacing: 8, alignment: .center, lazy: false))
}

func _sepColor(_ env: EnvironmentValues) -> _RGBA {
	env.colorScheme == .dark ? _RGBA(r: 1, g: 1, b: 1, a: 0.12) : _RGBA(r: 0, g: 0, b: 0, a: 0.12)
}

func _grow(_ n: _Node, _ a: Alignment = .topLeading) -> _Node { _FlexFrameNode(n, nil, nil, .infinity, nil, nil, .infinity, a) }

// NavigationSplitView

public enum NavigationSplitViewVisibility: Sendable { case automatic, all, doubleColumn, detailOnly }

public struct NavigationSplitView<Sidebar: View, Content: View, Detail: View>: View, _PDPrimitive {
	let sidebar: Sidebar
	let content: Content?
	let detail: Detail
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var cols: [_Node] = []
		let tint: _RGBA = env.colorScheme == .dark ? _RGBA(r: 0.17, g: 0.17, b: 0.18, a: 1) : _RGBA(r: 0.95, g: 0.95, b: 0.96, a: 1)
		func column(_ view: any View, _ tag: Int, _ width: CGFloat) -> _Node {
			let n = _asNode(_makeNodes(view, env.tag(tag)), .vertical)
			let framed = _FrameNode(_grow(n), width, nil, .topLeading)
			return _FillNode(framed, tint)
		}
		cols.append(column(sidebar, 0, 220))
		cols.append(_FrameNode(_ColorNode(_sepColor(env)), 1, nil, .center))
		if let content {
			cols.append(column(content, 1, 260))
			cols.append(_FrameNode(_ColorNode(_sepColor(env)), 1, nil, .center))
		}
		cols.append(_grow(_asNode(_makeNodes(detail, env.tag(2)), .vertical), .center))
		return [_StackNode(axis: .horizontal, kids: cols, spacing: 0, alignment: .center, lazy: true)]
	}
}

extension NavigationSplitView where Content == EmptyView {
	public init(@ViewBuilder sidebar: () -> Sidebar, @ViewBuilder detail: () -> Detail) { self.sidebar = sidebar(); content = nil; self.detail = detail() }
	public init(columnVisibility: Binding<NavigationSplitViewVisibility>, @ViewBuilder sidebar: () -> Sidebar, @ViewBuilder detail: () -> Detail) { self.sidebar = sidebar(); content = nil; self.detail = detail() }
}

extension NavigationSplitView {
	public init(@ViewBuilder sidebar: () -> Sidebar, @ViewBuilder content: () -> Content, @ViewBuilder detail: () -> Detail) { self.sidebar = sidebar(); self.content = content(); self.detail = detail() }
}

extension View {
	public func navigationSplitViewColumnWidth(_ width: CGFloat) -> some View { self }
	public func navigationSplitViewColumnWidth(min: CGFloat? = nil, ideal: CGFloat, max: CGFloat? = nil) -> some View { self }
	public func navigationSplitViewStyle<S>(_ style: S) -> some View { self }
}

// NavigationStack

final class _NavModel {
	var stack: [AnyView] = []
	var destinations: [ObjectIdentifier: (Any) -> AnyView] = [:]
	weak var owner: _ViewNode?
	var title = ""
	func push(_ v: AnyView) { stack.append(v); owner?.runtime?.markDirty(owner) }
	func pop() { if !stack.isEmpty { stack.removeLast(); owner?.runtime?.markDirty(owner) } }
}

public struct NavigationPath { var count = 0; public init() {} }

// generic over the path's data and the root, as on the Mac
public struct NavigationStack<Data, Root: View>: View, _PDPrimitive {
	let root: Root
	init(_ root: Root) { self.root = root }
	public init(@ViewBuilder root: () -> Root) where Data == NavigationPath { self.init(root()) }
	public init(path: Binding<NavigationPath>, @ViewBuilder root: () -> Root) where Data == NavigationPath { self.init(root()) }
	public init(path: Binding<Data>, @ViewBuilder root: () -> Root) where Data: MutableCollection, Data: RandomAccessCollection, Data: RangeReplaceableCollection, Data.Element: Hashable { self.init(root()) }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let key = _StateKey(identity: env.identity, ordinal: 9000)
		let model: _NavModel
		if let m = env.runtime?.states[key] as? _NavModel { model = m } else { model = _NavModel(); env.runtime?.states[key] = model }
		model.owner = env.viewNode
		var e = env.tag(model.stack.count)
		e.navigator = model
		e.navTitle = _TitleBox()
		let top: [_Node] = model.stack.last.map { _makeNodes($0, e) } ?? _makeNodes(root, e)
		var kids: [_Node] = []
		if !model.stack.isEmpty {
			var bar = _ControlSpec(); bar.key = env.tag(77).identity; bar.title = "Back"
			bar.action = { model.pop() }
			bar.enabled = true
			let back = _ControlNode(bar) { _ in _controlSize(0, "Back") }
			let title = _makeNodes(Text(e.navTitle?.title ?? "").bold(), e.tag(78))
			let barNode = _StackNode(axis: .horizontal, kids: [back, _SpacerNode(nil)] + title + [_SpacerNode(nil), _FrameNode(_EmptyNode(), 60, nil, .center)], spacing: 8, alignment: .center, lazy: false)
			kids.append(_PaddingNode(barNode, 6, 10, 6, 10))
			kids.append(_FrameNode(_ColorNode(_sepColor(env)), nil, 1, .center))
		}
		kids.append(_grow(_asNode(top, .vertical)))
		return [_StackNode(axis: .vertical, kids: kids, spacing: 0, alignment: .center, lazy: true)]
	}
}

final class _TitleBox { var title = "" }

public struct NavigationLink<Label: View>: View, _PDPrimitive {
	let label: Label
	let action: (_NavModel?) -> Void
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let model = env.navigator
		let kids = _makeNodes(label, env.tag(0))
		let node = _HitNode(_asNode(kids), { [action] in action(model) })
		return [node]
	}
}

extension NavigationLink {
	public init<D: View>(destination: D, @ViewBuilder label: () -> Label) { self.label = label(); action = { $0?.push(AnyView(destination)) } }
	public init<V: Hashable>(value: V?, @ViewBuilder label: () -> Label) {
		self.label = label()
		action = { m in if let value, let make = m?.destinations[ObjectIdentifier(V.self)] { m?.push(make(value)) } }
	}
}

extension NavigationLink where Label == Text {
	public init<D: View>(_ title: LocalizedStringKey, destination: D) { self.init(destination: destination) { Text(title) } }
	public init<V: Hashable>(_ title: LocalizedStringKey, value: V?) { self.init(value: value) { Text(title) } }
	@_disfavoredOverload
	public init<S: StringProtocol, D: View>(_ title: S, destination: D) { self.init(destination: destination) { Text(title) } }
}

extension View {
	public func navigationDestination<D: Hashable, C: View>(for data: D.Type, @ViewBuilder destination: @escaping (D) -> C) -> some View {
		_mod { env, child in
			env.navigator?.destinations[ObjectIdentifier(D.self)] = { AnyView(destination($0 as! D)) }
			return child(env)
		}
	}
	public func navigationTitle(_ title: String) -> some View {
		_mod { env, child in env.navTitle?.title = title; return child(env) }
	}
	public func navigationTitle(_ title: LocalizedStringKey) -> some View { navigationTitle(title.string) }
}

// sheets and alerts: a panel over a dimmed copy of the view, the view under it stops answering

final class _ModalNode: _Wrap {
	let panel: _Node
	let dim: _RGBA
	init(_ base: _Node, _ panel: _Node, dim: _RGBA) { self.panel = panel; self.dim = dim; super.init(base) }
	override var forwardsStack: Bool { true }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let hitStart = c.hits.count, ctrlStart = 0
		child.place(o, s, p, c)
		c.hits.removeSubrange(hitStart...)
		for i in ctrlStart..<c.controls.count { c.controls[i].hidden = true }
		let rect = CGRect(origin: o, size: s)
		c.ops.append(.fillRect(rect, dim))
		c.hits.append(_HitRegion(rect: rect, action: {}))
		let pp = _Prop(w: max(0, s.width - 40), h: max(0, s.height - 40))
		let ps = panel.size(pp)
		panel.place(CGPoint(x: o.x + (s.width - ps.width) / 2, y: o.y + (s.height - ps.height) / 3), ps, pp, c)
	}
}

public struct DismissAction {
	let action: () -> Void
	public func callAsFunction() { action() }
}

func _panel(_ content: _Node, _ env: EnvironmentValues, width: CGFloat? = nil) -> _Node {
	let bg: _RGBA = env.colorScheme == .dark ? _RGBA(r: 0.2, g: 0.2, b: 0.21, a: 1) : _RGBA(r: 0.97, g: 0.97, b: 0.97, a: 1)
	var inner: _Node = _PaddingNode(content, 20, 20, 20, 20)
	if let width { inner = _FrameNode(inner, width, nil, .center) }
	let stroke = _ShapeNode(path: { r in var p = Path(); p.addRoundedRect(in: r, cornerRadius: 10); return p.encoded() }, fill: nil, stroke: _sepColor(env).scaled(2), lineWidth: 1, evenOdd: false)
	return _BackgroundNode(_FillNode(inner, bg, radius: 10), stroke, .center, over: true)
}

extension View {
	// onDismiss runs however the sheet goes away: its dismiss action, or the binding set to false
	public func sheet<C: View>(isPresented: Binding<Bool>, onDismiss: (() -> Void)? = nil, @ViewBuilder content: @escaping () -> C) -> some View {
		_mod { env, child in
			let base = child(env)
			guard isPresented.wrappedValue else { return base }
			var e = env.tag(31)
			e.dismiss = DismissAction { isPresented.wrappedValue = false }
			let node = _asNode(_makeNodes(content(), e), .vertical)
			return _ModalNode(base, _panel(node, env, width: 360), dim: _RGBA(r: 0, g: 0, b: 0, a: 0.25))
		}
		._lifecycle(file: "sheet", line: 0, watching: isPresented.wrappedValue, initial: false) { old, new in
			if old == true && !new { onDismiss?() }
		}
	}
	public func sheet<Item: Identifiable, C: View>(item: Binding<Item?>, onDismiss: (() -> Void)? = nil, @ViewBuilder content: @escaping (Item) -> C) -> some View {
		sheet(isPresented: Binding(get: { item.wrappedValue != nil }, set: { if !$0 { item.wrappedValue = nil } }), onDismiss: onDismiss) {
			if let i = item.wrappedValue { content(i) }
		}
	}
	public func alert<A: View, M: View>(_ title: LocalizedStringKey, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A, @ViewBuilder message: () -> M) -> some View {
		let acts = actions(), msg = message()
		return _mod { env, child in
			let base = child(env)
			guard isPresented.wrappedValue else { return base }
			var e = env.tag(32)
			e.buttonPressed = { isPresented.wrappedValue = false }
			let head = _makeNodes(Text(title).font(.headline), e.tag(0))
			let body = _makeNodes(msg, e.tag(1))
			var buttons = _makeNodes(acts, e.tag(2))
			if buttons.isEmpty { buttons = _makeNodes(Button("OK") {}, e.tag(3)) }
			let col = _StackNode(axis: .vertical, kids: head + body + [_StackNode(axis: .horizontal, kids: buttons, spacing: 8, alignment: .center, lazy: false)], spacing: 10, alignment: .center, lazy: false)
			return _ModalNode(base, _panel(col, env, width: 300), dim: _RGBA(r: 0, g: 0, b: 0, a: 0.25))
		}
	}
	public func alert<A: View>(_ title: LocalizedStringKey, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A) -> some View {
		alert(title, isPresented: isPresented, actions: actions) { EmptyView() }
	}
	public func confirmationDialog<A: View>(_ title: LocalizedStringKey, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic, @ViewBuilder actions: () -> A) -> some View {
		alert(title, isPresented: isPresented, actions: actions) { EmptyView() }
	}
}

public enum Visibility: Sendable { case automatic, visible, hidden }

extension EnvironmentValues {
	public var dismiss: DismissAction {
		get { _dismiss ?? DismissAction(action: {}) }
		set { _dismiss = newValue }
	}
}

// toolbars: an inline bar above the content, the placements decide the side

// 41 bytes, as on the Mac
public struct ToolbarItemPlacement: Hashable, Sendable {
	let id: Int
	let pad: (UInt64, UInt64, UInt64, UInt64, UInt8) = (0, 0, 0, 0, 0)
	init(id: Int) { self.id = id }
	public static func == (a: ToolbarItemPlacement, b: ToolbarItemPlacement) -> Bool { a.id == b.id }
	public func hash(into h: inout Hasher) { h.combine(id) }
	public static let automatic = ToolbarItemPlacement(id: 0)
	public static let principal = ToolbarItemPlacement(id: 1)
	public static let navigation = ToolbarItemPlacement(id: 2)
	public static let primaryAction = ToolbarItemPlacement(id: 3)
	public static let secondaryAction = ToolbarItemPlacement(id: 4)
	public static let status = ToolbarItemPlacement(id: 5)
	public static let confirmationAction = ToolbarItemPlacement(id: 6)
	public static let cancellationAction = ToolbarItemPlacement(id: 7)
	public static let destructiveAction = ToolbarItemPlacement(id: 8)
	public static let navigationBarLeading = ToolbarItemPlacement(id: 2)
	public static let navigationBarTrailing = ToolbarItemPlacement(id: 3)
	var leading: Bool { id == 2 || id == 7 }
	var center: Bool { id == 1 || id == 5 }
}

@MainActor @preconcurrency public protocol ToolbarContent {
	associatedtype Body: ToolbarContent
	@ToolbarContentBuilder var body: Body { get }
	static func _makeToolbar(content: _GraphValue<Self>, inputs: _ToolbarInputs) -> _ToolbarOutputs
	static func _makeContent(content: _GraphValue<Self>, inputs: _GraphInputs, resolved: inout _ToolbarItemList)
}

extension Never: ToolbarContent {}

protocol _PDToolbar {
	func _items(_ env: EnvironmentValues) -> [(ToolbarItemPlacement, [_Node])]
}

// the items of a toolbar content value, the ones of its body when it is a content type of the app
@MainActor
func _toolbarItems(_ c: any ToolbarContent, _ env: EnvironmentValues) -> [(ToolbarItemPlacement, [_Node])] {
	if let p = c as? _PDToolbar { return p._items(env) }
	return _toolbarItems(c.body, env)
}

public struct ToolbarItem<ID, Content: View>: ToolbarContent, _PDToolbar {
	public var body: Never { fatalError() }
	let placement: ToolbarItemPlacement
	let content: Content
	var flags: (Bool, Bool, Bool) = (false, false, false)
	public init(placement: ToolbarItemPlacement = .automatic, @ViewBuilder content: () -> Content) { self.placement = placement; self.content = content() }
	func _items(_ env: EnvironmentValues) -> [(ToolbarItemPlacement, [_Node])] { [(placement, _makeNodes(content, env))] }
}

extension ToolbarItem where ID == Void {
	public init(id: String = "", placement: ToolbarItemPlacement = .automatic, @ViewBuilder content: () -> Content) { self.placement = placement; self.content = content() }
}

public struct ToolbarItemGroup<Content: View>: ToolbarContent, _PDToolbar {
	public var body: Never { fatalError() }
	let placement: ToolbarItemPlacement
	let content: Content
	public init(placement: ToolbarItemPlacement = .automatic, @ViewBuilder content: () -> Content) { self.placement = placement; self.content = content() }
	func _items(_ env: EnvironmentValues) -> [(ToolbarItemPlacement, [_Node])] { [(placement, _makeNodes(content, env))] }
}

public struct _ToolbarTuple<T>: ToolbarContent, _PDToolbar {
	let value: T
	public var body: Never { fatalError() }
	func _items(_ env: EnvironmentValues) -> [(ToolbarItemPlacement, [_Node])] {
		var out: [(ToolbarItemPlacement, [_Node])] = []
		var i = 0
		for c in Mirror(reflecting: value).children { if let t = c.value as? any ToolbarContent { out += MainActor.assumeIsolated { _toolbarItems(t, env.tag(i)) } }; i += 1 }
		return out
	}
}

@resultBuilder
public struct ToolbarContentBuilder {
	public static func buildBlock() -> _ToolbarTuple<()> { _ToolbarTuple(value: ()) }
	public static func buildBlock<C: ToolbarContent>(_ c: C) -> C { c }
	public static func buildBlock<each C: ToolbarContent>(_ c: repeat each C) -> _ToolbarTuple<(repeat each C)> { _ToolbarTuple(value: (repeat each c)) }
}

extension View {
	public func toolbar<C: ToolbarContent>(@ToolbarContentBuilder content: () -> C) -> some View {
		let tb = content()
		return _mod { env, child in
			let base = child(env)
			let items = MainActor.assumeIsolated { _toolbarItems(tb, env.tag(40)) }
			let lead = items.filter { $0.0.leading }.flatMap { $0.1 }
			let mid = items.filter { $0.0.center }.flatMap { $0.1 }
			let trail = items.filter { !$0.0.leading && !$0.0.center }.flatMap { $0.1 }
			if lead.isEmpty && mid.isEmpty && trail.isEmpty { return base }
			let bar = _StackNode(axis: .horizontal, kids: lead + [_SpacerNode(nil)] + mid + [_SpacerNode(nil)] + trail, spacing: 8, alignment: .center, lazy: false)
			let tint: _RGBA = env.colorScheme == .dark ? _RGBA(r: 0.2, g: 0.2, b: 0.21, a: 1) : _RGBA(r: 0.93, g: 0.93, b: 0.94, a: 1)
			let barBox = _FillNode(_PaddingNode(bar, 6, 10, 6, 10), tint)
			return _StackNode(axis: .vertical, kids: [barBox, _FrameNode(_ColorNode(_sepColor(env)), nil, 1, .center), _grow(base)], spacing: 0, alignment: .center, lazy: true)
		}
	}
}

// Menu: a pull down button whose items are the buttons of its content

public struct Menu<Label: View, Content: View>: View, _PDPrimitive {
	var title: String
	let content: Content
	var labelText: ((EnvironmentValues) -> String)?
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var spec = _ControlSpec()
		spec.key = env.identity
		spec.kind = 4
		let title = labelText?(env) ?? self.title
		spec.title = title
		spec.enabled = env.isEnabledForControls
		for n in _makeNodes(content, env.tag(0)).flatMap({ $0.flat() }) {
			if let c = n as? _ControlNode, c.spec.kind == 0 { spec.items.append((c.spec.title, c.spec.action ?? {})) }
			else if n is _DividerNode { spec.items.append(("-", {})) }
		}
		let size = _controlSize(0, title)
		return [_ControlNode(spec) { _ in CGSize(width: size.width + 18, height: size.height) }]
	}
}

extension Menu {
	public init(@ViewBuilder content: () -> Content, @ViewBuilder label: () -> Label) {
		let l = label()
		self.title = ""
		self.content = content()
		self.labelText = { env in _makeNodes(l, env).flatMap { $0.flat() }.map { Picker<Text, Int, EmptyView>.text(of: $0) }.joined() }
	}
}

extension Menu where Label == Text {
	public init(_ title: LocalizedStringKey, @ViewBuilder content: () -> Content) { self.title = title.string; self.content = content() }
	@_disfavoredOverload
	public init<S: StringProtocol>(_ title: S, @ViewBuilder content: () -> Content) { self.title = String(title); self.content = content() }
}

// TextEditor

public struct TextEditor: View, _PDPrimitive {
	let text: Binding<String>
	public init(text: Binding<String>) { self.text = text }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var spec = _ControlSpec()
		spec.key = env.identity
		spec.kind = 5
		spec.text = text.wrappedValue
		spec.enabled = env.isEnabledForControls
		let b = text
		spec.textAction = { b.wrappedValue = $0 }
		return [_ControlNode(spec) { p in CGSize(width: p.w ?? 100, height: p.h ?? 100) }]
	}
}

public struct KeyEquivalent: Hashable, Sendable, ExpressibleByExtendedGraphemeClusterLiteral {
	let character: Character
	public init(_ c: Character) { character = c }
	public init(extendedGraphemeClusterLiteral c: Character) { character = c }
	public static let `return` = KeyEquivalent("\r")
	public static let escape = KeyEquivalent("\u{1b}")
	public static let delete = KeyEquivalent("\u{8}")
}

public struct EventModifiers: OptionSet, Sendable {
	public let rawValue: Int
	public init(rawValue: Int) { self.rawValue = rawValue }
	public static let shift = EventModifiers(rawValue: 1)
	public static let control = EventModifiers(rawValue: 2)
	public static let option = EventModifiers(rawValue: 4)
	public static let command = EventModifiers(rawValue: 8)
}

// commands: menus the window group puts in the menu bar

@MainActor @preconcurrency public protocol Commands {
	associatedtype Body: Commands
	@CommandsBuilder var body: Body { get }
}

extension Never: Commands {}

struct _MenuSpec { var title: String; var items: [(String, String, () -> Void)] }

protocol _PDCommands { func _menus() -> [_MenuSpec] }

// the menus of a commands value, the ones of its body when it is a commands type of the app
@MainActor
func _commandMenus(_ c: any Commands) -> [_MenuSpec] {
	if let p = c as? _PDCommands { return p._menus() }
	return _commandMenus(c.body)
}

public struct EmptyCommands: Commands, _PDCommands {
	public init() {}
	public var body: Never { fatalError() }
	func _menus() -> [_MenuSpec] { [] }
}

public struct CommandMenu<Content: View>: Commands, _PDCommands {
	let name: String
	let content: Content
	public var body: Never { fatalError() }
	public init(_ name: String, @ViewBuilder content: () -> Content) { self.name = name; self.content = content() }
	public init(_ name: LocalizedStringKey, @ViewBuilder content: () -> Content) { self.name = name.string; self.content = content() }
	func _menus() -> [_MenuSpec] {
		var items: [(String, String, () -> Void)] = []
		for n in _makeNodes(content, EnvironmentValues()).flatMap({ $0.flat() }) {
			if let c = n as? _ControlNode, c.spec.kind == 0 { items.append((c.spec.title, c.spec.shortcut, c.spec.action ?? {})) }
			else if n is _DividerNode { items.append(("-", "", {})) }
		}
		return [_MenuSpec(title: name, items: items)]
	}
}

public struct CommandGroupPlacement: Sendable {
	let id: Int
	let menu: String
	public static let appInfo = CommandGroupPlacement(id: 1, menu: "App")
	public static let appSettings = CommandGroupPlacement(id: 2, menu: "App")
	public static let systemServices = CommandGroupPlacement(id: 3, menu: "App")
	public static let appVisibility = CommandGroupPlacement(id: 4, menu: "App")
	public static let appTermination = CommandGroupPlacement(id: 5, menu: "App")
	public static let newItem = CommandGroupPlacement(id: 10, menu: "File")
	public static let saveItem = CommandGroupPlacement(id: 11, menu: "File")
	public static let importExport = CommandGroupPlacement(id: 12, menu: "File")
	public static let printItem = CommandGroupPlacement(id: 13, menu: "File")
	public static let undoRedo = CommandGroupPlacement(id: 20, menu: "Edit")
	public static let pasteboard = CommandGroupPlacement(id: 21, menu: "Edit")
	public static let textEditing = CommandGroupPlacement(id: 22, menu: "Edit")
	public static let textFormatting = CommandGroupPlacement(id: 23, menu: "Format")
	public static let toolbar = CommandGroupPlacement(id: 30, menu: "View")
	public static let sidebar = CommandGroupPlacement(id: 31, menu: "View")
	public static let windowSize = CommandGroupPlacement(id: 40, menu: "Window")
	public static let windowList = CommandGroupPlacement(id: 41, menu: "Window")
	public static let windowArrangement = CommandGroupPlacement(id: 42, menu: "Window")
	public static let help = CommandGroupPlacement(id: 50, menu: "Help")
}

public struct CommandGroup<Content: View>: Commands, _PDCommands {
	let content: Content
	let menu: String
	public var body: Never { fatalError() }
	public init(after: CommandGroupPlacement, @ViewBuilder addition: () -> Content) { content = addition(); menu = after.menu }
	public init(before: CommandGroupPlacement, @ViewBuilder addition: () -> Content) { content = addition(); menu = before.menu }
	public init(replacing: CommandGroupPlacement, @ViewBuilder addition: () -> Content) { content = addition(); menu = replacing.menu }
	func _menus() -> [_MenuSpec] { CommandMenu(menu, content: { content })._menus() }
}

public struct _CommandsTuple<T>: Commands, _PDCommands {
	let value: T
	public var body: Never { fatalError() }
	func _menus() -> [_MenuSpec] {
		MainActor.assumeIsolated { Mirror(reflecting: value).children.flatMap { c -> [_MenuSpec] in (c.value as? any Commands).map { _commandMenus($0) } ?? [] } }
	}
}

public struct _ConditionalCommands<T: Commands, F: Commands>: Commands, _PDCommands {
	let first: T?
	let second: F?
	public var body: Never { fatalError() }
	func _menus() -> [_MenuSpec] {
		MainActor.assumeIsolated { if let f = first { return _commandMenus(f) }; if let s = second { return _commandMenus(s) }; return [] }
	}
}

@resultBuilder
public struct CommandsBuilder {
	public static func buildBlock() -> EmptyCommands { EmptyCommands() }
	public static func buildBlock<C: Commands>(_ c: C) -> C { c }
	public static func buildBlock<each C: Commands>(_ c: repeat each C) -> _CommandsTuple<(repeat each C)> { _CommandsTuple(value: (repeat each c)) }
	public static func buildEither<T: Commands, F: Commands>(first c: T) -> _ConditionalCommands<T, F> { _ConditionalCommands(first: c, second: nil) }
	public static func buildEither<T: Commands, F: Commands>(second c: F) -> _ConditionalCommands<T, F> { _ConditionalCommands(first: nil, second: c) }
	public static func buildOptional<C: Commands>(_ c: C?) -> _ConditionalCommands<C, EmptyCommands> { _ConditionalCommands(first: c, second: nil) }
}

extension View {
	public func keyboardShortcut(_ key: KeyEquivalent, modifiers: EventModifiers = .command) -> some View {
		_envMod { $0.shortcut = (modifiers.contains(.command) ? "cmd+" : "") + (modifiers.contains(.shift) ? "shift+" : "") + String(key.character) }
	}
}

extension Scene {
	public func commands<C: Commands>(@CommandsBuilder content: () -> C) -> some Scene { _CommandScene(base: self, commands: content()) }
}

struct _CommandScene<S: Scene, C: Commands>: Scene, _PDScene {
	let base: S
	let commands: C
	var body: Never { fatalError() }
	func _windows() -> [_WindowSpec] {
		var w = _anyWindows(base)
		if var f = w.first {
			// groups that name the same menu make one menu, a separator between them
			var merged: [_MenuSpec] = []
			for m in MainActor.assumeIsolated({ _commandMenus(commands) }) {
				if let i = merged.firstIndex(where: { $0.title == m.title }) { merged[i].items += [("-", "", {})] + m.items }
				else { merged.append(m) }
			}
			f.menus += merged
			w[0] = f
		}
		return w
	}
}

// MARK: - scroll positions, phases and anchors (macOS 15)

extension ScrollPosition {
	public init<ID: Hashable & Sendable>(idType: ID.Type) { self.init() }
	public mutating func scrollTo(x: CGFloat) { isPositionedByUser = false }
	public mutating func scrollTo(y: CGFloat) { isPositionedByUser = false }
	public mutating func scrollTo(point: CGPoint) { isPositionedByUser = false }
	public mutating func scrollTo(edge: Edge) { isPositionedByUser = false }
	public mutating func scrollTo<ID: Hashable & Sendable>(id: ID, anchor: UnitPoint? = nil) { isPositionedByUser = false }
}

public enum ScrollPhase: Equatable, Sendable {
	case idle, tracking, interacting, decelerating, animating
	public var isScrolling: Bool { self != .idle }
}

public struct ScrollPhaseChangeContext {
	var storage: (ScrollGeometry, UInt64, UInt64, Bool) = (ScrollGeometry(), 0, 0, false)
	public var geometry: ScrollGeometry { ScrollGeometry() }
	public var velocity: CGVector? { nil }
}

public struct ScrollAnchorRole: Hashable, Sendable {
	let raw: UInt8
	public static var alignment: ScrollAnchorRole { ScrollAnchorRole(raw: 2) }
	public static var initialOffset: ScrollAnchorRole { ScrollAnchorRole(raw: 0) }
	public static var sizeChanges: ScrollAnchorRole { ScrollAnchorRole(raw: 1) }
}

extension ViewAlignedScrollTargetBehavior {
	public struct LimitBehavior: Sendable {
		let raw: UInt8
		public static var automatic: LimitBehavior { LimitBehavior(raw: 0) }
		public static var always: LimitBehavior { LimitBehavior(raw: 1) }
		public static var never: LimitBehavior { LimitBehavior(raw: 3) }
	}
	public init(limitBehavior: LimitBehavior) { limit = limitBehavior.raw }
}

extension View {
	public func onScrollPhaseChange(_ action: @escaping (ScrollPhase, ScrollPhase, ScrollPhaseChangeContext) -> Void) -> some View { self }
	public func defaultScrollAnchor(_ anchor: UnitPoint?) -> some View { self }
	public func defaultScrollAnchor(_ anchor: UnitPoint?, for role: ScrollAnchorRole) -> some View { self }
}

extension GeometryProxy {
	public func frame(in space: CoordinateSpace) -> CGRect {
		switch space {
		case .local, ._reserved: return CGRect(origin: .zero, size: size)
		case .global: return CGRect(origin: origin, size: size)
		case .named(let n):
			let base = spaces[n] ?? .zero
			return CGRect(x: origin.x - base.x, y: origin.y - base.y, width: size.width, height: size.height)
		}
	}
	public func bounds(of space: NamedCoordinateSpace) -> CGRect? {
		guard let base = spaces[space.name] else { return nil }
		return CGRect(x: base.x - origin.x, y: base.y - origin.y, width: size.width, height: size.height)
	}
}

extension CoordinateSpaceProtocol where Self == NamedCoordinateSpace {
	public static var scrollView: NamedCoordinateSpace { NamedCoordinateSpace(name: AnyHashable("_PDScrollView")) }
	public static func scrollView(axis: Axis) -> NamedCoordinateSpace { NamedCoordinateSpace(name: AnyHashable("_PDScrollView")) }
}
