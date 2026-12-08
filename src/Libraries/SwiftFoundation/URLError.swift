// URLError.swift - the NSURLErrorDomain error with its typed code
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
@_exported import Foundation

public struct URLError: _BridgedStoredNSError {
	public let _nsError: NSError
	public init(_nsError error: NSError) { _nsError = error }
	public static var errorDomain: String { "NSURLErrorDomain" }

	public struct Code: RawRepresentable, Hashable, Sendable, _ErrorCodeProtocol {
		public typealias _ErrorType = URLError
		public let rawValue: Int
		public init(rawValue: Int) { self.rawValue = rawValue }
		public static var unknown: Code { Code(rawValue: -1) }
		public static var cancelled: Code { Code(rawValue: -999) }
		public static var badURL: Code { Code(rawValue: -1000) }
		public static var timedOut: Code { Code(rawValue: -1001) }
		public static var unsupportedURL: Code { Code(rawValue: -1002) }
		public static var cannotFindHost: Code { Code(rawValue: -1003) }
		public static var cannotConnectToHost: Code { Code(rawValue: -1004) }
		public static var networkConnectionLost: Code { Code(rawValue: -1005) }
		public static var dnsLookupFailed: Code { Code(rawValue: -1006) }
		public static var httpTooManyRedirects: Code { Code(rawValue: -1007) }
		public static var resourceUnavailable: Code { Code(rawValue: -1008) }
		public static var notConnectedToInternet: Code { Code(rawValue: -1009) }
		public static var redirectToNonExistentLocation: Code { Code(rawValue: -1010) }
		public static var badServerResponse: Code { Code(rawValue: -1011) }
		public static var userCancelledAuthentication: Code { Code(rawValue: -1012) }
		public static var userAuthenticationRequired: Code { Code(rawValue: -1013) }
		public static var zeroByteResource: Code { Code(rawValue: -1014) }
		public static var cannotDecodeRawData: Code { Code(rawValue: -1015) }
		public static var cannotDecodeContentData: Code { Code(rawValue: -1016) }
		public static var cannotParseResponse: Code { Code(rawValue: -1017) }
		public static var internationalRoamingOff: Code { Code(rawValue: -1018) }
		public static var callIsActive: Code { Code(rawValue: -1019) }
		public static var dataNotAllowed: Code { Code(rawValue: -1020) }
		public static var requestBodyStreamExhausted: Code { Code(rawValue: -1021) }
		public static var appTransportSecurityRequiresSecureConnection: Code { Code(rawValue: -1022) }
		public static var fileDoesNotExist: Code { Code(rawValue: -1100) }
		public static var fileIsDirectory: Code { Code(rawValue: -1101) }
		public static var noPermissionsToReadFile: Code { Code(rawValue: -1102) }
		public static var dataLengthExceedsMaximum: Code { Code(rawValue: -1103) }
		public static var secureConnectionFailed: Code { Code(rawValue: -1200) }
		public static var serverCertificateHasBadDate: Code { Code(rawValue: -1201) }
		public static var serverCertificateUntrusted: Code { Code(rawValue: -1202) }
		public static var serverCertificateHasUnknownRoot: Code { Code(rawValue: -1203) }
		public static var serverCertificateNotYetValid: Code { Code(rawValue: -1204) }
		public static var clientCertificateRejected: Code { Code(rawValue: -1205) }
		public static var clientCertificateRequired: Code { Code(rawValue: -1206) }
		public static var cannotLoadFromNetwork: Code { Code(rawValue: -2000) }
	}

	public static var cancelled: Code { .cancelled }
	public static var badURL: Code { .badURL }
	public static var timedOut: Code { .timedOut }
	public static var unsupportedURL: Code { .unsupportedURL }
	public static var cannotFindHost: Code { .cannotFindHost }
	public static var cannotConnectToHost: Code { .cannotConnectToHost }
	public static var networkConnectionLost: Code { .networkConnectionLost }
	public static var dnsLookupFailed: Code { .dnsLookupFailed }
	public static var httpTooManyRedirects: Code { .httpTooManyRedirects }
	public static var resourceUnavailable: Code { .resourceUnavailable }
	public static var notConnectedToInternet: Code { .notConnectedToInternet }
	public static var redirectToNonExistentLocation: Code { .redirectToNonExistentLocation }
	public static var badServerResponse: Code { .badServerResponse }
	public static var userCancelledAuthentication: Code { .userCancelledAuthentication }
	public static var userAuthenticationRequired: Code { .userAuthenticationRequired }
	public static var zeroByteResource: Code { .zeroByteResource }
	public static var cannotDecodeRawData: Code { .cannotDecodeRawData }
	public static var cannotDecodeContentData: Code { .cannotDecodeContentData }
	public static var cannotParseResponse: Code { .cannotParseResponse }
	public static var internationalRoamingOff: Code { .internationalRoamingOff }
	public static var callIsActive: Code { .callIsActive }
	public static var dataNotAllowed: Code { .dataNotAllowed }
	public static var requestBodyStreamExhausted: Code { .requestBodyStreamExhausted }
	public static var appTransportSecurityRequiresSecureConnection: Code { .appTransportSecurityRequiresSecureConnection }
	public static var fileDoesNotExist: Code { .fileDoesNotExist }
	public static var fileIsDirectory: Code { .fileIsDirectory }
	public static var noPermissionsToReadFile: Code { .noPermissionsToReadFile }
	public static var dataLengthExceedsMaximum: Code { .dataLengthExceedsMaximum }
	public static var secureConnectionFailed: Code { .secureConnectionFailed }
	public static var serverCertificateHasBadDate: Code { .serverCertificateHasBadDate }
	public static var serverCertificateUntrusted: Code { .serverCertificateUntrusted }
	public static var serverCertificateHasUnknownRoot: Code { .serverCertificateHasUnknownRoot }
	public static var serverCertificateNotYetValid: Code { .serverCertificateNotYetValid }
	public static var clientCertificateRejected: Code { .clientCertificateRejected }
	public static var clientCertificateRequired: Code { .clientCertificateRequired }
	public static var cannotLoadFromNetwork: Code { .cannotLoadFromNetwork }

	public static func == (a: URLError, b: URLError) -> Bool { a._nsError.isEqual(b._nsError) }
	public func hash(into h: inout Hasher) { h.combine(_nsError.hash) }

	public var failingURL: URL? { _nsError.userInfo["NSErrorFailingURLKey"] as? URL }
	public var failureURLString: String? { _nsError.userInfo["NSErrorFailingURLStringKey"] as? String }
}
