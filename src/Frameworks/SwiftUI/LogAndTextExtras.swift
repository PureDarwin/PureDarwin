// LogAndTextExtras.swift - SwiftUI.Log, Font.system optional weight/design, and Text formatting extras
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
@_implementationOnly import _PDSwiftUIShims

public enum Log {
	@_silgen_name("$s7SwiftUI3LogO013runtimeIssuesC0So9OS_os_logCvgZ")
	public static func _runtimeIssuesLog() -> UnsafeMutableRawPointer {
		return PDRuntimeIssuesLog()
	}
}

extension Font {
	@_disfavoredOverload
	public static func system(size: CGFloat, weight: Font.Weight? = nil, design: Font.Design? = nil) -> Font {
		Font.system(size: size, weight: weight ?? .regular, design: design ?? .default)
	}
}

extension Text {
	public init(_ key: LocalizedStringKey, tableName: String? = nil, bundle: Bundle? = nil, comment: StaticString? = nil) {
		self.init(verbatim: key.string)
	}

	public func strikethrough(_ active: Bool = true, color: Color? = nil) -> Text { self }
	public func underline(_ active: Bool = true, color: Color? = nil) -> Text { self }
}
