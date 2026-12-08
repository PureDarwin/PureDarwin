// ModelCatalog.swift - the catalog of on-device model assets, which on PureDarwin holds none
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
// Shaped after the names apps link against, so a lookup finds no asset instead of calling through a missing symbol
import Foundation

public protocol CatalogResource {
	var id: String { get }
}

public protocol ResourceBundle {
	var resources: [CatalogResource] { get }
}

public protocol CatalogAssetProtocol {
	var reportedDownloadSize: Int64 { get }
	var version: AssetVersion { get }
}

public protocol AssetBackedResource: CatalogResource {
	associatedtype CatalogAssetType: CatalogAssetProtocol
	func fetchAsset() throws -> CatalogAssetType
	var subscription: AssetSubscription { get }
}

public protocol AssetBackedTokenInputDenyList: AssetBackedResource {}
public protocol AssetBackedTokenOutputDenyList: AssetBackedResource {}
public protocol AssetBackedLLMModel: AssetBackedResource {}

public struct AssetVersion: Sendable, Hashable {
	public let number: String
	public init(number: String) { self.number = number }
}

public enum AssetSubscriptionStatusPendingReason: Sendable, Hashable {
	case downloading
	case notDownloading
	case outOfSpace
	case stalled
}

public enum AssetSubscriptionStatus: Sendable, Hashable {
	case complete
	case pending(AssetSubscriptionStatusPendingReason)
	case networkError
	case nonNetworkError
	case unmanaged
	case unknown
}

// a subscription to an asset nobody can download here
public struct AssetSubscription: Sendable {
	let resourceID: String
	public init(resourceID: String) { self.resourceID = resourceID }
	public func status() -> AssetSubscriptionStatus { .unknown }
}

public struct RequestDownloadProgressInformation: Sendable {
	public let resourceIDs: [String]
	public let status: AssetSubscriptionStatus
	public let bytesCompleted: Int
	public let totalBytes: Int
	public var progress: Double { totalBytes == 0 ? 0 : Double(bytesCompleted) / Double(totalBytes) }
}

public enum CatalogResourceResult: Sendable, Hashable {
	case success(String)
	case failure(String)
}

public enum CatalogErrors {
	public enum AssetErrors: Error, Sendable, Hashable {
		case failedToFindAsset(String)
	}
}

public enum RequestResourcesKey: String, Sendable {
	case codeIntelligence
}

public struct AssetBackedLLMBundle {
	public let baseModel: any AssetBackedLLMModel
	public init(baseModel: any AssetBackedLLMModel) { self.baseModel = baseModel }
}

public struct MissingAsset: CatalogAssetProtocol {
	public var reportedDownloadSize: Int64 { 0 }
	public var version: AssetVersion { AssetVersion(number: "0") }
}

// a resource the catalog names but has no asset for
public struct UnavailableResource: AssetBackedTokenInputDenyList, AssetBackedTokenOutputDenyList, AssetBackedLLMModel {
	public let id: String
	public init(id: String) { self.id = id }
	public func fetchAsset() throws -> MissingAsset { throw CatalogErrors.AssetErrors.failedToFindAsset(id) }
	public var subscription: AssetSubscription { AssetSubscription(resourceID: id) }
}

public enum Catalog {
	public enum Resource {
		public enum TokenInputDenyList {
			public static func CodeIntelligenceBaseInputDenyList() -> any AssetBackedTokenInputDenyList {
				UnavailableResource(id: "CodeIntelligenceBaseInputDenyList")
			}
		}
		public enum TokenOutputDenyList {
			public static func CodeIntelligenceBaseOutputDenyList() -> any AssetBackedTokenOutputDenyList {
				UnavailableResource(id: "CodeIntelligenceBaseOutputDenyList")
			}
		}
	}

	public static func requestResource(identifier: String) throws -> CatalogResourceResult {
		throw CatalogErrors.AssetErrors.failedToFindAsset(identifier)
	}
	public static func releaseResource(identifier: String) throws -> CatalogResourceResult {
		.success(identifier)
	}
	// nothing changes, so the stream ends at once
	public static func monitorUpdates(for resources: [any AssetBackedResource], on queue: DispatchQueue? = nil) throws -> AsyncStream<[any AssetBackedResource]> {
		AsyncStream { $0.finish() }
	}
	public static func requestDownload(for resources: [any AssetBackedResource], on queue: DispatchQueue? = nil) throws -> AsyncStream<RequestDownloadProgressInformation> {
		throw CatalogErrors.AssetErrors.failedToFindAsset(resources.map(\.id).joined(separator: ","))
	}
}

open class CatalogClient {
	public init() {}
	open func resource(for identifier: String) throws -> (any CatalogResource)? { nil }
	open func resourceBundle(for identifier: String) throws -> (any ResourceBundle)? { nil }
	open func requestResources(for key: RequestResourcesKey) throws {
		throw CatalogErrors.AssetErrors.failedToFindAsset(key.rawValue)
	}
	open func releaseResources(for key: RequestResourcesKey) throws {}
}
