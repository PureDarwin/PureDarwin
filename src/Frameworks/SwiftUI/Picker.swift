// Picker.swift - Picker as a pop-up button of the tagged rows in its content
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public struct Picker<Label: View, SelectionValue: Hashable, Content: View>: View, _PDPrimitive {
	var title: String
	var labelText: ((EnvironmentValues) -> String)?
	let selection: Binding<SelectionValue>
	let content: Content
	public var body: Never { fatalError() }

	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var spec = _ControlSpec()
		spec.key = env.identity
		spec.kind = 4
		spec.enabled = env.isEnabledForControls
		let title = labelText?(env) ?? self.title
		var label = title
		var widest = title
		let current = selection.wrappedValue
		for n in _makeNodes(content, env.tag(0)).flatMap({ $0.flat() }) {
			guard let t = n as? _TagNode, let value = t.tag.base as? SelectionValue else { continue }
			let text = Picker.text(of: t.child)
			spec.items.append((text, { selection.wrappedValue = value }))
			if value == current { label = text }
			if text.count > widest.count { widest = text }
		}
		spec.title = label
		let size = _controlSize(0, widest)
		return [_ControlNode(spec) { _ in CGSize(width: size.width + 18, height: size.height) }]
	}

	static func text(of node: _Node) -> String {
		if let t = node as? _TextNode { return t.layout.plain }
		if let w = node as? _Wrap { return text(of: w.child) }
		return ""
	}
}

extension Picker {
	public init(selection: Binding<SelectionValue>, label: Label, @ViewBuilder content: () -> Content) {
		self.title = ""
		self.selection = selection
		self.content = content()
		self.labelText = { env in _makeNodes(label, env).flatMap { $0.flat() }.map { Picker<Text, Int, EmptyView>.text(of: $0) }.joined() }
	}

	public init(selection: Binding<SelectionValue>, @ViewBuilder content: () -> Content, @ViewBuilder label: () -> Label) {
		let l = label()
		self.title = ""
		self.selection = selection
		self.content = content()
		self.labelText = { env in _makeNodes(l, env).flatMap { $0.flat() }.map { Picker<Text, Int, EmptyView>.text(of: $0) }.joined() }
	}
}

extension Picker where Label == Text {
	public init(_ title: LocalizedStringKey, selection: Binding<SelectionValue>, @ViewBuilder content: () -> Content) {
		self.title = title.string; self.selection = selection; self.content = content()
	}
	@_disfavoredOverload
	public init<S: StringProtocol>(_ title: S, selection: Binding<SelectionValue>, @ViewBuilder content: () -> Content) {
		self.title = String(title); self.selection = selection; self.content = content()
	}
}

extension View {
	public func labelsHidden() -> some View { self }
}
