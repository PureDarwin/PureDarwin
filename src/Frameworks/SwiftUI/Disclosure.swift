// Disclosure.swift - DisclosureGroup, DisclosureGroupStyle, and _DisclosureIndicator
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public struct DisclosureGroupStyleConfiguration {
	public struct Label: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public struct Content: View, _PDPrimitive {
		let view: AnyView
		public var body: Never { fatalError() }
		func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(view, env) }
	}
	public let label: Label
	public let content: Content
	@Binding public var isExpanded: Bool
}

public protocol DisclosureGroupStyle {
	associatedtype Body: View
	typealias Configuration = DisclosureGroupStyleConfiguration
	@ViewBuilder func makeBody(configuration: Self.Configuration) -> Self.Body
}

public struct AutomaticDisclosureGroupStyle: DisclosureGroupStyle {
	public init() {}
	public func makeBody(configuration: Configuration) -> some View {
		VStack(alignment: .leading, spacing: 4) {
			HStack(spacing: 4) {
				Button(action: { configuration.isExpanded.toggle() }, label: {
					Text(configuration.isExpanded ? "\u{25BE}" : "\u{25B8}")
				})
				configuration.label
			}
			if configuration.isExpanded {
				configuration.content.padding(.leading, 12)
			}
		}
	}
}

extension DisclosureGroupStyle where Self == AutomaticDisclosureGroupStyle {
	public static var automatic: AutomaticDisclosureGroupStyle { AutomaticDisclosureGroupStyle() }
}

public struct _DisclosureIndicator: View {
	public init() {}
	public var body: some View {
		Text("\u{25B8}")
	}
}

struct _AnyDisclosureGroupStyle {
	let body: (DisclosureGroupStyleConfiguration) -> AnyView
}

struct _DisclosureGroupStyleKey: EnvironmentKey {
	static var defaultValue: _AnyDisclosureGroupStyle? { nil }
}

extension EnvironmentValues {
	var _disclosureGroupStyle: _AnyDisclosureGroupStyle? {
		get { self[_DisclosureGroupStyleKey.self] }
		set { self[_DisclosureGroupStyleKey.self] = newValue }
	}
}

extension View {
	public func disclosureGroupStyle<S: DisclosureGroupStyle>(_ style: S) -> some View {
		_envMod { e in
			e[_DisclosureGroupStyleKey.self] = _AnyDisclosureGroupStyle { cfg in
				AnyView(style.makeBody(configuration: cfg))
			}
		}
	}
}

public struct DisclosureGroup<Label: View, Content: View>: View {
	let label: Label
	let content: Content
	let expanded: Binding<Bool>?
	@State private var own = false
	@Environment(\._disclosureGroupStyle) private var style

	public init(isExpanded: Binding<Bool>, @ViewBuilder content: @escaping () -> Content, @ViewBuilder label: () -> Label) {
		self.label = label(); self.content = content(); expanded = isExpanded
	}

	public init(@ViewBuilder content: @escaping () -> Content, @ViewBuilder label: () -> Label) {
		self.label = label(); self.content = content(); expanded = nil
	}

	var isOpen: Bool { expanded?.wrappedValue ?? own }

	public var body: some View {
		let cfg = DisclosureGroupStyleConfiguration(
			label: .init(view: AnyView(label)),
			content: .init(view: AnyView(content)),
			isExpanded: expanded ?? $own
		)
		if let style {
			style.body(cfg)
		} else {
			AutomaticDisclosureGroupStyle().makeBody(configuration: cfg)
		}
	}
}

extension DisclosureGroup where Label == Text {
	public init(_ title: LocalizedStringKey, isExpanded: Binding<Bool>, @ViewBuilder content: @escaping () -> Content) {
		self.init(isExpanded: isExpanded, content: content, label: { Text(title) })
	}
	public init(_ title: LocalizedStringKey, @ViewBuilder content: @escaping () -> Content) {
		self.init(content: content, label: { Text(title) })
	}
}
