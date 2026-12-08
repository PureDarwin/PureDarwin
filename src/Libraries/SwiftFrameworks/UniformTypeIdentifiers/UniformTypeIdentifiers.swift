// UniformTypeIdentifiers.swift - UTType, the Swift value type over the framework's Objective-C class
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

public struct UTType: Hashable, Sendable, CustomStringConvertible, CustomDebugStringConvertible, Codable {
	nonisolated(unsafe) let _object: _UTTypeObjC

	init(_object: _UTTypeObjC) { self._object = _object }

	public init?(_ identifier: String) {
		guard let o = _UTTypeObjC(identifier) else { return nil }
		_object = o
	}
	public init?(filenameExtension: String) {
		guard let o = _UTTypeObjC(filenameExtension: filenameExtension) else { return nil }
		_object = o
	}
	public init?(filenameExtension: String, conformingTo supertype: UTType = .data) {
		guard let o = _UTTypeObjC(filenameExtension: filenameExtension, conformingTo: supertype) else { return nil }
		_object = o
	}
	public init?(mimeType: String) {
		guard let o = _UTTypeObjC(mimeType: mimeType) else { return nil }
		_object = o
	}
	public init?(mimeType: String, conformingTo supertype: UTType = .data) {
		guard let o = _UTTypeObjC(mimeType: mimeType, conformingTo: supertype) else { return nil }
		_object = o
	}
	public init?(tag: String, tagClass: UTTagClass, conformingTo supertype: UTType?) {
		guard let o = _UTTypeObjC(tag: tag, tagClass: tagClass.rawValue, conformingTo: supertype) else { return nil }
		_object = o
	}
	public static func types(tag: String, tagClass: UTTagClass, conformingTo supertype: UTType?) -> [UTType] {
		_UTTypeObjC.types(tag: tag, tagClass: tagClass.rawValue, conformingTo: supertype)
	}
	public init(exportedAs identifier: String, conformingTo parentType: UTType? = nil) {
		_object = parentType.map { _UTTypeObjC(exportedAs: identifier, conformingTo: $0) } ?? _UTTypeObjC(exportedAs: identifier)
	}
	public init(importedAs identifier: String, conformingTo parentType: UTType? = nil) {
		_object = parentType.map { _UTTypeObjC(importedAs: identifier, conformingTo: $0) } ?? _UTTypeObjC(importedAs: identifier)
	}
	// a model code with an enclosure colour names a device icon type, which this system does not declare
	public init?(_deviceModelCode: String, enclosureColor: UTHardwareColor? = nil) { return nil }

	public var identifier: String { _object.identifier }
	public var preferredFilenameExtension: String? { _object.preferredFilenameExtension }
	public var preferredMIMEType: String? { _object.preferredMIMEType }
	public var localizedDescription: String? { _object.localizedDescription }
	public var tags: [UTTagClass: [String]] {
		var out: [UTTagClass: [String]] = [:]
		for (k, v) in _object.tags {
			guard let key = k as? String else { continue }
			if let list = v as? [String] { out[UTTagClass(rawValue: key)] = list }
			else if let one = v as? String { out[UTTagClass(rawValue: key)] = [one] }
		}
		return out
	}
	public var supertypes: Set<UTType> {
		Set(_object.supertypes.compactMap { ($0 as? _UTTypeObjC).map { UTType(_object: $0) } })
	}
	public var isDeclared: Bool { _object.isDeclared }
	public var isDynamic: Bool { _object.isDynamic }
	public var isPublic: Bool { _object.isPublicType }

	public func conforms(to type: UTType) -> Bool { _object.conforms(to: type) }
	public func isSubtype(of type: UTType) -> Bool { _object.isSubtype(of: type) }
	public func isSupertype(of type: UTType) -> Bool { _object.isSupertype(of: type) }

	public static func == (a: UTType, b: UTType) -> Bool { a.identifier.lowercased() == b.identifier.lowercased() }
	public func hash(into hasher: inout Hasher) { hasher.combine(identifier.lowercased()) }
	public var description: String { identifier }
	public var debugDescription: String { identifier }

	public init(from decoder: Decoder) throws {
		let c = try decoder.singleValueContainer()
		let id = try c.decode(String.self)
		guard let t = UTType(id) else {
			throw DecodingError.dataCorruptedError(in: c, debugDescription: "not a type identifier: \(id)")
		}
		self = t
	}
	public func encode(to encoder: Encoder) throws {
		var c = encoder.singleValueContainer()
		try c.encode(identifier)
	}

	static func _named(_ identifier: String) -> UTType { UTType(_object: _UTTypeObjC(identifier)!) }
}

public struct UTTagClass: RawRepresentable, Hashable, Sendable {
	public let rawValue: String
	public init(rawValue: String) { self.rawValue = rawValue }
	public static let filenameExtension = UTTagClass(rawValue: "public.filename-extension")
	public static let mimeType = UTTagClass(rawValue: "public.mime-type")
}

// the colours of a device enclosure, which name its icon
public enum UTHardwareColor: Sendable, Hashable {
	case black, white, silver, gold, spaceGray, other(String)
}

extension UTType: _ObjectiveCBridgeable {
	public func _bridgeToObjectiveC() -> _UTTypeObjC { _object }
	public static func _forceBridgeFromObjectiveC(_ source: _UTTypeObjC, result: inout UTType?) {
		result = UTType(_object: source)
	}
	public static func _conditionallyBridgeFromObjectiveC(_ source: _UTTypeObjC, result: inout UTType?) -> Bool {
		result = UTType(_object: source)
		return true
	}
	public static func _unconditionallyBridgeFromObjectiveC(_ source: _UTTypeObjC?) -> UTType {
		UTType(_object: source ?? _UTTypeObjC("public.data")!)
	}
}

extension UTType {
	public static var item: UTType { _named("public.item") }
	public static var content: UTType { _named("public.content") }
	public static var compositeContent: UTType { _named("public.composite-content") }
	public static var data: UTType { _named("public.data") }
	public static var directory: UTType { _named("public.directory") }
	public static var folder: UTType { _named("public.folder") }
	public static var volume: UTType { _named("public.volume") }
	public static var package: UTType { _named("com.apple.package") }
	public static var bundle: UTType { _named("com.apple.bundle") }
	public static var applicationBundle: UTType { _named("com.apple.application-bundle") }
	public static var executable: UTType { _named("public.executable") }
	public static var text: UTType { _named("public.text") }
	public static var plainText: UTType { _named("public.plain-text") }
	public static var utf8PlainText: UTType { _named("public.utf8-plain-text") }
	public static var utf16PlainText: UTType { _named("public.utf16-plain-text") }
	public static var utf16ExternalPlainText: UTType { _named("public.utf16-external-plain-text") }
	public static var rtf: UTType { _named("public.rtf") }
	public static var rtfd: UTType { _named("com.apple.rtfd") }
	public static var flatRTFD: UTType { _named("com.apple.flat-rtfd") }
	public static var webArchive: UTType { _named("com.apple.webarchive") }
	public static var html: UTType { _named("public.html") }
	public static var xml: UTType { _named("public.xml") }
	public static var sourceCode: UTType { _named("public.source-code") }
	public static var json: UTType { _named("public.json") }
	public static var vCard: UTType { _named("public.vcard") }
	public static var contact: UTType { _named("public.contact") }
	public static var propertyList: UTType { _named("com.apple.property-list") }
	public static var xmlPropertyList: UTType { _named("com.apple.xml-property-list") }
	public static var binaryPropertyList: UTType { _named("com.apple.binary-property-list") }
	public static var pdf: UTType { _named("com.adobe.pdf") }
	public static var url: UTType { _named("public.url") }
	public static var internetLocation: UTType { _named("com.apple.internet-location") }
	public static var internetShortcut: UTType { _named("com.microsoft.internet-shortcut") }
	public static var fileURL: UTType { _named("public.file-url") }
	public static var image: UTType { _named("public.image") }
	public static var png: UTType { _named("public.png") }
	public static var jpeg: UTType { _named("public.jpeg") }
	public static var gif: UTType { _named("com.compuserve.gif") }
	public static var tiff: UTType { _named("public.tiff") }
	public static var bmp: UTType { _named("com.microsoft.bmp") }
	public static var icns: UTType { _named("com.apple.icns") }
	public static var svg: UTType { _named("public.svg-image") }
	public static var heic: UTType { _named("public.heic") }
	public static var audiovisualContent: UTType { _named("public.audiovisual-content") }
	public static var movie: UTType { _named("public.movie") }
	public static var video: UTType { _named("public.video") }
	public static var audio: UTType { _named("public.audio") }
	public static var quickTimeMovie: UTType { _named("com.apple.quicktime-movie") }
	public static var mpeg4Movie: UTType { _named("public.mpeg-4") }
	public static var mpeg4Audio: UTType { _named("public.mpeg-4-audio") }
	public static var mp3: UTType { _named("public.mp3") }
	public static var wav: UTType { _named("com.microsoft.waveform-audio") }
	public static var archive: UTType { _named("public.archive") }
	public static var zip: UTType { _named("public.zip-archive") }
	public static var gzip: UTType { _named("org.gnu.gnu-zip-archive") }
	public static var font: UTType { _named("public.font") }
	public static var log: UTType { _named("public.log") }
	public static var usd: UTType { _named("com.pixar.universal-scene-description") }
	public static var threeDContent: UTType { _named("public.3d-content") }
	public static var swiftSource: UTType { _named("public.swift-source") }
	public static var cHeader: UTType { _named("public.c-header") }
	public static var cSource: UTType { _named("public.c-source") }
	public static var cPlusPlusHeader: UTType { _named("public.c-plus-plus-header") }
	public static var cPlusPlusSource: UTType { _named("public.c-plus-plus-source") }
	public static var objectiveCSource: UTType { _named("public.objective-c-source") }
	public static var objectiveCPlusPlusSource: UTType { _named("public.objective-c-plus-plus-source") }
	public static var commaSeparatedText: UTType { _named("public.comma-separated-values-text") }
	public static var framework: UTType { _named("com.apple.framework") }
	public static var appleProtectedMPEG4Video: UTType { _named("com.apple.protected-mpeg-4-video") }
	public static var symbolicLink: UTType { _named("public.symlink") }
	public static var unixExecutable: UTType { _named("public.unix-executable") }
	public static var xpcService: UTType { _named("com.apple.xpc-service") }
	public static var application: UTType { _named("com.apple.application") }
	public static var assemblyLanguageSource: UTType { _named("public.assembly-source") }
	public static var shellScript: UTType { _named("public.shell-script") }
	public static var script: UTType { _named("public.script") }
	public static var pythonScript: UTType { _named("public.python-script") }
}

extension URL {
	// the URL with the type's preferred filename extension added
	public func appendingPathExtension(for contentType: UTType) -> URL {
		guard let ext = contentType.preferredFilenameExtension else { return self }
		return appendingPathExtension(ext)
	}
	public mutating func appendPathExtension(for contentType: UTType) {
		self = appendingPathExtension(for: contentType)
	}
}

extension URLResourceValues {
	// the file's type, from the extension of its name
	public var contentType: UTType? {
		if let name = name, !(name as NSString).pathExtension.isEmpty {
			return UTType(filenameExtension: (name as NSString).pathExtension)
		}
		return nil
	}
}
