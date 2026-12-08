// SecureEnclave.swift - the Secure Enclave key types, on hardware that has no Secure Enclave
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import Foundation

public enum SecureEnclave {
	// no supported machine has one, so callers take their software key path
	public static var isAvailable: Bool { false }

	public enum P256 {
		public enum Signing {
			public struct PrivateKey {
				public let dataRepresentation: Data

				public init(compactRepresentable: Bool = true) throws {
					throw CryptoKitError.incorrectKeySize
				}

				public init(dataRepresentation: Data) throws {
					throw CryptoKitError.incorrectKeySize
				}

				public var publicKey: CryptoKit.P256.Signing.PublicKey {
					fatalError("a Secure Enclave key cannot exist without a Secure Enclave")
				}

				public func signature<D: Digest>(for digest: D) throws -> CryptoKit.P256.Signing.ECDSASignature {
					throw CryptoKitError.incorrectKeySize
				}

				public func signature<D: DataProtocol>(for data: D) throws -> CryptoKit.P256.Signing.ECDSASignature {
					throw CryptoKitError.incorrectKeySize
				}
			}
		}

		public enum KeyAgreement {
			public struct PrivateKey {
				public let dataRepresentation: Data

				public init(compactRepresentable: Bool = true) throws {
					throw CryptoKitError.incorrectKeySize
				}

				public init(dataRepresentation: Data) throws {
					throw CryptoKitError.incorrectKeySize
				}
			}
		}
	}
}
