// StoreKit.swift - StoreKit 2 Swift types (no store: empty entitlements and failed product requests)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

import Foundation

public enum AppStore {
	public struct Environment: Equatable, Hashable, Sendable {
		public let rawValue: String
		public init(rawValue: String) { self.rawValue = rawValue }
		public static let production = Environment(rawValue: "Production")
		public static let sandbox = Environment(rawValue: "Sandbox")
		public static let xcode = Environment(rawValue: "Xcode")
	}

	public static func sync() async throws {
		throw StoreKitError.notAvailableInStorefront
	}
}

public enum StoreKitError: Error {
	case unknown
	case userCancelled
	case networkError(URLError)
	case systemError(Error)
	case notAvailableInStorefront
	case notEntitled
}

public struct Storefront: Equatable, Hashable, Sendable {
	public let id: String
	public let countryCode: String
	public static var current: Storefront? {
		get async { nil }
	}
}

public enum VerificationResult<SignedType> {
	public enum VerificationError: Error, Equatable, LocalizedError {
		case revokedCertificate
		case invalidCertificateChain
		case invalidDeviceVerification
		case invalidEncoding
		case invalidSignature
		case missingRequiredProperties

		public var errorDescription: String? {
			switch self {
			case .revokedCertificate: return "revokedCertificate"
			case .invalidCertificateChain: return "invalidCertificateChain"
			case .invalidDeviceVerification: return "invalidDeviceVerification"
			case .invalidEncoding: return "invalidEncoding"
			case .invalidSignature: return "invalidSignature"
			case .missingRequiredProperties: return "missingRequiredProperties"
			}
		}
	}

	case unverified(SignedType, VerificationError)
	case verified(SignedType)
}

public struct Transaction: Equatable, Hashable, Sendable {
	public let id: UInt64
	public let originalID: UInt64
	public let productID: String
	public let appBundleID: String
	public let purchaseDate: Date
	public let originalPurchaseDate: Date
	public let expirationDate: Date?
	public let revocationDate: Date?
	public let subscriptionGroupID: String?
	public let environment: AppStore.Environment
	public let offer: Offer?

	public struct OfferType: Equatable, Hashable, Sendable {
		public let rawValue: Int
		public init(rawValue: Int) { self.rawValue = rawValue }
		public static let introductory = OfferType(rawValue: 1)
		public static let promotional = OfferType(rawValue: 2)
		public static let code = OfferType(rawValue: 3)
	}

	public struct Offer: Equatable, Hashable, Sendable {
		public let id: String?
		public let type: OfferType
	}

	public enum RefundRequestStatus: Equatable, Hashable, Sendable {
		case success
		case userCancelled
	}

	public enum RefundRequestError: Error, Equatable, Hashable, Sendable {
		case duplicateRequest
		case failed
	}

	public struct Transactions: AsyncSequence {
		public typealias Element = VerificationResult<Transaction>
		public struct AsyncIterator: AsyncIteratorProtocol {
			public mutating func next() async -> VerificationResult<Transaction>? { nil }
		}
		public func makeAsyncIterator() -> AsyncIterator { AsyncIterator() }
	}

	public static var all: Transactions { Transactions() }
	public static var currentEntitlements: Transactions { Transactions() }
	public static var unfinished: Transactions { Transactions() }
	public static var updates: Transactions { Transactions() }

	public var subscriptionStatus: Product.SubscriptionInfo.Status? {
		get async { nil }
	}

	public func finish() async {}
}

public struct AppTransaction: Equatable, Hashable, Sendable {
	public let environment: AppStore.Environment
	public static var shared: VerificationResult<AppTransaction> {
		get async throws {
			throw StoreKitError.notAvailableInStorefront
		}
	}
}

public struct Product: Equatable, Hashable, Sendable {
	public let id: String
	public let price: Decimal
	public let subscription: SubscriptionInfo?
	public var priceFormatStyle: Decimal.FormatStyle.Currency {
		Decimal.FormatStyle.Currency(code: "USD")
	}

	public struct PurchaseOption: Equatable, Hashable, Sendable {
		let key: String
		public static func appAccountToken(_ token: UUID) -> PurchaseOption {
			PurchaseOption(key: token.uuidString)
		}
		public static func promotionalOffer(offerID: String, keyID: String, nonce: UUID, signature: Data, timestamp: Int) -> PurchaseOption {
			PurchaseOption(key: "\(offerID):\(keyID):\(timestamp)")
		}
	}

	public enum PurchaseResult {
		case success(VerificationResult<Transaction>)
		case userCancelled
		case pending
	}

	public struct SubscriptionPeriod: Equatable, Hashable, Sendable {
		public enum Unit: Equatable, Hashable, Sendable {
			case day, week, month, year
		}
		public let unit: Unit
		public let value: Int
	}

	public struct SubscriptionOffer: Equatable, Hashable, Sendable {
		public struct PaymentMode: Equatable, Hashable, Sendable {
			public let rawValue: String
			public init(rawValue: String) { self.rawValue = rawValue }
			public static let payAsYouGo = PaymentMode(rawValue: "PayAsYouGo")
			public static let payUpFront = PaymentMode(rawValue: "PayUpFront")
			public static let freeTrial = PaymentMode(rawValue: "FreeTrial")
		}
		public let id: String?
		public let price: Decimal
		public let period: SubscriptionPeriod
		public let periodCount: Int
		public let paymentMode: PaymentMode
		public static func == (lhs: SubscriptionOffer, rhs: SubscriptionOffer) -> Bool { lhs.id == rhs.id }
		public func hash(into hasher: inout Hasher) { hasher.combine(id) }
	}

	public struct SubscriptionInfo: Equatable, Hashable, Sendable {
		public struct RenewalInfo: Equatable, Hashable, Sendable {
			public let willAutoRenew: Bool
			public let renewalDate: Date?
			public let offer: Transaction.Offer?
		}
		public struct Status: Equatable, Hashable, Sendable {
			public let renewalInfo: VerificationResult<RenewalInfo>
			public static func == (lhs: Status, rhs: Status) -> Bool { true }
			public func hash(into hasher: inout Hasher) {}
		}
		public let subscriptionGroupID: String
		public let introductoryOffer: SubscriptionOffer?
		public let promotionalOffers: [SubscriptionOffer]

		public static func isEligibleForIntroOffer(for groupID: String) async -> Bool { false }
	}

	public static func products<Identifiers: Collection>(for identifiers: Identifiers) async throws -> [Product] where Identifiers.Element == String {
		[]
	}

	public func purchase(options: Set<PurchaseOption> = []) async throws -> PurchaseResult {
		.userCancelled
	}

	public static func == (lhs: Product, rhs: Product) -> Bool { lhs.id == rhs.id }
	public func hash(into hasher: inout Hasher) { hasher.combine(id) }
}
