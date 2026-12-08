// Network.swift - clean-room Swift Network overlay (NWPath, NWPathMonitor)
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0
import Foundation
import Dispatch

public struct NWPath: Equatable, Sendable {
	public enum Status: Equatable, Hashable, Sendable {
		case satisfied
		case unsatisfied
		case requiresConnection
	}

	public var status: Status
	public var isExpensive: Bool
	public var isConstrained: Bool

	public init(status: Status = .unsatisfied, isExpensive: Bool = false, isConstrained: Bool = false) {
		self.status = status
		self.isExpensive = isExpensive
		self.isConstrained = isConstrained
	}
}

public final class NWPathMonitor: @unchecked Sendable {
	public var pathUpdateHandler: ((NWPath) -> Void)?
	public private(set) var currentPath: NWPath = NWPath(status: .unsatisfied)
	public private(set) var queue: DispatchQueue?

	public init() {}

	// satisfied when an interface other than loopback is up and has an address
	static func hostPath() -> NWPath {
		var list: UnsafeMutablePointer<ifaddrs>?
		guard getifaddrs(&list) == 0 else { return NWPath(status: hasRoute() ? .satisfied : .unsatisfied) }
		defer { freeifaddrs(list) }
		var p = list
		while let a = p {
			let flags = Int32(a.pointee.ifa_flags)
			if flags & IFF_UP != 0 && flags & IFF_LOOPBACK == 0, let addr = a.pointee.ifa_addr,
				addr.pointee.sa_family == UInt8(AF_INET) || addr.pointee.sa_family == UInt8(AF_INET6) {
				return NWPath(status: .satisfied)
			}
			p = a.pointee.ifa_next
		}
		return NWPath(status: .unsatisfied)
	}

	// without an interface list, a connected UDP socket tells whether a route exists, nothing is sent
	static func hasRoute() -> Bool {
		let fd = socket(AF_INET, SOCK_DGRAM, 0)
		guard fd >= 0 else { return false }
		defer { close(fd) }
		var sin = sockaddr_in()
		sin.sin_len = UInt8(MemoryLayout<sockaddr_in>.size)
		sin.sin_family = sa_family_t(AF_INET)
		sin.sin_port = in_port_t(53).bigEndian
		sin.sin_addr.s_addr = inet_addr("192.0.2.1")
		return withUnsafePointer(to: &sin) {
			$0.withMemoryRebound(to: sockaddr.self, capacity: 1) { connect(fd, $0, socklen_t(MemoryLayout<sockaddr_in>.size)) == 0 }
		}
	}

	public func start(queue: DispatchQueue) {
		self.queue = queue
		currentPath = NWPathMonitor.hostPath()
		let path = currentPath
		let handler = pathUpdateHandler
		queue.async {
			handler?(path)
		}
	}

	public func cancel() {
		pathUpdateHandler = nil
	}

	public struct Iterator: AsyncIteratorProtocol {
		var delivered = false
		let path: NWPath
		public mutating func next() async -> NWPath? {
			if delivered { return nil }
			delivered = true
			return path
		}
	}

	public func makeAsyncIterator() -> Iterator {
		Iterator(path: currentPath)
	}
}
