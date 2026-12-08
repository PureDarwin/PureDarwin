// Display.swift - how types and values are shown: display representations, dialogs and the protocols that provide them
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

// a value kept behind a reference
final class _Box<T>: @unchecked Sendable {
	let value: T
	init(_ value: T) { self.value = value }
}

public struct DisplayRepresentation: @unchecked Sendable, ExpressibleByStringInterpolation {
	public struct Image: Sendable, Equatable {
		// tints a symbol would be drawn with, nothing draws it on PD
		struct Colorization: @unchecked Sendable {
			var foreground: AnyObject?
			var background: AnyObject?
		}

		enum Storage: @unchecked Sendable {
			case symbol(systemName: String, colorization: Colorization, configuration: AnyObject?)
			case name(String, isTemplate: Bool?)
			case data(Data, isTemplate: Bool?)
			case url(_Box<URL>, isTemplate: Bool?)
		}
		var storage: Storage
		// room for the drawing options the Mac keeps, so the size matches
		var _reserved: (Int, Int, Int, Int, Int) = (0, 0, 0, 0, 0)
		var _style: UInt8 = 0

		init(storage: Storage) { self.storage = storage }

		public init(systemName: String, isTemplate: Bool? = nil) {
			self.init(storage: .symbol(systemName: systemName, colorization: Colorization(), configuration: nil))
		}
		public init(named name: String, isTemplate: Bool? = nil) { self.init(storage: .name(name, isTemplate: isTemplate)) }
		public init(data: Data, isTemplate: Bool? = nil) { self.init(storage: .data(data, isTemplate: isTemplate)) }
		public init(url: URL, isTemplate: Bool? = nil) { self.init(storage: .url(_Box(url), isTemplate: isTemplate)) }

		// the same picture, however it is tinted
		public static func == (a: Image, b: Image) -> Bool {
			switch (a.storage, b.storage) {
			case (.symbol(let x, _, _), .symbol(let y, _, _)), (.name(let x, _), .name(let y, _)): return x == y
			case (.data(let x, _), .data(let y, _)): return x == y
			case (.url(let x, _), .url(let y, _)): return x.value == y.value
			default: return false
			}
		}
	}

	public var title: LocalizedStringResource
	public var subtitle: LocalizedStringResource?
	public var image: Image?
	var sharedIndexedViewData: Data?
	var snippetPluginModel: AnyObject?
	public var synonyms: [LocalizedStringResource]
	var descriptionText: LocalizedStringResource?

	public init(title: LocalizedStringResource, subtitle: LocalizedStringResource? = nil, image: Image? = nil) {
		self.title = title
		self.subtitle = subtitle
		self.image = image
		synonyms = []
	}

	public init(title: LocalizedStringResource, subtitle: LocalizedStringResource? = nil, image: Image? = nil, synonyms: [LocalizedStringResource]) {
		self.init(title: title, subtitle: subtitle, image: image)
		self.synonyms = synonyms
	}

	public init(stringLiteral value: String) { self.init(title: LocalizedStringResource(stringLiteral: value)) }

	public init(stringInterpolation: LocalizedStringResource.StringInterpolation) {
		self.init(title: LocalizedStringResource(stringInterpolation: stringInterpolation))
	}
}

public struct TypeDisplayRepresentation: Sendable, ExpressibleByStringInterpolation {
	public var name: LocalizedStringResource
	public var numericFormat: LocalizedStringResource?
	public var synonyms: [LocalizedStringResource]

	public init(name: LocalizedStringResource, numericFormat: LocalizedStringResource? = nil) {
		self.name = name
		self.numericFormat = numericFormat
		synonyms = []
	}

	public init(name: LocalizedStringResource, numericFormat: LocalizedStringResource? = nil, synonyms: [LocalizedStringResource]) {
		self.init(name: name, numericFormat: numericFormat)
		self.synonyms = synonyms
	}

	public init(stringLiteral value: String) { self.init(name: LocalizedStringResource(stringLiteral: value)) }

	public init(stringInterpolation: LocalizedStringResource.StringInterpolation) {
		self.init(name: LocalizedStringResource(stringInterpolation: stringInterpolation))
	}
}

// what the system would say when asking for a value or showing a result
public struct IntentDialog: Sendable, ExpressibleByStringInterpolation {
	enum Storage: Sendable {
		case dialog(full: _Box<LocalizedStringResource>, supporting: _Box<LocalizedStringResource>?, systemImageName: String?)
	}
	var storage: Storage
	// room for what the Mac keeps beside the text, so the size matches
	var _reserved: (Int, Int) = (0, 0)
	var _kind: UInt8 = 0

	public init(full: LocalizedStringResource, supporting: LocalizedStringResource? = nil, systemImageName: String? = nil) {
		storage = .dialog(full: _Box(full), supporting: supporting.map { _Box($0) }, systemImageName: systemImageName)
	}

	public init(_ resource: LocalizedStringResource) { self.init(full: resource) }

	public init(stringLiteral value: String) { self.init(LocalizedStringResource(stringLiteral: value)) }

	public init(stringInterpolation: LocalizedStringResource.StringInterpolation) {
		self.init(LocalizedStringResource(stringInterpolation: stringInterpolation))
	}

	// the full text, as the system would show it
	var full: LocalizedStringResource {
		switch storage { case .dialog(let f, _, _): return f.value }
	}

	var supporting: LocalizedStringResource? {
		switch storage { case .dialog(_, let s, _): return s?.value }
	}
}

public protocol TypeDisplayRepresentable {
	static var typeDisplayRepresentation: TypeDisplayRepresentation { get }
}

public protocol InstanceDisplayRepresentable: CustomLocalizedStringResourceConvertible {
	var displayRepresentation: DisplayRepresentation { get }
}

extension InstanceDisplayRepresentable {
	public var localizedStringResource: LocalizedStringResource { "\(displayRepresentation.title)" }
}

public protocol DisplayRepresentable: TypeDisplayRepresentable, InstanceDisplayRepresentable {}

// names for the two values of a Bool parameter
extension Bool {
	public struct IntentDisplayName: Sendable {
		public var `true`: LocalizedStringResource
		public var `false`: LocalizedStringResource

		public init(true: LocalizedStringResource, false: LocalizedStringResource) {
			self.true = `true`
			self.false = `false`
		}
	}
}
