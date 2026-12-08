// InlinePresentationIntent.swift - the inline styles of Markdown text as an AttributedString attribute
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
@_exported import FoundationEssentials

public struct InlinePresentationIntent: OptionSet, Hashable, Codable, Sendable {
	public let rawValue: UInt
	public init(rawValue: UInt) { self.rawValue = rawValue }

	public static let emphasized = InlinePresentationIntent(rawValue: 1 << 0)
	public static let stronglyEmphasized = InlinePresentationIntent(rawValue: 1 << 1)
	public static let code = InlinePresentationIntent(rawValue: 1 << 2)
	public static let strikethrough = InlinePresentationIntent(rawValue: 1 << 5)
	public static let softBreak = InlinePresentationIntent(rawValue: 1 << 6)
	public static let lineBreak = InlinePresentationIntent(rawValue: 1 << 7)
	public static let inlineHTML = InlinePresentationIntent(rawValue: 1 << 8)
	public static let blockHTML = InlinePresentationIntent(rawValue: 1 << 9)
}

// the Markdown attributes the closed Foundation adds to its attribute scope, as a scope of their own here
extension AttributeScopes {
	public struct MarkdownAttributes: AttributeScope {
		public let inlinePresentationIntent: InlinePresentationIntentAttribute

		// the same attribute name as AttributeScopes.FoundationAttributes.InlinePresentationIntentAttribute, kept as its own type for
		// code built against it
		public enum InlinePresentationIntentAttribute: CodableAttributedStringKey {
			public typealias Value = InlinePresentationIntent
			public static let name = "NSInlinePresentationIntent"
		}
	}
}

extension AttributeDynamicLookup {
	public subscript<T: AttributedStringKey>(dynamicMember keyPath: KeyPath<AttributeScopes.MarkdownAttributes, T>) -> T {
		return self[T.self]
	}
}
