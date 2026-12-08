// GraphInputs.swift - the private graph types and protocol requirements compiled clients reference, as inert defaults
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

// PD lays views out from their bodies, these only give clients the names they bind to
public struct _GraphValue<Value> { init() {} }
public struct _Graph { init() {} }
public struct _GraphInputs { init() {} }
public struct _ViewInputs { init() {} }
public struct _ViewOutputs { init() {} }
public struct _ViewListInputs { init() {} }
public struct _ViewListOutputs { init() {} }
public struct _ViewListCountInputs { init() {} }
public struct _ShapeStyle_Shape { init() {} }
public struct _ShapeStyle_ShapeType { init() {} }

extension View {
	public static func _makeView(view: _GraphValue<Self>, inputs: _ViewInputs) -> _ViewOutputs { _ViewOutputs() }
	public static func _makeViewList(view: _GraphValue<Self>, inputs: _ViewListInputs) -> _ViewListOutputs { _ViewListOutputs() }
	public static func _viewListCount(inputs: _ViewListCountInputs) -> Int? { nil }
}

extension ViewModifier {
	public static func _makeView(modifier: _GraphValue<Self>, inputs: _ViewInputs, body: @escaping (_Graph, _ViewInputs) -> _ViewOutputs) -> _ViewOutputs {
		body(_Graph(), inputs)
	}
	public static func _makeViewList(modifier: _GraphValue<Self>, inputs: _ViewListInputs, body: @escaping (_Graph, _ViewListInputs) -> _ViewListOutputs) -> _ViewListOutputs {
		body(_Graph(), inputs)
	}
	public static func _viewListCount(inputs: _ViewListCountInputs, body: (_ViewListCountInputs) -> Int?) -> Int? { body(inputs) }
}

extension EnvironmentKey {
	public static func _valuesEqual(_ lhs: Value, _ rhs: Value) -> Bool { false }
}

extension EnvironmentKey where Value: Equatable {
	public static func _valuesEqual(_ lhs: Value, _ rhs: Value) -> Bool { lhs == rhs }
}

extension ShapeStyle {
	public func _apply(to shape: inout _ShapeStyle_Shape) {}
	public static func _apply(to type: inout _ShapeStyle_ShapeType) {}
}

public struct _DynamicPropertyBuffer { init() {} }
public struct _SceneInputs { init() {} }
public struct _SceneOutputs { init() {} }
public struct _ToolbarInputs { init() {} }
public struct _ToolbarOutputs { init() {} }
public struct _ToolbarItemList { init() {} }

extension DynamicProperty {
	public static var _propertyBehaviors: UInt32 { 0 }
	public static func _makeProperty<V>(in buffer: inout _DynamicPropertyBuffer, container: _GraphValue<V>, fieldOffset: Int, inputs: inout _GraphInputs) {}
}

extension Scene {
	public static func _makeScene(scene: _GraphValue<Self>, inputs: _SceneInputs) -> _SceneOutputs { _SceneOutputs() }
}

extension ToolbarContent {
	public static func _makeToolbar(content: _GraphValue<Self>, inputs: _ToolbarInputs) -> _ToolbarOutputs { _ToolbarOutputs() }
	public static func _makeContent(content: _GraphValue<Self>, inputs: _GraphInputs, resolved: inout _ToolbarItemList) {}
}

extension NSViewRepresentable {
	public static func _modifyBridgedViewInputs(_ inputs: inout _ViewInputs) {}
	public static func _makeView(view: _GraphValue<Self>, inputs: _ViewInputs) -> _ViewOutputs { _ViewOutputs() }
	public static func _makeViewList(view: _GraphValue<Self>, inputs: _ViewListInputs) -> _ViewListOutputs { _ViewListOutputs() }
}

extension NSViewControllerRepresentable {
	public static func _makeView(view: _GraphValue<Self>, inputs: _ViewInputs) -> _ViewOutputs { _ViewOutputs() }
	public static func _makeViewList(view: _GraphValue<Self>, inputs: _ViewListInputs) -> _ViewListOutputs { _ViewListOutputs() }
}

extension Shape {
	public static func _makeView(view: _GraphValue<Self>, inputs: _ViewInputs) -> _ViewOutputs { _ViewOutputs() }
	public static func _makeViewList(view: _GraphValue<Self>, inputs: _ViewListInputs) -> _ViewListOutputs { _ViewListOutputs() }
}

extension ShapeStyle {
	public static func _makeView<S: Shape>(view: _GraphValue<_ShapeView<S, Self>>, inputs: _ViewInputs) -> _ViewOutputs { _ViewOutputs() }
}

// the style a shape body draws with: the environment's foreground
@frozen public struct ForegroundStyle: ShapeStyle {
	public init() {}
}

@frozen public struct FillStyle: Equatable {
	public var isEOFilled: Bool
	public var isAntialiased: Bool
	public init(eoFill: Bool = false, antialiased: Bool = true) { isEOFilled = eoFill; isAntialiased = antialiased }
}

// animation data: PD changes values at once, so these only carry the values
public protocol VectorArithmetic: AdditiveArithmetic {
	mutating func scale(by rhs: Double)
	var magnitudeSquared: Double { get }
}

extension Double: VectorArithmetic {
	public mutating func scale(by rhs: Double) { self *= rhs }
	public var magnitudeSquared: Double { self * self }
}

extension CGFloat: VectorArithmetic {
	public mutating func scale(by rhs: Double) { self *= CGFloat(rhs) }
	public var magnitudeSquared: Double { Double(self * self) }
}

public struct EmptyAnimatableData: VectorArithmetic {
	public init() {}
	public static var zero: EmptyAnimatableData { EmptyAnimatableData() }
	public static func + (a: EmptyAnimatableData, b: EmptyAnimatableData) -> EmptyAnimatableData { a }
	public static func - (a: EmptyAnimatableData, b: EmptyAnimatableData) -> EmptyAnimatableData { a }
	public mutating func scale(by rhs: Double) {}
	public var magnitudeSquared: Double { 0 }
}

public struct AnimatablePair<First: VectorArithmetic, Second: VectorArithmetic>: VectorArithmetic {
	public var first: First
	public var second: Second
	public init(_ first: First, _ second: Second) { self.first = first; self.second = second }
	public static var zero: AnimatablePair { AnimatablePair(.zero, .zero) }
	public static func + (a: AnimatablePair, b: AnimatablePair) -> AnimatablePair { AnimatablePair(a.first + b.first, a.second + b.second) }
	public static func - (a: AnimatablePair, b: AnimatablePair) -> AnimatablePair { AnimatablePair(a.first - b.first, a.second - b.second) }
	public mutating func scale(by rhs: Double) { first.scale(by: rhs); second.scale(by: rhs) }
	public var magnitudeSquared: Double { first.magnitudeSquared + second.magnitudeSquared }
}

public protocol Animatable {
	associatedtype AnimatableData: VectorArithmetic
	var animatableData: AnimatableData { get set }
	static func _makeAnimatable(value: inout _GraphValue<Self>, inputs: _GraphInputs)
}

extension Animatable {
	public static func _makeAnimatable(value: inout _GraphValue<Self>, inputs: _GraphInputs) {}
}

extension Animatable where AnimatableData == EmptyAnimatableData {
	public var animatableData: EmptyAnimatableData { get { EmptyAnimatableData() } set {} }
	public static func _makeAnimatable(value: inout _GraphValue<Self>, inputs: _GraphInputs) {}
}

extension Double: Animatable {
	public var animatableData: Double { get { self } set { self = newValue } }
}

extension Angle: Animatable {
	public var animatableData: Double { get { degrees } set { self = .degrees(newValue) } }
}

extension View where Self: Animatable {
	public static func _makeView(view: _GraphValue<Self>, inputs: _ViewInputs) -> _ViewOutputs { _ViewOutputs() }
	public static func _makeViewList(view: _GraphValue<Self>, inputs: _ViewListInputs) -> _ViewListOutputs { _ViewListOutputs() }
}

extension ViewModifier where Self: Animatable {
	public static func _makeView(modifier: _GraphValue<Self>, inputs: _ViewInputs, body: @escaping (_Graph, _ViewInputs) -> _ViewOutputs) -> _ViewOutputs {
		body(_Graph(), inputs)
	}
	public static func _makeViewList(modifier: _GraphValue<Self>, inputs: _ViewListInputs, body: @escaping (_Graph, _ViewListInputs) -> _ViewListOutputs) -> _ViewListOutputs {
		body(_Graph(), inputs)
	}
}
