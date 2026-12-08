// ItemProvider.swift - loading a Swift value from an item provider
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
@_exported import FoundationEssentials

extension NSItemProvider {
	@discardableResult
	public func loadObject<T>(ofClass aClass: T.Type, completionHandler: @escaping (T?, Error?) -> Void) -> NSProgress where T: _ObjectiveCBridgeable, T._ObjectiveCType: NSItemProviderReading {
		let p: NSProgress? = loadObject(ofClass: T._ObjectiveCType.self) { object, error in
			var value: T?
			if let o = object as? T._ObjectiveCType { value = T._unconditionallyBridgeFromObjectiveC(o) }
			completionHandler(value, error)
		}
		return p ?? NSProgress(totalUnitCount: 1)
	}

	public func canLoadObject<T>(ofClass aClass: T.Type) -> Bool where T: _ObjectiveCBridgeable, T._ObjectiveCType: NSItemProviderReading {
		return canLoadObject(ofClass: T._ObjectiveCType.self)
	}
}
