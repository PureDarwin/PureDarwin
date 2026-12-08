// TipKit.swift - tips an app shows about its features, kept as rules and status, shown in a popover
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import AppKit
import SwiftUI

public enum Tips {
	// why a tip stopped showing
	public enum InvalidationReason: Hashable, Sendable {
		case actionPerformed
		case displayCountExceeded
		case tipClosed
	}

	public enum Status: Hashable, Sendable {
		case pending
		case available
		case invalidated(InvalidationReason)
	}

	public struct Action: Identifiable, Sendable {
		public let id: String
		public let index: Int?
		let title: String
		let handler: @Sendable () -> Void
		public init(id: String? = nil, perform handler: @escaping @Sendable () -> Void = {}, _ label: () -> Text) {
			self.id = id ?? UUID().uuidString
			self.index = nil
			self.title = ""
			self.handler = handler
		}
		public init(id: String? = nil, title: some StringProtocol, perform handler: @escaping @Sendable () -> Void = {}) {
			self.id = id ?? String(title)
			self.index = nil
			self.title = String(title)
			self.handler = handler
		}
	}

	// a condition a tip waits on, here always met
	public struct Rule: Sendable {
		let check: @Sendable () -> Bool
		public init(_ check: @escaping @Sendable () -> Bool) { self.check = check }
	}

	public struct ConfigurationOption: Sendable {
		let name: String
		public static func displayFrequency(_ frequency: DisplayFrequency) -> ConfigurationOption { .init(name: "displayFrequency") }
		public enum DisplayFrequency: Sendable { case immediate, hourly, daily, weekly, monthly }
		public static func datastoreLocation(_ location: URL) -> ConfigurationOption { .init(name: "datastoreLocation") }
	}

	nonisolated(unsafe) static var configured = false
	nonisolated(unsafe) static var invalidated: [String: InvalidationReason] = [:]
	static let lock = NSLock()

	public static func configure(_ configuration: [ConfigurationOption] = []) throws {
		lock.lock(); defer { lock.unlock() }
		configured = true
	}
	public static func resetDatastore() throws {
		lock.lock(); defer { lock.unlock() }
		invalidated = [:]
	}
	public static func showAllTipsForTesting() {}
	public static func hideAllTipsForTesting() {}

	static func status(of id: String) -> Status {
		lock.lock(); defer { lock.unlock() }
		if let r = invalidated[id] { return .invalidated(r) }
		return configured ? .available : .pending
	}
}

public protocol TipOption: Sendable {}

public protocol Tip: Identifiable, Sendable where ID == String {
	var id: String { get }
	var title: Text { get }
	var message: Text? { get }
	var image: Image? { get }
	var actions: [Tips.Action] { get }
	var rules: [Tips.Rule] { get }
	var options: [any TipOption] { get }
}

extension Tip {
	public var id: String { String(describing: type(of: self)) }
	public var message: Text? { nil }
	public var image: Image? { nil }
	public var actions: [Tips.Action] { [] }
	public var rules: [Tips.Rule] { [] }
	public var options: [any TipOption] { [] }

	public var status: Tips.Status { Tips.status(of: id) }
	public var shouldDisplay: Bool { status == .available }

	// the stream ends after the current status, which only changes through invalidate
	public var statusUpdates: AsyncStream<Tips.Status> {
		let s = status
		return AsyncStream { c in c.yield(s); c.finish() }
	}
	public var shouldDisplayUpdates: AsyncMapSequence<AsyncStream<Tips.Status>, Bool> {
		statusUpdates.map { $0 == .available }
	}

	public func invalidate(reason: Tips.InvalidationReason) {
		Tips.lock.lock(); defer { Tips.lock.unlock() }
		Tips.invalidated[id] = reason
	}
	public func resetEligibility() async {
		Tips.lock.lock(); defer { Tips.lock.unlock() }
		Tips.invalidated[id] = nil
	}
}

public struct AnyTip: Tip {
	let base: any Tip
	public init(_ tip: some Tip) { base = tip }
	public init(erasing tip: some Tip) { base = tip }
	public var id: String { base.id }
	public var title: Text { base.title }
	public var message: Text? { base.message }
	public var image: Image? { base.image }
	public var actions: [Tips.Action] { base.actions }
	public var rules: [Tips.Rule] { base.rules }
	public var options: [any TipOption] { base.options }
}

// a popover that shows one tip, with its actions as buttons
open class TipNSPopover: NSPopover {
	public let tip: AnyTip
	let actionHandler: (Tips.Action) -> Void

	public init(_ tip: some Tip, delegate: NSPopoverDelegate? = nil, actionHandler: @escaping (Tips.Action) -> Void = { _ in }) {
		self.tip = AnyTip(tip)
		self.actionHandler = actionHandler
		super.init()
		self.delegate = delegate
		self.behavior = .transient
		let label = NSTextField()
		label.stringValue = tip.id
		let vc = NSViewController()
		vc.view = label
		self.contentViewController = vc
	}
	public required init?(coder: NSCoder) { nil }

	open override var contentSize: CGSize {
		get { super.contentSize }
		set { super.contentSize = newValue }
	}
}
