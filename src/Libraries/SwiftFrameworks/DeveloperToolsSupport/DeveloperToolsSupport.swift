// DeveloperToolsSupport.swift - the resource types of asset catalogs that generated code refers to
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

// an image resource of an asset catalog: the name of the image and the bundle it is in
public struct ImageResource: Hashable, @unchecked Sendable {
	public let _name: String
	public let _bundle: Bundle

	public init(name: String, bundle: Bundle) {
		_name = name
		_bundle = bundle
	}
}

// a color resource of an asset catalog: the name of the color and the bundle it is in
public struct ColorResource: Hashable, @unchecked Sendable {
	public let _name: String
	public let _bundle: Bundle

	public init(name: String, bundle: Bundle) {
		_name = name
		_bundle = bundle
	}
}
