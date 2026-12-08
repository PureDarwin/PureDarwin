// Focus.swift - @FocusedObject and the modifiers that publish an object for it
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

// the objects views have published, the last one of each type is the focused one
enum _FocusRegistry {
	nonisolated(unsafe) static var objects: [ObjectIdentifier: AnyObject] = [:]
}

@propertyWrapper
public struct FocusedObject<ObjectType: ObservableObject>: DynamicProperty {
	public init() {}
	public var wrappedValue: ObjectType? { _FocusRegistry.objects[ObjectIdentifier(ObjectType.self)] as? ObjectType }
}

extension View {
	public func focusedObject<T: ObservableObject>(_ object: T?) -> some View {
		_mod { env, child in
			if let object { _FocusRegistry.objects[ObjectIdentifier(T.self)] = object }
			return child(env)
		}
	}

	public func focusedSceneObject<T: ObservableObject>(_ object: T?) -> some View {
		focusedObject(object)
	}
}
