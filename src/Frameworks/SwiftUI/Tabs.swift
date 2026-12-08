// Tabs.swift - TabContent and Tab, the tabs of a TabView built from tab content
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

// each tab content shows as views with a tab item and a tag, which TabView already lays out
public protocol TabContent<TabValue> {
	associatedtype TabValue: Hashable
	associatedtype _IdentifiedView: View
	var _identifiedView: _IdentifiedView { get }
}

public struct TabRole: Hashable, Sendable {
	let id: Int
	public static var search: TabRole { TabRole(id: 0) }
}

// the label of a tab made from a title and an image name
public struct DefaultTabLabel: View {
	let title: String
	let image: String?
	public var body: some View {
		if let image { Label(title, systemImage: image) } else { Text(title) }
	}
}

public struct Tab<Value: Hashable, Content: View, Label: View>: TabContent {
	public typealias TabValue = Value
	let value: Value
	let content: Content
	let label: Label
	public var _identifiedView: some View { content.tabItem { label }.tag(value) }
}

extension Tab {
	public init(value: Value, @ViewBuilder content: () -> Content, @ViewBuilder label: () -> Label) {
		self.value = value
		self.content = content()
		self.label = label()
	}
}

extension Tab where Label == DefaultTabLabel {
	public init<S: StringProtocol>(_ title: S, image: String, value: Value, @ViewBuilder content: () -> Content) {
		self.value = value
		self.content = content()
		self.label = DefaultTabLabel(title: String(title), image: image)
	}
	public init(value: Value, role: TabRole?, @ViewBuilder content: () -> Content) {
		self.value = value
		self.content = content()
		self.label = DefaultTabLabel(title: "", image: role == .search ? "magnifyingglass" : nil)
	}
}

public struct AnyTabContent<TabValue: Hashable>: TabContent {
	let view: AnyView
	public init<C: TabContent>(_ content: C) where C.TabValue == TabValue { view = AnyView(content._identifiedView) }
	public var _identifiedView: AnyView { view }
}

// several tab contents in a row, as a builder block makes them
public struct _TupleTabContent<TabValue: Hashable, T>: TabContent {
	let value: T
	public init(_ value: T) { self.value = value }
	public var _identifiedView: AnyView {
		let parts = Mirror(reflecting: value).children.compactMap { ($0.value as? any TabContent).map { AnyView($0._identifiedView) } }
		return AnyView(ForEach(parts.indices, id: \.self) { parts[$0] })
	}
}

extension ForEach: TabContent where Content: TabContent {
	public typealias TabValue = Content.TabValue
	public var _identifiedView: AnyView {
		let make = content
		return AnyView(ForEach<Data, ID, AnyView>(data: data, idKey: idKey, content: { AnyView(make($0)._identifiedView) }))
	}
}

struct _ModifiedTabContent<C: TabContent>: TabContent {
	typealias TabValue = C.TabValue
	let content: C
	var _identifiedView: C._IdentifiedView { content._identifiedView }
}

extension TabContent {
	public func accessibilityIdentifier(_ identifier: String, isEnabled: Bool = true) -> some TabContent<TabValue> {
		_ModifiedTabContent(content: self)
	}
}

@resultBuilder
public struct TabContentBuilder<TabValue: Hashable> {
	// the view a TabView shows for its tab content
	public struct Content<C: TabContent>: View where C.TabValue == TabValue {
		let content: C
		public var body: some View { content._identifiedView }
	}
	public static func buildExpression<C: TabContent>(_ content: C) -> C where C.TabValue == TabValue { content }
	public static func buildBlock<C: TabContent>(_ content: C) -> C where C.TabValue == TabValue { content }
	public static func buildBlock<each C: TabContent>(_ content: repeat each C) -> _TupleTabContent<TabValue, (repeat each C)> {
		_TupleTabContent((repeat each content))
	}
	public static func buildIf<C: TabContent>(_ content: C?) -> AnyTabContent<TabValue> where C.TabValue == TabValue {
		content.map { AnyTabContent($0) } ?? AnyTabContent(_TupleTabContent<TabValue, ()>(()))
	}
	public static func buildEither<C: TabContent>(first: C) -> AnyTabContent<TabValue> where C.TabValue == TabValue { AnyTabContent(first) }
	public static func buildEither<C: TabContent>(second: C) -> AnyTabContent<TabValue> where C.TabValue == TabValue { AnyTabContent(second) }
}

extension TabView {
	public init<C: TabContent>(selection: Binding<SelectionValue>, @TabContentBuilder<SelectionValue> content: () -> C) where Content == TabContentBuilder<SelectionValue>.Content<C> {
		self.selection = selection
		self.content = TabContentBuilder<SelectionValue>.Content(content: content())
	}
	public init(selection: Binding<SelectionValue>?, @ViewBuilder content: () -> Content) {
		self.selection = selection
		self.content = content()
	}
}

public struct SidebarAdaptableTabViewStyle: TabViewStyle {
	public init() {}
}
