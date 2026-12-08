// Animation.swift - animations are taken in and the change happens at once, withAnimation runs its body
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

@frozen public struct Animation: Equatable, Sendable {
	// one reference, as Apple's
	struct _Value: Equatable { var id: Int, duration: Double }
	@usableFromInline final class _Box: @unchecked Sendable { var v: _Value; init(_ v: _Value) { self.v = v } }
	@usableFromInline var box: _Box
	var id: Int { get { box.v.id } set { if !isKnownUniquelyReferenced(&box) { box = _Box(box.v) }; box.v.id = newValue } }
	var duration: Double { get { box.v.duration } set { if !isKnownUniquelyReferenced(&box) { box = _Box(box.v) }; box.v.duration = newValue } }
	init(id: Int, duration: Double = 0.35) { box = _Box(_Value(id: id, duration: duration)) }
	public static func == (a: Animation, b: Animation) -> Bool { a.box.v == b.box.v }
	public static let `default` = Animation(id: 0)
	public static let linear = Animation(id: 1)
	public static let easeIn = Animation(id: 2)
	public static let easeOut = Animation(id: 3)
	public static let easeInOut = Animation(id: 4)
	public static func linear(duration: Double) -> Animation { Animation(id: 1, duration: duration) }
	public static func easeIn(duration: Double) -> Animation { Animation(id: 2, duration: duration) }
	public static func easeOut(duration: Double) -> Animation { Animation(id: 3, duration: duration) }
	public static func easeInOut(duration: Double) -> Animation { Animation(id: 4, duration: duration) }
	public static let spring = Animation(id: 5)
	public static func spring(response: Double = 0.5, dampingFraction: Double = 0.825, blendDuration: Double = 0) -> Animation { Animation(id: 5, duration: response) }
	public static let bouncy = Animation(id: 5)
	public static let smooth = Animation(id: 5)
	public func delay(_ delay: Double) -> Animation { self }
	public func speed(_ speed: Double) -> Animation { self }
	public func repeatCount(_ count: Int, autoreverses: Bool = true) -> Animation { self }
	public func repeatForever(autoreverses: Bool = true) -> Animation { self }
}

@MainActor
public func withAnimation<Result>(_ animation: Animation? = .default, _ body: () throws -> Result) rethrows -> Result {
	try body()
}

@frozen public struct AnyTransition: Sendable {
	@usableFromInline final class _Box: @unchecked Sendable { let id: Int; init(_ id: Int) { self.id = id } }
	@usableFromInline var box: _Box
	init(id: Int) { self.box = _Box(id) }
	public static let opacity = AnyTransition(id: 0)
	public static let slide = AnyTransition(id: 1)
	public static let scale = AnyTransition(id: 2)
	public static let identity = AnyTransition(id: 3)
	public static func move(edge: Edge) -> AnyTransition { AnyTransition(id: 4) }
	public static func scale(scale: CGFloat, anchor: UnitPoint = .center) -> AnyTransition { AnyTransition(id: 2) }
	public func combined(with other: AnyTransition) -> AnyTransition { self }
	public static func asymmetric(insertion: AnyTransition, removal: AnyTransition) -> AnyTransition { insertion }
	public init<T: Transition>(_ transition: T) { self.box = _Box(0) }
	public static func push(from edge: Edge) -> AnyTransition { AnyTransition(id: 5) }
	public static func offset(x: CGFloat = 0, y: CGFloat = 0) -> AnyTransition { AnyTransition(id: 6) }
	public static func modifier<E: ViewModifier>(active: E, identity: E) -> AnyTransition { AnyTransition(id: 7) }
	public func animation(_ animation: Animation?) -> AnyTransition { self }
}

public struct PlaceholderContentView<Value>: View {
	public typealias Body = Never
	public var body: Never { fatalError("PlaceholderContentView has no body") }
}

public enum TransitionPhase: Hashable, Sendable {
	case willAppear
	case identity
	case didDisappear
	public var isIdentity: Bool { self == .identity }
	public var value: Double {
		switch self {
		case .willAppear: return -1
		case .identity: return 0
		case .didDisappear: return 1
		}
	}
}

public protocol Transition: Sendable {
	associatedtype Body: View
	typealias Content = PlaceholderContentView<Self>
	@ViewBuilder func body(content: Self.Content, phase: TransitionPhase) -> Self.Body
}

extension Transition {
	public func combined<T: Transition>(with other: T) -> some Transition { self }
	public func animation(_ animation: Animation?) -> some Transition { self }
}

public struct MoveTransition: Transition {
	public var edge: Edge
	public init(edge: Edge) { self.edge = edge }
	public func body(content: Content, phase: TransitionPhase) -> some View { content }
}

public struct ScaleTransition: Transition {
	public var scale: Double
	public var anchor: UnitPoint
	public init(_ scale: Double, anchor: UnitPoint = .center) {
		self.scale = scale
		self.anchor = anchor
	}
	public func body(content: Content, phase: TransitionPhase) -> some View { content }
}

public struct OffsetTransition: Transition {
	public var offset: CGSize
	public init(_ offset: CGSize) { self.offset = offset }
	public func body(content: Content, phase: TransitionPhase) -> some View { content }
}

public struct OpacityTransition: Transition {
	public init() {}
	public func body(content: Content, phase: TransitionPhase) -> some View { content }
}

public struct IdentityTransition: Transition {
	public init() {}
	public func body(content: Content, phase: TransitionPhase) -> some View { content }
}

public struct BlurReplaceTransition: Transition {
	public struct Configuration: Equatable, Hashable, Sendable {
		var kind: Int
		public static var downUp: Configuration { Configuration(kind: 0) }
		public static var upUp: Configuration { Configuration(kind: 1) }
	}
	public var configuration: Configuration
	public init(configuration: Configuration = .downUp) { self.configuration = configuration }
	public func body(content: Content, phase: TransitionPhase) -> some View { content }
}

extension View {
	public func animation<V: Equatable>(_ animation: Animation?, value: V) -> some View { modifier(_AnimationModifier(animation: animation, value: value)) }
	public func transition(_ t: AnyTransition) -> some View { self }
}

// views shown when there is nothing to show
public struct ContentUnavailableView<Label: View, Description: View, Actions: View>: View {
	let label: Label
	let description: Description
	let actions: Actions

	public init(@ViewBuilder label: () -> Label, @ViewBuilder description: () -> Description = { EmptyView() }, @ViewBuilder actions: () -> Actions = { EmptyView() }) {
		self.label = label(); self.description = description(); self.actions = actions()
	}

	public var body: some View {
		VStack(spacing: 8) {
			label.font(.title2).foregroundStyle(.secondary)
			description.foregroundStyle(.secondary)
			actions
		}
		.frame(maxWidth: .infinity, maxHeight: .infinity)
	}
}

extension ContentUnavailableView where Label == SwiftUI.Label<Text, Image>, Description == Text?, Actions == EmptyView {
	public init(_ title: LocalizedStringKey, systemImage name: String, description: Text? = nil) {
		self.label = SwiftUI.Label(title, systemImage: name)
		self.description = description
		self.actions = EmptyView()
	}
}

extension ContentUnavailableView where Label == SwiftUI.Label<Text, Image>, Description == Text?, Actions == EmptyView {
	public init(_ title: LocalizedStringKey, image name: String, description: Text? = nil) {
		self.label = SwiftUI.Label(title, systemImage: name)
		self.description = description
		self.actions = EmptyView()
	}
}

extension View {
	public func inspector<Content: View>(isPresented: Binding<Bool>, @ViewBuilder content: () -> Content) -> some View {
		HStack(spacing: 0) {
			self
			if isPresented.wrappedValue { content() }
		}
	}
	public func inspectorColumnWidth(min: CGFloat? = nil, ideal: CGFloat, max: CGFloat? = nil) -> some View { frame(width: ideal) }
}
