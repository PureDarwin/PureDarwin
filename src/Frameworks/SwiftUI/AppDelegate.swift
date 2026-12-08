// AppDelegate.swift - NSApplicationDelegateAdaptor, the app delegate a SwiftUI app names, and the commands that only have a standard menu to fill
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import AppKit
@_implementationOnly import _PDSwiftUIShims

@propertyWrapper
@MainActor
public struct NSApplicationDelegateAdaptor<DelegateType: NSObject & NSApplicationDelegate>: DynamicProperty {
	let delegate: DelegateType

	public init(_ delegateType: DelegateType.Type = DelegateType.self) {
		delegate = DelegateType()
		NSApplication.shared.delegate = delegate
	}

	public var wrappedValue: DelegateType { delegate }
}

public struct ToolbarCommands: Commands, _PDCommands {
	public init() {}
	public var body: Never { fatalError() }
	func _menus() -> [_MenuSpec] { [] }
}

public struct SidebarCommands: Commands, _PDCommands {
	public init() {}
	public var body: Never { fatalError() }
	func _menus() -> [_MenuSpec] { [] }
}

public struct InspectorCommands: Commands, _PDCommands {
	public init() {}
	public var body: Never { fatalError() }
	func _menus() -> [_MenuSpec] { [] }
}

public struct TextEditingCommands: Commands, _PDCommands {
	public init() {}
	public var body: Never { fatalError() }
	func _menus() -> [_MenuSpec] { [] }
}

public struct TextFormattingCommands: Commands, _PDCommands {
	public init() {}
	public var body: Never { fatalError() }
	func _menus() -> [_MenuSpec] { [] }
}

public struct Link<Label: View>: View {
	let destination: URL
	let label: Label

	public init(destination: URL, @ViewBuilder label: () -> Label) { self.destination = destination; self.label = label() }

	public var body: some View {
		Button(action: { PDOpenURL(destination.absoluteString) }, label: { label })
	}
}

extension Link where Label == Text {
	public init(_ title: LocalizedStringKey, destination: URL) { self.init(destination: destination) { Text(title) } }
	@_disfavoredOverload
	public init<S: StringProtocol>(_ title: S, destination: URL) { self.init(destination: destination) { Text(title) } }
}
