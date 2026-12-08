// Gestures.swift - gestures on views: tap and drag
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public protocol Gesture {
	associatedtype Value
}

protocol _PDGesture {
	func _wrap(_ child: _Node) -> _Node
}

final class _DragNode: _Wrap {
	let changed: (_DragValue) -> Void
	let ended: (_DragValue) -> Void
	init(_ c: _Node, _ ch: @escaping (_DragValue) -> Void, _ en: @escaping (_DragValue) -> Void) { changed = ch; ended = en; super.init(c) }
	override var forwardsStack: Bool { true }
	override func place(_ o: CGPoint, _ s: CGSize, _ p: _Prop, _ c: _Ctx) {
		child.place(o, s, p, c)
		c.drags.append(_DragRegion(rect: CGRect(origin: o, size: s), changed: changed, ended: ended))
	}
}

@frozen public struct TapGesture: Gesture, _PDGesture {
	public typealias Value = Void
	public var count: Int
	public init(count: Int = 1) { self.count = count }
	func _wrap(_ child: _Node) -> _Node { child }
}

public struct DragGesture: Gesture, _PDGesture {
	public struct Value: Equatable {
		public var location: CGPoint
		public var startLocation: CGPoint
		public var translation: CGSize
		public var predictedEndLocation: CGPoint { location }
		public var predictedEndTranslation: CGSize { translation }
	}
	var changedFn: ((Value) -> Void)?
	var endedFn: ((Value) -> Void)?
	public init(minimumDistance: CGFloat = 10, coordinateSpace: some CoordinateSpaceProtocol = .local) {}
	public func onChanged(_ action: @escaping (Value) -> Void) -> DragGesture { var g = self; g.changedFn = action; return g }
	public func onEnded(_ action: @escaping (Value) -> Void) -> DragGesture { var g = self; g.endedFn = action; return g }
	func _wrap(_ child: _Node) -> _Node {
		let ch = changedFn, en = endedFn
		return _DragNode(child, { v in ch?(Value(location: v.location, startLocation: v.startLocation, translation: v.translation)) },
			{ v in en?(Value(location: v.location, startLocation: v.startLocation, translation: v.translation)) })
	}
}

public struct LongPressGesture: Gesture {
	public typealias Value = Bool
	public var minimumDuration: Double
	public var maximumDistance: CGFloat
	public init(minimumDuration: Double = 0.5, maximumDistance: CGFloat = 10) {
		self.minimumDuration = minimumDuration; self.maximumDistance = maximumDistance
	}
}

public struct GestureStateGesture<Base: Gesture, State>: Gesture, _PDGesture {
	public typealias Value = Base.Value
	public var base: Base
	public var state: GestureState<State>
	public var body: (Value, inout State, inout Transaction) -> Void
	public init(base: Base, state: GestureState<State>, body: @escaping (Value, inout State, inout Transaction) -> Void) {
		self.base = base; self.state = state; self.body = body
	}
	func _wrap(_ child: _Node) -> _Node { (base as? _PDGesture)?._wrap(child) ?? child }
}

extension Gesture {
	public func onEnded(_ action: @escaping (Value) -> Void) -> _EndedGesture<Self> { _EndedGesture(gesture: self, action: action) }
	public func modifiers(_ modifiers: EventModifiers) -> _ModifiersGesture<Self> { _ModifiersGesture(gesture: self) }
	public func updating<State>(_ state: GestureState<State>, body: @escaping (Value, inout State, inout Transaction) -> Void) -> GestureStateGesture<Self, State> {
		GestureStateGesture(base: self, state: state, body: body)
	}
}

extension Gesture where Value: Equatable {
	public func onChanged(_ action: @escaping (Value) -> Void) -> _ChangedGesture<Self> { _ChangedGesture(gesture: self, action: action) }
}

extension View {
	public func gesture<G: Gesture>(_ gesture: G) -> some View {
		_mod { env, child in (gesture as? _PDGesture)?._wrap(child(env)) ?? child(env) }
	}
	public func simultaneousGesture<G: Gesture>(_ gesture: G) -> some View { self.gesture(gesture) }
	public func highPriorityGesture<G: Gesture>(_ gesture: G) -> some View { self.gesture(gesture) }
}

@MainActor public protocol PreviewProvider {
	associatedtype Previews: View
	@ViewBuilder static var previews: Self.Previews { get }
}
