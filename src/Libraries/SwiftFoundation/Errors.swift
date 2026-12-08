//===----------------------------------------------------------------------===//
//
// This source file is part of the Swift.org open source project
//
// Copyright (c) 2014 - 2017 Apple Inc. and the Swift project authors
// Licensed under Apache License v2.0 with Runtime Library Exception
//
// See https://swift.org/LICENSE.txt for license information
// See https://swift.org/CONTRIBUTORS.txt for the list of Swift project authors
//
//===----------------------------------------------------------------------===//
// Adapted for PureDarwin from swift-5.4.3-RELEASE stdlib/public/Darwin/Foundation/NSError.swift:
// the protocols of errors that are an NSError underneath, with a typed code

@_exported import Foundation

// an error type that can be made from an NSError
public protocol _ObjectiveCBridgeableError: Error {
	init?(_bridgedNSError: __shared NSError)
}

// an error that is an NSError underneath, with a typed code
public protocol _BridgedStoredNSError: _ObjectiveCBridgeableError, CustomNSError, Hashable {
	associatedtype Code: _ErrorCodeProtocol, RawRepresentable where Code.RawValue: FixedWidthInteger
	var _nsError: NSError { get }
	init(_nsError error: NSError)
}

// the code of such an error
public protocol _ErrorCodeProtocol: Equatable {
	associatedtype _ErrorType: _BridgedStoredNSError where _ErrorType.Code == Self
}

extension _ErrorCodeProtocol {
	public static func ~= (match: Self, error: Error) -> Bool {
		guard let specificError = error as? Self._ErrorType else { return false }
		return match == specificError.code
	}
}

extension _BridgedStoredNSError {
	public var code: Code { Code(rawValue: numericCast(_nsError.code))! }

	public init(_ code: Code, userInfo: [String: Any] = [:]) {
		self.init(_nsError: NSError(domain: Self.errorDomain, code: numericCast(code.rawValue), userInfo: userInfo))
	}

	public var userInfo: [String: Any] { errorUserInfo }

	public init?(_bridgedNSError error: NSError) {
		if error.domain != Self.errorDomain { return nil }
		self.init(_nsError: error)
	}

	public static var errorDomain: String { String(reflecting: self) }
	public var errorCode: Int { _nsError.code }

	public var errorUserInfo: [String: Any] {
		var r: [String: Any] = [:]
		for (k, v) in _nsError.userInfo { if let key = k as? String { r[key] = v } }
		return r
	}

	public func hash(into hasher: inout Hasher) {
		hasher.combine(_nsError.domain)
		hasher.combine(_nsError.code)
	}

	public func _getEmbeddedNSError() -> AnyObject? { _nsError }

	public static func == (lhs: Self, rhs: Self) -> Bool {
		return lhs._nsError.domain == rhs._nsError.domain && lhs._nsError.code == rhs._nsError.code
	}
}

extension Error where Self: CustomNSError, Self: RawRepresentable, Self.RawValue: FixedWidthInteger {
	public var _code: Int { errorCode }
}

extension CocoaError.Code: _ErrorCodeProtocol {
	public typealias _ErrorType = CocoaError
}

extension CocoaError: _BridgedStoredNSError {
	public var _nsError: NSError { NSError(domain: CocoaError.errorDomain, code: code.rawValue, userInfo: userInfo) }

	public init(_nsError error: NSError) {
		var info: [String: Any] = [:]
		for (k, v) in error.userInfo { if let key = k as? String { info[key] = v } }
		self.init(CocoaError.Code(rawValue: error.code), userInfo: info)
	}
}

extension CocoaError.Code {
	public static var coderInvalidValue: CocoaError.Code { CocoaError.Code(rawValue: 4866) }
}

extension CocoaError {
	public static var coderInvalidValue: CocoaError.Code { .coderInvalidValue }
}

// the runtime calls this by name for "error as? SomeBridgedError"
public func _bridgeNSErrorToError<T: _ObjectiveCBridgeableError>(_ error: NSError, out: UnsafeMutablePointer<T>) -> Bool {
	if let bridged = T(_bridgedNSError: error) {
		out.initialize(to: bridged)
		return true
	}
	return false
}

// and this for the user info of a Swift error bridged to NSError
public func _getErrorDefaultUserInfo<T: Error>(_ error: T) -> AnyObject? {
	var result: [String: Any] = (error as? CustomNSError)?.errorUserInfo ?? [:]
	if let e = error as? LocalizedError {
		if let v = e.errorDescription { result["NSLocalizedDescription"] = v }
		if let v = e.failureReason { result["NSLocalizedFailureReason"] = v }
		if let v = e.recoverySuggestion { result["NSLocalizedRecoverySuggestion"] = v }
		if let v = e.helpAnchor { result["NSHelpAnchor"] = v }
	}
	return result as NSDictionary
}

// the runtime finds NSError's Error conformance through CFError's, by name
extension CFError: Error {
	public var _domain: String { CFErrorGetDomain(self) as String }
	public var _code: Int { CFErrorGetCode(self) }
	public var _userInfo: AnyObject? { CFErrorCopyUserInfo(self) as AnyObject }
	public func _getEmbeddedNSError() -> AnyObject? { self }
}
