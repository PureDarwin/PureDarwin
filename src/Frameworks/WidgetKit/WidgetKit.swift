// WidgetKit.swift - the widget center apps ask to reload their timelines, with no widgets installed
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

public enum WidgetFamily: Int, Hashable, Sendable, CaseIterable {
	case systemSmall = 0
	case systemMedium = 1
	case systemLarge = 2
	case systemExtraLarge = 3
}

public struct WidgetInfo: Sendable {
	public let kind: String
	public let family: WidgetFamily
	init(kind: String, family: WidgetFamily) { self.kind = kind; self.family = family }
}

open class WidgetCenter {
	public static let shared = WidgetCenter()
	init() {}

	open func getCurrentConfigurations(_ completion: @escaping (Result<[WidgetInfo], Error>) -> Void) {
		completion(.success([]))
	}

	open func reloadTimelines(ofKind kind: String) {}

	open func reloadAllTimelines() {}
}
