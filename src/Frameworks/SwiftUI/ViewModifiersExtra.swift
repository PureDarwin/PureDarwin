// ViewModifiersExtra.swift - additional standard View modifiers and supporting value types
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public struct ScrollBounceBehavior: Hashable, Sendable {
	let raw: Int
	public static let automatic = ScrollBounceBehavior(raw: 0)
	public static let always = ScrollBounceBehavior(raw: 1)
	public static let basedOnSize = ScrollBounceBehavior(raw: 2)
}

public struct PresentationAdaptation: Hashable, Sendable {
	let raw: Int
	public static let automatic = PresentationAdaptation(raw: 0)
	public static let none = PresentationAdaptation(raw: 1)
	public static let popover = PresentationAdaptation(raw: 2)
	public static let sheet = PresentationAdaptation(raw: 3)
	public static let fullScreenCover = PresentationAdaptation(raw: 4)
}

public struct ToolbarTitleDisplayMode: Hashable, Sendable {
	let raw: Int
	public static let automatic = ToolbarTitleDisplayMode(raw: 0)
	public static let large = ToolbarTitleDisplayMode(raw: 1)
	public static let inlineLarge = ToolbarTitleDisplayMode(raw: 2)
	public static let inline = ToolbarTitleDisplayMode(raw: 3)
}

public struct ContentMarginPlacement: Hashable, Sendable {
	let raw: Int
	public static let automatic = ContentMarginPlacement(raw: 0)
	public static let scrollContent = ContentMarginPlacement(raw: 1)
	public static let scrollIndicators = ContentMarginPlacement(raw: 2)
}

@frozen public enum HorizontalEdge: Int8, CaseIterable, Hashable, Sendable {
	case leading, trailing
	public struct Set: OptionSet, Sendable {
		public let rawValue: Int8
		public init(rawValue: Int8) { self.rawValue = rawValue }
		public static let leading = Set(rawValue: 1)
		public static let trailing = Set(rawValue: 2)
		public static let all: Set = [.leading, .trailing]
	}
}

public struct SymbolVariants: Hashable, Sendable {
	let raw: Int
	public static let none = SymbolVariants(raw: 0)
	public static let circle = SymbolVariants(raw: 1)
	public static let square = SymbolVariants(raw: 2)
	public static let rectangle = SymbolVariants(raw: 3)
	public static let fill = SymbolVariants(raw: 4)
	public static let slash = SymbolVariants(raw: 5)
	public var circle: SymbolVariants { .circle }
	public var square: SymbolVariants { .square }
	public var rectangle: SymbolVariants { .rectangle }
	public var fill: SymbolVariants { .fill }
	public var slash: SymbolVariants { .slash }
	public func contains(_ other: SymbolVariants) -> Bool { raw == other.raw }
}

public struct AccessibilityChildBehavior: Hashable, Sendable {
	let raw: Int
	public static let ignore = AccessibilityChildBehavior(raw: 0)
	public static let contain = AccessibilityChildBehavior(raw: 1)
	public static let combine = AccessibilityChildBehavior(raw: 2)
}

public struct GestureMask: OptionSet, Sendable {
	public let rawValue: UInt32
	public init(rawValue: UInt32) { self.rawValue = rawValue }
	public static let none: GestureMask = []
	public static let gesture = GestureMask(rawValue: 1)
	public static let subviews = GestureMask(rawValue: 2)
	public static let all: GestureMask = [.gesture, .subviews]
}

public struct Anchor<Value> {
	public struct Source {
		let rect: CGRect?
		public static var bounds: Anchor<CGRect>.Source { Anchor<CGRect>.Source(rect: nil) }
		public static func rect(_ r: CGRect) -> Anchor<CGRect>.Source { Anchor<CGRect>.Source(rect: r) }
	}
}

public enum PopoverAttachmentAnchor {
	case rect(Anchor<CGRect>.Source)
	case point(UnitPoint)
}

public struct Alert {
	public struct Button {
		let label: Text
		let action: (() -> Void)?
		public static func `default`(_ label: Text, action: (() -> Void)? = {}) -> Button { Button(label: label, action: action) }
		public static func cancel(_ label: Text, action: (() -> Void)? = {}) -> Button { Button(label: label, action: action) }
		public static func cancel(_ action: (() -> Void)? = {}) -> Button { Button(label: Text("Cancel"), action: action) }
		public static func destructive(_ label: Text, action: (() -> Void)? = {}) -> Button { Button(label: label, action: action) }
	}
	public init(title: Text, message: Text? = nil, dismissButton: Button? = nil) {}
	public init(title: Text, message: Text? = nil, primaryButton: Button, secondaryButton: Button) {}
}

extension View {
	public func scrollClipDisabled(_ disabled: Bool = true) -> some View { self }
	public func scrollTargetLayout(isEnabled: Bool = true) -> some View { self }
	public func scrollBounceBehavior(_ behavior: ScrollBounceBehavior, axes: Axis.Set = [.vertical]) -> some View { self }
	public func focusEffectDisabled(_ disabled: Bool = true) -> some View { self }
	public func symbolVariant(_ variant: SymbolVariants) -> some View { self }
	public func contentMargins(_ edges: Edge.Set = .all, _ length: CGFloat?, for placement: ContentMarginPlacement = .automatic) -> some View { self }
	public func containerRelativeFrame(_ axes: Axis.Set, alignment: Alignment = .center) -> some View {
		_mod { env, child in _ContainerFrameNode(child(env), axes, alignment) { l, _ in l } }
	}
	public func containerRelativeFrame(_ axes: Axis.Set, alignment: Alignment = .center, _ length: @escaping (CGFloat, Axis) -> CGFloat) -> some View {
		_mod { env, child in _ContainerFrameNode(child(env), axes, alignment, length) }
	}
	public func containerRelativeFrame(_ axes: Axis.Set, count: Int, span: Int = 1, spacing: CGFloat, alignment: Alignment = .center) -> some View {
		_mod { env, child in
			_ContainerFrameNode(child(env), axes, alignment) { l, _ in
				let n = CGFloat(max(count, 1)), k = CGFloat(max(span, 1))
				return (l - spacing * (n - 1)) / n * k + spacing * (k - 1)
			}
		}
	}
	public func dynamicTypeSize(_ size: DynamicTypeSize) -> some View { _envMod { $0.dynamicTypeSize = size } }
	public func dynamicTypeSize<T: RangeExpression>(_ range: T) -> some View where T.Bound == DynamicTypeSize { self }
	public func lineLimit(_ number: Int, reservesSpace: Bool) -> some View { _envMod { $0.lineLimit = number } }
	public func navigationTitle<S: StringProtocol>(_ title: S) -> some View { navigationTitle(String(title)) }
	public func navigationBarBackButtonHidden(_ hidesBackButton: Bool = true) -> some View { self }
	public func toolbarTitleDisplayMode(_ mode: ToolbarTitleDisplayMode) -> some View { self }
	public func presentationBackground<S: ShapeStyle>(_ style: S) -> some View { self }
	public func presentationDragIndicator(_ visibility: Visibility) -> some View { self }
	public func presentationCompactAdaptation(_ adaptation: PresentationAdaptation) -> some View { self }
	public func accessibilityElement(children behavior: AccessibilityChildBehavior = .ignore) -> some View { self }
	public func accessibilityActions<Content: View>(@ViewBuilder _ content: () -> Content) -> some View { self }
	public func accessibilityShowsLargeContentViewer() -> some View { self }
	public func accessibilityShowsLargeContentViewer<V: View>(@ViewBuilder _ largeContentView: () -> V) -> some View { self }
	public func onCommand(_ command: Selector, perform action: (() -> Void)?) -> some View { self }
	public func refreshable(action: @escaping @Sendable () async -> Void) -> some View { self }
	public func swipeActions<T: View>(edge: HorizontalEdge = .trailing, allowsFullSwipe: Bool = true, @ViewBuilder content: () -> T) -> some View { self }
	public func onLongPressGesture(minimumDuration: Double = 0.5, maximumDistance: CGFloat = 10, pressing: ((Bool) -> Void)? = nil, perform action: @escaping () -> Void) -> some View { self }
	public func gesture<T: Gesture>(_ gesture: T, including mask: GestureMask = .all) -> some View { self.gesture(gesture) }
	public func highPriorityGesture<T: Gesture>(_ gesture: T, including mask: GestureMask = .all) -> some View { self.highPriorityGesture(gesture) }
	public func simultaneousGesture<T: Gesture>(_ gesture: T, including mask: GestureMask = .all) -> some View { self.simultaneousGesture(gesture) }
	public func focused<Value: Hashable>(_ binding: FocusState<Value>.Binding, equals value: Value) -> some View { self }
	public func popover<Content: View>(isPresented: Binding<Bool>, attachmentAnchor: PopoverAttachmentAnchor = .rect(.bounds), arrowEdge: Edge = .top, @ViewBuilder content: @escaping () -> Content) -> some View { self }
	public func alert(isPresented: Binding<Bool>, content: () -> Alert) -> some View { self }
	public func alert<S: StringProtocol, A: View>(_ title: S, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A) -> some View { self }
	public func alert<S: StringProtocol, A: View, M: View>(_ title: S, isPresented: Binding<Bool>, @ViewBuilder actions: () -> A, @ViewBuilder message: () -> M) -> some View { self }
	public func alert<S: StringProtocol, A: View, M: View, T>(_ title: S, isPresented: Binding<Bool>, presenting data: T?, @ViewBuilder actions: (T) -> A, @ViewBuilder message: (T) -> M) -> some View { self }
	public func navigationDestination<V: View>(isPresented: Binding<Bool>, @ViewBuilder destination: () -> V) -> some View { self }
	public func navigationDestination<D: Hashable, C: View>(item: Binding<D?>, @ViewBuilder destination: @escaping (D) -> C) -> some View { self }
	public func searchable(text: Binding<String>, isPresented: Binding<Bool>, placement: SearchFieldPlacement = .automatic, prompt: Text? = nil) -> some View { self }
	public func onChange<V: Equatable>(of value: V, initial: Bool = false, _ action: @escaping (_ oldValue: V, _ newValue: V) -> Void) -> some View {
		onChange(of: value, initial: initial, file: #fileID, line: #line, action)
	}
	public func onChange<V: Equatable>(of value: V, initial: Bool = false, _ action: @escaping () -> Void) -> some View {
		onChange(of: value, initial: initial, file: #fileID, line: #line, action)
	}
}

// MARK: - HoverPhase & remaining scroll/hover View FQOMQ modifiers

public enum HoverPhase: Equatable, Sendable {
	case active(CGPoint)
	case ended
}

extension View {
	public func scrollPosition<ID: Hashable>(id: Binding<ID?>, anchor: UnitPoint? = nil) -> some View { self }
	public func scrollPosition(_ position: Binding<ScrollPosition>, anchor: UnitPoint? = nil) -> some View { self }
	public func onContinuousHover<C: CoordinateSpaceProtocol>(coordinateSpace: C = .local, perform action: @escaping (HoverPhase) -> Void) -> some View { self }
	public func scrollTargetBehavior<B: ScrollTargetBehavior>(_ behavior: B) -> some View { self }
	public func onScrollGeometryChange<T: Equatable>(for type: T.Type, of transform: @escaping (ScrollGeometry) -> T, action: @escaping (T, T) -> Void) -> some View { self }
}

// MARK: - TabViewStyle & TabView sidebar modifiers

public protocol TabViewStyle {}

extension View {
	public func tabViewStyle<S: TabViewStyle>(_ style: S) -> some View { self }
	public func tabViewSidebarHeader<Content: View>(@ViewBuilder content: () -> Content) -> some View { self }
	public func tabViewSidebarBottomBar<Content: View>(@ViewBuilder content: () -> Content) -> some View { self }
}

extension View {
	public func popoverCore<Content: View>(
		isPresented: Binding<Bool>,
		attachmentAnchor: PopoverAttachmentAnchor = .rect(.bounds),
		arrowEdges: Edge.Set? = nil,
		isDetachable: Bool = false,
		@ViewBuilder content: @escaping () -> Content
	) -> some View { self }
}

// MARK: - safe area insets

extension View {
	public func safeAreaInset<V: View>(edge: VerticalEdge, alignment: HorizontalAlignment = .center, spacing: CGFloat? = nil, @ViewBuilder content: () -> V) -> some View {
		let inset = content()
		return _mod { env, child in _SafeAreaInsetNode(child(env), _makeNode(inset, env), vertical: true, leadingEdge: edge == .top, alignment: Alignment(horizontal: alignment, vertical: .center), spacing: spacing ?? 8) }
	}
	public func safeAreaInset<V: View>(edge: HorizontalEdge, alignment: VerticalAlignment = .center, spacing: CGFloat? = nil, @ViewBuilder content: () -> V) -> some View {
		let inset = content()
		return _mod { env, child in _SafeAreaInsetNode(child(env), _makeNode(inset, env), vertical: false, leadingEdge: edge == .leading, alignment: Alignment(horizontal: .center, vertical: alignment), spacing: spacing ?? 8) }
	}
}

// the inset sits at the edge with its ideal length across, the view gets what is left
final class _SafeAreaInsetNode: _Wrap {
	let inset: _Node, vertical: Bool, leadingEdge: Bool, alignment: Alignment, spacing: CGFloat
	init(_ c: _Node, _ i: _Node, vertical: Bool, leadingEdge: Bool, alignment: Alignment, spacing: CGFloat) {
		inset = i; self.vertical = vertical; self.leadingEdge = leadingEdge; self.alignment = alignment; self.spacing = spacing; super.init(c)
	}
	func parts(_ p: _Prop) -> (CGSize, _Prop, CGSize, _Prop) {
		let ip = vertical ? _Prop(w: p.w, h: nil) : _Prop(w: nil, h: p.h)
		let isz = inset.size(ip)
		let mp = vertical ? _Prop(w: p.w, h: p.h.map { max(0, $0 - isz.height - spacing) }) : _Prop(w: p.w.map { max(0, $0 - isz.width - spacing) }, h: p.h)
		return (child.size(mp), mp, isz, ip)
	}
	override func compute(_ p: _Prop) -> CGSize {
		let (ms, _, isz, _) = parts(p)
		return vertical ? CGSize(width: max(ms.width, isz.width), height: ms.height + spacing + isz.height)
			: CGSize(width: ms.width + spacing + isz.width, height: max(ms.height, isz.height))
	}
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		let (ms, mp, isz, ip) = parts(p)
		if vertical {
			let mainY = leadingEdge ? o.y + isz.height + spacing : o.y
			let insetY = leadingEdge ? o.y : o.y + s.height - isz.height
			child.place(_alignedOrigin(CGPoint(x: o.x, y: mainY), CGSize(width: s.width, height: ms.height), child, ms, mp, .top), ms, mp, c)
			inset.place(_alignedOrigin(CGPoint(x: o.x, y: insetY), CGSize(width: s.width, height: isz.height), inset, isz, ip, alignment), isz, ip, c)
		} else {
			let mainX = leadingEdge ? o.x + isz.width + spacing : o.x
			let insetX = leadingEdge ? o.x : o.x + s.width - isz.width
			child.place(_alignedOrigin(CGPoint(x: mainX, y: o.y), CGSize(width: ms.width, height: s.height), child, ms, mp, .leading), ms, mp, c)
			inset.place(_alignedOrigin(CGPoint(x: insetX, y: o.y), CGSize(width: isz.width, height: s.height), inset, isz, ip, alignment), isz, ip, c)
		}
	}
}
