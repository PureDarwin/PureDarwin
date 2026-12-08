// Styles.swift - clean-room ButtonStyle, PrimitiveButtonStyle, ProgressViewStyle, ToggleStyle, PickerStyle, ListStyle, FormStyle, LabelStyle protocols and concrete styles
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public struct ButtonStyleConfiguration {
	public struct Label: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public let label: Label
	public let isPressed: Bool
}

public protocol ButtonStyle {
	associatedtype Body: View
	typealias Configuration = ButtonStyleConfiguration
	@ViewBuilder func makeBody(configuration: Self.Configuration) -> Self.Body
}

public struct PrimitiveButtonStyleConfiguration {
	public struct Label: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public let label: Label
	let triggerFn: () -> Void
	public func trigger() { triggerFn() }
}

public protocol PrimitiveButtonStyle {
	associatedtype Body: View
	typealias Configuration = PrimitiveButtonStyleConfiguration
	@ViewBuilder func makeBody(configuration: Self.Configuration) -> Self.Body
}

public struct DefaultButtonStyle: PrimitiveButtonStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}
public struct PlainButtonStyle: PrimitiveButtonStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}
public struct BorderlessButtonStyle: PrimitiveButtonStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}
public struct BorderedButtonStyle: PrimitiveButtonStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}
public struct BorderedProminentButtonStyle: PrimitiveButtonStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}
public struct LinkButtonStyle: PrimitiveButtonStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}

extension PrimitiveButtonStyle where Self == DefaultButtonStyle { public static var automatic: DefaultButtonStyle { DefaultButtonStyle() } }
extension PrimitiveButtonStyle where Self == PlainButtonStyle { public static var plain: PlainButtonStyle { PlainButtonStyle() } }
extension PrimitiveButtonStyle where Self == BorderlessButtonStyle { public static var borderless: BorderlessButtonStyle { BorderlessButtonStyle() } }
extension PrimitiveButtonStyle where Self == BorderedButtonStyle { public static var bordered: BorderedButtonStyle { BorderedButtonStyle() } }
extension PrimitiveButtonStyle where Self == BorderedProminentButtonStyle { public static var borderedProminent: BorderedProminentButtonStyle { BorderedProminentButtonStyle() } }
extension PrimitiveButtonStyle where Self == LinkButtonStyle { public static var link: LinkButtonStyle { LinkButtonStyle() } }

public struct ProgressViewStyleConfiguration {
	public struct Label: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public struct CurrentValueLabel: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public let fractionCompleted: Double?
	public var label: Label?
	public var currentValueLabel: CurrentValueLabel?
}

public protocol ProgressViewStyle {
	associatedtype Body: View
	typealias Configuration = ProgressViewStyleConfiguration
	@ViewBuilder func makeBody(configuration: Self.Configuration) -> Self.Body
}

public struct DefaultProgressViewStyle: ProgressViewStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { EmptyView() }
}
public struct CircularProgressViewStyle: ProgressViewStyle {
	public init() {}
	public init(tint: Color) {}
	public func makeBody(configuration: Configuration) -> some View { EmptyView() }
}
public struct LinearProgressViewStyle: ProgressViewStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { EmptyView() }
}

extension ProgressViewStyle where Self == DefaultProgressViewStyle { public static var automatic: DefaultProgressViewStyle { DefaultProgressViewStyle() } }
extension ProgressViewStyle where Self == CircularProgressViewStyle { public static var circular: CircularProgressViewStyle { CircularProgressViewStyle() } }
extension ProgressViewStyle where Self == LinearProgressViewStyle { public static var linear: LinearProgressViewStyle { LinearProgressViewStyle() } }

public struct ToggleStyleConfiguration {
	public struct Label: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public let label: Label
	@Binding public var isOn: Bool
}

public protocol ToggleStyle {
	associatedtype Body: View
	typealias Configuration = ToggleStyleConfiguration
	@ViewBuilder func makeBody(configuration: Self.Configuration) -> Self.Body
}

public struct DefaultToggleStyle: ToggleStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}
public struct SwitchToggleStyle: ToggleStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}
public struct CheckboxToggleStyle: ToggleStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}
public struct ButtonToggleStyle: ToggleStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.label }
}

extension ToggleStyle where Self == DefaultToggleStyle { public static var automatic: DefaultToggleStyle { DefaultToggleStyle() } }
extension ToggleStyle where Self == SwitchToggleStyle { public static var `switch`: SwitchToggleStyle { SwitchToggleStyle() } }
extension ToggleStyle where Self == CheckboxToggleStyle { public static var checkbox: CheckboxToggleStyle { CheckboxToggleStyle() } }
extension ToggleStyle where Self == ButtonToggleStyle { public static var button: ButtonToggleStyle { ButtonToggleStyle() } }

public protocol PickerStyle {}
public struct DefaultPickerStyle: PickerStyle { public init() {} }
public struct MenuPickerStyle: PickerStyle { public init() {} }
public struct SegmentedPickerStyle: PickerStyle { public init() {} }
public struct RadioGroupPickerStyle: PickerStyle { public init() {} }
public struct InlinePickerStyle: PickerStyle { public init() {} }

extension PickerStyle where Self == DefaultPickerStyle { public static var automatic: DefaultPickerStyle { DefaultPickerStyle() } }
extension PickerStyle where Self == MenuPickerStyle { public static var menu: MenuPickerStyle { MenuPickerStyle() } }
extension PickerStyle where Self == SegmentedPickerStyle { public static var segmented: SegmentedPickerStyle { SegmentedPickerStyle() } }
extension PickerStyle where Self == RadioGroupPickerStyle { public static var radioGroup: RadioGroupPickerStyle { RadioGroupPickerStyle() } }
extension PickerStyle where Self == InlinePickerStyle { public static var inline: InlinePickerStyle { InlinePickerStyle() } }

public protocol ListStyle {}
public struct DefaultListStyle: ListStyle { public init() {} }
public struct PlainListStyle: ListStyle { public init() {} }
public struct InsetListStyle: ListStyle { public init() {} }
public struct BorderedListStyle: ListStyle { public init() {} }
public struct SidebarListStyle: ListStyle { public init() {} }

extension ListStyle where Self == DefaultListStyle { public static var automatic: DefaultListStyle { DefaultListStyle() } }
extension ListStyle where Self == PlainListStyle { public static var plain: PlainListStyle { PlainListStyle() } }
extension ListStyle where Self == InsetListStyle { public static var inset: InsetListStyle { InsetListStyle() } }
extension ListStyle where Self == BorderedListStyle { public static var bordered: BorderedListStyle { BorderedListStyle() } }
extension ListStyle where Self == SidebarListStyle { public static var sidebar: SidebarListStyle { SidebarListStyle() } }

public protocol FormStyle {}
public struct AutomaticFormStyle: FormStyle { public init() {} }
public struct GroupedFormStyle: FormStyle { public init() {} }
public struct ColumnsFormStyle: FormStyle { public init() {} }

extension FormStyle where Self == AutomaticFormStyle { public static var automatic: AutomaticFormStyle { AutomaticFormStyle() } }
extension FormStyle where Self == GroupedFormStyle { public static var grouped: GroupedFormStyle { GroupedFormStyle() } }
extension FormStyle where Self == ColumnsFormStyle { public static var columns: ColumnsFormStyle { ColumnsFormStyle() } }

public struct LabelStyleConfiguration {
	public struct Title: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public struct Icon: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public var title: Title
	public var icon: Icon
}

public protocol LabelStyle {
	associatedtype Body: View
	typealias Configuration = LabelStyleConfiguration
	@ViewBuilder func makeBody(configuration: Self.Configuration) -> Self.Body
}

public struct DefaultLabelStyle: LabelStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { HStack { configuration.icon; configuration.title } }
}
public struct TitleOnlyLabelStyle: LabelStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.title }
}
public struct IconOnlyLabelStyle: LabelStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { configuration.icon }
}
public struct TitleAndIconLabelStyle: LabelStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View { HStack { configuration.icon; configuration.title } }
}

extension LabelStyle where Self == DefaultLabelStyle { public static var automatic: DefaultLabelStyle { DefaultLabelStyle() } }
extension LabelStyle where Self == TitleOnlyLabelStyle { public static var titleOnly: TitleOnlyLabelStyle { TitleOnlyLabelStyle() } }
extension LabelStyle where Self == IconOnlyLabelStyle { public static var iconOnly: IconOnlyLabelStyle { IconOnlyLabelStyle() } }
extension LabelStyle where Self == TitleAndIconLabelStyle { public static var titleAndIcon: TitleAndIconLabelStyle { TitleAndIconLabelStyle() } }

extension View {
	public func buttonStyle<S: PrimitiveButtonStyle>(_ style: S) -> some View {
		_envMod { e in
			e[_ButtonStyleKey.self] = _AnyButtonStyle(native: S.self == DefaultButtonStyle.self || S.self == BorderedButtonStyle.self || S.self == BorderedProminentButtonStyle.self) { label, _, trigger in
				AnyView(style.makeBody(configuration: PrimitiveButtonStyleConfiguration(label: .init(view: label), triggerFn: trigger)))
			}
		}
	}
	public func buttonStyle<S: ButtonStyle>(_ style: S) -> some View {
		_envMod { e in
			e[_ButtonStyleKey.self] = _AnyButtonStyle(native: false) { label, _, _ in
				label
			}
		}
	}
	public func progressViewStyle<S: ProgressViewStyle>(_ style: S) -> some View { self }
	public func toggleStyle<S: ToggleStyle>(_ style: S) -> some View { self }
	public func pickerStyle<S: PickerStyle>(_ style: S) -> some View { self }
	public func listStyle<S: ListStyle>(_ style: S) -> some View { self }
	public func formStyle<S: FormStyle>(_ style: S) -> some View { self }
	public func labelStyle<S: LabelStyle>(_ style: S) -> some View { self }
}

// the button style in effect: native styles keep the system button, the rest draw their body with a hit area over it
struct _AnyButtonStyle {
	let native: Bool
	let body: (AnyView, Bool, @escaping () -> Void) -> AnyView
}

struct _ButtonStyleKey: EnvironmentKey {
	static var defaultValue: _AnyButtonStyle? { nil }
}
