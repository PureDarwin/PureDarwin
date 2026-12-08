// Modifiers.swift - the View modifiers: layout, drawing and environment
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

@frozen public enum ContentMode: Hashable, Sendable { case fit, fill }

public protocol PreferenceKey {
	associatedtype Value
	static var defaultValue: Value { get }
	static func reduce(value: inout Value, nextValue: () -> Value)
	static var _includesRemovedValues: Bool { get }
	static var _isReadableByHost: Bool { get }
}

extension PreferenceKey {
	public static var _includesRemovedValues: Bool { false }
	public static var _isReadableByHost: Bool { false }
}

extension View {
	// layout

	public func padding(_ length: CGFloat? = nil) -> some View { padding(.all, length) }
	public func padding(_ length: CGFloat) -> some View { padding(.all, Optional(length)) }
	// these return the modifier types of the Mac: callers built against it see through
	// the opaque result and lay the value out as that type
	public func padding(_ edges: Edge.Set, _ length: CGFloat? = nil) -> some View {
		modifier(_PaddingLayout(edges: edges, insets: length.map { EdgeInsets(top: $0, leading: $0, bottom: $0, trailing: $0) }))
	}
	public func padding(_ insets: EdgeInsets) -> some View { modifier(_PaddingLayout(edges: .all, insets: insets)) }

	public func frame(width: CGFloat? = nil, height: CGFloat? = nil, alignment: Alignment = .center) -> some View {
		modifier(_FrameLayout(width: width, height: height, alignment: alignment))
	}
	public func frame(minWidth: CGFloat? = nil, idealWidth: CGFloat? = nil, maxWidth: CGFloat? = nil, minHeight: CGFloat? = nil, idealHeight: CGFloat? = nil, maxHeight: CGFloat? = nil, alignment: Alignment = .center) -> some View {
		modifier(_FlexFrameLayout(minWidth: minWidth, idealWidth: idealWidth, maxWidth: maxWidth, minHeight: minHeight, idealHeight: idealHeight, maxHeight: maxHeight, alignment: alignment))
	}
	public func fixedSize() -> some View { fixedSize(horizontal: true, vertical: true) }
	public func fixedSize(horizontal: Bool, vertical: Bool) -> some View {
		modifier(_FixedSizeLayout(horizontal: horizontal, vertical: vertical))
	}
	public func offset(x: CGFloat = 0, y: CGFloat = 0) -> some View { offset(CGSize(width: x, height: y)) }
	public func offset(_ s: CGSize) -> some View { modifier(_OffsetEffect(offset: s)) }
	public func position(x: CGFloat = 0, y: CGFloat = 0) -> some View { position(CGPoint(x: x, y: y)) }
	public func position(_ p: CGPoint) -> some View { modifier(_PositionLayout(position: p)) }
	public func aspectRatio(_ ratio: CGFloat? = nil, contentMode: ContentMode) -> some View {
		modifier(_AspectRatioLayout(aspectRatio: ratio, contentMode: contentMode))
	}
	public func aspectRatio(_ size: CGSize, contentMode: ContentMode) -> some View { aspectRatio(size.width / size.height, contentMode: contentMode) }
	public func scaledToFit() -> some View { aspectRatio(nil, contentMode: .fit) }
	public func scaledToFill() -> some View { aspectRatio(nil, contentMode: .fill) }
	public func layoutPriority(_ value: Double) -> some View { modifier(_TraitWritingModifier<LayoutPriorityTraitKey>(value: value)) }

	// background and overlay

	public func background<V: View>(_ background: V, alignment: Alignment = .center) -> some View {
		modifier(_BackgroundModifier(background: background, alignment: alignment))
	}
	@_disfavoredOverload
	public func background<S: ShapeStyle>(_ style: S) -> some View { background(Rectangle().fill(style)) }
	@_disfavoredOverload
	public func background<S: ShapeStyle>(_ style: S, ignoresSafeAreaEdges edges: Edge.Set) -> some View { background(Rectangle().fill(style)) }
	public func background<V: View>(alignment: Alignment = .center, @ViewBuilder content: () -> V) -> some View { background(content(), alignment: alignment) }
	public func overlay<V: View>(_ overlay: V, alignment: Alignment = .center) -> some View {
		modifier(_OverlayModifier(overlay: overlay, alignment: alignment))
	}
	@_disfavoredOverload
	public func overlay<S: ShapeStyle>(_ style: S) -> some View { overlay(Rectangle().fill(style)) }
	public func overlay<V: View>(alignment: Alignment = .center, @ViewBuilder content: () -> V) -> some View { overlay(content(), alignment: alignment) }
	public func border<S: ShapeStyle>(_ style: S, width: CGFloat = 1) -> some View { overlay(Rectangle().strokeBorder(style, lineWidth: width)) }

	// drawing

	public func opacity(_ o: Double) -> some View { modifier(_OpacityEffect(opacity: o)) }
	public func clipped() -> some View { _mod { env, child in _StateNode(child(env)) { [.clipRect($0)] } } }
	public func clipShape<S: Shape>(_ shape: S) -> some View { modifier(_ClipEffect(shape: shape)) }
	public func clipShape<S: Shape>(_ shape: S, style: FillStyle) -> some View { modifier(_ClipEffect(shape: shape, style: style)) }
	// masks are not composited: the content is clipped to the mask's frame
	// the effect types of the Mac, which callers built against it construct themselves
	public func mask<T: View>(_ mask: T) -> some View { modifier(_MaskEffect(mask: mask)) }
	public func mask<T: View>(alignment: Alignment = .center, @ViewBuilder _ mask: () -> T) -> some View { modifier(_MaskAlignmentEffect(mask: mask(), alignment: alignment)) }
	public func cornerRadius(_ r: CGFloat) -> some View { clipShape(RoundedRectangle(cornerRadius: r)) }
	public func shadow(color: Color = Color(white: 0, opacity: 0.33), radius: CGFloat, x: CGFloat = 0, y: CGFloat = 0) -> some View {
		modifier(_ShadowEffect(color: color, radius: radius, offset: CGSize(width: x, height: y)))
	}

	// environment

	public func foregroundColor(_ color: Color?) -> some View {
		_envMod { $0.foreground = color.map { _ForegroundStyle(base: $0, level: 0) } }
	}
	public func foregroundStyle<S: ShapeStyle>(_ style: S) -> some View { modifier(_ForegroundStyleModifier(style: style)) }
	public func font(_ font: Font?) -> some View { _envMod { $0.font = font } }
	public func bold(_ on: Bool = true) -> some View { _envMod { $0.fontWeight = on ? .bold : nil } }
	public func italic(_ on: Bool = true) -> some View { _envMod { $0.italic = on } }
	public func fontWeight(_ w: Font.Weight?) -> some View { _envMod { $0.fontWeight = w } }
	public func lineLimit(_ n: Int?) -> some View { _envMod { $0.lineLimit = n } }
	public func lineLimit(_ limit: ClosedRange<Int>) -> some View { _envMod { $0.lineLimit = limit.upperBound == 0 ? nil : limit.upperBound } }
	public func lineLimit(_ limit: PartialRangeThrough<Int>) -> some View { _envMod { $0.lineLimit = limit.upperBound } }
	public func truncationMode(_ m: Text.TruncationMode) -> some View { _envMod { $0.truncationMode = m } }
	public func multilineTextAlignment(_ a: TextAlignment) -> some View { _envMod { $0.multilineTextAlignment = a } }
	public func lineSpacing(_ s: CGFloat) -> some View { _envMod { $0.lineSpacing = s } }
	public func minimumScaleFactor(_ f: CGFloat) -> some View { _envMod { $0.minimumScaleFactor = f } }
	public func tracking(_ t: CGFloat) -> some View { _envMod { $0.tracking = t } }
	public func kerning(_ k: CGFloat) -> some View { _envMod { $0.kerning = k } }

	// coordinate spaces and preferences

	public func coordinateSpace(name: some Hashable) -> some View {
		let n = AnyHashable(name)
		return _mod { env, child in _CoordSpaceNode(child(env), n) }
	}
	public func coordinateSpace(_ name: NamedCoordinateSpace) -> some View { coordinateSpace(name: name.name) }

	public func preference<K: PreferenceKey>(key: K.Type, value: K.Value) -> some View {
		let box = _PrefBox(value: value, reduce: { a, b in
			var v = a as! K.Value
			K.reduce(value: &v, nextValue: { b as! K.Value })
			return v
		})
		return _mod { env, child in _PrefNode(child(env), ObjectIdentifier(key), box) }
	}
	public func onPreferenceChange<K: PreferenceKey>(_ key: K.Type = K.self, perform action: @escaping (K.Value) -> Void) -> some View where K.Value: Equatable {
		_mod { env, child in
			_OnPrefNode(child(env), ObjectIdentifier(key), { a, b in
				var v = a as! K.Value
				K.reduce(value: &v, nextValue: { b as! K.Value })
				return v
			}, K.defaultValue, { action($0 as! K.Value) })
		}
	}

	// accepted and without effect until the matching feature exists

	public func onDisappear(perform action: (() -> Void)? = nil) -> some View { modifier(_AppearanceActionModifier(disappear: action)) }
	public func id<ID: Hashable>(_ id: ID) -> some View { self }
	public func listRowBackground<V: View>(_ view: V?) -> some View { self }
	public func onHover(perform action: @escaping (Bool) -> Void) -> some View { modifier(_HoverRegionModifier(action: action)) }
	public func contentShape<S: Shape>(_ shape: S, eoFill: Bool = false) -> some View { modifier(_ContentShapeModifier(shape: shape, eoFill: eoFill)) }
	public func zIndex(_ value: Double) -> some View { modifier(_TraitWritingModifier<ZIndexTraitKey>(value: value)) }
	public func allowsHitTesting(_ enabled: Bool) -> some View { modifier(_AllowsHitTestingModifier(allowsHitTesting: enabled)) }
	public func help(_ text: LocalizedStringKey) -> some View { self }
	@_disfavoredOverload
	public func help<S: StringProtocol>(_ text: S) -> some View { self }
	public func ignoresSafeArea() -> some View { modifier(_SafeAreaRegionsIgnoringLayout()) }
}
