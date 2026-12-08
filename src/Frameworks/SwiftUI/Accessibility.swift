// Accessibility.swift - clean-room AccessibilityAttachmentModifier, AccessibilityTraits, AccessibilityFocusState, and View accessibility modifiers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public struct AccessibilityTraits: SetAlgebra, Sendable {
	public var rawValue: UInt64
	public init() { rawValue = 0 }
	public init(rawValue: UInt64) { self.rawValue = rawValue }
	public static let isButton = AccessibilityTraits(rawValue: 1 << 0)
	public static let isHeader = AccessibilityTraits(rawValue: 1 << 1)
	public static let isSelected = AccessibilityTraits(rawValue: 1 << 2)
	public static let isLink = AccessibilityTraits(rawValue: 1 << 3)
	public static let isSearchField = AccessibilityTraits(rawValue: 1 << 4)
	public static let isImage = AccessibilityTraits(rawValue: 1 << 5)
	public static let playsSound = AccessibilityTraits(rawValue: 1 << 6)
	public static let isKeyboardKey = AccessibilityTraits(rawValue: 1 << 7)
	public static let isStaticText = AccessibilityTraits(rawValue: 1 << 8)
	public static let isSummaryElement = AccessibilityTraits(rawValue: 1 << 9)
	public static let updatesFrequently = AccessibilityTraits(rawValue: 1 << 10)
	public static let startsMediaSession = AccessibilityTraits(rawValue: 1 << 11)
	public static let allowsDirectInteraction = AccessibilityTraits(rawValue: 1 << 12)
	public static let causesPageTurn = AccessibilityTraits(rawValue: 1 << 13)
	public static let isModal = AccessibilityTraits(rawValue: 1 << 14)
	public static let isToggle = AccessibilityTraits(rawValue: 1 << 15)
	public static let isTabBar = AccessibilityTraits(rawValue: 1 << 16)

	public func contains(_ member: AccessibilityTraits) -> Bool { (rawValue & member.rawValue) == member.rawValue }
	public func union(_ other: AccessibilityTraits) -> AccessibilityTraits { AccessibilityTraits(rawValue: rawValue | other.rawValue) }
	public func intersection(_ other: AccessibilityTraits) -> AccessibilityTraits { AccessibilityTraits(rawValue: rawValue & other.rawValue) }
	public func symmetricDifference(_ other: AccessibilityTraits) -> AccessibilityTraits { AccessibilityTraits(rawValue: rawValue ^ other.rawValue) }
	@discardableResult public mutating func insert(_ newMember: AccessibilityTraits) -> (inserted: Bool, memberAfterInsert: AccessibilityTraits) {
		let had = contains(newMember); rawValue |= newMember.rawValue; return (!had, newMember)
	}
	@discardableResult public mutating func remove(_ member: AccessibilityTraits) -> AccessibilityTraits? {
		let had = contains(member); rawValue &= ~member.rawValue; return had ? member : nil
	}
	@discardableResult public mutating func update(with newMember: AccessibilityTraits) -> AccessibilityTraits? {
		let had = contains(newMember); rawValue |= newMember.rawValue; return had ? newMember : nil
	}
	public mutating func formUnion(_ other: AccessibilityTraits) { rawValue |= other.rawValue }
	public mutating func formIntersection(_ other: AccessibilityTraits) { rawValue &= other.rawValue }
	public mutating func formSymmetricDifference(_ other: AccessibilityTraits) { rawValue ^= other.rawValue }
}

public struct AccessibilityActionKind: Equatable, Sendable {
	let raw: Int
	public static let `default` = AccessibilityActionKind(raw: 0)
	public static let escape = AccessibilityActionKind(raw: 1)
	public static let magicTap = AccessibilityActionKind(raw: 2)
}

public enum AccessibilityHeadingLevel: UInt, Equatable, Hashable, Sendable {
	case unspecified = 0, h1, h2, h3, h4, h5, h6
}

public enum AccessibilityAdjustmentDirection: Equatable, Hashable, Sendable {
	case increment, decrement
}

public struct AccessibilityTechnologies: SetAlgebra, Sendable {
	public var rawValue: UInt16
	public init() { rawValue = 0 }
	public init(rawValue: UInt16) { self.rawValue = rawValue }
	public static let voiceOver = AccessibilityTechnologies(rawValue: 1 << 0)
	public static let switchControl = AccessibilityTechnologies(rawValue: 1 << 1)
	public func contains(_ member: AccessibilityTechnologies) -> Bool { (rawValue & member.rawValue) == member.rawValue }
	public func union(_ other: AccessibilityTechnologies) -> AccessibilityTechnologies { AccessibilityTechnologies(rawValue: rawValue | other.rawValue) }
	public func intersection(_ other: AccessibilityTechnologies) -> AccessibilityTechnologies { AccessibilityTechnologies(rawValue: rawValue & other.rawValue) }
	public func symmetricDifference(_ other: AccessibilityTechnologies) -> AccessibilityTechnologies { AccessibilityTechnologies(rawValue: rawValue ^ other.rawValue) }
	@discardableResult public mutating func insert(_ newMember: AccessibilityTechnologies) -> (inserted: Bool, memberAfterInsert: AccessibilityTechnologies) {
		let had = contains(newMember); rawValue |= newMember.rawValue; return (!had, newMember)
	}
	@discardableResult public mutating func remove(_ member: AccessibilityTechnologies) -> AccessibilityTechnologies? {
		let had = contains(member); rawValue &= ~member.rawValue; return had ? member : nil
	}
	@discardableResult public mutating func update(with newMember: AccessibilityTechnologies) -> AccessibilityTechnologies? {
		let had = contains(newMember); rawValue |= newMember.rawValue; return had ? newMember : nil
	}
	public mutating func formUnion(_ other: AccessibilityTechnologies) { rawValue |= other.rawValue }
	public mutating func formIntersection(_ other: AccessibilityTechnologies) { rawValue &= other.rawValue }
	public mutating func formSymmetricDifference(_ other: AccessibilityTechnologies) { rawValue ^= other.rawValue }
}

public struct AccessibilityAttachmentModifier: ViewModifier, _PDNodeModifier {
	var storage: AnyObject?
	var flags: Int = 0
	public init() {}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen
@propertyWrapper
public struct AccessibilityFocusState<Value: Hashable>: DynamicProperty {
	@frozen @propertyWrapper public struct Binding {
		@usableFromInline var _binding: SwiftUI.Binding<Value>
		@usableFromInline init(_ binding: SwiftUI.Binding<Value>) { self._binding = binding }
		public var wrappedValue: Value {
			get { _binding.wrappedValue }
			nonmutating set { _binding.wrappedValue = newValue }
		}
		public var projectedValue: Binding { self }
	}

	@usableFromInline var technologies: AccessibilityTechnologies?
	@usableFromInline var value: Value
	@usableFromInline var location: AnyObject?
	@usableFromInline var resetValue: Value

	public var wrappedValue: Value {
		get { value }
		nonmutating set {}
	}
	public var projectedValue: Binding {
		let v = value
		return Binding(SwiftUI.Binding(get: { v }, set: { _ in }))
	}

	public init() where Value == Bool {
		self.technologies = nil
		self.value = false
		self.location = nil
		self.resetValue = false
	}
	public init(for technologies: AccessibilityTechnologies) where Value == Bool {
		self.technologies = technologies
		self.value = false
		self.location = nil
		self.resetValue = false
	}
	public init<T: Hashable>() where Value == T? {
		self.technologies = nil
		self.value = nil
		self.location = nil
		self.resetValue = nil
	}
	public init<T: Hashable>(for technologies: AccessibilityTechnologies) where Value == T? {
		self.technologies = technologies
		self.value = nil
		self.location = nil
		self.resetValue = nil
	}
}

extension DynamicTypeSize {
	public var isAccessibilitySize: Bool {
		switch self {
		case .accessibility1, .accessibility2, .accessibility3, .accessibility4, .accessibility5: return true
		default: return false
		}
	}
}

extension ContentSizeCategory {
	public var isAccessibilityCategory: Bool {
		switch self {
		case .accessibilityMedium, .accessibilityLarge, .accessibilityExtraLarge, .accessibilityExtraExtraLarge, .accessibilityExtraExtraExtraLarge: return true
		default: return false
		}
	}
}

extension Text {
	public func accessibilityLabel<S: StringProtocol>(_ label: S) -> Text { self }
	public func accessibilityLabel(_ label: Text) -> Text { self }
	public func accessibilityLabel(_ labelKey: LocalizedStringKey) -> Text { self }
}

extension View {
	public func accessibility(label: Text) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibility(hidden: Bool) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibility(addTraits traits: AccessibilityTraits) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityLabel(_ label: Text) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityLabel(_ labelKey: LocalizedStringKey) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityLabel<S: StringProtocol>(_ label: S) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityHint(_ hint: Text) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityHint<S: StringProtocol>(_ hint: S) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityValue(_ valueDescription: Text) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityValue<S: StringProtocol>(_ value: S) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityHidden(_ hidden: Bool) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityIdentifier(_ identifier: String) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityAddTraits(_ traits: AccessibilityTraits) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityRemoveTraits(_ traits: AccessibilityTraits) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityHeading(_ level: AccessibilityHeadingLevel) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityAction(_ actionKind: AccessibilityActionKind = .default, _ handler: @escaping () -> Void) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityAction<S: StringProtocol>(named name: S, _ handler: @escaping () -> Void) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityScrollAction(_ handler: @escaping (Edge) -> Void) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityAdjustableAction(_ handler: @escaping (AccessibilityAdjustmentDirection) -> Void) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityRespondsToUserInteraction(_ respondsToUserInteraction: Bool = true) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		modifier(AccessibilityAttachmentModifier())
	}
	public func accessibilityFocused(_ condition: AccessibilityFocusState<Bool>.Binding) -> some View { self }
	public func accessibilityFocused<Value: Hashable>(_ binding: AccessibilityFocusState<Value>.Binding, equals value: Value) -> some View { self }
}

extension ModifiedContent where Modifier == AccessibilityAttachmentModifier {
	public func accessibility(hidden: Bool) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
	public func accessibilityLabel<S: StringProtocol>(_ label: S) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
	public func accessibilityHint<S: StringProtocol>(_ hint: S) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
	public func accessibilityValue<S: StringProtocol>(_ value: S) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
	public func accessibilityHidden(_ hidden: Bool) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
	public func accessibilityIdentifier(_ identifier: String) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
	public func accessibilityAddTraits(_ traits: AccessibilityTraits) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
	public func accessibilityRemoveTraits(_ traits: AccessibilityTraits) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
	public func accessibilityHeading(_ level: AccessibilityHeadingLevel) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
	public func accessibilityAction(_ actionKind: AccessibilityActionKind = .default, _ handler: @escaping () -> Void) -> ModifiedContent<Content, AccessibilityAttachmentModifier> { self }
}

extension View {
	public func accessibilityValue(_ valueKey: LocalizedStringKey) -> ModifiedContent<Self, AccessibilityAttachmentModifier> {
		ModifiedContent(content: self, modifier: AccessibilityAttachmentModifier())
	}
}
