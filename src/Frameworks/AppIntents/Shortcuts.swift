// Shortcuts.swift - app enums and the shortcuts an app declares, kept for the app to read back since nothing runs them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

public protocol CaseDisplayRepresentable: Hashable {
	static var caseDisplayRepresentations: [Self: DisplayRepresentation] { get }
}

public protocol AppEnum: AppValue, CaseDisplayRepresentable, CaseIterable, RawRepresentable, Hashable, Sendable where RawValue: _IntentValue {}

extension AppEnum {
	public static var defaultResolverSpecification: EmptyResolverSpecification<Self> { .init() }
}

// a phrase that would start a shortcut, with the app's name standing in for \(.applicationName)
public struct AppShortcutPhrase<Intent: AppIntent>: ExpressibleByStringInterpolation, Sendable {
	public struct Token: Sendable {
		let name: String
		public static var applicationName: Token { Token(name: "applicationName") }
	}

	public struct StringInterpolation: StringInterpolationProtocol {
		var text = ""
		public init(literalCapacity: Int, interpolationCount: Int) {}
		public mutating func appendLiteral(_ literal: String) { text += literal }
		public mutating func appendInterpolation(_ token: Token) { text += "${\(token.name)}" }
	}

	public let template: String

	public init(stringLiteral value: String) { template = value }
	public init(stringInterpolation: StringInterpolation) { template = stringInterpolation.text }
}

public struct AppShortcut: Sendable {
	public let intent: any AppIntent
	public let phrases: [String]
	public let shortTitle: LocalizedStringResource
	public let systemImageName: String

	public init<Intent: AppIntent>(intent: Intent, phrases: [AppShortcutPhrase<Intent>], shortTitle: LocalizedStringResource, systemImageName: String) {
		self.intent = intent
		self.phrases = phrases.map(\.template)
		self.shortTitle = shortTitle
		self.systemImageName = systemImageName
	}
}

@resultBuilder
public enum AppShortcutsBuilder {
	public static func buildBlock(_ shortcuts: AppShortcut...) -> [AppShortcut] { shortcuts }
	public static func buildExpression(_ shortcut: AppShortcut) -> AppShortcut { shortcut }
}

public enum ShortcutTileColor: Sendable {
	case red, orange, yellow, lime, grape, purple, lightBlue, navy, teal, pink, grayBlue, grayGreen, grayBrown, tangerine, blue
}

public protocol AppShortcutsProvider {
	@AppShortcutsBuilder static var appShortcuts: [AppShortcut] { get }
	static var shortcutTileColor: ShortcutTileColor { get }
}

extension AppShortcutsProvider {
	public static var shortcutTileColor: ShortcutTileColor { .navy }

	// the system keeps no parameter list to refresh
	public static func updateAppShortcutParameters() {}
}
