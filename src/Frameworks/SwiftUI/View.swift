// View.swift - the View protocol, ViewBuilder, ModifiedContent and the container views that only group content
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

@MainActor @preconcurrency public protocol View {
	// requirement order is witness table order: keep Apple's
	associatedtype Body: View
	static func _makeView(view: _GraphValue<Self>, inputs: _ViewInputs) -> _ViewOutputs
	static func _makeViewList(view: _GraphValue<Self>, inputs: _ViewListInputs) -> _ViewListOutputs
	static func _viewListCount(inputs: _ViewListCountInputs) -> Int?
	@ViewBuilder var body: Self.Body { get }
}

extension Never: View {
	public typealias Body = Never
	public var body: Never { fatalError("Never has no body") }
}

// views that make layout nodes themselves instead of having a body
protocol _PDPrimitive {
	func _nodes(_ env: EnvironmentValues) -> [_Node]
}

func _makeNodes<V: View>(_ v: V, _ env: EnvironmentValues) -> [_Node] {
	if let p = v as? _PDPrimitive { return p._nodes(env) }
	return _makeUserNodes(v, env)
}

func _makeNode<V: View>(_ v: V, _ env: EnvironmentValues) -> _Node {
	let n = _makeNodes(v, env)
	if n.count == 1 { return n[0] }
	if n.isEmpty { return _EmptyNode() }
	return _ZStackNode(n, .center)
}

@resultBuilder
public struct ViewBuilder {
	public static func buildBlock() -> EmptyView { EmptyView() }
	public static func buildBlock<Content: View>(_ content: Content) -> Content { content }
	public static func buildBlock<each C: View>(_ c: repeat each C) -> TupleView<(repeat each C)> { TupleView((repeat each c)) }
	public static func buildExpression<Content: View>(_ content: Content) -> Content { content }
	public static func buildIf<Content: View>(_ content: Content?) -> Content? { content }
	public static func buildEither<T: View, F: View>(first: T) -> _ConditionalContent<T, F> { _ConditionalContent(storage: .trueContent(first)) }
	public static func buildEither<T: View, F: View>(second: F) -> _ConditionalContent<T, F> { _ConditionalContent(storage: .falseContent(second)) }
	public static func buildLimitedAvailability<Content: View>(_ content: Content) -> AnyView { AnyView(content) }
}

@frozen public struct EmptyView: View, _PDPrimitive {
	public init() {}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { [] }
}

@frozen public struct TupleView<T>: View, _PDPrimitive {
	public var value: T
	public init(_ value: T) { self.value = value }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var out: [_Node] = []
		var i = 0
		for child in Mirror(reflecting: value).children {
			if let v = child.value as? any View { out.append(contentsOf: _anyNodes(v, env.tag(i))) }
			i += 1
		}
		return out
	}
}

func _anyNodes(_ v: any View, _ env: EnvironmentValues) -> [_Node] { _makeNodes(v, env) }

@frozen public struct _ConditionalContent<TrueContent, FalseContent> {
	@frozen @usableFromInline enum Storage { case trueContent(TrueContent), falseContent(FalseContent) }
	@usableFromInline let storage: Storage
}

extension _ConditionalContent: View, _PDPrimitive where TrueContent: View, FalseContent: View {
	@usableFromInline init(storage: Storage) { self.storage = storage }
	public typealias Body = Never
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		switch storage {
		case .trueContent(let v): return _makeNodes(v, env.tag(1))
		case .falseContent(let v): return _makeNodes(v, env.tag(2))
		}
	}
}

extension Optional: View where Wrapped: View {
	public typealias Body = Never
	public var body: Never { fatalError() }
}

extension Optional: _PDPrimitive where Wrapped: View {
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		if let v = self { return _makeNodes(v, env.tag(3)) }
		return []
	}
}

@frozen public struct Group<Content> {
	@usableFromInline let content: Content
}

extension Group: View, _PDPrimitive where Content: View {
	public init(@ViewBuilder content: () -> Content) { self.content = content() }
	public typealias Body = Never
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(content, env) }
}

@frozen public struct AnyView: View, _PDPrimitive {
	@usableFromInline final class _Storage { let make: (EnvironmentValues) -> [_Node]; init(_ f: @escaping (EnvironmentValues) -> [_Node]) { make = f } }
	@usableFromInline let storage: _Storage
	var make: (EnvironmentValues) -> [_Node] { storage.make }
	public init<V: View>(_ view: V) { storage = _Storage { _makeNodes(view, $0) } }
	public init<V: View>(erasing view: V) { storage = _Storage { _makeNodes(view, $0) } }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { make(env) }
}

public struct ForEach<Data: RandomAccessCollection, ID: Hashable, Content> {
	public var data: Data
	let idKey: (Data.Element) -> ID
	public var content: (Data.Element) -> Content
}

extension ForEach {
	@_silgen_name("$s7SwiftUI7ForEachVAAE6create_2id7contentACyxq_q0_Gx_s7KeyPathCy7ElementQzq_Gq0_AKctFZ")
	public static func create(_ data: Data, id: KeyPath<Data.Element, ID>, content: @escaping (Data.Element) -> Content) -> ForEach<Data, ID, Content> {
		ForEach(data: data, idKey: { $0[keyPath: id] }, content: content)
	}
}

extension ForEach where ID == Data.Element.ID, Data.Element: Identifiable {
	public static func create(_ data: Data, content: @escaping (Data.Element) -> Content) -> ForEach<Data, ID, Content> {
		ForEach(data: data, idKey: { $0.id }, content: content)
	}
}

extension ForEach where Data == Range<Int>, ID == Int {
	public static func create(_ data: Range<Int>, content: @escaping (Int) -> Content) -> ForEach<Data, ID, Content> {
		ForEach(data: data, idKey: { $0 }, content: content)
	}
}

extension ForEach: View, _PDPrimitive where Content: View {
	public init(_ data: Data, id: KeyPath<Data.Element, ID>, @ViewBuilder content: @escaping (Data.Element) -> Content) {
		self.data = data; idKey = { $0[keyPath: id] }; self.content = content
	}
	public typealias Body = Never
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var out: [_Node] = []
		for e in data {
			let ns = _makeNodes(content(e), env.tag(idKey(e).hashValue))
			if env.inList { out.append(_TagNode(ns.count == 1 ? ns[0] : _StackNode(axis: .horizontal, kids: ns, spacing: 8, alignment: .center, lazy: false), AnyHashable(idKey(e)))) }
			else { out.append(contentsOf: ns) }
		}
		return out
	}
}

extension ForEach where ID == Data.Element.ID, Content: View, Data.Element: Identifiable {
	public init(_ data: Data, @ViewBuilder content: @escaping (Data.Element) -> Content) {
		self.data = data; idKey = { $0.id }; self.content = content
	}
}

extension ForEach where Data == Range<Int>, ID == Int, Content: View {
	public init(_ data: Range<Int>, @ViewBuilder content: @escaping (Int) -> Content) {
		self.data = data; idKey = { $0 }; self.content = content
	}
}

// modifiers

@MainActor @preconcurrency public protocol ViewModifier {
	associatedtype Body: View
	typealias Content = _ViewModifier_Content<Self>
	static func _makeView(modifier: _GraphValue<Self>, inputs: _ViewInputs, body: @escaping (_Graph, _ViewInputs) -> _ViewOutputs) -> _ViewOutputs
	static func _makeViewList(modifier: _GraphValue<Self>, inputs: _ViewListInputs, body: @escaping (_Graph, _ViewListInputs) -> _ViewListOutputs) -> _ViewListOutputs
	static func _viewListCount(inputs: _ViewListCountInputs, body: (_ViewListCountInputs) -> Int?) -> Int?
	@ViewBuilder func body(content: Self.Content) -> Self.Body
}

public struct _ViewModifier_Content<Modifier: ViewModifier>: View, _PDPrimitive {
	let make: (EnvironmentValues) -> [_Node]
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { make(env) }
}

// the modifiers of this module make their node directly
protocol _PDNodeModifier {
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node
}

@frozen public struct ModifiedContent<Content, Modifier> {
	public var content: Content
	public var modifier: Modifier
	public init(content: Content, modifier: Modifier) { self.content = content; self.modifier = modifier }
}

extension ModifiedContent: View, _PDPrimitive where Content: View, Modifier: ViewModifier {
	public typealias Body = Never
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		if let m = modifier as? _PDNodeModifier {
			// a modifier on a list of views applies to each of them, as on macOS
			var made: [_Node]?
			let make: (EnvironmentValues) -> [_Node] = { e in
				if let made { return made }
				let n = _makeNodes(content, e)
				made = n
				return n
			}
			let first = m._wrap(env) { make($0).first ?? _EmptyNode() }
			guard let all = made, all.count > 1 else { return [first] }
			return [first] + (1..<all.count).map { i in m._wrap(env) { make($0)[i] } }
		}
		let proxy = _ViewModifier_Content<Modifier>(make: { [content] e in _makeNodes(content, e) })
		var m = modifier
		_resolveEnvironment(&m, env)
		return _makeNodes(m.body(content: proxy), env)
	}
}

extension View {
	public func modifier<M>(_ modifier: M) -> ModifiedContent<Self, M> { ModifiedContent(content: self, modifier: modifier) }
}

struct _Mod<N: _PDNodeModifier>: ViewModifier, _PDNodeModifier {
	let m: N
	typealias Body = Never
	func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { m._wrap(env, child) }
}

struct _NodeMod: _PDNodeModifier {
	let f: (EnvironmentValues, (EnvironmentValues) -> _Node) -> _Node
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { f(env, child) }
}

extension View {
	func _mod(_ f: @escaping (EnvironmentValues, (EnvironmentValues) -> _Node) -> _Node) -> ModifiedContent<Self, _Mod<_NodeMod>> {
		ModifiedContent(content: self, modifier: _Mod(m: _NodeMod(f: f)))
	}
	func _envMod(_ set: @escaping (inout EnvironmentValues) -> Void) -> ModifiedContent<Self, _Mod<_NodeMod>> {
		_mod { env, child in var e = env; set(&e); return child(e) }
	}
}

// environment

public protocol EnvironmentKey {
	associatedtype Value
	static var defaultValue: Value { get }
	static func _valuesEqual(_ lhs: Value, _ rhs: Value) -> Bool
}

public enum ColorScheme: Hashable, CaseIterable, Sendable { case light, dark }

final class _EnvironmentStorage {
	var store: [ObjectIdentifier: Any]
	var identity: Int
	var runtime: _Runtime?
	var viewNode: _ViewNode?
	var onSubmit: (() -> Void)?
	var disabled: Bool
	var inList: Bool
	var navigator: _NavModel?
	var navTitle: _TitleBox?
	var _dismiss: DismissAction?
	var buttonPressed: (() -> Void)?
	var shortcut: String
	var colorScheme: ColorScheme
	var font: Font?
	var foreground: _ForegroundStyle?
	var lineLimit: Int?
	var lineSpacing: CGFloat
	var multilineTextAlignment: TextAlignment
	var truncationMode: Text.TruncationMode
	var minimumScaleFactor: CGFloat
	var fontWeight: Font.Weight?
	var italic: Bool
	var tracking: CGFloat
	var kerning: CGFloat
	var monospacedDigit: Bool
	init(store: [ObjectIdentifier: Any], identity: Int, runtime: _Runtime?, viewNode: _ViewNode?, onSubmit: (() -> Void)?, disabled: Bool, inList: Bool, navigator: _NavModel?, navTitle: _TitleBox?, _dismiss: DismissAction?, buttonPressed: (() -> Void)?, shortcut: String, colorScheme: ColorScheme, font: Font?, foreground: _ForegroundStyle?, lineLimit: Int?, lineSpacing: CGFloat, multilineTextAlignment: TextAlignment, truncationMode: Text.TruncationMode, minimumScaleFactor: CGFloat, fontWeight: Font.Weight?, italic: Bool, tracking: CGFloat, kerning: CGFloat, monospacedDigit: Bool) { self.store = store; self.identity = identity; self.runtime = runtime; self.viewNode = viewNode; self.onSubmit = onSubmit; self.disabled = disabled; self.inList = inList; self.navigator = navigator; self.navTitle = navTitle; self._dismiss = _dismiss; self.buttonPressed = buttonPressed; self.shortcut = shortcut; self.colorScheme = colorScheme; self.font = font; self.foreground = foreground; self.lineLimit = lineLimit; self.lineSpacing = lineSpacing; self.multilineTextAlignment = multilineTextAlignment; self.truncationMode = truncationMode; self.minimumScaleFactor = minimumScaleFactor; self.fontWeight = fontWeight; self.italic = italic; self.tracking = tracking; self.kerning = kerning; self.monospacedDigit = monospacedDigit }
	func copy() -> _EnvironmentStorage { _EnvironmentStorage(store: store, identity: identity, runtime: runtime, viewNode: viewNode, onSubmit: onSubmit, disabled: disabled, inList: inList, navigator: navigator, navTitle: navTitle, _dismiss: _dismiss, buttonPressed: buttonPressed, shortcut: shortcut, colorScheme: colorScheme, font: font, foreground: foreground, lineLimit: lineLimit, lineSpacing: lineSpacing, multilineTextAlignment: multilineTextAlignment, truncationMode: truncationMode, minimumScaleFactor: minimumScaleFactor, fontWeight: fontWeight, italic: italic, tracking: tracking, kerning: kerning, monospacedDigit: monospacedDigit) }
}
// two references as Apple's, and resilient like it: clients pass it by address
public struct EnvironmentValues {
	var _plist: _EnvironmentStorage
	var tracker: AnyObject? = nil
	var store: [ObjectIdentifier: Any] {
		get { _plist.store }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.store = newValue }
	}
	var identity: Int {
		get { _plist.identity }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.identity = newValue }
	}
	var runtime: _Runtime? {
		get { _plist.runtime }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.runtime = newValue }
	}
	var viewNode: _ViewNode? {
		get { _plist.viewNode }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.viewNode = newValue }
	}
	var onSubmit: (() -> Void)? {
		get { _plist.onSubmit }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.onSubmit = newValue }
	}
	var disabled: Bool {
		get { _plist.disabled }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.disabled = newValue }
	}
	var inList: Bool {
		get { _plist.inList }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.inList = newValue }
	}
	var navigator: _NavModel? {
		get { _plist.navigator }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.navigator = newValue }
	}
	var navTitle: _TitleBox? {
		get { _plist.navTitle }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.navTitle = newValue }
	}
	var _dismiss: DismissAction? {
		get { _plist._dismiss }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist._dismiss = newValue }
	}
	var buttonPressed: (() -> Void)? {
		get { _plist.buttonPressed }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.buttonPressed = newValue }
	}
	var shortcut: String {
		get { _plist.shortcut }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.shortcut = newValue }
	}
	public var colorScheme: ColorScheme {
		get { _plist.colorScheme }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.colorScheme = newValue }
	}
	public var font: Font? {
		get { _plist.font }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.font = newValue }
	}
	var foreground: _ForegroundStyle? {
		get { _plist.foreground }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.foreground = newValue }
	}
	public var lineLimit: Int? {
		get { _plist.lineLimit }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.lineLimit = newValue }
	}
	public var lineSpacing: CGFloat {
		get { _plist.lineSpacing }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.lineSpacing = newValue }
	}
	public var multilineTextAlignment: TextAlignment {
		get { _plist.multilineTextAlignment }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.multilineTextAlignment = newValue }
	}
	public var truncationMode: Text.TruncationMode {
		get { _plist.truncationMode }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.truncationMode = newValue }
	}
	public var minimumScaleFactor: CGFloat {
		get { _plist.minimumScaleFactor }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.minimumScaleFactor = newValue }
	}
	var fontWeight: Font.Weight? {
		get { _plist.fontWeight }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.fontWeight = newValue }
	}
	var italic: Bool {
		get { _plist.italic }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.italic = newValue }
	}
	var tracking: CGFloat {
		get { _plist.tracking }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.tracking = newValue }
	}
	var kerning: CGFloat {
		get { _plist.kerning }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.kerning = newValue }
	}
	var monospacedDigit: Bool {
		get { _plist.monospacedDigit }
		set { if !isKnownUniquelyReferenced(&_plist) { _plist = _plist.copy() }; _plist.monospacedDigit = newValue }
	}
	public init() { _plist = _EnvironmentStorage(store: [:], identity: 0, runtime: nil, viewNode: nil, onSubmit: nil, disabled: false, inList: false, navigator: nil, navTitle: nil, _dismiss: nil, buttonPressed: nil, shortcut: "", colorScheme: .light, font: nil, foreground: nil, lineLimit: nil, lineSpacing: 0, multilineTextAlignment: .leading, truncationMode: .tail, minimumScaleFactor: 1, fontWeight: nil, italic: false, tracking: 0, kerning: 0, monospacedDigit: false) }
	func tag(_ t: Int) -> EnvironmentValues { var e = self; var h = Hasher(); h.combine(identity); h.combine(t); e.identity = h.finalize(); return e }
	func pushing(_ id: ObjectIdentifier) -> EnvironmentValues { var e = self; var h = Hasher(); h.combine(identity); h.combine(id); e.identity = h.finalize(); return e }
	public subscript<K: EnvironmentKey>(key: K.Type) -> K.Value {
		get { (store[ObjectIdentifier(key)] as? K.Value) ?? K.defaultValue }
		set { store[ObjectIdentifier(key)] = newValue }
	}
}

extension View {
	public func environment<V>(_ keyPath: WritableKeyPath<EnvironmentValues, V>, _ value: V) -> some View {
		modifier(_EnvironmentKeyWritingModifier(keyPath: keyPath, value: value))
	}
}

extension ForEach {
	public init<C: MutableCollection & RandomAccessCollection>(_ data: Binding<C>, @ViewBuilder content: @escaping (Binding<C.Element>) -> Content) where Data == [C.Element], ID == C.Element.ID, C.Element: Identifiable {
		self.data = Array(data.wrappedValue)
		idKey = { $0.id }
		self.content = { e in
			content(Binding(
				get: { data.wrappedValue.first(where: { $0.id == e.id }) ?? e },
				set: { v in if let i = data.wrappedValue.firstIndex(where: { $0.id == e.id }) { data.wrappedValue[i] = v } }))
		}
	}
}
