// Representable.swift - NSViewRepresentable and NSViewControllerRepresentable, AppKit views placed in the layout like any other
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import AppKit

public struct NSViewRepresentableContext<Representable: NSViewRepresentable> {
	public let coordinator: Representable.Coordinator
	public let environment: EnvironmentValues
	public let transaction: Transaction
	public func animate(changes: () -> Void, completion: (() -> Void)? = nil) { changes(); completion?() }
}

public struct NSViewControllerRepresentableContext<Representable: NSViewControllerRepresentable> {
	public let coordinator: Representable.Coordinator
	public let environment: EnvironmentValues
	public let transaction: Transaction
	public func animate(changes: () -> Void, completion: (() -> Void)? = nil) { changes(); completion?() }
}

// clients call requirements through their dispatch thunks, so the names matter and the order does not
public protocol NSViewRepresentable: View {
	associatedtype NSViewType: NSView
	associatedtype Coordinator = Void
	typealias Context = NSViewRepresentableContext<Self>
	func makeNSView(context: Context) -> NSViewType
	func updateNSView(_ nsView: NSViewType, context: Context)
	func _resetNSView(_ nsView: NSViewType, coordinator: Coordinator, destroy: () -> Void)
	static func dismantleNSView(_ nsView: NSViewType, coordinator: Coordinator)
	func makeCoordinator() -> Coordinator
	func _identifiedViewTree(in nsView: NSViewType) -> _IdentifiedViewTree
	func sizeThatFits(_ proposal: ProposedViewSize, nsView: NSViewType, context: Context) -> CGSize?
	func _overrideSizeThatFits(_ size: inout CGSize, in proposedSize: _ProposedSize, nsView: NSViewType)
	func _overrideLayoutTraits(_ layoutTraits: inout _LayoutTraits, for nsView: NSViewType)
	static func _modifyBridgedViewInputs(_ inputs: inout _ViewInputs)
	static var _invalidatesSizeOnConstraintChanges: Bool { get }
	static func _layoutOptions(_ provider: NSViewType) -> _PlatformViewRepresentableLayoutOptions
}

public protocol NSViewControllerRepresentable: View {
	associatedtype NSViewControllerType: NSViewController
	associatedtype Coordinator = Void
	typealias Context = NSViewControllerRepresentableContext<Self>
	func makeNSViewController(context: Context) -> NSViewControllerType
	func updateNSViewController(_ nsViewController: NSViewControllerType, context: Context)
	func _resetNSViewController(_ nsViewController: NSViewControllerType, coordinator: Coordinator, destroy: () -> Void)
	static func dismantleNSViewController(_ nsViewController: NSViewControllerType, coordinator: Coordinator)
	func makeCoordinator() -> Coordinator
	func _identifiedViewTree(in nsViewController: NSViewControllerType) -> _IdentifiedViewTree
	func sizeThatFits(_ proposal: ProposedViewSize, nsViewController: NSViewControllerType, context: Context) -> CGSize?
	static var _invalidatesSizeOnConstraintChanges: Bool { get }
	static func _layoutOptions(_ provider: NSViewControllerType) -> _PlatformViewRepresentableLayoutOptions
}

public struct _IdentifiedViewProxy {
	public var accessibilityNode: AnyObject? { nil }
}

public enum _IdentifiedViewTree {
	case empty
	case proxy(_IdentifiedViewProxy)
	case array([_IdentifiedViewTree])

	public func forEach(_ body: (_IdentifiedViewProxy) -> Void) {
		switch self {
		case .empty: break
		case .proxy(let p): body(p)
		case .array(let a): for t in a { t.forEach(body) }
		}
	}
}

public struct _ProposedSize { init() {} }
public struct _LayoutTraits { init() {} }
public struct _PlatformViewRepresentableLayoutOptions { init() {} }

extension NSViewRepresentable {
	public var body: Never { fatalError("body of a representable view") }
	public func _resetNSView(_ nsView: NSViewType, coordinator: Coordinator, destroy: () -> Void) { destroy() }
	public static func dismantleNSView(_ nsView: NSViewType, coordinator: Coordinator) {}
	public func _identifiedViewTree(in nsView: NSViewType) -> _IdentifiedViewTree { .empty }
	public func sizeThatFits(_ proposal: ProposedViewSize, nsView: NSViewType, context: Context) -> CGSize? { nil }
	public func _overrideSizeThatFits(_ size: inout CGSize, in proposedSize: _ProposedSize, nsView: NSViewType) {}
	public func _overrideLayoutTraits(_ layoutTraits: inout _LayoutTraits, for nsView: NSViewType) {}
	public static var _invalidatesSizeOnConstraintChanges: Bool { true }
	public static func _layoutOptions(_ provider: NSViewType) -> _PlatformViewRepresentableLayoutOptions { _PlatformViewRepresentableLayoutOptions() }
}

extension NSViewRepresentable where Coordinator == Void {
	public func makeCoordinator() -> Void { () }
}

extension NSViewControllerRepresentable {
	public var body: Never { fatalError("body of a representable view") }
	public func _resetNSViewController(_ nsViewController: NSViewControllerType, coordinator: Coordinator, destroy: () -> Void) { destroy() }
	public static func dismantleNSViewController(_ nsViewController: NSViewControllerType, coordinator: Coordinator) {}
	public func _identifiedViewTree(in nsViewController: NSViewControllerType) -> _IdentifiedViewTree { .empty }
	public func sizeThatFits(_ proposal: ProposedViewSize, nsViewController: NSViewControllerType, context: Context) -> CGSize? { nil }
	public static var _invalidatesSizeOnConstraintChanges: Bool { true }
	public static func _layoutOptions(_ provider: NSViewControllerType) -> _PlatformViewRepresentableLayoutOptions { _PlatformViewRepresentableLayoutOptions() }
}

extension NSViewControllerRepresentable where Coordinator == Void {
	public func makeCoordinator() -> Void { () }
}

// the view and coordinator of a representable live as long as its place in the tree, as on macOS
final class _RepBox<R: NSViewRepresentable> {
	var view: R.NSViewType?
	var coordinator: R.Coordinator?
	deinit { if let view, let coordinator { R.dismantleNSView(view, coordinator: coordinator) } }
}

final class _ControllerRepBox<R: NSViewControllerRepresentable> {
	var controller: R.NSViewControllerType?
	var coordinator: R.Coordinator?
	deinit { if let controller, let coordinator { R.dismantleNSViewController(controller, coordinator: coordinator) } }
}

// sizeThatFits first, then the view's intrinsic size, then what the parent offers
func _representableSize(_ fit: CGSize?, _ view: NSView, _ p: _Prop) -> CGSize {
	if let fit { return fit }
	let i = view.intrinsicContentSize
	return CGSize(width: i.width >= 0 ? i.width : (p.w ?? 10), height: i.height >= 0 ? i.height : (p.h ?? 10))
}

func _representableNode(_ key: Int, _ view: NSView, _ size: @escaping (_Prop) -> CGSize) -> [_Node] {
	var spec = _ControlSpec()
	spec.key = key
	spec.kind = 6
	spec.nsview = view
	return [_ControlNode(spec, size: size)]
}

func _viewRepresentableNodes<R: NSViewRepresentable>(_ rep: R, _ env: EnvironmentValues) -> [_Node] {
	let key = _StateKey(identity: env.identity, ordinal: 9100)
	let box: _RepBox<R>
	if let b = env.runtime?.states[key] as? _RepBox<R> { box = b } else { box = _RepBox<R>(); env.runtime?.states[key] = box }
	let coordinator = box.coordinator ?? rep.makeCoordinator()
	box.coordinator = coordinator
	let ctx = NSViewRepresentableContext<R>(coordinator: coordinator, environment: env, transaction: Transaction())
	let view = box.view ?? rep.makeNSView(context: ctx)
	box.view = view
	rep.updateNSView(view, context: ctx)
	return _representableNode(env.identity, view) { p in
		_representableSize(rep.sizeThatFits(ProposedViewSize(width: p.w, height: p.h), nsView: view, context: ctx), view, p)
	}
}

func _controllerRepresentableNodes<R: NSViewControllerRepresentable>(_ rep: R, _ env: EnvironmentValues) -> [_Node] {
	let key = _StateKey(identity: env.identity, ordinal: 9101)
	let box: _ControllerRepBox<R>
	if let b = env.runtime?.states[key] as? _ControllerRepBox<R> { box = b } else { box = _ControllerRepBox<R>(); env.runtime?.states[key] = box }
	let coordinator = box.coordinator ?? rep.makeCoordinator()
	box.coordinator = coordinator
	let ctx = NSViewControllerRepresentableContext<R>(coordinator: coordinator, environment: env, transaction: Transaction())
	let controller = box.controller ?? rep.makeNSViewController(context: ctx)
	box.controller = controller
	let view = controller.view
	rep.updateNSViewController(controller, context: ctx)
	return _representableNode(env.identity, view) { p in
		_representableSize(rep.sizeThatFits(ProposedViewSize(width: p.w, height: p.h), nsViewController: controller, context: ctx), view, p)
	}
}

// views whose body is Never because they render through _makeView
func _representableNodes<V: View>(_ v: V, _ env: EnvironmentValues) -> [_Node]? {
	if let r = v as? any NSViewRepresentable { return _viewRepresentableNodes(r, env) }
	if let r = v as? any NSViewControllerRepresentable { return _controllerRepresentableNodes(r, env) }
	return nil
}
