// TabView.swift - TabView, the tab items as a row of buttons above the selected tab
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

// a node that is a tab's content with the label of its tab item
final class _TabItemNode: _Wrap {
	let title: String
	init(_ c: _Node, _ title: String) { self.title = title; super.init(c) }
	override var forwardsStack: Bool { true }
}

func _firstText(_ n: _Node) -> String {
	if let t = n as? _TextNode { return t.layout.plain }
	if let w = n as? _Wrap { return _firstText(w.child) }
	if let s = n as? _StackNode { for k in s.kids { let t = _firstText(k); if !t.isEmpty { return t } } }
	return ""
}

extension View {
	public func tabItem<V: View>(@ViewBuilder _ label: () -> V) -> some View {
		let l = label()
		return _mod { env, child in
			let text = _makeNodes(l, env).flatMap { $0.flat() }.map { _firstText($0) }.first { !$0.isEmpty } ?? ""
			return _TabItemNode(child(env), text)
		}
	}
}

public struct TabView<SelectionValue: Hashable, Content: View>: View, _PDPrimitive {
	let selection: Binding<SelectionValue>?
	let content: Content
	public var body: Never { fatalError() }

	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		let tabs = _makeNodes(content, env.tag(0)).flatMap { $0.flat() }
		let key = "tab|\(env.identity)"
		var index = (env.runtime?.seen[key] as? Int) ?? 0
		if let sel = selection?.wrappedValue {
			for (i, t) in tabs.enumerated() { if let tag = (t as? _TabItemNode).flatMap({ ($0.child as? _TagNode)?.tag.base as? SelectionValue }), tag == sel { index = i } }
		}
		index = min(max(index, 0), max(tabs.count - 1, 0))
		var buttons: [_Node] = []
		for (i, t) in tabs.enumerated() {
			var spec = _ControlSpec()
			spec.key = env.identity &* 31 &+ i
			spec.kind = 0
			spec.title = (t as? _TabItemNode)?.title ?? "Tab"
			spec.enabled = i != index
			let rt = env.runtime, node = env.viewNode
			let select = selection
			let tagValue = ((t as? _TabItemNode)?.child as? _TagNode)?.tag.base as? SelectionValue
			spec.action = {
				rt?.seen[key] = i
				if let tagValue { select?.wrappedValue = tagValue }
				rt?.markDirty(node)
			}
			let size = _controlSize(0, spec.title)
			buttons.append(_ControlNode(spec) { _ in size })
		}
		let bar = _StackNode(axis: .horizontal, kids: [_SpacerNode(nil)] + buttons + [_SpacerNode(nil)], spacing: 8, alignment: .center, lazy: false)
		var kids: [_Node] = [_PaddingNode(bar, 6, 10, 6, 10), _FrameNode(_ColorNode(_sepColor(env)), nil, 1, .center)]
		if !tabs.isEmpty { kids.append(_grow(tabs[index])) }
		return [_StackNode(axis: .vertical, kids: kids, spacing: 0, alignment: .center, lazy: true)]
	}
}

extension TabView where SelectionValue == Int {
	public init(@ViewBuilder content: () -> Content) { selection = nil; self.content = content() }
}

extension TabView {
}
