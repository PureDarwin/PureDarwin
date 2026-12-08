// EnvironmentExtras.swift - standard EnvironmentValues keys and supporting enums/actions
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

import Foundation

public enum ColorSchemeContrast: CaseIterable, Hashable, Sendable {
	case standard, increased
}

public enum LegibilityWeight: Hashable, Sendable {
	case regular, bold
}

public enum ControlActiveState: CaseIterable, Hashable, Sendable {
	case key, active, inactive
}

public enum ScenePhase: Comparable, Hashable, Sendable {
	case background, inactive, active
}

public enum DynamicTypeSize: Comparable, CaseIterable, Hashable, Sendable {
	case xSmall, small, medium, large, xLarge, xxLarge, xxxLarge
	case accessibility1, accessibility2, accessibility3, accessibility4, accessibility5
}

public enum ContentSizeCategory: Comparable, CaseIterable, Hashable, Sendable {
	case extraSmall, small, medium, large, extraLarge, extraExtraLarge, extraExtraExtraLarge
	case accessibilityMedium, accessibilityLarge, accessibilityExtraLarge, accessibilityExtraExtraLarge, accessibilityExtraExtraExtraLarge
}

public enum UserInterfaceSizeClass: Hashable, Sendable {
	case compact, regular
}

public struct OpenURLAction: @unchecked Sendable {
	public struct Result: Sendable {
		var kind: Int
		var url: URL?
		public static var handled: Result { Result(kind: 0, url: nil) }
		public static var discarded: Result { Result(kind: 1, url: nil) }
		public static var systemAction: Result { Result(kind: 2, url: nil) }
		public static func systemAction(_ url: URL) -> Result { Result(kind: 3, url: url) }
	}
	let handler: (URL) -> Result
	public init(handler: @escaping (URL) -> Result) { self.handler = handler }
	public func callAsFunction(_ url: URL) { _ = handler(url) }
	public func callAsFunction(_ url: URL, completion: @escaping (_ accepted: Bool) -> Void) {
		_ = handler(url)
		completion(false)
	}
}

public struct DismissWindowAction: Sendable {
	public init() {}
	public func callAsFunction() {}
	public func callAsFunction(id: String) {}
}

extension Text {
	public enum Case: Hashable, Sendable {
		case uppercase, lowercase
	}
}

private struct _AccessibilityReduceMotionKey: EnvironmentKey { static let defaultValue = false }
private struct _AccessibilityVoiceOverKey: EnvironmentKey { static let defaultValue = false }
private struct _DisplayScaleKey: EnvironmentKey { static let defaultValue: CGFloat = 1.0 }
private struct _AppearsActiveKey: EnvironmentKey { static let defaultValue = true }
private struct _IsEnabledKey: EnvironmentKey { static let defaultValue = true }
private struct _IsPresentedKey: EnvironmentKey { static let defaultValue = false }
private struct _IsSearchingKey: EnvironmentKey { static let defaultValue = false }
private struct _LocaleKey: EnvironmentKey { static var defaultValue: Locale { Locale.autoupdatingCurrent } }
private struct _TimeZoneKey: EnvironmentKey { static var defaultValue: TimeZone { TimeZone.autoupdatingCurrent } }
private struct _DefaultMinListRowHeightKey: EnvironmentKey { static let defaultValue: CGFloat = 24.0 }
private struct _DefaultMinListHeaderHeightKey: EnvironmentKey { static let defaultValue: CGFloat? = nil }
private struct _LayoutDirectionKey: EnvironmentKey { static let defaultValue: LayoutDirection = .leftToRight }
private struct _MenuIndicatorVisibilityKey: EnvironmentKey { static let defaultValue: Visibility = .automatic }
private struct _ColorSchemeContrastKey: EnvironmentKey { static let defaultValue: ColorSchemeContrast = .standard }
private struct _LegibilityWeightKey: EnvironmentKey { static let defaultValue: LegibilityWeight? = .regular }
private struct _ControlActiveStateKey: EnvironmentKey { static let defaultValue: ControlActiveState = .active }
private struct _ScenePhaseKey: EnvironmentKey { static let defaultValue: ScenePhase = .active }
private struct _DynamicTypeSizeKey: EnvironmentKey { static let defaultValue: DynamicTypeSize = .large }
private struct _SizeCategoryKey: EnvironmentKey { static let defaultValue: ContentSizeCategory = .large }
private struct _HorizontalSizeClassKey: EnvironmentKey { static let defaultValue: UserInterfaceSizeClass? = .regular }
private struct _VerticalSizeClassKey: EnvironmentKey { static let defaultValue: UserInterfaceSizeClass? = .regular }
private struct _OpenURLKey: EnvironmentKey { static let defaultValue = OpenURLAction { _ in .systemAction } }
private struct _DismissWindowKey: EnvironmentKey { static let defaultValue = DismissWindowAction() }
private struct _ImageScaleKey: EnvironmentKey { static let defaultValue: Image.Scale = .medium }
private struct _TextCaseKey: EnvironmentKey { static let defaultValue: Text.Case? = nil }

extension EnvironmentValues {
	public var accessibilityReduceMotion: Bool { self[_AccessibilityReduceMotionKey.self] }
	public var accessibilityVoiceOverEnabled: Bool { self[_AccessibilityVoiceOverKey.self] }
	public var displayScale: CGFloat {
		get { self[_DisplayScaleKey.self] }
		set { self[_DisplayScaleKey.self] = newValue }
	}
	public var appearsActive: Bool {
		get { self[_AppearsActiveKey.self] }
		set { self[_AppearsActiveKey.self] = newValue }
	}
	public var isEnabled: Bool {
		get { self[_IsEnabledKey.self] }
		set { self[_IsEnabledKey.self] = newValue }
	}
	public var isPresented: Bool { self[_IsPresentedKey.self] }
	public var isSearching: Bool { self[_IsSearchingKey.self] }
	public var locale: Locale {
		get { self[_LocaleKey.self] }
		set { self[_LocaleKey.self] = newValue }
	}
	public var timeZone: TimeZone {
		get { self[_TimeZoneKey.self] }
		set { self[_TimeZoneKey.self] = newValue }
	}
	public var defaultMinListRowHeight: CGFloat {
		get { self[_DefaultMinListRowHeightKey.self] }
		set { self[_DefaultMinListRowHeightKey.self] = newValue }
	}
	public var defaultMinListHeaderHeight: CGFloat? {
		get { self[_DefaultMinListHeaderHeightKey.self] }
		set { self[_DefaultMinListHeaderHeightKey.self] = newValue }
	}
	public var layoutDirection: LayoutDirection {
		get { self[_LayoutDirectionKey.self] }
		set { self[_LayoutDirectionKey.self] = newValue }
	}
	public var menuIndicatorVisibility: Visibility {
		get { self[_MenuIndicatorVisibilityKey.self] }
		set { self[_MenuIndicatorVisibilityKey.self] = newValue }
	}
	public var colorSchemeContrast: ColorSchemeContrast { self[_ColorSchemeContrastKey.self] }
	public var legibilityWeight: LegibilityWeight? {
		get { self[_LegibilityWeightKey.self] }
		set { self[_LegibilityWeightKey.self] = newValue }
	}
	public var controlActiveState: ControlActiveState {
		get { self[_ControlActiveStateKey.self] }
		set { self[_ControlActiveStateKey.self] = newValue }
	}
	public var scenePhase: ScenePhase {
		get { self[_ScenePhaseKey.self] }
		set { self[_ScenePhaseKey.self] = newValue }
	}
	public var dynamicTypeSize: DynamicTypeSize {
		get { self[_DynamicTypeSizeKey.self] }
		set { self[_DynamicTypeSizeKey.self] = newValue }
	}
	public var sizeCategory: ContentSizeCategory {
		get { self[_SizeCategoryKey.self] }
		set { self[_SizeCategoryKey.self] = newValue }
	}
	public var horizontalSizeClass: UserInterfaceSizeClass? {
		get { self[_HorizontalSizeClassKey.self] }
		set { self[_HorizontalSizeClassKey.self] = newValue }
	}
	public var verticalSizeClass: UserInterfaceSizeClass? {
		get { self[_VerticalSizeClassKey.self] }
		set { self[_VerticalSizeClassKey.self] = newValue }
	}
	public var openURL: OpenURLAction {
		get { self[_OpenURLKey.self] }
		set { self[_OpenURLKey.self] = newValue }
	}
	public var dismissWindow: DismissWindowAction { self[_DismissWindowKey.self] }
	public var imageScale: Image.Scale {
		get { self[_ImageScaleKey.self] }
		set { self[_ImageScaleKey.self] = newValue }
	}
	public var textCase: Text.Case? {
		get { self[_TextCaseKey.self] }
		set { self[_TextCaseKey.self] = newValue }
	}
}
