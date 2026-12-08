// Localization.swift - String.LocalizationValue, LocalizedStringResource and String(localized:), looked up in a bundle's
// strings tables and formatted with the interpolated arguments
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

// a value that can stand in a localized format string, with the printf specifier it takes
public protocol _FormatSpecifiable: Equatable {
	associatedtype _Arg: CVarArg
	var _arg: _Arg { get }
	var _specifier: String { get }
}

extension Int: _FormatSpecifiable {
	public var _arg: Int64 { Int64(self) }
	public var _specifier: String { "%lld" }
}

extension Int8: _FormatSpecifiable {
	public var _arg: Int32 { Int32(self) }
	public var _specifier: String { "%d" }
}

extension Int16: _FormatSpecifiable {
	public var _arg: Int32 { Int32(self) }
	public var _specifier: String { "%d" }
}

extension Int32: _FormatSpecifiable {
	public var _arg: Int32 { self }
	public var _specifier: String { "%d" }
}

extension Int64: _FormatSpecifiable {
	public var _arg: Int64 { self }
	public var _specifier: String { "%lld" }
}

extension UInt: _FormatSpecifiable {
	public var _arg: UInt64 { UInt64(self) }
	public var _specifier: String { "%llu" }
}

extension UInt8: _FormatSpecifiable {
	public var _arg: UInt32 { UInt32(self) }
	public var _specifier: String { "%u" }
}

extension UInt16: _FormatSpecifiable {
	public var _arg: UInt32 { UInt32(self) }
	public var _specifier: String { "%u" }
}

extension UInt32: _FormatSpecifiable {
	public var _arg: UInt32 { self }
	public var _specifier: String { "%u" }
}

extension UInt64: _FormatSpecifiable {
	public var _arg: UInt64 { self }
	public var _specifier: String { "%llu" }
}

extension Float: _FormatSpecifiable {
	public var _arg: Double { Double(self) }
	public var _specifier: String { "%f" }
}

extension Double: _FormatSpecifiable {
	public var _arg: Double { self }
	public var _specifier: String { "%lf" }
}

extension String {
	// a format key and its arguments, kept so the key can be looked up before formatting
	public struct LocalizationValue: Equatable, Hashable, Codable, Sendable, ExpressibleByStringInterpolation, CustomStringConvertible {
		enum Argument: Hashable, Codable, Sendable {
			case string(String)
			case int(Int64)
			case uint(UInt64)
			case double(Double)
			case int32(Int32)
			case uint32(UInt32)
			// an object placeholder, formatted with no object
			case null

			var cVarArg: CVarArg {
				switch self {
				case .string(let s): return s as NSString
				case .int(let v): return v
				case .uint(let v): return v
				case .double(let v): return v
				case .int32(let v): return v
				case .uint32(let v): return v
				case .null: return "(null)" as NSString
				}
			}
		}

		var arguments: [Argument]
		var key: String

		public init(_ value: String) {
			// a plain string has no specifiers, so a literal percent sign is doubled
			key = value.replacingOccurrences(of: "%", with: "%%")
			arguments = []
		}

		public init(stringLiteral value: String) { self.init(value) }

		public init(stringInterpolation: StringInterpolation) {
			key = stringInterpolation.format
			arguments = stringInterpolation.arguments
		}

		public var description: String { _format(key) }

		func _format(_ format: String, locale: Locale? = nil) -> String {
			if arguments.isEmpty { return String(format: format, locale: locale, arguments: []) }
			return String(format: format, locale: locale, arguments: arguments.map { $0.cVarArg })
		}

		// a format argument whose value is filled in later
		public enum Placeholder: Hashable, Codable, Sendable {
			case int
			case uint
			case float
			case double
			case object
		}

		public struct StringInterpolation: StringInterpolationProtocol, Sendable {
			var format: String
			var arguments: [Argument]

			public init(literalCapacity: Int, interpolationCount: Int) {
				format = ""
				format.reserveCapacity(literalCapacity + 2 * interpolationCount)
				arguments = []
				arguments.reserveCapacity(interpolationCount)
			}

			public mutating func appendLiteral(_ literal: String) {
				format += literal.replacingOccurrences(of: "%", with: "%%")
			}

			public mutating func appendInterpolation(placeholder: Placeholder) {
				switch placeholder {
				case .int: format += "%lld"; arguments.append(.int(0))
				case .uint: format += "%llu"; arguments.append(.uint(0))
				case .float: format += "%f"; arguments.append(.double(0))
				case .double: format += "%lf"; arguments.append(.double(0))
				case .object: format += "%@"; arguments.append(.null)
				}
			}

			public mutating func appendInterpolation(_ string: String) {
				format += "%@"
				arguments.append(.string(string))
			}

			public mutating func appendInterpolation<T: _FormatSpecifiable>(_ value: T) {
				appendInterpolation(value, specifier: value._specifier)
			}

			public mutating func appendInterpolation<T: _FormatSpecifiable>(_ value: T, specifier: String) {
				format += specifier
				switch value._arg {
				case let v as Int64: arguments.append(.int(v))
				case let v as UInt64: arguments.append(.uint(v))
				case let v as Int32: arguments.append(.int32(v))
				case let v as UInt32: arguments.append(.uint32(v))
				case let v as Double: arguments.append(.double(v))
				default: arguments.append(.string("\(value)"))
				}
			}

			public mutating func appendInterpolation<T: NSObject>(_ object: T) {
				format += "%@"
				arguments.append(.string(object.description))
			}

			public mutating func appendInterpolation(_ value: LocalizedStringResource) {
				format += "%@"
				arguments.append(.string(String(localized: value)))
			}
		}
	}
}

// a localizable string to look up later: the key, its default, and where to look
public struct LocalizedStringResource: Equatable, Hashable, Codable, Sendable, ExpressibleByStringInterpolation, CustomStringConvertible, CustomLocalizedStringResourceConvertible {
	public typealias StringInterpolation = String.LocalizationValue.StringInterpolation

	public enum BundleDescription: Equatable, Hashable, Codable, Sendable {
		case main
		case forClass(AnyClass)
		case atURL(URL)

		public static func == (a: BundleDescription, b: BundleDescription) -> Bool {
			switch (a, b) {
			case (.main, .main): return true
			case (.forClass(let x), .forClass(let y)): return x == y
			case (.atURL(let x), .atURL(let y)): return x == y
			default: return false
			}
		}

		public func hash(into h: inout Hasher) {
			switch self {
			case .main: h.combine(0)
			case .forClass(let c): h.combine(ObjectIdentifier(c))
			case .atURL(let u): h.combine(u)
			}
		}

		enum CodingKeys: String, CodingKey { case url }

		public init(from decoder: Decoder) throws {
			let c = try decoder.container(keyedBy: CodingKeys.self)
			if let u = try c.decodeIfPresent(URL.self, forKey: .url) { self = .atURL(u) } else { self = .main }
		}

		public func encode(to encoder: Encoder) throws {
			var c = encoder.container(keyedBy: CodingKeys.self)
			switch self {
			case .main: break
			case .forClass(let cls): try c.encode(Bundle(for: cls).bundleURL, forKey: .url)
			case .atURL(let u): try c.encode(u, forKey: .url)
			}
		}

		var bundle: Bundle {
			switch self {
			case .main: return Bundle.main
			case .forClass(let c): return Bundle(for: c)
			case .atURL(let u): return Bundle(url: u) ?? Bundle.main
			}
		}
	}

	public var key: String
	public var defaultValue: String.LocalizationValue
	public var table: String?
	public var locale: Locale
	public var bundle: BundleDescription
	// the Mac keeps a bundle URL here, the room keeps the size and the offsets after it the same
	var _reserved: Int = 0
	var _comment: String?

	public init(_ keyAndValue: String.LocalizationValue, table: String? = nil, locale: Locale = .current, bundle: BundleDescription = .main, comment: StaticString? = nil) {
		key = keyAndValue.key
		defaultValue = keyAndValue
		self.table = table
		self.locale = locale
		self.bundle = bundle
		_comment = comment.map { "\($0)" }
	}

	public init(_ key: StaticString, defaultValue: String.LocalizationValue, table: String? = nil, locale: Locale = .current, bundle: BundleDescription = .main, comment: StaticString? = nil) {
		self.key = "\(key)"
		self.defaultValue = defaultValue
		self.table = table
		self.locale = locale
		self.bundle = bundle
		_comment = comment.map { "\($0)" }
	}

	public init(stringLiteral value: String) { self.init(String.LocalizationValue(value)) }

	public init(stringInterpolation: StringInterpolation) { self.init(String.LocalizationValue(stringInterpolation: stringInterpolation)) }

	public var localizedStringResource: LocalizedStringResource { self }
	public var description: String { String(localized: self) }

	enum CodingKeys: String, CodingKey { case key, defaultValue, table, locale, bundle }

	public init(from decoder: Decoder) throws {
		let c = try decoder.container(keyedBy: CodingKeys.self)
		key = try c.decode(String.self, forKey: .key)
		defaultValue = try c.decode(String.LocalizationValue.self, forKey: .defaultValue)
		table = try c.decodeIfPresent(String.self, forKey: .table)
		locale = Locale(identifier: try c.decodeIfPresent(String.self, forKey: .locale) ?? Locale.current.identifier)
		bundle = try c.decodeIfPresent(BundleDescription.self, forKey: .bundle) ?? .main
	}

	public func encode(to encoder: Encoder) throws {
		var c = encoder.container(keyedBy: CodingKeys.self)
		try c.encode(key, forKey: .key)
		try c.encode(defaultValue, forKey: .defaultValue)
		try c.encodeIfPresent(table, forKey: .table)
		try c.encode(locale.identifier, forKey: .locale)
		try c.encode(bundle, forKey: .bundle)
	}

	public static func == (a: LocalizedStringResource, b: LocalizedStringResource) -> Bool {
		a.key == b.key && a.defaultValue == b.defaultValue && a.table == b.table && a.locale.identifier == b.locale.identifier && a.bundle == b.bundle
	}

	public func hash(into h: inout Hasher) {
		h.combine(key)
		h.combine(defaultValue)
		h.combine(table)
	}
}

// a type that names the localized string describing it
public protocol CustomLocalizedStringResourceConvertible {
	var localizedStringResource: LocalizedStringResource { get }
}

func _localizedFormat(key: String, defaultFormat: String, table: String?, bundle: Bundle?) -> String {
	return (bundle ?? Bundle.main).localizedString(forKey: key, value: defaultFormat, table: table)
}

extension String {
	public init(localized keyAndValue: String.LocalizationValue, table: String? = nil, bundle: Bundle? = nil, locale: Locale = .current, comment: StaticString? = nil) {
		let format = _localizedFormat(key: keyAndValue.key, defaultFormat: keyAndValue.key, table: table, bundle: bundle)
		self = keyAndValue._format(format, locale: locale)
	}

	public init(localized key: StaticString, defaultValue: String.LocalizationValue, table: String? = nil, bundle: Bundle? = nil, locale: Locale = .current, comment: StaticString? = nil) {
		let format = _localizedFormat(key: "\(key)", defaultFormat: defaultValue.key, table: table, bundle: bundle)
		self = defaultValue._format(format, locale: locale)
	}

	public init(localized resource: LocalizedStringResource) {
		let format = _localizedFormat(key: resource.key, defaultFormat: resource.defaultValue.key, table: resource.table, bundle: resource.bundle.bundle)
		self = resource.defaultValue._format(format, locale: resource.locale)
	}
}
