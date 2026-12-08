// Modifiers2.swift - modifiers that are taken in with no effect yet, and the small types they name
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public enum ControlSize: CaseIterable, Hashable, Sendable { case mini, small, regular, large, extraLarge }

public struct SymbolRenderingMode: Sendable {
	let id: Int
	public static let monochrome = SymbolRenderingMode(id: 0)
	public static let multicolor = SymbolRenderingMode(id: 1)
	public static let hierarchical = SymbolRenderingMode(id: 2)
	public static let palette = SymbolRenderingMode(id: 3)
}

public struct PresentationDetent: Hashable, Sendable {
	let id: Int
	public static let medium = PresentationDetent(id: 0)
	public static let large = PresentationDetent(id: 1)
}







public protocol MenuStyle {}

public struct DefaultMenuStyle: MenuStyle { public init() {} }
public struct ButtonMenuStyle: MenuStyle { public init() {} }
public struct BorderlessButtonMenuStyle: MenuStyle { public init() {} }

extension MenuStyle where Self == DefaultMenuStyle { public static var automatic: DefaultMenuStyle { DefaultMenuStyle() } }
extension MenuStyle where Self == ButtonMenuStyle { public static var button: ButtonMenuStyle { ButtonMenuStyle() } }
extension MenuStyle where Self == BorderlessButtonMenuStyle { public static var borderlessButton: BorderlessButtonMenuStyle { BorderlessButtonMenuStyle() } }



public struct SubmitLabel: Sendable {
	let id: Int
	public static let done = SubmitLabel(id: 0)
	public static let go = SubmitLabel(id: 1)
	public static let search = SubmitLabel(id: 2)
	public static let next = SubmitLabel(id: 3)
}

public struct KeyPress { public enum Result: Sendable { case handled, ignored } }

@frozen
@propertyWrapper
public struct FocusState<Value: Hashable>: DynamicProperty {
	@usableFromInline internal var value: Value
	@usableFromInline internal var location: AnyLocation<Value>?
	@usableFromInline internal var resetValue: Value

	public init() where Value == Bool {
		self.value = false
		self.location = AnyLocation(false)
		self.resetValue = false
	}
	public init<T: Hashable>() where Value == T? {
		self.value = nil
		self.location = AnyLocation(nil)
		self.resetValue = nil
	}
	public var wrappedValue: Value {
		get { location?.get() ?? value }
		nonmutating set { location?.set(newValue) }
	}
	public var projectedValue: Binding {
		let loc = location ?? AnyLocation(value)
		return Binding(_binding: SwiftUI.Binding(get: { loc.get() }, set: { loc.set($0) }))
	}

	@frozen
	@propertyWrapper
	public struct Binding {
		@usableFromInline internal var _binding: SwiftUI.Binding<Value>
		public var wrappedValue: Value {
			get { _binding.wrappedValue }
			nonmutating set { _binding.wrappedValue = newValue }
		}
		public var projectedValue: Binding { self }
	}
}

extension FocusState: _PDBindable {
	func _bind(_ b: _Binder) {
		guard let rt = b.runtime, let loc = location else { return }
		if let existing = rt.states[b.key] as? AnyLocation<Value> {
			if existing !== loc { loc.target = existing }
			existing.owner = b.env.viewNode
		} else {
			rt.states[b.key] = loc
			loc.owner = b.env.viewNode
		}
	}
}

extension View {
	public func scaleEffect(_ scale: CGFloat, anchor: UnitPoint = .center) -> some View { modifier(_ScaleEffect(scale: CGSize(width: scale, height: scale), anchor: anchor)) }
	public func scaleEffect(x: CGFloat = 1, y: CGFloat = 1, anchor: UnitPoint = .center) -> some View { modifier(_ScaleEffect(scale: CGSize(width: x, height: y), anchor: anchor)) }
	public func rotationEffect(_ angle: Angle, anchor: UnitPoint = .center) -> some View { modifier(_RotationEffect(angle: angle, anchor: anchor)) }
	public func blur(radius: CGFloat, opaque: Bool = false) -> some View { self }
	public func brightness(_ amount: Double) -> some View { modifier(_BrightnessEffect(amount: amount)) }
	public func saturation(_ amount: Double) -> some View { self }
	public func contrast(_ amount: Double) -> some View { self }
	public func hidden() -> some View { modifier(_HiddenModifier()) }
	public func autocorrectionDisabled(_ disable: Bool = true) -> some View { self }
	public func focusable(_ isFocusable: Bool = true) -> some View { self }
	public func focused(_ binding: FocusState<Bool>.Binding) -> some View { self }
	public func onKeyPress(_ key: KeyEquivalent, action: @escaping () -> KeyPress.Result) -> some View { self }
	public func accessibilityLabel(_ label: LocalizedStringKey) -> some View { self }
	public func accessibilityIdentifier(_ identifier: String) -> some View { self }
	public func tint(_ tint: Color?) -> some View { self }
	public func accentColor(_ accentColor: Color?) -> some View { self }
	public func navigationSubtitle(_ subtitle: LocalizedStringKey) -> some View { self }
	public func toolbarBackground(_ visibility: Visibility, for bars: Any...) -> some View { self }
	public func presentationDetents(_ detents: Set<PresentationDetent>) -> some View { self }
	public func interactiveDismissDisabled(_ isDisabled: Bool = true) -> some View { self }
	public func submitLabel(_ label: SubmitLabel) -> some View { self }
	public func scrollContentBackground(_ visibility: Visibility) -> some View { self }
	public func scrollDisabled(_ disabled: Bool) -> some View { self }
	public func symbolRenderingMode(_ mode: SymbolRenderingMode?) -> some View { self }
	public func controlSize(_ controlSize: ControlSize) -> some View { self }
	public func menuStyle<S: MenuStyle>(_ style: S) -> some View { self }
}

extension Image {
	public func imageScale(_ scale: Image.Scale) -> some View { self }
	public enum Scale: Sendable { case small, medium, large }
}

public struct SubmitTriggers: OptionSet, Sendable {
	public let rawValue: Int
	public init(rawValue: Int) { self.rawValue = rawValue }
	public static let text = SubmitTriggers(rawValue: 1)
	public static let search = SubmitTriggers(rawValue: 2)
}

extension View {
	public func onSubmit(of triggers: SubmitTriggers, _ action: @escaping () -> Void) -> some View { onSubmit(action) }
}
