// Parameter.swift - intent parameters and the parameter summaries that describe them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

public enum InputConnectionBehavior: Sendable {
	case `default`
	case never
	case connectToPreviousIntentResult
}

public enum EquatableComparisonOperator: Sendable {
	case notEqualTo
	case equalTo
}

@propertyWrapper
public final class IntentParameter<Value: _IntentValue & Sendable>: AnyIntentValue, @unchecked Sendable {
	public enum IntControlStyle: Sendable {
		case stepper
		case field
	}

	public var title: LocalizedStringResource
	public var description: LocalizedStringResource?
	public var requestValueDialog: IntentDialog?
	public var inputConnectionBehavior: InputConnectionBehavior
	var value: Value?
	var defaultValue: Value?

	init(_title title: LocalizedStringResource, description: LocalizedStringResource?, default def: Value.UnwrappedType?, requestValueDialog: IntentDialog?, inputConnectionBehavior: InputConnectionBehavior) {
		self.title = title
		self.description = description
		self.requestValueDialog = requestValueDialog
		self.inputConnectionBehavior = inputConnectionBehavior
		defaultValue = def.flatMap { $0 as? Value }
	}

	public var wrappedValue: Value {
		get {
			if let v = value ?? defaultValue { return v }
			if let n = Value.self as? _PDOptionalValue.Type { return n._pdNone as! Value }
			fatalError("AppIntents: parameter \(String(localized: title)) was read before it was set")
		}
		set { value = newValue }
	}

	public var projectedValue: IntentParameter<Value> { self }
}

extension IntentParameter {
	public convenience init(title: LocalizedStringResource, description: LocalizedStringResource? = nil, default: Value.UnwrappedType? = nil, requestValueDialog: IntentDialog? = nil, inputConnectionBehavior: InputConnectionBehavior = .default) {
		self.init(_title: title, description: description, default: `default`, requestValueDialog: requestValueDialog, inputConnectionBehavior: inputConnectionBehavior)
	}
}

extension IntentParameter where Value.ValueType == String {
	public convenience init(title: LocalizedStringResource, description: LocalizedStringResource? = nil, default: _const Value.UnwrappedType? = nil, inputOptions: String.IntentInputOptions? = nil, requestValueDialog: IntentDialog? = nil, inputConnectionBehavior: _const InputConnectionBehavior = .default) {
		self.init(_title: title, description: description, default: `default`, requestValueDialog: requestValueDialog, inputConnectionBehavior: inputConnectionBehavior)
	}
}

extension IntentParameter where Value.ValueType: AppEntity {
	public convenience init(title: LocalizedStringResource, description: LocalizedStringResource? = nil, default: Value.UnwrappedType? = nil, requestValueDialog: IntentDialog? = nil, requestDisambiguationDialog: IntentDialog? = nil, inputConnectionBehavior: _const InputConnectionBehavior = .default) {
		self.init(_title: title, description: description, default: `default`, requestValueDialog: requestValueDialog, inputConnectionBehavior: inputConnectionBehavior)
	}
}

extension IntentParameter where Value.ValueType == Bool {
	public convenience init(title: LocalizedStringResource, description: LocalizedStringResource? = nil, default: _const Value.UnwrappedType? = nil, displayName: Bool.IntentDisplayName? = nil, requestValueDialog: IntentDialog? = nil, inputConnectionBehavior: _const InputConnectionBehavior = .default) {
		self.init(_title: title, description: description, default: `default`, requestValueDialog: requestValueDialog, inputConnectionBehavior: inputConnectionBehavior)
	}
}

extension IntentParameter where Value.ValueType == Int {
	public convenience init(title: LocalizedStringResource, description: LocalizedStringResource? = nil, default: _const Value.UnwrappedType? = nil, controlStyle: _const IntControlStyle = .field, inclusiveRange: _const (lowerBound: Int, upperBound: Int)? = nil, requestValueDialog: IntentDialog? = nil, inputConnectionBehavior: _const InputConnectionBehavior = .default) {
		self.init(_title: title, description: description, default: `default`, requestValueDialog: requestValueDialog, inputConnectionBehavior: inputConnectionBehavior)
	}
}

// what a parameter summary is built from
public protocol ParameterSummary: Sendable {
	associatedtype Intent: AppIntent
}

public struct ParameterSummaryString<Intent: AppIntent>: ExpressibleByStringInterpolation, @unchecked Sendable {
	public struct StringInterpolation: StringInterpolationProtocol {
		var keyPaths: [PartialKeyPath<Intent>]
		var formatString: String

		public init(literalCapacity: Int, interpolationCount: Int) {
			keyPaths = []
			formatString = ""
			formatString.reserveCapacity(literalCapacity)
		}

		public mutating func appendLiteral(_ literal: String) { formatString += literal }

		public mutating func appendInterpolation<V, K>(_ keyPath: K) where V: _IntentValue, V: Sendable, K: KeyPath<Intent, IntentParameter<V>> {
			formatString += "${parameter\(keyPaths.count)}"
			keyPaths.append(keyPath)
		}
	}

	var keyPaths: [PartialKeyPath<Intent>]
	var formatString: String

	public init(stringLiteral value: String) {
		keyPaths = []
		formatString = value
	}

	public init(stringInterpolation: StringInterpolation) {
		keyPaths = stringInterpolation.keyPaths
		formatString = stringInterpolation.formatString
	}
}

public struct IntentParameterSummary<Intent: AppIntent>: ParameterSummary, @unchecked Sendable {
	@resultBuilder
	public enum ParameterKeyPathsBuilder {
		public static func buildBlock(_ keyPaths: PartialKeyPath<Intent>...) -> [PartialKeyPath<Intent>] { keyPaths }

		public static func buildExpression<V>(_ keyPath: KeyPath<Intent, IntentParameter<V>>) -> PartialKeyPath<Intent> where V: _IntentValue, V: Sendable {
			keyPath
		}
	}

	var string: ParameterSummaryString<Intent>?
	var table: String?
	var additionalParameterKeyPaths: [PartialKeyPath<Intent>]

	init(string: ParameterSummaryString<Intent>?, table: String?, additionalParameterKeyPaths: [PartialKeyPath<Intent>]) {
		self.string = string
		self.table = table
		self.additionalParameterKeyPaths = additionalParameterKeyPaths
	}

	public init(_ string: ParameterSummaryString<Intent>, table: String? = nil) {
		self.init(string: string, table: table, additionalParameterKeyPaths: [])
	}

	public init(_ string: ParameterSummaryString<Intent>, table: String? = nil, @ParameterKeyPathsBuilder _ additional: () -> [PartialKeyPath<Intent>]) {
		self.init(string: string, table: table, additionalParameterKeyPaths: additional())
	}

	public init(@ParameterKeyPathsBuilder _ additional: () -> [PartialKeyPath<Intent>]) {
		self.init(string: nil, table: nil, additionalParameterKeyPaths: additional())
	}
}

// a summary that depends on a parameter's value
public struct ParameterSummaryWhenCondition<Intent: AppIntent, WhenTrue: ParameterSummary, Otherwise: ParameterSummary>: ParameterSummary, @unchecked Sendable {
	var keyPath: AnyKeyPath
	var comparisonOperator: EquatableComparisonOperator
	var value: Any
	var whenTrue: WhenTrue
	var otherwise: Otherwise

	public init<V, P>(_ keyPath: KeyPath<Intent, P>, _ comparisonOperator: EquatableComparisonOperator, _ value: V, @ParameterSummaryBuilder<Intent> _ whenTrue: () -> WhenTrue, @ParameterSummaryBuilder<Intent> otherwise: () -> Otherwise) where V: Equatable, V == P.Value, P: AnyIntentValue {
		self.keyPath = keyPath
		self.comparisonOperator = comparisonOperator
		self.value = value
		self.whenTrue = whenTrue()
		self.otherwise = otherwise()
	}
}

@resultBuilder
public enum ParameterSummaryBuilder<Intent: AppIntent> {
	public static func buildBlock<P>(_ summary: P) -> P where Intent == P.Intent, P: ParameterSummary { summary }

	public static func buildExpression<P>(_ summary: P) -> P where Intent == P.Intent, P: ParameterSummary { summary }
}

// how a text field for a String parameter would behave
extension String {
	public struct IntentInputOptions: Sendable {
		public enum KeyboardType: Sendable {
			case `default`
			case asciiCapable
			case numbersAndPunctuation
			case URL
			case numberPad
			case phonePad
			case namePhonePad
			case emailAddress
			case decimalPad
			case twitter
			case webSearch
			case asciiCapableNumberPad
		}

		public enum CapitalizationType: Sendable {
			case none
			case words
			case sentences
			case allCharacters
		}

		public var keyboardType: KeyboardType
		public var capitalizationType: CapitalizationType
		public var multiline: Bool
		public var autocorrect: Bool
		public var smartQuotes: Bool
		public var smartDashes: Bool

		public init(keyboardType: KeyboardType = .asciiCapable, capitalizationType: CapitalizationType = .sentences, multiline: Bool = false, autocorrect: Bool = true, smartQuotes: Bool = true, smartDashes: Bool = true) {
			self.keyboardType = keyboardType
			self.capitalizationType = capitalizationType
			self.multiline = multiline
			self.autocorrect = autocorrect
			self.smartQuotes = smartQuotes
			self.smartDashes = smartDashes
		}
	}
}
