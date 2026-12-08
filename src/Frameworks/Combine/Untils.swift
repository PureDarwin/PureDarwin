// Untils.swift - the operators gated by a second publisher, and the equatable conformances of the operator structs
// Copyright (c) 2026 The PureDarwin Project, SPDX-License-Identifier: APSL-2.0

extension Publishers {
	public struct DropUntilOutput<Upstream: Publisher, Other: Publisher>: Publisher where Upstream.Failure == Other.Failure {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let other: Other

		public init(upstream: Upstream, other: Other) {
			self.upstream = upstream
			self.other = other
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Other.Failure == S.Failure, Upstream.Output == S.Input {
			let out = _Outlet("DropUntilOutput", subscriber)
			let taps = _Taps()
			let open = _Box(false)
			let lock = _Lock()
			out.onCancel { taps.cancelAll() }
			let gate = _Tap<Other.Output, Other.Failure>(value: { _ in
				lock.run { open.value = true }
				return .none
			}, completion: { c in
				if case .failure = c { out.finish(c) }
			})
			let main = _Tap<Output, Failure>(value: { v in
				if lock.run({ open.value }) { out.push(v) }
				return .none
			}, completion: { out.finish($0) })
			taps.add(gate)
			taps.add(main)
			out.start()
			other.subscribe(gate)
			upstream.subscribe(main)
		}
	}

	public struct PrefixUntilOutput<Upstream: Publisher, Other: Publisher>: Publisher {
		public typealias Output = Upstream.Output
		public typealias Failure = Upstream.Failure
		public let upstream: Upstream
		public let other: Other

		public init(upstream: Upstream, other: Other) {
			self.upstream = upstream
			self.other = other
		}

		public func receive<S>(subscriber: S) where S: Subscriber, Upstream.Failure == S.Failure, Upstream.Output == S.Input {
			let out = _Outlet("PrefixUntilOutput", subscriber)
			let taps = _Taps()
			out.onCancel { taps.cancelAll() }
			let gate = _Tap<Other.Output, Other.Failure>(value: { _ in
				out.finish(.finished)
				return .none
			}, completion: { _ in })
			let main = _Tap<Output, Failure>(value: { out.push($0); return .none }, completion: { out.finish($0) })
			taps.add(gate)
			taps.add(main)
			out.start()
			other.subscribe(gate)
			upstream.subscribe(main)
		}
	}
}

extension Publisher {
	public func drop<P: Publisher>(untilOutputFrom publisher: P) -> Publishers.DropUntilOutput<Self, P> where Failure == P.Failure {
		.init(upstream: self, other: publisher)
	}
	public func prefix<P: Publisher>(untilOutputFrom publisher: P) -> Publishers.PrefixUntilOutput<Self, P> {
		.init(upstream: self, other: publisher)
	}
}

extension Publishers.DropUntilOutput: Equatable where Upstream: Equatable, Other: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream && lhs.other == rhs.other }
}

extension Publishers.Drop: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream && lhs.count == rhs.count }
}

extension Publishers.First: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream }
}

extension Publishers.Last: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream }
}

extension Publishers.Count: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream }
}

extension Publishers.Collect: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream }
}

extension Publishers.CollectByCount: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream && lhs.count == rhs.count }
}

extension Publishers.IgnoreOutput: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream }
}

extension Publishers.Retry: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream && lhs.retries == rhs.retries }
}

extension Publishers.Output: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream && lhs.range == rhs.range }
}

extension Publishers.SetFailureType: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream }
}

extension Publishers.Contains: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream && lhs.output == rhs.output }
}

extension Publishers.ReplaceEmpty: Equatable where Upstream: Equatable, Upstream.Output: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream && lhs.output == rhs.output }
}

extension Publishers.ReplaceError: Equatable where Upstream: Equatable, Upstream.Output: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.upstream == rhs.upstream && lhs.output == rhs.output }
}

extension Publishers.Concatenate: Equatable where Prefix: Equatable, Suffix: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.prefix == rhs.prefix && lhs.suffix == rhs.suffix }
}

extension Publishers.CombineLatest: Equatable where A: Equatable, B: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.a == rhs.a && lhs.b == rhs.b }
}

extension Publishers.CombineLatest3: Equatable where A: Equatable, B: Equatable, C: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.a == rhs.a && lhs.b == rhs.b && lhs.c == rhs.c }
}

extension Publishers.CombineLatest4: Equatable where A: Equatable, B: Equatable, C: Equatable, D: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.a == rhs.a && lhs.b == rhs.b && lhs.c == rhs.c && lhs.d == rhs.d }
}

extension Publishers.Zip: Equatable where A: Equatable, B: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.a == rhs.a && lhs.b == rhs.b }
}

extension Publishers.Zip3: Equatable where A: Equatable, B: Equatable, C: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.a == rhs.a && lhs.b == rhs.b && lhs.c == rhs.c }
}

extension Publishers.Zip4: Equatable where A: Equatable, B: Equatable, C: Equatable, D: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.a == rhs.a && lhs.b == rhs.b && lhs.c == rhs.c && lhs.d == rhs.d }
}

extension Publishers.Merge: Equatable where A: Equatable, B: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.a == rhs.a && lhs.b == rhs.b }
}

extension Publishers.Merge3: Equatable where A: Equatable, B: Equatable, C: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.a == rhs.a && lhs.b == rhs.b && lhs.c == rhs.c }
}

extension Publishers.Merge4: Equatable where A: Equatable, B: Equatable, C: Equatable, D: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.a == rhs.a && lhs.b == rhs.b && lhs.c == rhs.c && lhs.d == rhs.d }
}

extension Publishers.MergeMany: Equatable where Upstream: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.publishers == rhs.publishers }
}

extension Optional.Publisher: Equatable where Wrapped: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.output == rhs.output }
}

extension Result.Publisher: Equatable where Success: Equatable, Failure: Equatable {
	public static func == (lhs: Self, rhs: Self) -> Bool { lhs.result == rhs.result }
}
