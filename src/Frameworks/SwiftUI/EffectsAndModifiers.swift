// EffectsAndModifiers.swift - clean-room effects, prominence, text selectability, control group styles and View modifiers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import AppKit

@frozen public struct _HueRotationEffect: ViewModifier, Equatable, Sendable {
	public var angle: Angle
	public init(angle: Angle) { self.angle = angle }
	public func body(content: Content) -> some View { content }
}

@frozen public struct _BlurEffect: ViewModifier, Equatable, Sendable {
	public var radius: CGFloat
	public var isOpaque: Bool
	public init(radius: CGFloat, isOpaque: Bool = false) {
		self.radius = radius
		self.isOpaque = isOpaque
	}
	public func body(content: Content) -> some View { content }
}

@frozen public struct _ColorMatrix: ShapeStyle, Equatable, Sendable {
	public init() {}
}

@frozen public struct _ContainerShapeModifier<T: InsettableShape>: ViewModifier {
	public var shape: T
	public init(shape: T) { self.shape = shape }
	public func body(content: Content) -> some View { content }
}

@frozen public struct SafeAreaPaddingModifier: ViewModifier {
	public var edges: Edge.Set
	public var insets: EdgeInsets?
	public init(edges: Edge.Set = .all, insets: EdgeInsets? = nil) {
		self.edges = edges
		self.insets = insets
	}
	public func body(content: Content) -> some View {
		if let insets {
			content.padding(insets)
		} else {
			content
		}
	}
}

public struct IsAuxiliaryContentTraitKey: Sendable {
	public static let defaultValue: Bool = false
}

public enum Prominence: Hashable, Sendable {
	case standard
	case increased
}

public struct BackgroundProminence: Hashable, Sendable {
	let raw: Int
	public static let standard = BackgroundProminence(raw: 0)
	public static let increased = BackgroundProminence(raw: 1)
}

private struct _BackgroundProminenceKey: EnvironmentKey {
	static var defaultValue: BackgroundProminence { .standard }
}

public struct WithCurrentWindowAction {
	public init() {}
	public func callAsFunction(_ action: (NSWindow?) -> Void) {
		action(NSApp.keyWindow ?? NSApp.mainWindow)
	}
}

private struct _WithCurrentWindowKey: EnvironmentKey {
	static var defaultValue: WithCurrentWindowAction { WithCurrentWindowAction() }
}

extension EnvironmentValues {
	public var backgroundProminence: BackgroundProminence {
		get { self[_BackgroundProminenceKey.self] }
		set { self[_BackgroundProminenceKey.self] = newValue }
	}
	public var withCurrentWindow: WithCurrentWindowAction {
		get { self[_WithCurrentWindowKey.self] }
	}
}

public protocol TextSelectability {
	static var allowsSelection: Bool { get }
}

public struct EnabledTextSelectability: TextSelectability {
	public init() {}
	public static var allowsSelection: Bool { true }
}

public struct DisabledTextSelectability: TextSelectability {
	public init() {}
	public static var allowsSelection: Bool { false }
}

extension TextSelectability where Self == EnabledTextSelectability {
	public static var enabled: EnabledTextSelectability { EnabledTextSelectability() }
}

extension TextSelectability where Self == DisabledTextSelectability {
	public static var disabled: DisabledTextSelectability { DisabledTextSelectability() }
}

public struct ControlGroupStyleConfiguration {
	public struct Content: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public let content: Content
}

public protocol ControlGroupStyle {
	associatedtype Body: View
	typealias Configuration = ControlGroupStyleConfiguration
	@ViewBuilder func makeBody(configuration: Self.Configuration) -> Self.Body
}

public struct NavigationControlGroupStyle: ControlGroupStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.content }
}

extension ControlGroupStyle where Self == NavigationControlGroupStyle {
	public static var navigation: NavigationControlGroupStyle { NavigationControlGroupStyle() }
}

extension KeyEquivalent {
	public static var space: KeyEquivalent { KeyEquivalent(" ") }
	public static var leftArrow: KeyEquivalent { KeyEquivalent("\u{F702}") }
	public static var rightArrow: KeyEquivalent { KeyEquivalent("\u{F703}") }
}

extension ContentShapeKinds {
	public static var focusEffect: ContentShapeKinds { ContentShapeKinds(rawValue: 1 << 5) }
}

extension Font {
	public func smallCaps() -> Font { self }
}

extension Text {
	public func fontDesign(_ design: Font.Design?) -> Text { self }
}

extension View {
	public func background<S: ShapeStyle, T: InsettableShape>(_ style: S, in shape: T, fillStyle: FillStyle = FillStyle()) -> some View {
		background(shape.fill(style))
	}
	public func cornerRadius(_ radius: CGFloat, antialiased: Bool) -> some View {
		clipShape(RoundedRectangle(cornerRadius: radius))
	}
	public func help(_ text: Text) -> some View { self }
	public func monospacedDigit() -> some View { self }
	public func textSelection<S: TextSelectability>(_ selectability: S) -> some View { self }
	public func controlGroupStyle<S: ControlGroupStyle>(_ style: S) -> some View { self }
	public func onExitCommand(perform action: (() -> Void)?) -> some View { self }
	public func onDeleteCommand(perform action: (() -> Void)?) -> some View { self }
	public func focusScope(_ namespace: Namespace.ID) -> some View { self }
	public func prefersDefaultFocus(_ prefersDefaultFocus: Bool = true, in namespace: Namespace.ID) -> some View { self }
	public func disableAutocorrection(_ disable: Bool?) -> some View { self }
	public func scrollIndicatorsFlash(onAppear: Bool) -> some View { self }
	public func accessibilityRepresentation<V: View>(@ViewBuilder representation: () -> V) -> some View { self }
	public func formInsets(_ edges: Edge.Set, _ length: CGFloat) -> some View {
		padding(edges, length)
	}
	public func alignmentGuide(_ g: HorizontalAlignment, computeValue: @escaping (ViewDimensions) -> CGFloat) -> some View { modifier(_AlignmentWritingModifier(computeValue: computeValue)) }
	public func alignmentGuide(_ g: VerticalAlignment, computeValue: @escaping (ViewDimensions) -> CGFloat) -> some View { modifier(_AlignmentWritingModifier(computeValue: computeValue)) }
	public func contextAction<T: Hashable>(forSelectionType itemType: T.Type, action: @escaping (Set<T>) -> Void) -> some View { self }
	public func alert<E: LocalizedError, A: View>(isPresented: Binding<Bool>, error: E?, @ViewBuilder actions: () -> A) -> some View { self }
	public func confirmationDialog<A: View, M: View>(_ titleKey: LocalizedStringKey, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic, @ViewBuilder actions: () -> A, @ViewBuilder message: () -> M) -> some View { self }
	public func confirmationDialog<S: StringProtocol, A: View, M: View>(_ title: S, isPresented: Binding<Bool>, titleVisibility: Visibility = .automatic, @ViewBuilder actions: () -> A, @ViewBuilder message: () -> M) -> some View { self }
}

public protocol AlignmentID {
	static func defaultValue(in context: ViewDimensions) -> CGFloat
	static func _combineExplicit(childValue: CGFloat, _ n: Int, into parentValue: inout CGFloat?)
}

extension AlignmentID {
	public static func _combineExplicit(childValue: CGFloat, _ n: Int, into parentValue: inout CGFloat?) {
		if let p = parentValue {
			parentValue = (p * CGFloat(n) + childValue) / CGFloat(n + 1)
		} else {
			parentValue = childValue
		}
	}
}

extension HorizontalAlignment {
	public init(_ id: AlignmentID.Type) { self.init(id: Int(bitPattern: ObjectIdentifier(id))) }
	public static var listRowSeparatorLeading: HorizontalAlignment { .leading }
}

extension VerticalAlignment {
	public init(_ id: AlignmentID.Type) { self.init(id: Int(bitPattern: ObjectIdentifier(id))) }
}

extension Label where Title == Text, Icon == Image {
	public init(_ titleKey: LocalizedStringKey, image name: String) {
		self.init(title: { Text(titleKey) }, icon: { Image(name) })
	}
}

extension Text {
	public init(_ image: Image) {
		self.init(verbatim: "")
	}
}

public struct GlassButtonStyle: PrimitiveButtonStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}

public struct GlassProminentButtonStyle: PrimitiveButtonStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}

extension PrimitiveButtonStyle where Self == GlassButtonStyle {
	public static var glass: GlassButtonStyle { GlassButtonStyle() }
}

extension PrimitiveButtonStyle where Self == GlassProminentButtonStyle {
	public static var glassProminent: GlassProminentButtonStyle { GlassProminentButtonStyle() }
}

public struct ButtonSizing: Hashable, Sendable {
	let raw: Int
	public static let automatic = ButtonSizing(raw: 0)
	public static let fitted = ButtonSizing(raw: 1)
	public static let flexible = ButtonSizing(raw: 2)
}

public struct MeshGradient: ShapeStyle, View, _PDPrimitive, Sendable {
	public enum Locations: Sendable {
		case points([SIMD2<Float>])
	}
	public enum Colors: Sendable {
		case colors([Color])
	}
	let background: Color
	public init(width: Int, height: Int, locations: Locations, colors: Colors, background: Color = .clear, smoothsColors: Bool = true, colorSpace: Gradient.ColorSpace = .device) {
		self.background = background
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { [_ColorNode(background.resolve(env.colorScheme))] }
}

public struct _TaskModifier2: ViewModifier {
	@_silgen_name("$s7SwiftUI14_TaskModifier2V4name18executorPreference8priority6actionACSS_Sch_pSgScPyyYaYAcntcfC")
	public init(name: String, executorPreference: (any TaskExecutor)?, priority: TaskPriority, action: @escaping @Sendable () async -> Void) {}
	public func body(content: Content) -> some View { content }
}

public struct Subview: View, _PDPrimitive {
	let view: AnyView
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
}

public struct SubviewsCollection: Collection {
	let items: [Subview]
	public var startIndex: Int { items.startIndex }
	public var endIndex: Int { items.endIndex }
	public func index(after i: Int) -> Int { items.index(after: i) }
	public subscript(position: Int) -> Subview { items[position] }
}

public struct SubviewsCollectionSlice: Collection {
	let items: ArraySlice<Subview>
	public var startIndex: Int { items.startIndex }
	public var endIndex: Int { items.endIndex }
	public func index(after i: Int) -> Int { items.index(after: i) }
	public subscript(position: Int) -> Subview { items[position] }
}

public struct GroupElementsOfContent<Base: View, Result: View>: View {
	let base: Base
	let transform: (SubviewsCollection) -> Result
	public var body: some View {
		transform(SubviewsCollection(items: [Subview(view: AnyView(base))]))
	}
}

extension Group {
	public init<Base: View, Result: View>(subviews view: Base, @ViewBuilder transform: @escaping (SubviewsCollection) -> Result) where Content == GroupElementsOfContent<Base, Result> {
		self.content = GroupElementsOfContent(base: view, transform: transform)
	}
}

extension View {
	public func buttonSizing(_ sizing: ButtonSizing) -> some View { self }
	public func safeAreaBar<V: View>(edge: VerticalEdge, alignment: HorizontalAlignment = .center, spacing: CGFloat? = nil, @ViewBuilder content: () -> V) -> some View {
		// a bar laid out like a safe area inset: it takes its length at the edge, the view the rest
		let bar = content()
		return _mod { env, child in _SafeAreaInsetNode(child(env), _makeNode(bar, env), vertical: true, leadingEdge: edge == .top, alignment: Alignment(horizontal: alignment, vertical: .center), spacing: spacing ?? 0) }
	}
	public func sectionActions<Content: View>(@ViewBuilder content: () -> Content) -> some View { self }
	public func onModifierKeysChanged(mask: EventModifiers = EventModifiers(rawValue: 0xFF), initial: Bool = true, _ action: @escaping (EventModifiers, EventModifiers) -> Void) -> some View { self }
}
