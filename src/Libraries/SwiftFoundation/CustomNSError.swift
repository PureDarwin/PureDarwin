// CustomNSError.swift - errors that name their NSError domain, code and user info, and the stored NSError ones
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

public protocol CustomNSError: Error {
	static var errorDomain: String { get }
	var errorCode: Int { get }
	var errorUserInfo: [String: Any] { get }
}

extension CustomNSError {
	// the module qualified type name, as an Error bridged without a domain gets
	public static var errorDomain: String { String(reflecting: self) }
	public var errorCode: Int { _getDefaultErrorCode(self) }
	public var errorUserInfo: [String: Any] { [:] }
}

extension Error where Self: CustomNSError {
	public var _domain: String { Self.errorDomain }
	public var _code: Int { errorCode }
}

extension POSIXErrorCode: _ErrorCodeProtocol {
	public typealias _ErrorType = POSIXError
}

extension POSIXError: _BridgedStoredNSError {
	public typealias Code = POSIXErrorCode
	public var _nsError: NSError { NSError(domain: "NSPOSIXErrorDomain", code: Int(code.rawValue), userInfo: [:]) }
	public init(_nsError error: NSError) { self.init(POSIXErrorCode(rawValue: Int32(truncatingIfNeeded: error.code)) ?? .EINVAL) }
}
