// PreviewsServicesUI.swift - clean-room PreviewsServicesUI types
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

public enum SuppressedPresentation: Int, Hashable, Sendable {
	case unknown = 0
	case sheet = 1
	case child = 2
	case appModal = 3
	case documentPicker = 4
	case documentBrowser = 5
	case colorPicker = 6
	case fontPicker = 7
	case printPanel = 8
	case shareSheet = 9
	case sceneActivation = 10
}
