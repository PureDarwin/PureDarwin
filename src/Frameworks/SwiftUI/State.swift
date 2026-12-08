// State.swift - @State, @Binding, @Environment, the observable object wrappers and the update graph that re-renders what changed
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
@_spi(Reflection) import Swift
import Foundation
import Observation
import Combine

public protocol DynamicProperty {
	static func _makeProperty<V>(in buffer: inout _DynamicPropertyBuffer, container: _GraphValue<V>, fieldOffset: Int, inputs: inout _GraphInputs)
	static var _propertyBehaviors: UInt32 { get }
	mutating func update()
}

extension DynamicProperty {
	public mutating func update() {}
}

// what a view's dynamic properties are told when its body is about to run
struct _Binder {
	let env: EnvironmentValues
	let ordinal: Int
	var runtime: _Runtime? { env.runtime }
	var key: _StateKey { _StateKey(identity: env.identity, ordinal: ordinal) }
}

protocol _PDBindable {
	func _bind(_ b: _Binder)
}

struct _StateKey: Hashable {
	let identity: Int
	let ordinal: Int
}

// the nodes of user views, the unit that is re-rendered when something it read changes
final class _ViewNode: _Node {
	var children: [_Node] = []
	var inner: _Node = _EmptyNode()
	weak var parent: _ViewNode?
	var build: (() -> [_Node])?
	weak var runtime: _Runtime?
	var identity = 0

	deinit { runtime?.nodeGone(identity) }

	func set(_ kids: [_Node]) {
		children = kids
		inner = kids.count == 1 ? kids[0] : (kids.isEmpty ? _EmptyNode() : _ZStackNode(kids, .center))
	}
	override var priority: Double { inner.priority }
	override var spacingKind: _SpacingKind { inner.spacingKind }
	override func flat() -> [_Node] { children.flatMap { $0.flat() } }
	override func compute(_ p: _Prop) -> CGSize { inner.size(p) }
	override func sizeInStack(_ axis: Axis, _ p: _Prop) -> CGSize { inner.sizeInStack(axis, p) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) { inner.place(o, s, p, c) }
	override func guideH(_ g: HorizontalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat { inner.guideH(g, s, p) }
	override func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat { inner.guideV(g, s, p) }

	func isDescendant(of other: _ViewNode) -> Bool {
		var n = parent
		while let x = n { if x === other { return true }; n = x.parent }
		return false
	}
}

// the state of one hosting view: storage that outlives the views, and the set of nodes waiting to be rebuilt
public final class _Runtime {
	var states: [_StateKey: AnyObject] = [:]
	var dirty: [ObjectIdentifier: _ViewNode] = [:]
	var scheduled = false
	var scroll: [Int: CGFloat] = [:]
	var onUpdate: (() -> Void)?
	// how many nodes each view identity has, so the state of a view that is gone for good can be let go of
	var live: [Int: Int] = [:]
	var pending: Set<Int> = []
	// what lifecycle modifiers last saw, by the view identity and the place of the modifier in the source
	var seen: [String: Any] = [:]

	func nodeMade(_ id: Int) { live[id, default: 0] += 1 }
	func nodeGone(_ id: Int) { live[id, default: 1] -= 1; pending.insert(id) }

	// states belong to the views that made them: a view that left the tree and did not come back loses its state
	func sweep() {
		for id in pending where (live[id] ?? 0) <= 0 {
			live[id] = nil
			for k in states.keys where k.identity == id { states[k] = nil }
		}
		pending = []
	}

	func markDirty(_ n: _ViewNode?) {
		guard let n else { return }
		dirty[ObjectIdentifier(n)] = n
		if scheduled { return }
		scheduled = true
		DispatchQueue.main.async { [weak self] in self?.flush() }
	}

	// rebuilds the topmost dirty nodes, a node under another dirty node is made again by it
	func flush() {
		scheduled = false
		let nodes = Array(dirty.values)
		dirty = [:]
		var any = false
		for n in nodes where !nodes.contains(where: { $0 !== n && n.isDescendant(of: $0) }) {
			if let b = n.build { n.set(b()); any = true }
		}
		sweep()
		if any { _Node.gen += 1; onUpdate?() }
	}
}

func _evalBody<V: View>(_ v: V, _ env: EnvironmentValues, _ node: _ViewNode) -> [_Node] {
	var v = v
	_resolveEnvironment(&v, env)
	var out: [_Node] = []
	// representables have a Never body and render through _makeView
	let make = { V.Body.self == Never.self ? (_representableNodes(v, env) ?? _makeNodes(v.body, env)) : _makeNodes(v.body, env) }
	if let rt = env.runtime {
		withObservationTracking({ out = make() }, onChange: { [weak rt, weak node] in rt?.markDirty(node) })
	} else {
		out = make()
	}
	return out
}

func _bindProperties<V>(_ v: V, _ env: EnvironmentValues) {
	var i = 0
	for child in Mirror(reflecting: v).children {
		if let b = child.value as? _PDBindable { b._bind(_Binder(env: env, ordinal: i)) }
		i += 1
	}
}

func _makeUserNodes<V: View>(_ v: V, _ env: EnvironmentValues) -> [_Node] {
	let node = _ViewNode()
	var e = env.pushing(ObjectIdentifier(V.self))
	e.viewNode = node
	node.parent = env.viewNode
	node.runtime = env.runtime
	node.identity = e.identity
	env.runtime?.nodeMade(e.identity)
	node.build = { [unowned node] in
		_bindProperties(v, e)
		return _evalBody(v, e, node)
	}
	node.set(node.build!())
	return [node]
}

// State

final class _StateBox<Value> {
	var value: Value
	var target: _StateBox<Value>?
	weak var owner: _ViewNode?
	init(_ v: Value) { value = v }
	func get() -> Value { target?.get() ?? value }
	func set(_ v: Value) {
		if let t = target { t.set(v); return }
		value = v
		owner?.runtime?.markDirty(owner)
	}
}

@frozen
@propertyWrapper
public struct State<Value>: DynamicProperty {
	@usableFromInline var _value: Value
	@usableFromInline var _location: AnyLocation<Value>?

	public init(wrappedValue value: Value) {
		_value = value
		_location = AnyLocation(value)
	}
	public init(initialValue value: Value) {
		_value = value
		_location = AnyLocation(value)
	}
	public var wrappedValue: Value {
		get { _location?.get() ?? _value }
		nonmutating set { _location?.set(newValue) }
	}
	public var projectedValue: Binding<Value> {
		let loc = _location ?? AnyLocation(_value)
		return Binding(get: { loc.get() }, set: { loc.set($0) })
	}
}

extension State: _PDBindable {
	func _bind(_ b: _Binder) {
		guard let rt = b.runtime, let loc = _location else { return }
		if let existing = rt.states[b.key] as? AnyLocation<Value> {
			if existing !== loc { loc.target = existing }
			existing.owner = b.env.viewNode
		} else {
			rt.states[b.key] = loc
			loc.owner = b.env.viewNode
		}
	}
}

extension State where Value: ExpressibleByNilLiteral {
	public init() { self.init(wrappedValue: nil) }
}

// Transaction & Binding

@frozen public struct Transaction {
	@usableFromInline var plist: AnyObject?
	public init() { self.plist = nil }
	public init(animation: Animation?) { self.plist = nil }
	public var animation: Animation? { get { nil } set {} }
	public var disablesAnimations: Bool { get { false } set {} }
}

@frozen
@propertyWrapper
@dynamicMemberLookup
public struct Binding<Value>: DynamicProperty {
	public var transaction: Transaction
	@usableFromInline internal var location: AnyLocation<Value>
	@usableFromInline internal var _value: Value

	public init(get: @escaping () -> Value, set: @escaping (Value) -> Void) {
		self.transaction = Transaction()
		let v = get()
		self.location = AnyLocation(value: v, getter: get, setter: set)
		self._value = v
	}
	public init(get: @escaping () -> Value, set: @escaping (Value, Transaction) -> Void) {
		self.transaction = Transaction()
		let v = get()
		self.location = AnyLocation(value: v, getter: get, setter: { set($0, Transaction()) })
		self._value = v
	}
	public init(projectedValue: Binding<Value>) { self = projectedValue }
	public static func constant(_ value: Value) -> Binding<Value> {
		Binding(get: { value }, set: { _ in })
	}
	public var wrappedValue: Value {
		get { location.get() }
		nonmutating set { location.set(newValue) }
	}
	public var projectedValue: Binding<Value> { self }
	public subscript<T>(dynamicMember keyPath: WritableKeyPath<Value, T>) -> Binding<T> {
		let loc = location
		return Binding<T>(
			get: { loc.get()[keyPath: keyPath] },
			set: { var v = loc.get(); v[keyPath: keyPath] = $0; loc.set(v) }
		)
	}
}

extension Binding: Identifiable where Value: Identifiable {
	public typealias ID = Value.ID
	public var id: Value.ID { wrappedValue.id }
}

extension Binding: Sequence where Value: MutableCollection {
	public typealias Element = Binding<Value.Element>
	public typealias Iterator = IndexingIterator<Binding<Value>>
	public typealias SubSequence = Slice<Binding<Value>>
}

extension Binding: Collection where Value: MutableCollection {
	public typealias Index = Value.Index
	public typealias Indices = Value.Indices
	public var startIndex: Value.Index { wrappedValue.startIndex }
	public var endIndex: Value.Index { wrappedValue.endIndex }
	public var indices: Value.Indices { wrappedValue.indices }
	public func index(after i: Value.Index) -> Value.Index { wrappedValue.index(after: i) }
	public func formIndex(after i: inout Value.Index) { wrappedValue.formIndex(after: &i) }
	public subscript(position: Value.Index) -> Binding<Value.Element> {
		let loc = location
		return Binding<Value.Element>(
			get: { loc.get()[position] },
			set: { var v = loc.get(); v[position] = $0; loc.set(v) }
		)
	}
}

extension Binding: BidirectionalCollection where Value: BidirectionalCollection, Value: MutableCollection {
	public func index(before i: Value.Index) -> Value.Index { wrappedValue.index(before: i) }
	public func formIndex(before i: inout Value.Index) { wrappedValue.formIndex(before: &i) }
}

extension Binding: RandomAccessCollection where Value: MutableCollection, Value: RandomAccessCollection {}

// Environment

final class _EnvBox { var values = EnvironmentValues() }
private var _pdCurrentEnv: EnvironmentValues?

@frozen
@propertyWrapper
public struct Environment<Value>: DynamicProperty {
	@usableFromInline
	internal enum Content {
		case keyPath(KeyPath<EnvironmentValues, Value>)
		case value(Value)
	}

	@usableFromInline
	internal var content: Content

	public init(_ keyPath: KeyPath<EnvironmentValues, Value>) {
		self.content = .keyPath(keyPath)
	}

	public init(_ objectType: Value.Type) where Value: AnyObject & Observable {
		self.content = .keyPath(\EnvironmentValues[_pdKey: _PDHashKey<_PDEnvObjKey<Value>>()])
	}

	public init<T: AnyObject & Observable>(_ objectType: T.Type) where Value == T? {
		self.content = .keyPath(\EnvironmentValues[_pdKey: _PDHashKey<_PDEnvOptObjKey<T>>()])
	}

	public var wrappedValue: Value {
		switch content {
		case .value(let v):
			return v
		case .keyPath(let kp):
			return (_pdCurrentEnv ?? EnvironmentValues())[keyPath: kp]
		}
	}
}


private struct _PDHashKey<K: EnvironmentKey>: Hashable {}
extension EnvironmentValues {
	fileprivate subscript<K: EnvironmentKey>(_pdKey _: _PDHashKey<K>) -> K.Value {
		self[K.self]
	}
}

private struct _PDEnvObjKey<T: AnyObject>: EnvironmentKey {
	static var defaultValue: T { fatalError("missing environment object \(T.self)") }
}

private struct _PDEnvOptObjKey<T: AnyObject>: EnvironmentKey {
	static var defaultValue: T? { nil }
}

extension Environment: _PDBindable {
	func _bind(_ b: _Binder) { _pdCurrentEnv = b.env }
}

// clients inline Environment.wrappedValue and read the value case, so the view gets the value written into it before its body runs, as on macOS
protocol _PDEnvResolvable {
	mutating func _resolve(_ env: EnvironmentValues)
}

extension Environment: _PDEnvResolvable {
	mutating func _resolve(_ env: EnvironmentValues) {
		if case .keyPath(let kp) = content { content = .value(env[keyPath: kp]) }
	}
}

func _resolveEnvironment<V>(_ v: inout V, _ env: EnvironmentValues) {
	if V.self is AnyClass { return }
	withUnsafeMutableBytes(of: &v) { b in
		guard let p = b.baseAddress else { return }
		_resolveFields(V.self, p, env)
	}
}

private func _resolveFields(_ t: Any.Type, _ p: UnsafeMutableRawPointer, _ env: EnvironmentValues) {
	_forEachField(of: t) { _, offset, ft, kind in
		if let r = ft as? _PDEnvResolvable.Type {
			_resolveAt(r, p + offset, env)
		} else if kind == .struct, ft is DynamicProperty.Type {
			_resolveFields(ft, p + offset, env)
		}
		return true
	}
}

private func _resolveAt<T: _PDEnvResolvable>(_ t: T.Type, _ p: UnsafeMutableRawPointer, _ env: EnvironmentValues) {
	p.assumingMemoryBound(to: T.self).pointee._resolve(env)
}

// observable objects live in Combine, which SwiftUI re-exports

@usableFromInline final class _ObjectWatcher {
	@usableFromInline init() {}
	var subscription: AnyCancellable?
	var watched: ObjectIdentifier?
	weak var node: _ViewNode?
	func watch<P: Publisher>(_ p: P, id: ObjectIdentifier, _ n: _ViewNode?) where P.Failure == Never {
		node = n
		if watched == id { return }
		watched = id
		subscription = p.sink { [weak self] _ in self?.node?.runtime?.markDirty(self?.node) }
	}
}

@frozen
@propertyWrapper
public struct ObservedObject<ObjectType: ObservableObject>: DynamicProperty, _PDBindable {
	@usableFromInline var _seed: Int = 0
	@usableFromInline var object: ObjectType
	public init(wrappedValue: ObjectType) { _seed = 0; object = wrappedValue }
	public var wrappedValue: ObjectType {
		get { object }
		set { object = newValue }
	}
	public var projectedValue: Wrapper { Wrapper(object) }
	@frozen
	@dynamicMemberLookup
	public struct Wrapper {
		@usableFromInline let object: ObjectType
		init(_ o: ObjectType) { object = o }
		public subscript<T>(dynamicMember keyPath: ReferenceWritableKeyPath<ObjectType, T>) -> Binding<T> {
			Binding(get: { object[keyPath: keyPath] }, set: { object[keyPath: keyPath] = $0 })
		}
	}
	func _bind(_ b: _Binder) {
		guard let rt = b.runtime else { return }
		let w = (rt.states[b.key] as? _ObjectWatcher) ?? { let w = _ObjectWatcher(); rt.states[b.key] = w; return w }()
		w.watch(object.objectWillChange, id: ObjectIdentifier(object), b.env.viewNode)
	}
}

final class _ObjectBox<T> { var object: T?; var make: () -> T; init(_ m: @escaping () -> T) { make = m } }

@frozen
@propertyWrapper
public struct StateObject<ObjectType: ObservableObject>: DynamicProperty, _PDBindable {
	@frozen @usableFromInline
	internal enum Storage {
		case initially(() -> ObjectType)
		case object(ObservedObject<ObjectType>)
	}
	@usableFromInline internal var storage: Storage

	public init(wrappedValue thunk: @autoclosure @escaping () -> ObjectType) {
		storage = .object(ObservedObject(wrappedValue: thunk()))
	}

	public var wrappedValue: ObjectType {
		switch storage {
		case .initially(let thunk): return thunk()
		case .object(let obs): return obs.wrappedValue
		}
	}

	public var projectedValue: ObservedObject<ObjectType>.Wrapper {
		ObservedObject.Wrapper(wrappedValue)
	}

	func _bind(_ b: _Binder) {
		guard let rt = b.runtime else { return }
		let obj = wrappedValue
		if rt.states[b.key] == nil {
			rt.states[b.key] = obj
		}
		if case .object(let obs) = storage {
			obs._bind(b)
		}
	}
}

@frozen
@propertyWrapper
public struct EnvironmentObject<ObjectType: ObservableObject>: DynamicProperty, _PDBindable {
	@usableFromInline internal var _store: ObjectType?
	@usableFromInline internal var _seed: Int
	public init() {
		_store = nil
		_seed = 0
	}
	public var wrappedValue: ObjectType {
		if let o = _store { return o }
		if let env = _pdCurrentEnv, let o = env.store[ObjectIdentifier(ObjectType.self)] as? ObjectType { return o }
		fatalError("No ObservableObject of type \(ObjectType.self) found. A View.environmentObject(_:) for \(ObjectType.self) may be missing as an ancestor of this view.")
	}
	public var projectedValue: ObservedObject<ObjectType>.Wrapper { ObservedObject.Wrapper(wrappedValue) }
	func _bind(_ b: _Binder) {
		_pdCurrentEnv = b.env
	}
}

extension View {
	public func environmentObject<T: ObservableObject>(_ object: T) -> some View {
		_envMod { $0.store[ObjectIdentifier(T.self)] = object }
	}
	public func environment<T: AnyObject & Observable>(_ object: T?) -> some View {
		_envMod { $0.store[ObjectIdentifier(T.self)] = object }
	}
}

// @Bindable over an @Observable object

@propertyWrapper
@dynamicMemberLookup
public struct Bindable<Value> {
	public var wrappedValue: Value
	public var projectedValue: Bindable<Value> { self }
	public init(projectedValue: Bindable<Value>) { self = projectedValue }
}

extension Bindable where Value: AnyObject, Value: Observable {
	public init(wrappedValue: Value) { self.wrappedValue = wrappedValue }
	public init(_ wrappedValue: Value) { self.wrappedValue = wrappedValue }
}

extension Bindable where Value: AnyObject {
	public subscript<T>(dynamicMember keyPath: ReferenceWritableKeyPath<Value, T>) -> Binding<T> {
		let o = wrappedValue
		return Binding(get: { o[keyPath: keyPath] }, set: { o[keyPath: keyPath] = $0 })
	}
}


@usableFromInline
internal class AnyLocationBase {}

@usableFromInline
internal class AnyLocation<Value>: AnyLocationBase {
	@usableFromInline var _value: Value
	var _getter: (() -> Value)?
	var _setter: ((Value) -> Void)?
	weak var owner: _ViewNode?
	var target: AnyLocation<Value>?
	@usableFromInline init(_ value: Value) { _value = value }
	@usableFromInline init(value: Value, getter: @escaping () -> Value, setter: @escaping (Value) -> Void) {
		_value = value
		_getter = getter
		_setter = setter
	}
	func get() -> Value {
		if let g = _getter { return g() }
		return target?.get() ?? _value
	}
	func set(_ v: Value) {
		if let s = _setter { s(v); return }
		if let t = target { t.set(v); return }
		_value = v
		owner?.runtime?.markDirty(owner)
	}
}

@frozen
@propertyWrapper
public struct LazyState<Value>: DynamicProperty {
	@usableFromInline
	internal enum Storage {
		case value(Value)
		case location(AnyLocation<Value>)
	}
	@usableFromInline internal var _value: Storage
	@usableFromInline internal var _location: AnyLocation<Value>?

	public init(wrappedValue thunk: @autoclosure @escaping () -> Value) {
		let v = thunk()
		_value = .value(v)
		_location = AnyLocation(v)
	}

	public var wrappedValue: Value {
		get {
			if let loc = _location { return loc.get() }
			switch _value {
			case .value(let v): return v
			case .location(let loc): return loc.get()
			}
		}
		nonmutating set {
			if let loc = _location { loc.set(newValue); return }
			if case .location(let loc) = _value { loc.set(newValue) }
		}
	}

	public var projectedValue: Binding<Value> {
		let loc = _location ?? AnyLocation(wrappedValue)
		return Binding(get: { loc.get() }, set: { loc.set($0) })
	}
}

extension LazyState: _PDBindable {
	func _bind(_ b: _Binder) {
		guard let rt = b.runtime, let loc = _location else { return }
		if let existing = rt.states[b.key] as? AnyLocation<Value> {
			if existing !== loc { loc.target = existing }
			existing.owner = b.env.viewNode
		} else {
			rt.states[b.key] = loc
			loc.owner = b.env.viewNode
		}
	}
}



