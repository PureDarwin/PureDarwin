// AttributedText.swift - the SwiftUI attributes of an AttributedString, and Text made from one
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation

extension Color: Hashable {
	public static func == (l: Color, r: Color) -> Bool { l.resolve(.light) == r.resolve(.light) && l.resolve(.dark) == r.resolve(.dark) }
	public func hash(into h: inout Hasher) {
		for s in [ColorScheme.light, .dark] { let c = resolve(s); h.combine(c.r); h.combine(c.g); h.combine(c.b); h.combine(c.a) }
	}
}

extension AttributeScopes {
	public struct SwiftUIAttributes: AttributeScope {
		public let foregroundColor: ForegroundColorAttribute
		public let backgroundColor: BackgroundColorAttribute
		public let font: FontAttribute
		public let underlineStyle: UnderlineStyleAttribute
		public let strikethroughStyle: StrikethroughStyleAttribute
		public let baselineOffset: BaselineOffsetAttribute
		public let kern: KerningAttribute
		public let tracking: TrackingAttribute
		public let foundation: FoundationAttributes

		public enum ForegroundColorAttribute: AttributedStringKey {
			public typealias Value = Color
			public static let name = "SwiftUI.ForegroundColor"
		}
		public enum BackgroundColorAttribute: AttributedStringKey {
			public typealias Value = Color
			public static let name = "SwiftUI.BackgroundColor"
		}
		public enum FontAttribute: AttributedStringKey {
			public typealias Value = Font
			public static let name = "SwiftUI.Font"
		}
		public enum UnderlineStyleAttribute: AttributedStringKey {
			public typealias Value = Text.LineStyle
			public static let name = "SwiftUI.UnderlineStyle"
		}
		public enum StrikethroughStyleAttribute: AttributedStringKey {
			public typealias Value = Text.LineStyle
			public static let name = "SwiftUI.StrikethroughStyle"
		}
		public enum BaselineOffsetAttribute: AttributedStringKey {
			public typealias Value = CGFloat
			public static let name = "SwiftUI.BaselineOffset"
		}
		public enum KerningAttribute: AttributedStringKey {
			public typealias Value = CGFloat
			public static let name = "SwiftUI.Kern"
		}
		public enum TrackingAttribute: AttributedStringKey {
			public typealias Value = CGFloat
			public static let name = "SwiftUI.Tracking"
		}
	}

	public var swiftUI: SwiftUIAttributes.Type { SwiftUIAttributes.self }
}

extension AttributeDynamicLookup {
	public subscript<T: AttributedStringKey>(dynamicMember keyPath: KeyPath<AttributeScopes.SwiftUIAttributes, T>) -> T {
		return self[T.self]
	}
}

extension Text {
	@_disfavoredOverload
	public init(_ attributed: AttributedString) {
		var out: [Run] = []
		for run in attributed.runs {
			var r = Run(s: String(attributed[run.range].characters))
			r.color = run.foregroundColor
			r.font = run.font
			r.background = run.backgroundColor
			if let intent = run.inlinePresentationIntent {
				if intent.contains(.stronglyEmphasized) { r.weight = .bold }
				if intent.contains(.emphasized) { r.italic = true }
				if intent.contains(.code) { r.mono = true }
			}
			out.append(r)
		}
		self.init(runs: out.isEmpty ? [Run(s: "")] : out)
	}
}
