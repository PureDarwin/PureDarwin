// LayoutModifiers.swift - standard ABI layout and drawing ViewModifier structs
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

@frozen public struct _FrameLayout: ViewModifier, _PDNodeModifier {
	public var width: CGFloat?
	public var height: CGFloat?
	public var alignment: Alignment
	public init(width: CGFloat? = nil, height: CGFloat? = nil, alignment: Alignment = .center) {
		self.width = width
		self.height = height
		self.alignment = alignment
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_FrameNode(child(env), width, height, alignment)
	}
}

@frozen public struct _FlexFrameLayout: ViewModifier, _PDNodeModifier {
	public var minWidth: CGFloat?
	public var idealWidth: CGFloat?
	public var maxWidth: CGFloat?
	public var minHeight: CGFloat?
	public var idealHeight: CGFloat?
	public var maxHeight: CGFloat?
	public var alignment: Alignment
	public init(
		minWidth: CGFloat? = nil,
		idealWidth: CGFloat? = nil,
		maxWidth: CGFloat? = nil,
		minHeight: CGFloat? = nil,
		idealHeight: CGFloat? = nil,
		maxHeight: CGFloat? = nil,
		alignment: Alignment = .center
	) {
		self.minWidth = minWidth
		self.idealWidth = idealWidth
		self.maxWidth = maxWidth
		self.minHeight = minHeight
		self.idealHeight = idealHeight
		self.maxHeight = maxHeight
		self.alignment = alignment
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_FlexFrameNode(child(env), minWidth, idealWidth, maxWidth, minHeight, idealHeight, maxHeight, alignment)
	}
}

@frozen public struct _PaddingLayout: ViewModifier, _PDNodeModifier, Equatable {
	public var edges: Edge.Set
	public var insets: EdgeInsets?
	public init(edges: Edge.Set = .all, insets: EdgeInsets?) {
		self.edges = edges
		self.insets = insets
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		let ins = insets ?? EdgeInsets(top: 16, leading: 16, bottom: 16, trailing: 16)
		return _PaddingNode(
			child(env),
			edges.contains(.top) ? ins.top : 0,
			edges.contains(.leading) ? ins.leading : 0,
			edges.contains(.bottom) ? ins.bottom : 0,
			edges.contains(.trailing) ? ins.trailing : 0
		)
	}
}

@frozen public struct _OpacityEffect: ViewModifier, _PDNodeModifier, Equatable {
	public var opacity: Double
	public init(opacity: Double) { self.opacity = opacity }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_StateNode(child(env)) { _ in [.alpha(opacity)] }
	}
}

@frozen public struct _ClipEffect<ClipShape: Shape>: ViewModifier, _PDNodeModifier {
	public var shape: ClipShape
	public var style: FillStyle
	public init(shape: ClipShape, style: FillStyle = FillStyle()) {
		self.shape = shape
		self.style = style
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_StateNode(child(env)) { r in
			[.clipPath(shape.path(in: CGRect(origin: .zero, size: r.size)).encoded(dx: r.minX, dy: r.minY))]
		}
	}
}

@frozen public struct _BackgroundModifier<Background: View>: ViewModifier, _PDNodeModifier {
	public var background: Background
	public var alignment: Alignment
	public init(background: Background, alignment: Alignment = .center) {
		self.background = background
		self.alignment = alignment
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_BackgroundNode(child(env), _makeNode(background, env), alignment, over: false)
	}
}

@frozen public struct _OverlayModifier<Overlay: View>: ViewModifier, _PDNodeModifier {
	public var overlay: Overlay
	public var alignment: Alignment
	public init(overlay: Overlay, alignment: Alignment = .center) {
		self.overlay = overlay
		self.alignment = alignment
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_BackgroundNode(child(env), _makeNode(overlay, env), alignment, over: true)
	}
}

@frozen public struct _EnvironmentKeyWritingModifier<Value>: ViewModifier, _PDNodeModifier {
	public var keyPath: WritableKeyPath<EnvironmentValues, Value>
	public var value: Value
	public init(keyPath: WritableKeyPath<EnvironmentValues, Value>, value: Value) {
		self.keyPath = keyPath
		self.value = value
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		var e = env
		e[keyPath: keyPath] = value
		return child(e)
	}
}

@frozen public struct _EnvironmentKeyTransformModifier<Value>: ViewModifier, _PDNodeModifier {
	public var keyPath: WritableKeyPath<EnvironmentValues, Value>
	public var transform: (inout Value) -> Void
	public init(keyPath: WritableKeyPath<EnvironmentValues, Value>, transform: @escaping (inout Value) -> Void) {
		self.keyPath = keyPath
		self.transform = transform
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		var e = env
		transform(&e[keyPath: keyPath])
		return child(e)
	}
}

@frozen public struct _AppearanceActionModifier: ViewModifier, _PDNodeModifier {
	public var appear: (() -> Void)?
	public var disappear: (() -> Void)?
	public init(appear: (() -> Void)? = nil, disappear: (() -> Void)? = nil) {
		self.appear = appear
		self.disappear = disappear
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	// once per place on screen, on the main queue after the update, like onAppear
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		if let a = appear, let rt = env.runtime {
			let key = "\(env.identity)|appear"
			if rt.seen[key] == nil {
				rt.seen[key] = 0
				DispatchQueue.main.async { a() }
			}
		}
		return child(env)
	}
}

@frozen public struct _AllowsHitTestingModifier: ViewModifier, _PDNodeModifier {
	public var allowsHitTesting: Bool
	public init(allowsHitTesting: Bool) { self.allowsHitTesting = allowsHitTesting }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _HiddenModifier: ViewModifier, _PDNodeModifier, Equatable {
	public init() {}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_StateNode(child(env)) { _ in [.alpha(0)] }
	}
}

@frozen public struct _FixedSizeLayout: ViewModifier, _PDNodeModifier, Equatable {
	public var horizontal: Bool
	public var vertical: Bool
	public init(horizontal: Bool = true, vertical: Bool = true) {
		self.horizontal = horizontal
		self.vertical = vertical
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_FixedSizeNode(child(env), horizontal, vertical)
	}
}

@frozen public struct _AspectRatioLayout: ViewModifier, _PDNodeModifier, Equatable {
	public var aspectRatio: CGFloat?
	public var contentMode: ContentMode
	public init(aspectRatio: CGFloat?, contentMode: ContentMode) {
		self.aspectRatio = aspectRatio
		self.contentMode = contentMode
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_AspectNode(child(env), aspectRatio, contentMode == .fill)
	}
}

@frozen public struct _OffsetEffect: ViewModifier, _PDNodeModifier, Equatable {
	public var offset: CGSize
	public init(offset: CGSize) { self.offset = offset }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_OffsetNode(child(env), offset.width, offset.height)
	}
}

@frozen public struct _PositionLayout: ViewModifier, _PDNodeModifier, Equatable {
	public var position: CGPoint
	public init(position: CGPoint) { self.position = position }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		_PositionNode(child(env), position.x, position.y)
	}
}

@frozen public struct _ScaleEffect: ViewModifier, _PDNodeModifier, Equatable {
	public var scale: CGSize
	public var anchor: UnitPoint
	public init(scale: CGSize, anchor: UnitPoint = .center) {
		self.scale = scale
		self.anchor = anchor
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _RotationEffect: ViewModifier, _PDNodeModifier, Equatable {
	public var angle: Angle
	public var anchor: UnitPoint
	public init(angle: Angle, anchor: UnitPoint = .center) {
		self.angle = angle
		self.anchor = anchor
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _ShadowEffect: ViewModifier, _PDNodeModifier, Equatable {
	public var color: Color
	public var radius: CGFloat
	public var offset: CGSize
	public init(color: Color, radius: CGFloat, offset: CGSize) {
		self.color = color
		self.radius = radius
		self.offset = offset
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _BrightnessEffect: ViewModifier, _PDNodeModifier, Equatable {
	public var amount: Double
	public init(amount: Double) { self.amount = amount }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _ColorMultiplyEffect: ViewModifier, _PDNodeModifier, Equatable {
	public var color: Color
	public init(color: Color) { self.color = color }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _CompositingGroupEffect: ViewModifier, _PDNodeModifier, Equatable {
	public init() {}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _FlipForRTLEffect: ViewModifier, _PDNodeModifier, Equatable {
	public var isEnabled: Bool
	public init(isEnabled: Bool = true) { self.isEnabled = isEnabled }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _SafeAreaIgnoringLayout: ViewModifier, _PDNodeModifier, Equatable {
	public var edges: Edge.Set
	public init(edges: Edge.Set = .all) { self.edges = edges }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _SafeAreaRegionsIgnoringLayout: ViewModifier, _PDNodeModifier, Equatable {
	public var regions: SafeAreaRegions
	public var edges: Edge.Set
	public init(regions: SafeAreaRegions = .all, edges: Edge.Set = .all) {
		self.regions = regions
		self.edges = edges
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _ForegroundStyleModifier<Style: ShapeStyle>: ViewModifier, _PDNodeModifier {
	public var style: Style
	public init(style: Style) { self.style = style }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		var e = env
		if let c = style as? Color { e.foreground = _ForegroundStyle(base: c, level: 0) }
		else if let h = style as? HierarchicalShapeStyle { e.foreground = _ForegroundStyle(base: e.foreground?.base, level: h.level) }
		return child(e)
	}
}

@frozen public struct _ForegroundStyleModifier2<S1: ShapeStyle, S2: ShapeStyle>: ViewModifier, _PDNodeModifier {
	public var primary: S1
	public var secondary: S2
	public init(primary: S1, secondary: S2) { self.primary = primary; self.secondary = secondary }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node {
		var e = env
		if let c = primary as? Color { e.foreground = _ForegroundStyle(base: c, level: 0) }
		return child(e)
	}
}

@frozen public struct _BackgroundStyleModifier<Style: ShapeStyle>: ViewModifier, _PDNodeModifier {
	public var style: Style
	public var ignoresSafeAreaEdges: Edge.Set
	public init(style: Style, ignoresSafeAreaEdges: Edge.Set = .all) { self.style = style; self.ignoresSafeAreaEdges = ignoresSafeAreaEdges }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _OverlayStyleModifier<Style: ShapeStyle>: ViewModifier, _PDNodeModifier {
	public var style: Style
	public var ignoresSafeAreaEdges: Edge.Set
	public init(style: Style, ignoresSafeAreaEdges: Edge.Set = .all) { self.style = style; self.ignoresSafeAreaEdges = ignoresSafeAreaEdges }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _PreferenceWritingModifier<Key: PreferenceKey>: ViewModifier, _PDNodeModifier {
	public var value: Key.Value
	public init(key: Key.Type = Key.self, value: Key.Value) { self.value = value }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _PreferenceActionModifier<Key: PreferenceKey>: ViewModifier, _PDNodeModifier {
	public var action: (Key.Value) -> Void
	public init(key: Key.Type = Key.self, action: @escaping (Key.Value) -> Void) { self.action = action }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _HoverRegionModifier: ViewModifier, _PDNodeModifier {
	public var action: (Bool) -> Void
	public init(action: @escaping (Bool) -> Void) { self.action = action }
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _TaskModifier: ViewModifier, _PDNodeModifier {
	public var priority: TaskPriority
	public var action: @Sendable () async -> Void
	public init(priority: TaskPriority, action: @escaping @Sendable () async -> Void) {
		self.priority = priority
		self.action = action
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _TaskValueModifier<Value: Equatable>: ViewModifier, _PDNodeModifier {
	public var value: Value
	public var priority: TaskPriority
	public var action: @Sendable () async -> Void
	public init(value: Value, priority: TaskPriority, action: @escaping @Sendable () async -> Void) {
		self.value = value
		self.priority = priority
		self.action = action
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _ValueActionModifier<Value: Equatable>: ViewModifier, _PDNodeModifier {
	public var value: Value
	public var action: (Value) -> Void
	public init(value: Value, action: @escaping (Value) -> Void) {
		self.value = value
		self.action = action
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _AnimationModifier<Value: Equatable>: ViewModifier, _PDNodeModifier {
	public var animation: Animation?
	public var value: Value
	public init(animation: Animation?, value: Value) {
		self.animation = animation
		self.value = value
	}
	public typealias Body = Never
	public func body(content: Content) -> Never { fatalError() }
	func _wrap(_ env: EnvironmentValues, _ child: (EnvironmentValues) -> _Node) -> _Node { child(env) }
}

@frozen public struct _VStackLayout {
	public var alignment: HorizontalAlignment
	public var spacing: CGFloat?
	public init(alignment: HorizontalAlignment = .center, spacing: CGFloat? = nil) {
		self.alignment = alignment
		self.spacing = spacing
	}
}

@frozen public struct _HStackLayout {
	public var alignment: VerticalAlignment
	public var spacing: CGFloat?
	public init(alignment: VerticalAlignment = .center, spacing: CGFloat? = nil) {
		self.alignment = alignment
		self.spacing = spacing
	}
}

@frozen public struct _ZStackLayout {
	public var alignment: Alignment
	public init(alignment: Alignment = .center) { self.alignment = alignment }
}
