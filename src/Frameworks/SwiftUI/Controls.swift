// Controls.swift - Button, Toggle, TextField and Slider, which are AppKit controls laid out like any other view
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
@_implementationOnly import _PDSwiftUIShims

struct _ControlSpec {
	var key = 0
	var kind: Int32 = 0
	var frame = CGRect(x: 0, y: 0, width: 0, height: 0)
	var title = ""
	var on = false
	var text = ""
	var placeholder = ""
	var value = 0.0
	var min = 0.0
	var max = 1.0
	var enabled = true
	var action: (() -> Void)?
	var boolAction: ((Bool) -> Void)?
	var textAction: ((String) -> Void)?
	var numAction: ((Double) -> Void)?
	var submit: (() -> Void)?
	var hidden = false
	var clip: CGRect?
	var items: [(String, () -> Void)] = []
	var shortcut = ""
	var nsview: AnyObject?
	var untitled: _ControlSpec { var s = self; s.title = ""; return s }
}

final class _ControlNode: _Node {
	var spec: _ControlSpec
	let sizeFn: (_Prop) -> CGSize
	init(_ s: _ControlSpec, size: @escaping (_Prop) -> CGSize) { spec = s; sizeFn = size }
	override func compute(_ p: _Prop) -> CGSize { sizeFn(p) }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		var sp = spec
		sp.frame = CGRect(origin: o, size: s)
		sp.clip = c.clip
		c.controls.append(sp)
	}
	override func guideV(_ g: VerticalAlignment, _ s: CGSize, _ p: _Prop) -> CGFloat {
		// the text of a control sits a little above the middle of its box
		g.id >= 3 ? s.height * 0.75 : super.guideV(g, s, p)
	}
}

func _controlSize(_ kind: Int32, _ title: String) -> CGSize {
	let s = title.withCString { PDControlSize(kind, $0) }
	return CGSize(width: s.w, height: s.h)
}

extension EnvironmentValues {
	var isEnabledForControls: Bool { !disabled }
}

public struct Button<Label: View>: View, _PDPrimitive {
	let action: () -> Void
	let label: Label
	public init(action: @escaping () -> Void, @ViewBuilder label: () -> Label) { self.action = action; self.label = label() }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var spec = _ControlSpec()
		spec.key = env.identity
		spec.kind = 0
		spec.enabled = env.isEnabledForControls
		let pressed = env.buttonPressed
		spec.action = { action(); pressed?() }
		spec.shortcut = env.shortcut
		if let style = env[_ButtonStyleKey.self], !style.native {
			var inner = env
			inner[_ButtonStyleKey.self] = nil
			let kids = _makeNodes(style.body(AnyView(label), false, spec.action ?? {}), inner.tag(0))
			let hit = _ControlNode(spec.untitled) { p in CGSize(width: p.w ?? 10, height: p.h ?? 10) }
			return [_BackgroundNode(kids.count == 1 ? kids[0] : _ZStackNode(kids, .center), hit, .center, over: true)]
		}
		if let t = label as? Text {
			spec.title = t.runs.map { $0.s }.joined()
			let size = _controlSize(0, spec.title)
			return [_ControlNode(spec) { _ in size }]
		}
		// any other label is drawn as it is with a button over it that draws nothing
		let kids = _makeNodes(label, env.tag(0))
		let hit = _ControlNode(spec.untitled) { p in CGSize(width: p.w ?? 10, height: p.h ?? 10) }
		return [_BackgroundNode(kids.count == 1 ? kids[0] : _ZStackNode(kids, .center), hit, .center, over: true)]
	}
}

extension Button where Label == Text {
	public init(_ title: LocalizedStringKey, action: @escaping () -> Void) { self.init(action: action) { Text(title) } }
	@_disfavoredOverload
	public init<S: StringProtocol>(_ title: S, action: @escaping () -> Void) { self.init(action: action) { Text(title) } }
}

public struct Toggle<Label: View>: View, _PDPrimitive {
	let isOn: Binding<Bool>
	let label: Label
	public init(isOn: Binding<Bool>, @ViewBuilder label: () -> Label) { self.isOn = isOn; self.label = label() }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var spec = _ControlSpec()
		spec.key = env.tag(0).identity
		spec.kind = 1
		spec.on = isOn.wrappedValue
		spec.enabled = env.isEnabledForControls
		let b = isOn
		spec.boolAction = { b.wrappedValue = $0 }
		let size = _controlSize(1, "")
		let box = _ControlNode(spec) { _ in size }
		return [_StackNode(axis: .horizontal, kids: [box] + _makeNodes(label, env.tag(1)), spacing: 4, alignment: .center, lazy: false)]
	}
}

extension Toggle where Label == Text {
	public init(_ title: LocalizedStringKey, isOn: Binding<Bool>) { self.init(isOn: isOn) { Text(title) } }
	@_disfavoredOverload
	public init<S: StringProtocol>(_ title: S, isOn: Binding<Bool>) { self.init(isOn: isOn) { Text(title) } }
}

public struct TextField<Label: View>: View, _PDPrimitive {
	let placeholder: String
	let text: Binding<String>
	public init(text: Binding<String>, prompt: Text? = nil, @ViewBuilder label: () -> Label) {
		self.text = text
		placeholder = ""
	}
	init(placeholder: String, text: Binding<String>) { self.placeholder = placeholder; self.text = text }
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var spec = _ControlSpec()
		spec.key = env.identity
		spec.kind = 2
		spec.text = text.wrappedValue
		spec.placeholder = placeholder
		spec.enabled = env.isEnabledForControls
		let b = text
		spec.textAction = { b.wrappedValue = $0 }
		spec.submit = env.onSubmit
		let size = _controlSize(2, text.wrappedValue.isEmpty ? placeholder : text.wrappedValue)
		return [_ControlNode(spec) { p in CGSize(width: p.w ?? size.width, height: size.height) }]
	}
}

extension TextField where Label == Text {
	public init(_ title: LocalizedStringKey, text: Binding<String>) { self.init(placeholder: title.string, text: text) }
	@_disfavoredOverload
	public init<S: StringProtocol>(_ title: S, text: Binding<String>) { self.init(placeholder: String(title), text: text) }
}

public struct Slider: View, _PDPrimitive {
	let value: Binding<Double>
	let range: ClosedRange<Double>
	let step: Double
	public init<V: BinaryFloatingPoint>(value: Binding<V>, in range: ClosedRange<V> = 0...1, step: V.Stride = 0) where V.Stride: BinaryFloatingPoint {
		self.value = Binding(get: { Double(value.wrappedValue) }, set: { value.wrappedValue = V($0) })
		self.range = Double(range.lowerBound)...Double(range.upperBound)
		self.step = Double(step)
	}
	public var body: Never { fatalError() }
	func _nodes(_ env: EnvironmentValues) -> [_Node] {
		var spec = _ControlSpec()
		spec.key = env.identity
		spec.kind = 3
		spec.value = value.wrappedValue
		spec.min = range.lowerBound
		spec.max = range.upperBound
		spec.enabled = env.isEnabledForControls
		let b = value, step = step, lo = range.lowerBound, hi = range.upperBound
		spec.numAction = { v in
			var x = v
			if step > 0 { x = lo + ((x - lo) / step).rounded() * step }
			b.wrappedValue = Swift.min(Swift.max(x, lo), hi)
		}
		let size = _controlSize(3, "")
		// a slider has no width of its own and takes what it is offered
		return [_ControlNode(spec) { p in CGSize(width: p.w ?? 0, height: size.height) }]
	}
}

extension View {
	public func onSubmit(_ action: @escaping () -> Void) -> some View { _envMod { $0.onSubmit = action } }
	public func disabled(_ disabled: Bool) -> some View { _envMod { $0.disabled = $0.disabled || disabled } }
	public func textFieldStyle<S: TextFieldStyle>(_ style: S) -> some View { self }
	public func presentedWindowStyle(_ style: WindowStyle) -> some View { self }
}


public protocol TextFieldStyle {}
public struct DefaultTextFieldStyle: TextFieldStyle { public init() {} }
public struct PlainTextFieldStyle: TextFieldStyle { public init() {} }
public struct RoundedBorderTextFieldStyle: TextFieldStyle { public init() {} }
public struct SquareBorderTextFieldStyle: TextFieldStyle { public init() {} }

extension TextFieldStyle where Self == DefaultTextFieldStyle { public static var automatic: DefaultTextFieldStyle { DefaultTextFieldStyle() } }
extension TextFieldStyle where Self == PlainTextFieldStyle { public static var plain: PlainTextFieldStyle { PlainTextFieldStyle() } }
extension TextFieldStyle where Self == RoundedBorderTextFieldStyle { public static var roundedBorder: RoundedBorderTextFieldStyle { RoundedBorderTextFieldStyle() } }
extension TextFieldStyle where Self == SquareBorderTextFieldStyle { public static var squareBorder: SquareBorderTextFieldStyle { SquareBorderTextFieldStyle() } }
