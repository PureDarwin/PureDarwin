// Resources.swift - images and colors from the asset catalog resources of DeveloperToolsSupport
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import AppKit
import DeveloperToolsSupport

extension Image {
	public init(_ resource: ImageResource) {
		self.init(resource._name, bundle: resource._bundle)
	}
}

extension Color {
	public init(_ resource: ColorResource) {
		self.init(nsColor: NSColor(resource: resource))
	}
}
