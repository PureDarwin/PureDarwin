// Intent.swift - AppIntent and the intent kinds built on it, their results and policies
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

public enum IntentAuthenticationPolicy: Sendable {
	case alwaysAllowed
	case requiresAuthentication
	case requiresLocalDeviceAuthentication
}

public struct IntentModes: OptionSet, Sendable {
	public let rawValue: UInt
	public init(rawValue: UInt) { self.rawValue = rawValue }
	public static let background = IntentModes(rawValue: 1 << 0)
	public static let foreground = IntentModes(rawValue: 1 << 1)
}

public struct IntentExecutionTargets: OptionSet, Sendable {
	public let rawValue: UInt
	public init(rawValue: UInt) { self.rawValue = rawValue }
	public static let main = IntentExecutionTargets(rawValue: 1 << 0)
	public static let extensions = IntentExecutionTargets(rawValue: 1 << 1)
	public static let all: IntentExecutionTargets = [.main, .extensions]
}

public struct IntentDescription: Sendable, ExpressibleByStringInterpolation {
	public var descriptionText: LocalizedStringResource
	public var categoryName: LocalizedStringResource?
	public var searchKeywords: [LocalizedStringResource]
	public var resultValueName: LocalizedStringResource?
	var icon: DisplayRepresentation.Image?

	public init(_ descriptionText: LocalizedStringResource, categoryName: LocalizedStringResource? = nil, searchKeywords: [LocalizedStringResource] = [], resultValueName: LocalizedStringResource? = nil) {
		self.descriptionText = descriptionText
		self.categoryName = categoryName
		self.searchKeywords = searchKeywords
		self.resultValueName = resultValueName
		icon = nil
	}

	public init(stringLiteral value: String) { self.init(LocalizedStringResource(stringLiteral: value)) }

	public init(stringInterpolation: LocalizedStringResource.StringInterpolation) {
		self.init(LocalizedStringResource(stringInterpolation: stringInterpolation))
	}
}

enum PerformIntentError: Error {
	case noContext
}

// something an intent's perform() hands back
public protocol IntentResult: Sendable {
	associatedtype Value
	var value: Value? { get }
}

public protocol ReturnsValue<Value>: IntentResult {
	associatedtype Value
}

public protocol ProvidesDialog: IntentResult {}

public protocol OpensIntent: IntentResult {}

public struct IntentResultContainer<Value, OpensIntentValue, Content, Dialog>: IntentResult, ReturnsValue, ProvidesDialog, OpensIntent, @unchecked Sendable {
	public var value: Value?
	public var dialog: IntentDialog?
	// room for the snippet, follow-up and open-intent state the Mac keeps, so the size matches
	var _reserved: (Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int,
		Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int, Int) = (0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0)

	init(value: Value?, dialog: IntentDialog?) {
		self.value = value
		self.dialog = dialog
	}
}

extension IntentResult {
	public static func result() -> IntentResultContainer<Never, Never, Never, Never> where Self == IntentResultContainer<Never, Never, Never, Never> {
		.init(value: nil, dialog: nil)
	}

	public static func result<V: _IntentValue>(value: V) -> IntentResultContainer<V, Never, Never, Never> where Self == IntentResultContainer<V, Never, Never, Never> {
		.init(value: value, dialog: nil)
	}

	public static func result(dialog: IntentDialog) -> IntentResultContainer<Never, Never, Never, IntentDialog> where Self == IntentResultContainer<Never, Never, Never, IntentDialog> {
		.init(value: nil, dialog: dialog)
	}

	public static func result<V: _IntentValue>(value: V, dialog: IntentDialog) -> IntentResultContainer<V, Never, Never, IntentDialog> where Self == IntentResultContainer<V, Never, Never, IntentDialog> {
		.init(value: value, dialog: dialog)
	}
}

public protocol AppIntent: PersistentlyIdentifiable, _SupportsAppDependencies, Sendable {
	init()
	static var title: LocalizedStringResource { get }
	static var description: IntentDescription? { get }
	static var openAppWhenRun: Bool { get }
	static var isDiscoverable: Bool { get }
	static var authenticationPolicy: IntentAuthenticationPolicy { get }
	associatedtype SummaryContent: ParameterSummary
	@ParameterSummaryBuilder<Self> static var parameterSummary: SummaryContent { get }
	associatedtype PerformResult: IntentResult
	func perform() async throws -> PerformResult
	static var supportedModes: IntentModes { get }
	static var allowedExecutionTargets: IntentExecutionTargets { get }
}

extension AppIntent {
	public typealias Parameter = IntentParameter
	public typealias Summary = IntentParameterSummary<Self>
	public typealias When<Then: ParameterSummary, Otherwise: ParameterSummary> = ParameterSummaryWhenCondition<Self, Then, Otherwise>

	public static var persistentIdentifier: String { String(describing: Self.self) }
	public static var description: IntentDescription? { nil }
	public static var openAppWhenRun: Bool { false }
	public static var isDiscoverable: Bool { true }
	public static var authenticationPolicy: IntentAuthenticationPolicy { .alwaysAllowed }
	public static var supportedModes: IntentModes { openAppWhenRun ? .foreground : .background }
	public static var allowedExecutionTargets: IntentExecutionTargets { .all }
	public static var parameterSummary: some ParameterSummary { IntentParameterSummary<Self>(string: nil, table: nil, additionalParameterKeyPaths: []) }

	// confirmation needs the system running the intent, called directly there is none
	public func requestConfirmation() async throws { throw PerformIntentError.noContext }
}


// intents the system itself defines the meaning of
public protocol SystemIntent: AppIntent {}

public protocol OpenIntent: SystemIntent {
	associatedtype Value: AppValue
	var target: Value { get set }
}

extension OpenIntent {
	public static var openAppWhenRun: Bool { true }
}

public protocol AssistantIntent: AppIntent {}

public protocol AssistantSchemaIntent: AssistantIntent {
	static var isAssistantOnly: Bool { get }
}

extension AssistantSchemaIntent {
	public static var isAssistantOnly: Bool { false }
}

// an intent that takes over from an older intent class, keeping its identifier
public protocol CustomIntentMigratedAppIntent: AppIntent {
	static var intentClassName: String { get }
}

extension CustomIntentMigratedAppIntent {
	public static var persistentIdentifier: String { intentClassName }
}
