// _QuickLook_SwiftUI.swift - SwiftUI Quick Look preview view modifiers
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import SwiftUI

extension View {
	public func quickLookPreview(_ selection: Binding<URL?>) -> some View {
		self
	}

	public func quickLookPreview<Items>(_ selection: Binding<URL?>, in items: Items) -> some View where Items: RandomAccessCollection, Items.Element == URL {
		self
	}
}
