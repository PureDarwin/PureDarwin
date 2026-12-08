// Entity.swift - AppEntity, the queries that find entities, and entity properties
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation
import _PDCoreSpotlight

public protocol DynamicOptionsProvider: _SupportsAppDependencies {
	associatedtype Result: ResultsCollection
	associatedtype DefaultValue: _IntentValue = Result.Element
	func results() async throws -> Result
	func defaultResult() async -> DefaultValue?
}

extension DynamicOptionsProvider {
	public func defaultResult() async -> DefaultValue? { nil }
}

public protocol AppEntity: AppValue, DisplayRepresentable, Identifiable, Sendable where ID: EntityIdentifierConvertible, DefaultQuery.Entity == Self {
	associatedtype DefaultQuery: EntityQuery
	static var defaultQuery: DefaultQuery { get }
}

extension AppEntity {
	public typealias Property = EntityProperty

	public static var defaultResolverSpecification: EmptyResolverSpecification<Self> { .init() }
}

public protocol EntityQuery: DynamicOptionsProvider, PersistentlyIdentifiable, Sendable {
	associatedtype Entity: AppEntity
	// restated so a query's Result is inferred from its own methods
	associatedtype Result
	init()
	func entities(for identifiers: [Entity.ID]) async throws -> [Entity]
	func suggestedEntities() async throws -> Result
	func displayRepresentations(for identifiers: [Entity.ID]) async throws -> [Entity.ID: DisplayRepresentation]
	static var allowedExecutionTargets: IntentExecutionTargets { get }
}

extension EntityQuery {
	public func results() async throws -> Result { try await suggestedEntities() }
	public func suggestedEntities() async throws -> Result { Result() }

	public func displayRepresentations(for identifiers: [Entity.ID]) async throws -> [Entity.ID: DisplayRepresentation] {
		var reps: [Entity.ID: DisplayRepresentation] = [:]
		for e in try await entities(for: identifiers) { reps[e.id] = e.displayRepresentation }
		return reps
	}

	public static var allowedExecutionTargets: IntentExecutionTargets { .all }
}


public protocol EntityStringQuery: EntityQuery {
	associatedtype Result
	func entities(matching string: String) async throws -> Result
}

public protocol AssistantEntity: AppEntity {}

public protocol AssistantSchemaEntity: AssistantEntity {
	static var isAssistantOnly: Bool { get }
}

extension AssistantSchemaEntity {
	public static var isAssistantOnly: Bool { false }
}

// an entity the app would put in the search index, there is no index to put it in
public protocol IndexedEntity: AppEntity {
	var attributeSet: CSSearchableItemAttributeSet { get }
	var hideInSpotlight: Bool { get }
}

extension IndexedEntity {
	public var attributeSet: CSSearchableItemAttributeSet {
		let set = CSSearchableItemAttributeSet()
		set.displayName = String(localized: displayRepresentation.title)
		return set
	}

	public var hideInSpotlight: Bool { false }
}

// an entity that only lives while an intent runs, it cannot be looked up again
public protocol TransientAppEntity: AppEntity {
	init()
}

extension TransientAppEntity {
	public var id: UUID { UUID() }
	public static var defaultQuery: _TransientAppEntityQuery<Self> { .init() }
}

public struct _TransientAppEntityQuery<Entity: TransientAppEntity>: EntityQuery {
	public typealias Result = [Entity]
	public typealias DefaultValue = Entity
	public init() {}
	public func entities(for identifiers: [Entity.ID]) async throws -> [Entity] { [] }
	public func suggestedEntities() async throws -> [Entity] { [] }
}

// a property of an entity the system could show and filter on
@propertyWrapper
public final class EntityProperty<Value: _IntentValue & Sendable>: @unchecked Sendable {
	public var title: LocalizedStringResource
	var value: Value?

	init(_title title: LocalizedStringResource) { self.title = title }

	public var wrappedValue: Value {
		get {
			if let v = value { return v }
			if let n = Value.self as? _PDOptionalValue.Type { return n._pdNone as! Value }
			fatalError("AppIntents: entity property \(String(localized: title)) was read before it was set")
		}
		set { value = newValue }
	}

	public var projectedValue: EntityProperty<Value> { self }
}

extension EntityProperty where Value.ValueType == String {
	public convenience init(title: LocalizedStringResource) { self.init(_title: title) }
}

extension EntityProperty where Value.ValueType == Date {
	public convenience init(title: LocalizedStringResource) { self.init(_title: title) }
}

extension EntityProperty where Value.ValueType == URL {
	public convenience init(title: LocalizedStringResource) { self.init(_title: title) }
}

extension EntityProperty where Value.ValueType == Int {
	public convenience init(title: LocalizedStringResource) { self.init(_title: title) }
}

extension EntityProperty where Value.ValueType == Bool {
	public convenience init(title: LocalizedStringResource) { self.init(_title: title) }
}

extension EntityProperty where Value.ValueType == Double {
	public convenience init(title: LocalizedStringResource) { self.init(_title: title) }
}
