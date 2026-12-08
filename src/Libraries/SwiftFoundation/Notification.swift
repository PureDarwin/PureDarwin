// Notification.swift - Notification and its name as Swift value types over NSNotification, and NotificationCenter's Swift spellings
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: MPL-2.0 OR BSD-2-Clause
import CoreFoundation

public struct Notification: Equatable, Hashable, CustomStringConvertible {
	public typealias Name = NSNotification.Name

	public var name: Name
	public var object: Any?
	public var userInfo: [AnyHashable: Any]?

	public init(name: Name, object: Any? = nil, userInfo: [AnyHashable: Any]? = nil) {
		self.name = name
		self.object = object
		self.userInfo = userInfo
	}

	public var description: String { "Notification(name: \(name.rawValue))" }

	public static func == (a: Notification, b: Notification) -> Bool {
		a.name == b.name && (a.object as AnyObject?) === (b.object as AnyObject?)
	}
	public func hash(into h: inout Hasher) { h.combine(name) }
}

extension NotificationCenter {
	public static var `default`: NotificationCenter { NotificationCenter.defaultCenter }

	public func post(_ notification: Notification) {
		// userInfo does not travel yet: Dictionary does not bridge to NSDictionary in this Foundation
		postNotificationName(notification.name, object: notification.object)
	}

	public func post(name: Notification.Name, object: Any? = nil, userInfo: [AnyHashable: Any]? = nil) {
		post(Notification(name: name, object: object, userInfo: userInfo))
	}

	// the block runs where the notification is posted, there is no OperationQueue to run it on
	@discardableResult
	public func addObserver(forName name: Notification.Name?, object: Any?, queue: AnyObject?, using block: @escaping (Notification) -> Void) -> NSObjectProtocol {
		let observer = _NotificationObserver(block)
		addObserver(observer, selector: #selector(_NotificationObserver.fire(_:)), name: name, object: object)
		return observer
	}
}

final class _NotificationObserver: NSObject {
	let block: (Notification) -> Void
	init(_ b: @escaping (Notification) -> Void) { block = b }
	@objc func fire(_ n: NSNotification) {
		block(Notification(name: n.name, object: n.object, userInfo: nil))
	}
}
