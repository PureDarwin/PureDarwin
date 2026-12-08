// Values.swift - the value protocols intents take and return, and the standard types that conform to them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

// how a parameter value is resolved, PD resolves nothing beyond the value given
public protocol ResolverSpecification: Sendable {}

public struct EmptyResolverSpecification<Value>: ResolverSpecification {
	public init() {}
}

// a type an intent can take as a parameter or return
public protocol _IntentValue {
	associatedtype ValueType: _IntentValue = Self
	associatedtype UnwrappedType: _IntentValue = Self
	associatedtype Specification: ResolverSpecification
	static var defaultResolverSpecification: Specification { get }
}

// a parameter wrapper whose value is of type Value
public protocol AnyIntentValue {
	associatedtype Value
}

// what queries and option providers hand back
public protocol ResultsCollection {
	associatedtype Element: _IntentValue
	init()
}

extension Array: ResultsCollection where Element: _IntentValue {}

// a type with a name that stays the same across launches
public protocol PersistentlyIdentifiable {
	static var persistentIdentifier: String { get }
}

extension PersistentlyIdentifiable {
	public static var persistentIdentifier: String { String(describing: Self.self) }
}

// the dependency store the system fills in, there is none
public protocol _SupportsAppDependencies {}

// a value type of the app's own that intents can use
public protocol AppValue: _IntentValue, PersistentlyIdentifiable, TypeDisplayRepresentable {}

// identifiers entities are looked up by, as strings
public protocol EntityIdentifierConvertible {
	var entityIdentifierString: String { get }
	static func entityIdentifier(for entityIdentifierString: String) -> Self?
}

extension UUID: EntityIdentifierConvertible {
	public var entityIdentifierString: String { uuidString }
	public static func entityIdentifier(for entityIdentifierString: String) -> UUID? { UUID(uuidString: entityIdentifierString) }
}

extension String: EntityIdentifierConvertible {
	public var entityIdentifierString: String { self }
	public static func entityIdentifier(for entityIdentifierString: String) -> String? { entityIdentifierString }
}

extension Int: EntityIdentifierConvertible {
	public var entityIdentifierString: String { String(self) }
	public static func entityIdentifier(for entityIdentifierString: String) -> Int? { Int(entityIdentifierString) }
}

extension String: _IntentValue {
	public static var defaultResolverSpecification: EmptyResolverSpecification<String> { .init() }
}

extension Int: _IntentValue {
	public static var defaultResolverSpecification: EmptyResolverSpecification<Int> { .init() }
}

extension Bool: _IntentValue {
	public static var defaultResolverSpecification: EmptyResolverSpecification<Bool> { .init() }
}

extension Double: _IntentValue {
	public static var defaultResolverSpecification: EmptyResolverSpecification<Double> { .init() }
}

extension Date: _IntentValue {
	public static var defaultResolverSpecification: EmptyResolverSpecification<Date> { .init() }
}

extension URL: _IntentValue {
	public static var defaultResolverSpecification: EmptyResolverSpecification<URL> { .init() }
}

extension Optional: _IntentValue where Wrapped: _IntentValue {
	public typealias ValueType = Wrapped.ValueType
	public typealias UnwrappedType = Wrapped
	public static var defaultResolverSpecification: EmptyResolverSpecification<Wrapped> { .init() }
}

// lets the parameter wrappers hand back nil for an unset optional
protocol _PDOptionalValue { static var _pdNone: Self { get } }
extension Optional: _PDOptionalValue { static var _pdNone: Wrapped? { nil } }
