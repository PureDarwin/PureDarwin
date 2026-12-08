// Storage.swift - @AppStorage, values kept in UserDefaults that views read and write like state
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public protocol _AppStorable {
	static func _read(_ d: UserDefaults, _ key: String) -> Self?
	func _write(_ d: UserDefaults, _ key: String)
}

extension Bool: _AppStorable {
	public static func _read(_ d: UserDefaults, _ key: String) -> Bool? { d.object(forKey: key) == nil ? nil : d.bool(forKey: key) }
	public func _write(_ d: UserDefaults, _ key: String) { d.set(self, forKey: key) }
}
extension Int: _AppStorable {
	public static func _read(_ d: UserDefaults, _ key: String) -> Int? { d.object(forKey: key) == nil ? nil : d.integer(forKey: key) }
	public func _write(_ d: UserDefaults, _ key: String) { d.set(self, forKey: key) }
}
extension Double: _AppStorable {
	public static func _read(_ d: UserDefaults, _ key: String) -> Double? { d.object(forKey: key) == nil ? nil : d.double(forKey: key) }
	public func _write(_ d: UserDefaults, _ key: String) { d.set(self, forKey: key) }
}
extension String: _AppStorable {
	public static func _read(_ d: UserDefaults, _ key: String) -> String? { d.string(forKey: key) }
	public func _write(_ d: UserDefaults, _ key: String) { d.set(self, forKey: key) }
}
extension URL: _AppStorable {
	public static func _read(_ d: UserDefaults, _ key: String) -> URL? { (d.string(forKey: key)).flatMap { URL(string: $0) } }
	public func _write(_ d: UserDefaults, _ key: String) { d.set(absoluteString, forKey: key) }
}
extension Data: _AppStorable {
	public static func _read(_ d: UserDefaults, _ key: String) -> Data? { d.data(forKey: key) }
	public func _write(_ d: UserDefaults, _ key: String) { d.set(self, forKey: key) }
}

// the views that read each key, so a write to it re-renders them
final class _AppStorageHub {
	static var owners: [String: [Weak]] = [:]
	struct Weak { weak var node: _ViewNode? }

	static func add(_ key: String, _ node: _ViewNode?) {
		guard let node else { return }
		var list = owners[key, default: []].filter { $0.node != nil }
		if !list.contains(where: { $0.node === node }) { list.append(Weak(node: node)) }
		owners[key] = list
	}

	static func changed(_ key: String) {
		for w in owners[key, default: []] { w.node?.runtime?.markDirty(w.node) }
	}
}

final class _AppStorageBox<Value> {
	let key: String
	let fallback: Value
	let store: UserDefaults
	let read: (UserDefaults, String) -> Value?
	let write: (Value, UserDefaults, String) -> Void
	init(_ key: String, _ fallback: Value, _ store: UserDefaults, _ read: @escaping (UserDefaults, String) -> Value?, _ write: @escaping (Value, UserDefaults, String) -> Void) {
		self.key = key; self.fallback = fallback; self.store = store; self.read = read; self.write = write
	}
}

// one reference, as on the Mac
@propertyWrapper
public struct AppStorage<Value>: DynamicProperty {
	let box: _AppStorageBox<Value>
	var key: String { box.key }
	var fallback: Value { box.fallback }
	var store: UserDefaults { box.store }
	var read: (UserDefaults, String) -> Value? { box.read }
	var write: (Value, UserDefaults, String) -> Void { box.write }

	public var wrappedValue: Value {
		get { read(store, key) ?? fallback }
		nonmutating set { write(newValue, store, key); _AppStorageHub.changed(key) }
	}
	public var projectedValue: Binding<Value> {
		Binding(get: { wrappedValue }, set: { wrappedValue = $0 })
	}

	init(_ fallback: Value, _ key: String, _ store: UserDefaults?, read: @escaping (UserDefaults, String) -> Value?, write: @escaping (Value, UserDefaults, String) -> Void) {
		box = _AppStorageBox(key, fallback, store ?? UserDefaults.standard, read, write)
	}
}

extension AppStorage: _PDBindable {
	func _bind(_ b: _Binder) { _AppStorageHub.add(key, b.env.viewNode) }
}

extension AppStorage where Value: _AppStorable {
	public init(wrappedValue: Value, _ key: String, store: UserDefaults? = nil) {
		self.init(wrappedValue, key, store, read: { Value._read($0, $1) }, write: { v, d, k in v._write(d, k) })
	}
}

extension AppStorage where Value: RawRepresentable, Value.RawValue == String {
	public init(wrappedValue: Value, _ key: String, store: UserDefaults? = nil) {
		self.init(wrappedValue, key, store, read: { d, k in d.string(forKey: k).flatMap { Value(rawValue: $0) } }, write: { v, d, k in d.set(v.rawValue, forKey: k) })
	}
}

extension AppStorage where Value: RawRepresentable, Value.RawValue == Int {
	public init(wrappedValue: Value, _ key: String, store: UserDefaults? = nil) {
		self.init(wrappedValue, key, store, read: { d, k in d.object(forKey: k) == nil ? nil : Value(rawValue: d.integer(forKey: k)) }, write: { v, d, k in d.set(v.rawValue, forKey: k) })
	}
}
