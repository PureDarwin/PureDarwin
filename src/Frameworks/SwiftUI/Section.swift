// Section.swift - Section groups rows under a header, in a list the header is a row of its own
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import Combine

public struct Section<Parent, Content, Footer> {
	let header: Parent?
	let content: Content
	let footer: Footer?
}

extension Section: View, _PDPrimitive where Parent: View, Content: View, Footer: View {
	public typealias Body = Never
	public var body: Never { fatalError() }

	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var out: [_Node] = []
		if let header { out += _makeNodes(header, env.tag(1)) }
		out += _makeNodes(content, env.tag(2))
		if let footer { out += _makeNodes(footer, env.tag(3)) }
		return out
	}
}

extension Section where Parent: View, Content: View, Footer: View {
	public init(@ViewBuilder content: () -> Content, @ViewBuilder header: () -> Parent, @ViewBuilder footer: () -> Footer) {
		self.header = header(); self.content = content(); self.footer = footer()
	}
	public init(header: Parent, footer: Footer, @ViewBuilder content: () -> Content) {
		self.header = header; self.content = content(); self.footer = footer
	}
}

extension Section where Parent: View, Content: View, Footer == EmptyView {
	public init(@ViewBuilder content: () -> Content, @ViewBuilder header: () -> Parent) {
		self.header = header(); self.content = content(); self.footer = nil
	}
	public init(header: Parent, @ViewBuilder content: () -> Content) {
		self.header = header; self.content = content(); self.footer = nil
	}
}

extension Section where Parent == EmptyView, Content: View, Footer == EmptyView {
	public init(@ViewBuilder content: () -> Content) {
		self.header = nil; self.content = content(); self.footer = nil
	}
}

extension Section where Parent == Text, Content: View, Footer == EmptyView {
	public init(_ title: LocalizedStringKey, @ViewBuilder content: () -> Content) {
		self.header = Text(title); self.content = content(); self.footer = nil
	}
	@_disfavoredOverload
	public init<S: StringProtocol>(_ title: S, @ViewBuilder content: () -> Content) {
		self.header = Text(title); self.content = content(); self.footer = nil
	}
}

// what onReceive subscribes to stays alive with the app
enum _Subscriptions {
	nonisolated(unsafe) static var held: [AnyCancellable] = []
}

extension View {
	public func onReceive<P: Publisher>(_ publisher: P, perform action: @escaping (P.Output) -> Void) -> some View where P.Failure == Never {
		_lifecycle(file: #fileID, line: #line, watching: 0) { _, _ in
			_Subscriptions.held.append(publisher.sink(receiveValue: action))
		}
	}
}

@frozen public enum VerticalEdge: Int8, CaseIterable, Sendable {
	case top, bottom

	public struct Set: OptionSet, Sendable {
		public let rawValue: Int8
		public init(rawValue: Int8) { self.rawValue = rawValue }
		public static let top = Set(rawValue: 1)
		public static let bottom = Set(rawValue: 2)
		public static let all: Set = [.top, .bottom]
	}
}

public struct AlternatingRowBackgroundBehavior: Sendable {
	let id: Int
	public static let automatic = AlternatingRowBackgroundBehavior(id: 0)
	public static let enabled = AlternatingRowBackgroundBehavior(id: 1)
	public static let disabled = AlternatingRowBackgroundBehavior(id: 2)
}

extension View {
	public func alternatingRowBackgrounds(_ behavior: AlternatingRowBackgroundBehavior = .enabled) -> some View { self }
}

public struct SearchFieldPlacement: Sendable {
	let id: Int
	public static let automatic = SearchFieldPlacement(id: 0)
	public static let toolbar = SearchFieldPlacement(id: 1)
	public static let sidebar = SearchFieldPlacement(id: 2)
	public static let navigationBarDrawer = SearchFieldPlacement(id: 3)
}

extension View {
	// a text field above the content, in place of the field in the toolbar
	public func searchable(text: Binding<String>, placement: SearchFieldPlacement = .automatic, prompt: LocalizedStringKey = "Search") -> some View {
		VStack(spacing: 4) {
			TextField(prompt, text: text).padding(.horizontal, 8)
			self
		}
	}
	@_disfavoredOverload
	public func searchable<S: StringProtocol>(text: Binding<String>, placement: SearchFieldPlacement = .automatic, prompt: S) -> some View {
		searchable(text: text, placement: placement, prompt: LocalizedStringKey(String(prompt)))
	}
}

// split views: the panes side by side with a divider, which does not move yet
public struct HSplitView<Content: View>: View {
	let content: Content
	public init(@ViewBuilder content: () -> Content) { self.content = content() }
	public var body: some View { HStack(spacing: 0) { content } }
}

public struct VSplitView<Content: View>: View {
	let content: Content
	public init(@ViewBuilder content: () -> Content) { self.content = content() }
	public var body: some View { VStack(spacing: 0) { content } }
}

// scrolling to an id has nothing to scroll to yet
public struct ScrollViewProxy {
	var _id: Int = 0
	public func scrollTo<ID: Hashable>(_ id: ID, anchor: UnitPoint? = nil) {}
}

@frozen public struct ScrollViewReader<Content: View>: View, _PDPrimitive {
	public var content: (ScrollViewProxy) -> Content
	public init(@ViewBuilder content: @escaping (ScrollViewProxy) -> Content) { self.content = content }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] { _makeNodes(content(ScrollViewProxy()), env) }
}

extension View {
	// views in a toolbar become one group of items
	@_disfavoredOverload
	public func toolbar<V: View>(@ViewBuilder content: () -> V) -> some View {
		let v = content()
		return toolbar { ToolbarItemGroup(placement: .automatic) { v } }
	}
}

public struct Form<Content: View>: View {
	let content: Content
	public init(@ViewBuilder content: () -> Content) { self.content = content() }
	public var body: some View { VStack(alignment: .leading, spacing: 8) { content } }
}

public struct LabeledContent<Label: View, Content: View>: View {
	let label: Label
	let content: Content
	public init(@ViewBuilder content: () -> Content, @ViewBuilder label: () -> Label) { self.content = content(); self.label = label() }
	public var body: some View { HStack { label; Spacer(); content } }
}

extension LabeledContent where Label == Text {
	public init(_ title: LocalizedStringKey, @ViewBuilder content: () -> Content) { self.label = Text(title); self.content = content() }
}

extension LabeledContent where Label == Text, Content == Text {
	public init<S: StringProtocol>(_ title: LocalizedStringKey, value: S) { self.label = Text(title); self.content = Text(value) }
}

public struct ButtonRole: Equatable, Sendable {
	let id: Int
	public static let destructive = ButtonRole(id: 0)
	public static let cancel = ButtonRole(id: 1)
	public static let close = ButtonRole(id: 2)
	public static let confirm = ButtonRole(id: 3)
}

extension Button {
	public init(role: ButtonRole?, action: @escaping () -> Void, @ViewBuilder label: () -> Label) { self.init(action: action, label: label) }
}

extension Button where Label == Text {
	public init(_ title: LocalizedStringKey, role: ButtonRole?, action: @escaping () -> Void) { self.init(title, action: action) }
	@_disfavoredOverload
	public init<S: StringProtocol>(_ title: S, role: ButtonRole?, action: @escaping () -> Void) { self.init(title, action: action) }
}

public struct KeyboardShortcut: Sendable {
	public var key: KeyEquivalent
	public var modifiers: EventModifiers
	public init(_ key: KeyEquivalent, modifiers: EventModifiers = .command) { self.key = key; self.modifiers = modifiers }
	public static let defaultAction = KeyboardShortcut(.return, modifiers: [])
	public static let cancelAction = KeyboardShortcut(.escape, modifiers: [])
}

extension View {
	public func keyboardShortcut(_ shortcut: KeyboardShortcut) -> some View { keyboardShortcut(shortcut.key, modifiers: shortcut.modifiers) }
}

public struct ControlGroup<Content: View>: View {
	let content: Content
	public init(@ViewBuilder content: () -> Content) { self.content = content() }
	public var body: some View { HStack(spacing: 0) { content } }
}

public struct Stepper<Label: View>: View {
	let label: Label
	let increment: () -> Void
	let decrement: () -> Void
	let valueText: String?

	public var body: some View {
		HStack {
			label
			if let valueText { Text(valueText) }
			Button("-", action: decrement)
			Button("+", action: increment)
		}
	}
}

extension Stepper where Label == Text {
	public init<V: Strideable>(_ title: LocalizedStringKey, value: Binding<V>, in bounds: ClosedRange<V>, step: V.Stride = 1) {
		label = Text(title)
		valueText = "\(value.wrappedValue)"
		increment = { let n = value.wrappedValue.advanced(by: step); if bounds.contains(n) { value.wrappedValue = n } }
		decrement = { let n = value.wrappedValue.advanced(by: -step); if bounds.contains(n) { value.wrappedValue = n } }
	}
	public init<V: Strideable>(_ title: LocalizedStringKey, value: Binding<V>, step: V.Stride = 1) {
		label = Text(title)
		valueText = "\(value.wrappedValue)"
		increment = { value.wrappedValue = value.wrappedValue.advanced(by: step) }
		decrement = { value.wrappedValue = value.wrappedValue.advanced(by: -step) }
	}
}

extension Stepper {
	public init<V: Strideable>(value: Binding<V>, in bounds: ClosedRange<V>, step: V.Stride = 1, @ViewBuilder label: () -> Label) {
		self.label = label()
		valueText = nil
		increment = { let n = value.wrappedValue.advanced(by: step); if bounds.contains(n) { value.wrappedValue = n } }
		decrement = { let n = value.wrappedValue.advanced(by: -step); if bounds.contains(n) { value.wrappedValue = n } }
	}
}

extension Image {
	public init(nsImage: NSImage) { self.init(provider: _Provider(nil, nil, image: nsImage)) }
}

// named images come from the bundle's image files, then from AppKit's named images
func _loadImage(_ name: String, _ bundle: Bundle?) -> AnyObject? {
	if let bundle, let i = bundle.image(forResource: name) { return i }
	return NSImage(named: NSImage.Name(name))
}

func _imageFromCG(_ cg: CGImage, _ scale: CGFloat) -> AnyObject {
	let s = max(scale, 0.01)
	return NSImage(cgImage: cg, size: NSSize(width: CGFloat(CGImageGetWidth(cg)) / s, height: CGFloat(CGImageGetHeight(cg)) / s))
}

func _imageSize(_ i: AnyObject) -> CGSize { (i as? NSImage)?.size ?? .zero }

extension Section where Parent == EmptyView, Content: View, Footer: View {
	public init(footer: Footer, @ViewBuilder content: () -> Content) {
		self.header = nil
		self.content = content()
		self.footer = footer
	}
	public init(@ViewBuilder content: () -> Content, @ViewBuilder footer: () -> Footer) {
		self.header = nil
		self.content = content()
		self.footer = footer()
	}
}
