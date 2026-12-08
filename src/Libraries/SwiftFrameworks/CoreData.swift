// CoreDataOverlay.swift - Swift concurrency and CocoaError extensions for CoreData
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause

@_exported import CoreData
import Foundation

extension NSManagedObjectContext {
	public enum ScheduledTaskType: Sendable {
		case immediate
		case enqueued
	}

	public func perform<T>(schedule: NSManagedObjectContext.ScheduledTaskType = .immediate, _ block: @escaping () throws -> T) async throws -> T {
		try block()
	}

	public func performAndWait<T>(_ block: () throws -> T) throws -> T {
		try block()
	}

	@_silgen_name("$sSo22NSManagedObjectContextC8CoreDataE5fetchySayxGSo14NSFetchRequestCyxGKSo0gH6ResultRzlF")
	public func _pd_fetch<T>(_ request: NSFetchRequest) throws -> [T] {
		return []
	}
}

extension CocoaError {
	public static var migration: CocoaError.Code { CocoaError.Code(rawValue: 134110) }
	public static var migrationCancelled: CocoaError.Code { CocoaError.Code(rawValue: 134120) }
	public static var migrationMissingSourceModel: CocoaError.Code { CocoaError.Code(rawValue: 134130) }
	public static var migrationMissingMappingModel: CocoaError.Code { CocoaError.Code(rawValue: 134140) }
	public static var migrationManagerDestinationStore: CocoaError.Code { CocoaError.Code(rawValue: 134150) }
	public static var entityMigrationPolicy: CocoaError.Code { CocoaError.Code(rawValue: 134160) }
	public static var persistentStoreIncompatibleVersionHash: CocoaError.Code { CocoaError.Code(rawValue: 134100) }
}
