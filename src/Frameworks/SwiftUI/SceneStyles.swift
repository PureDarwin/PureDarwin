// SceneStyles.swift - window style, toolbar style, resizability and position of a scene, taken in and not acted on yet
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

public struct WindowStyle: Sendable {
	let id: Int
	public static let automatic = WindowStyle(id: 0)
	public static let titleBar = WindowStyle(id: 1)
	public static let hiddenTitleBar = WindowStyle(id: 2)
	public static let plain = WindowStyle(id: 3)
}

public struct WindowToolbarStyle: Sendable {
	let id: Int
	public static let automatic = WindowToolbarStyle(id: 0)
	public static let expanded = WindowToolbarStyle(id: 1)
	public static let unified = WindowToolbarStyle(id: 2)
	public static let unifiedCompact = WindowToolbarStyle(id: 3)
}

public struct WindowResizability: Sendable {
	let id: Int
	public static let automatic = WindowResizability(id: 0)
	public static let contentSize = WindowResizability(id: 1)
	public static let contentMinSize = WindowResizability(id: 2)
}

extension Scene {
	public func windowStyle(_ style: WindowStyle) -> some Scene { self }
	public func windowToolbarStyle(_ style: WindowToolbarStyle) -> some Scene { self }
	public func windowResizability(_ resizability: WindowResizability) -> some Scene { self }
	public func defaultPosition(_ position: UnitPoint) -> some Scene { self }
	public func defaultSize(width: CGFloat, height: CGFloat) -> some Scene { self }
	// not watched yet, the action never runs
	public func onChange<V: Equatable>(of value: V, initial: Bool = false, _ action: @escaping () -> Void) -> some Scene { self }
	public func onChange<V: Equatable>(of value: V, initial: Bool = false, _ action: @escaping (V, V) -> Void) -> some Scene { self }
}
